#include <algorithm>
#include "importer.h"

#include "document/ficha.h"
#include "storage/memory_tidy.h"

#include <QBuffer>
#include <QColor>
#include <QCoreApplication>
#include <QImageReader>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QFont>
#include <QTextBlock>
#include <QTextDocument>
#include <QUuid>
#include <QXmlStreamReader>

#include <functional>

#include <QPdfDocument>
#include <QPdfSelection>

namespace Importer {

using Manuscript::Block;
using Manuscript::Kind;
using Manuscript::Paragraph;

namespace {

// --- Reglas de reconocimiento (de AbstractDocumentImporter en STARC, más el español) ----------

const QRegularExpression kPlace(
    R"(^(\d+[A-Z]?[.)]?\s+)?(INT\.?/EXT|EXT\.?/INT|INT|EXT|EST|I/E|INT\./EXT)(\.|\s|-))");
const QRegularExpression kTime(
    R"(\s(DÍA|DIA|NOCHE|TARDE|MAÑANA|AMANECER|ATARDECER|ANOCHECER|MEDIODÍA|MADRUGADA|DAY|NIGHT|)"
    R"(MORNING|EVENING|DUSK|DAWN|LATER|CONTINUOUS|CONTINUO|CONTINUA|MÁS TARDE|MOMENTOS DESPUÉS)"
    R"()[.)]?\)?$)");
const QRegularExpression kPageNumber(R"(^\d{1,4}\.?$)");
const QRegularExpression kMore(R"(^\((MORE|MÁS|CONTINÚA|CONTINUED|CONT'D|CONT\.)\)$|^CONTINUED:?$|^\(CONTINUED\)$)",
                               QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kContinued(R"(\s*\((CONT'D|CONT’D|CONT\.|CONT|CONTINUED|CONTINÚA)\)\s*)",
                                    QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kTextInParentheses(R"(\([^)]*\))");
const QRegularExpression kLeadingSceneNumber(R"(^\d+[A-Z]?[.)]?\s+)");
const QRegularExpression kTrailingSceneNumber(R"(\s+\d+[A-Z]?\.?$)");

constexpr qreal kLeftMarginDelta = 60; // STARC: kLeftMarginDelta
constexpr qreal kCharWidth = 7.2;      // un carácter de Courier 12 pt

bool hasLetter(const QString& _text)
{
    for (const auto& ch : _text) {
        if (ch.isLetter()) {
            return true;
        }
    }
    return false;
}

bool isUpper(const QString& _text)
{
    return hasLetter(_text) && _text == _text.toUpper();
}

bool isSceneHeadingText(const QString& _text, bool _strict = false)
{
    const QString text = _text.trimmed();
    if (!isUpper(text)) {
        return false;
    }
    return text.contains(kPlace) || (!_strict && text.contains(kTime) && text.size() < 80);
}

QString cleanSceneHeading(QString _text)
{
    _text = _text.trimmed();
    _text.remove(kLeadingSceneNumber);
    _text.remove(kTrailingSceneNumber);
    return _text.simplified();
}

QString cleanCharacter(QString _text)
{
    _text.remove(kContinued);
    return _text.simplified();
}

QString plainFromHtml(const QString& _html)
{
    QTextDocument document;
    document.setHtml(_html);
    return document.toPlainText();
}

QVector<Paragraph> proseFromText(const QString& _text, bool _linesAreParagraphs)
{
    QVector<Paragraph> result;
    QString text = _text;
    text.remove('\r');
    if (_linesAreParagraphs) {
        for (const auto& line : text.split('\n')) {
            if (!line.trimmed().isEmpty()) {
                result.append({ Block::Paragraph, line.trimmed() });
            }
        }
        return result;
    }
    static const QRegularExpression kBlank(R"(\n[ \t]*\n)");
    for (QString chunk : text.split(kBlank)) {
        chunk = chunk.simplified();
        if (!chunk.isEmpty()) {
            result.append({ Block::Paragraph, chunk });
        }
    }
    return result;
}

/** El énfasis de un tramo del párrafo (_start y _length, sobre block.text()), contado desde _start. */
QVector<Manuscript::Span> emphasisOf(const QTextBlock& _block, int _start, int _length)
{
    QVector<Manuscript::Span> spans;
    for (auto it = _block.begin(); !it.atEnd(); ++it) {
        const auto fragment = it.fragment();
        const auto format = fragment.charFormat();
        const int style = (format.fontWeight() >= QFont::DemiBold ? Manuscript::Bold : 0)
            | (format.fontItalic() ? Manuscript::Italic : 0)
            | (format.fontUnderline() && !format.isAnchor() ? Manuscript::Underline : 0); // un vínculo ya se subraya solo
        const int from = std::max(fragment.position() - _block.position() - _start, 0);
        const int to = std::min(fragment.position() + fragment.length() - _block.position() - _start, _length);
        if (style != 0 && to > from) {
            spans.append({ from, to - from, style });
        }
    }
    return Manuscript::normalizedSpans(spans, _length);
}

/** La prosa de un documento con formato: cada párrafo o salto de renglón, uno, con su énfasis. */
QVector<Paragraph> proseFromDocument(const QTextDocument& _document)
{
    QVector<Paragraph> result;
    for (auto block = _document.begin(); block.isValid(); block = block.next()) {
        const QString whole = block.text().replace(QChar(QChar::Nbsp), ' ');
        int start = 0;
        for (const QString& line : whole.split(QChar(QChar::LineSeparator))) {
            const QString text = line.trimmed();
            if (!text.isEmpty()) {
                result.append({ Block::Paragraph, text, emphasisOf(block, start + int(line.indexOf(text)), int(text.size())) });
            }
            start += int(line.size()) + 1;
        }
    }
    return result;
}

/**
 * El énfasis de un renglón ya clasificado. Si el texto se limpió, las posiciones ya no valen; y en encabezados, personajes,
 * planos y transiciones, lo que abarca todo es el formato del bloque, no énfasis.
 */
QVector<Manuscript::Span> spansFor(const Line& _line, Block _type, const QString& _value)
{
    if (_line.text != _value) {
        return {};
    }
    auto spans = _line.spans;
    if (_type != Block::Action && _type != Block::Dialogue && _type != Block::Parenthetical) {
        spans.removeIf([&](const Manuscript::Span& _span) { return _span.start == 0 && _span.length >= _value.size(); });
    }
    return spans;
}

/** Renglones de antes del primer encabezado, como portada (con su alineación y sus huecos). */
QVector<Paragraph> titlePageFrom(const QVector<Line>& _lines, qreal _minLeft,
                                 qreal _textRight = 0)
{
    QVector<Paragraph> page;
    // En un texto con disposición (PDF) lo centrado se reconoce porque su centro cae en el
    // centro de la caja de texto de la página.
    const qreal middle = (_minLeft + _textRight) / 2;
    const bool laidOut = _textRight > 0;
    if (laidOut && !_lines.isEmpty() && _lines.first().emptyLinesBefore < 6) {
        for (int i = 0; i < 14; ++i) {
            page.append({ Block::TitleLeft, QString() });
        }
    }
    for (const auto& line : _lines) {
        for (int i = 0; i < std::min(line.emptyLinesBefore, 6); ++i) {
            page.append({ Block::TitleLeft, QString() });
        }
        const QString text = line.text.simplified();
        if (text.isEmpty() || kPageNumber.match(text).hasMatch()) {
            continue;
        }
        Block type = Block::TitleLeft;
        const qreal width = text.size() * kCharWidth;
        const qreal center = line.leftMargin + width / 2;
        if (line.rightAligned) {
            type = Block::TitleRight;
        } else if (line.centered
                   || (laidOut && std::abs(center - middle) <= 4 * kCharWidth
                       && line.leftMargin > _minLeft + 3 * kCharWidth)
                   || (!laidOut && line.leftMargin > _minLeft + kLeftMarginDelta)) {
            type = Block::TitleCenter;
        } else if (laidOut && line.leftMargin + width >= _textRight - 2 * kCharWidth
                   && line.leftMargin > _minLeft + 20 * kCharWidth) {
            type = Block::TitleRight;
        }
        page.append({ type, text, spansFor(line, type, text) });
    }
    // pdftotext comprime la disposición de una portada (las sangrías dejan de decir dónde está
    // el centro). Si nada salió centrado ni a la derecha, es la portada convencional: centrada.
    const bool anyAligned = std::any_of(page.begin(), page.end(), [](const Paragraph& _p) {
        return !_p.text.isEmpty() && _p.type != Block::TitleLeft;
    });
    if (laidOut && !anyAligned) {
        for (auto& paragraph : page) {
            if (!paragraph.text.isEmpty()) {
                paragraph.type = Block::TitleCenter;
            }
        }
    }
    while (!page.isEmpty() && page.first().text.isEmpty() && page.size() > 40) {
        page.removeFirst();
    }
    return page;
}

// --- Documentos con formato: Word, Google Docs, RTF, ODT, HTML (vía textutil) ---------------

QVector<Line> linesFromTextDocument(const QTextDocument& _document)
{
    QVector<Line> lines;
    int empty = 0;
    qreal previousBottom = 0;
    for (auto block = _document.begin(); block.isValid(); block = block.next()) {
        const QString text = block.text().replace(QChar(0x2028), ' ').trimmed();
        const auto format = block.blockFormat();
        if (text.isEmpty()) {
            ++empty;
            continue;
        }
        Line line;
        line.text = text;
        const QString whole = block.text().replace(QChar(0x2028), ' ');
        line.spans = emphasisOf(block, int(whole.indexOf(text)), int(text.size()));
        line.leftMargin = format.leftMargin() + std::max<qreal>(0, format.textIndent())
            + format.indent() * 40;
        line.centered = format.alignment().testFlag(Qt::AlignHCenter);
        line.rightAligned = format.alignment().testFlag(Qt::AlignRight);
        line.emptyLinesBefore = empty;
        line.spaceBefore = empty > 0 || format.topMargin() > 0 || previousBottom > 0;
        previousBottom = format.bottomMargin();
        lines.append(line);
        empty = 0;
    }
    return lines;
}

/**
 * Qt suelta la negrita de «<b><i>…</i></b>» (y la cursiva de «<i><b>…») cuando el párrafo trae estilos, como los que
 * escribe textutil: cada etiqueta de adentro repite lo de afuera.
 */
QString withNestedEmphasis(const QString& _html)
{
    static const QRegularExpression kTag(R"(<(/?)([bi])>)");
    QString result;
    int depth[2] = {}; // negrita, cursiva
    qsizetype from = 0;
    for (auto it = kTag.globalMatch(_html); it.hasNext();) {
        const auto tag = it.next();
        const bool italic = tag.capturedView(2) == QLatin1String("i");
        result += QStringView(_html).mid(from, tag.capturedStart() - from);
        from = tag.capturedEnd();
        if (!tag.captured(1).isEmpty()) {
            depth[italic] = std::max(0, depth[italic] - 1);
            result += tag.captured();
            continue;
        }
        ++depth[italic];
        result += depth[!italic] == 0 ? tag.captured()
            : italic                  ? QStringLiteral("<i style=\"font-weight:700\">")
                                      : QStringLiteral("<b style=\"font-style:italic\">");
    }
    return result + QStringView(_html).mid(from);
}

QString runTextutil(const QString& _filePath, QString* _error)
{
    QProcess process;
    process.start("/usr/bin/textutil",
                  { "-convert", "html", "-stdout", "-encoding", "UTF-8", _filePath });
    if (!process.waitForFinished(60000) || process.exitCode() != 0) {
        *_error = QObject::tr("macOS no pudo leer el archivo (textutil): %1")
                      .arg(QString::fromUtf8(process.readAllStandardError()).trimmed());
        return {};
    }
    return QString::fromUtf8(process.readAllStandardOutput());
}

Imported fromLines(const QVector<Line>& _lines, const QString& _title, bool _visualLines,
                   const QVector<Paragraph>& _prose)
{
    Imported imported;
    imported.title = _title;
    if (countSceneHeadings(_lines) == 0) {
        imported.kind = Kind::Novel;
        imported.documents.append(
            { Kind::Novel, Manuscript::kindDisplayName(Kind::Novel),
              _prose });
        imported.notes.append(QObject::tr("No encontré encabezados de escena, así que lo traje "
                                          "como prosa (novela)."));
        return imported;
    }

    imported.kind = Kind::Screenplay;
    int firstHeading = 0;
    while (firstHeading < _lines.size()
           && !isSceneHeadingText(_lines.at(firstHeading).text)) {
        ++firstHeading;
    }
    qreal minLeft = 1000;
    for (const auto& line : _lines) {
        if (isSceneHeadingText(line.text, true)) {
            minLeft = line.leftMargin;
            break;
        }
        minLeft = std::min(minLeft, line.leftMargin);
    }
    const auto before = _lines.mid(0, firstHeading);
    // Lo de antes del primer encabezado es la portada solo si parece una (pocas líneas).
    if (!before.isEmpty() && before.size() <= 30) {
        qreal textRight = 0;
        if (_visualLines) {
            for (const auto& line : _lines) {
                textRight = std::max(textRight,
                                     line.leftMargin + line.text.trimmed().size() * kCharWidth);
            }
        }
        imported.documents.append({ Kind::TitlePage,
                                    Manuscript::kindDisplayName(Kind::TitlePage),
                                    titlePageFrom(before, minLeft, textRight) });
    }
    auto script = classifyScreenplay(_lines.mid(firstHeading), _visualLines);
    if (before.size() > 30) {
        script = classifyScreenplay(_lines, _visualLines);
    }
    imported.documents.append({ Kind::Screenplay, Manuscript::kindDisplayName(Kind::Screenplay),
                                script });
    return imported;
}

Imported readWithTextutil(const QString& _filePath)
{
    Imported imported;
    QString error;
    const QString html = runTextutil(_filePath, &error);
    if (html.isEmpty()) {
        imported.error = error.isEmpty() ? QObject::tr("El archivo está vacío.") : error;
        return imported;
    }
    QTextDocument document;
    document.setHtml(withNestedEmphasis(html));
    imported = fromLines(linesFromTextDocument(document), QFileInfo(_filePath).completeBaseName(),
                         false, proseFromDocument(document));
    return imported;
}

// --- PDF ------------------------------------------------------------------------------------

QString findPdftotext()
{
    // Primero el que viaja dentro de la app (`scripts/empacar.sh`): en una Mac sin Homebrew es el único que hay.
    for (const QString& path : { QCoreApplication::applicationDirPath() + "/pdftotext",
                                 QString("/opt/homebrew/bin/pdftotext"),
                                 QString("/usr/local/bin/pdftotext") }) {
        if (QFileInfo(path).isExecutable()) {
            return path;
        }
    }
    return QStandardPaths::findExecutable("pdftotext");
}

QVector<Line> linesFromLayoutText(const QString& _text)
{
    QVector<Line> lines;
    int empty = 0;
    // La línea más a la derecha marca el borde derecho del texto, para reconocer lo alineado
    // a la derecha (transiciones, fechas de la portada).
    int rightEdge = 0;
    const QStringList raw = QString(_text).remove('\r').split('\n');
    for (const auto& line : raw) {
        rightEdge = std::max(rightEdge, int(line.trimmed().isEmpty() ? 0 : line.size()));
    }
    for (QString line : raw) {
        if (line.startsWith('\f')) {
            line.remove(0, 1); // salto de página
        }
        const QString text = line.trimmed();
        if (text.isEmpty()) {
            ++empty;
            continue;
        }
        if (kPageNumber.match(text).hasMatch() || kMore.match(text).hasMatch()) {
            continue;
        }
        int indent = 0;
        while (indent < line.size() && line.at(indent).isSpace()) {
            ++indent;
        }
        Line entry;
        entry.text = text;
        entry.leftMargin = indent * kCharWidth;
        entry.rightAligned = indent > 30 && line.size() >= rightEdge - 2;
        entry.emptyLinesBefore = empty;
        entry.spaceBefore = empty > 0;
        lines.append(entry);
        empty = 0;
    }
    return lines;
}

/** Una palabra del PDF en su lugar, en puntos. */
struct Placed {
    qreal left = 0, top = 0, right = 0, bottom = 0;
    QString text;
    qreal middle() const { return (top + bottom) / 2; }
};

/** Las palabras de cada hoja (pdftotext -tsv). Vacío si este pdftotext no sabe darlas. */
QVector<QVector<Placed>> placedWords(const QString& _tsv)
{
    QVector<QVector<Placed>> pages;
    const QStringList rows = _tsv.split('\n');
    for (int i = 1; i < rows.size(); ++i) {
        const QStringList cells = QString(rows.at(i)).remove('\r').split('\t');
        if (cells.size() < 12) {
            continue;
        }
        const int page = cells.at(1).toInt();
        if (page < 1 || page > 5000) {
            continue;
        }
        while (pages.size() < page) {
            pages.append(QVector<Placed>());
        }
        if (cells.at(0) != QLatin1String("5")) {
            continue; // página, columna, párrafo o renglón: solo cuentan las palabras
        }
        const qreal left = cells.at(6).toDouble(), top = cells.at(7).toDouble();
        pages[page - 1].append({ left, top, left + cells.at(8).toDouble(), top + cells.at(9).toDouble(),
                                 cells.mid(11).join(' ') });
    }
    return pages;
}

/**
 * Los renglones de un PDF por el lugar de cada palabra, no por los espacios de un texto «con
 * disposición», que con otro interlineado o con números de escena se corren (el autor, 22-dic, al comparar
 * con guiones de Final Draft). Quita lo que no es del guion: números de hoja y de escena, el encabezado
 * que se repite, asteriscos de revisión y el (MORE) / (CONT'D) de un diálogo partido entre dos hojas.
 */
QVector<Line> linesFromPlacedWords(const QVector<QVector<Placed>>& _pages, QStringList* _notes)
{
    struct Row {
        QVector<Placed> words;
        qreal middle = 0;
        int dual = 0;       // 1 y 2: las columnas de un diálogo dual
        bool start = false; // el nombre que abre una de ellas
        QString text() const
        {
            QStringList parts;
            for (const auto& word : words) {
                parts.append(word.text);
            }
            return parts.join(' ');
        }
    };
    QVector<QVector<Row>> pages;
    QVector<qreal> steps;
    for (auto words : _pages) {
        std::sort(words.begin(), words.end(),
                  [](const Placed& _a, const Placed& _b) { return _a.middle() < _b.middle(); });
        QVector<Row> rows;
        for (const auto& word : std::as_const(words)) {
            if (rows.isEmpty() || word.middle() - rows.last().middle > 4) {
                rows.append({ {}, word.middle() });
            }
            rows.last().words.append(word);
        }
        for (auto& row : rows) {
            std::sort(row.words.begin(), row.words.end(),
                      [](const Placed& _a, const Placed& _b) { return _a.left < _b.left; });
        }
        for (int i = 1; i < rows.size(); ++i) {
            steps.append(rows.at(i).middle - rows.at(i - 1).middle);
        }
        pages.append(rows);
    }
    // El renglón de este PDF: el salto más chico que se repite de verdad.
    std::sort(steps.begin(), steps.end());
    const qreal step = steps.isEmpty() ? 12 : qBound<qreal>(8, steps.at(steps.size() / 4), 30);

    // Lo que se repite en la orilla de las hojas (título, fecha, número) es encabezado o pie.
    static const QRegularExpression kDigits(R"(\d+)");
    static const QRegularExpression kMarginNumber(R"(^[A-Z]{0,2}\d+[A-Z]{0,2}[.)]?$|^\*+$)");
    const auto shape = [](const Row& _row) { return _row.text().remove(kDigits).simplified(); };
    const auto onTheEdge = [](const Row& _row) { return _row.middle < 64 || _row.middle > 738; };
    QHash<QString, int> repeated;
    for (const auto& rows : std::as_const(pages)) {
        QSet<QString> seen;
        for (const auto& row : rows) {
            if (onTheEdge(row)) {
                seen.insert(shape(row));
            }
        }
        for (const auto& text : std::as_const(seen)) {
            ++repeated[text];
        }
    }
    QStringList headers;

    QVector<Line> lines;
    qreal rightEdge = 0;
    QVector<qreal> rights;
    bool splitDialogue = false; // la hoja anterior terminó en (MORE)
    for (const auto& rows : std::as_const(pages)) {
        qreal before = 72 - step;
        bool first = true;
        // Un diálogo dual llega con las dos columnas en el mismo renglón: se separan, primero la izquierda.
        QVector<Row> ordered;
        for (int i = 0; i < rows.size(); ++i) {
            const auto& names = rows.at(i);
            int gap = -1, gaps = 0;
            for (int k = 1; k < names.words.size(); ++k) {
                if (names.words.at(k).left - names.words.at(k - 1).right > 36) {
                    gap = k;
                    ++gaps;
                }
            }
            int last = i;
            qreal left = 1e6;
            while (last + 1 < rows.size() && rows.at(last + 1).middle - rows.at(last).middle < step * 1.5) {
                ++last;
                left = std::min(left, rows.at(last).words.first().left);
            }
            const qreal column = left + 225; // 2 7/8" más 1/4": lo mismo en Final Draft y en Fade In
            bool both = false;
            for (int k = i + 1; k <= last; ++k) {
                for (const auto& word : rows.at(k).words) {
                    both = both || std::abs(word.left - column) < 5;
                }
            }
            if (gaps != 1 || !both || !isUpper(QString(names.text()).remove(kTextInParentheses)) || onTheEdge(names)
                || names.words.first().left < left + 14 || names.words.at(gap).left < column
                || isSceneHeadingText(names.text(), true)) {
                ordered.append(names);
                continue;
            }
            for (const int side : { 1, 2 }) {
                for (int k = i; k <= last; ++k) {
                    Row part{ {}, rows.at(k).middle, side, k == i };
                    for (const auto& word : rows.at(k).words) {
                        if ((word.left >= column - 5) == (side == 2)) {
                            part.words.append(word);
                        }
                    }
                    if (!part.words.isEmpty()) {
                        ordered.append(part);
                    }
                }
            }
            i = last;
        }
        for (auto row : std::as_const(ordered)) {
            const QString whole = row.text().simplified();
            if (onTheEdge(row)) {
                const QString form = shape(row);
                if (kPageNumber.match(whole).hasMatch() || kMarginNumber.match(whole).hasMatch()) {
                    continue;
                }
                if (repeated.value(form) >= 3) {
                    if (hasLetter(form) && !headers.contains(form)) {
                        headers.append(form);
                    }
                    continue;
                }
            }
            // Números de escena y marcas de revisión, a los lados y separados del texto.
            while (row.words.size() > 1 && kMarginNumber.match(row.words.first().text).hasMatch()
                   && row.words.at(1).left - row.words.first().right > 14) {
                row.words.removeFirst();
            }
            while (row.words.size() > 1 && kMarginNumber.match(row.words.last().text).hasMatch()
                   && row.words.last().left - row.words.at(row.words.size() - 2).right > 14) {
                row.words.removeLast();
            }
            const QString text = row.text().simplified();
            if (text.isEmpty() || text == QLatin1String("*")) {
                continue;
            }
            if (kMore.match(text).hasMatch() || (first && kPageNumber.match(text).hasMatch())) {
                splitDialogue = splitDialogue || !text.contains(QLatin1String("CONTINUED"), Qt::CaseInsensitive);
                continue;
            }
            Line line;
            line.text = text;
            line.leftMargin = row.words.first().left;
            line.emptyLinesBefore = std::max(0, qRound((row.middle - before) / step) - 1);
            before = row.middle;
            if (first) {
                first = false;
                if (splitDialogue && kContinued.match(text).hasMatch()) {
                    // El nombre que repite la hoja nueva: lo que sigue es el mismo diálogo.
                    splitDialogue = false;
                    continue;
                }
                // Un párrafo que se partió entre dos hojas a media frase sigue siendo uno.
                static const QRegularExpression kEnd(R"([.!?…:)\]"”»'’*—-]$)");
                if (!lines.isEmpty() && !kEnd.match(lines.last().text).hasMatch()
                    && std::abs(lines.last().leftMargin - line.leftMargin) < 4 && !isUpper(text)) {
                    line.emptyLinesBefore = 0;
                } else {
                    line.emptyLinesBefore = std::max(1, line.emptyLinesBefore);
                }
            }
            splitDialogue = false;
            if (row.dual > 0) {
                line.dual = row.dual;
                line.emptyLinesBefore = row.start ? 1 : 0;
            }
            line.spaceBefore = line.emptyLinesBefore > 0;
            rights.append(row.words.last().right);
            lines.append(line);
        }
    }
    // Lo que va pegado a la orilla derecha (transiciones, fechas de la portada).
    for (const qreal right : std::as_const(rights)) {
        rightEdge = std::max(rightEdge, std::min<qreal>(right, 545));
    }
    for (int i = 0; i < lines.size(); ++i) {
        lines[i].rightAligned = lines.at(i).leftMargin > 300 && rights.at(i) >= rightEdge - 40;
    }
    if (!headers.isEmpty() && _notes) {
        _notes->append(QObject::tr("Quité lo que se repetía arriba o abajo de las hojas: «%1».")
                           .arg(headers.mid(0, 4).join(QStringLiteral("», «"))));
    }
    return lines;
}

Imported readPdf(const QString& _filePath)
{
    Imported imported;
    const QString title = QFileInfo(_filePath).completeBaseName();
    const QString pdftotext = findPdftotext();
    if (!pdftotext.isEmpty()) {
        QProcess process;
        process.start(pdftotext, { "-layout", "-enc", "UTF-8", _filePath, "-" });
        if (process.waitForFinished(120000) && process.exitCode() == 0) {
            const QString text = QString::fromUtf8(process.readAllStandardOutput());
            if (text.trimmed().isEmpty()) {
                imported.error = QObject::tr("El PDF no tiene texto (¿es un escaneo?).");
                return imported;
            }
            QStringList notes;
            QVector<Line> lines;
            QProcess places;
            places.start(pdftotext, { "-tsv", "-enc", "UTF-8", _filePath, "-" });
            if (places.waitForFinished(120000) && places.exitStatus() == QProcess::NormalExit
                && places.exitCode() == 0) {
                lines = linesFromPlacedWords(placedWords(QString::fromUtf8(places.readAllStandardOutput())), &notes);
            }
            if (lines.isEmpty()) {
                lines = linesFromLayoutText(text);
                notes.clear();
            }
            imported = fromLines(lines, title, true, proseFromText(text, false));
            if (imported.kind == Kind::Screenplay) {
                imported.notes.append(notes);
            }
            return imported;
        }
    }

    // Sin pdftotext: el texto que da Qt, sin la sangría. Sale, pero hay que revisarlo más.
    QPdfDocument pdf;
    if (pdf.load(_filePath) != QPdfDocument::Error::None) {
        imported.error = QObject::tr("No se pudo abrir el PDF.");
        return imported;
    }
    QString text;
    for (int page = 0; page < pdf.pageCount(); ++page) {
        text += pdf.getAllText(page).text() + "\n\n";
    }
    imported = fromLines(linesFromLayoutText(text), title, true, proseFromText(text, false));
    imported.notes.append(QObject::tr("Sin pdftotext no se ve la sangría del PDF: revisa "
                                      "personajes y diálogos (brew install poppler lo arregla)."));
    return imported;
}

// --- Fountain y Markdown ----------------------------------------------------------------------

Imported readFountain(const QString& _text, const QString& _title)
{
    Imported imported;
    imported.title = _title;
    imported.kind = Kind::Screenplay;
    QString text = _text;
    text.remove('\r');

    // Página de título: "Clave: valor" hasta la primera línea en blanco.
    static const QRegularExpression kKey(R"(^([\p{L} ]+):\s*(.*)$)");
    // Solo si la primera clave es de portada: «FADE IN:» o «Nota: …» ya son el texto.
    static const QStringList kTitleKeys
        = { "title", "credit", "author", "authors", "source", "draft date", "date", "contact",
            "copyright", "notes", "revision", "format", "font", "episode", "series" };
    QStringList lines = text.split('\n');
    QMap<QString, QStringList> keys;
    int bodyStart = 0;
    if (!lines.isEmpty()
        && kTitleKeys.contains(kKey.match(lines.first()).captured(1).trimmed().toLower())) {
        QString current;
        int i = 0;
        for (; i < lines.size() && !lines.at(i).trimmed().isEmpty(); ++i) {
            const auto match = kKey.match(lines.at(i));
            if (match.hasMatch() && !lines.at(i).startsWith(' ') && !lines.at(i).startsWith('\t')) {
                current = match.captured(1).trimmed().toLower();
                if (!match.captured(2).trimmed().isEmpty()) {
                    keys[current].append(match.captured(2).trimmed());
                }
            } else if (!current.isEmpty()) {
                keys[current].append(lines.at(i).trimmed());
            }
        }
        bodyStart = i;
    }
    if (!keys.isEmpty()) {
        auto clean = [](QString _value) {
            return _value.remove('*').remove('_').trimmed();
        };
        QVector<Paragraph> page;
        auto blank = [&page](int _count) {
            for (int k = 0; k < _count; ++k) {
                page.append({ Block::TitleLeft, QString() });
            }
        };
        blank(17);
        for (const auto& line : keys.value("title")) {
            page.append({ Block::TitleCenter, clean(line) });
            imported.title = clean(line);
        }
        blank(2);
        for (const auto& line : keys.value("credit", { QObject::tr("Escrito por") })) {
            page.append({ Block::TitleCenter, clean(line) });
        }
        blank(1);
        for (const auto& key : { "author", "authors" }) {
            for (const auto& line : keys.value(key)) {
                page.append({ Block::TitleCenter, clean(line) });
            }
        }
        if (keys.contains("source")) {
            blank(1);
            for (const auto& line : keys.value("source")) {
                page.append({ Block::TitleCenter, clean(line) });
            }
        }
        blank(14);
        for (const auto& line : keys.value("draft date")) {
            page.append({ Block::TitleRight, clean(line) });
        }
        for (const auto& line : keys.value("contact")) {
            page.append({ Block::TitleLeft, clean(line) });
        }
        // Lo demás (copyright, notas…) también se trae, al pie.
        static const QStringList kPlaced
            = { "title", "credit", "author", "authors", "source", "draft date", "contact" };
        for (auto it = keys.cbegin(); it != keys.cend(); ++it) {
            for (const auto& line : it.value()) {
                if (!kPlaced.contains(it.key())) {
                    page.append({ Block::TitleLeft, clean(line) });
                }
            }
        }
        imported.documents.append(
            { Kind::TitlePage, Manuscript::kindDisplayName(Kind::TitlePage), page });
    }

    // Lo que Aula 122 aún no guarda (notas, secciones, sinopsis, saltos de página) se deja fuera.
    QString body = lines.mid(bodyStart).join('\n');
    static const QRegularExpression kBoneyard(R"(/\*.*?\*/)",
                                              QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression kNotes(R"(\[\[.*?\]\])",
                                           QRegularExpression::DotMatchesEverythingOption);
    const int remarks = int(body.count(kBoneyard) + body.count(kNotes));
    body.remove(kBoneyard).remove(kNotes);
    if (remarks > 0) {
        imported.notes.append(
            QObject::tr("Dejé fuera %1 notas o comentarios de Fountain.").arg(remarks));
    }
    QStringList kept;
    int dropped = 0;
    for (const auto& line : body.split('\n')) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith('#') || (trimmed.startsWith('=') && !trimmed.startsWith("=="))
            || trimmed.startsWith("===")) {
            ++dropped;
            continue;
        }
        kept.append(trimmed.startsWith('~') ? trimmed.mid(1) : line);
    }
    if (dropped > 0) {
        imported.notes.append(QObject::tr("Dejé fuera %1 renglones de secciones, sinopsis o "
                                          "saltos de página de Fountain.")
                                  .arg(dropped));
    }
    imported.documents.append({ Kind::Screenplay, Manuscript::kindDisplayName(Kind::Screenplay),
                                Manuscript::parse(Kind::Screenplay, kept.join('\n')) });
    return imported;
}

QString withoutFrontmatter(const QString& _markdown)
{
    if (!_markdown.startsWith("---")) {
        return _markdown;
    }
    const int end = _markdown.indexOf("\n---", 3);
    return end < 0 ? _markdown : _markdown.mid(_markdown.indexOf('\n', end + 1) + 1);
}

// --- XML de STARC y KIT Scenarist -------------------------------------------------------------

/** STARC guarda el texto escapado como HTML aun dentro de CDATA ("&quot;"). */
QString unescapeStarc(QString _text)
{
    if (_text.contains('&')) {
        _text.replace("&quot;", "\"").replace("&apos;", "'").replace("&#39;", "'")
            .replace("&lt;", "<").replace("&gt;", ">").replace("&nbsp;", " ")
            .replace("&amp;", "&");
    }
    return _text;
}

/** Párrafos de un documento XML de STARC o KIT: cada elemento con <v> es un párrafo. */
/** El énfasis de STARC de cada párrafo (<fms><fm from length bold italic underline/>). */
using TaggedSpans = QVector<QVector<Manuscript::Span>>;

QVector<QPair<QString, QString>> taggedParagraphs(const QString& _xml,
                                                  QVector<QString>* _alignments = nullptr,
                                                  TaggedSpans* _spans = nullptr)
{
    QVector<QPair<QString, QString>> result;
    QXmlStreamReader xml(_xml);
    QStringList stack;
    QString pendingAlign;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            const QString name = xml.name().toString();
            if (name == "params") {
                pendingAlign = xml.attributes().value("align").toString();
            } else if (name == "v" && !stack.isEmpty()) {
                QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
                text = unescapeStarc(text);
                result.append({ stack.last(), text });
                if (_alignments) {
                    _alignments->append(pendingAlign);
                }
                if (_spans) {
                    _spans->append(QVector<Manuscript::Span>());
                }
                pendingAlign.clear();
                continue;
            }
            if (name == "fm" && _spans && !_spans->isEmpty()) {
                const auto attributes = xml.attributes();
                int style = 0;
                if (attributes.value("bold") == QLatin1String("true")) {
                    style |= Manuscript::Bold;
                }
                if (attributes.value("italic") == QLatin1String("true")) {
                    style |= Manuscript::Italic;
                }
                if (attributes.value("underline") == QLatin1String("true")) {
                    style |= Manuscript::Underline;
                }
                if (style != 0) {
                    _spans->last().append({ attributes.value("from").toInt(),
                                            attributes.value("length").toInt(), style });
                }
            }
            stack.append(name);
        } else if (xml.isEndElement()) {
            if (!stack.isEmpty()) {
                stack.removeLast();
            }
        }
    }
    return result;
}

/**
 * El énfasis de STARC, si el texto llegó igual (si se limpió, las posiciones ya no valen).
 * Lo que solo repite el formato del bloque (el encabezado de escena entero en negritas) no se
 * guarda: es del bloque, no del autor.
 */
QVector<Manuscript::Span> keptSpans(const TaggedSpans& _spans, int _index, const QString& _before,
                                    const QString& _after, bool _structural)
{
    if (_index >= _spans.size() || _before != _after) {
        return {};
    }
    auto spans = Manuscript::normalizedSpans(_spans.at(_index), _after.size());
    if (_structural) {
        spans.removeIf([&](const Manuscript::Span& _span) {
            return _span.start == 0 && _span.length >= _after.trimmed().size();
        });
    }
    return spans;
}

QVector<Paragraph> screenplayFromTags(const QVector<QPair<QString, QString>>& _tagged,
                                      const TaggedSpans& _spans = {})
{
    static const QHash<QString, Block> kTypes = {
        { "scene_heading", Block::SceneHeading }, { "action", Block::Action },
        { "character", Block::Character },        { "parenthetical", Block::Parenthetical },
        { "dialogue", Block::Dialogue },          { "dialog", Block::Dialogue },
        { "lyrics", Block::Dialogue },            { "transition", Block::Transition },
        { "shot", Block::Shot },                  { "note", Block::Shot },
        { "unformatted_text", Block::Action },
    };
    QVector<Paragraph> result;
    for (int i = 0; i < _tagged.size(); ++i) {
        const auto& [tag, text] = _tagged.at(i);
        if (!kTypes.contains(tag)) {
            continue; // notas, participantes de escena, beats, carpetas: no se imprimen
        }
        const Block type = kTypes.value(tag);
        QString value = text;
        value.replace(QChar(0x2028), ' ');
        if (type == Block::Character) {
            value = cleanCharacter(value);
        }
        const bool structural = type != Block::Action && type != Block::Dialogue
            && type != Block::Parenthetical;
        result.append({ type, value, keptSpans(_spans, i, text, value, structural) });
    }
    return result;
}

QVector<Paragraph> proseFromTags(const QVector<QPair<QString, QString>>& _tagged,
                                 const TaggedSpans& _spans = {})
{
    QVector<Paragraph> result;
    for (int i = 0; i < _tagged.size(); ++i) {
        const auto& [tag, text] = _tagged.at(i);
        if (tag == "inline_note" || text.trimmed().isEmpty()) {
            continue;
        }
        const bool heading = tag.startsWith("heading") || tag.endsWith("_heading")
            || tag.startsWith("chapter") || tag.startsWith("part");
        const QString value = text.simplified();
        result.append({ heading ? Block::Heading : Block::Paragraph, value,
                        keptSpans(_spans, i, text, value, heading) });
    }
    return result;
}

QVector<Paragraph> titlePageFromTags(const QString& _xml)
{
    QVector<QString> alignments;
    TaggedSpans spans;
    const auto tagged = taggedParagraphs(_xml, &alignments, &spans);
    QVector<Paragraph> page;
    for (int i = 0; i < tagged.size(); ++i) {
        const QString align = alignments.value(i);
        Block type = Block::TitleLeft;
        if (align.contains("center")) {
            type = Block::TitleCenter;
        } else if (align.contains("right")) {
            type = Block::TitleRight;
        }
        const QString value = tagged.at(i).second.simplified();
        page.append({ type, value, keptSpans(spans, i, tagged.at(i).second, value, false) });
    }
    return page;
}

/** Abre una base SQLite de solo lectura sobre una copia: el original no se toca nunca. */
class SqliteCopy
{
public:
    explicit SqliteCopy(const QString& _filePath)
        : m_connection(QUuid::createUuid().toString())
    {
        if (!m_dir.isValid()) {
            return;
        }
        const QString copy = m_dir.filePath("copia.db");
        if (!QFile::copy(_filePath, copy)) {
            return;
        }
        // Con STARC abierto, lo último puede estar todavía en «-wal»: sin él faltaría.
        const bool wal = QFileInfo(_filePath + "-wal").size() > 0
            && QFile::copy(_filePath + "-wal", copy + "-wal");
        auto database = QSqlDatabase::addDatabase("QSQLITE", m_connection);
        database.setDatabaseName(copy);
        if (!wal) {
            database.setConnectOptions("QSQLITE_OPEN_READONLY");
        }
        m_open = database.open();
    }
    ~SqliteCopy()
    {
        {
            auto database = QSqlDatabase::database(m_connection, false);
            if (database.isValid()) {
                database.close();
            }
        }
        QSqlDatabase::removeDatabase(m_connection);
    }
    bool isOpen() const
    {
        return m_open;
    }
    QSqlDatabase database() const
    {
        return QSqlDatabase::database(m_connection, false);
    }

private:
    QTemporaryDir m_dir;
    QString m_connection;
    bool m_open = false;
};

Imported readKitScenarist(const QString& _filePath)
{
    Imported imported;
    imported.title = QFileInfo(_filePath).completeBaseName();
    imported.kind = Kind::Screenplay;
    SqliteCopy sqlite(_filePath);
    if (!sqlite.isOpen()) {
        imported.error = QObject::tr("No se pudo abrir el archivo de KIT Scenarist.");
        return imported;
    }
    QSqlQuery query(sqlite.database());

    QHash<QString, QString> data;
    if (query.exec("SELECT data_name, data_value FROM scenario_data")) {
        while (query.next()) {
            data.insert(query.value(0).toString(), query.value(1).toString());
        }
    }
    if (!data.value("name").trimmed().isEmpty()) {
        imported.title = data.value("name").trimmed();
    }

    // Portada con lo que KIT guarda: nombre, información adicional, autor, contacto, año.
    QVector<Paragraph> page;
    for (int i = 0; i < 17; ++i) {
        page.append({ Block::TitleLeft, QString() });
    }
    page.append({ Block::TitleCenter, imported.title.toUpper() });
    if (!data.value("additional_info").trimmed().isEmpty()) {
        page.append({ Block::TitleCenter, plainFromHtml(data.value("additional_info")).simplified() });
    }
    page.append({ Block::TitleLeft, QString() });
    page.append({ Block::TitleLeft, QString() });
    page.append({ Block::TitleCenter, QObject::tr("Escrito por") });
    page.append({ Block::TitleLeft, QString() });
    page.append({ Block::TitleCenter, plainFromHtml(data.value("author")).simplified() });
    for (int i = 0; i < 14; ++i) {
        page.append({ Block::TitleLeft, QString() });
    }
    for (const auto& line : plainFromHtml(data.value("contacts")).split('\n')) {
        if (!line.trimmed().isEmpty()) {
            page.append({ Block::TitleLeft, line.trimmed() });
        }
    }
    if (!data.value("year").trimmed().isEmpty()) {
        page.append({ Block::TitleRight, data.value("year").trimmed() });
    }
    imported.documents.append(
        { Kind::TitlePage, Manuscript::kindDisplayName(Kind::TitlePage), page });

    if (query.exec("SELECT text FROM scenario WHERE is_draft = 0") && query.next()) {
        imported.documents.append({ Kind::Screenplay, Manuscript::kindDisplayName(Kind::Screenplay),
                                    screenplayFromTags(taggedParagraphs(query.value(0).toString())) });
    }
    if (query.exec("SELECT text FROM scenario WHERE is_draft = 1") && query.next()) {
        const auto draft = screenplayFromTags(taggedParagraphs(query.value(0).toString()));
        bool hasText = false;
        for (const auto& paragraph : draft) {
            hasText = hasText || !paragraph.text.trimmed().isEmpty();
        }
        if (hasText) {
            imported.documents.append({ Kind::Screenplay, QObject::tr("Borrador"), draft });
        }
    }
    for (const auto& [key, name] : { QPair<QString, QString>{ "synopsis", QObject::tr("Sinopsis") },
                                     QPair<QString, QString>{ "logline", QObject::tr("Logline") } }) {
        const QString text = plainFromHtml(data.value(key)).trimmed();
        if (!text.isEmpty()) {
            imported.documents.append({ Kind::Novel, name, proseFromText(text, true) });
        }
    }
    if (imported.documents.size() < 2) {
        imported.error = QObject::tr("El archivo no tiene un guion que leer.");
    }
    return imported;
}

struct StarcDraft {
    QString uuid, name, color;
};

struct StarcItem {
    QString uuid, type, name, draftName, draftColor;
    bool visible = true;
    QVector<StarcDraft> drafts;
    QVector<StarcItem> children;
};

QVector<StarcItem> readStarcStructure(QXmlStreamReader& _xml, StarcItem* _parent = nullptr)
{
    QVector<StarcItem> items;
    while (!_xml.atEnd()) {
        _xml.readNext();
        if (_xml.isStartElement() && _xml.name() == QLatin1String("item")) {
            StarcItem item;
            const auto attributes = _xml.attributes();
            item.uuid = attributes.value("uuid").toString();
            item.type = attributes.value("type").toString();
            item.name = attributes.value("name").toString();
            item.draftName = attributes.value("draft_name").toString();
            item.draftColor = attributes.value("draft_color").toString();
            item.visible = attributes.value("visible") != QLatin1String("false");
            item.children = readStarcStructure(_xml, &item);
            items.append(item);
        } else if (_xml.isStartElement() && _xml.name() == QLatin1String("draft") && _parent) {
            const auto attributes = _xml.attributes();
            _parent->drafts.append({ attributes.value("uuid").toString(),
                                     attributes.value("name").toString(),
                                     attributes.value("color").toString() });
        } else if (_xml.isEndElement() && _xml.name() == QLatin1String("item")) {
            break;
        }
    }
    return items;
}

/** "5.1", "V5.0", "v.4" → "V.5.1", "V.5.0", "V.4"; los nombres por defecto de STARC, en español. */
QString versionName(const QString& _draft)
{
    static const QRegularExpression numbered(R"(^[Vv]?\s*\.?\s*(\d+(?:\.\d+)*)$)");
    const QString name = _draft.simplified();
    const auto match = numbered.match(name);
    if (match.hasMatch()) {
        return "V." + match.captured(1);
    }
    if (name.compare("First draft", Qt::CaseInsensitive) == 0) {
        return QObject::tr("Primer borrador");
    }
    if (name.compare("Current draft", Qt::CaseInsensitive) == 0) {
        return QObject::tr("Borrador actual");
    }
    return name;
}

/** Para ordenar versiones: los números del nombre (sin números, antes que todo). */
QVector<int> versionKey(const QString& _name)
{
    static const QRegularExpression digits(R"(\d+)");
    QVector<int> key;
    auto it = digits.globalMatch(_name);
    while (it.hasNext()) {
        key.append(it.next().captured(0).toInt());
    }
    return key;
}

QString starcColor(const QString& _color)
{
    const QString color = _color.trimmed().toLower();
    // El blanco es el "sin color" de STARC.
    return QColor::isValidColorName(color) && color != "#ffffff" ? color : QString();
}

/** El texto de un elemento del XML de una ficha de STARC. */
QHash<QString, QString> starcFields(const QString& _xml)
{
    QHash<QString, QString> fields;
    QXmlStreamReader xml(_xml);
    QString current;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            current = xml.name().toString();
        } else if (xml.isCharacters() && !current.isEmpty()) {
            fields[current] += xml.text().toString();
        } else if (xml.isEndElement()) {
            current.clear();
        }
    }
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        it.value() = unescapeStarc(it.value());
    }
    return fields;
}

struct StarcRelation {
    QString with, feeling, details;
};

QVector<StarcRelation> starcRelations(const QString& _xml)
{
    QVector<StarcRelation> relations;
    QXmlStreamReader xml(_xml);
    StarcRelation relation;
    QString current;
    bool inside = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            current = xml.name().toString();
            if (current == QLatin1String("relation")) {
                relation = {};
                inside = true;
            }
        } else if (xml.isCharacters() && inside) {
            const QString text = xml.text().toString();
            if (current == QLatin1String("with")) {
                relation.with += text;
            } else if (current == QLatin1String("feeling")) {
                relation.feeling += text;
            } else if (current == QLatin1String("details")) {
                relation.details += text;
            }
        } else if (xml.isEndElement()) {
            if (xml.name() == QLatin1String("relation")) {
                relations.append(relation);
                inside = false;
            }
            current.clear();
        }
    }
    return relations;
}

/** La ficha de STARC como .md de la memoria, con la plantilla de Ficha. */
QString starcFicha(Ficha::Type _type, const QString& _name, const QString& _xml,
                   const QHash<QString, QString>& _characterNames)
{
    const auto fields = starcFields(_xml);
    Ficha::Data data;
    auto put = [&](const QString& _key, const QString& _value) {
        if (!_value.trimmed().isEmpty()) {
            data.values.insert(_key, _value.trimmed());
        }
    };
    const QStringList roles = Ficha::options(_type, "rol");
    const int role = fields.value("story_role").toInt();
    if (fields.contains("story_role") && role >= 0 && role < 3) {
        put("rol", roles.value(role)); // 3 es "sin definir": no se escribe
    }
    put("descripcion_breve", fields.value("one_sentence_description"));
    put("descripcion", fields.value("long_description"));

    if (_type == Ficha::Type::Location) {
        static const QList<QPair<const char*, const char*>> location = {
            { "sight", "vista" },       { "smell", "olor" },
            { "sound", "sonido" },      { "taste", "sabor" },
            { "touch", "tacto" },       { "location", "ubicacion" },
            { "climate", "clima" },     { "landmark", "referencia" },
            { "nearby_places", "cercanos" }, { "history", "historia" },
        };
        for (const auto& [starc, key] : location) {
            put(key, fields.value(starc));
        }
        return Ficha::write(_type, _name, data);
    }

    put("edad", fields.value("age").simplified());
    const QStringList genders = Ficha::options(_type, "genero");
    const int gender = fields.value("gender").toInt();
    if (fields.contains("gender") && gender >= 0 && gender < 3) {
        put("genero", genders.value(gender)); // 3 es "sin definir"
    }
    static const QList<QPair<const char*, const char*>> character = {
        { "dreamcast", "reparto_sonado" },
        { "short_term_goal", "meta_corto" },
        { "long_term_goal", "meta_largo" },
        { "initial_beliefs", "creencias_iniciales" },
        { "changed_beliefs", "creencias_cambiadas" },
        { "what_leads_to_change", "que_lo_cambia" },
        { "first_appearance", "primera_aparicion" },
        { "plot_involvement", "participacion" },
        { "conflict", "conflicto" },
        { "most_defining_moment", "momento_decisivo" },
        { "nickname", "nombre_real" },
        { "date_of_birth", "nacimiento_fecha" },
        { "place_of_birth", "nacimiento_lugar" },
        { "ethnicity", "etnia" },
        { "family", "familia" },
        { "height", "altura" },
        { "weight", "peso" },
        { "body", "cuerpo" },
        { "skin_tone", "piel" },
        { "hair_style", "cabello_estilo" },
        { "hair_color", "cabello_color" },
        { "eye_shape", "ojos_forma" },
        { "eye_color", "ojos_color" },
        { "facial_shape", "rostro" },
        { "distinguish_feature", "rasgo_distintivo" },
        { "other_facial_features", "otros_rasgos" },
        { "posture", "postura" },
        { "other_phisical_appearance", "otra_apariencia" },
        { "skills", "habilidades" },
        { "how_it_developed", "como_las_desarrollo" },
        { "incompetence", "incompetencia" },
        { "strength", "fortaleza" },
        { "weakness", "debilidades" },
        { "hobbies", "hobbies" },
        { "habits", "habitos" },
        { "health", "salud" },
        { "speech", "forma_de_hablar" },
        { "pet", "mascota" },
        { "dress", "vestimenta" },
        { "something_always_carried", "siempre_carga" },
        { "accessories", "accesorios" },
        { "area_of_residence", "residencia" },
        { "home_description", "hogar" },
        { "neighborhood", "vecindario" },
        { "organization_involved", "organizacion" },
        { "income", "ingresos" },
        { "job_occupation", "trabajo" },
        { "job_rank", "puesto" },
        { "job_satisfaction", "satisfaccion_laboral" },
        { "personality", "personalidad" },
        { "moral", "moral" },
        { "motivation", "motivacion" },
        { "discouragement", "desalientos" },
        { "philosophy", "filosofia" },
        { "greatest_fear", "mayor_miedo" },
        { "self_control", "autocontrol" },
        { "intelligence_level", "inteligencia" },
        { "confidence_level", "confianza" },
        { "childhood", "infancia" },
        { "important_past_event", "evento_pasado" },
        { "best_accomplishment", "mejor_logro" },
        { "other_accomplishment", "otros_logros" },
        { "worst_moment", "peor_momento" },
        { "failure", "fallas" },
        { "secrets", "secretos" },
        { "best_memories", "mejores_memorias" },
        { "worst_memories", "peores_memorias" },
    };
    for (const auto& [starc, key] : character) {
        put(key, fields.value(starc));
    }
    // Las relaciones: una por renglón, con el nombre del otro personaje.
    QStringList relations;
    for (const auto& relation : starcRelations(_xml)) {
        const QString other = _characterNames.value(relation.with.trimmed());
        if (other.isEmpty()) {
            continue;
        }
        QString line = "- " + other;
        QStringList parts;
        if (!relation.feeling.trimmed().isEmpty()) {
            parts.append(relation.feeling.simplified());
        }
        if (!relation.details.trimmed().isEmpty()) {
            parts.append(relation.details.simplified());
        }
        if (!parts.isEmpty()) {
            line += ": " + parts.join(". ");
        }
        relations.append(line);
    }
    put("relaciones", relations.join('\n'));
    return Ficha::write(_type, _name, data);
}

Imported readStarc(const QString& _filePath)
{
    Imported imported;
    imported.title = QFileInfo(_filePath).completeBaseName();
    SqliteCopy sqlite(_filePath);
    if (!sqlite.isOpen()) {
        imported.error = QObject::tr("No se pudo abrir el archivo de STARC.");
        return imported;
    }
    QSqlQuery query(sqlite.database());
    int damaged = 0; // lo que no se pudo leer, o no hasta el final
    auto content = [&query, &damaged](const QString& _uuid) {
        query.prepare("SELECT CAST(content AS TEXT) FROM documents WHERE uuid = ?");
        query.addBindValue(_uuid);
        if (!query.exec()) {
            ++damaged;
            return QString();
        }
        const QString text = query.next() ? query.value(0).toString() : QString();
        if (!text.trimmed().isEmpty()) {
            QXmlStreamReader xml(text);
            while (!xml.atEnd()) {
                xml.readNext();
            }
            damaged += xml.hasError() ? 1 : 0;
        }
        return text;
    };

    if (!query.exec("SELECT CAST(content AS TEXT) FROM documents WHERE type = 1") || !query.next()) {
        imported.error = QObject::tr("El archivo de STARC no tiene estructura de documentos.");
        return imported;
    }
    QXmlStreamReader xml(query.value(0).toString());
    const auto items = readStarcStructure(xml);

    const QString base = "application/x-starc/document/";
    // Los nombres de los personajes, para las relaciones entre ellos.
    QHash<QString, QString> characterNames;
    std::function<void(const StarcItem&)> collect = [&](const StarcItem& _item) {
        if (_item.type == base + "character") {
            characterNames.insert(_item.uuid, _item.name.simplified());
        }
        if (_item.type != base + "recycle-bin") {
            for (const auto& child : _item.children) {
                collect(child);
            }
        }
    };
    for (const auto& item : items) {
        collect(item);
    }

    // Un documento con todas sus versiones: las de STARC de la más vieja a la más nueva, y la
    // actual al final.
    auto addWithVersions = [&](const StarcItem& _item, Kind _kind,
                               const std::function<QVector<Paragraph>(const QString&)>& _read) {
        struct Version {
            QString uuid, name, color;
        };
        QVector<Version> older;
        for (const auto& draft : _item.drafts) {
            older.append({ draft.uuid, draft.name, draft.color });
        }
        std::stable_sort(older.begin(), older.end(), [](const Version& _a, const Version& _b) {
            return versionKey(_a.name) < versionKey(_b.name);
        });
        older.append({ _item.uuid, _item.draftName, _item.draftColor });
        const bool alone = older.size() == 1;
        int added = 0;
        for (const auto& version : std::as_const(older)) {
            const auto paragraphs = _read(content(version.uuid));
            if (paragraphs.isEmpty() && !(alone || &version == &older.last())) {
                continue; // una versión vacía no vale un archivo
            }
            QString name = versionName(version.name);
            if (alone && versionKey(name).isEmpty()) {
                name = Manuscript::kFirstVersion; // "First draft" solo: la primera versión
            }
            Document document{ _kind, _item.name.simplified(), paragraphs, name,
                               starcColor(version.color), !_item.visible };
            imported.documents.append(document);
            ++added;
        }
        return added;
    };

    int characters = 0;
    int locations = 0;
    int versions = 0;
    int olderTitlePages = 0;
    QStringList skipped;
    std::function<void(const StarcItem&)> visit = [&](const StarcItem& _item) {
        const QString type = _item.type.mid(base.size());
        if (type == "recycle-bin") {
            return;
        }
        if (type == "project") {
            if (!_item.name.trimmed().isEmpty()) {
                imported.title = _item.name.trimmed();
            }
            // La información del proyecto: logline y póster (un documento de imagen aparte).
            const auto fields = starcFields(content(_item.uuid));
            imported.logline = fields.value("logline").trimmed();
            const QString cover = fields.value("cover").trimmed();
            if (!cover.isEmpty()) {
                query.prepare("SELECT content FROM documents WHERE uuid = ?");
                query.addBindValue(cover);
                if (query.exec() && query.next()) {
                    imported.cover = query.value(0).toByteArray();
                }
            }
        } else if (type == "screenplay") {
            // El guion guarda su propia frase gancho y logline.
            const auto fields = starcFields(content(_item.uuid));
            if (imported.tagline.isEmpty()) {
                imported.tagline = fields.value("tagline").trimmed();
            }
            if (imported.logline.isEmpty()) {
                imported.logline = fields.value("logline").trimmed();
            }
        } else if (type == "character") {
            ++characters;
            imported.memory.append(
                { ProjectFolder::kCharactersFolder, _item.name.simplified(),
                  starcFicha(Ficha::Type::Character, _item.name.simplified(), content(_item.uuid),
                             characterNames) });
        } else if (type == "location") {
            ++locations;
            imported.memory.append(
                { ProjectFolder::kLocationsFolder, _item.name.simplified(),
                  starcFicha(Ficha::Type::Location, _item.name.simplified(), content(_item.uuid),
                             characterNames) });
        } else if (type.endsWith("title-page")) {
            // Aula tiene una sola portada: la actual (la versión se la pone el guion).
            const auto page = titlePageFromTags(content(_item.uuid));
            if (!page.isEmpty()) {
                imported.documents.append({ Kind::TitlePage, _item.name, page });
            }
            olderTitlePages += int(_item.drafts.size());
        } else if (type == "screenplay/text") {
            imported.kind = Kind::Screenplay;
            versions += addWithVersions(_item, Kind::Screenplay, [](const QString& _content) {
                TaggedSpans spans;
                const auto tagged = taggedParagraphs(_content, nullptr, &spans);
                return screenplayFromTags(tagged, spans);
            });
        } else if (type == "text" || type.endsWith("/synopsis") || type.endsWith("/treatment")
                   || type == "novel/text" || type.endsWith("/outline")) {
            if (type == "novel/text" && imported.kind != Kind::Screenplay) {
                imported.kind = Kind::Novel;
            }
            versions += addWithVersions(_item, Kind::Novel, [](const QString& _content) {
                TaggedSpans spans;
                const auto tagged = taggedParagraphs(_content, nullptr, &spans);
                return proseFromTags(tagged, spans);
            });
        } else if (type.endsWith("/text")) {
            skipped.append(_item.name);
        }
        for (const auto& child : _item.children) {
            visit(child);
        }
    };
    for (const auto& item : items) {
        visit(item);
    }

    if (characters > 0 || locations > 0) {
        imported.notes.append(QObject::tr("Se trajeron las fichas de %1 personajes y %2 "
                                          "locaciones, con todos sus campos.")
                                  .arg(characters)
                                  .arg(locations));
    }
    if (olderTitlePages > 0) {
        imported.notes.append(QObject::tr("De la página de título se trajo la actual; las %1 "
                                          "anteriores siguen en el .starc.")
                                  .arg(olderTitlePages));
    }
    if (damaged > 0) {
        imported.notes.append(QObject::tr("Atención: %1 documentos del .starc están dañados y se "
                                          "leyeron solo hasta donde se pudo. Compáralos con el "
                                          "original.")
                                  .arg(damaged));
    }
    if (!skipped.isEmpty()) {
        imported.notes.append(QObject::tr("Aún no sé leer estos documentos: %1.")
                                  .arg(skipped.join(", ")));
    }
    if (imported.documents.isEmpty()) {
        imported.error = QObject::tr("No encontré textos que importar en el archivo de STARC.");
    }
    Q_UNUSED(versions)
    return imported;
}

} // namespace

// --- Clasificación de guion -------------------------------------------------------------------

int countSceneHeadings(const QVector<Line>& _lines)
{
    int count = 0;
    for (const auto& line : _lines) {
        if (isSceneHeadingText(line.text, true)) {
            ++count;
        }
    }
    return count;
}

QVector<Paragraph> classifyScreenplay(const QVector<Line>& _lines, bool _joinWrappedLines)
{
    qreal minLeft = 1000;
    for (const auto& line : _lines) {
        if (isSceneHeadingText(line.text, true)) {
            minLeft = std::max<qreal>(0, line.leftMargin);
            break;
        }
        minLeft = std::min(minLeft, line.leftMargin);
    }

    QVector<Paragraph> result;
    Block last = Block::Action;
    for (int index = 0; index < _lines.size(); ++index) {
        const auto& line = _lines.at(index);
        const Line* next = index + 1 < _lines.size() ? &_lines.at(index + 1) : nullptr;
        const QString text = line.text.trimmed();
        if (text.isEmpty() || kMore.match(text).hasMatch()
            || (_joinWrappedLines && kPageNumber.match(text).hasMatch())) {
            continue;
        }
        const bool upper = isUpper(text);
        QString withoutParentheses = text;
        withoutParentheses.remove(kTextInParentheses);
        const bool upperName = isUpper(withoutParentheses.trimmed());
        const bool centered = !line.rightAligned
            && (line.dual > 0 || line.centered || line.leftMargin > minLeft + kLeftMarginDelta);

        // Un renglón que sigue al anterior sin hueco es la continuación del mismo párrafo
        // (en un PDF cada renglón visual llega por separado).
        if (_joinWrappedLines && !result.isEmpty() && line.emptyLinesBefore == 0) {
            auto& previous = result.last();
            const bool openParenthetical
                = previous.type == Block::Parenthetical && !previous.text.endsWith(')');
            const bool sameColumn = centered
                == (previous.type == Block::Dialogue || previous.type == Block::Parenthetical
                    || previous.type == Block::Character || previous.type == Block::Transition);
            const bool headingWraps = previous.type == Block::SceneHeading && upper
                && !isSceneHeadingText(text, true) && text.size() < 30;
            if (openParenthetical || headingWraps
                || (sameColumn && previous.type == Block::Dialogue && !text.startsWith('('))
                || (!centered && previous.type == Block::Action && !isSceneHeadingText(text))) {
                previous.text += ' ' + text;
                continue;
            }
        }

        Block type = Block::Action;
        QString value = text;
        if (upper && isSceneHeadingText(text)) {
            type = Block::SceneHeading;
            value = cleanSceneHeading(text);
        } else if (centered) {
            if (upper && text.simplified().endsWith(':')) {
                type = Block::Transition;
            } else if (text.startsWith('(')) {
                type = Block::Parenthetical;
            } else if ((upper || upperName) && last != Block::Character
                       && (line.spaceBefore || line.emptyLinesBefore > 0)) {
                type = Block::Character;
                value = cleanCharacter(text);
            } else if (last == Block::Character || last == Block::Parenthetical
                       || last == Block::Dialogue) {
                type = Block::Dialogue;
            } else {
                type = Block::Action;
            }
        } else if (upper) {
            if (line.rightAligned || (text.endsWith(':') && text.size() < 30)) {
                type = Block::Transition;
            } else if (next && next->emptyLinesBefore == 0 && !next->spaceBefore
                       && !isUpper(next->text.trimmed()) && text.size() < 40) {
                // Sin sangrías (como en Fountain): mayúsculas pegadas a un texto son un
                // personaje y su diálogo.
                type = Block::Character;
                value = cleanCharacter(text);
            } else {
                type = Block::Shot;
            }
        } else if ((last == Block::Character || last == Block::Parenthetical
                    || last == Block::Dialogue)
                   && line.emptyLinesBefore == 0 && !line.spaceBefore) {
            type = text.startsWith('(') ? Block::Parenthetical : Block::Dialogue;
        }
        if (type == Block::Character && value.isEmpty()) {
            continue;
        }
        result.append({ type, value, spansFor(line, type, value) });
        result.last().dual = type == Block::Character && line.dual == 2;
        last = type;
    }
    return result;
}

Imported readFinalDraft(const QByteArray& _xml, const QString& _fallbackTitle)
{
    static const QHash<QString, Block> kTypes = {
        { "Scene Heading", Block::SceneHeading }, { "Action", Block::Action },
        { "General", Block::Action },            { "Character", Block::Character },
        { "Parenthetical", Block::Parenthetical }, { "Dialogue", Block::Dialogue },
        { "Transition", Block::Transition },     { "Shot", Block::Shot },
        { "Lyrics", Block::Dialogue },
    };
    Imported imported;
    imported.title = _fallbackTitle;
    imported.kind = Kind::Screenplay;
    QVector<Paragraph> script;
    QVector<Paragraph> page;

    QXmlStreamReader xml(_xml);
    // Un diálogo doble lleva párrafos dentro de un párrafo: cada uno se arma aparte.
    struct Open {
        QString type, alignment, text;
        QVector<Manuscript::Span> spans;
    };
    QVector<Open> open;
    bool inTitlePage = false;
    int inDual = 0; // cuántos personajes van en el diálogo dual abierto; 0, ninguno abierto
    int unknown = 0;
    int remarks = 0;
    const auto close = [&](Open _paragraph) {
        _paragraph.text.replace('\t', ' ');
        if (inTitlePage) {
            const Block block = _paragraph.alignment == "Center" ? Block::TitleCenter
                : _paragraph.alignment == "Right"                ? Block::TitleRight
                                                                 : Block::TitleLeft;
            page.append({ block, _paragraph.text.simplified() });
            return;
        }
        const QString text = _paragraph.text.trimmed();
        if (text.isEmpty()) {
            return;
        }
        // Un tipo que Aula no tiene («Cast List», «New Act», uno propio) entra como acción:
        // antes se perdía.
        if (!kTypes.contains(_paragraph.type)) {
            ++unknown;
        }
        const Block block = kTypes.value(_paragraph.type, Block::Action);
        if (block == Block::Character) {
            script.append({ block, cleanCharacter(text) });
            script.last().dual = inDual == 2; // el segundo de los dos
            inDual += inDual > 0 ? 1 : 0;
            return;
        }
        QVector<Manuscript::Span> spans;
        if (block == Block::Action || block == Block::Dialogue || block == Block::Parenthetical) {
            const int removed = int(_paragraph.text.indexOf(text));
            for (auto span : std::as_const(_paragraph.spans)) {
                const int end = span.start + span.length - removed;
                span.start = std::max(0, span.start - removed);
                span.length = end - span.start;
                spans.append(span);
            }
            spans = Manuscript::normalizedSpans(spans, int(text.size()));
        }
        script.append({ block, text, spans });
    };
    while (!xml.atEnd()) {
        xml.readNext();
        const auto name = xml.name();
        if (xml.isStartElement()) {
            if (name == QLatin1String("DualDialogue")) {
                inDual = 1;
            } else if (name == QLatin1String("TitlePage")) {
                inTitlePage = true;
            } else if (name == QLatin1String("Paragraph")) {
                open.append({ xml.attributes().value("Type").toString(),
                              xml.attributes().value("Alignment").toString(), {}, {} });
            } else if (name == QLatin1String("Text") && !open.isEmpty()) {
                const QString look = xml.attributes().value("Style").toString();
                const int style = (look.contains("Bold") ? Manuscript::Bold : 0)
                    | (look.contains("Italic") ? Manuscript::Italic : 0)
                    | (look.contains("Underline") ? Manuscript::Underline : 0);
                const QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
                if (style != 0) {
                    open.last().spans.append(
                        { int(open.last().text.size()), int(text.size()), style });
                }
                open.last().text += text;
            } else if (name != QLatin1String("FinalDraft") && name != QLatin1String("Content")
                       && name != QLatin1String("DualDialogue")) {
                // Notas, resúmenes de escena, encabezados de página, ajustes: no son el guion.
                remarks += name == QLatin1String("ScriptNote") ? 1 : 0;
                xml.skipCurrentElement();
            }
        } else if (xml.isEndElement()) {
            if (name == QLatin1String("DualDialogue")) {
                inDual = 0;
            } else if (name == QLatin1String("TitlePage")) {
                inTitlePage = false;
            } else if (name == QLatin1String("Paragraph") && !open.isEmpty()) {
                close(open.takeLast());
            }
        }
    }
    if (xml.hasError() && script.isEmpty()) {
        imported.error = QObject::tr("No se pudo leer el .fdx: %1").arg(xml.errorString());
        return imported;
    }
    if (xml.hasError()) {
        while (!open.isEmpty()) {
            close(open.takeFirst());
        }
        imported.notes.append(QObject::tr("Atención: el .fdx está dañado y se leyó solo hasta el "
                                          "renglón %1. Compáralo con el original.")
                                  .arg(xml.lineNumber()));
    }
    if (unknown > 0) {
        imported.notes.append(QObject::tr("%1 párrafos de un tipo que Aula no tiene entraron como "
                                          "acción.")
                                  .arg(unknown));
    }
    if (remarks > 0) {
        imported.notes.append(QObject::tr("Dejé fuera %1 notas de Final Draft.").arg(remarks));
    }
    for (const auto& line : page) {
        if (line.type == Block::TitleCenter && !line.text.isEmpty()) {
            imported.title = line.text;
            break;
        }
    }
    if (!page.isEmpty()) {
        imported.documents.append(
            { Kind::TitlePage, Manuscript::kindDisplayName(Kind::TitlePage), page });
    }
    imported.documents.append(
        { Kind::Screenplay, Manuscript::kindDisplayName(Kind::Screenplay), script });
    return imported;
}

// --- Entrada ----------------------------------------------------------------------------------

QString fileFilter()
{
    return QObject::tr("Todo lo que se puede importar (*.starc *.kitsp *.fdx *.fountain *.spmd "
                       "*.docx *.doc *.odt *.rtf *.pdf *.txt *.md *.html *.htm);;"
                       "STARC (*.starc);;KIT Scenarist (*.kitsp);;Final Draft (*.fdx);;"
                       "Fountain (*.fountain *.spmd);;"
                       "Word y Google Docs (*.docx *.doc *.odt *.rtf);;PDF (*.pdf);;"
                       "Texto (*.txt *.md *.html *.htm)");
}

namespace {
Imported readByFormat(const QString& _filePath);
}

Imported read(const QString& _filePath)
{
    Imported imported = readByFormat(_filePath);
    // En toda portada, la primera línea centrada con texto es el título de la obra: se escribe
    // en mayúsculas, negritas y subrayado, como lo hace el autor.
    for (auto& document : imported.documents) {
        if (document.kind != Kind::TitlePage) {
            continue;
        }
        for (auto& paragraph : document.paragraphs) {
            if (paragraph.type == Block::TitleCenter && !paragraph.text.trimmed().isEmpty()) {
                paragraph.type = Block::TitleMain;
                paragraph.spans.clear(); // negritas y subrayado ya son del título
                break;
            }
            if (!paragraph.text.trimmed().isEmpty() && paragraph.type != Block::TitleLeft) {
                break;
            }
        }
    }
    return imported;
}

namespace {
Imported readByFormat(const QString& _filePath)
{
    const QFileInfo info(_filePath);
    const QString suffix = info.suffix().toLower();
    const QString title = info.completeBaseName();
    if (!info.isFile()) {
        Imported imported;
        imported.error = QObject::tr("No existe el archivo %1.").arg(_filePath);
        return imported;
    }

    if (suffix == "starc") {
        return readStarc(_filePath);
    }
    if (suffix == "kitsp" || suffix == "kitscenarist") {
        return readKitScenarist(_filePath);
    }
    if (suffix == "pdf") {
        return readPdf(_filePath);
    }

    QFile file(_filePath);
    if (suffix == "fdx" || suffix == "fountain" || suffix == "spmd" || suffix == "md"
        || suffix == "markdown" || suffix == "txt") {
        if (!file.open(QIODevice::ReadOnly)) {
            Imported imported;
            imported.error = QObject::tr("No se pudo leer %1.").arg(_filePath);
            return imported;
        }
        const QByteArray bytes = file.readAll();
        if (suffix == "fdx") {
            return readFinalDraft(bytes, title);
        }
        const QString text = ProjectFolder::decodeText(bytes);
        if (suffix == "fountain" || suffix == "spmd") {
            return readFountain(text, title);
        }
        if (suffix == "md" || suffix == "markdown") {
            Imported imported;
            imported.title = title;
            imported.kind = Kind::Novel;
            imported.documents.append({ Kind::Novel, Manuscript::kindDisplayName(Kind::Novel),
                                        Manuscript::parse(Kind::Novel, withoutFrontmatter(text)) });
            return imported;
        }
        // Texto plano: si tiene encabezados de escena se lee como Fountain.
        QVector<Line> lines;
        for (const auto& line : text.split('\n')) {
            lines.append({ line });
        }
        if (countSceneHeadings(lines) > 0) {
            return readFountain(text, title);
        }
        Imported imported;
        imported.title = title;
        imported.kind = Kind::Novel;
        imported.documents.append(
            { Kind::Novel, Manuscript::kindDisplayName(Kind::Novel), proseFromText(text, false) });
        return imported;
    }

    // Word, Google Docs (.docx/.odt descargados), RTF, HTML: los lee macOS.
    return readWithTextutil(_filePath);
}
} // namespace

Result importAsProject(const QString& _filePath, const QString& _parentDir)
{
    Result result;
    Imported imported = read(_filePath);
    if (!imported.error.isEmpty()) {
        result.error = imported.error;
        return result;
    }
    result.notes = imported.notes;

    QString title = imported.title.trimmed();
    if (title.isEmpty()) {
        title = QFileInfo(_filePath).completeBaseName();
    }
    // Nunca encima de otra carpeta: "Título", "Título (importado)", "Título (importado 2)"...
    QString error;
    ProjectFolder project;
    for (int attempt = 0; attempt < 50 && !project.isValid(); ++attempt) {
        const QString name = attempt == 0 ? title
            : attempt == 1               ? QObject::tr("%1 (importado)").arg(title)
                                         : QObject::tr("%1 (importado %2)").arg(title).arg(attempt);
        project = ProjectFolder::create(_parentDir, name, imported.kind, &error);
    }
    if (!project.isValid()) {
        result.error = error;
        return result;
    }

    QVector<ProjectFolder::Document> documents;
    bool titlePageUsed = false;
    bool mainUsed = false;
    struct Later {
        QString file, color;
    };
    QVector<Later> colors;
    QStringList hidden;
    // Las versiones van después: addVersion necesita la lista ya escrita.
    struct Pending {
        QString firstFile; // el archivo de la primera versión del documento
        Document document;
    };
    QVector<Pending> pendingVersions;
    QStringList lost; // lo que no se pudo escribir
    QString lastTitle;
    Kind lastKind = Kind::TitlePage;
    QString lastFile;
    for (const auto& document : imported.documents) {
        const QString text = Manuscript::write(document.kind, document.paragraphs);
        QString name = document.title.trimmed().isEmpty()
            ? Manuscript::kindDisplayName(document.kind)
            : document.title.trimmed();
        // Otra versión del documento anterior.
        if (document.kind != Kind::TitlePage && !lastFile.isEmpty() && name == lastTitle
            && document.kind == lastKind) {
            pendingVersions.append({ lastFile, document });
            continue;
        }
        ProjectFolder::Document created;
        if (document.kind == Kind::TitlePage && !titlePageUsed) {
            titlePageUsed = true;
            if (!project.writeDocument(ProjectFolder::kTitlePageFile, text, &error)) {
                lost.append(name);
            }
            created = { ProjectFolder::kTitlePageFile, Kind::TitlePage, name, {} };
            documents.append(created);
        } else if (document.kind == imported.kind && !mainUsed) {
            mainUsed = true;
            if (!project.writeDocument(ProjectFolder::kTextFile, text, &error)) {
                lost.append(name);
            }
            created = { ProjectFolder::kTextFile, imported.kind, name, document.version };
            documents.append(created);
        } else {
            created = project.addDocument(document.kind, name, text, &error);
            if (!created.file.isEmpty()) {
                created.version = document.version.isEmpty() ? created.version : document.version;
                documents.append(created);
            } else {
                lost.append(name);
            }
        }
        lastTitle = name;
        lastKind = document.kind;
        lastFile = created.file;
        if (!document.color.isEmpty() && !created.file.isEmpty()) {
            colors.append({ created.file, document.color });
        }
        if (document.hidden && !hidden.contains(name)) {
            hidden.append(name);
        }
    }
    if (!titlePageUsed) {
        documents.prepend({ ProjectFolder::kTitlePageFile, Kind::TitlePage,
                            Manuscript::kindDisplayName(Kind::TitlePage), {} });
    }
    if (!mainUsed) {
        documents.append({ ProjectFolder::kTextFile, imported.kind,
                           Manuscript::kindDisplayName(imported.kind), {} });
    }
    if (!project.setDocuments(documents, &error)) {
        result.error = error;
        return result;
    }
    for (const auto& pending : std::as_const(pendingVersions)) {
        const auto& document = pending.document;
        const auto created = project.addVersion(
            pending.firstFile,
            document.version.isEmpty() ? project.nextVersion(pending.firstFile) : document.version,
            &error, false);
        if (created.file.isEmpty()
            || !project.writeDocument(created.file,
                                      Manuscript::write(document.kind, document.paragraphs),
                                      &error)) {
            result.notes.append(QObject::tr("No se pudo traer la versión %1 de «%2»: %3")
                                    .arg(document.version, document.title, error));
            continue;
        }
        if (!document.color.isEmpty()) {
            colors.append({ created.file, document.color });
        }
    }
    for (const auto& color : std::as_const(colors)) {
        project.setDocumentColor(color.file, color.color, &error);
    }
    for (const QString& name : std::as_const(hidden)) {
        project.setHidden(name, true, &error);
    }
    // La información del proyecto.
    if (!imported.tagline.isEmpty()) {
        project.setTagline(imported.tagline, &error);
    }
    if (!imported.logline.isEmpty()) {
        project.setLogline(imported.logline, &error);
    }
    if (!imported.cover.isEmpty()) {
        QBuffer buffer(&imported.cover);
        buffer.open(QIODevice::ReadOnly);
        const QByteArray format = QImageReader::imageFormat(&buffer);
        QTemporaryDir dir;
        const QString path = dir.filePath("poster." + (format.isEmpty() ? QByteArray("png") : format));
        QFile file(path);
        if (dir.isValid() && file.open(QIODevice::WriteOnly) && file.write(imported.cover) > 0) {
            file.close();
            if (!project.setCoverImage(path, &error)) {
                result.notes.append(QObject::tr("No se pudo poner el póster: %1").arg(error));
            }
        }
    }

    // Las fichas de la memoria.
    int failed = 0;
    for (const auto& entry : imported.memory) {
        // Dos fichas con el mismo nombre (o sin nombre) se traen las dos: «ROLÁN», «ROLÁN 2».
        const QString name = entry.name.trimmed().isEmpty() ? QObject::tr("SIN NOMBRE") : entry.name;
        ProjectFolder::Document created;
        for (int n = 1; n < 100 && created.file.isEmpty(); ++n) {
            created = project.addMemoryEntry(
                entry.folder, n == 1 ? name : QString("%1 %2").arg(name).arg(n), &error);
        }
        if (created.file.isEmpty() || !project.writeDocument(created.file, entry.markdown, &error)) {
            ++failed;
        }
    }
    if (failed > 0) {
        result.notes.append(
            QObject::tr("%1 fichas no se pudieron crear: %2").arg(failed).arg(error));
    }
    if (!lost.isEmpty()) {
        result.notes.prepend(QObject::tr("Atención: no se pudo escribir %1 (%2). El archivo "
                                         "original sigue completo.")
                                 .arg(lost.join(", "), error));
    }
    // Lo que STARC detectó solo y sobra (duplicados, nombres sin letras, fichas vacías que ningún
    // guion usa) se ordena con las mismas reglas que "Ordenar la memoria".
    if (!imported.memory.isEmpty()) {
        const auto plan = MemoryTidy::plan(project);
        if (!plan.isEmpty() && MemoryTidy::apply(project, plan, &error)) {
            result.notes.append(QObject::tr("Memoria ordenada: %1 fichas repetidas se juntaron y %2 "
                                            "vacías que ningún guion usa quedaron en _papelera.")
                                    .arg(plan.merges.size())
                                    .arg(plan.discards.size()));
        }
    }
    result.project = project;
    return result;
}

} // namespace Importer
