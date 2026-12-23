#include "document/ficha.h"
#include "document/statistics.h"

#include <QtTest>

using Manuscript::Block;

class TestFicha : public QObject
{
    Q_OBJECT

private slots:
    /** La línea del tiempo (el autor, 22-dic): la hora heredada, interior/exterior y los cortes entre bloques. */
    void momentsAreInheritedAndTransitionsSplitBlocks()
    {
        using Manuscript::Block;
        using Statistics::Moment;
        const auto report = Statistics::compute({
            { Block::Transition, "FADE IN:" },
            { Block::SceneHeading, "EXT. CALLE - CONTINUO" }, { Block::Action, "Nada." },
            { Block::SceneHeading, "INT. CASA - NOCHE (MINI DV)" }, { Block::Action, "Nada." },
            { Block::SceneHeading, "INT./EXT. COCHE - CONTINUO" }, { Block::Action, "Nada." },
            { Block::Transition, "MATCH CUT:" },
            { Block::SceneHeading, "INT. CASA - MÁS TARDE" }, { Block::Action, "Nada." },
            { Block::Transition, "CORTE A:" }, { Block::Action, "Algo después del corte." },
            { Block::SceneHeading, "EXT. PATIO - TARDE" },
            { Block::SceneHeading, "EXT. PATIO" },
        });
        QVector<Moment> moments;
        QVector<bool> inherited;
        QStringList cuts, where;
        for (const auto& scene : report.scenes) {
            moments << scene.moment;
            inherited << scene.inherited;
            cuts << scene.transition;
            where << scene.intro;
        }
        QCOMPARE(moments, (QVector<Moment>{ Moment::Unknown, Moment::Night, Moment::Night, Moment::Night,
                                            Moment::Afternoon, Moment::Afternoon }));
        QCOMPARE(inherited, (QVector<bool>{ false, false, true, true, false, true }));
        QCOMPARE(cuts, (QStringList{ "FADE IN:", "", "", "MATCH CUT:", "", "" }));
        QCOMPARE(where, (QStringList{ "EXT.", "INT.", "INT./EXT.", "INT.", "EXT.", "EXT." }));
        const QList<QPair<QString, Moment>> said = {
            { "DÍA", Moment::Day }, { "OTRO DÍA", Moment::Day }, { "MEDIODÍA", Moment::Day }, { "MAÑANA", Moment::Morning },
            { "AMANECER", Moment::Morning }, { "OCASO", Moment::Dusk }, { "MEDIANOCHE", Moment::Night },
            { "MADRUGADA", Moment::Dawn }, { "NIGHT", Moment::Night }, { "MOMENTS LATER", Moment::Unknown }, { "", Moment::Unknown },
        };
        for (const auto& [text, moment] : said) {
            QVERIFY2(Statistics::momentOf(text) == moment, qPrintable(text));
        }
    }

    void roundTripKeepsWhatIsNotOfTheTemplate()
    {
        const QString original = "---\nrol: principal\nedad: 18\notra: cosa\n---\n# ROLÁN\n\n"
                                 "Notas sueltas.\n\n## Descripción en una frase\nVive en su cabeza.\n\n"
                                 "## Mis notas\nAlgo propio.\n";
        auto data = Ficha::parse(Ficha::Type::Character, original);
        QCOMPARE(data.values.value("rol"), QString("principal"));
        QCOMPARE(data.values.value("edad"), QString("18"));
        QCOMPARE(data.values.value("descripcion_breve"), QString("Vive en su cabeza."));
        QCOMPARE(data.preamble, QString("Notas sueltas."));
        QCOMPARE(data.extra.size(), 1);

        data.values.insert("nombre_real", "Rolán Rangel");
        data.values.remove("edad");
        const QString written = Ficha::write(Ficha::Type::Character, "ROLÁN", data, original);
        QVERIFY(written.contains("otra: cosa"));
        QVERIFY(!written.contains("edad:"));
        QVERIFY(written.contains("## Nombre real\nRolán Rangel"));
        QVERIFY(written.contains("## Mis notas\nAlgo propio."));
        QVERIFY(written.contains("Notas sueltas."));

        const auto again = Ficha::parse(Ficha::Type::Character, written);
        QCOMPARE(again.values, data.values);
        QCOMPARE(Ficha::write(Ficha::Type::Character, "ROLÁN", again, written), written);
    }

    void plainNoteIsKept()
    {
        const QString note = "# CASA DE ROLÁN\n\nUna casa vieja.\n";
        const auto data = Ficha::parse(Ficha::Type::Location, note);
        QCOMPARE(data.preamble, QString("Una casa vieja."));
        QCOMPARE(Ficha::write(Ficha::Type::Location, "CASA DE ROLÁN", data, note), note);
    }

    void statisticsCountScenesAndCast()
    {
        const QVector<Manuscript::Paragraph> script = {
            { Block::SceneHeading, "INT. CASA DE ROLÁN - NOCHE" },
            { Block::Action, "Rolán lee. Pirro entra." },
            { Block::Character, "ROLÁN" },
            { Block::Dialogue, "¿Qué haces aquí?" },
            { Block::SceneHeading, "EXT. CALLE - DÍA" },
            { Block::Action, "Rolán camina." },
            { Block::SceneHeading, "INT. CASA DE ROLÁN - DÍA (PRESENTE)" },
            { Block::Character, "PIRRO (O.S.)" },
            { Block::Dialogue, "Ya llegué." },
        };
        const auto report = Statistics::compute(script, {}, { "Pirro", "-" });
        QCOMPARE(report.scenes.size(), 3);
        QCOMPARE(report.intros.value("INT."), 2);
        QCOMPARE(report.intros.value("EXT."), 1);
        QCOMPARE(report.times.value("DÍA"), 2);
        QCOMPARE(report.locations.first().name, QString("CASA DE ROLÁN"));
        QCOMPARE(report.locations.first().scenes, 2);
        QCOMPARE(report.characters.size(), 2);
        const auto rolan = report.characters.at(0).name == "ROLÁN" ? report.characters.at(0)
                                                                    : report.characters.at(1);
        QCOMPARE(rolan.dialogues, 1);
        QCOMPARE(rolan.words, 3);
        QCOMPARE(rolan.mentions, 2);
        QCOMPARE(rolan.speakingScenes, 1);
        QCOMPARE(rolan.nonspeakingScenes, 1);
        QVERIFY(report.pages > 0);
        QCOMPARE(Statistics::duration(1.5), QString("1:30"));
    }
};

QTEST_GUILESS_MAIN(TestFicha)
#include "test_ficha.moc"
