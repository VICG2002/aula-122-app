#include "manuscript.h"

#include <QObject>
#include <QRegularExpression>

#include <algorithm>

namespace Manuscript {

namespace {

// --- Fountain ----------------------------------------------------------------------------------
//
// Marcas propias, porque Fountain no tiene equivalente:
//   "+TEXTO"   plano (Shot). Otros lectores de Fountain lo verán como acción que empieza con "+".
//   "@" solo   diálogo o acotación sin personaje arriba: los renglones que siguen son diálogo.
//              Otros lectores verán un diálogo con el nombre en blanco.
// Todo lo demás es Fountain estándar: "." fuerza encabezado, "!" fuerza acción, "@" fuerza
// personaje y ">" fuerza transición.

bool isSceneHeading(const QString& _line)
{
    // Casi ningún renglón lo es: con la primera letra basta para descartarlo.
    const auto first = std::find_if(_line.cbegin(), _line.cend(),
                                    [](QChar _c) { return !_c.isSpace(); });
    if (first == _line.cend() || (first->toUpper() != 'I' && first->toUpper() != 'E')) {
        return false;
    }
    static const QRegularExpression kHeading(
        R"(^(INT\.?/EXT|EXT\.?/INT|INT|EXT|EST|I/E)(\.|\s))",
        QRegularExpression::CaseInsensitiveOption);
    return kHeading.match(_line.trimmed()).hasMatch();
}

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

bool startsWithMarker(const QString& _line)
{
    static const QString kMarkers = ".!@>#=~[+";
    return !_line.isEmpty() && kMarkers.contains(_line.at(0));
}

/** ¿Este renglón, al principio de un grupo, se leería como nombre de personaje? */
bool isCharacterCue(const QString& _line)
{
    QString name = _line.trimmed();
    if (name.endsWith('^')) {
        name.chop(1);
    }
    name = name.section('(', 0, 0).trimmed();
    return isUpper(name) && !startsWithMarker(name) && !isSceneHeading(name);
}

bool isTransitionCue(const QString& _line)
{
    const QString line = _line.trimmed();
    return line.endsWith("TO:") && isUpper(line);
}

/** "!(" o "!!…(" dentro de un diálogo: el primer "!" es marca, no texto. */
bool isForcedDialogue(const QString& _line)
{
    qsizetype at = 0;
    while (at < _line.size() && _line.at(at) == '!') {
        ++at;
    }
    return at > 0 && at < _line.size() && _line.at(at) == '(';
}

QVector<Paragraph> parseFountain(const QString& _text)
{
    QString text = _text;
    text.remove('\r');
    const QStringList lines = text.split('\n');
    const int count = lines.size();
    auto isBlank = [&lines, count](int _index) {
        return _index < 0 || _index >= count || lines.at(_index).trimmed().isEmpty();
    };

    QVector<Paragraph> result;
    int blanks = 0;
    for (int i = 0; i < count; ++i) {
        if (isBlank(i)) {
            ++blanks;
            continue;
        }
        // Cada renglón en blanco de más es un párrafo vacío que se dejó a propósito.
        if (!result.isEmpty()) {
            for (int k = 1; k < blanks; ++k) {
                result.append({ Block::Action, QString() });
            }
        }
        blanks = 0;
        QString line = lines.at(i);
        while (line.endsWith(' ') || line.endsWith('\t')) {
            line.chop(1);
        }
        const bool groupStart = isBlank(i - 1);
        const bool nextBlank = isBlank(i + 1);

        if (!groupStart) {
            result.append({ Block::Action, line });
            continue;
        }

        if (line.startsWith('+')) {
            result.append({ Block::Shot, line.mid(1).trimmed() });
        } else if (line.startsWith('!')) {
            result.append({ Block::Action, line.mid(1) });
        } else if (line.startsWith('.') && !line.startsWith("..")) {
            result.append({ Block::SceneHeading, line.mid(1).trimmed() });
        } else if (line.startsWith('>') && !line.endsWith('<')) {
            result.append({ Block::Transition, line.mid(1).trimmed() });
        } else if (isSceneHeading(line)) {
            result.append({ Block::SceneHeading, line.trimmed() });
        } else if (nextBlank && !line.startsWith('@') && isTransitionCue(line)) {
            result.append({ Block::Transition, line.trimmed() });
        } else if (line.startsWith('@') || (!nextBlank && isCharacterCue(line))) {
            const QString name = line.startsWith('@') ? line.mid(1) : line;
            QString who = name.trimmed();
            const bool dual = who.size() > 1 && who.endsWith('^') && !who.endsWith("\\^");
            if (dual) {
                who = who.chopped(1).trimmed();
            }
            if (who.endsWith("\\^")) { // un «^» del propio nombre
                who.remove(who.size() - 2, 1);
            }
            if (!who.isEmpty()) {
                Paragraph character{ Block::Character, who };
                character.dual = dual;
                result.append(character);
            }
            // El diálogo sigue hasta la siguiente línea en blanco.
            while (!isBlank(i + 1)) {
                ++i;
                const QString speech = lines.at(i).trimmed();
                if (isForcedDialogue(speech)) {
                    result.append({ Block::Dialogue, speech.mid(1) });
                    continue;
                }
                result.append(
                    { speech.startsWith('(') ? Block::Parenthetical : Block::Dialogue, speech });
            }
        } else {
            result.append({ Block::Action, line });
        }
    }
    return result;
}

QString writeFountain(const QVector<Paragraph>& _paragraphs)
{
    // Un párrafo vacío entre dos con texto (doble Intro) es un renglón en blanco más en el .md.
    // Al principio y al final no se guardan.
    QVector<Paragraph> paragraphs;
    QVector<int> gaps; // párrafos vacíos antes de cada uno
    int pending = 0;
    for (const auto& paragraph : _paragraphs) {
        if (paragraph.text.trimmed().isEmpty()) {
            ++pending;
            continue;
        }
        gaps.append(paragraphs.isEmpty() ? 0 : pending);
        paragraphs.append(paragraph);
        pending = 0;
    }

    QStringList out;
    bool speaking = false; // hay un personaje arriba: sin él, un diálogo suelto no es diálogo
    for (int i = 0; i < paragraphs.size(); ++i) {
        const auto& paragraph = paragraphs.at(i);
        const QString text = paragraph.text;
        const QString trimmed = text.trimmed();
        const bool speech
            = paragraph.type == Block::Parenthetical || paragraph.type == Block::Dialogue;
        if (gaps.at(i) > 0) {
            speaking = false; // un renglón en blanco corta el diálogo
        }
        if (!(speech && speaking) && !out.isEmpty()) {
            out.append(QString());
        }
        for (int k = 0; k < gaps.at(i); ++k) {
            out.append(QString());
        }
        if (speech && !speaking) {
            out.append("@"); // sin personaje arriba: conserva su tipo al reabrir
        }
        const bool inDialogue = speech;

        QString line;
        switch (paragraph.type) {
        case Block::SceneHeading: {
            const QString upper = trimmed.toUpper();
            // Un encabezado que empieza con punto no tiene marca posible: queda como acción.
            line = upper.startsWith('.') ? "!" + upper
                : isSceneHeading(upper)  ? upper
                                         : "." + upper;
            break;
        }
        case Block::Character: {
            const QString upper = trimmed.toUpper();
            const bool speechFollows = i + 1 < paragraphs.size() && gaps.at(i + 1) == 0
                && (paragraphs.at(i + 1).type == Block::Parenthetical
                    || paragraphs.at(i + 1).type == Block::Dialogue);
            line = speechFollows && isCharacterCue(upper) && !isTransitionCue(upper)
                ? upper
                : "@" + upper;
            if (line.endsWith('^')) {
                line.insert(line.size() - 1, '\\');
            }
            if (paragraph.dual) {
                line += " ^";
            }
            break;
        }
        case Block::Parenthetical: {
            QString wrapped = trimmed;
            if (!wrapped.startsWith('(')) {
                wrapped.prepend('(');
            }
            if (!wrapped.endsWith(')')) {
                wrapped.append(')');
            }
            line = inDialogue ? wrapped : "!" + wrapped;
            break;
        }
        case Block::Dialogue:
            // «(ríe) No puede ser.» es diálogo, no acotación: lleva "!" delante.
            line = inDialogue && !trimmed.startsWith('(') && !isForcedDialogue(trimmed)
                ? trimmed
                : "!" + trimmed;
            break;
        case Block::Transition: {
            const QString upper = trimmed.toUpper();
            line = isTransitionCue(upper) && !startsWithMarker(upper) ? upper
                : upper.endsWith('<')     ? "!" + upper
                                          : ">" + upper;
            break;
        }
        case Block::Shot:
            line = "+" + trimmed.toUpper();
            break;
        case Block::Action:
        default: {
            // Una acción que se leería como otra cosa lleva "!" delante.
            const bool ambiguous = startsWithMarker(text) || isSceneHeading(text)
                || isTransitionCue(text) || text.startsWith(' ');
            line = ambiguous ? "!" + text : text;
            break;
        }
        }
        out.append(line);
        speaking = inDialogue || paragraph.type == Block::Character;
    }
    return out.isEmpty() ? QString() : out.join('\n') + '\n';
}

/** "\\#", "\\\\#"…: la primera barra es marca, no texto. También "\\>" y "\\<<" (alineación). */
bool isEscapedHash(const QString& _line)
{
    qsizetype at = 0;
    while (at < _line.size() && _line.at(at) == '\\') {
        ++at;
    }
    return at > 0 && at < _line.size()
        && (_line.at(at) == '#' || _line.at(at) == '>' || _line.mid(at, 2) == "<<");
}

/** ¿Se leería este texto como marca (título, alineación) si no se escapara? */
bool needsEscape(const QString& _text)
{
    // Solo lo que de verdad se leería distinto: "> cita" sin "<" al final sigue igual.
    return _text.startsWith('#') || _text.startsWith(">>") || _text.startsWith("<<")
        || (_text.startsWith('>') && _text.endsWith('<')) || isEscapedHash(_text);
}

/** Quita la marca de alineación de un renglón de novela o poema ("> x <", ">> x", "<< x"). */
Align takeAlign(QString& _text)
{
    if (_text.startsWith(">>")) {
        _text = _text.mid(2).trimmed();
        return Align::Right;
    }
    if (_text.startsWith('>') && _text.endsWith('<') && _text.size() >= 2 && !_text.endsWith("\\<")) {
        _text = _text.mid(1, _text.size() - 2).trimmed();
        return Align::Center;
    }
    if (_text.startsWith("<<")) {
        _text = _text.mid(2).trimmed();
        return Align::Left;
    }
    return Align::Natural;
}

/** Lo contrario: el renglón ya escrito con su marca de alineación. */
QString withAlign(Kind _kind, const Paragraph& _paragraph, const QString& _line)
{
    const Align natural = naturalAlign(_kind, _paragraph.type);
    if (_paragraph.align == Align::Natural || _paragraph.align == natural) {
        return _line;
    }
    switch (_paragraph.align) {
    case Align::Center:
        return "> " + _line + " <";
    case Align::Right:
        return ">> " + _line;
    case Align::Left:
        return "<< " + _line;
    case Align::Natural:
        break;
    }
    return _line;
}

/** Un párrafo leído con su alineación: Natural si es la de su tipo. */
Paragraph aligned(Kind _kind, Paragraph _paragraph, Align _align)
{
    _paragraph.align = _align == naturalAlign(_kind, _paragraph.type) ? Align::Natural : _align;
    return _paragraph;
}

// --- Novela ------------------------------------------------------------------------------------

// Un párrafo vacío entre dos con texto es un renglón en blanco que el autor dejó a propósito (doble Intro):
// cada uno suma un renglón en blanco más al separador ("A\n\n\nB" = A, vacío, B). Al principio y al
// final no se guardan.

QVector<Paragraph> parseNovel(const QString& _text)
{
    QString text = _text;
    text.remove('\r');
    QVector<Paragraph> result;
    QStringList chunk;
    int blanks = 0;
    auto flush = [&result, &chunk] {
        if (chunk.isEmpty()) {
            return;
        }
        QString joined = chunk.join(' ').trimmed();
        chunk.clear();
        const Align align = takeAlign(joined);
        if (joined.startsWith('#')) {
            QString heading = joined;
            while (heading.startsWith('#')) {
                heading.remove(0, 1);
            }
            result.append(aligned(Kind::Novel, { Block::Heading, heading.trimmed() }, align));
        } else if (isEscapedHash(joined)) {
            result.append(aligned(Kind::Novel, { Block::Paragraph, joined.mid(1) }, align));
        } else {
            result.append(aligned(Kind::Novel, { Block::Paragraph, joined }, align));
        }
    };
    for (const QString& line : text.split('\n')) {
        if (line.trimmed().isEmpty()) {
            flush();
            ++blanks;
            continue;
        }
        if (blanks > 0 && !result.isEmpty()) {
            for (int i = 1; i < blanks; ++i) {
                result.append({ Block::Paragraph, QString() });
            }
        }
        blanks = 0;
        chunk.append(line.trimmed());
    }
    flush();
    return result;
}

QString writeNovel(const QVector<Paragraph>& _paragraphs)
{
    QString out;
    int pending = 0; // párrafos vacíos desde el último con texto
    for (const auto& paragraph : _paragraphs) {
        const QString text = paragraph.text.trimmed();
        if (text.isEmpty()) {
            ++pending;
            continue;
        }
        if (!out.isEmpty()) {
            out += QString(2 + pending, '\n');
        }
        pending = 0;
        if (paragraph.type == Block::Heading) {
            out += withAlign(Kind::Novel, paragraph, "# " + text);
        } else {
            out += withAlign(Kind::Novel, paragraph, needsEscape(text) ? "\\" + text : text);
        }
    }
    return out.isEmpty() ? QString() : out + '\n';
}

// --- Poema -------------------------------------------------------------------------------------

QVector<Paragraph> parsePoem(const QString& _text)
{
    QString text = _text;
    text.remove('\r');
    if (text.endsWith('\n')) {
        text.chop(1);
    }
    if (text.isEmpty()) {
        return {};
    }
    QVector<Paragraph> result;
    for (QString line : text.split('\n')) {
        const Align align = takeAlign(line);
        if (line.startsWith("# ")) {
            result.append(aligned(Kind::Poem, { Block::Heading, line.mid(2) }, align));
        } else if (isEscapedHash(line)) {
            result.append(aligned(Kind::Poem, { Block::Verse, line.mid(1) }, align));
        } else {
            result.append(aligned(Kind::Poem, { Block::Verse, line }, align));
        }
    }
    return result;
}

QString writePoem(const QVector<Paragraph>& _paragraphs)
{
    QStringList out;
    for (const auto& paragraph : _paragraphs) {
        if (paragraph.type == Block::Heading) {
            out.append(withAlign(Kind::Poem, paragraph, "# " + paragraph.text));
        } else if (paragraph.text.isEmpty()) {
            out.append(QString()); // el blanco entre estrofas no lleva marca
        } else {
            out.append(withAlign(Kind::Poem, paragraph,
                                 needsEscape(paragraph.text) ? "\\" + paragraph.text : paragraph.text));
        }
    }
    if (out.isEmpty() || (out.size() == 1 && out.first().isEmpty())) {
        return {};
    }
    return out.join('\n') + '\n';
}

// --- Portada -----------------------------------------------------------------------------------

QVector<Paragraph> parseTitlePage(const QString& _text)
{
    QString text = _text;
    text.remove('\r');
    if (text.endsWith('\n')) {
        text.chop(1);
    }
    if (text.isEmpty()) {
        return {};
    }
    QVector<Paragraph> result;
    for (const auto& line : text.split('\n')) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith("# ") || trimmed == "#") {
            result.append({ Block::TitleMain, trimmed.mid(1).trimmed() });
        } else if (trimmed.startsWith('>') && trimmed.endsWith('<') && trimmed.size() >= 2
            && !trimmed.startsWith(">>")) {
            result.append({ Block::TitleCenter, trimmed.mid(1, trimmed.size() - 2).trimmed() });
        } else if (trimmed.startsWith(">>")) {
            result.append({ Block::TitleRight, trimmed.mid(2).trimmed() });
        } else if (line.startsWith('\\')) {
            result.append({ Block::TitleLeft, line.mid(1) });
        } else {
            result.append({ Block::TitleLeft, line });
        }
    }
    return result;
}

QString writeTitlePage(const QVector<Paragraph>& _paragraphs)
{
    QStringList out;
    for (const auto& paragraph : _paragraphs) {
        const QString text = paragraph.text.trimmed();
        switch (paragraph.type) {
        case Block::TitleCenter:
            out.append(text.isEmpty() ? QString() : "> " + text + " <");
            break;
        case Block::TitleRight:
            out.append(text.isEmpty() ? QString() : ">> " + text);
            break;
        case Block::TitleMain:
            out.append(text.isEmpty() ? QString() : "# " + text);
            break;
        default:
            out.append(paragraph.text.startsWith('>') || paragraph.text.startsWith('\\')
                               || paragraph.text.trimmed().startsWith('#')
                           ? "\\" + paragraph.text
                           : paragraph.text);
            break;
        }
    }
    // Los renglones vacíos del final no ocupan nada en la hoja.
    while (!out.isEmpty() && out.last().trimmed().isEmpty()) {
        out.removeLast();
    }
    return out.isEmpty() ? QString() : out.join('\n') + '\n';
}

} // namespace

QVector<Paragraph> titlePageTemplate(const QString& _title, Kind _projectKind,
                                     const QString& _version, const QString& _author)
{
    QVector<Paragraph> page;
    auto blank = [&page](int _count) {
        for (int i = 0; i < _count; ++i) {
            page.append({ Block::TitleLeft, QString() });
        }
    };
    blank(17);
    page.append({ Block::TitleMain, _title.toUpper() });
    blank(2);
    page.append({ Block::TitleCenter,
                  _projectKind == Kind::Screenplay ? QObject::tr("Escrito por")
                                                   : QObject::tr("de") });
    blank(1);
    page.append({ Block::TitleCenter, _author.simplified() });
    if (!_version.isEmpty()) {
        blank(2);
        page.append({ Block::TitleCenter, _version });
    }
    return page;
}

bool isVersionLine(const QString& _text)
{
    static const QRegularExpression version(
        R"(^\s*(v|versi[oó]n)\s*\.?\s*\d+(\.\d+)*\s*$)",
        QRegularExpression::CaseInsensitiveOption);
    return version.match(_text).hasMatch();
}

QString versionIn(const QVector<Paragraph>& _titlePage)
{
    for (const auto& paragraph : _titlePage) {
        if (isVersionLine(paragraph.text)) {
            return paragraph.text.trimmed();
        }
    }
    return {};
}

QVector<Paragraph> withVersion(QVector<Paragraph> _titlePage, const QString& _version)
{
    for (auto& paragraph : _titlePage) {
        if (isVersionLine(paragraph.text)) {
            paragraph.text = _version;
            return _titlePage;
        }
    }
    // Sin renglón de versión: va centrado debajo del último texto centrado (el crédito).
    int at = -1;
    for (int i = 0; i < _titlePage.size(); ++i) {
        if (_titlePage.at(i).type == Block::TitleCenter && !_titlePage.at(i).text.trimmed().isEmpty()) {
            at = i;
        }
    }
    if (at < 0) {
        _titlePage.append({ Block::TitleCenter, QString() });
        _titlePage.append({ Block::TitleCenter, _version });
        return _titlePage;
    }
    // Saltar el renglón del autor si viene justo después del crédito.
    if (at + 2 < _titlePage.size() && _titlePage.at(at + 1).text.trimmed().isEmpty()
        && _titlePage.at(at + 2).type == Block::TitleCenter) {
        at += 2;
    }
    _titlePage.insert(at + 1, { Block::TitleCenter, QString() });
    _titlePage.insert(at + 2, { Block::TitleCenter, _version });
    return _titlePage;
}

bool isCreditLine(const QString& _text)
{
    static const QRegularExpression credit(
        R"(^\s*(escrito\s+por|escrita\s+por|guion\s+de|guión\s+de|guion\s+por|guión\s+por|de|por|)"
        R"(una\s+novela\s+de|novela\s+de|un\s+poemario\s+de|poemas?\s+de|un\s+ensayo\s+de|)"
        R"(written\s+by|by)\s*:?\s*$)",
        QRegularExpression::CaseInsensitiveOption);
    return credit.match(_text).hasMatch();
}

QString authorOf(const QVector<Paragraph>& _titlePage)
{
    for (int i = 0; i < _titlePage.size(); ++i) {
        if (_titlePage.at(i).type == Block::TitleLeft || !isCreditLine(_titlePage.at(i).text)) {
            continue;
        }
        // El primer centrado después del crédito, saltando a lo más un renglón en blanco.
        for (int j = i + 1; j < std::min<int>(i + 3, _titlePage.size()); ++j) {
            const auto& paragraph = _titlePage.at(j);
            if (paragraph.type == Block::TitleCenter && !isVersionLine(paragraph.text)) {
                return paragraph.text.simplified();
            }
            if (!(paragraph.type == Block::TitleLeft && paragraph.text.trimmed().isEmpty())) {
                break;
            }
        }
        return {};
    }
    return {};
}

QVector<Paragraph> withAuthor(QVector<Paragraph> _titlePage, const QString& _author,
                              const QString& _previous)
{
    const QString author = _author.simplified();
    int credit = -1;
    for (int i = 0; i < _titlePage.size(); ++i) {
        if (_titlePage.at(i).type != Block::TitleLeft && isCreditLine(_titlePage.at(i).text)) {
            credit = i;
            break;
        }
    }
    if (credit < 0 || author.isEmpty()) {
        return _titlePage;
    }
    // Lo que sigue al crédito: un renglón en blanco y luego, centrado, el autor. Un renglón
    // centrado vacío se guarda como renglón en blanco, así que el hueco del autor puede ser
    // el segundo blanco: se ocupa ese, sin mover lo de abajo (la versión).
    const auto isBlank = [&_titlePage](int _at) {
        return _at < _titlePage.size() && _titlePage.at(_at).type == Block::TitleLeft
            && _titlePage.at(_at).text.trimmed().isEmpty();
    };
    const auto isAuthorLine = [&_titlePage](int _at) {
        return _at < _titlePage.size() && _titlePage.at(_at).type == Block::TitleCenter
            && !isVersionLine(_titlePage.at(_at).text);
    };
    const auto fill = [&](int _at) {
        const QString current = _titlePage.at(_at).text.simplified();
        if (current.isEmpty()
            || (!_previous.simplified().isEmpty() && current == _previous.simplified())) {
            _titlePage[_at].text = author;
        }
    };
    const int next = credit + 1;
    if (isAuthorLine(next)) {
        fill(next);
    } else if (isBlank(next) && isAuthorLine(next + 1)) {
        fill(next + 1);
    } else if (isBlank(next) && isBlank(next + 1)) {
        _titlePage[next + 1] = { Block::TitleCenter, author };
    } else if (isBlank(next)) {
        _titlePage.insert(next + 1, { Block::TitleCenter, author });
        _titlePage.insert(next + 2, { Block::TitleLeft, QString() });
    } else {
        _titlePage.insert(next, { Block::TitleLeft, QString() });
        _titlePage.insert(next + 1, { Block::TitleCenter, author });
    }
    return _titlePage;
}

Align naturalAlign(Kind _kind, Block _block)
{
    if ((_kind == Kind::Novel || _kind == Kind::Poem) && _block == Block::Heading) {
        return Align::Center;
    }
    return Align::Left;
}

Kind kindFromString(const QString& _value)
{
    const QString value = _value.trimmed().toLower();
    if (value == "guion" || value == "guión") {
        return Kind::Screenplay;
    }
    if (value == "poema") {
        return Kind::Poem;
    }
    if (value == "portada") {
        return Kind::TitlePage;
    }
    if (value == "pdf") {
        return Kind::Pdf;
    }
    return Kind::Novel;
}

QString kindToString(Kind _kind)
{
    switch (_kind) {
    case Kind::Screenplay:
        return "guion";
    case Kind::Poem:
        return "poema";
    case Kind::TitlePage:
        return "portada";
    case Kind::Pdf:
        return "pdf";
    case Kind::Novel:
        break;
    }
    return "novela";
}

QString kindDisplayName(Kind _kind)
{
    switch (_kind) {
    case Kind::Screenplay:
        return QObject::tr("Guion");
    case Kind::Poem:
        return QObject::tr("Poema");
    case Kind::TitlePage:
        return QObject::tr("Página de título");
    case Kind::Pdf:
        return QObject::tr("PDF");
    case Kind::Novel:
        break;
    }
    return QObject::tr("Novela/Ensayo");
}

QString defaultFontFamily(Kind _kind)
{
    return _kind == Kind::Screenplay || _kind == Kind::TitlePage ? "Courier New"
                                                                  : "Times New Roman";
}

QVector<Block> blocksOf(Kind _kind)
{
    switch (_kind) {
    case Kind::Screenplay:
        return { Block::SceneHeading, Block::Action,     Block::Character, Block::Parenthetical,
                 Block::Dialogue,     Block::Transition, Block::Shot };
    case Kind::TitlePage:
        return { Block::TitleMain, Block::TitleLeft, Block::TitleCenter, Block::TitleRight };
    case Kind::Poem:
        return { Block::Verse, Block::Heading };
    case Kind::Novel:
        return { Block::Paragraph, Block::Heading };
    case Kind::Pdf:
        break;
    }
    return {};
}

Block defaultBlock(Kind _kind)
{
    switch (_kind) {
    case Kind::Screenplay:
        return Block::SceneHeading;
    case Kind::Poem:
        return Block::Verse;
    case Kind::TitlePage:
        return Block::TitleLeft;
    case Kind::Pdf:
    case Kind::Novel:
        break;
    }
    return Block::Paragraph;
}

QString blockDisplayName(Block _block)
{
    switch (_block) {
    case Block::Paragraph:
        return QObject::tr("Párrafo");
    case Block::Heading:
        return QObject::tr("Título");
    case Block::Verse:
        return QObject::tr("Verso");
    case Block::SceneHeading:
        return QObject::tr("Encabezado de escena");
    case Block::Action:
        return QObject::tr("Acción");
    case Block::Character:
        return QObject::tr("Personaje");
    case Block::Parenthetical:
        return QObject::tr("Acotación");
    case Block::Dialogue:
        return QObject::tr("Diálogo");
    case Block::Transition:
        return QObject::tr("Transición");
    case Block::Shot:
        return QObject::tr("Plano");
    case Block::TitleLeft:
        return QObject::tr("Izquierda");
    case Block::TitleCenter:
        return QObject::tr("Centrado");
    case Block::TitleRight:
        return QObject::tr("Derecha");
    case Block::TitleMain:
        return QObject::tr("Título");
    }
    return {};
}

// --- Énfasis dentro del párrafo -------------------------------------------------------------

namespace {

/** Las marcas de cada estilo: Fountain en guion y portada; Markdown con <u> en prosa. */
struct Marks {
    QString open;
    QString close;
};

Marks marksFor(Kind _kind, Style _style)
{
    switch (_style) {
    case Bold:
        return { "**", "**" };
    case Italic:
        return { "*", "*" };
    case Underline:
        break;
    }
    if (_kind == Kind::Novel || _kind == Kind::Poem) {
        return { "<u>", "</u>" };
    }
    return { "_", "_" };
}

bool proseUnderline(Kind _kind)
{
    return _kind == Kind::Novel || _kind == Kind::Poem;
}

/** Escapa lo que se leería como marca. */
QString escapeInline(Kind _kind, const QString& _text)
{
    QString result;
    result.reserve(_text.size());
    for (int i = 0; i < _text.size(); ++i) {
        const QChar c = _text.at(i);
        if (c == '*' || (c == '_' && !proseUnderline(_kind))) {
            result += '\\';
        } else if (c == '<' && proseUnderline(_kind)
                   && (_text.mid(i, 3) == QLatin1String("<u>")
                       || _text.mid(i, 4) == QLatin1String("</u>"))) {
            result += '\\';
        }
        result += c;
    }
    return result;
}

} // namespace

QVector<DualPair> dualPairs(const QVector<Block>& _types, const QVector<bool>& _duals)
{
    const auto speech = [&](qsizetype _at) {
        return _types.at(_at) == Block::Dialogue || _types.at(_at) == Block::Parenthetical;
    };
    QVector<DualPair> pairs;
    for (qsizetype i = 1; i < _types.size(); ++i) {
        if (_types.at(i) != Block::Character || !_duals.at(i) || !speech(i - 1)) {
            continue;
        }
        qsizetype left = i - 1;
        while (left > 0 && speech(left)) {
            --left;
        }
        // El de arriba no puede ser ya la mitad derecha de otra pareja.
        if (_types.at(left) != Block::Character || (!pairs.isEmpty() && left < pairs.last().end)) {
            continue;
        }
        qsizetype end = i + 1;
        while (end < _types.size() && speech(end)) {
            ++end;
        }
        pairs.append({ int(left), int(i), int(end) });
    }
    return pairs;
}

QVector<DualPair> dualPairs(const QVector<Paragraph>& _paragraphs)
{
    QVector<Block> types;
    QVector<bool> duals;
    for (const auto& paragraph : _paragraphs) {
        types.append(paragraph.type);
        duals.append(paragraph.dual);
    }
    return dualPairs(types, duals);
}

int styleAt(const Paragraph& _paragraph, int _position)
{
    for (const auto& span : _paragraph.spans) {
        if (_position >= span.start && _position < span.start + span.length) {
            return span.style;
        }
    }
    return 0;
}

QVector<Span> normalizedSpans(QVector<Span> _spans, int _textLength)
{
    std::sort(_spans.begin(), _spans.end(),
              [](const Span& _a, const Span& _b) { return _a.start < _b.start; });
    QVector<Span> result;
    for (auto span : _spans) {
        span.start = qBound(0, span.start, _textLength);
        span.length = qBound(0, span.length, _textLength - span.start);
        if (span.length <= 0 || span.style == 0) {
            continue;
        }
        if (!result.isEmpty() && result.last().style == span.style
            && result.last().start + result.last().length == span.start) {
            result.last().length += span.length;
        } else {
            result.append(span);
        }
    }
    return result;
}

QString encodeInline(Kind _kind, const Paragraph& _paragraph)
{
    const QString& text = _paragraph.text;
    if (_paragraph.spans.isEmpty()) {
        return escapeInline(_kind, text);
    }
    // El estilo de cada carácter; las orillas en blanco (y los paréntesis de la acotación) no
    // llevan marca, para que el renglón se siga leyendo igual.
    QVector<int> styles(text.size(), 0);
    for (const auto& span : _paragraph.spans) {
        int start = qMax(0, span.start);
        int end = qMin<int>(text.size(), span.start + span.length);
        const auto edge = [&](QChar _c, bool _left) {
            return _c.isSpace()
                || (_paragraph.type == Block::Parenthetical && _c == (_left ? '(' : ')'));
        };
        while (start < end && edge(text.at(start), true)) {
            ++start;
        }
        while (end > start && edge(text.at(end - 1), false)) {
            --end;
        }
        for (int i = start; i < end; ++i) {
            styles[i] |= span.style;
        }
    }

    // Cada estilo se abre y se cierra por su cuenta (al leer, las marcas se emparejan por
    // estilo, sin anidar): en una orilla hay a lo sumo un "**" y un "*", y "***" se lee bien.
    QString result;
    int open = 0;
    const auto isMarkStart = [&](const QString& _next) {
        return _next.startsWith('*') || (!proseUnderline(_kind) && _next.startsWith('_'))
            || (proseUnderline(_kind) && (_next.startsWith(QLatin1String("<u>"))
                                          || _next.startsWith(QLatin1String("</u>"))));
    };
    for (int i = 0; i <= text.size(); ++i) {
        const int wanted = i < text.size() ? styles.at(i) : 0;
        QString marks;
        for (const Style style : { Underline, Italic, Bold }) {
            if ((open & style) && !(wanted & style)) {
                marks += marksFor(_kind, style).close;
            }
        }
        for (const Style style : { Bold, Italic, Underline }) {
            if (!(open & style) && (wanted & style)) {
                marks += marksFor(_kind, style).open;
            }
        }
        open = wanted;
        // Una "\" del texto pegada a una marca se dobla, para que no la escape.
        if (!marks.isEmpty() && result.endsWith('\\') && isMarkStart(marks)) {
            result += '\\';
        }
        result += marks;
        if (i < text.size()) {
            result += escapeInline(_kind, text.mid(i, 1));
        }
    }
    return result;
}

Paragraph decodeInline(Kind _kind, Block _type, const QString& _marked)
{
    Paragraph result;
    result.type = _type;
    if (!_marked.contains('*') && !_marked.contains('_') && !_marked.contains('\\')
        && !_marked.contains('<')) {
        result.text = _marked;
        return result;
    }

    // 1. Fichas: texto o marca, con su posición en el texto limpio.
    struct Token {
        int style = 0;     //!< 0 = texto
        QString text;      //!< el texto, o la marca tal cual (por si queda sin pareja)
        bool closing = false; //!< </u>
    };
    QVector<Token> tokens;
    const bool prose = proseUnderline(_kind);
    QString pending;
    const auto flush = [&] {
        if (!pending.isEmpty()) {
            tokens.append({ 0, pending });
            pending.clear();
        }
    };
    for (int i = 0; i < _marked.size(); ++i) {
        const QChar c = _marked.at(i);
        if (c == '\\' && i + 2 < _marked.size() && _marked.at(i + 1) == '\\'
            && (_marked.at(i + 2) == '*' || (_marked.at(i + 2) == '_' && !prose)
                || (_marked.at(i + 2) == '<' && prose))) {
            pending += '\\'; // "\\" delante de una marca: la "\" es del texto
            ++i;
            continue;
        }
        if (c == '\\' && i + 1 < _marked.size()) {
            const QChar next = _marked.at(i + 1);
            if (next == '*' || (next == '_' && !prose)
                || (next == '<' && prose
                    && (_marked.mid(i + 1, 3) == QLatin1String("<u>")
                        || _marked.mid(i + 1, 4) == QLatin1String("</u>")))) {
                pending += next;
                ++i;
                continue;
            }
        }
        if (c == '*') {
            flush();
            if (_marked.mid(i, 2) == QLatin1String("**")) {
                tokens.append({ Bold, "**" });
                ++i;
            } else {
                tokens.append({ Italic, "*" });
            }
            continue;
        }
        if (c == '_' && !prose) {
            flush();
            tokens.append({ Underline, "_" });
            continue;
        }
        if (c == '<' && prose && _marked.mid(i, 3) == QLatin1String("<u>")) {
            flush();
            tokens.append({ Underline, "<u>" });
            i += 2;
            continue;
        }
        if (c == '<' && prose && _marked.mid(i, 4) == QLatin1String("</u>")) {
            flush();
            tokens.append({ Underline, "</u>", true });
            i += 3;
            continue;
        }
        pending += c;
    }
    flush();

    // 2. Parejas por estilo: la primera marca abre, la siguiente cierra. Una marca sin pareja
    //    es texto.
    QVector<bool> active(tokens.size(), false);
    for (const Style style : { Bold, Italic, Underline }) {
        int opener = -1;
        for (int i = 0; i < tokens.size(); ++i) {
            if (tokens.at(i).style != style) {
                continue;
            }
            const bool closingTag = tokens.at(i).closing;
            if (opener < 0) {
                if (!closingTag) {
                    opener = i;
                }
            } else if (!(prose && style == Underline) || closingTag) {
                active[opener] = true;
                active[i] = true;
                opener = -1;
            }
        }
    }

    // 3. El texto limpio y los tramos.
    int current = 0;
    QVector<Span> spans;
    for (int i = 0; i < tokens.size(); ++i) {
        const auto& token = tokens.at(i);
        if (token.style != 0 && active.at(i)) {
            current ^= token.style;
            continue;
        }
        const int start = result.text.size();
        result.text += token.text;
        if (current != 0) {
            spans.append({ start, int(token.text.size()), current });
        }
    }
    result.spans = normalizedSpans(spans, result.text.size());
    return result;
}

QVector<Paragraph> parse(Kind _kind, const QString& _markdown)
{
    auto paragraphs = parseMarked(_kind, _markdown);
    for (auto& paragraph : paragraphs) {
        const Align align = paragraph.align;
        const bool dual = paragraph.dual;
        paragraph = decodeInline(_kind, paragraph.type, paragraph.text);
        paragraph.align = align;
        paragraph.dual = dual;
    }
    return paragraphs;
}

QString write(Kind _kind, const QVector<Paragraph>& _paragraphs)
{
    QVector<Paragraph> marked;
    marked.reserve(_paragraphs.size());
    for (const auto& paragraph : _paragraphs) {
        marked.append({ paragraph.type, encodeInline(_kind, paragraph), {},
                        _kind == Kind::Novel || _kind == Kind::Poem ? paragraph.align : Align::Natural, paragraph.dual });
    }
    return writeMarked(_kind, marked);
}

QVector<Paragraph> parseMarked(Kind _kind, const QString& _markdown)
{
    switch (_kind) {
    case Kind::Screenplay:
        return parseFountain(_markdown);
    case Kind::Poem:
        return parsePoem(_markdown);
    case Kind::TitlePage:
        return parseTitlePage(_markdown);
    case Kind::Pdf:
        return {}; // no es texto
    case Kind::Novel:
        break;
    }
    return parseNovel(_markdown);
}

QString writeMarked(Kind _kind, const QVector<Paragraph>& _paragraphs)
{
    switch (_kind) {
    case Kind::Screenplay:
        return writeFountain(_paragraphs);
    case Kind::Poem:
        return writePoem(_paragraphs);
    case Kind::TitlePage:
        return writeTitlePage(_paragraphs);
    case Kind::Pdf:
        return {};
    case Kind::Novel:
        break;
    }
    return writeNovel(_paragraphs);
}

} // namespace Manuscript
