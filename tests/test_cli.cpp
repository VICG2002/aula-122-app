// La línea de comandos (aula122) contra un proyecto temporal, y el archivo de estado que la app
// le deja. Nunca toca la Aula del autor: el estado va a un archivo temporal (AULA_ESTADO).
#include "storage/app_state.h"
#include "storage/project_folder.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

class TestCli : public QObject
{
    Q_OBJECT

    QTemporaryDir dir;
    QString projectPath;

    QJsonObject run(const QStringList& _args, int* _exit = nullptr)
    {
        QProcess process;
        process.start(AULA_CLI, _args);
        process.waitForFinished(10000);
        if (_exit) {
            *_exit = process.exitCode();
        }
        const QByteArray out = process.exitCode() == 0 ? process.readAllStandardOutput()
                                                       : process.readAllStandardError();
        return QJsonDocument::fromJson(out).object();
    }

private slots:
    void initTestCase()
    {
        qputenv("AULA_ESTADO", dir.filePath("estado.json").toUtf8());
        const auto project = ProjectFolder::create(dir.path(), "Prueba CLI",
                                                   Manuscript::Kind::Screenplay);
        QVERIFY(project.isValid());
        projectPath = project.path();
        QVERIFY(project.writeDocument(ProjectFolder::kTextFile,
                                      "INT. CASA DE ANA - NOCHE\n\nAna entra.\n\nANA\nHola.\n\n"
                                      "EXT. CALLE - DÍA\n\nBETO\nAdiós.\n"));
        QVERIFY(project.ensureMemoryEntry(ProjectFolder::kCharactersFolder, "ANA"));
        QVERIFY(project.ensureMemoryEntry(ProjectFolder::kLocationsFolder, "CALLE"));
    }

    void censusCountsLikeTheApp()
    {
        const auto census = run({ "censo", "-p", projectPath });
        QCOMPARE(census.value("escenas_del_guion").toInt(), 2);
        const auto characters = census.value("personajes").toArray();
        QCOMPARE(characters.size(), 1);
        QCOMPARE(characters.at(0).toObject().value("nombre").toString(), QString("ANA"));
        QCOMPARE(characters.at(0).toObject().value("numeros").toArray(), QJsonArray{ 1 });
        QCOMPARE(census.value("hablan_sin_ficha").toArray(), QJsonArray{ "BETO" });
        QCOMPARE(census.value("locaciones_sin_ficha").toArray(), QJsonArray{ "CASA DE ANA" });
    }

    void scenesAndFicha()
    {
        const auto scenes = run({ "escenas", "-p", projectPath }).value("escenas").toArray();
        QCOMPARE(scenes.size(), 2);
        QCOMPARE(scenes.at(1).toObject().value("locacion").toString(), QString("CALLE"));
        const auto ficha = run({ "ficha", "calle", "-p", projectPath });
        QCOMPARE(ficha.value("nombre").toString(), QString("CALLE"));
        QCOMPARE(ficha.value("escenas").toArray(), QJsonArray{ 2 });
    }

    void stateFollowsTheApp()
    {
        int exit = 0;
        QCOMPARE(run({ "estado" }).value("abierta").toBool(), false);
        // Sin -p y sin app abierta: error claro, no un proyecto cualquiera.
        run({ "censo" }, &exit);
        QCOMPARE(exit, 1);

        // Lo que publica la app (aquí, este proceso) lo ve la CLI.
        AppState::publish({ { "proyecto", projectPath }, { "documento", "texto.md" },
                            { "sin_guardar", true } });
        const auto state = run({ "estado" });
        QCOMPARE(state.value("abierta").toBool(), true);
        QCOMPARE(state.value("sin_guardar").toBool(), true);
        QCOMPARE(run({ "censo" }).value("escenas_del_guion").toInt(), 2);
    }
};

QTEST_GUILESS_MAIN(TestCli)
#include "test_cli.moc"
