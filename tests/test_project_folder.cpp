#include "storage/project_undo.h"
#include "storage/project_folder.h"
#include "storage/backups.h"
#include "storage/marks.h"
#include "storage/open_document.h"
#include "storage/safe_write.h"
#include "storage/file_watch.h"
#include "storage/memory_tidy.h"

#include <QFile>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "document/work_time.h"
#include "storage/memory_tidy.h"

#include <QtTest>

class TestProjectFolder : public QObject
{
    Q_OBJECT

private slots:
    void createsFolderWithProjectAndText()
    {
        QTemporaryDir dir;
        QString error;
        const auto project = ProjectFolder::create(dir.path(), "El encuentro: prueba", Manuscript::Kind::Novel, &error);
        QVERIFY2(project.isValid(), qPrintable(error));
        QCOMPARE(project.title(), QString("El encuentro: prueba"));
        // Los dos puntos no pueden ir en el nombre de carpeta.
        QVERIFY(project.path().endsWith("El encuentro- prueba"));
        QVERIFY(QFile::exists(project.textFilePath()));
        QCOMPARE(project.readText(), QString());
    }

    void refusesToOverwriteAFolderWithContent()
    {
        QTemporaryDir dir;
        QVERIFY(ProjectFolder::create(dir.path(), "Poemas").isValid());
        QString error;
        QVERIFY(!ProjectFolder::create(dir.path(), "Poemas", Manuscript::Kind::Novel, &error).isValid());
        QVERIFY(!error.isEmpty());
    }

    void writesAndReadsUnicodeText()
    {
        QTemporaryDir dir;
        const auto project = ProjectFolder::create(dir.path(), "Cuento");
        const QString text = "Ñandú, «cigüeña» — acción.\n\nSegunda línea\n";
        QVERIFY(project.writeText(text));
        QCOMPARE(project.readText(), text);
        QCOMPARE(project.firstLine(), QString("Ñandú, «cigüeña» — acción."));
    }

    void titleWithQuotesRoundTrips()
    {
        QTemporaryDir dir;
        const auto project = ProjectFolder::create(dir.path(), R"(Dijo "no" \ y se fue)");
        QCOMPARE(project.title(), QString(R"(Dijo "no" \ y se fue)"));
    }

    void titleFallsBackToFolderName()
    {
        QTemporaryDir dir;
        const auto project = ProjectFolder::create(dir.path(), "Sin titulo");
        QFile file(project.projectFilePath());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("---\ntipo: texto\n---\n");
        file.close();
        QCOMPARE(project.title(), QString("Sin titulo"));
    }

    void conflictCopyLeavesTextUntouched()
    {
        QTemporaryDir dir;
        const auto project = ProjectFolder::create(dir.path(), "Choque");
        QVERIFY(project.writeText("la de fuera\n"));
        const QString copy = project.writeConflictCopy("la mía\n");
        QVERIFY(!copy.isEmpty());
        QCOMPARE(project.readText(), QString("la de fuera\n"));
        QFile file(copy);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(file.readAll()), QString("la mía\n"));
    }

    void keepsKindAndFont()
    {
        QTemporaryDir dir;
        const auto project
            = ProjectFolder::create(dir.path(), "Faro", Manuscript::Kind::Screenplay);
        QCOMPARE(project.kind(), Manuscript::Kind::Screenplay);
        QCOMPARE(project.fontFamily(), QString());
        QVERIFY(project.setFontFamily("Courier Prime"));
        QCOMPARE(project.fontFamily(), QString("Courier Prime"));
        QCOMPARE(project.title(), QString("Faro"));
        QCOMPARE(project.kind(), Manuscript::Kind::Screenplay);
        QVERIFY(project.setFontFamily(QString()));
        QCOMPARE(project.fontFamily(), QString());
        QCOMPARE(project.kind(), Manuscript::Kind::Screenplay);
    }

    void plainFolderIsNotAProject()
    {
        QTemporaryDir dir;
        QVERIFY(!ProjectFolder::isProject(dir.path()));
    }

    void newProjectHasTitlePageAndText()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Varios", Manuscript::Kind::Screenplay);
        const auto docs = project.documents();
        QCOMPARE(docs.size(), 2);
        QCOMPARE(docs.at(0).kind, Manuscript::Kind::TitlePage);
        QCOMPARE(docs.at(1).file, QString("texto.md"));
        QCOMPARE(project.mainDocument().file, QString("texto.md"));
        QVERIFY(project.readDocument("portada.md").contains("# VARIOS"));
        // La ficha conserva lo demás.
        QCOMPARE(project.title(), QString("Varios"));
        QCOMPARE(project.kind(), Manuscript::Kind::Screenplay);
    }

    void addRenameAndRemoveDocuments()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Docs", Manuscript::Kind::Novel);
        const auto notes = project.addDocument(Manuscript::Kind::Novel, "Notas: sueltas", "hola\n");
        QCOMPARE(notes.file, QString("notas- sueltas.md"));
        const auto again = project.addDocument(Manuscript::Kind::Poem, "Notas: sueltas");
        QCOMPARE(again.file, QString("notas- sueltas 2.md"));
        QCOMPARE(project.documents().size(), 4);
        QVERIFY(project.renameDocument(notes.file, "Apuntes"));
        QCOMPARE(project.documents().at(2).title, QString("Apuntes"));
        QVERIFY(project.removeDocument(notes.file));
        QCOMPARE(project.documents().size(), 3);
        // Nada se borra: el archivo quedó en la papelera del proyecto.
        QDir trash(QDir(project.path()).filePath("_papelera"));
        QCOMPARE(trash.entryList(QDir::Files).size(), 1);
        QVERIFY(!QFileInfo::exists(project.documentPath(notes.file)));
        // Con la ficha reescrita, el título y el tipo siguen ahí.
        QCOMPARE(project.title(), QString("Docs"));
    }

    void oldProjectWithoutListHasItsText()
    {
        QTemporaryDir dir;
        QFile card(QDir(dir.path()).filePath("_proyecto.md"));
        QVERIFY(card.open(QIODevice::WriteOnly));
        card.write("---\ntitulo: Viejo\ntipo: poema\n---\n");
        card.close();
        ProjectFolder project(dir.path());
        const auto docs = project.documents();
        QCOMPARE(docs.size(), 1);
        QCOMPARE(docs.first().file, QString("texto.md"));
        QCOMPARE(docs.first().kind, Manuscript::Kind::Poem);
    }

    void projectSheetKeepsTitleSynopsisAndCover()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Ficha", Manuscript::Kind::Screenplay);
        QVERIFY(project.isValid());
        QVERIFY(project.setSynopsis("Rolán busca a Violeta.\n\nSegundo párrafo."));
        QVERIFY(project.setTitle("El encuentro: \"de los perdidos\""));
        QCOMPARE(project.title(), QString("El encuentro: \"de los perdidos\""));
        QCOMPARE(project.synopsis(), QString("Rolán busca a Violeta.\n\nSegundo párrafo."));
        QCOMPARE(project.documents().size(), 2); // la lista de documentos sigue ahí
        QCOMPARE(project.kind(), Manuscript::Kind::Screenplay);

        // Portada: la anterior va a la papelera, nunca se borra.
        const QString image = QDir(dir.path()).filePath("foto.png");
        QFile file(image);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("png");
        file.close();
        QVERIFY(project.setCoverImage(image));
        QVERIFY(project.coverImagePath().endsWith("cubierta.png"));
        QVERIFY(project.setCoverImage(image));
        QVERIFY(project.setCoverImage({}));
        QVERIFY(project.coverImagePath().isEmpty());
        QCOMPARE(QDir(project.path() + "/_papelera").entryList({ "cubierta*" }, QDir::Files).size(), 2);
        QVERIFY(QFileInfo::exists(image)); // el original no se toca
    }

    void versionsOfADocument()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Faro", Manuscript::Kind::Screenplay);
        // Todo documento empieza en V.1.0, y la página de título la dice.
        QCOMPARE(project.mainDocument().version, QString("V.1.0"));
        QCOMPARE(project.documents().first().title, QString("Página de título"));
        QVERIFY(project.readDocument("portada.md").contains("V.1.0"));
        QVERIFY(project.writeDocument("texto.md", "INT. CASA - NOCHE\n"));
        project.addDocument(Manuscript::Kind::Novel, "Sinopsis");

        QCOMPARE(project.nextVersion("texto.md"), QString("V.2.0"));
        const auto second = project.addVersion("texto.md", "V.2.0");
        QCOMPARE(second.file, QString("texto V.2.0.md"));
        QCOMPARE(project.readDocument(second.file), QString("INT. CASA - NOCHE\n"));
        // La versión nueva queda junto a la anterior, antes de la sinopsis.
        const auto groups = project.documentGroups();
        QCOMPARE(groups.size(), 3);
        QCOMPARE(groups.at(1).versions.size(), 2);
        QCOMPARE(project.documents().at(2).file, second.file);
        QCOMPARE(project.nextVersion(second.file), QString("V.3.0"));

        // El nombre es del documento entero: lo cambian todas sus versiones.
        QVERIFY(project.renameDocument(second.file, "Guion de rodaje"));
        QCOMPARE(project.groupOf("texto.md").versions.size(), 2);
        QCOMPARE(project.groupOf("texto.md").title, QString("Guion de rodaje"));

        QVERIFY(project.setTitlePageVersion("V.2.0"));
        const QString page = project.readDocument("portada.md");
        QVERIFY(page.contains("V.2.0"));
        QVERIFY(!page.contains("V.1.0"));
    }

    void titlePageVersionIsAdoptedNotOverwritten()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Viejo", Manuscript::Kind::Screenplay);
        // Un proyecto de antes de las versiones: la lista no las guarda y la portada dice 4.2.
        QFile card(project.projectFilePath());
        QVERIFY(card.open(QIODevice::ReadOnly));
        QString text = QString::fromUtf8(card.readAll()).replace(" | V.1.0", "");
        card.close();
        QVERIFY(card.open(QIODevice::WriteOnly | QIODevice::Truncate));
        card.write(text.toUtf8());
        card.close();
        const auto page = Manuscript::withVersion(
            Manuscript::parse(Manuscript::Kind::TitlePage, project.readDocument("portada.md")),
            "Versión 4.2");
        QVERIFY(project.writeDocument("portada.md", Manuscript::write(Manuscript::Kind::TitlePage, page)));
        project.adoptTitlePageVersion();
        QCOMPARE(project.mainDocument().version, QString("Versión 4.2"));
        QCOMPARE(project.nextVersion("texto.md"), QString("V.5.0"));
    }

    void taglineLoglineAndHiddenItems()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Ficha", Manuscript::Kind::Screenplay);
        QVERIFY(project.setTagline("No hay encuentro sin extravío."));
        QVERIFY(project.setLogline("Rolán, \"dibujante\", viaja:\ncon Pirro."));
        QCOMPARE(project.tagline(), QString("No hay encuentro sin extravío."));
        QCOMPARE(project.logline(), QString("Rolán, \"dibujante\", viaja: con Pirro."));
        QVERIFY(project.setHidden("Sinopsis", true));
        QVERIFY(project.setHidden(ProjectFolder::memoryKey("personajes"), true));
        QCOMPARE(project.hiddenItems(), QStringList({ "Sinopsis", "memoria/personajes" }));
        QVERIFY(project.setHidden("Sinopsis", false));
        QCOMPARE(project.hiddenItems(), QStringList({ "memoria/personajes" }));
        QCOMPARE(project.documents().size(), 2);
        QCOMPARE(project.title(), QString("Ficha"));
    }

    void memoryPhotoFollowsItsFicha()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Fotos", Manuscript::Kind::Screenplay);
        const auto added = project.addMemoryEntry("personajes", "Violeta");
        QVERIFY(project.memoryPhotoPath(added.file).isEmpty());
        const QString source = dir.filePath("retrato.jpg");
        QFile image(source);
        QVERIFY(image.open(QIODevice::WriteOnly));
        image.write("jpg");
        image.close();
        QVERIFY(project.setMemoryPhoto(added.file, source));
        QCOMPARE(QFileInfo(project.memoryPhotoPath(added.file)).fileName(), QString("Violeta.jpg"));
        // Al renombrar la ficha, la foto la sigue; al cambiarla, la anterior va a la papelera.
        QVERIFY(project.renameDocument(added.file, "Doña Clara"));
        QCOMPARE(QFileInfo(project.memoryPhotoPath("personajes/Doña Clara.md")).fileName(),
                 QString("Doña Clara.jpg"));
        QVERIFY(project.setMemoryPhoto("personajes/Doña Clara.md", source));
        QCOMPARE(QDir(project.path() + "/_papelera").entryList({ "Doña Clara*.jpg" }).size(), 1);
        QVERIFY(project.removeDocument("personajes/Doña Clara.md"));
        QVERIFY(project.memoryPhotoPath("personajes/Doña Clara.md").isEmpty());
        QCOMPARE(QDir(project.path() + "/_papelera").entryList({ "Doña Clara*.jpg" }).size(), 2);
    }

    void workTimeAddsUpByDay()
    {
        QTemporaryDir dir;
        const QDate day(2026, 12, 8);
        QVERIFY(WorkTime::add(dir.path(), day, 30, 90));
        QVERIFY(WorkTime::add(dir.path(), day, 10, 0));
        QVERIFY(WorkTime::add(dir.path(), day.addDays(-1), 5, 5));
        const auto days = WorkTime::load(dir.path());
        QCOMPARE(days.size(), 2);
        QCOMPARE(days.at(0).date, day.addDays(-1));
        QCOMPARE(days.at(1).writing, 40);
        QCOMPARE(days.at(1).thinking, 90);
        QCOMPARE(WorkTime::format(3900), QString("1 h 05 min"));
    }

    void workTimeKeepsEachPlace()
    {
        QTemporaryDir dir;
        const QDate day(2026, 12, 20);
        QVERIFY(WorkTime::add(dir.path(), day, 30, 90)); // de antes del desglose: sin lugar
        QVERIFY(WorkTime::add(dir.path(), day, { { "texto.md", { 50, 10 } }, { WorkTime::kCork, { 5, 100 } } }));
        QVERIFY(WorkTime::add(dir.path(), day, { { "texto.md", { 10, 0 } }, { "personajes/ROLÁN.md", { 20, 20 } } }));
        const auto days = WorkTime::load(dir.path());
        QCOMPARE(days.size(), 1);
        const auto& d = days.first();
        QCOMPARE(d.writing, 30 + 55 + 10 + 20);
        QCOMPARE(d.thinking, 90 + 110 + 20);
        QCOMPARE(d.places.size(), 3);
        QCOMPARE(d.places.value("texto.md").writing, 60);
        QCOMPARE(d.places.value(WorkTime::kCork).thinking, 100);
        QCOMPARE(d.places.value("personajes/ROLÁN.md").total(), 40);
    }

    /** La racha y la costumbre salen de reglas fijas, y lo que no se midió no se inventa. */
    void writingHabits()
    {
        const QDate today(2026, 12, 22); // martes
        QVector<WorkTime::Day> days;
        const auto add = [&](int _ago, int _writing, int _hour = -1) {
            WorkTime::Day day{ today.addDays(-_ago), _writing, 600, {}, {} };
            if (_hour >= 0) {
                day.hours.insert(_hour, { _writing, 0 });
            }
            days.append(day);
        };
        QCOMPARE(WorkTime::habits({}, today).streak, 0);
        QCOMPARE(WorkTime::habits({}, today).bestWeekday, -1);
        add(1, 900);
        add(2, 900);
        add(3, 20); // abrirlo no es escribir
        add(4, 900);
        auto h = WorkTime::habits(days, today);
        QCOMPARE(h.streak, 2); // hoy todavía no: sigue viva
        QVERIFY(!h.today && !h.partKnown && !h.hoursSince.isValid());
        QCOMPARE(h.bestWeekday, -1); // cuatro días no hacen costumbre
        add(0, 120);
        h = WorkTime::habits(days, today);
        QCOMPARE(h.streak, 3);
        QVERIFY(h.today);
        QCOMPARE(h.longest, 3);
        add(-1, 9000); // una fecha del futuro no cuenta
        QCOMPARE(WorkTime::habits(days, today).streak, 3);

        // Dos proyectos el mismo día son un día.
        const auto merged = WorkTime::merge({ { { today, 30, 0, {}, { { 9, { 30, 0 } } } } }, { { today, 40, 5, {}, { { 9, { 40, 5 } } } } } });
        QCOMPARE(merged.size(), 1);
        QCOMPARE(merged.first().writing, 70);
        QCOMPARE(merged.first().hours.value(9).writing, 70);
        QCOMPARE(WorkTime::habits(merged, today).streak, 1);

        // Diez semanas: los jueves, de noche, y más en el último mes.
        days.clear();
        for (int i = 0; i < 70; ++i) {
            const bool thursday = today.addDays(-i).dayOfWeek() == 4;
            add(i, thursday ? 3600 : i % 2 ? 300 : 0, i < 28 ? (thursday ? 21 : 10) : -1);
        }
        h = WorkTime::habits(days, today);
        QCOMPARE(h.bestWeekday, 3);
        QVERIFY(h.partKnown && h.comparable);
        QCOMPARE(int(h.bestPart), int(WorkTime::DayPart::Night));
        QCOMPARE(h.hoursSince, today.addDays(-27));
        QCOMPARE(h.weekday[3], 3600);

        // En el disco: la hora se suma y lo de antes se conserva.
        QTemporaryDir dir;
        QVERIFY(WorkTime::add(dir.path(), today, { { "texto.md", { 50, 10 } } }));
        QVERIFY(WorkTime::add(dir.path(), today, { { "texto.md", { 10, 0 } } }, QMap<int, WorkTime::Time>{ { 21, { 10, 0 } } }));
        QVERIFY(WorkTime::add(dir.path(), today, { { "texto.md", { 5, 2 } } }, QMap<int, WorkTime::Time>{ { 21, { 5, 2 } } }));
        const auto saved = WorkTime::load(dir.path()).first();
        QCOMPARE(saved.writing, 65);
        QCOMPARE(saved.hours.size(), 1);
        QCOMPARE(saved.hours.value(21).writing, 15);
        QCOMPARE(saved.places.value("texto.md").writing, 65);
    }

    /** Lo que se cambia en la memoria regresa idéntico, y lo escrito después nunca se pisa. */
    void undoingTheMemoryNeverOverwrites()
    {
        QTemporaryDir dir;
        QString error;
        auto p = ProjectFolder::create(dir.path(), "Memoria", Manuscript::Kind::Screenplay, &error);
        QVERIFY(p.isValid());
        const auto a = p.addMemoryEntry(ProjectFolder::kCharactersFolder, "ANA", &error);
        const auto b = p.addMemoryEntry(ProjectFolder::kCharactersFolder, "BETO", &error);
        const auto before = ProjectUndo::readMemory(p);
        QVERIFY(p.removeDocument(b.file));
        QVERIFY(p.writeDocument(a.file, "Otra Ana.\n", &error));
        p.addMemoryEntry(ProjectFolder::kCharactersFolder, "CARLA", &error);
        const auto after = ProjectUndo::readMemory(p);
        int left = -1;
        QVERIFY(ProjectUndo::moveMemory(p, after, before, &left, &error));
        QCOMPARE(left, 0);
        QCOMPARE(ProjectUndo::readMemory(p), before);
        QVERIFY(ProjectUndo::moveMemory(p, before, after, &left, &error));
        QCOMPARE(ProjectUndo::readMemory(p), after);
        // Ana cambia después: se queda; lo demás regresa.
        QVERIFY(p.writeDocument(a.file, "Ana, escrita después.\n", &error));
        QVERIFY(ProjectUndo::moveMemory(p, after, before, &left, &error));
        QCOMPARE(left, 1);
        const auto now = ProjectUndo::readMemory(p);
        QCOMPARE(now.value(a.file), QByteArray("Ana, escrita después.\n"));
        QCOMPARE(now.value(b.file), before.value(b.file));
        QCOMPARE(now.size(), 2);
        // Una ficha que no se pudo leer al anotar el paso no «sobra»: deshacer no la toca.
        const QString path = p.documentPath(a.file);
        QVERIFY(QFile::setPermissions(path, QFileDevice::Permissions()));
        const auto blind = ProjectUndo::readMemory(p);
        QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
        QVERIFY(ProjectUndo::moveMemory(p, now, blind, &left, &error));
        QCOMPARE(left, 1);
        QCOMPARE(ProjectUndo::readMemory(p), now);
    }

    void memoryFromTheScreenplay()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Memoria", Manuscript::Kind::Screenplay);
        QVERIFY(project.writeDocument(
            "texto.md",
            "INT. CASA DE ROLÁN - NOCHE\n\nROLÁN\nHola.\n\nPIRRO (CONT'D)\nAdiós.\n\n"
            "EXT. TEATRO - DÍA\n\nROLÁN (V.O.)\nOtra vez.\n"));
        QCOMPARE(project.fillMemoryFromScreenplay("personajes"), 2);
        QCOMPARE(project.fillMemoryFromScreenplay("personajes"), 0); // no duplica
        QCOMPARE(project.fillMemoryFromScreenplay("locaciones"), 2);
        const auto characters = project.memoryEntries("personajes");
        QCOMPARE(characters.size(), 2);
        QCOMPARE(characters.at(0).title, QString("PIRRO"));
        QCOMPARE(characters.at(1).file, QString("personajes/ROLÁN.md"));
        QCOMPARE(project.memoryEntries("locaciones").at(0).title, QString("CASA DE ROLÁN"));
        QCOMPARE(project.findDocument("personajes/ROLÁN.md").title, QString("ROLÁN"));

        const auto added = project.addMemoryEntry("personajes", "Violeta");
        QCOMPARE(added.file, QString("personajes/Violeta.md"));
        QVERIFY(project.renameDocument(added.file, "Doña Clara"));
        QVERIFY(QFileInfo::exists(project.documentPath("personajes/Doña Clara.md")));
        QVERIFY(project.removeDocument("personajes/Doña Clara.md"));
        QCOMPARE(project.memoryEntries("personajes").size(), 2);
        QCOMPARE(QDir(project.path() + "/_papelera").entryList(QDir::Files).size(), 1);
        QCOMPARE(project.documents().size(), 2); // la lista no se toca
    }

    void memoryNamesAndAutomaticEntries()
    {
        QCOMPARE(ProjectFolder::characterName("Rolán (V.O.)"), QString("ROLÁN"));
        QCOMPARE(ProjectFolder::characterName("PIRRO (CONT'D)"), QString("PIRRO"));
        QCOMPARE(ProjectFolder::locationName("INT./EXT. CASA DE ROLÁN - NOCHE"),
                 QString("CASA DE ROLÁN"));
        QCOMPARE(ProjectFolder::locationName("EXT. TEATRO"), QString("TEATRO"));

        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Auto", Manuscript::Kind::Screenplay);
        QVERIFY(project.ensureMemoryEntry("personajes", "ROLÁN"));
        QVERIFY(!project.ensureMemoryEntry("personajes", "Rolán")); // ya está
        QVERIFY(!project.ensureMemoryEntry("personajes", "  "));
        QCOMPARE(project.memoryEntries("personajes").size(), 1);
        QCOMPARE(project.currentScreenplayFile(), QString("texto.md"));
    }

    void countsAppearancesInDialogueAndAction()
    {
        using Manuscript::Block;
        const QVector<Manuscript::Paragraph> script = {
            { Block::SceneHeading, "INT. CASA DE ROLÁN - NOCHE" },
            { Block::Action, "Rolán entra. Mira a Violeta, que no lo ve." },
            { Block::Character, "ROLÁN" },
            { Block::Dialogue, "¿Violeta?" },
            { Block::Character, "ROLÁN (CONT'D)" },
            { Block::Dialogue, "Nada." },
            { Block::SceneHeading, "EXT. TEATRO - DÍA" },
            { Block::Action, "Los romanos cantan. VIOLETA espera." },
            { Block::SceneHeading, "INT. CASA DE ROLÁN - DÍA" },
            { Block::Action, "Vacía." },
        };
        const auto characters = ProjectFolder::countAppearances(
            script, "personajes", { "ROLÁN", "Violeta", "PIRRO" });
        QCOMPARE(characters.value("ROLÁN").dialogues, 2);
        QCOMPARE(characters.value("ROLÁN").actions, 1); // "romanos" no cuenta
        QCOMPARE(characters.value("ROLÁN").scenes, 1);
        QCOMPARE(characters.value("VIOLETA").dialogues, 0); // dicha en un diálogo, no cuenta
        QCOMPARE(characters.value("VIOLETA").actions, 2);
        QCOMPARE(characters.value("VIOLETA").scenes, 2);
        QCOMPARE(characters.value("ROLÁN").sceneNumbers, QVector<int>({ 1 }));
        QCOMPARE(characters.value("VIOLETA").sceneNumbers, QVector<int>({ 1, 2 }));
        QCOMPARE(characters.value("PIRRO").total(), 0);

        const auto locations = ProjectFolder::countAppearances(script, "locaciones",
                                                               { "CASA DE ROLÁN", "TEATRO" });
        QCOMPARE(locations.value("CASA DE ROLÁN").scenes, 2);
        QCOMPARE(locations.value("TEATRO").scenes, 1);
        QCOMPARE(locations.value("CASA DE ROLÁN").sceneNumbers, QVector<int>({ 1, 3 }));
        QCOMPARE(locations.value("TEATRO").sceneNumbers, QVector<int>({ 2 }));
    }

    void backupsKeepTheNewestAndSkipUnchanged()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path() + "/proyectos", "Guion", Manuscript::Kind::Screenplay);
        const QString backups = dir.path() + "/copias";
        QString error;
        const QString first = Backups::make(project.path(), backups, 2, &error);
        QVERIFY2(!first.isEmpty(), qPrintable(error));
        QVERIFY(QFileInfo::exists(first + "/_proyecto.md"));
        // Sin cambios no hay otra copia.
        QCOMPARE(Backups::make(project.path(), backups, 2), first);
        QCOMPARE(Backups::list(project.path(), backups).size(), 1);

        for (int i = 0; i < 3; ++i) {
            QTest::qWait(1100); // la copia lleva la hora con segundos
            project.writeDocument(project.currentScreenplayFile(), QString("ROLÁN\nVersión %1.\n").arg(i));
            QVERIFY(!Backups::make(project.path(), backups, 2, &error).isEmpty());
        }
        const auto copies = Backups::list(project.path(), backups);
        QCOMPARE(copies.size(), 2);
        QFile newest(copies.first().path + "/" + project.currentScreenplayFile());
        QVERIFY(newest.open(QIODevice::ReadOnly));
        QVERIFY(newest.readAll().contains("Versión 2."));
        // Nunca dentro del propio proyecto.
        QVERIFY(Backups::make(project.path(), project.path() + "/copias", 2).isEmpty());
    }

    void tidyMemoryMergesAndDiscards()
    {
        QCOMPARE(ProjectFolder::nameKey("Rolán"), ProjectFolder::nameKey("ROLAN"));
        QCOMPARE(ProjectFolder::nameKey("INSTITUTO MORELOS -PASILLOS"),
                 ProjectFolder::nameKey("Instituto Morelos - pasillos"));
        QVERIFY(ProjectFolder::nameKey("-").isEmpty());

        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Guion", Manuscript::Kind::Screenplay);
        project.writeDocument(project.currentScreenplayFile(),
                              "INT. AREA DE FUMAR - NOCHE\n\nRolan fuma.\n\nROLAN\nYa.\n");
        project.addMemoryEntry("personajes", "ROLÁN");
        project.writeDocument("personajes/ROLÁN.md", "---\nedad: 18\n---\n# ROLÁN\n");
        project.addMemoryEntry("personajes", "ROLAN");
        project.addMemoryEntry("personajes", "FIN");
        project.addMemoryEntry("personajes", "-");
        project.addMemoryEntry("locaciones", "ÁREA DE FUMAR");
        project.addMemoryEntry("locaciones", "AREA DE FUMAR");
        // "ROLAN" en el guion cuenta para "ROLÁN", y no se crea otra ficha.
        QVERIFY(!project.ensureMemoryEntry("personajes", "ROLAN"));
        QCOMPARE(ProjectFolder::countAppearances(
                     Manuscript::parse(Manuscript::Kind::Screenplay,
                                       project.readDocument(project.currentScreenplayFile())),
                     "personajes", { "ROLÁN" })
                     .value("ROLÁN")
                     .dialogues,
                 1);

        const auto plan = MemoryTidy::plan(project);
        QVERIFY(MemoryTidy::apply(project, plan));
        QStringList characters;
        for (const auto& entry : project.memoryEntries("personajes")) {
            characters.append(entry.title);
        }
        QCOMPARE(characters, QStringList{ "ROLÁN" });
        QVERIFY(project.readDocument("personajes/ROLÁN.md").contains("edad: 18"));
        QCOMPARE(project.memoryEntries("locaciones").size(), 1);
        QCOMPARE(project.memoryEntries("locaciones").first().title, QString("ÁREA DE FUMAR"));
        // Nada se borra: está en la papelera.
        QCOMPARE(QDir(dir.path() + "/Guion/_papelera").entryList({ "*.md" }).size(), 4);
    }

    void titleEndingInDotKeepsItsVersions()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Guion", Manuscript::Kind::Screenplay);
        const auto created = project.addDocument(Manuscript::Kind::Novel,
                                                 "PROPUESTA DE DIRECCIÓN.", "Texto.\n");
        QCOMPARE(created.file, QString("propuesta de dirección.md"));
        QVERIFY(!project.findDocument(created.file).file.isEmpty());
        const auto named = project.addVersion(created.file, "CONVOCATORIA V1.0");
        QCOMPARE(project.findDocument(named.file).version, QString("CONVOCATORIA V1.0"));
        QCOMPARE(project.findDocument(named.file).title, QString("PROPUESTA DE DIRECCIÓN."));
        QCOMPARE(project.groupOf(created.file).versions.size(), 2);
        QVERIFY(project.setDocumentColor(created.file, "#ff7401"));
        QCOMPARE(project.documentColor(created.file), QString("#ff7401"));
        // El principal de un proyecto de guion es el guion, aunque otro vaya antes.
        QCOMPARE(project.mainDocument().kind, Manuscript::Kind::Screenplay);
    }

    void authorGoesToTheTitlePage()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Novela", Manuscript::Kind::Novel);
        ProjectFolder::Document page;
        for (const auto& document : project.documents()) {
            if (document.kind == Manuscript::Kind::TitlePage && page.file.isEmpty()) {
                page = document;
            }
        }
        const QString template_ = Manuscript::write(
            Manuscript::Kind::TitlePage, Manuscript::titlePageTemplate("Novela", Manuscript::Kind::Novel));
        if (page.file.isEmpty()) {
            page = project.addDocument(Manuscript::Kind::TitlePage, "Página de título", template_);
        } else {
            QVERIFY(project.writeDocument(page.file, template_));
        }
        QVERIFY(!page.file.isEmpty());
        QVERIFY(project.setAuthor("Ana Autora"));
        QCOMPARE(project.author(), QString("Ana Autora"));
        QVERIFY(project.setTitlePageAuthor("Ana Autora"));
        QVERIFY(project.readDocument(page.file).contains("> Ana Autora <"));
        // Lo escrito a mano no se pisa; el autor anterior sí se cambia.
        QVERIFY(project.setTitlePageAuthor("Otro", "Nadie"));
        QVERIFY(project.readDocument(page.file).contains("> Ana Autora <"));
        QVERIFY(project.setTitlePageAuthor("A. Autora", "Ana Autora"));
        QVERIFY(project.readDocument(page.file).contains("> A. Autora <"));
        // Cambiado a propósito (Ajustes): se pone aunque la página diga otro nombre.
        QVERIFY(project.setTitlePageAuthor("Ana Autora Segunda", "Nadie", nullptr, true));
        QCOMPARE(Manuscript::authorOf(Manuscript::parse(Manuscript::Kind::TitlePage,
                                                        project.readDocument(page.file))),
                 QString("Ana Autora Segunda"));
    }

    // --- Que una lectura fallida no borre nada (auditoría del 20-dic) ---------------------------

    static void putFile(const QString& _path, const QByteArray& _bytes)
    {
        QFile file(_path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(_bytes), _bytes.size());
    }
    static void readable(const QString& _path, bool _on)
    {
        QVERIFY(QFile::setPermissions(_path, _on ? QFile::ReadOwner | QFile::WriteOwner
                                                 : QFileDevice::Permissions()));
    }

    void otherEncodingsKeepTheirAccents()
    {
        QCOMPARE(ProjectFolder::decodeText(QString("Rolán —«sí»").toUtf8()), QString("Rolán —«sí»"));
        // Windows: acentos en Latin-1; comillas, raya y puntos suspensivos en 0x80–0x9F.
        QCOMPARE(ProjectFolder::decodeText("Rol\xE1n \x97 \x93s\xED\x94\x85"),
                 QString::fromUtf8("Rolán — “sí”…"));
        QCOMPARE(ProjectFolder::decodeText(QByteArray("\xFF\xFE\xE1\x00!\x00", 6)),
                 QString::fromUtf8("á!"));
        QCOMPARE(ProjectFolder::decodeText(QByteArray("\xFE\xFF\x00\xE1\x00!", 6)),
                 QString::fromUtf8("á!"));
    }

    void unreadableCardKeepsTheDocumentList()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Faro", Manuscript::Kind::Screenplay);
        project.addDocument(Manuscript::Kind::Novel, "Sinopsis");
        project.setLogline("Un hombre busca.");
        QFile card(project.projectFilePath());
        QVERIFY(card.open(QIODevice::ReadOnly));
        const QByteArray before = card.readAll();
        card.close();

        for (const bool empty : { false, true }) {
            if (empty) {
                putFile(project.projectFilePath(), "");
            } else {
                readable(project.projectFilePath(), false);
            }
            QString error;
            QVERIFY(project.addDocument(Manuscript::Kind::Novel, "Notas", "x", &error).file.isEmpty());
            QVERIFY(!error.isEmpty());
            QVERIFY(project.addVersion("texto.md", "V.2.0").file.isEmpty());
            QVERIFY(!project.renameDocument("sinopsis.md", "Otra"));
            QVERIFY(!project.removeDocument("sinopsis.md"));
            QVERIFY(!project.setVersion("texto.md", "V.9.0"));
            QVERIFY(!project.setHidden("Sinopsis", true));
            QVERIFY(!project.setDocumentColor("texto.md", "#ff0000"));
            QVERIFY(QFileInfo::exists(project.documentPath("sinopsis.md")));
            if (!empty) {
                readable(project.projectFilePath(), true);
                QVERIFY(card.open(QIODevice::ReadOnly));
                QCOMPARE(card.readAll(), before);
                card.close();
            }
        }
    }

    void changingTheImageNeverLosesTheOldOne()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Póster", Manuscript::Kind::Screenplay);
        putFile(dir.filePath("a.png"), "primera");
        QVERIFY(project.setCoverImage(dir.filePath("a.png")));
        // Elegir la que ya está puesta.
        QVERIFY(project.setCoverImage(project.coverImagePath()));
        QFile cover(project.coverImagePath());
        QVERIFY(cover.open(QIODevice::ReadOnly));
        QCOMPARE(cover.readAll(), QByteArray("primera"));
        cover.close();
        // Una que no se puede copiar no quita la que hay.
        QVERIFY(!project.setCoverImage(dir.filePath("no-existe.jpg")));
        QVERIFY(project.coverImagePath().endsWith("cubierta.png"));
        // De .png a .jpg: queda una sola.
        putFile(dir.filePath("b.jpg"), "segunda");
        QVERIFY(project.setCoverImage(dir.filePath("b.jpg")));
        QCOMPARE(QDir(project.path()).entryList({ "cubierta*" }, QDir::Files),
                 QStringList{ "cubierta.jpg" });
    }

    void veryLongNamesFit()
    {
        QTemporaryDir dir;
        const QString longTitle = QString("Ñandú é ").repeated(60);
        QString error;
        auto project = ProjectFolder::create(dir.path(), longTitle, Manuscript::Kind::Screenplay, &error);
        QVERIFY2(project.isValid(), qPrintable(error));
        QCOMPARE(project.title(), longTitle.trimmed());
        const auto document = project.addDocument(Manuscript::Kind::Novel, longTitle, "texto\n", &error);
        QVERIFY2(!document.file.isEmpty(), qPrintable(error));
        QVERIFY2(!project.addVersion(document.file, "V.2.0", &error).file.isEmpty(), qPrintable(error));
        QVERIFY2(!project.writeDocumentConflictCopy(document.file, "x", &error).isEmpty(), qPrintable(error));
        // Una ficha larga no se vuelve a crear a cada rato.
        QVERIFY(project.ensureMemoryEntry("locaciones", longTitle, &error));
        QVERIFY(!project.ensureMemoryEntry("locaciones", longTitle, &error));
        QCOMPARE(project.memoryEntries("locaciones").size(), 1);
        QVERIFY(ProjectFolder::create(dir.path(), "...", Manuscript::Kind::Novel).isValid());
    }

    void tidyNeverDropsWhatItCouldNotRead()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Memoria", Manuscript::Kind::Screenplay);
        project.writeDocument("texto.md", "INT. CASA - NOCHE\n\nROLÁN\nHola.\n");
        const auto keep = project.addMemoryEntry("personajes", "ROLÁN");
        const auto other = project.addMemoryEntry("personajes", "ROLAN");
        const QString text = "# ROLÁN\n\n## Motivación\n\nEncontrarla.\n";
        project.writeDocument(keep.file, text);
        project.writeDocument(other.file, "# ROLAN\n\n## Personalidad\n\nTerco.\n");
        const auto plan = MemoryTidy::plan(project);
        QCOMPARE(plan.merges.size(), 1);
        for (const auto& file : { keep.file, other.file }) {
            readable(project.documentPath(file), false);
            QString error;
            QVERIFY(!MemoryTidy::apply(project, plan, &error));
            QVERIFY(!error.isEmpty());
            QVERIFY(!MemoryTidy::plan(project).discards.contains(file));
            readable(project.documentPath(file), true);
            QCOMPARE(project.readDocument(keep.file), text);
            QVERIFY(QFileInfo::exists(project.documentPath(other.file)));
        }
        // La foto de la que se va se queda con la otra; una ficha con solo foto no sobra.
        putFile(dir.filePath("f.jpg"), "foto");
        QVERIFY(project.setMemoryPhoto(other.file, dir.filePath("f.jpg")));
        const auto only = project.addMemoryEntry("personajes", "VERO");
        QVERIFY(project.setMemoryPhoto(only.file, dir.filePath("f.jpg")));
        QVERIFY(MemoryTidy::apply(project, MemoryTidy::plan(project)));
        const auto left = project.memoryEntries("personajes");
        QCOMPARE(left.size(), 2);
        QVERIFY(QFileInfo::exists(project.documentPath(only.file)));
        const QString merged = project.readDocument(MemoryTidy::plan(project).merges.isEmpty() ? left.first().file : QString());
        QVERIFY(merged.contains("Encontrarla.") && merged.contains("Terco."));
        QVERIFY(!project.memoryPhotoPath(left.first().file).isEmpty());
    }

    /** Vigilar no detiene a quien lo pide y no pierde nada: escrito encima, cambiado por otro, borrado o al momento de pedirlo. */
    void watchingFilesNeverWaits()
    {
        QTemporaryDir dir;
        const QString path = QDir(QFileInfo(dir.path()).canonicalFilePath()).filePath("texto.md");
        int version = 0;
        const auto write = [&](bool _replace) {
            const QByteArray text = "versión " + QByteArray::number(++version) + QByteArray(version, '.');
            if (_replace) {
                QSaveFile file(path);
                return file.open(QIODevice::WriteOnly) && file.write(text) > 0 && file.commit();
            }
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(text) > 0;
        };
        QVERIFY(write(false));
        FileWatch watch;
        QSignalSpy told(&watch, &FileWatch::fileChanged);
        qint64 slowest = 0;
        const auto add = [&] {
            QElapsedTimer clock;
            clock.start();
            watch.addPath(path);
            slowest = std::max(slowest, clock.nsecsElapsed() / 1000);
        };
        watch.addPath(dir.filePath("no-existe.md"));
        QVERIFY(watch.files().isEmpty());

        // Cambiado en cuanto se pide: antes de que el otro hilo empiece.
        add();
        QVERIFY(write(true));
        QTRY_VERIFY_WITH_TIMEOUT(told.count() > 0, 5000);
        QTest::qWait(300);
        for (int i = 0; i < 12; ++i) {
            // Al cambiarse por otro deja de vigilarse: se vuelve a pedir, como hace el editor.
            if (!watch.files().contains(path)) {
                add();
            }
            QTest::qWait(i % 3 == 0 ? 0 : 150);
            told.clear();
            QVERIFY(write(i % 2 == 0));
            QTRY_VERIFY2_WITH_TIMEOUT(told.count() > 0, qPrintable(QString("cambio %1 sin aviso").arg(i)), 5000);
            QTest::qWait(60);
        }
        // Quitado y pedido enseguida, con avisos atrasados de por medio.
        for (int i = 0; i < 8; ++i) {
            QVERIFY(write(true));
            watch.removePaths({ path });
            add();
            QTest::qWait(200);
            if (!watch.files().contains(path)) {
                add();
                QTest::qWait(200);
            }
            told.clear();
            QVERIFY(write(true));
            QTRY_VERIFY2_WITH_TIMEOUT(told.count() > 0, qPrintable(QString("vuelta %1 sin aviso").arg(i)), 5000);
        }
        // Lo que ya no se vigila no avisa.
        QTest::qWait(300);
        watch.removePaths(watch.files());
        QTest::qWait(300);
        told.clear();
        QVERIFY(write(true));
        QTest::qWait(500);
        QCOMPARE(told.count(), 0);
        qInfo() << "pedirlo tardó a lo más" << slowest / 1000.0 << "ms";
        QVERIFY2(slowest < 20000, qPrintable(QString("%1 ms").arg(slowest / 1000.0)));
    }

    /** Otro programa escribe justo entre que Aula mira el archivo y lo escribe. */
    void aChangeInTheInstantOfSavingIsKept()
    {
        QTemporaryDir dir;
        const auto project = ProjectFolder::create(dir.path(), "Instante", Manuscript::Kind::Novel);
        const auto put = [&](const QString& _file, const QByteArray& _what) {
            QSaveFile file(project.documentPath(_file));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(_what) == _what.size() && file.commit());
        };
        const auto leftovers = [&] {
            return QDir(project.path()).entryList({ ".guardando-*" }, QDir::Files | QDir::Hidden).size();
        };
        const auto copies = [&] {
            QStringList all;
            for (const auto& name : QDir(project.path()).entryList({ "*(conflicto *" }, QDir::Files)) {
                all.append(project.readDocument(name));
            }
            return all;
        };
        put("texto.md", "Al principio.\n");
        OpenDocument open;
        QString text;
        QVERIFY(open.open(project, "texto.md", &text));

        SafeWrite::beforeNextReplace([&] { put("texto.md", "Lo de fuera.\n"); });
        QCOMPARE(open.save("Lo de aquí.\n"), OpenDocument::Saved::Aside);
        QCOMPARE(project.readDocument("texto.md"), QString("Lo de fuera.\n"));
        QCOMPARE(copies(), QStringList { "Lo de aquí.\n" });
        QVERIFY(open.inConflict());

        // Elegir lo de aquí mientras vuelve a cambiar: las dos versiones de fuera quedan en su copia.
        SafeWrite::beforeNextReplace([&] { put("texto.md", "Otra de fuera.\n"); });
        QVERIFY(open.keepMine("Lo de aquí, más.\n"));
        QCOMPARE(project.readDocument("texto.md"), QString("Lo de aquí, más.\n"));
        QVERIFY(copies().contains("Lo de fuera.\n"));
        QVERIFY(copies().contains("Otra de fuera.\n"));

        // El archivo no estaba y aparece en ese instante.
        QVERIFY(QFile::remove(project.documentPath("texto.md")));
        SafeWrite::beforeNextReplace([&] { put("texto.md", "Apareció.\n"); });
        QCOMPARE(open.save("Lo de aquí, al final.\n"), OpenDocument::Saved::Aside);
        QCOMPARE(project.readDocument("texto.md"), QString("Apareció.\n"));
        QVERIFY(copies().contains("Lo de aquí, al final.\n"));

        // La ficha del proyecto: quedan los dos cambios.
        SafeWrite::beforeNextReplace([&] { QVERIFY(project.setAuthor("De fuera")); });
        QVERIFY(project.setTagline("De aquí"));
        QCOMPARE(project.author(), QString("De fuera"));
        QCOMPARE(project.tagline(), QString("De aquí"));
        QCOMPARE(leftovers(), 0);
    }

    void savingKeepsPermissionsAndRespectsProtectedFiles()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("uno.md");
        QString error;
        QCOMPARE(SafeWrite::replace(path, "a", {}, &error), SafeWrite::Result::Written);
        QCOMPARE(SafeWrite::replace(path, "b", {}, &error), SafeWrite::Result::Changed); // ya estaba
        const auto mine = QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser;
        QVERIFY(QFile::setPermissions(path, mine));
        QCOMPARE(SafeWrite::replace(path, "b", QByteArray("a"), &error), SafeWrite::Result::Written);
        QCOMPARE(QFile::permissions(path), mine);
        // Un enlace sigue siendo un enlace.
        const QString link = dir.filePath("enlace.md");
        QVERIFY(QFile::link(path, link));
        QCOMPARE(SafeWrite::replace(link, "c", QByteArray("b"), &error), SafeWrite::Result::Written);
        QVERIFY(QFileInfo(link).isSymLink());
        QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::ReadUser));
        QCOMPARE(SafeWrite::replace(path, "d", QByteArray("c"), &error), SafeWrite::Result::Failed);
        QVERIFY(!error.isEmpty());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("c"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 2);
    }
};

QTEST_GUILESS_MAIN(TestProjectFolder)
#include "test_project_folder.moc"
