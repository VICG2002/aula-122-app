#include "spelling.h"

#include "spelling_system.h"
#include "storage/project_folder.h"

#include <hunspell/hunspell.hxx>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>

namespace {

QStringList starcFolders()
{
    return { QDir::homePath() + "/Library/Application Support/Diez50/Aula 122/hunspell",
             QDir::homePath() + "/Library/Application Support/Story Apps/Story Architect/hunspell" };
}

QStringList readWords(const QString& _path)
{
    QStringList words;
    QFile file(_path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return words;
    }
    for (const QString& line : QString::fromUtf8(file.readAll()).split('\n')) {
        const QString word = line.trimmed();
        if (!word.isEmpty() && !word.startsWith('#')) {
            words << word;
        }
    }
    return words;
}

QStringList dictionaryFolders()
{
    QStringList folders;
    // Dentro del paquete (.app/Contents/Resources/hunspell).
    folders << QDir(QCoreApplication::applicationDirPath() + "/../Resources/hunspell").absolutePath();
#ifdef AULA_SOURCE_DIR
    // Al compilar y en las pruebas, los del repositorio.
    folders << QStringLiteral(AULA_SOURCE_DIR) + "/resources/hunspell";
#endif
    folders << Spelling::userDictionariesFolder();
    // Los que STARC ya descargó: así cualquier idioma que se haya bajado allá sirve aquí
    // (primero el fork, que los tiene más nuevos).
    folders << starcFolders();
    return folders;
}

QString pathFor(const QString& _code)
{
    for (const QString& folder : dictionaryFolders()) {
        const QString base = folder + "/" + _code;
        if (QFileInfo::exists(base + ".aff") && QFileInfo::exists(base + ".dic")) {
            return base;
        }
    }
    return {};
}

/**
 * Las que se pegan siempre y el diccionario da por buenas, porque existen como formas de verbos que nadie usa
 * («osear», «avezar», «enseriar»).
 */
const QHash<QString, QString> kGlued = {
    { "osea", "o sea" }, { "aveces", "a veces" }, { "enserio", "en serio" }, { "derrepente", "de repente" },
    { "derepente", "de repente" }, { "depronto", "de pronto" }, { "porfavor", "por favor" },
    { "sinembargo", "sin embargo" }, { "nose", "no sé" }, { "atravez", "a través" }, { "através", "a través" },
    { "apesar", "a pesar" }, { "alomejor", "a lo mejor" }, { "encambio", "en cambio" },
    { "deacuerdo", "de acuerdo" }, { "porlomenos", "por lo menos" }, { "almenos", "al menos" }, { "nisiquiera", "ni siquiera" },
};

/** Las de diario que se suelen pegar a la de al lado: artículos, preposiciones, pronombres, verbos muy comunes. */
const QSet<QString> kDaily = {
    "a", "y", "al", "de", "el", "en", "es", "ha", "he", "la", "le", "lo", "me", "mi", "ni", "no", "se", "si", "sí", "su", "te", "tu",
    "tú", "un", "va", "ya", "yo", "él", "más", "así", "aún", "con", "del", "dos", "ese", "eso", "fue", "fui", "hay", "las", "les",
    "los", "mis", "muy", "nos", "por", "que", "qué", "ser", "sin", "son", "soy", "sus", "tan", "tus", "una", "uno", "van", "ver",
    "vez", "voy",
};

/** Si dos palabras están a una sola letra (de más, de menos, cambiada o en desorden), sin contar acentos ni mayúsculas. */
bool oneLetterApart(const QString& _a, const QString& _b)
{
    if (std::abs(_a.size() - _b.size()) > 1) {
        return false;
    }
    const int shorter = int(std::min(_a.size(), _b.size()));
    int from = 0;
    while (from < shorter && _a.at(from) == _b.at(from)) {
        ++from;
    }
    int tail = 0;
    while (tail < shorter - from && _a.at(_a.size() - 1 - tail) == _b.at(_b.size() - 1 - tail)) {
        ++tail;
    }
    const int restA = int(_a.size()) - from - tail;
    const int restB = int(_b.size()) - from - tail;
    return (restA <= 1 && restB <= 1)
        || (restA == 2 && restB == 2 && _a.at(from) == _b.at(from + 1) && _a.at(from + 1) == _b.at(from));
}

/** Si al separarla salió alguna de las de diario: «la casa» sí; «achico pala» es una casualidad. */
bool looksGlued(const QString& _apart)
{
    const auto pieces = _apart.toLower().split(' ');
    return std::any_of(pieces.cbegin(), pieces.cend(), [](const QString& _p) { return kDaily.contains(_p); });
}

bool isWordChar(QChar _c)
{
    return _c.isLetterOrNumber() || _c.category() == QChar::Mark_NonSpacing;
}

QString withoutStressMark(const QString& _word)
{
    QString result = _word;
    static const QString from = QStringLiteral("áéíóú");
    static const QString to = QStringLiteral("aeiou");
    for (int i = 0; i < from.size(); ++i) {
        result.replace(from.at(i), to.at(i));
    }
    return result;
}

} // namespace

bool Spelling::isVerbWithPronouns(const QString& _word)
{
    // Los diccionarios no traen todos los verbos con pronombres pegados: «Vámonos»,
    // «Convénceme», «quitándolo», «dáselo». Se quita el pronombre (y el acento que el
    // pronombre obliga a poner) y se revisa el verbo solo.
    static const QStringList pronouns = {
        "selos", "selas", "selo", "sela", "seles", "sele", "melos", "melas", "melo", "mela",
        "telos", "telas", "telo", "tela", "noslos", "noslas", "noslo", "nosla", "los", "las",
        "les", "nos", "me", "te", "se", "lo", "la", "le", "os",
    };
    const QString lower = _word.toLower();
    for (const QString& pronoun : pronouns) {
        if (!lower.endsWith(pronoun) || lower.size() < pronoun.size() + 3) {
            continue;
        }
        const QString base = lower.chopped(pronoun.size());
        QStringList candidates;
        if (base != withoutStressMark(base)) {
            candidates << withoutStressMark(base);
            if (pronoun.startsWith("nos")) {
                candidates << withoutStressMark(base) + "s"; // vámonos → vamos
            }
        } else if (base.endsWith('r')) {
            candidates << base; // decirte, quitarlo
        }
        for (const QString& candidate : std::as_const(candidates)) {
            if (m_hunspell->spell(candidate.toStdString())) {
                return true;
            }
        }
    }
    return false;
}

Spelling& Spelling::instance()
{
    static Spelling spelling;
    return spelling;
}

Spelling::Spelling()
{
    loadPersonal();
    loadWordLists();
}

void Spelling::loadWordLists()
{
    m_listed.clear();
    m_listedLower.clear();
    m_lists.clear();
    auto add = [this](const QString& _name, const QStringList& _words) {
        if (_words.isEmpty()) {
            return;
        }
        for (const QString& word : _words) {
            m_listed.insert(word);
            m_listedLower.insert(word.toLower());
        }
        m_lists.append({ _name, int(_words.size()) });
    };
    // El complemento que viene con Aula (mexicanismos, cine, nombres propios).
    for (const QString& folder : dictionaryFolders()) {
        const QString path = folder + "/complemento-es.txt";
        if (QFileInfo::exists(path)) {
            add(QStringLiteral("Complemento de Aula"), readWords(path));
            break;
        }
    }
    // Lo que añadiste en STARC.
    QStringList starc;
    for (const QString& folder : starcFolders()) {
        starc += readWords(folder + "/user_dictionary.dict");
    }
    starc.removeDuplicates();
    add(QStringLiteral("Tu diccionario personal de STARC"), starc);
    m_cache.clear();
    ++m_generation;
}

bool Spelling::inLists(const QString& _word) const
{
    if (m_listed.contains(_word)) {
        return true;
    }
    // «Chido» al empezar la oración vale si la lista dice «chido».
    const QString lower = _word.toLower();
    return m_listedLower.contains(lower)
        && (_word == lower || _word.at(0).isUpper() || _word == _word.toUpper());
}

void Spelling::setUseSystem(bool _on)
{
    if (_on == m_useSystem) {
        return;
    }
    m_useSystem = _on;
    m_cache.clear();
    ++m_generation;
}

bool Spelling::usesSystem() const
{
    return m_useSystem;
}

void Spelling::setAcceptEnglishPhrases(bool _on)
{
    if (_on != m_englishPhrases) {
        m_englishPhrases = _on;
        ++m_generation;
    }
}

QVector<QPair<QString, int>> Spelling::wordLists() const
{
    return m_lists;
}

Spelling::~Spelling() = default;

QString Spelling::userDictionariesFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/hunspell";
}

QVector<QPair<QString, QString>> Spelling::availableDictionaries()
{
    QVector<QPair<QString, QString>> result;
    QSet<QString> seen;
    for (const QString& folder : dictionaryFolders()) {
        const auto files = QDir(folder).entryInfoList({ "*.dic" }, QDir::Files, QDir::Name);
        for (const QFileInfo& file : files) {
            const QString code = file.completeBaseName();
            if (seen.contains(code) || !QFileInfo::exists(folder + "/" + code + ".aff")) {
                continue;
            }
            seen.insert(code);
            result.append({ code, displayName(code) });
        }
    }
    std::sort(result.begin(), result.end(),
              [](const auto& _a, const auto& _b) { return _a.second < _b.second; });
    return result;
}

QString Spelling::displayName(const QString& _code)
{
    const QLocale locale(QString(_code).replace('-', '_'));
    if (locale.language() == QLocale::C) {
        return _code;
    }
    QString language = QLocale::languageToString(locale.language());
    if (locale.language() == QLocale::Spanish) {
        language = QStringLiteral("Español");
    } else if (locale.language() == QLocale::English) {
        language = QStringLiteral("Inglés");
    } else if (locale.language() == QLocale::French) {
        language = QStringLiteral("Francés");
    } else if (locale.language() == QLocale::Portuguese) {
        language = QStringLiteral("Portugués");
    }
    if (_code.contains('-') || _code.contains('_')) {
        static const QHash<QString, QString> countries = {
            { "MX", "México" }, { "ES", "España" }, { "AR", "Argentina" }, { "CO", "Colombia" },
            { "CL", "Chile" }, { "PE", "Perú" }, { "US", "Estados Unidos" },
            { "GB", "Reino Unido" }, { "BR", "Brasil" }, { "PT", "Portugal" }, { "FR", "Francia" },
        };
        const QString country = _code.section(QRegularExpression("[-_]"), 1).toUpper();
        return QString("%1 (%2)").arg(language, countries.value(country, country));
    }
    return language;
}

bool Spelling::load(const QString& _code)
{
    if (_code == m_language && m_hunspell) {
        return true;
    }
    const QString base = pathFor(_code);
    if (base.isEmpty()) {
        return false;
    }
    m_hunspell = std::make_unique<Hunspell>(QFile::encodeName(base + ".aff").constData(),
                                            QFile::encodeName(base + ".dic").constData());
    m_language = _code;
    m_unglued.clear();
    for (const QString& word : std::as_const(m_personal)) {
        m_hunspell->add(word.toStdString());
    }
    m_cache.clear();
    ++m_generation;
    return true;
}

bool Spelling::isLoaded() const
{
    return m_hunspell != nullptr;
}

QString Spelling::language() const
{
    return m_language;
}

bool Spelling::isCorrect(const QString& _word)
{
    if (!m_hunspell || _word.isEmpty()) {
        return true;
    }
    if (m_ignored.contains(_word) || m_personal.contains(_word) || inLists(_word)) {
        return true;
    }
    if (m_language.startsWith("es") && kGlued.contains(_word.toLower())) {
        return false;
    }
    auto cached = m_cache.constFind(_word);
    if (cached != m_cache.constEnd()) {
        return cached.value();
    }
    bool correct = m_hunspell->spell(_word.toStdString());
    if (!correct) {
        correct = isVerbWithPronouns(_word);
    }
    if (!correct && m_useSystem) {
        // Segunda opinión: el corrector de macOS, en el mismo idioma.
        const QString language = m_language.section('-', 0, 0);
        static QHash<QString, bool> available;
        if (!available.contains(language)) {
            available.insert(language, SystemSpelling::isAvailable(language));
        }
        correct = available.value(language) && SystemSpelling::accepts(_word, language);
    }
    m_cache.insert(_word, correct);
    return correct;
}

QString Spelling::unglued(const QString& _word)
{
    if (!m_hunspell || !m_language.startsWith("es") || _word.size() < 4 || _word.size() > 40) {
        return {};
    }
    if (auto found = m_unglued.constFind(_word); found != m_unglued.constEnd()) {
        return found.value();
    }
    const QString lower = _word.toLower();
    if (auto fixed = kGlued.constFind(lower); fixed != kGlued.constEnd()) {
        QString result = fixed.value();
        if (_word.at(0).isUpper()) {
            result[0] = result.at(0).toUpper();
        }
        return *m_unglued.insert(_word, result);
    }
    // El diccionario trae palabras rarísimas («der», «carse»): los pedazos cortos solo valen si son de las de diario.
    // Una sola letra, únicamente «a» o «y», y nunca al final («ceboso» no es «cebos o»).
    const int size = int(lower.size());
    // Lo que cuesta partir desde cada letra hasta el final: gana la que usa menos palabras.
    QVector<int> cost(size + 1, 1000), next(size + 1, -1);
    cost[size] = 0;
    for (int from = size - 1; from >= 0; --from) {
        for (int to = from + 1; to <= size; ++to) {
            if (cost.at(to) >= 1000 || (from == 0 && to == size)) {
                continue;
            }
            const QString piece = lower.mid(from, to - from);
            const bool daily = kDaily.contains(piece) && (piece.size() > 1 || to < size);
            if (!daily && (piece.size() < 4 || !m_hunspell->spell(piece.toStdString()))) {
                continue;
            }
            const int here = cost.at(to) + (daily ? 9 : 10);
            if (here < cost.at(from)) {
                cost[from] = here;
                next[from] = to;
            }
        }
    }
    QString result;
    if (cost.at(0) <= 40) { // cuatro palabras a lo más
        for (int at = 0; at < size; at = next.at(at)) {
            result += (at ? QStringLiteral(" ") : QString()) + _word.mid(at, next.at(at) - at);
        }
    }
    return *m_unglued.insert(_word, result);
}

bool Spelling::onlyNeedsAccent(const QString& _word)
{
    static const QString from = QStringLiteral("aeiou");
    static const QString to = QStringLiteral("áéíóú");
    for (int i = 0; i < _word.size(); ++i) {
        const int vowel = int(from.indexOf(_word.at(i).toLower()));
        if (vowel >= 0) {
            QString tried = _word;
            tried[i] = to.at(vowel);
            if (isCorrect(tried) || isCorrect(tried.at(0).toUpper() + tried.mid(1))) {
                return true;
            }
        }
    }
    return false;
}

QStringList Spelling::suggestions(const QString& _word, int _max)
{
    if (!m_hunspell || _word.isEmpty()) {
        return {};
    }
    const auto plain = [](const QString& _w) { return withoutStressMark(_w.toLower()); };
    QStringList single;
    if (m_useSystem) {
        const QString language = m_language.section('-', 0, 0);
        if (SystemSpelling::isAvailable(language)) {
            single = SystemSpelling::guesses(_word, language);
        }
    }
    for (const auto& suggestion : m_hunspell->suggest(_word.toStdString())) {
        const QString text = QString::fromStdString(suggestion);
        if (!text.contains('-') && !text.contains(' ')) { // partir palabras lo hace mejor `unglued`
            single.append(text);
        }
    }
    single.removeAll(_word);
    // Lo que solo cambia de acento es casi siempre lo que se quiso escribir.
    std::stable_partition(single.begin(), single.end(), [&](const QString& _s) { return plain(_s) == plain(_word); });
    const QString apart = unglued(_word);
    if (!apart.isEmpty()) {
        // Va primero, salvo que otra palabra esté a un acento, o que separarla parezca casualidad.
        const bool close = !single.isEmpty()
            && (plain(single.first()) == plain(_word) || (!looksGlued(apart) && oneLetterApart(plain(single.first()), plain(_word))));
        single.insert(close && !kGlued.contains(_word.toLower()) ? 1 : 0, apart);
    }
    single.removeDuplicates();
    return single.mid(0, _max);
}

QString Spelling::personalDictionaryPath() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + "/diccionario-personal.txt";
}

void Spelling::loadPersonal()
{
    QFile file(personalDictionaryPath());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        // Está pero no se deja leer: guardar después lo dejaría solo con lo de hoy.
        m_personalUnread = file.exists();
        return;
    }
    m_personalUnread = false;
    const auto lines = QString::fromUtf8(file.readAll()).split('\n');
    for (const QString& line : lines) {
        const QString word = line.trimmed();
        if (!word.isEmpty() && !word.startsWith('#')) {
            m_personal.insert(word);
        }
    }
}

void Spelling::savePersonal()
{
    if (m_personalUnread) {
        loadPersonal(); // junta lo del disco con lo de ahora
        if (m_personalUnread) {
            return;
        }
    }
    QDir().mkpath(QFileInfo(personalDictionaryPath()).absolutePath());
    QSaveFile file(personalDictionaryPath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return;
    }
    QStringList words(m_personal.begin(), m_personal.end());
    words.sort(Qt::CaseInsensitive);
    file.write("# Diccionario personal de Aula 122: una palabra por renglón.\n");
    file.write(words.join('\n').toUtf8());
    file.write("\n");
    file.commit();
}

void Spelling::addToPersonal(const QString& _word)
{
    if (_word.isEmpty() || m_personal.contains(_word)) {
        return;
    }
    m_personal.insert(_word);
    if (m_hunspell) {
        m_hunspell->add(_word.toStdString());
    }
    m_cache.remove(_word);
    savePersonal();
    ++m_generation;
}

void Spelling::removeFromPersonal(const QString& _word)
{
    if (!m_personal.remove(_word)) {
        return;
    }
    if (m_hunspell) {
        m_hunspell->remove(_word.toStdString());
    }
    m_cache.remove(_word);
    savePersonal();
    ++m_generation;
}

QStringList Spelling::personalWords() const
{
    QStringList words(m_personal.begin(), m_personal.end());
    words.sort(Qt::CaseInsensitive);
    return words;
}

void Spelling::ignore(const QString& _word)
{
    m_ignored.insert(_word);
    ++m_generation;
}

int Spelling::generation() const
{
    return m_generation;
}

QVector<TextIssue> Spelling::check(const QString& _text, const QSet<QString>& _knownWords,
                                   bool _skipUppercase)
{
    QVector<TextIssue> issues;
    if (!m_hunspell) {
        return issues;
    }
    struct Token {
        int start = 0;
        int length = 0;
        bool wrong = false;
        bool english = false;
    };
    QVector<Token> tokens;
    int i = 0;
    const int size = _text.size();
    while (i < size) {
        if (!isWordChar(_text.at(i))) {
            ++i;
            continue;
        }
        const int start = i;
        bool hasDigit = false;
        bool hasLower = false;
        while (i < size) {
            const QChar c = _text.at(i);
            if (isWordChar(c)) {
                hasDigit = hasDigit || c.isDigit();
                hasLower = hasLower || c.isLower();
                ++i;
            } else if ((c == '\'' || c == QChar(0x2019)) && i + 1 < size
                       && _text.at(i + 1).isLetter()) {
                ++i; // "O'Brien"
            } else {
                break;
            }
        }
        Token token{ start, i - start };
        const QString word = _text.mid(start, i - start);
        bool skip = word.size() < 2 || hasDigit || (_skipUppercase && !hasLower)
            || _knownWords.contains(ProjectFolder::nameKey(word));
        // Correos y direcciones web no se revisan.
        if (!skip) {
            int left = start;
            while (left > 0 && !_text.at(left - 1).isSpace()) {
                --left;
            }
            int right = i;
            while (right < size && !_text.at(right).isSpace()) {
                ++right;
            }
            const QString chunk = _text.mid(left, right - left);
            skip = chunk.contains('@') || chunk.contains("://") || chunk.startsWith("www.");
        }
        // «Aaaahh», «Ehhhsssss»: una letra tres veces seguidas es una interjección alargada.
        for (int k = 2; !skip && k < word.size(); ++k) {
            skip = word.at(k).toLower() == word.at(k - 1).toLower()
                && word.at(k).toLower() == word.at(k - 2).toLower();
        }
        if (!skip && !isCorrect(word)) {
            token.wrong = true;
            if (m_englishPhrases) {
                auto cached = m_englishCache.constFind(word);
                if (cached == m_englishCache.constEnd()) {
                    cached = m_englishCache.insert(word, SystemSpelling::accepts(word, "en"));
                }
                token.english = cached.value();
            }
        }
        tokens.append(token);
    }
    // Una palabra en inglés con otra palabra inglesa (que no sea español) a una o dos de
    // distancia es una frase en inglés, no una falta: «Dazed and confused», «voice over»,
    // «Once upon a time». Una palabra suelta en inglés («carton», «comic») sí se marca.
    auto englishOnly = [&](int _t) {
        const QString word = _text.mid(tokens.at(_t).start, tokens.at(_t).length);
        if (word.size() < 2) {
            return false;
        }
        auto cached = m_englishCache.constFind(word);
        if (cached == m_englishCache.constEnd()) {
            cached = m_englishCache.insert(word, SystemSpelling::accepts(word, "en"));
        }
        return cached.value() && (tokens.at(_t).wrong || !m_hunspell->spell(word.toStdString()));
    };
    for (int t = 0; t < tokens.size(); ++t) {
        const Token& token = tokens.at(t);
        if (!token.wrong) {
            continue;
        }
        if (token.english) {
            bool phrase = false;
            for (int d = -2; d <= 2 && !phrase; ++d) {
                const int n = t + d;
                if (d != 0 && n >= 0 && n < tokens.size()) {
                    phrase = englishOnly(n);
                }
            }
            if (phrase) {
                continue;
            }
        }
        TextIssue issue;
        issue.kind = TextIssue::Kind::Spelling;
        issue.start = token.start;
        issue.length = token.length;
        issue.message = QStringLiteral("«%1» no está en el diccionario.").arg(_text.mid(token.start, token.length));
        const QString word = _text.mid(token.start, token.length);
        const QString apart = unglued(word);
        if (!apart.isEmpty() && (kGlued.contains(word.toLower()) || (looksGlued(apart) && !onlyNeedsAccent(word)))) {
            issue.message += QStringLiteral(" ¿Palabras juntas? «%1»").arg(apart);
        }
        issues.append(issue);
    }
    return issues;
}
