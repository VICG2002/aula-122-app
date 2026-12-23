#include "statistics.h"

#include "storage/project_folder.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace Statistics {

using Manuscript::Block;

int Report::speakingCharacters() const
{
    return int(std::count_if(characters.begin(), characters.end(),
                             [](const Character& _c) { return _c.dialogues > 0; }));
}

int Report::nonspeakingCharacters() const
{
    return int(characters.size()) - speakingCharacters();
}

int wordCount(const QString& _text)
{
    // Una palabra empieza con letra o número y sigue con letras, números, apóstrofos y guiones.
    int count = 0;
    bool inside = false;
    for (const QChar c : _text) {
        if (c.isLetterOrNumber()) {
            count += inside ? 0 : 1;
            inside = true;
        } else if (c != '\'' && c != QChar(0x2019) && c != '-') {
            inside = false;
        }
    }
    return count;
}

namespace {
int s_secondsPerPage = 60;
}

int secondsPerPage()
{
    return s_secondsPerPage;
}

void setSecondsPerPage(int _seconds)
{
    s_secondsPerPage = std::max(1, _seconds);
}

QString duration(qreal _pages)
{
    const int seconds = int(std::lround(_pages * s_secondsPerPage));
    if (seconds >= 3600) {
        return QString("%1:%2:%3")
            .arg(seconds / 3600)
            .arg(seconds / 60 % 60, 2, 10, QChar('0'))
            .arg(seconds % 60, 2, 10, QChar('0'));
    }
    return QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0'));
}

QVector<qreal> estimatePages(const QVector<Manuscript::Paragraph>& _paragraphs)
{
    // El formato estándar: Courier 12 son 10 caracteres por pulgada y 6 renglones por
    // pulgada; 9 pulgadas de alto útil son 54 renglones.
    constexpr int kLinesPerPage = 54;
    auto width = [](Block _type) {
        switch (_type) {
        case Block::Dialogue:
            return 35;
        case Block::Parenthetical:
            return 30;
        case Block::Character:
        case Block::Transition:
            return 40;
        default:
            return 60;
        }
    };
    auto spaceBefore = [](Block _type) {
        switch (_type) {
        case Block::Dialogue:
        case Block::Parenthetical:
            return 0;
        default:
            return 1;
        }
    };
    QVector<qreal> pages;
    pages.reserve(_paragraphs.size() + 1);
    int line = 0;
    for (int i = 0; i < _paragraphs.size(); ++i) {
        const auto& paragraph = _paragraphs.at(i);
        if (i > 0) {
            line += spaceBefore(paragraph.type);
        }
        const int lines = std::max<int>(
            1, int(std::ceil(double(paragraph.text.size()) / width(paragraph.type))));
        // Un párrafo que no cabe en lo que queda de la hoja pasa a la siguiente.
        const int inPage = line % kLinesPerPage;
        if (inPage + lines > kLinesPerPage && lines < kLinesPerPage) {
            line += kLinesPerPage - inPage;
        }
        pages.append(qreal(line) / kLinesPerPage);
        line += lines;
    }
    pages.append(qreal(line) / kLinesPerPage);
    return pages;
}

namespace {

QString sceneIntro(const QString& _heading)
{
    static const QRegularExpression intro(
        R"(^\s*(INT\.?\s*/\s*EXT\.?|EXT\.?\s*/\s*INT\.?|I\s*/\s*E\.?|INT\.?|EXT\.?)(?=\s|$))",
        QRegularExpression::CaseInsensitiveOption);
    const auto match = intro.match(_heading);
    if (!match.hasMatch()) {
        return {};
    }
    QString value = match.captured(1).toUpper().remove(' ');
    if (value.startsWith("I/E") || value.startsWith("EXT./INT") || value.startsWith("EXT/INT")) {
        value = "INT./EXT.";
    } else if (value.contains('/')) {
        value = "INT./EXT.";
    } else if (!value.endsWith('.')) {
        value += '.';
    }
    return value;
}

QString sceneTime(const QString& _heading)
{
    static const QRegularExpression dashes(R"(\s[-–—]\s)");
    const int dash = _heading.lastIndexOf(dashes);
    if (dash < 0) {
        return {};
    }
    // "DÍA (PRESENTE)" cuenta como DÍA.
    static const QRegularExpression note(R"(\([^)]*\))");
    return _heading.mid(dash + 3).remove(note).simplified().toUpper();
}

/** Cuántas veces está _name como palabra entera en _text (los dos ya sin acentos ni mayúsculas). */
int occurrences(const QString& _text, const QString& _name)
{
    int count = 0;
    int from = 0;
    while (true) {
        const int at = _text.indexOf(_name, from);
        if (at < 0) {
            break;
        }
        const bool startOk = at == 0 || !_text.at(at - 1).isLetterOrNumber();
        const int end = at + int(_name.size());
        const bool endOk = end >= _text.size() || !_text.at(end).isLetterOrNumber();
        if (startOk && endOk) {
            ++count;
        }
        from = end;
    }
    return count;
}

} // namespace

QString momentName(Moment _moment)
{
    switch (_moment) {
    case Moment::Morning:
        return QStringLiteral("Mañana");
    case Moment::Day:
        return QStringLiteral("Día");
    case Moment::Afternoon:
        return QStringLiteral("Tarde");
    case Moment::Dusk:
        return QStringLiteral("Atardecer");
    case Moment::Night:
        return QStringLiteral("Noche");
    case Moment::Dawn:
        return QStringLiteral("Madrugada");
    case Moment::Unknown:
        break;
    }
    return QStringLiteral("Sin indicar");
}

Moment momentOf(const QString& _time)
{
    // El orden importa: «MEDIODÍA» antes que «DÍA», «MEDIANOCHE» antes que «NOCHE».
    static const QList<QPair<QString, Moment>> words = {
        { "MADRUGADA", Moment::Dawn },     { "MEDIANOCHE", Moment::Night },  { "ANOCHECER", Moment::Dusk },
        { "ATARDECER", Moment::Dusk },     { "OCASO", Moment::Dusk },        { "CREPUSCULO", Moment::Dusk },
        { "AMANECER", Moment::Morning },   { "ALBA", Moment::Morning },      { "MANANA", Moment::Morning },
        { "MEDIODIA", Moment::Day },       { "NOCHE", Moment::Night },       { "TARDE", Moment::Afternoon },
        { "DIA", Moment::Day },            { "SUNSET", Moment::Dusk },       { "DUSK", Moment::Dusk },
        { "MAGIC HOUR", Moment::Dusk },    { "SUNRISE", Moment::Morning },   { "DAWN", Moment::Morning },
        { "MORNING", Moment::Morning },    { "AFTERNOON", Moment::Afternoon }, { "EVENING", Moment::Night },
        { "NIGHT", Moment::Night },        { "DAY", Moment::Day },
    };
    static const QRegularExpression accents(R"(\p{Mn})", QRegularExpression::UseUnicodePropertiesOption);
    const QString text = _time.normalized(QString::NormalizationForm_D).remove(accents).toUpper();
    // «MÁS TARDE» no es la tarde: sigue en el momento de antes.
    static const QRegularExpression later(R"(\b(MAS TARDE|MOMENTS? LATER|LATER)\b)");
    const QString rest = QString(text).remove(later);
    for (const auto& [word, moment] : words) {
        if (rest.contains(QRegularExpression("\\b" + word + "\\b"))) {
            return moment;
        }
    }
    return Moment::Unknown;
}

Report compute(const QVector<Manuscript::Paragraph>& _paragraphs,
               const QVector<qreal>& _blockPages, const QStringList& _knownNames)
{
    Report report;
    const QVector<qreal> pages = _blockPages.size() == _paragraphs.size() + 1
        ? _blockPages
        : estimatePages(_paragraphs);
    report.pages = _paragraphs.isEmpty() ? 0 : pages.last();

    QMap<int, BlockCount> blocks;
    QVector<int> wordsOf; // las palabras de cada párrafo, contadas una sola vez
    wordsOf.reserve(_paragraphs.size());
    for (const auto& paragraph : _paragraphs) {
        const int words = wordCount(paragraph.text);
        wordsOf.append(words);
        report.words += words;
        auto& count = blocks[int(paragraph.type)];
        count.type = paragraph.type;
        ++count.paragraphs;
        count.words += words;
    }
    for (const auto& count : std::as_const(blocks)) {
        report.blocks.append(count);
    }

    // Las escenas: de un encabezado al siguiente.
    struct Range {
        int begin;
        int end;
    };
    QVector<Range> ranges;
    for (int i = 0; i < _paragraphs.size(); ++i) {
        if (_paragraphs.at(i).type == Block::SceneHeading) {
            if (!ranges.isEmpty()) {
                ranges.last().end = i;
            }
            ranges.append({ i, int(_paragraphs.size()) });
        }
    }

    // Los nombres: los que hablan, más los de la memoria. Un nombre es su identidad
    // (ProjectFolder::nameKey): "ROLAN" y "ROLÁN" son uno, y se muestra como está en la memoria.
    QHash<QString, QString> display; // identidad → nombre que se muestra
    for (const QString& known : _knownNames) {
        const QString key = ProjectFolder::nameKey(known);
        if (!key.isEmpty() && !display.contains(key)) {
            display.insert(key, known.simplified().toUpper());
        }
    }
    QStringList names;
    QSet<QString> seen;
    auto canonical = [&](const QString& _name) {
        const QString key = ProjectFolder::nameKey(_name);
        if (key.isEmpty() || ProjectFolder::isScreenplayTerm(_name)) {
            return QString();
        }
        if (!display.contains(key)) {
            display.insert(key, _name);
        }
        return display.value(key);
    };
    for (const auto& paragraph : _paragraphs) {
        if (paragraph.type == Block::Character) {
            const QString name = canonical(ProjectFolder::characterName(paragraph.text));
            if (!name.isEmpty() && !seen.contains(name)) {
                seen.insert(name);
                names.append(name);
            }
        }
    }
    for (const QString& known : _knownNames) {
        const QString name = canonical(known.simplified().toUpper());
        if (!name.isEmpty() && !seen.contains(name)) {
            seen.insert(name);
            names.append(name);
        }
    }
    QHash<QString, Character> characters;
    // Cómo se busca cada nombre en la acción. Uno sin letras ("-") no se busca: daría con cada
    // guion.
    struct Wanted {
        QString name;
        QString plain;
    };
    QVector<Wanted> wanted;
    for (const QString& name : std::as_const(names)) {
        characters[name].name = name;
        if (std::any_of(name.begin(), name.end(), [](QChar _c) { return _c.isLetterOrNumber(); })) {
            wanted.append({ name, ProjectFolder::withoutAccents(name).toCaseFolded() });
        }
    }

    QHash<QString, Location> locations;
    QStringList locationOrder;
    for (int s = 0; s < ranges.size(); ++s) {
        const auto& range = ranges.at(s);
        Scene scene;
        scene.number = s + 1;
        scene.heading = _paragraphs.at(range.begin).text.simplified();
        scene.location = ProjectFolder::locationName(scene.heading);
        const QString locationKey = ProjectFolder::nameKey(scene.location);
        scene.page = int(std::floor(pages.at(range.begin))) + 1;
        scene.length = std::max<qreal>(0, pages.at(range.end) - pages.at(range.begin));

        const QString intro = sceneIntro(scene.heading);
        scene.intro = intro;
        if (!intro.isEmpty()) {
            ++report.intros[intro];
        }
        const QString time = sceneTime(scene.heading);
        scene.time = time;
        scene.moment = momentOf(time);
        if (scene.moment == Moment::Unknown && !report.scenes.isEmpty()) {
            scene.moment = report.scenes.last().moment;
            scene.inherited = scene.moment != Moment::Unknown;
        }
        // Lo último antes del encabezado, si es una transición, divide los bloques.
        for (int i = range.begin - 1; i >= 0; --i) {
            const auto& before = _paragraphs.at(i);
            if (before.type == Block::Transition) {
                scene.transition = before.text.simplified().toUpper();
            }
            if (!before.text.trimmed().isEmpty()) {
                break;
            }
        }
        if (!time.isEmpty()) {
            ++report.times[time];
        }

        QSet<QString> speaking;
        QHash<QString, int> mentioned;
        QString speaker;
        for (int i = range.begin; i < range.end; ++i) {
            const auto& paragraph = _paragraphs.at(i);
            scene.words += wordsOf.at(i);
            switch (paragraph.type) {
            case Block::Character: {
                speaker = canonical(ProjectFolder::characterName(paragraph.text));
                if (!speaker.isEmpty()) {
                    auto& character = characters[speaker];
                    ++character.dialogues;
                    if (!speaking.contains(speaker)) {
                        speaking.insert(speaker);
                        scene.characters.append(speaker);
                    }
                }
                break;
            }
            case Block::Dialogue:
                if (!speaker.isEmpty()) {
                    characters[speaker].words += wordsOf.at(i);
                }
                break;
            case Block::Parenthetical:
                break;
            case Block::Action:
            case Block::Shot:
            case Block::Transition: {
                speaker.clear();
                const QString plain = ProjectFolder::withoutAccents(paragraph.text).toCaseFolded();
                for (const auto& one : std::as_const(wanted)) {
                    const int count = occurrences(plain, one.plain);
                    if (count > 0) {
                        characters[one.name].mentions += count;
                        mentioned[one.name] += count;
                    }
                }
                break;
            }
            default:
                speaker.clear();
                break;
            }
        }
        for (const QString& name : std::as_const(scene.characters)) {
            ++characters[name].speakingScenes;
        }
        // En el orden del reparto: el de la tabla cambiaba de una vez a otra.
        for (const QString& name : std::as_const(names)) {
            if (mentioned.contains(name) && !speaking.contains(name)) {
                ++characters[name].nonspeakingScenes;
                scene.mentioned.append(name);
            }
        }

        // "ÁREA DE FUMAR" y "AREA DE FUMAR" son la misma locación (la primera grafía manda).
        if (!locationKey.isEmpty()) {
            if (!locations.contains(locationKey)) {
                locationOrder.append(locationKey);
                auto& location = locations[locationKey];
                location.name = scene.location;
                location.firstPage = scene.page;
            }
            auto& location = locations[locationKey];
            ++location.scenes;
            location.length += scene.length;
        }
        report.scenes.append(scene);
    }

    for (const QString& name : std::as_const(locationOrder)) {
        report.locations.append(locations.value(name));
    }
    std::stable_sort(report.locations.begin(), report.locations.end(),
                     [](const Location& _a, const Location& _b) { return _a.scenes > _b.scenes; });

    for (const QString& name : std::as_const(names)) {
        const auto& character = characters.value(name);
        // Uno de la memoria que no sale en este guion no cuenta.
        if (character.dialogues == 0 && character.mentions == 0) {
            continue;
        }
        report.characters.append(character);
    }
    std::stable_sort(report.characters.begin(), report.characters.end(),
                     [](const Character& _a, const Character& _b) {
                         if (_a.dialogues != _b.dialogues) {
                             return _a.dialogues > _b.dialogues;
                         }
                         return _a.mentions > _b.mentions;
                     });
    return report;
}

} // namespace Statistics
