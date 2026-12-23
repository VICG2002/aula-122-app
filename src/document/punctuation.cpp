#include "punctuation.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace Punctuation {

namespace {

QRegularExpression rx(const QString& _pattern, bool _caseless = false)
{
    QRegularExpression::PatternOptions options = QRegularExpression::UseUnicodePropertiesOption;
    if (_caseless) {
        options |= QRegularExpression::CaseInsensitiveOption;
    }
    return QRegularExpression(_pattern, options);
}

TextIssue issue(int _start, int _length, const QString& _message)
{
    TextIssue result;
    result.kind = TextIssue::Kind::Punctuation;
    result.start = _start;
    result.length = _length;
    result.message = _message;
    return result;
}

TextIssue fix(int _start, int _length, const QString& _message, const QString& _replacement)
{
    TextIssue result = issue(_start, _length, _message);
    result.replacement = _replacement;
    result.hasReplacement = true;
    return result;
}

/** Un aviso cuyo arreglo va en otra parte del texto. */
TextIssue fixElsewhere(int _start, int _length, const QString& _message, int _fixStart,
                       int _fixLength, const QString& _replacement, const QString& _label)
{
    TextIssue result = fix(_start, _length, _message, _replacement);
    result.fixStart = _fixStart;
    result.fixLength = _fixLength;
    result.fixLabel = _label;
    // Se subraya de una punta a la otra: la pregunta entera, no solo su signo.
    result.spanStart = std::min(_start, _fixStart);
    result.spanLength = std::max(_start + _length, _fixStart + _fixLength) - result.spanStart;
    return result;
}

/** ¿La palabra que termina justo antes de _end es una abreviatura (Sr., etc., pág.)? */
bool isAbbreviation(const QString& _text, int _end)
{
    int start = _end;
    while (start > 0 && (_text.at(start - 1).isLetter() || _text.at(start - 1) == '.')) {
        --start;
    }
    const QString word = _text.mid(start, _end - start).toLower();
    if (word.size() == 1 || word.contains('.')) {
        return true; // "a. m.", "J. R."
    }
    static const QSet<QString> abbreviations = {
        "sr", "sra", "srta", "dr", "dra", "lic", "ing", "mtro", "mtra", "prof", "profa", "etc",
        "pág", "págs", "núm", "aprox", "vs", "ej", "ud", "uds", "av", "col", "cap", "fig",
        "vol", "tel", "int", "ext", "aprox", "dpto", "depto", "esq",
    };
    return abbreviations.contains(word);
}

QString quoted(const QString& _sign)
{
    return QStringLiteral("«%1»").arg(_sign);
}

} // namespace

QVector<TextIssue> check(const QString& _text, const Options& _options)
{
    QVector<TextIssue> issues;
    const QString& t = _text;

    // Espacios de más entre palabras.
    {
        static const auto re = rx(R"((?<=\S)( {2,})(?=\S))");
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            issues.append(fix(m.capturedStart(1), m.capturedLength(1),
                              QStringLiteral("Hay espacios de más."), " "));
        }
    }
    // Espacio antes de un signo que se pega a la palabra anterior.
    {
        static const auto re = rx(R"((?<=\S)( +)([,;:?!)\]»”]|\.(?!\.)))");
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            issues.append(fix(m.capturedStart(1), m.capturedLength(1),
                              QStringLiteral("Sobra el espacio antes de %1.").arg(quoted(m.captured(2))),
                              QString()));
        }
    }
    // Espacio después de un signo de apertura.
    {
        static const auto re = rx(R"((?<![\p{L}\p{N}])([¿¡(«“\[])( +)(?=\S))");
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            issues.append(fix(m.capturedStart(2), m.capturedLength(2),
                              QStringLiteral("Sobra el espacio después de %1.").arg(quoted(m.captured(1))),
                              QString()));
        }
    }
    // Falta espacio después de , ; : ? !
    {
        static const auto re = rx(R"(([,;:?!])(?=\p{L}))");
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            issues.append(fix(m.capturedStart(1), 1,
                              QStringLiteral("Falta un espacio después de %1.").arg(quoted(m.captured(1))),
                              m.captured(1) + " "));
        }
    }
    // Falta espacio después del punto entre dos palabras ("casa.Luego").
    {
        static const auto re = rx(R"((?<=\p{Ll}{2})\.(?=\p{Lu}))");
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            issues.append(fix(m.capturedStart(), 1,
                              QStringLiteral("Falta un espacio después del punto."), ". "));
        }
    }
    // Falta espacio antes de ¿ ¡ (
    {
        static const auto re = rx(R"((?<=[\p{L}\p{N}.,;:?!])([¿¡(]))");
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            const int after = m.capturedEnd(1);
            const QChar sign = m.captured(1).at(0);
            if ((after >= t.size() || t.at(after).isSpace()) && sign != '(') {
                // "vida¡ ¡¿Cómo…": el signo de apertura está cerrando.
                const QString closing = sign == QChar(u'¡') ? QStringLiteral("!") : QStringLiteral("?");
                issues.append(fix(m.capturedStart(1), 1,
                                  QStringLiteral("Aquí se cierra: va %1.").arg(quoted(closing)), closing));
                continue;
            }
            issues.append(fix(m.capturedStart(1), 1,
                              QStringLiteral("Falta un espacio antes de %1.").arg(quoted(m.captured(1))),
                              " " + m.captured(1)));
        }
    }
    // Signos dobles y puntos que no son ni uno ni tres.
    {
        static const auto re = rx(R"((,{2,}|;{2,}|:{2,}|\.{2,}))");
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            const QString run = m.captured(1);
            if (run == QStringLiteral("...")) {
                continue;
            }
            if (run.startsWith('.')) {
                issues.append(fix(m.capturedStart(1), run.size(),
                                  QStringLiteral("Son un punto o tres (puntos suspensivos)."),
                                  run.size() == 2 ? QStringLiteral(".") : QStringLiteral("...")));
            } else {
                issues.append(fix(m.capturedStart(1), run.size(),
                                  QStringLiteral("Signo repetido."), run.left(1)));
            }
        }
    }
    // "?." y "!.": el signo de cierre ya termina la oración.
    {
        static const auto re = rx(R"((?<=[?!])\.(?!\.))");
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            issues.append(fix(m.capturedStart(), 1,
                              QStringLiteral("Después de «?» o «!» no va punto: ya cierran la oración."),
                              QString()));
        }
    }

    // Signos de apertura y cierre, oración por oración.
    {
        struct Open {
            QChar sign;
            int at;
        };
        QVector<Open> open;
        int sentenceStart = 0;
        // Cierra lo que quedó abierto. _end: el punto que termina la oración (se cambia por el
        // signo que falta) o -1 si el texto se acaba (el signo se añade al final).
        auto closeSentence = [&](int _end) {
            for (const auto& o : std::as_const(open)) {
                const bool question = o.sign == QChar(u'¿');
                const QString sign = question ? QStringLiteral("?") : QStringLiteral("!");
                int fixAt = _end;
                int fixLength = 1;
                if (fixAt < 0) {
                    fixAt = int(t.size());
                    while (fixAt > 0 && t.at(fixAt - 1).isSpace()) {
                        --fixAt;
                    }
                    fixLength = 0;
                }
                issues.append(fixElsewhere(
                    o.at, 1,
                    question ? QStringLiteral("Falta cerrar la pregunta con «?».")
                             : QStringLiteral("Falta cerrar la exclamación con «!»."),
                    fixAt, fixLength, sign, QStringLiteral("Cerrar con «%1»").arg(sign)));
            }
            open.clear();
        };
        // Donde empieza la oración: después de espacios, rayas y guiones de diálogo.
        auto openingPoint = [&](int _from) {
            int at = _from;
            while (at < t.size()
                   && (t.at(at).isSpace() || t.at(at) == '-' || t.at(at) == QChar(u'—')
                       || t.at(at) == QChar(u'«') || t.at(at) == '"')) {
                ++at;
            }
            return at;
        };
        for (int i = 0; i < t.size(); ++i) {
            const QChar c = t.at(i);
            const bool closingByMistake = (c == QChar(u'¿') || c == QChar(u'¡')) && i > 0
                && t.at(i - 1).isLetterOrNumber() && (i + 1 >= t.size() || t.at(i + 1).isSpace());
            if (closingByMistake) {
                const QChar opener = c;
                auto found = std::find_if(open.rbegin(), open.rend(),
                                          [&](const Open& _o) { return _o.sign == opener; });
                if (found != open.rend()) {
                    open.erase(std::next(found).base());
                }
                sentenceStart = i + 1;
            } else if (c == QChar(u'¿') || c == QChar(u'¡')) {
                open.append({ c, i });
            } else if (c == '?' || c == '!') {
                const QChar opener = c == '?' ? QChar(u'¿') : QChar(u'¡');
                auto found = std::find_if(open.rbegin(), open.rend(),
                                          [&](const Open& _o) { return _o.sign == opener; });
                if (found == open.rend()) {
                    const int at = std::min(openingPoint(sentenceStart), i);
                    issues.append(fixElsewhere(
                        i, 1,
                        c == '?' ? QStringLiteral("Falta el signo de apertura «¿».")
                                 : QStringLiteral("Falta el signo de apertura «¡»."),
                        at, 0, QString(opener), QStringLiteral("Abrir con «%1»").arg(opener)));
                } else {
                    open.erase(std::next(found).base());
                }
                // «?» y «!» seguidos («?!») son el mismo cierre.
                if (!(i + 1 < t.size() && (t.at(i + 1) == '?' || t.at(i + 1) == '!'))) {
                    sentenceStart = i + 1;
                }
            } else if (c == '.' && !(i + 1 < t.size() && t.at(i + 1) == '.')
                       && !(i > 0 && t.at(i - 1) == '.') && !isAbbreviation(t, i)) {
                closeSentence(i);
                sentenceStart = i + 1;
            }
        }
        closeSentence(-1);
    }

    // Paréntesis y comillas sin pareja.
    {
        auto pairs = [&](QChar _open, QChar _close, const QString& _name) {
            QVector<int> stack;
            for (int i = 0; i < t.size(); ++i) {
                if (t.at(i) == _open) {
                    stack.append(i);
                } else if (t.at(i) == _close) {
                    if (stack.isEmpty()) {
                        issues.append(fix(i, 1, QStringLiteral("Se cierra %1 que no se abrió.").arg(_name),
                                          QString()));
                    } else {
                        stack.removeLast();
                    }
                }
            }
            for (int at : std::as_const(stack)) {
                // Lo más probable: falta cerrarlo al final del párrafo.
                int end = int(t.size());
                while (end > at + 1 && t.at(end - 1).isSpace()) {
                    --end;
                }
                if (end > 0 && (t.at(end - 1) == '.' || t.at(end - 1) == ',')) {
                    --end;
                }
                issues.append(fixElsewhere(at, 1,
                                           QStringLiteral("Se abre %1 que no se cierra.").arg(_name),
                                           end, 0, QString(_close),
                                           QStringLiteral("Cerrar con «%1» al final").arg(_close)));
            }
        };
        pairs('(', ')', QStringLiteral("un paréntesis"));
        pairs(QChar(u'«'), QChar(u'»'), QStringLiteral("unas comillas"));
        pairs(QChar(u'“'), QChar(u'”'), QStringLiteral("unas comillas"));
        const int straight = int(t.count('"'));
        if (straight % 2 == 1) {
            issues.append(fix(int(t.lastIndexOf('"')), 1,
                              QStringLiteral("Unas comillas se abren y no se cierran."), QString()));
        }
    }

    // Minúscula después de punto.
    {
        static const auto re = rx(R"((?<!\.)\.\s+(\p{Ll}))");
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            if (isAbbreviation(t, m.capturedStart())) {
                continue;
            }
            issues.append(fix(m.capturedStart(1), 1,
                              QStringLiteral("Después de punto va mayúscula."),
                              m.captured(1).toUpper()));
        }
    }
    // Minúscula al empezar el párrafo (sin contar comillas, rayas ni signos de apertura).
    if (_options.sentenceStart) {
        static const auto re = rx(R"(^[\s«“"'¿¡(—–-]*(\p{L}))");
        const auto m = re.match(t);
        if (m.hasMatch() && m.captured(1).at(0).isLower() && !t.trimmed().startsWith("...")
            && !t.trimmed().startsWith(QChar(u'…'))) {
            issues.append(fix(m.capturedStart(1), 1, QStringLiteral("La oración empieza con mayúscula."),
                              m.captured(1).toUpper()));
        }
    }

    // Palabra repetida.
    if (_options.repeatedWords) {
        static const auto re = rx(R"(\b(\p{L}+)(\s+)(\1)\b)", true);
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            issues.append(fix(m.capturedStart(2), m.capturedLength(2) + m.capturedLength(3),
                              QStringLiteral("«%1» está repetida.").arg(m.captured(3)), QString()));
        }
    }

    // Coma delante de «pero».
    {
        static const auto re = rx(R"((\p{L}+)( )(pero)\b)");
        static const QSet<QString> notConjunction = {
            "un", "el", "ningún", "algún", "este", "ese", "aquel", "sin", "cada", "otro", "su",
            "y", "o", "ni", "que", "mas",
        };
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            if (notConjunction.contains(m.captured(1).toLower())) {
                continue;
            }
            issues.append(fix(m.capturedStart(2), 1,
                              QStringLiteral("Delante de «pero» va coma."), ", "));
        }
    }
    // Coma después de un conector al empezar la oración.
    {
        static const auto re = rx(
            R"((?:^|[.?!]\s+|[¿¡])(Sin embargo|No obstante|Por lo tanto|Por consiguiente|Es decir|O sea|En cambio|Por último|Por otra parte|Por otro lado|En fin|Por ejemplo|De hecho)(?=\s+\p{L}))",
            true);
        for (auto it = re.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            issues.append(fix(m.capturedStart(1), m.capturedLength(1),
                              QStringLiteral("Después de «%1» va coma.").arg(m.captured(1)),
                              m.captured(1) + ","));
        }
    }

    // Uno por lugar, en orden.
    std::stable_sort(issues.begin(), issues.end(),
                     [](const TextIssue& _a, const TextIssue& _b) { return _a.start < _b.start; });
    QVector<TextIssue> result;
    int covered = -1;
    for (const auto& found : std::as_const(issues)) {
        if (found.start < covered) {
            continue;
        }
        result.append(found);
        covered = found.start + std::max(1, found.length);
    }
    return result;
}

} // namespace Punctuation
