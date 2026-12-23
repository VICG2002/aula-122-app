#include "document/manuscript.h"

#include <QtTest>

using namespace Manuscript;

namespace QTest {
template <>
char* toString(const Paragraph& _p)
{
    return qstrdup(QString("[%1] %2").arg(int(_p.type)).arg(_p.text).toUtf8().constData());
}
} // namespace QTest

class TestManuscript : public QObject
{
    Q_OBJECT

private slots:
    /** El diálogo dual va como en Fountain: «NOMBRE ^» en el segundo (el autor, 22-dic). */
    void dualDialogueRoundTrips()
    {
        QVector<Paragraph> script = { { Block::Character, "ROLÁN" }, { Block::Dialogue, "¡Ven!" },
                                      { Block::Character, "VERO (V.O.)" }, { Block::Parenthetical, "(a la vez)" },
                                      { Block::Dialogue, "¡No!" }, { Block::Action, "Silencio." },
                                      { Block::Character, "ANA" }, { Block::Dialogue, "Sola." } };
        script[2].dual = true;
        const QString text = write(Kind::Screenplay, script);
        QVERIFY2(text.contains("\nVERO (V.O.) ^\n(a la vez)\n"), qPrintable(text));
        QCOMPARE(parse(Kind::Screenplay, text), script);
        QCOMPARE(write(Kind::Screenplay, parse(Kind::Screenplay, text)), text);
        const auto pairs = dualPairs(script);
        QCOMPARE(pairs.size(), 1);
        QCOMPARE(pairs.first().left, 0);
        QCOMPARE(pairs.first().right, 2);
        QCOMPARE(pairs.first().end, 5);
        // Tres seguidos: el tercero no puede ir a la derecha de una pareja.
        script.remove(5);
        script[5].dual = true;
        QCOMPARE(dualPairs(script).size(), 1);
        // Sin un diálogo arriba no hay con quién.
        QVERIFY(dualPairs({ { Block::Action, "Nada." }, script.at(2), script.at(3) }).isEmpty());
    }

    void screenplayRoundTrips()
    {
        const QVector<Paragraph> script = {
            { Block::SceneHeading, "INT. CASA DE ROLÁN - NOCHE" },
            { Block::Action, "Rolán entra. No enciende la luz." },
            { Block::Character, "ROLÁN" },
            { Block::Parenthetical, "(en voz baja)" },
            { Block::Dialogue, "¿Hay alguien?" },
            { Block::Dialogue, "Violeta, sé que estás aquí." },
            { Block::Action, "SILENCIO." },
            { Block::Action, "INT. no es un encabezado aquí." },
            { Block::Action, "!exclamación al principio" },
            { Block::Character, "VIOLETA (V.O.)" },
            { Block::Dialogue, "Aquí." },
            { Block::Transition, "CORTE A:" },
            { Block::SceneHeading, "JARDÍN DE LA CASA - AMANECER" },
            { Block::Shot, "PLANO DETALLE: LAS MANOS" },
            { Block::Character, "PIRRO" },
            { Block::Action, "Pirro no dice nada." },
            { Block::Transition, "CUT TO:" },
            { Block::SceneHeading, "EXT. CALLE - DÍA" },
        };
        const QString fountain = write(Kind::Screenplay, script);
        QCOMPARE(parse(Kind::Screenplay, fountain), script);
        // Y escribir lo leído da exactamente el mismo archivo.
        QCOMPARE(write(Kind::Screenplay, parse(Kind::Screenplay, fountain)), fountain);
    }

    /** Un diálogo o una acotación sin personaje arriba conserva su tipo al reabrir (renglón "@"). */
    void dialogueWithoutCharacterKeepsItsType()
    {
        const QVector<Paragraph> script{ { Block::Dialogue, "Hola a todos." },
                                         { Block::Action, "Entra Pirro." },
                                         { Block::Parenthetical, "(bajito)" },
                                         { Block::Dialogue, "Adiós." },
                                         { Block::Action, "Se va." },
                                         { Block::Dialogue, "(ríe) No puede ser." },
                                         { Block::Character, "ROLÁN" },
                                         { Block::Dialogue, "Ya." } };
        const QString fountain = write(Kind::Screenplay, script);
        QCOMPARE(fountain,
                 QString("@\nHola a todos.\n\nEntra Pirro.\n\n@\n(bajito)\nAdiós.\n\nSe va.\n\n"
                         "@\n!(ríe) No puede ser.\n\nROLÁN\nYa.\n"));
        QCOMPARE(parse(Kind::Screenplay, fountain), script);
        // Lo que ya tenía personaje no cambia, y una acción "@" sigue siendo acción.
        QCOMPARE(write(Kind::Screenplay, { { Block::Character, "ROLÁN" }, { Block::Dialogue, "Ya." } }),
                 QString("ROLÁN\nYa.\n"));
        QCOMPARE(parse(Kind::Screenplay, write(Kind::Screenplay, { { Block::Action, "@" } })).first().type,
                 Block::Action);
    }

    /** En el guion, doble Intro también deja un renglón en blanco que sigue ahí al reabrir. */
    void screenplayKeepsBlankLines()
    {
        const QVector<Paragraph> script{ { Block::SceneHeading, "INT. CASA - DÍA" },
                                         { Block::Action, "Entra Pirro." },
                                         { Block::Action, "" },
                                         { Block::Action, "Se sienta." },
                                         { Block::Character, "ROLÁN" },
                                         { Block::Action, "" },
                                         { Block::Dialogue, "Hola." },
                                         { Block::Action, "" },
                                         { Block::Action, "" },
                                         { Block::Character, "PIRRO" },
                                         { Block::Dialogue, "Adiós." } };
        const QString fountain = write(Kind::Screenplay, script);
        QCOMPARE(fountain, QString("INT. CASA - DÍA\n\nEntra Pirro.\n\n\nSe sienta.\n\n@ROLÁN\n\n\n@\nHola."
                                   "\n\n\n\nPIRRO\nAdiós.\n"));
        QCOMPARE(parse(Kind::Screenplay, fountain), script);
        QCOMPARE(write(Kind::Screenplay, { { Block::Action, "" }, { Block::Action, "A." },
                                           { Block::Action, "" } }),
                 QString("A.\n"));
    }

    void screenplayWritesReadableFountain()
    {
        const QString fountain = write(Kind::Screenplay,
                                       { { Block::SceneHeading, "int. cocina - día" },
                                         { Block::Action, "Hierve el agua." },
                                         { Block::Character, "jorge" },
                                         { Block::Dialogue, "Ya." } });
        QCOMPARE(fountain, QString("INT. COCINA - DÍA\n\nHierve el agua.\n\nJORGE\nYa.\n"));
    }

    void screenplayKeepsBlankParagraphBetweenText()
    {
        // Un párrafo de puros espacios cuenta como renglón en blanco (el autor, 20-dic: se respetan).
        const QString fountain = write(
            Kind::Screenplay,
            { { Block::Action, "Uno." }, { Block::Action, "  " }, { Block::Action, "Dos." } });
        QCOMPARE(fountain, QString("Uno.\n\n\nDos.\n"));
    }

    void screenplayReadsExternalFountain()
    {
        const QString fountain = "EXT. BRICK'S PATIO - DAY\n\n"
                                 "A gorgeous day.\nBirds sing.\n\n"
                                 "BRICK\n(quietly)\nHello.\n\n"
                                 "CUT TO:\n\n"
                                 ".FLASHBACK\n\n"
                                 "> FADE OUT.\n";
        const QVector<Paragraph> expected = {
            { Block::SceneHeading, "EXT. BRICK'S PATIO - DAY" },
            { Block::Action, "A gorgeous day." },
            { Block::Action, "Birds sing." },
            { Block::Character, "BRICK" },
            { Block::Parenthetical, "(quietly)" },
            { Block::Dialogue, "Hello." },
            { Block::Transition, "CUT TO:" },
            { Block::SceneHeading, "FLASHBACK" },
            { Block::Transition, "FADE OUT." },
        };
        QCOMPARE(parse(Kind::Screenplay, fountain), expected);
    }

    void emphasisRoundTrips()
    {
        using namespace Manuscript;
        // Guion: Fountain (**, *, _), con lo mezclado y los signos sueltos escapados.
        const QVector<Paragraph> screenplay = {
            { Block::SceneHeading, "INT. CASA - DIA" },
            { Block::Action, "Entra con prisa y mira el reloj: 5 * 3 = 15_x. C:\\",
              { { 0, 5, Bold }, { 6, 3, Bold | Italic }, { 10, 5, Italic }, { 18, 4, Underline } } },
            { Block::Character, "ROLÁN" },
            { Block::Parenthetical, "(en voz baja)", { { 1, 11, Italic } } },
            { Block::Dialogue, "No lo sé.", { { 3, 2, Underline } } },
        };
        const QString written = write(Kind::Screenplay, screenplay);
        QVERIFY2(written.contains("**Entra** ***con*** *prisa* y _mira_"), qPrintable(written));
        QVERIFY2(written.contains("5 \\* 3 = 15\\_x."), qPrintable(written));
        QVERIFY2(written.contains("(*en voz baja*)"), qPrintable(written));
        QCOMPARE(parse(Kind::Screenplay, written), screenplay);

        // Novela: <u> para subrayar ("_" es itálica en Markdown).
        const QVector<Paragraph> novel = {
            { Block::Paragraph, "Era una snake_case y algo subrayado.",
              { { 4, 3, Bold }, { 26, 9, Underline } } },
        };
        const QString prose = write(Kind::Novel, novel);
        QVERIFY2(prose.contains("snake_case") && prose.contains("<u>subrayado</u>"),
                 qPrintable(prose));
        QCOMPARE(parse(Kind::Novel, prose), novel);

        // Una "\\" del texto pegada a una marca no la escapa.
        const QVector<Paragraph> slash = { { Block::Paragraph, "a\\b", { { 2, 1, Bold } } } };
        QCOMPARE(parse(Kind::Novel, write(Kind::Novel, slash)), slash);

        // Una marca sin pareja es texto.
        QCOMPARE(parse(Kind::Screenplay, "Un * suelto.\n").first().text, QString("Un * suelto."));
        // Sin énfasis, el texto queda igual que antes.
        QCOMPARE(write(Kind::Novel, { { Block::Paragraph, "Hola." } }), QString("Hola.\n"));
    }

    void novelRoundTrips()
    {
        const QVector<Paragraph> novel = {
            { Block::Heading, "Capítulo uno" },
            { Block::Paragraph, "Era de noche cuando llegó." },
            { Block::Paragraph, "#hashtag al principio del párrafo." },
            { Block::Paragraph, "Otro párrafo, con «comillas» y ñ." },
        };
        const QString markdown = write(Kind::Novel, novel);
        QCOMPARE(markdown, QString("# Capítulo uno\n\nEra de noche cuando llegó.\n\n"
                                   "\\#hashtag al principio del párrafo.\n\n"
                                   "Otro párrafo, con «comillas» y ñ.\n"));
        QCOMPARE(parse(Kind::Novel, markdown), novel);
    }

    /** Doble Intro entre dos párrafos deja un renglón en blanco, y sigue ahí al reabrir. */
    void novelKeepsBlankLines()
    {
        const QVector<Paragraph> novel{ { Block::Paragraph, "Uno." },
                                        { Block::Paragraph, "" },
                                        { Block::Paragraph, "Dos." },
                                        { Block::Paragraph, "" },
                                        { Block::Paragraph, "" },
                                        { Block::Heading, "Tres" },
                                        { Block::Paragraph, "Cuatro." } };
        const QString md = write(Kind::Novel, novel);
        QCOMPARE(md, QString("Uno.\n\n\nDos.\n\n\n\n# Tres\n\nCuatro.\n"));
        QCOMPARE(parse(Kind::Novel, md), novel);
        // Al principio y al final no cuentan; sin vacíos, el archivo es el de siempre.
        QCOMPARE(write(Kind::Novel, { { Block::Paragraph, "" }, { Block::Paragraph, "A." },
                                      { Block::Paragraph, "" } }),
                 QString("A.\n"));
        QCOMPARE(write(Kind::Novel, { { Block::Paragraph, "A." }, { Block::Paragraph, "B." } }),
                 QString("A.\n\nB.\n"));
        QCOMPARE(parse(Kind::Novel, "\n\nA.\n\n\n").size(), 1);
    }

    void novelJoinsSoftLineBreaks()
    {
        QCOMPARE(parse(Kind::Novel, "Una línea\nque sigue.\n"),
                 (QVector<Paragraph> { { Block::Paragraph, "Una línea que sigue." } }));
    }

    void poemKeepsEveryLineAndStanza()
    {
        const QVector<Paragraph> poem = {
            { Block::Heading, "Olvido" },
            { Block::Verse, "" },
            { Block::Verse, "Primer verso" },
            { Block::Verse, "  segundo, sangrado a mano" },
            { Block::Verse, "" },
            { Block::Verse, "#tercero" },
            { Block::Verse, "" },
        };
        const QString markdown = write(Kind::Poem, poem);
        QCOMPARE(parse(Kind::Poem, markdown), poem);
    }

    void emptyDocumentsWriteNothing()
    {
        QCOMPARE(write(Kind::Screenplay, {}), QString());
        QCOMPARE(write(Kind::Novel, { { Block::Paragraph, "" } }), QString());
        QCOMPARE(write(Kind::Poem, { { Block::Verse, "" } }), QString());
        QVERIFY(parse(Kind::Poem, QString()).isEmpty());
    }

    void kindNamesRoundTrip()
    {
        for (auto kind : { Kind::Screenplay, Kind::Novel, Kind::Poem }) {
            QCOMPARE(kindFromString(kindToString(kind)), kind);
        }
        QCOMPARE(kindFromString("texto"), Kind::Novel);
    }

    void titlePageKeepsLinesAndAlignment()
    {
        using Manuscript::Block;
        const QVector<Manuscript::Paragraph> page = {
            { Block::TitleLeft, QString() },
            { Block::TitleMain, "EL ENCUENTRO" },
            { Block::TitleCenter, "Escrito por" },
            { Block::TitleLeft, QString() },
            { Block::TitleRight, "V.5.1" },
            { Block::TitleLeft, "> no es transición" },
            { Block::TitleLeft, "# no es título" },
            { Block::TitleLeft, "correo@ejemplo.com" },
        };
        const QString md = Manuscript::write(Manuscript::Kind::TitlePage, page);
        QCOMPARE(md, QString("\n# EL ENCUENTRO\n> Escrito por <\n\n>> V.5.1\n\\> no es transición\n"
                         "\\# no es título\ncorreo@ejemplo.com\n"));
        QCOMPARE(Manuscript::parse(Manuscript::Kind::TitlePage, md), page);
    }

    void titlePageTemplateCentersTheTitle()
    {
        const auto page = Manuscript::titlePageTemplate("Mi guion", Manuscript::Kind::Screenplay);
        bool found = false;
        for (const auto& line : page) {
            if (line.text == "MI GUION") {
                QCOMPARE(line.type, Manuscript::Block::TitleMain);
                found = true;
            }
        }
        QVERIFY(found);
    }

    void novelAndPoemKeepParagraphAlignment()
    {
        using namespace Manuscript;
        // Novela: centrado, a la derecha y un título a la izquierda; lo natural va sin marca.
        QVector<Paragraph> novel = { { Block::Heading, "Capítulo uno" },
                                     { Block::Paragraph, "Texto normal." },
                                     { Block::Paragraph, "Un centrado", {}, Align::Center },
                                     { Block::Paragraph, "Firma", {}, Align::Right },
                                     { Block::Heading, "Título a la izquierda", {}, Align::Left },
                                     { Block::Paragraph, "Con **negrita** dentro", {}, Align::Center } };
        novel[5] = decodeInline(Kind::Novel, Block::Paragraph, "Con **negrita** dentro");
        novel[5].align = Align::Center;
        const QString md = write(Kind::Novel, novel);
        QCOMPARE(md, QString("# Capítulo uno\n\nTexto normal.\n\n> Un centrado <\n\n>> Firma\n\n"
                             "<< # Título a la izquierda\n\n> Con **negrita** dentro <\n"));
        QCOMPARE(parse(Kind::Novel, md), novel);
        // Lo natural explícito se guarda como natural.
        QVector<Paragraph> natural = { { Block::Paragraph, "Izquierda", {}, Align::Left },
                                       { Block::Heading, "Centrado", {}, Align::Center } };
        QCOMPARE(write(Kind::Novel, natural), QString("Izquierda\n\n# Centrado\n"));
        // Un texto que se leería como marca se escapa; "> cita" sin "<" sigue igual (byte por byte).
        QVector<Paragraph> tricky = { { Block::Paragraph, ">> flechas" }, { Block::Paragraph, "> rodeado <" },
                                      { Block::Paragraph, "<< comillas" }, { Block::Paragraph, "> cita" } };
        const QString escaped = write(Kind::Novel, tricky);
        QCOMPARE(escaped, QString("\\>> flechas\n\n\\> rodeado <\n\n\\<< comillas\n\n> cita\n"));
        QCOMPARE(parse(Kind::Novel, escaped), tricky);
        // Un .md viejo con "> cita" se lee igual que antes.
        QCOMPARE(parse(Kind::Novel, "> cita de alguien\n").first().text, QString("> cita de alguien"));
        QCOMPARE(parse(Kind::Novel, "> cita de alguien\n").first().align, Align::Natural);

        // Poema: verso por verso, el blanco entre estrofas sin marca.
        QVector<Paragraph> poem = { { Block::Heading, "Poema" },
                                    { Block::Verse, "verso centrado", {}, Align::Center },
                                    { Block::Verse, "verso normal" },
                                    { Block::Verse, QString() },
                                    { Block::Verse, "a la derecha", {}, Align::Right } };
        const QString poemMd = write(Kind::Poem, poem);
        QCOMPARE(poemMd, QString("# Poema\n> verso centrado <\nverso normal\n\n>> a la derecha\n"));
        QCOMPARE(parse(Kind::Poem, poemMd), poem);
        // El guion no lleva alineación propia.
        QVector<Paragraph> screenplay = { { Block::Action, "Algo pasa.", {}, Align::Center } };
        QVERIFY(!write(Kind::Screenplay, screenplay).contains('>'));
    }

    void titlePageAuthor()
    {
        auto page = titlePageTemplate("Ficción", Kind::Novel, kFirstVersion, "Ana Autora");
        QCOMPARE(versionIn(page), QString(kFirstVersion));
        bool found = false;
        for (const auto& p : page) {
            found = found || (p.type == Block::TitleCenter && p.text == "Ana Autora");
        }
        QVERIFY(found);

        // Una página sin renglón de autor lo gana debajo del crédito, antes de la versión.
        const QVector<Paragraph> bare = {
            { Block::TitleMain, "FICCIÓN" },
            { Block::TitleCenter, "de" },
            { Block::TitleLeft, "" },
            { Block::TitleCenter, "V.2.0" },
        };
        const auto withIt = withAuthor(bare, "Ana Autora");
        QCOMPARE(withIt.size(), 6);
        QCOMPARE(withIt.at(3), (Paragraph{ Block::TitleCenter, "Ana Autora" }));
        QCOMPARE(withIt.last().text, QString("V.2.0"));
        QCOMPARE(withAuthor(withIt, "Otro"), withIt); // no se pisa
        QVERIFY(!isCreditLine("Ficción"));
        QVERIFY(isCreditLine("Escrito por"));
    }
};

QTEST_GUILESS_MAIN(TestManuscript)
#include "test_manuscript.moc"
