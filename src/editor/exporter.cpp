#include "exporter.h"

#include "editor/page_format.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTextBlockFormat>
#include <QTextCharFormat>

#include <memory>

namespace Exporter {

namespace {

/** Escribe de un solo golpe: o el archivo queda completo, o el que había sigue ahí. */
bool writeBytes(const QString& _path, const QByteArray& _bytes, QString* _error)
{
    QSaveFile file(_path);
    if (file.open(QIODevice::WriteOnly) && file.write(_bytes) == _bytes.size() && file.commit()) {
        return true;
    }
    if (_error) {
        *_error = QObject::tr("No se pudo escribir %1: %2").arg(_path, file.errorString());
    }
    return false;
}

bool writeText(const QString& _path, const QString& _text, QString* _error)
{
    return writeBytes(_path, _text.toUtf8(), _error);
}

bool writePdf(const QString& _path, const QVector<Part>& _parts,
              PageView::SceneNumbers _sceneNumbers, QString* _error)
{
    // Se arma en memoria y se escribe al final: con el disco lleno no queda un PDF a medias.
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    {
        QPdfWriter pdf(&buffer);
        pdf.setPageSize(QPageSize(QPageSize::Letter));
        pdf.setPageMargins(QMarginsF(0, 0, 0, 0));
        pdf.setResolution(72); // un punto del documento = un punto del PDF
        pdf.setCreator("Aula 122");
        pdf.setTitle(QFileInfo(_path).completeBaseName());
        QPainter painter;
        if (!painter.begin(&pdf)) {
            if (_error) {
                *_error = QObject::tr("No se pudo crear el PDF en %1.").arg(_path);
            }
            return false;
        }
        painter.setRenderHint(QPainter::TextAntialiasing);
        bool first = true;
        for (const auto& part : _parts) {
            PageView view;
            view.setSceneNumbers(_sceneNumbers);
            auto writer = view.reset(part.kind, part.fontFamily, {}, nullptr, part.fontSize);
            writer->setParagraphs(part.paragraphs, false);
            const int pages = view.layoutPageCount();
            for (int i = 0; i < pages; ++i) {
                if (!first) {
                    pdf.newPage();
                }
                first = false;
                view.paintPage(&painter, i);
            }
        }
        painter.end();
    }
    return writeBytes(_path, buffer.data(), _error);
}

int twips(qreal _points)
{
    return qRound(_points * 20);
}

QString xmlEscaped(const QString& _text)
{
    // Lo que XML no admite (caracteres de control, mitades de un par) deja un .docx que Word no
    // abre: se quita.
    QString clean;
    clean.reserve(_text.size());
    for (qsizetype i = 0; i < _text.size(); ++i) {
        const QChar c = _text.at(i);
        if (c.isHighSurrogate() && i + 1 < _text.size() && _text.at(i + 1).isLowSurrogate()) {
            clean += c;
            clean += _text.at(++i);
        } else if (!c.isSurrogate() && (c.unicode() >= 0x20 || c == '\t' || c == '\n')
                   && c.unicode() < 0xFFFE) {
            clean += c;
        }
    }
    return clean.toHtmlEscaped();
}

/** Un párrafo de WordprocessingML con el formato de su bloque (medidas en twips, 1/20 pt). */
QString docxParagraph(const Part& _part, const Manuscript::Paragraph& _paragraph,
                      bool _pageBreakBefore, bool _dual = false)
{
    using Manuscript::Block;
    auto block = PageFormat::blockFormat(_part.kind, _paragraph.type);
    PageFormat::applyAlign(_part.kind, _paragraph.type, _paragraph.align, block);
    if (_dual) {
        // En su columna: el nombre centrado; lo demás, a todo el ancho.
        block.setLeftMargin(0);
        block.setRightMargin(0);
        block.setAlignment(_paragraph.type == Block::Character ? Qt::AlignHCenter : Qt::AlignLeft);
    }
    const auto chars = PageFormat::charFormat(_part.kind, _paragraph.type, _part.fontFamily);

    QString pPr;
    if (_pageBreakBefore) {
        pPr += "<w:pageBreakBefore/>";
    }
    // Encabezado, personaje y paréntesis no se quedan solos al pie de la hoja.
    if (_part.kind == Manuscript::Kind::Screenplay
        && (_paragraph.type == Block::SceneHeading || _paragraph.type == Block::Character
            || _paragraph.type == Block::Parenthetical)) {
        pPr += "<w:keepNext/>";
    }
    QString spacing = QString("<w:spacing w:before=\"%1\" w:after=\"%2\"")
                          .arg(twips(block.topMargin()))
                          .arg(twips(block.bottomMargin()));
    if (block.lineHeightType() == QTextBlockFormat::FixedHeight) {
        spacing += QString(" w:line=\"%1\" w:lineRule=\"exact\"").arg(twips(block.lineHeight()));
    } else if (block.lineHeightType() == QTextBlockFormat::ProportionalHeight) {
        spacing += QString(" w:line=\"%1\" w:lineRule=\"auto\"")
                       .arg(qRound(240 * block.lineHeight() / 100.0));
    }
    pPr += spacing + "/>";
    pPr += QString("<w:ind w:left=\"%1\" w:right=\"%2\" w:firstLine=\"%3\"/>")
               .arg(twips(block.leftMargin()))
               .arg(twips(block.rightMargin()))
               .arg(twips(std::max<qreal>(0, block.textIndent())));
    const Qt::Alignment alignment = block.alignment();
    pPr += QString("<w:jc w:val=\"%1\"/>")
               .arg(alignment & Qt::AlignHCenter ? "center"
                    : alignment & Qt::AlignRight ? "right"
                    : alignment & Qt::AlignJustify ? "both"
                                                   : "left");

    // El formato del bloque más el énfasis propio del tramo (negrita, itálica, subrayado).
    const auto runProperties = [&](int _style) {
        QString rPr = QString("<w:rFonts w:ascii=\"%1\" w:hAnsi=\"%1\" w:cs=\"%1\"/>")
                          .arg(xmlEscaped(_part.fontFamily));
        if (chars.fontWeight() >= QFont::Bold || (_style & Manuscript::Bold)) {
            rPr += "<w:b/>";
        }
        if (chars.fontItalic() || (_style & Manuscript::Italic)) {
            rPr += "<w:i/>";
        }
        if (chars.fontCapitalization() == QFont::AllUppercase) {
            rPr += "<w:caps/>";
        }
        // El orden de los elementos es el del estándar: Word es estricto con él.
        rPr += QString("<w:sz w:val=\"%1\"/><w:szCs w:val=\"%1\"/>")
                   .arg(qRound(_part.fontSize * 2));
        if (chars.fontUnderline() || (_style & Manuscript::Underline)) {
            rPr += "<w:u w:val=\"single\"/>";
        }
        return rPr;
    };
    const QString rPr = runProperties(0);
    const auto run = [&](const QString& _text, int _style) {
        return _text.isEmpty()
            ? QString()
            : QString("<w:r><w:rPr>%1</w:rPr><w:t xml:space=\"preserve\">%2</w:t></w:r>")
                  .arg(runProperties(_style),
                       xmlEscaped(_text)
                           .replace(QChar(0x2028), "</w:t><w:br/><w:t xml:space=\"preserve\">")
                           .replace('\t', "</w:t><w:tab/><w:t xml:space=\"preserve\">"));
    };

    QString runs;
    int position = 0;
    for (const auto& span : _paragraph.spans) {
        runs += run(_paragraph.text.mid(position, span.start - position), 0);
        runs += run(_paragraph.text.mid(span.start, span.length), span.style);
        position = span.start + span.length;
    }
    runs += run(_paragraph.text.mid(position), 0);
    return QString("<w:p><w:pPr>%1<w:rPr>%2</w:rPr></w:pPr>%3</w:p>").arg(pPr, rPr, runs);
}

/** Un diálogo dual: una tabla sin líneas de dos columnas, que no se parte entre dos hojas. */
QString docxDual(const Part& _part, const Manuscript::DualPair& _pair)
{
    const int column = twips(PageFormat::kDualColumn);
    const int gap = twips(PageFormat::kDualRight - PageFormat::kDualColumn);
    const auto cell = [&](int _width, int _from, int _to) {
        QString text;
        for (int i = _from; i < _to; ++i) {
            text += docxParagraph(_part, _part.paragraphs.at(i), false, true);
        }
        return QString("<w:tc><w:tcPr><w:tcW w:w=\"%1\" w:type=\"dxa\"/></w:tcPr>%2</w:tc>")
            .arg(_width)
            .arg(text.isEmpty() ? QStringLiteral("<w:p/>") : text);
    };
    return QString("<w:tbl><w:tblPr><w:tblW w:w=\"%1\" w:type=\"dxa\"/><w:tblInd w:w=\"0\" w:type=\"dxa\"/>"
                   "<w:tblLayout w:type=\"fixed\"/><w:tblCellMar><w:left w:w=\"0\" w:type=\"dxa\"/>"
                   "<w:right w:w=\"0\" w:type=\"dxa\"/></w:tblCellMar></w:tblPr>"
                   "<w:tblGrid><w:gridCol w:w=\"%2\"/><w:gridCol w:w=\"%3\"/><w:gridCol w:w=\"%2\"/></w:tblGrid>"
                   "<w:tr><w:trPr><w:cantSplit/></w:trPr>")
               .arg(2 * column + gap)
               .arg(column)
               .arg(gap)
        + cell(column, _pair.left, _pair.right) + cell(gap, 0, 0) + cell(column, _pair.right, _pair.end)
        + "</w:tr></w:tbl>";
}

/** Las medidas de la hoja de una parte: carta y los márgenes de su tipo. */
QString docxSection(Manuscript::Kind _kind, bool _numbered, bool _last)
{
    const QSizeF page = PageFormat::pageSize();
    const QMarginsF margins = PageFormat::pageMargins(_kind);
    QString section = "<w:sectPr>";
    if (_numbered) {
        // Número de página arriba a la derecha desde la segunda hoja, como en el editor.
        section += "<w:headerReference w:type=\"default\" r:id=\"rIdNumero\"/>";
    }
    section += QString("<w:pgSz w:w=\"%1\" w:h=\"%2\"/>"
                       "<w:pgMar w:top=\"%3\" w:right=\"%4\" w:bottom=\"%5\" w:left=\"%6\""
                       " w:header=\"%7\" w:footer=\"720\" w:gutter=\"0\"/>")
                   .arg(twips(page.width()))
                   .arg(twips(page.height()))
                   .arg(twips(margins.top()))
                   .arg(twips(margins.right()))
                   .arg(twips(margins.bottom()))
                   .arg(twips(margins.left()))
                   .arg(twips(margins.top() / 2));
    section += QString(_numbered ? "<w:pgNumType w:start=\"1\"/>" : "") + "<w:titlePg/></w:sectPr>";
    return _last ? section : "<w:p><w:pPr>" + section + "</w:pPr></w:p>";
}

QString docxDocument(const QVector<Part>& _parts)
{
    QString body;
    for (int p = 0; p < _parts.size(); ++p) {
        const auto& part = _parts.at(p);
        const bool numbered = part.kind == Manuscript::Kind::Screenplay;
        const auto pairs = numbered ? Manuscript::dualPairs(part.paragraphs) : QVector<Manuscript::DualPair>();
        int nextPair = 0;
        for (int i = 0; i < part.paragraphs.size(); ++i) {
            if (nextPair < pairs.size() && pairs.at(nextPair).left == i) {
                body += docxDual(part, pairs.at(nextPair));
                i = pairs.at(nextPair).end - 1;
                ++nextPair;
                continue;
            }
            body += docxParagraph(part, part.paragraphs.at(i), false);
        }
        if (part.paragraphs.isEmpty()) {
            body += "<w:p/>";
        }
        body += docxSection(part.kind, numbered, p == _parts.size() - 1);
    }
    return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
           "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\""
           " xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
           "<w:body>"
        + body + "</w:body></w:document>";
}

QString docxHeader(const QString& _fontFamily)
{
    return QString("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                   "<w:hdr xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
                   "<w:p><w:pPr><w:jc w:val=\"right\"/></w:pPr>"
                   "<w:r><w:rPr><w:rFonts w:ascii=\"%1\" w:hAnsi=\"%1\"/><w:sz w:val=\"24\"/></w:rPr>"
                   "<w:fldChar w:fldCharType=\"begin\"/></w:r>"
                   "<w:r><w:instrText xml:space=\"preserve\"> PAGE </w:instrText></w:r>"
                   "<w:r><w:fldChar w:fldCharType=\"separate\"/></w:r>"
                   "<w:r><w:rPr><w:rFonts w:ascii=\"%1\" w:hAnsi=\"%1\"/><w:sz w:val=\"24\"/></w:rPr>"
                   "<w:t>2</w:t></w:r>"
                   "<w:r><w:fldChar w:fldCharType=\"end\"/></w:r>"
                   "<w:r><w:rPr><w:rFonts w:ascii=\"%1\" w:hAnsi=\"%1\"/><w:sz w:val=\"24\"/></w:rPr>"
                   "<w:t>.</w:t></w:r></w:p></w:hdr>")
        .arg(xmlEscaped(_fontFamily));
}

bool writeWord(const QString& _path, const QVector<Part>& _parts, QString* _error)
{
    QTemporaryDir temporary;
    if (!temporary.isValid()) {
        if (_error) {
            *_error = QObject::tr("No se pudo preparar el archivo de Word.");
        }
        return false;
    }
    QString font = "Courier New";
    for (const auto& part : _parts) {
        if (part.kind != Manuscript::Kind::TitlePage) {
            font = part.fontFamily;
        }
    }
    QDir root(temporary.path());
    root.mkpath("_rels");
    root.mkpath("word/_rels");
    const QList<QPair<QString, QString>> files = {
        { "[Content_Types].xml",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
          "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
          "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
          "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
          "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
          "<Override PartName=\"/word/header1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.header+xml\"/>"
          "</Types>" },
        { "_rels/.rels",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
          "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
          "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
          "</Relationships>" },
        { "word/_rels/document.xml.rels",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
          "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
          "<Relationship Id=\"rIdNumero\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/header\" Target=\"header1.xml\"/>"
          "</Relationships>" },
        { "word/document.xml", docxDocument(_parts) },
        { "word/header1.xml", docxHeader(font) },
    };
    for (const auto& file : files) {
        if (!writeText(root.filePath(file.first), file.second, _error)) {
            return false;
        }
    }
    const QString target = root.filePath("documento.docx");
    QProcess zip;
    zip.setWorkingDirectory(root.path());
    zip.start("/usr/bin/zip", { "-q", "-X", "-r", target, "[Content_Types].xml", "_rels", "word" });
    if (!zip.waitForFinished(60000) || zip.exitCode() != 0 || !QFile::exists(target)) {
        if (_error) {
            *_error = QObject::tr("No se pudo armar el archivo de Word: %1")
                          .arg(QString::fromUtf8(zip.readAllStandardError()).trimmed());
        }
        return false;
    }
    QFile built(target);
    const QByteArray bytes = built.open(QIODevice::ReadOnly) ? built.readAll() : QByteArray();
    if (bytes.isEmpty()) {
        if (_error) {
            *_error = QObject::tr("No se pudo armar el archivo de Word: %1").arg(built.errorString());
        }
        return false;
    }
    return writeBytes(_path, bytes, _error);
}

} // namespace

QString extension(Format _format)
{
    switch (_format) {
    case Format::Pdf:
        return "pdf";
    case Format::Word:
        return "docx";
    case Format::Fountain:
        return "fountain";
    case Format::Markdown:
        break;
    }
    return "md";
}

QString displayName(Format _format)
{
    switch (_format) {
    case Format::Pdf:
        return QObject::tr("PDF");
    case Format::Word:
        return QObject::tr("Word (.docx)");
    case Format::Fountain:
        return QObject::tr("Fountain");
    case Format::Markdown:
        break;
    }
    return QObject::tr("Markdown (.md)");
}

QString fountainTitlePage(const QVector<Manuscript::Paragraph>& _titlePage)
{
    QStringList keys;
    QStringList contact;
    bool afterCredit = false;
    for (const auto& paragraph : _titlePage) {
        const QString text = paragraph.text.simplified();
        if (text.isEmpty()) {
            continue;
        }
        if (paragraph.type == Manuscript::Block::TitleMain) {
            keys.append("Title: " + text);
        } else if (Manuscript::isCreditLine(text) && paragraph.type != Manuscript::Block::TitleLeft) {
            keys.append("Credit: " + text);
            afterCredit = true;
        } else if (Manuscript::isVersionLine(text)) {
            keys.append("Draft date: " + text);
        } else if (afterCredit && paragraph.type == Manuscript::Block::TitleCenter) {
            keys.append("Author: " + text);
            afterCredit = false;
        } else {
            contact.append(text);
        }
    }
    if (!contact.isEmpty()) {
        keys.append("Contact:");
        for (const QString& line : contact) {
            keys.append("    " + line);
        }
    }
    return keys.isEmpty() ? QString() : keys.join('\n') + "\n\n";
}

bool write(Format _format, const QString& _path, const QVector<Part>& _parts,
           PageView::SceneNumbers _sceneNumbers, QString* _error)
{
    if (_parts.isEmpty()) {
        if (_error) {
            *_error = QObject::tr("No hay nada que exportar.");
        }
        return false;
    }
    switch (_format) {
    case Format::Pdf:
        return writePdf(_path, _parts, _sceneNumbers, _error);
    case Format::Word:
        return writeWord(_path, _parts, _error);
    case Format::Fountain: {
        QString text;
        for (const auto& part : _parts) {
            text += part.kind == Manuscript::Kind::TitlePage
                ? fountainTitlePage(part.paragraphs)
                : Manuscript::write(part.kind, part.paragraphs);
        }
        return writeText(_path, text, _error);
    }
    case Format::Markdown:
        break;
    }
    // Markdown: los documentos mismos, uno tras otro separados por una raya (la portada de Aula
    // no es Markdown común).
    QStringList texts;
    for (const auto& part : _parts) {
        if (part.kind != Manuscript::Kind::TitlePage) {
            texts.append(Manuscript::write(part.kind, part.paragraphs).trimmed());
        }
    }
    return writeText(_path, texts.join("\n\n---\n\n") + '\n', _error);
}

} // namespace Exporter
