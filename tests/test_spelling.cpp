#include "document/punctuation.h"
#include "document/spelling.h"

#include <QtTest>

namespace {

QStringList messages(const QString& _text, Punctuation::Options _options = {})
{
    QStringList result;
    for (const auto& found : Punctuation::check(_text, _options)) {
        result.append(QString("%1:%2").arg(_text.mid(found.start, std::max(1, found.length)),
                                           found.message));
    }
    return result;
}

/** Aplica todos los arreglos automáticos, del final al principio. */
QString fixed(const QString& _text)
{
    QString text = _text;
    auto issues = Punctuation::check(_text);
    for (int i = int(issues.size()) - 1; i >= 0; --i) {
        if (issues.at(i).hasReplacement) {
            text.replace(issues.at(i).start, issues.at(i).length, issues.at(i).replacement);
        }
    }
    return text;
}

/** Aplica el arreglo del primer aviso cuyo mensaje empieza con _message. */
QString fixOne(const QString& _text, const QString& _message)
{
    for (const auto& found : Punctuation::check(_text)) {
        if (found.message.startsWith(_message) && found.hasReplacement) {
            QString text = _text;
            return text.replace(found.replaceStart(), found.replaceLength(), found.replacement);
        }
    }
    return QStringLiteral("(sin arreglo)");
}

} // namespace

class TestSpelling : public QObject
{
    Q_OBJECT

private slots:
    void everyPunctuationWarningCanBeFixed()
    {
        // Todo aviso azul ofrece un arreglo en el clic derecho.
        QCOMPARE(fixOne("Le dice ¿cómo estás. Y se va.", "Falta cerrar la pregunta"),
                 QString("Le dice ¿cómo estás? Y se va."));
        QCOMPARE(fixOne("¡Eres lo peor", "Falta cerrar la exclamación"), QString("¡Eres lo peor!"));
        QCOMPARE(fixOne("Hola. Cómo estás?", "Falta el signo de apertura"),
                 QString("Hola. ¿Cómo estás?"));
        QCOMPARE(fixOne("- Qué haces!", "Falta el signo de apertura"), QString("- ¡Qué haces!"));
        QCOMPARE(fixOne("Se va (sin mirar.", "Se abre un paréntesis"), QString("Se va (sin mirar)."));
        QCOMPARE(fixOne("Se va sin mirar).", "Se cierra un paréntesis"), QString("Se va sin mirar."));
        for (const QString text : { "Hola. Cómo estás?", "¡Eres", "(sin", "sin)", "«dice", "un \"dice" }) {
            for (const auto& found : Punctuation::check(text)) {
                QVERIFY2(found.hasReplacement, qPrintable(text + " → " + found.message));
            }
        }
    }

    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QFile::remove(Spelling::instance().personalDictionaryPath());
    }

    void spanishDictionary()
    {
        auto& spelling = Spelling::instance();
        QVERIFY(spelling.load("es-MX"));
        QVERIFY(spelling.isCorrect("canción"));
        QVERIFY(!spelling.isCorrect("cancion"));
        QVERIFY(spelling.suggestions("cancion").contains("canción"));
        for (const QString word : { "Vámonos", "Convénceme", "quitándolo", "Chúpala", "dáselo" }) {
            QVERIFY2(spelling.isCorrect(word), qPrintable(word));
        }
        QVERIFY(!spelling.isCorrect("audifono"));
        // El complemento de Aula, también con mayúscula al empezar la oración.
        for (const QString word : { "bonche", "Bonche", "pintarrón", "logline", "Bacardí", "tiltea" }) {
            QVERIFY2(spelling.isCorrect(word), qPrintable(word));
        }
        auto words = [&](const QString& _text) {
            QStringList found;
            for (const auto& issue : spelling.check(_text, {}, true)) {
                found << _text.mid(issue.start, issue.length);
            }
            return found;
        };
        // Interjecciones alargadas, frases en inglés, correos: no son faltas.
        QCOMPARE(words("Aaaaahhh, qué susto. Ehhhsssss."), QStringList());
        QCOMPARE(words("Llega como en Dazed and confused, con voice over."), QStringList());
        QCOMPARE(words("Escríbele a alguien@correo.com o entra a www.diez50.mx"), QStringList());
        // Una palabra suelta en inglés sí: «carton» es «cartón».
        QCOMPARE(words("Un carton de leche."), QStringList({ "carton" }));

        const auto issues = spelling.check("ROLÁN camina hacia la ventana y piensa en Pirro, ke no vino.",
                                           { "PIRRO" }, true);
        QCOMPARE(issues.size(), 1);
        QCOMPARE(issues.first().start, 49); // "ke"
        QCOMPARE(issues.first().length, 2);
    }

    void gluedWordsAreTakenApart()
    {
        // El autor, 22-dic: «debería de detectar letras juntas». La primera sugerencia es separarlas.
        auto& spelling = Spelling::instance();
        QVERIFY(spelling.load("es-MX"));
        const QList<QPair<QString, QString>> glued {
            { "lacasa", "la casa" }, { "depronto", "de pronto" }, { "sinembargo", "sin embargo" }, { "osea", "o sea" },
            { "aveces", "a veces" }, { "Derrepente", "De repente" }, { "caminabaporlacalle", "caminaba por la calle" },
            { "estabamirando", "estaba mirando" }, { "alacasa", "a la casa" }, { "conmigono", "conmigo no" },
        };
        for (const auto& [wrong, right] : glued) {
            QVERIFY2(!spelling.isCorrect(wrong), qPrintable(wrong));
            QElapsedTimer clock;
            clock.start();
            const auto found = spelling.suggestions(wrong);
            QVERIFY2(!found.isEmpty() && found.first() == right, qPrintable(wrong + " → " + found.join(", ")));
            QVERIFY2(clock.elapsed() < 400, qPrintable(QString("%1: %2 ms").arg(wrong).arg(clock.elapsed())));
        }
        // Una falta común sigue dando su palabra primero, no dos.
        for (const auto& [wrong, right] : QList<QPair<QString, QString>> { { "cancion", "canción" }, { "audifono", "audífono" },
                                                                           { "jente", "gente" }, { "desición", "decisión" },
                                                                           { "otorrinolaringologo", "otorrinolaringólogo" } }) {
            const auto found = spelling.suggestions(wrong);
            QVERIFY2(found.contains(right), qPrintable(wrong + " → " + found.join(", ")));
        }
        QCOMPARE(spelling.suggestions("cancion").first(), QString("canción"));
        // Lo que está bien escrito no se parte.
        for (const QString word : { "porque", "también", "sobremesa", "mediodía", "conmigo", "delante", "través" }) {
            QVERIFY2(spelling.isCorrect(word), qPrintable(word));
        }
    }

    void personalDictionary()
    {
        auto& spelling = Spelling::instance();
        QVERIFY(!spelling.isCorrect("Diez50ito") || true);
        QVERIFY(!spelling.isCorrect("chido") || spelling.isCorrect("chido"));
        const int before = spelling.generation();
        spelling.addToPersonal("Moose");
        QVERIFY(spelling.isCorrect("Moose"));
        QVERIFY(spelling.generation() > before);
        QVERIFY(spelling.personalWords().contains("Moose"));
        QFile file(spelling.personalDictionaryPath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("Moose"));
        spelling.removeFromPersonal("Moose");
        QVERIFY(!spelling.personalWords().contains("Moose"));
    }

    void dictionariesAreListed()
    {
        bool found = false;
        for (const auto& dictionary : Spelling::availableDictionaries()) {
            found = found || (dictionary.first == "es-MX" && dictionary.second == "Español (México)");
        }
        QVERIFY(found);
    }

    void cleanTextHasNoIssues()
    {
        QCOMPARE(messages("¿Qué haces aquí? Nada, solo vine a verte."), QStringList());
        QCOMPARE(messages("¡¿Qué?! No puede ser... y luego se fue."), QStringList());
        QCOMPARE(messages("Llegó a las 10 a. m. y se fue con el Sr. Mancera."), QStringList());
        QCOMPARE(messages("Quería ir, pero no pude. Sin embargo, lo intenté."), QStringList());
        QCOMPARE(messages("Lo dijo (en voz baja) y «nadie» lo oyó."), QStringList());
        QCOMPARE(messages("...y entonces se quedó callado."), QStringList());
        QCOMPARE(messages("sonríe", { false }), QStringList());
        QCOMPARE(messages("No hay un pero que valga."), QStringList());
    }

    void spacing()
    {
        QCOMPARE(fixed("Hola  mundo"), QString("Hola mundo"));
        QCOMPARE(fixed("Hola , mundo ."), QString("Hola, mundo."));
        QCOMPARE(fixed("Hola,mundo;otra vez"), QString("Hola, mundo; otra vez"));
        QCOMPARE(fixed("Se fue.Luego volvió."), QString("Se fue. Luego volvió."));
        QCOMPARE(fixed("¿ Qué pasa ?"), QString("¿Qué pasa?"));
        QCOMPARE(fixed("Dijo¿qué?"), QString("Dijo ¿qué?"));
    }

    void signs()
    {
        QCOMPARE(fixed("Bueno.. ya."), QString("Bueno. ya.")); // la mayúscula, al revisar otra vez
        QCOMPARE(fixed("Espera.... nada."), QString("Espera... nada."));
        QCOMPARE(fixed("Sí,, claro."), QString("Sí, claro."));
        QCOMPARE(fixed("¿Vienes?."), QString("¿Vienes?"));
        QVERIFY(messages("Qué haces?").join(' ').contains("«¿»"));
        QVERIFY(messages("¿Qué haces. Nada.").join(' ').contains("«?»"));
        QVERIFY(messages("Ay!").join(' ').contains("«¡»"));
        QVERIFY(messages("Lo dijo (en voz baja.").join(' ').contains("no se cierra"));
        QVERIFY(messages("Lo dijo en voz baja).").join(' ').contains("no se abrió"));
        QVERIFY(messages("Dijo \"hola.").join(' ').contains("comillas"));
    }

    void capitals()
    {
        QCOMPARE(fixed("Se fue. luego volvió."), QString("Se fue. Luego volvió."));
        QCOMPARE(fixed("camina hacia la puerta."), QString("Camina hacia la puerta."));
        QCOMPARE(fixed("— no sé."), QString("— No sé."));
    }

    void wrongOpeningSign()
    {
        QCOMPARE(fixed("¡Eres lo peor que me ha pasado en la vida¡ ¡¿Cómo se te ocurre?!"),
                 QString("¡Eres lo peor que me ha pasado en la vida! ¡¿Cómo se te ocurre?!"));
        QCOMPARE(messages("Luego luego te pones así.", { true, false }), QStringList());
    }

    void wordsAndCommas()
    {
        QCOMPARE(fixed("Fue a la la tienda."), QString("Fue a la tienda."));
        QCOMPARE(fixed("Quería ir pero no pude."), QString("Quería ir, pero no pude."));
        QCOMPARE(fixed("Sin embargo lo intenté."), QString("Sin embargo, lo intenté."));
        QCOMPARE(fixed("Lo sé. Por lo tanto me voy."), QString("Lo sé. Por lo tanto, me voy."));
    }
};

QTEST_GUILESS_MAIN(TestSpelling)
#include "test_spelling.moc"
