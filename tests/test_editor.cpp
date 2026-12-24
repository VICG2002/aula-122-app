#include <functional>
#include <QCheckBox>
#include <QToolButton>
#include <QGraphicsOpacityEffect>
#include <QTreeWidget>
#include "app/fault_report.h"
#include "app/fault_sender.h"
#include "app/updates.h"
#include "storage/web.h"
#include "storage/autosaves.h"
#include "storage/open_document.h"
#include <QProcess>
#include <QScopeGuard>
#include "storage/cloud.h"
#include "editor/project_page.h"
#include "editor/statistics_page.h"
#include "app/main_window.h"
#include "app/window_chrome.h"
#include "theme/widgets.h"
#include "theme/app_style.h"
#include "app/preferences.h"
#include "app/settings_dialog.h"
#include "projects/folder_art.h"
#include "projects/recent_projects.h"
#include "projects/level_gallery.h"
#include <QLabel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QProcess>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include "document/ficha.h"
#include "editor/ficha_page.h"
#include "editor/page_editor.h"
#include "editor/cork_items.h"
#include "editor/cork_page.h"
#include "editor/page_format.h"
#include "editor/page_view.h"
#include "editor/pane_bar.h"
#include "storage/backups.h"
#include "storage/project_folder.h"
#include "editor/side_menus.h"
#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/theme.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QLineEdit>
#include <QDir>
#include <QFile>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextBrowser>
#include <QRandomGenerator>
#include <QSettings>
#include <QTableWidget>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QMenuBar>
#include <QScopeGuard>
#include <QtTest>

using Manuscript::Block;
using Manuscript::Kind;

/**
 * Que no se pierda texto: lo que pasa al guardar, al cambiar de documento, al cerrar, cuando
 * algo falla o cambia en el disco, y al deshacer. Con el editor completo y proyectos temporales.
 */
class TestEditor : public QObject
{
    Q_OBJECT

    QTemporaryDir m_root;
    int m_count = 0;
    const QString kStart = "INT. CASA - NOCHE\n\nROLÁN dibuja.\n\nROLÁN\nHola.\n";

    ProjectFolder project()
    {
        QString error;
        ++m_count;
        auto p = ProjectFolder::create(m_root.filePath(QString("p%1").arg(m_count)),
                                       QString("Prueba %1").arg(m_count), Kind::Screenplay, &error);
        p.writeDocument("texto.md", kStart);
        p.addDocument(Kind::Novel, "Sinopsis", "Una sinopsis.\n");
        return p;
    }
    static QString disk(const ProjectFolder& _p, const QString& _file)
    {
        return _p.readDocument(_file);
    }
    static void put(const ProjectFolder& _p, const QString& _file, const QString& _text)
    {
        QFile file(_p.documentPath(_file));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(_text.toUtf8());
    }
    static WriterItem* left(PageEditor& _e)
    {
        for (auto view : _e.findChildren<PageView*>()) {
            if (!view->parentWidget()->inherits("ComparePane")) {
                return view->writer();
            }
        }
        return nullptr;
    }
    static WriterItem* right(PageEditor& _e)
    {
        for (auto view : _e.findChildren<PageView*>()) {
            if (view->parentWidget()->inherits("ComparePane")) {
                return view->writer();
            }
        }
        return nullptr;
    }
    static void add(WriterItem* _w, const QString& _text)
    {
        QTextCursor c(_w->document());
        c.movePosition(QTextCursor::End);
        c.insertText(_text);
        _w->setTextCursor(c);
    }
    static QStringList conflicts(const ProjectFolder& _p)
    {
        return QDir(_p.path()).entryList({ "*conflicto*" });
    }
    static QString everything(const ProjectFolder& _p)
    {
        QString all;
        for (const auto& f : QDir(_p.path()).entryInfoList({ "*.md" }, QDir::Files)) {
            QFile file(f.filePath());
            if (file.open(QIODevice::ReadOnly)) {
                all += QString::fromUtf8(file.readAll());
            }
        }
        return all;
    }
    static void lock(const ProjectFolder& _p, bool _locked)
    {
        QFile::setPermissions(_p.path(), _locked ? QFile::ReadOwner | QFile::ExeOwner
                                                 : QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }

private slots:
    /** Las carpetas elegidas se quedan guardadas, y una que ya no está no deja a la app sin dónde escribir. */
    void chosenFoldersStayAndMissingOnesFallBack()
    {
        QTemporaryDir root;
        const QString home = root.filePath("casa"), chosen = root.filePath("elegida");
        QVERIFY(QDir().mkpath(home + "/Library/Mobile Documents"));
        QVERIFY(QDir().mkpath(chosen));
        const QByteArray realHome = qgetenv("HOME");
        QHash<QString, QVariant> before;
        const QStringList keys{ "exportar/ubicacion", "copias/ubicacion", "proyectos/ubicacion" };
        for (const auto& key : keys) {
            before.insert(key, QSettings().value(key));
            QSettings().remove(key);
        }
        const auto restore = qScopeGuard([&] {
            qputenv("HOME", realHome);
            for (const auto& key : keys) {
                before.value(key).isValid() ? QSettings().setValue(key, before.value(key)) : QSettings().remove(key);
            }
        });
        // La primera vez, sin nada elegido.
        const QString desktop = Preferences::exportFolder();
        QVERIFY(desktop.endsWith("/Desktop"));
        QVERIFY(!Preferences::backupsFolder().isEmpty());
        // En otra computadora, con iCloud pero sin la memoria creativa, no se inventa la carpeta de Obsidian.
        qputenv("HOME", home.toUtf8());
        QVERIFY2(!RecentProjects::folder().contains("obsidian"), qPrintable(RecentProjects::folder()));
        QVERIFY(QDir().mkpath(home + "/Library/Mobile Documents/iCloud~md~obsidian/Documents/memoria creativa"));
        QVERIFY(RecentProjects::folder().endsWith("memoria creativa/Aula 122"));
        qputenv("HOME", realHome);
        // Lo elegido se lee del disco, no solo de la memoria.
        Preferences::setExportFolder(chosen);
        Preferences::setBackupsFolder(chosen);
        RecentProjects::setFolder(chosen);
        QSettings().sync();
        QCOMPARE(QSettings().status(), QSettings::NoError);
        QCOMPARE(Preferences::exportFolder(), chosen);
        QCOMPARE(Preferences::backupsFolder(), chosen);
        QCOMPARE(RecentProjects::folder(), chosen);
        // Sin el disco, se exporta al Escritorio; cuando vuelve, a la elegida.
        QVERIFY(QDir().rmdir(chosen));
        QCOMPARE(Preferences::exportFolder(), desktop);
        QVERIFY(QDir().mkpath(chosen));
        QCOMPARE(Preferences::exportFolder(), chosen);
    }

    /** Los autoguardados de un documento: uno cada cinco minutos y por turnos; nunca dentro del proyecto. */
    void autosavesKeepTurns()
    {
        QTemporaryDir root;
        const QString before = Autosaves::folder();
        const auto restore = qScopeGuard([&] { Autosaves::setFolder(before); });
        const QString project = root.filePath("Obra");
        QVERIFY(QDir().mkpath(project));
        const QDateTime start(QDate(2026, 12, 1), QTime(9, 0));
        Autosaves::setFolder({});
        Autosaves::keep(project, "texto.md", "apagado", start);
        QVERIFY(Autosaves::list(project, "texto.md").isEmpty());

        Autosaves::setFolder(root.filePath("app"));
        Autosaves::keep(project, "texto.md", "uno", start);
        Autosaves::keep(project, "texto.md", "muy pronto", start.addSecs(60));
        QCOMPARE(Autosaves::list(project, "texto.md").size(), 1);
        Autosaves::keep(project, "texto.md", "", start.addSecs(900)); // vacío no saca a los buenos
        QCOMPARE(Autosaves::list(project, "texto.md").size(), 1);
        // Tres días de trabajo, cuatro horas cada uno.
        for (int day = 0; day < 3; ++day) {
            for (int minute = 5; minute <= 240; minute += 5) {
                Autosaves::keep(project, "texto.md", QString("%1-%2").arg(day).arg(minute), start.addDays(day).addSecs(minute * 60));
            }
        }
        const QStringList copies = Autosaves::list(project, "texto.md");
        QVERIFY2(copies.size() >= 14 && copies.size() <= 12 + 12 + 14, qPrintable(QString::number(copies.size())));
        QFile newest(copies.first());
        QVERIFY(newest.open(QIODevice::ReadOnly));
        QCOMPARE(newest.readAll(), QByteArray("2-240"));
        QVERIFY(copies.last().contains("2026-12-01")); // el primer día sigue
        QVERIFY(QDir(project).isEmpty());
        // Otro proyecto con el mismo nombre no se mezcla.
        QVERIFY(Autosaves::folderFor(root.filePath("otra/Obra")) != Autosaves::folderFor(project));

        // Y guardar de verdad lo deja anotado.
        const ProjectFolder p = ProjectFolder::create(root.path(), "Real", Manuscript::Kind::Novel);
        QVERIFY(QFileInfo(p.path()).isDir());
        OpenDocument document;
        QString text;
        QVERIFY(document.open(p, "texto.md", &text));
        QCOMPARE(document.save("Lo que escribí."), OpenDocument::Saved::Written);
        QCOMPARE(Autosaves::list(p.path(), "texto.md").size(), 1);
    }

    /** El reporte de fallos: sabe si la vez pasada se cerró de golpe y arma un .zip sin el nombre de la cuenta. */
    void faultReportsTellACrash()
    {
        QTemporaryDir root;
        const QString logs = root.filePath("logs");
        const QString crashes = root.filePath("cierres");
        const QString marker = root.filePath("datos/abierta");
        QVERIFY(QDir().mkpath(logs) && QDir().mkpath(crashes));
        FaultReport::setFolders(logs, crashes, marker);
        const auto restore = qScopeGuard([] { FaultReport::setFolders({}, {}, {}); });
        const auto write = [](const QString& _path, const QByteArray& _bytes) {
            QFile file(_path);
            return file.open(QIODevice::WriteOnly) && file.write(_bytes) == _bytes.size();
        };
        FaultReport::started();
        QVERIFY(!FaultReport::crashedLastTime());
        FaultReport::ended();
        QVERIFY(!QFileInfo::exists(marker)); // terminó bien
        // Una vez que no terminó (ese proceso ya no existe), sin informe: no se dice que fue un cierre de golpe.
        QVERIFY(write(marker, "99999999"));
        FaultReport::started();
        QVERIFY(!FaultReport::crashedLastTime());
        QVERIFY(write(crashes + "/Aula122-2026-12-22-110647.ips", QDir::homePath().replace('/', "\\/").toUtf8() + "\\/Developer"));
        QVERIFY(FaultReport::crashedLastTime());
        QVERIFY(write(logs + "/aula.log", "aviso en " + QDir::homePath().toUtf8() + "/Obra"));

        QString error;
        const QString zip = FaultReport::make(root.path(), "Se cerró al arrastrar", {}, &error);
        QVERIFY2(!zip.isEmpty(), qPrintable(error));
        QCOMPARE(QProcess::execute("/usr/bin/ditto", { "-x", "-k", zip, root.filePath("abierto") }), 0);
        const QString dir = root.filePath("abierto/") + QFileInfo(zip).completeBaseName();
        const auto read = [&](const QString& _name) {
            QFile file(dir + '/' + _name);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QVERIFY(read("reporte.txt").contains("Se cerró al arrastrar"));
        QCOMPARE(read("aula.log"), QByteArray("aviso en ~/Obra"));
        QCOMPARE(read("Aula122-2026-12-22-110647.ips"), QByteArray("~\\/Developer"));
        QVERIFY(FaultReport::make(logs + "/aula.log", {}, {}, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        FaultReport::ended();
    }

    /**
     * Los cierres se mandan solos solo con permiso, y lo que sale es una lista cerrada: el informe de mentiras lleva
     * nombres, rutas e identificadores en todos los lugares donde macOS los pone, y ninguno puede aparecer.
     */
    void faultsTravelOnlyWithPermission()
    {
        QTemporaryDir root;
        const QString crashes = root.filePath("cierres"), queue = root.filePath("fila"), marker = root.filePath("abierta");
        QVERIFY(QDir().mkpath(crashes) && QDir().mkpath(root.filePath("logs")));
        const auto restore = qScopeGuard([] {
            FaultReport::ended();
            FaultReport::setFolders({}, {}, {});
            FaultSender::setFolder({});
            FaultSender::setAddress({});
            Web::pretendToReceive({});
            QSettings().remove("fallos");
        });
        QSettings().remove("fallos");
        QVERIFY(FaultSender::address().isEmpty() && !FaultSender::published().isEmpty()); // en pruebas, nunca la de verdad
        FaultReport::setFolders(root.filePath("logs"), crashes, marker);
        FaultSender::setFolder(queue);
        QFile sample(QFINDTESTDATA("datos/cierre.ips"));
        QVERIFY(sample.open(QIODevice::ReadOnly));
        const QByteArray ips = sample.readAll();
        const QByteArray report = FaultSender::distill(ips);
        QVERIFY(!report.isEmpty() && !report.toUpper().contains("SECRETO"));
        for (const char* piece : { "PageEditor::saveNow()", "QTimer::stop()", "QtCore", "0.39.0", "macOS 27.0.1", "Mac15,6", "EXC_BAD_ACCESS", "2026-12-22", "326" }) {
            QVERIFY2(report.contains(piece), piece);
        }
        QVERIFY(!report.contains("11:06") && !FaultSender::readable(report).toUpper().contains("SECRETO"));
        for (const QByteArray& bad : { QByteArray(), QByteArray("{}"), QByteArray("{}\n{}"), QByteArray("\n\n"), ips.left(700),
                                       QByteArray(ips).replace("app.diez50.aula", "otra.app"), QByteArray(ips).replace("\"faultingThread\":0", "\"faultingThread\":9") }) {
            QVERIFY(FaultSender::distill(bad).isEmpty());
        }

        int n = 0;
        const auto crash = [&] {
            QTest::qWait(20);
            QFile file(crashes + QString("/Aula122-%1.ips").arg(++n));
            return file.open(QIODevice::WriteOnly) && file.write(ips) > 0;
        };
        QMutex lock;
        QList<QByteArray> arrived;
        bool online = false;
        Web::pretendToReceive([&](const QString& _url, const QByteArray& _json) {
            QMutexLocker held(&lock);
            if (_url == "https://recibe.test/fallos" && online) {
                arrived << _json;
                return QByteArray("recibido\n");
            }
            return QByteArray("<html>error</html>");
        });
        const auto count = [&] { QMutexLocker held(&lock); return arrived.size(); };
        {
            QFile file(marker); // la vez pasada no terminó
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write("99999999") > 0);
        }
        FaultReport::started();
        QVERIFY(crash());

        MainWindow window;
        window.resize(1280, 860);
        window.show();
        const auto question = [&window] { return window.findChild<QWidget*>("preguntaFallos"); };
        const auto button = [question](const char* _name) { return question()->findChild<QPushButton*>(_name); };
        // Sin dirección no existe: ni pregunta ni ajuste.
        window.watchFaults();
        QTest::qWait(5500);
        QVERIFY(!question() && FaultSender::answer() == FaultSender::Answer::NotAsked);
        FaultSender::setAddress("https://recibe.test/fallos");
        window.watchFaults();
        QTRY_VERIFY_WITH_TIMEOUT(question(), 8000);
        QCOMPARE(count(), 0);
        for (const QSize size : { QSize(1280, 860), QSize(720, 640) }) {
            window.resize(size);
            QTest::qWait(700);
            if (const QString picture = qEnvironmentVariable("AULA_CAPTURA_FALLOS"); !picture.isEmpty()) {
                window.grab().save(QString("%1-%2.png").arg(picture).arg(size.width()));
            }
            for (const char* name : { "titulo", "cuerpo", "queSeManda", "pista", "contorno", "lleno" }) {
                auto piece = question()->findChild<QWidget*>(name);
                QVERIFY2(piece && piece->isVisible() && question()->rect().contains(QRect(piece->mapTo(question(), QPoint()), piece->size())), name);
                QVERIFY2(piece->height() >= piece->minimumSizeHint().height(), name);
            }
        }
        QVERIFY(question()->findChild<QPlainTextEdit*>("queSeManda")->toPlainText().contains("PageEditor::saveNow()"));
        // Cerrarla no es contestar: ni se manda ni se insiste con el mismo cierre.
        QTest::keyClick(&window, Qt::Key_Escape);
        QTRY_VERIFY(!question());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(FaultSender::answer(), FaultSender::Answer::NotAsked);
        QVERIFY(FaultSender::fresh().isEmpty() && FaultSender::waiting() == 0);
        // Otro cierre: sí. Sin internet espera, y sale una sola vez cuando se puede.
        QVERIFY(crash());
        window.watchFaults();
        QTRY_VERIFY_WITH_TIMEOUT(question(), 8000);
        QTest::qWait(700);
        button("lleno")->click();
        QTRY_VERIFY(!question());
        QCOMPARE(FaultSender::waiting(), 1);
        QTest::qWait(300);
        QCOMPARE(FaultSender::waiting(), 1);
        { QMutexLocker held(&lock); online = true; }
        FaultSender::send();
        FaultSender::send();
        QTRY_COMPARE(FaultSender::waiting(), 0);
        QTest::qWait(200);
        QCOMPARE(count(), 1);
        QVERIFY(!arrived.first().toUpper().contains("SECRETO"));
        // Ya con permiso, el siguiente va solo y sin preguntar.
        QVERIFY(crash());
        window.watchFaults();
        QTRY_COMPARE(count(), 2);
        QVERIFY(!question());
        // Decir que no tira lo que esperaba; decir después que sí en Ajustes no manda lo de antes.
        { QMutexLocker held(&lock); online = false; }
        QVERIFY(crash());
        FaultSender::collect();
        QCOMPARE(FaultSender::waiting(), 1);
        FaultSender::setAnswer(false, false);
        QCOMPARE(FaultSender::waiting(), 0);
        QVERIFY(crash());
        FaultSender::setAnswer(true, false);
        FaultSender::collect();
        QCOMPARE(FaultSender::waiting(), 0);
        // El ajuste: solo existe si hay a dónde mandarlos, y es el mismo sí o no.
        const auto setting = [&window] { return window.findChild<QCheckBox*>("mandarFallos"); };
        window.showSettings();
        QVERIFY(setting() && setting()->isChecked());
        setting()->click();
        QCOMPARE(FaultSender::answer(), FaultSender::Answer::No);
        window.closeSettings();
        QTRY_VERIFY(!setting());
        FaultSender::setAddress({});
        window.showSettings();
        QVERIFY(!setting());
        window.closeSettings();
    }

    /** Un envío de verdad a la hoja del autor, por el camino de la app: AULA_MANDAR_FALLO=1. Llega como «Aula 0.0.0». */
    void aTestFaultReachesTheSheet()
    {
        if (!qEnvironmentVariableIsSet("AULA_MANDAR_FALLO")) {
            QSKIP("Escribe en la hoja de verdad: AULA_MANDAR_FALLO=1");
        }
        QFile sample(QFINDTESTDATA("datos/cierre.ips"));
        QVERIFY(sample.open(QIODevice::ReadOnly));
        const QByteArray report = FaultSender::distill(sample.readAll().replace("0.39.0", "0.0.0"));
        QVERIFY(report.contains("0.0.0"));
        QCOMPARE(Web::post(FaultSender::published(), "{}").trimmed(), QByteArray("no se entiende"));
        QCOMPARE(Web::post(FaultSender::published(), report).trimmed(), QByteArray("recibido"));
        QCOMPARE(Web::post(FaultSender::published(), report).trimmed(), QByteArray("recibido")); // repetido: no debe salir dos veces
    }

    /** Con informes de verdad: AULA_CIERRES=<carpeta con .ips> enseña lo que se mandaría de cada uno, sin mandarlo. */
    void whatARealCrashWouldSend()
    {
        const QString folder = qEnvironmentVariable("AULA_CIERRES");
        if (folder.isEmpty()) {
            QSKIP("AULA_CIERRES=<carpeta>");
        }
        const auto files = QDir(folder).entryInfoList({ "Aula122*.ips" }, QDir::Files);
        QVERIFY(!files.isEmpty());
        for (const QFileInfo& info : files) {
            QFile file(info.filePath());
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QByteArray report = FaultSender::distill(file.readAll());
            qInfo().noquote() << info.fileName() << report.size() << "bytes\n" + FaultSender::readable(report);
            QVERIFY(!report.isEmpty() && !report.contains(QDir::home().dirName().toUtf8()) && !report.contains("/Users"));
        }
    }

    /** El aviso de versión nueva: solo habla si hay algo nuevo que ofrecer, y nunca abre un enlace de otro lado. */
    void aNewVersionIsAnnounced()
    {
        const QString own = QApplication::applicationVersion();
        QApplication::setApplicationVersion("0.63.0");
        const auto restore = qScopeGuard([own] {
            QApplication::setApplicationVersion(own);
            Web::pretend({});
            QSettings().remove("actualizaciones");
        });
        QSettings().remove("actualizaciones");
        QVERIFY(Updates::isNewer("0.100.0", "0.99.0") && Updates::isNewer("1.0.0", "0.63.0"));
        QVERIFY(!Updates::isNewer("0.63.0", "0.63.0") && !Updates::isNewer("0.9.0", "0.63.0"));

        const QString home = QString("https://github.com/%1/releases/").arg(Updates::kRepository);
        const auto answer = [home](const QString& _tag, const QString& _file, const QString& _more = {}) {
            return QString(R"({"tag_name":"%1","html_url":"%2tag/%1","body":"## Qué cambió\n- Abre más rápido\n\nPide macOS 99.0"%4,)"
                           R"("assets":[{"name":"leeme.txt","browser_download_url":"%2download/leeme.txt"},{"name":"Aula.dmg","browser_download_url":"%3"},)"
                           R"({"name":"Aula.exe","browser_download_url":"%3"}]})").arg(_tag, home, _file, _more).toUtf8();
        };
        const QString file = home + "download/v0.64.0/Aula.dmg";
        const auto good = Updates::parse(answer("v0.64.0", file));
        QVERIFY(good.has_value());
        QCOMPARE(good->version, QString("0.64.0"));
        QCOMPARE(good->file, file);
        QCOMPARE(good->system, QString("99.0"));
        QVERIFY(Updates::parse(answer("v0.64.0", "https://otro.sitio/Aula.dmg"))->file.isEmpty());
        QVERIFY(!Updates::parse(answer("v0.64.0", file, ",\"prerelease\":true")));
        QVERIFY(!Updates::parse(answer("la-nueva", file)));
        QVERIFY(!Updates::parse("<html>") && !Updates::parse({}));

        MainWindow window;
        window.resize(1280, 860);
        window.show();
        const auto notice = [&window] { return window.findChild<QWidget*>("avisoVersion"); };
        const auto button = [notice](const QString& _text) -> QPushButton* {
            for (auto one : notice()->findChildren<QPushButton*>()) {
                if (one->text() == _text) {
                    return one;
                }
            }
            return nullptr;
        };
        // Sin internet: nada se dice y se vuelve a intentar.
        QAtomicInt asked = 0;
        Web::pretend([&asked](const QString&) { ++asked; return QByteArray(); });
        QVERIFY(Updates::isDue());
        window.checkUpdates(false);
        QTRY_COMPARE(asked.loadRelaxed(), 1);
        QTest::qWait(100);
        QVERIFY(Updates::isDue() && !notice());
        // La misma versión: nada, y hasta mañana.
        Web::pretend([=](const QString&) { return answer("v0.63.0", file); });
        window.checkUpdates(false);
        QTRY_VERIFY(!Updates::isDue());
        QTest::qWait(5000);
        QVERIFY(!notice());
        // Una nueva: espera a que nadie toque nada.
        Web::pretend([=](const QString&) { return answer("v0.64.0", file); });
        window.checkUpdates(false);
        for (int i = 0; i < 10; ++i) {
            QTest::keyClick(&window, Qt::Key_A);
            QTest::qWait(500);
        }
        QVERIFY(!notice());
        QTRY_VERIFY_WITH_TIMEOUT(notice(), 7000);
        QVERIFY(notice()->findChild<QWidget*>("pideSistema")); // esta Mac no llega a 99.0
        QVERIFY(notice()->findChild<QTextBrowser*>("queCambio")->toPlainText().contains("Abre más rápido"));
        // De vidrio, en la hoja de la pantalla, y todo cabe también en la ventana más chica.
        for (const QSize size : { QSize(1280, 860), QSize(720, 640) }) {
            window.resize(size);
            QTest::qWait(700);
            if (const QString picture = qEnvironmentVariable("AULA_CAPTURA_AVISO"); !picture.isEmpty()) {
                window.grab().save(QString("%1-%2.png").arg(picture).arg(size.width()));
            }
            for (const char* name : { "logoAviso", "version", "queCambio", "pideSistema", "Saltar esta versión", "Ahora no", "Descargar" }) {
                QWidget* piece = notice()->findChild<QWidget*>(name);
                piece = piece ? piece : button(name);
                QVERIFY2(piece && piece->isVisible() && notice()->rect().contains(QRect(piece->mapTo(notice(), QPoint()), piece->size())),
                         qPrintable(QString("%1 en %2: %3 y pide %4").arg(name).arg(size.width()).arg(notice()->height()).arg(notice()->minimumSizeHint().height())));
                QVERIFY2(piece->height() >= piece->minimumSizeHint().height(), name);
            }
        }
        button("Saltar esta versión")->click();
        QTRY_VERIFY(!notice());
        window.checkUpdates(false);
        QTest::qWait(5500);
        QVERIFY(!notice()); // saltada
        window.checkUpdates(true); // a mano, sí
        QTRY_VERIFY(notice());
        button("Ahora no")->click();
        QTRY_VERIFY(!notice());
        window.checkUpdates(true); // Esc también lo cierra
        QTRY_VERIFY(notice());
        QTest::qWait(700);
        QTest::keyClick(&window, Qt::Key_Escape);
        QTRY_VERIFY(!notice());
        // Apagado, no revisa.
        QSettings().remove("actualizaciones/revisado");
        Preferences::setFlag(Preferences::Flag::Updates, false);
        QVERIFY(!Updates::isDue());
    }

    /** Lo mismo con el repositorio de verdad: AULA_INTERNET=1. */
    void thePublishedVersionIsFound()
    {
        if (!qEnvironmentVariableIsSet("AULA_INTERNET")) {
            QSKIP("Sale a internet: AULA_INTERNET=1");
        }
        const QString own = QApplication::applicationVersion();
        QApplication::setApplicationVersion("0.1.0");
        const auto restore = qScopeGuard([own] {
            QApplication::setApplicationVersion(own);
            QSettings().remove("actualizaciones");
        });
        MainWindow window;
        window.resize(1280, 860);
        window.show();
        window.checkUpdates(true);
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QWidget*>("avisoVersion"), 20000);
        QTest::qWait(700);
        if (const QString picture = qEnvironmentVariable("AULA_CAPTURA_AVISO"); !picture.isEmpty()) {
            window.grab().save(picture + "-publicada.png");
        }
    }

    /** Lo que solo está en iCloud y no cambió se copia de la copia anterior, sin bajarlo; lo que cambió, del original. */
    void backupsDoNotDownloadWhatTheyHave()
    {
        QTemporaryDir root;
        const QString project = root.filePath("Uno"), copies = root.filePath("copias");
        QDir().mkpath(project + "/corcho");
        const auto put = [](const QString& _path, const QByteArray& _text) {
            QFile file(_path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(_text);
        };
        put(project + "/_proyecto.md", "---\ntitulo: Uno\n---\n");
        put(project + "/corcho/foto.png", "la foto");
        const QString first = Backups::make(project, copies, 7);
        QVERIFY(!first.isEmpty());
        put(first + "/corcho/foto.png", "LA FOTO"); // para saber de cuál se copió
        {
            QFile mark(first + "/corcho/foto.png");
            QVERIFY(mark.open(QIODevice::ReadWrite));
            mark.setFileTime(QFileInfo(project + "/corcho/foto.png").lastModified(), QFileDevice::FileModificationTime);
        }
        const auto forget = qScopeGuard([] { Cloud::pretend({}, {}); });
        Cloud::pretend([project](const QString& _file) { return _file.startsWith(project + "/"); }, {});
        const auto read = [](const QString& _path) {
            QFile file(_path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("no está");
        };
        QTest::qWait(1100); // las copias se llaman por su segundo
        put(project + "/_proyecto.md", "---\ntitulo: Dos y más\n---\n");
        const QString second = Backups::make(project, copies, 7);
        QVERIFY(second != first);
        QCOMPARE(read(second + "/corcho/foto.png"), QByteArray("LA FOTO"));
        QVERIFY(read(second + "/_proyecto.md").contains("Dos y más"));
        // Cambió: aunque haya copia, vale el original.
        QTest::qWait(1100);
        put(project + "/corcho/foto.png", "otra foto");
        const QString third = Backups::make(project, copies, 7);
        QCOMPARE(read(third + "/corcho/foto.png"), QByteArray("otra foto"));
    }

    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("PruebaAula");
        QCoreApplication::setApplicationName("PruebaEditor" + qEnvironmentVariable("AULA_PRUEBA"));
        QSettings().clear();
        QSettings().setValue("proyectos/ubicacion", m_root.filePath("vacia"));
        QSettings().setValue("revision/ortografia", false);
        Preferences::setBackupsFolder(m_root.filePath("copias"));
        qputenv("AULA_ESTADO", m_root.filePath("estado.json").toUtf8());
        qApp->setStyleSheet(Theme::styleSheet());
    }

    // --- Guardado -------------------------------------------------------------------------------

    /** Si no se puede guardar, cambiar de documento no suelta lo escrito. */
    void failedSaveKeepsTheText()
    {
        auto p = project();
        PageEditor e;
        QVERIFY(e.open(p));
        add(left(e), " NO ME PIERDAS");
        lock(p, true);
        e.openDocument("sinopsis.md");
        lock(p, false);
        e.openDocument("texto.md");
        QVERIFY(e.saveNow());
        QVERIFY2(disk(p, "texto.md").contains("NO ME PIERDAS"), "se perdió lo escrito");
    }

    /** La carpeta del proyecto desaparece (un disco que se desconecta): el texto se rescata. */
    void reopeningReturnsToTheSamePlace()
    {
        // El autor, 22-dic: «la carpeta del proyecto no te abre en la misma página donde la habías dejado».
        auto p = project();
        QString text;
        for (int i = 1; i <= 90; ++i) {
            text += QString("INT. CASA %1 - NOCHE\n\nRolán mira la puerta un rato largo.\n\nROLÁN\nHola.\n\n").arg(i);
        }
        put(p, "texto.md", text);
        const auto mainView = [](QWidget* _root) {
            for (auto view : _root->findChildren<PageView*>()) {
                if (view->parentWidget()->inherits("QSplitter")) {
                    return view;
                }
            }
            return static_cast<PageView*>(nullptr);
        };
        qreal top = 0;
        int cursorAt = 0;
        {
            MainWindow window;
            window.resize(1200, 800);
            window.show();
            QVERIFY(window.openProject(p.path()));
            QTest::qWait(300);
            auto view = mainView(&window);
            QVERIFY(view);
            view->showPage(9);
            auto cursor = view->writer()->textCursor();
            cursorAt = cursor.position();
            view->verticalScrollBar()->setValue(view->verticalScrollBar()->value() + 260); // la rueda: el cursor no se mueve
            top = view->mapToScene(0, 0).y();
            // A otro documento y de vuelta: igual.
            auto editor = window.findChild<PageEditor*>();
            QString other;
            for (const auto& d : p.documents()) {
                other = d.title == "Sinopsis" ? d.file : other;
            }
            QVERIFY(editor->openDocument(other));
            QTest::qWait(50);
            QVERIFY(editor->openDocument("texto.md"));
            QTest::qWait(150);
            QVERIFY2(qAbs(view->mapToScene(0, 0).y() - top) < 2, qPrintable(QString::number(view->mapToScene(0, 0).y() - top)));
            QCOMPARE(view->writer()->textCursor().position(), cursorAt);
            window.close();
        }
        QCOMPARE(disk(p, "texto.md"), text); // el lugar va en los ajustes: el proyecto, intacto
        // Otra sesión, con otra ventana.
        MainWindow window;
        window.resize(1000, 700);
        window.show();
        QVERIFY(window.openProject(p.path()));
        QTest::qWait(1200); // con todo y el vuelo
        auto view = mainView(&window);
        QVERIFY2(qAbs(view->mapToScene(0, 0).y() - top) < 2, qPrintable(QString::number(view->mapToScene(0, 0).y() - top)));
        QCOMPARE(view->writer()->textCursor().position(), cursorAt);
        // Al escribir, la hoja vuelve a seguir al cursor.
        QTest::keyClick(view->viewport(), Qt::Key_End, Qt::ControlModifier);
        QTest::qWait(50);
        const QRectF now = view->writer()->mapRectToScene(view->writer()->cursorRect());
        QVERIFY(view->viewport()->rect().intersects(view->mapFromScene(now).boundingRect()));
    }

    void vanishedProjectIsRescued()
    {
        auto p = project();
        PageEditor e;
        QVERIFY(e.open(p));
        add(left(e), " SIN CARPETA");
        QVERIFY(QDir().rename(p.path(), p.path() + " ida"));
        QVERIFY(!e.saveAll());
        QCOMPARE(e.rescued().size(), 1);
        QFile copy(e.rescued().first());
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QVERIFY(copy.readAll().contains("SIN CARPETA"));
        // De vuelta la carpeta, se guarda en su lugar y la copia de rescate se va.
        QVERIFY(QDir().rename(p.path() + " ida", p.path()));
        QVERIFY(e.saveAll());
        QVERIFY(disk(p, "texto.md").contains("SIN CARPETA"));
        QVERIFY(e.rescued().isEmpty());
        QVERIFY(!copy.exists());
    }

    /** Cerrar la ventana guarda también la hoja de la derecha y la logline. */
    void closingSavesEverything()
    {
        auto p = project();
        p.addVersion("texto.md", "V.2.0");
        const QString second = p.groupOf("texto.md").versions.last().file;
        MainWindow window;
        window.show();
        window.openProject(p.path());
        auto e = window.findChild<PageEditor*>();
        QVERIFY(e->openDocument("texto.md"));
        e->compareWith(second);
        QVERIFY(right(*e));
        add(right(*e), " DERECHA");
        add(left(*e), " IZQUIERDA");
        QVERIFY(window.close());
        QVERIFY2(disk(p, "texto.md").contains("IZQUIERDA"), "hoja izquierda");
        QVERIFY2(disk(p, second).contains("DERECHA"), "hoja derecha");
    }
    void closingSavesTheLogline()
    {
        auto p = project();
        MainWindow window;
        window.show();
        window.openProject(p.path());
        auto e = window.findChild<PageEditor*>();
        e->showProjectPage();
        QPlainTextEdit* logline = nullptr;
        const auto visible = [&] { // cuando la pantalla termina de crecer
            for (auto edit : e->findChildren<QPlainTextEdit*>()) {
                if (edit->isVisible()) {
                    logline = edit;
                }
            }
            return logline != nullptr;
        };
        QTRY_VERIFY(visible());
        logline->setPlainText("Un dibujante busca a la niña.");
        QVERIFY(window.close());
        QCOMPARE(p.logline(), QString("Un dibujante busca a la niña."));
    }

    /** El archivo cambió fuera y el aviso del sistema no ha llegado: no se pisa. */
    void unseenExternalChangeIsNotOverwritten()
    {
        auto p = project();
        PageEditor e;
        QVERIFY(e.open(p));
        add(left(e), " LO MIO");
        put(p, "texto.md", kStart + "\nLO DE FUERA.\n");
        e.saveNow();
        const QString all = everything(p);
        QVERIFY2(all.contains("LO DE FUERA"), "se pisó lo de fuera");
        QVERIFY2(all.contains("LO MIO"), "se perdió lo de aquí");
    }
    void unseenExternalChangeInCompareIsNotOverwritten()
    {
        auto p = project();
        PageEditor e;
        QVERIFY(e.open(p));
        e.compareWith("sinopsis.md");
        add(right(e), " LO MIO");
        put(p, "sinopsis.md", "LO DE FUERA.\n");
        e.closeCompare();
        const QString all = everything(p);
        QVERIFY2(all.contains("LO DE FUERA"), "se pisó lo de fuera");
        QVERIFY2(all.contains("LO MIO"), "se perdió lo de aquí");
    }

    /** Comparar, buscar, reemplazar y deshacer a la vez: cada hoja guarda lo suyo y deshace lo suyo. */
    void compareSearchAndUndoTogether()
    {
        auto p = project();
        PageEditor e;
        e.resize(1200, 800);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        e.compareWith("sinopsis.md");
        auto l = left(e);
        auto r = right(e);
        QVERIFY(l && r);

        // Buscar en la hoja de la derecha y escribir sobre lo encontrado.
        r->setFocus();
        PageView* rightView = nullptr;
        for (auto v : e.findChildren<PageView*>()) {
            if (v->writer() == r) {
                rightView = v;
            }
        }
        QVERIFY(rightView);
        auto bar = rightView->findChild<PaneBar*>();
        QVERIFY(bar);
        bar->startSearch();
        auto field = bar->findChild<QLineEdit*>();
        QVERIFY(field);
        field->setText("sinopsis");
        QCOMPARE(r->textCursor().selectedText(), QString("sinopsis"));
        bar->closeSearch();
        r->setFocus();
        QTest::keyClicks(rightView->viewport(), "historia");
        add(l, " Se sienta.");

        // Deshacer en la derecha no toca la izquierda, y al revés.
        r->setFocus();
        e.undo();
        QVERIFY(r->document()->toPlainText().contains("Una sinopsis."));
        QVERIFY(l->document()->toPlainText().contains("Se sienta."));
        e.redo();
        QVERIFY(r->document()->toPlainText().contains("Una historia."));
        QVERIFY(e.saveAll());
        QCOMPARE(disk(p, "sinopsis.md"), QString("Una historia.\n"));
        QVERIFY(disk(p, "texto.md").contains("Hola. Se sienta."));
        QVERIFY(!disk(p, "texto.md").contains("historia"));
        QVERIFY(conflicts(p).isEmpty());
    }

    /** Doble Intro deja un renglón en blanco que sigue ahí al reabrir, en guion y en prosa. */
    void blankLinesSurviveReopening()
    {
        auto p = project();
        for (const QString file : { QString("texto.md"), QString("sinopsis.md") }) {
            {
                PageEditor e;
                e.resize(900, 700);
                e.show();
                QVERIFY(QTest::qWaitForWindowExposed(&e));
                QVERIFY(e.open(p));
                e.openDocument(file);
                auto w = left(e);
                PageView* view = nullptr;
                for (auto v : e.findChildren<PageView*>()) {
                    if (v->writer() == w) {
                        view = v;
                    }
                }
                QVERIFY(view);
                w->setFocus();
                auto c = w->textCursor();
                if (file == "texto.md") {
                    // En el guion, Intro en un renglón vacío cambia su tipo (como STARC): los renglones
                    // en blanco salen de dar Intro al principio de un párrafo.
                    c.setPosition(w->document()->findBlockByNumber(1).position());
                } else {
                    c.movePosition(QTextCursor::End);
                }
                w->setTextCursor(c);
                QTest::keyClick(view->viewport(), Qt::Key_Return);
                QTest::keyClick(view->viewport(), Qt::Key_Return);
                if (file != "texto.md") {
                    QTest::keyClicks(view->viewport(), "Despues.");
                }
                QVERIFY(e.saveAll());
            }
            PageEditor e;
            QVERIFY(e.open(p));
            e.openDocument(file);
            QStringList all;
            for (auto b = left(e)->document()->begin(); b.isValid(); b = b.next()) {
                all.append(b.text());
            }
            const bool kept = file == "texto.md"
                ? all.mid(0, 4) == QStringList({ "INT. CASA - NOCHE", "", "", "ROLÁN dibuja." })
                : all.size() >= 3 && all.last() == "Despues." && all.at(all.size() - 2).isEmpty()
                    && !all.at(all.size() - 3).isEmpty();
            QVERIFY2(kept, qPrintable(file + ": " + all.join(" | ") + "\n" + disk(p, file)));
        }
    }

    /** Con un conflicto sin resolver, lo que se sigue escribiendo también llega al disco. */
    void conflictKeepsSaving()
    {
        auto p = project();
        PageEditor e;
        QVERIFY(e.open(p));
        e.compareWith("sinopsis.md");
        add(left(e), " UNO");
        add(right(e), " UNO");
        put(p, "texto.md", "EXT. OTRA - DIA\n");
        put(p, "sinopsis.md", "OTRA.\n");
        QTest::qWait(600);
        add(left(e), " DOS");
        add(right(e), " DOS");
        QTest::qWait(2600);
        add(left(e), " TRES");
        add(right(e), " TRES");
        QTest::qWait(2600);
        QCOMPARE(everything(p).count("UNO DOS TRES"), 2);
        QCOMPARE(conflicts(p).size(), 2); // una copia por conflicto, no una por pausa
    }

    /** Lo que se compone mientras la carpeta sube nunca gana al disco, y con él se escribe, guarda y deshace igual. */
    void whatWasPreparedNeverHidesTheDisk()
    {
        for (const bool changed : { false, true }) {
            auto p = project();
            PageEditor e;
            e.prepareToOpen(p);
            QTest::qWait(40);
            QString now = kStart;
            if (changed) { // otro programa lo toca justo antes de abrirse
                now += "\nLlueve.\n";
                put(p, "texto.md", now);
            }
            QVERIFY(e.open(p));
            QCOMPARE(Manuscript::write(Kind::Screenplay, left(e)->paragraphs()), now);
            QVERIFY(!left(e)->document()->isUndoAvailable());
            e.saveNow();
            QCOMPARE(disk(p, "texto.md"), now);
            add(left(e), " Y ya.");
            QVERIFY(e.saveNow());
            QVERIFY(disk(p, "texto.md").contains(" Y ya."));
            left(e)->document()->undo();
            QVERIFY(e.saveNow());
            QCOMPARE(disk(p, "texto.md"), now);
            QVERIFY(conflicts(p).isEmpty());
        }
        // Se prepara uno y se abre otro; y lo preparado que nadie abrió se suelta solo.
        auto one = project(), two = project();
        put(two, "texto.md", "INT. OTRA - DÍA\n");
        PageEditor e;
        e.prepareToOpen(one);
        QVERIFY(e.open(two));
        QCOMPARE(left(e)->toPlainText(), QString("INT. OTRA - DÍA"));
        e.prepareToOpen(one);
        e.dropPrepared();
        QVERIFY(e.open(one));
        QCOMPARE(Manuscript::write(Kind::Screenplay, left(e)->paragraphs()), kStart);
        e.prepareToOpen(two); // y el editor se cierra con esto a medias
    }

    /** Abrir y cerrar un archivo con otro estilo no lo reescribe. */
    void openingDoesNotRewrite()
    {
        auto p = project();
        const QString odd = "int. casa - noche\nrenglón pegado\n\n\n\n[[nota]]\n\nROLÁN  \nHola.";
        put(p, "texto.md", odd);
        {
            PageEditor e;
            QVERIFY(e.open(p));
            e.openDocument("sinopsis.md");
            e.openDocument("texto.md");
            e.closeProject();
        }
        QCOMPARE(disk(p, "texto.md"), odd);
    }

    /** Escribir sin parar también guarda. */
    void typingWithoutPauseSaves()
    {
        auto p = project();
        PageEditor e;
        QVERIFY(e.open(p));
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 12500) {
            add(left(e), "x");
            QTest::qWait(400);
        }
        QVERIFY2(disk(p, "texto.md").contains("xxxxxxxx"), "nada llegó al disco en 12 s");
    }

    /** Un archivo que aparece vacío de golpe no vacía la hoja sin dejar copia. */
    void emptiedFileKeepsACopy()
    {
        auto p = project();
        PageEditor e;
        QVERIFY(e.open(p));
        put(p, "texto.md", "");
        QTest::qWait(3000);
        e.closeProject();
        QVERIFY2(everything(p).contains("dibuja"), "el texto desapareció");
    }

    /** Si no se puede leer _proyecto.md, no se escribe encima una ficha en blanco. */
    void unreadableCardIsNotReplaced()
    {
        auto p = project();
        const QString card = p.projectFilePath();
        QFile::setPermissions(card, QFile::WriteOwner);
        p.setLogline("algo");
        p.setTitle("otro");
        QFile::setPermissions(card, QFile::ReadOwner | QFile::WriteOwner);
        QCOMPARE(p.documents().size(), 3);
    }

    // --- ⌘Z y ⇧⌘Z -------------------------------------------------------------------------------

    /** Ir a otro documento y volver no borra el deshacer. */
    void undoSurvivesChangingDocument()
    {
        auto p = project();
        PageEditor e;
        e.resize(1000, 800);
        e.show();
        QVERIFY(e.open(p));
        const auto before = left(e)->paragraphs();
        QTextCursor c(left(e)->document());
        c.select(QTextCursor::Document);
        c.removeSelectedText();
        e.openDocument("sinopsis.md");
        e.openDocument("texto.md");
        e.undo();
        QCOMPARE(left(e)->paragraphs(), before);
    }

    /** Deshacer lleva el cursor a donde se deshizo. */
    void undoShowsWhereItHappened()
    {
        auto p = project();
        PageEditor e;
        e.resize(1000, 800);
        e.show();
        QVERIFY(e.open(p));
        QTextCursor c(left(e)->document());
        c.setPosition(3);
        c.insertText("XX");
        c.movePosition(QTextCursor::End);
        left(e)->setTextCursor(c);
        e.undo();
        QVERIFY(left(e)->textCursor().position() <= 6);
        e.redo();
        QVERIFY(left(e)->textCursor().position() <= 6);
    }

    /** Cortar y pegar una escena conserva personajes, diálogos y énfasis. */
    void cutAndPasteKeepsTheScene()
    {
        auto p = project();
        PageEditor e;
        e.resize(1000, 800);
        e.show();
        QVERIFY(e.open(p));
        const auto before = left(e)->paragraphs();
        e.selectAll();
        e.cut();
        e.paste();
        QCOMPARE(left(e)->paragraphs(), before);
        e.undo();
        e.undo();
        QCOMPARE(left(e)->paragraphs(), before);
    }

    /** Cientos de cambios al azar: todo se deshace hasta el principio y se rehace hasta el final. */
    void randomEditsUndoAndRedo()
    {
        QRandomGenerator random(122);
        for (int round = 0; round < 12; ++round) {
            auto p = project();
            PageEditor e;
            e.resize(900, 700);
            e.show();
            QVERIFY(e.open(p));
            auto w = left(e);
            const auto start = w->paragraphs();
            QVector<QVector<Manuscript::Paragraph>> states;
            for (int i = 0; i < 120; ++i) {
                QTextCursor c(w->document());
                const int length = w->document()->characterCount() - 1;
                const int a = random.bounded(length + 1);
                c.setPosition(a);
                const int what = random.bounded(9);
                if (what >= 6) {
                    c.setPosition(qMin(length, a + random.bounded(40)), QTextCursor::KeepAnchor);
                }
                w->setTextCursor(c);
                auto view = w->scene()->views().first();
                switch (what) {
                case 0: QTest::keyClicks(view->viewport(), "Hola nandu "); break;
                case 1: QTest::keyClick(view->viewport(), Qt::Key_Return); break;
                case 2: QTest::keyClick(view->viewport(), Qt::Key_Tab); break;
                case 3: QTest::keyClick(view->viewport(), Qt::Key_Backspace); break;
                case 4: w->setCurrentBlockType(Manuscript::blocksOf(Kind::Screenplay).at(random.bounded(7))); break;
                case 5: QTest::keyClick(view->viewport(), Qt::Key_Delete); break;
                case 6: w->toggleEmphasis(Manuscript::Style(1 << random.bounded(3))); break;
                case 7: e.cut(); break;
                case 8: e.paste(); break;
                }
                if (i % 17 == 0) {
                    QVERIFY(e.saveNow()); // guardar no corta la cadena
                }
            }
            const auto final = w->paragraphs();
            int steps = 0;
            while (w->document()->isUndoAvailable() && steps < 5000) {
                e.undo();
                ++steps;
            }
            QCOMPARE(w->paragraphs(), start);
            while (w->document()->isRedoAvailable()) {
                e.redo();
            }
            QCOMPARE(w->paragraphs(), final);
        }
    }

    /** ⌘Z después de escribir un rato no se lleva todo de un golpe. */
    void undoGoesStepByStep()
    {
        auto p = project();
        PageEditor e;
        e.resize(900, 700);
        e.show();
        QVERIFY(e.open(p));
        auto w = left(e);
        e.focusWriter();
        auto c = w->textCursor();
        c.movePosition(QTextCursor::End);
        w->setTextCursor(c);
        const int before = w->document()->characterCount();
        const QString phrase = "Una frase larga que se escribe de corrido sin parar ni una vez. ";
        for (int i = 0; i < 5; ++i) {
            QTest::keyClicks(w->scene()->views().first()->viewport(), phrase);
        }
        const int typed = w->document()->characterCount() - before;
        QCOMPARE(typed, int(phrase.size()) * 5);
        e.undo();
        const int left = w->document()->characterCount() - before;
        QVERIFY2(left >= typed / 2, qPrintable(QString("un solo ⌘Z quitó %1 de %2 letras").arg(typed - left).arg(typed)));
    }

    /** Las letras con acento (que llegan por otro camino) van en el mismo paso que su palabra. */
    void accentsStayInTheirUndoStep()
    {
        auto p = project();
        PageEditor e;
        e.resize(900, 700);
        e.show();
        QVERIFY(e.open(p));
        auto w = left(e);
        e.focusWriter();
        auto c = w->textCursor();
        c.movePosition(QTextCursor::End);
        w->setTextCursor(c);
        const QString before = w->toPlainText();
        auto target = w->scene()->views().first()->viewport();
        QTest::keyClicks(target, "canci");
        QInputMethodEvent waiting("´", {});
        QCoreApplication::sendEvent(w->scene()->views().first(), &waiting);
        QInputMethodEvent accent;
        accent.setCommitString("ó");
        QCoreApplication::sendEvent(w->scene()->views().first(), &accent);
        QTest::keyClicks(target, "n");
        QCOMPARE(w->toPlainText(), before + "canción");
        e.undo();
        QCOMPARE(w->toPlainText(), before);
        e.redo();
        QCOMPARE(w->toPlainText(), before + "canción");
    }

    /** ⌘X, ⌘V, ⌘Z y ⇧⌘Z desde el teclado hacen lo mismo que el menú. */
    void keysMatchTheMenu()
    {
        auto p = project();
        PageEditor e;
        e.resize(900, 700);
        e.show();
        QVERIFY(e.open(p));
        auto w = left(e);
        auto target = w->scene()->views().first()->viewport();
        const auto before = w->paragraphs();
        e.selectAll();
        QTest::keySequence(target, QKeySequence::Cut);
        QVERIFY(w->toPlainText().isEmpty());
        QTest::keySequence(target, QKeySequence::Paste);
        QCOMPARE(w->paragraphs(), before);
        QTest::keySequence(target, QKeySequence::Undo);
        QVERIFY(w->toPlainText().isEmpty());
        QTest::keySequence(target, QKeySequence::Redo);
        QCOMPARE(w->paragraphs(), before);
    }

    // --- ⌘Z en las fichas ------------------------------------------------------------------------

    /** Cambiar de personaje y volver no pierde el historial; rol y género también se deshacen. */
    void fichaUndoSurvivesChangingFicha()
    {
        auto p = project();
        const auto a = p.addMemoryEntry(ProjectFolder::kCharactersFolder, "ROLÁN").file;
        const auto b = p.addMemoryEntry(ProjectFolder::kCharactersFolder, "PIRRO").file;
        const auto place = p.addMemoryEntry(ProjectFolder::kLocationsFolder, "CASA").file;
        PageEditor e;
        e.resize(900, 700);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        QVERIFY(e.openDocument(a));
        const QString start = disk(p, a);
        auto page = e.findChild<FichaPage*>();
        const auto first = [page] { return page->findChildren<QPlainTextEdit*>().first(); };
        const auto role = [page] { return page->findChildren<QComboBox*>().first(); };
        const auto age = [page] {
            for (auto line : page->findChildren<QLineEdit*>()) {
                if (!qobject_cast<QComboBox*>(line->parentWidget())) {
                    return line;
                }
            }
            return static_cast<QLineEdit*>(nullptr);
        };
        first()->setFocus();
        QTest::keyClicks(first(), "Dibuja");
        role()->setCurrentIndex(1);
        const QString chosen = role()->currentText();
        QTest::keyClicks(age(), "18");
        QVERIFY(e.saveAll());
        const QString full = disk(p, a);

        QVERIFY(e.openDocument(b));
        e.undo(); // nada que deshacer en esta: no toca la otra
        QTest::keyClicks(first(), "Graba");
        QVERIFY(e.openDocument(place)); // otra plantilla: los cuadros se rehacen
        QVERIFY(e.openDocument("texto.md"));
        QVERIFY(e.openDocument(a));
        QCOMPARE(disk(p, a), full);

        e.undo();
        QCOMPARE(age()->text(), QString());
        QCOMPARE(role()->currentText(), chosen);
        e.undo();
        QCOMPARE(role()->currentText(), QString());
        QCOMPARE(first()->toPlainText(), QString("Dibuja"));
        e.undo();
        QCOMPARE(first()->toPlainText(), QString());
        QVERIFY(!page->canUndo());
        QVERIFY(e.saveAll());
        QCOMPARE(disk(p, a).simplified(), start.simplified());
        e.redo();
        e.redo();
        e.redo();
        QVERIFY(e.saveAll());
        QCOMPARE(disk(p, a), full);
        // La otra conserva lo suyo.
        QVERIFY(e.openDocument(b));
        QCOMPARE(first()->toPlainText(), QString("Graba"));
        e.undo();
        QCOMPARE(first()->toPlainText(), QString());
        // Con el teclado, dentro del cuadro, es lo mismo.
        first()->setFocus();
        QTest::keySequence(first(), QKeySequence::Redo);
        QCOMPARE(first()->toPlainText(), QString("Graba"));
        QTest::keySequence(first(), QKeySequence::Undo);
        QCOMPARE(first()->toPlainText(), QString());
    }

    /** Con la ventana y su menú, ⌘Z en un cuadro de la ficha deshace un paso, no dos. */
    void fichaShortcutUndoesOnce()
    {
        auto p = project();
        const auto a = p.addMemoryEntry(ProjectFolder::kCharactersFolder, "ROLÁN").file;
        MainWindow window;
        window.show();
        QVERIFY(window.openProject(p.path()));
        auto e = window.findChild<PageEditor*>();
        QVERIFY(e->openDocument(a));
        QApplication::setActiveWindow(&window);
        auto edit = e->findChild<FichaPage*>()->findChildren<QPlainTextEdit*>().first();
        edit->setFocus();
        QTRY_VERIFY(edit->hasFocus());
        edit->insertPlainText("uno");
        edit->insertPlainText(" dos");
        edit->insertPlainText(" tres");
        QTest::keySequence(edit, QKeySequence::Undo);
        QCOMPARE(edit->toPlainText(), QString("uno dos"));
        QTest::keySequence(edit, QKeySequence::Undo);
        QCOMPARE(edit->toPlainText(), QString("uno"));
        QTest::keySequence(edit, QKeySequence::Redo);
        QCOMPARE(edit->toPlainText(), QString("uno dos"));
    }

    /** Un cambio de fuera en la ficha (Obsidian) se puede deshacer, y lo de antes también. */
    void outsideFichaChangeCanBeUndone()
    {
        const QString one = "# UNO\n\nNota.\n\n## Casting\nCabello largo.\n";
        const QString two = "# UNO\n\nNota.\n\n## Casting\nCabello corto.\n";
        const QString other = "# UNO\n\n## Antes\nOtra.\n\n## Casting\nCabello corto.\n";
        FichaPage page;
        page.setFicha(Ficha::Type::Character, "UNO", one);
        page.setFicha(Ficha::Type::Character, "DOS", "# DOS\n");
        page.setFicha(Ficha::Type::Character, "UNO", two);
        QCOMPARE(page.markdown(), two);
        page.undo();
        QCOMPARE(page.markdown(), one);
        page.redo();
        QCOMPARE(page.markdown(), two);
        // Si cambian las secciones, un paso viejo no puede caer en la que no es.
        page.setFicha(Ficha::Type::Character, "UNO", other);
        QVERIFY(!page.canUndo());
        QCOMPARE(page.markdown(), other);
    }

    /** Un «## » tecleado dentro de un campo no se duplica al seguir escribiendo. */
    void headingTypedInAFieldIsNotDuplicated()
    {
        FichaPage page;
        page.setFicha(Ficha::Type::Character, "UNO", "# UNO\n");
        auto edit = page.findChildren<QPlainTextEdit*>().first();
        edit->setPlainText("Uno\n## Propio\nDos");
        page.setModified(false);
        edit->setPlainText("Uno\n## Propio\nDos tres");
        QCOMPARE(page.markdown().count("## Propio"), 1);
    }

    /** Miles de cambios al azar en tres fichas: deshacer todo vuelve al principio y rehacer, al final. */
    void randomFichaHistory()
    {
        QRandomGenerator random(122);
        const QStringList names = { "UNO", "DOS", "TRES" };
        for (int round = 0; round < 6; ++round) {
            QMap<QString, QString> disk;
            for (const auto& name : names) {
                disk[name] = "---\nrol: principal\n---\n# " + name
                    + "\n\nNota *de* " + name + ".\n\n## Casting\nCabello.\n";
            }
            const auto original = disk;
            FichaPage page;
            QString current;
            const auto go = [&](const QString& _name) {
                if (!current.isEmpty()) {
                    disk[current] = page.markdown();
                    page.setModified(false);
                }
                current = _name;
                page.setFicha(Ficha::Type::Character, _name, disk[_name]);
            };
            go("UNO");
            for (int i = 0; i < 250; ++i) {
                const int what = random.bounded(10);
                auto plains = page.findChildren<QPlainTextEdit*>();
                auto edit = plains.at(random.bounded(2) ? random.bounded(int(plains.size()))
                                                        : int(plains.size()) - 1);
                if (what < 5) {
                    auto cursor = edit->textCursor();
                    cursor.setPosition(random.bounded(int(edit->toPlainText().size()) + 1));
                    edit->setTextCursor(cursor);
                    QTest::keyClicks(edit, QStringList{ "hola ", "x", "a*b_c ", "uno dos" }.at(random.bounded(4)));
                } else if (what == 5 && !edit->toPlainText().isEmpty()) {
                    auto cursor = edit->textCursor();
                    cursor.movePosition(QTextCursor::End);
                    edit->setTextCursor(cursor);
                    QTest::keyClick(edit, Qt::Key_Backspace);
                } else if (what == 6) {
                    auto combos = page.findChildren<QComboBox*>();
                    auto combo = combos.at(random.bounded(int(combos.size())));
                    combo->setCurrentIndex(random.bounded(combo->count()));
                } else if (what == 7) {
                    page.undo();
                } else if (what == 8) {
                    page.redo();
                } else {
                    go(names.at(random.bounded(3)));
                }
            }
            for (const auto& name : names) {
                go(name);
                while (page.canRedo()) {
                    page.redo();
                }
                const QString last = page.markdown();
                while (page.canUndo()) {
                    page.undo();
                }
                QCOMPARE(Ficha::write(Ficha::Type::Character, name,
                                      Ficha::parse(Ficha::Type::Character, page.markdown()),
                                      page.markdown()),
                         Ficha::write(Ficha::Type::Character, name,
                                      Ficha::parse(Ficha::Type::Character, original[name]),
                                      original[name]));
                while (page.canRedo()) {
                    page.redo();
                }
                QCOMPARE(page.markdown(), last);
            }
        }
    }

    // --- Lo que se escribe es lo que se vuelve a leer ---------------------------------------------

    void everythingWrittenIsReadBack()
    {
        QRandomGenerator random(7);
        const QStringList bits = { "Hola", " ", "(", ")", "*", "_", "\\", "#", ">", "<", "!", "@", ".", "..", "+",
                                   "=", "~", "[[nota]]", "INT. CASA", "TO:", "CORTE A:", "ñ", "¿", "---", "<u>",
                                   "1", "-", "  ", "\"", "|", "ROLÁN", "^", "/*", "**" };
        QStringList failures;
        for (const Kind kind : { Kind::Screenplay, Kind::Novel, Kind::Poem, Kind::TitlePage }) {
            const auto blocks = Manuscript::blocksOf(kind);
            for (int i = 0; i < 6000; ++i) {
                QVector<Manuscript::Paragraph> written;
                const int n = 1 + random.bounded(4);
                for (int k = 0; k < n; ++k) {
                    QString text;
                    for (int j = 0; j <= random.bounded(5); ++j) {
                        text += bits.at(random.bounded(bits.size()));
                    }
                    written.append({ blocks.at(random.bounded(blocks.size())), text });
                }
                const QString md = Manuscript::write(kind, written);
                const auto read = Manuscript::parse(kind, md);
                const auto flat = [](const QVector<Manuscript::Paragraph>& _p) {
                    QStringList all;
                    for (const auto& p : _p) {
                        QString t = p.text.simplified().toUpper();
                        // Los paréntesis de la acotación los pone Aula: no cuentan.
                        while (t.startsWith('(')) t.remove(0, 1);
                        while (t.endsWith(')')) t.chop(1);
                        t = t.simplified();
                        if (!t.isEmpty() && t != "()") all << t;
                    }
                    return all;
                };
                if (flat(read) != flat(written)) {
                    failures << QString("%1: %2  →  %3  [%4]").arg(int(kind)).arg(flat(written).join(" ¶ "), flat(read).join(" ¶ "), QString(md).replace('\n', "⏎"));
                }
            }
        }
        for (int i = 0; i < qMin<int>(25, failures.size()); ++i) {
            qWarning().noquote() << failures.at(i);
        }
        QCOMPARE(failures.size(), 0);
    }
    void dialogueWithParenthesisIsStable()
    {
        const QVector<Manuscript::Paragraph> scene = { { Block::Character, "ROLÁN" },
                                                       { Block::Dialogue, "(ríe) No puede ser." } };
        const auto read = Manuscript::parse(Kind::Screenplay, Manuscript::write(Kind::Screenplay, scene));
        QCOMPARE(read, scene);
    }

    // --- Copias ----------------------------------------------------------------------------------

    /** Dos proyectos con el mismo nombre de carpeta no mezclan sus copias. */
    void backupsOfTwinsDoNotMix()
    {
        const QString backups = m_root.filePath("copias-gemelas");
        auto one = ProjectFolder::create(m_root.filePath("a"), "Gemelo", Kind::Screenplay);
        auto two = ProjectFolder::create(m_root.filePath("b"), "Gemelo", Kind::Screenplay);
        const QString first = Backups::make(one.path(), backups, 7);
        const QString second = Backups::make(two.path(), backups, 7);
        QVERIFY(!first.isEmpty() && !second.isEmpty());
        QVERIFY(QFileInfo(first).path() != QFileInfo(second).path());
        QCOMPARE(Backups::list(one.path(), backups).size(), 1);
    }

    /** Pasar una ficha de «Rolán» a «ROLÁN» es el mismo archivo, no un choque. */
    void renamingOnlyTheCaseWorks()
    {
        auto p = project();
        const auto entry = p.addMemoryEntry(ProjectFolder::kCharactersFolder, "Rolán");
        QString error;
        QVERIFY2(p.renameDocument(entry.file, "ROLÁN", &error), qPrintable(error));
        QCOMPARE(p.memoryEntries(ProjectFolder::kCharactersFolder).first().title, QString("ROLÁN"));
    }

    /** Un día de mucho trabajo no tira las copias de los días anteriores. */
    void backupsKeepOlderDays()
    {
        auto p = project();
        const QString folder = Backups::folderFor(p.path(), m_root.filePath("copias"));
        for (int day = 1; day <= 5; ++day) {
            QDir().mkpath(folder + "/" + QDateTime::currentDateTime().addDays(-day).toString("yyyy-MM-dd") + " 10.00.00");
        }
        for (int i = 0; i < 9; ++i) {
            p.writeDocument("texto.md", kStart + QString::number(i) + QString(i, 'a'));
            QVERIFY(!Backups::make(p.path(), m_root.filePath("copias"), 7).isEmpty());
            QTest::qWait(1050);
        }
        QSet<QString> days;
        for (const auto& copy : Backups::list(p.path(), m_root.filePath("copias"))) {
            days.insert(copy.when.toString("yyyy-MM-dd"));
        }
        QCOMPARE(days.size(), 6);
    }

    /** Un campo del proyecto que aquí no se tocó no pisa lo que alguien cambió por fuera. */
    void projectPageOnlyWritesWhatWasTouched()
    {
        auto p = project();
        p.setLogline("La de antes.");
        p.setTagline("Frase.");
        ProjectPage page;
        page.setProject(p);
        QVERIFY(p.setLogline("Escrita por fuera."));
        page.saveNow();
        QCOMPARE(p.logline(), QString("Escrita por fuera."));

        // Si al abrir no se pudo leer la ficha, los campos salen vacíos: vacíos no se guardan.
        QFile::setPermissions(p.projectFilePath(), QFileDevice::Permissions());
        page.setProject(p);
        QFile::setPermissions(p.projectFilePath(), QFile::ReadOwner | QFile::WriteOwner);
        page.saveNow();
        QCOMPARE(p.logline(), QString("Escrita por fuera."));
        QCOMPARE(p.tagline(), QString("Frase."));

        page.setProject(p);
        page.findChild<QPlainTextEdit*>()->setPlainText("Escrita aquí.");
        page.saveNow();
        QCOMPARE(p.logline(), QString("Escrita aquí."));
    }

    /** Las estadísticas salen igual de la hoja abierta que de componer el guion aparte. */
    /**
     * El mismo guion abierto a la izquierda y en una hoja del corcho (21-dic). Lo que se escribió
     * a la izquierda sin guardar no se pierde al editar la hoja, y al volver a la izquierda se ve
     * lo que se escribió en el corcho.
     */
    static qreal luminance(const QColor& _c)
    {
        const auto f = [](qreal _v) { return _v <= 0.03928 ? _v / 12.92 : std::pow((_v + 0.055) / 1.055, 2.4); };
        return 0.2126 * f(_c.redF()) + 0.7152 * f(_c.greenF()) + 0.0722 * f(_c.blueF());
    }
    /** El contraste entre lo escrito en _widget y su fondo: el más alto de sus píxeles contra el de en medio. */
    static qreal contrast(PageEditor& _e, const QWidget* _widget, const QMargins& _inside = {})
    {
        const QImage frame = _e.grab().toImage();
        const qreal ratio = _e.devicePixelRatioF();
        const QRect r = QRect(_widget->mapTo(&_e, QPoint()), _widget->size()).marginsRemoved(_inside);
        QVector<qreal> all;
        for (int y = int(r.top() * ratio); y < r.bottom() * ratio; ++y) {
            for (int x = int(r.left() * ratio); x < r.right() * ratio; ++x) {
                if (frame.rect().contains(x, y)) {
                    all.append(luminance(frame.pixelColor(x, y)));
                }
            }
        }
        if (all.size() < 100) {
            return 0;
        }
        std::sort(all.begin(), all.end());
        const qreal middle = all.at(all.size() / 2);
        // Unos cuantos píxeles, no uno: una letra delgada tiene más de tres.
        const qreal high = all.at(all.size() - 4), low = all.at(3);
        return std::max((high + 0.05) / (middle + 0.05), (middle + 0.05) / (low + 0.05));
    }
    /** Los menús de vidrio se leen encima de la hoja, de la mesa y del corcho, ahumados y claros. */
    void thePanelNamesAreReadable()
    {
        auto p = project();
        const auto before = Glass::settings();
        PageEditor e;
        e.resize(1400, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        e.setDocumentsVisible(true);
        auto rail = e.findChild<SideRail*>();
        auto card = e.findChild<QWidget*>("tarjetaDocumentos");
        QVERIFY(rail && card);
        for (bool light : { false, true }) {
            auto glass = before;
            glass.light = light;
            Glass::setSettings(glass);
            for (bool cork : { false, true }) {
                if (cork) {
                    e.showCork();
                } else {
                    e.openDocument("texto.md");
                }
                rail->button(SideRail::Documents)->click();
                QTRY_VERIFY(!static_cast<GlassPanel*>(card)->isMoving() && card->isVisible());
                QTest::qWait(350); // la hoja ya se recorrió
                const QString where = QStringLiteral("%1 %2").arg(light ? "claro" : "ahumado", cork ? "corcho" : "hoja");
                int rows = 0;
                for (auto button : card->findChildren<QAbstractButton*>()) {
                    if (dynamic_cast<MenuRow*>(button) && button->isVisible()) {
                        ++rows;
                        const qreal c = contrast(e, button, { 50, 6, 60, 6 });
                        QVERIFY2(c > 4.5, qPrintable(QStringLiteral("%1 %2: %3").arg(where, button->text()).arg(c)));
                    }
                }
                QVERIFY(rows > 0);
                for (int item : { SideRail::Project, SideRail::Export }) {
                    const qreal c = contrast(e, rail->button(SideRail::Item(item)));
                    QVERIFY2(c > 4.5, qPrintable(QStringLiteral("%1 cápsula: %2").arg(where).arg(c)));
                }
                rail->button(SideRail::Documents)->click();
                QTRY_VERIFY(!card->isVisible());
            }
        }
        Glass::setSettings(before);
    }

    /**
     * Sin barra de título (el autor, 21-dic): lo de adentro llega hasta arriba y los tres botones van encima.
     * En una Mac con pantalla (QT_QPA_PLATFORM=cocoa) revisa además que los clics de ahí le lleguen.
     */
    void theWindowHasNoTitleBar()
    {
        QApplication::setStyle(new AppStyle); // como main()
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.openProject(project().path()));
        QTest::qWait(700);
        QWidget* bar = nullptr;
        for (auto one : window.findChildren<PaneBar*>()) {
            bar = one->isVisible() ? one : bar;
        }
        QVERIFY(bar);
        // Sin pantalla, el menú va dentro de la ventana; en la Mac, en la barra del sistema.
        const int menu = window.menuBar()->isNativeMenuBar() ? 0 : window.menuBar()->height();
        QCOMPARE(bar->mapTo(&window, QPoint()).y(), menu + 14);
        QVERIFY(bar->mapTo(&window, QPoint()).x() >= PaneBar::kWindowButtons);
        if (QGuiApplication::platformName() == QLatin1String("cocoa")) {
            QCOMPARE(window.frameGeometry(), window.geometry()); // ni un punto de barra
            QVERIFY(WindowChrome::contentGetsClickAt(&window, bar->mapTo(&window, bar->rect().center()).x(), 18));
            QVERIFY(WindowChrome::contentGetsClickAt(&window, 200, 6));
        }
    }

    /**
     * Donde se escribe, se nota (el autor, 22-dic): sobre la hoja el ratón es la barra de texto y en la mesa la
     * flecha; al abrir, y al cerrar cualquier menú o pantalla, el cursor de inserción está puesto y parpadea.
     */
    void writingShowsItsCursors()
    {
        auto p = project();
        PageEditor e;
        e.resize(1440, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        e.activateWindow();
        QVERIFY(e.open(p));
        QTest::qWait(300);
        auto w = left(e);
        auto view = qobject_cast<PageView*>(w->scene()->views().first());
        const auto pointer = [&](const QPointF& _scene) {
            QTest::mouseMove(view->viewport(), view->mapFromScene(_scene)); // lejos de la barra flotante
            QCoreApplication::processEvents();
            return view->viewport()->cursor().shape();
        };
        QCOMPARE(pointer({ 300, 450 }), Qt::IBeamCursor); // el texto
        QCOMPARE(pointer({ 10, 450 }), Qt::IBeamCursor); // el margen: un clic ahí también escribe
        QCOMPARE(pointer({ -30, 450 }), Qt::ArrowCursor); // la mesa
        QCOMPARE(pointer({ 300, 450 }), Qt::IBeamCursor);

        // El cursor de inserción: en algún momento del parpadeo la hoja cambia justo donde está.
        const auto blinks = [&] {
            const QRect at = view->mapFromScene(w->mapRectToScene(w->cursorRect())).boundingRect().adjusted(-3, -2, 3, 2);
            const QImage first = view->viewport()->grab(at).toImage();
            for (int i = 0; i < 30; ++i) {
                QTest::qWait(50);
                if (view->viewport()->grab(at).toImage() != first) {
                    return true;
                }
            }
            return false;
        };
        QStringList without;
        if (!w->hasFocus() || !blinks()) {
            without << "al abrir";
        }
        for (const char* one : { "documentos", "exportar", "proyecto", "memoria", "estadisticas" }) {
            auto button = e.findChild<QToolButton*>(QStringLiteral("capsula-") + one);
            QVERIFY2(button, one);
            for (int k = 0; k < 2; ++k) { // abre y cierra con el mismo botón
                QTest::mouseClick(button, Qt::LeftButton);
                QTest::qWait(900);
            }
            if (!w->hasFocus() || !blinks()) {
                without << QString("al cerrar %1 (foco en %2)").arg(one,
                    QApplication::focusWidget() ? QApplication::focusWidget()->metaObject()->className() : "nada");
            }
        }
        QVERIFY2(without.isEmpty(), qPrintable("Sin cursor de inserción: " + without.join(", ")));
    }

    /**
     * Ningún menú se encima con otro ni con la orilla, y entre ellos hay aire (el autor, 21-dic: «ten
     * cuidado que los menús no se sobrepongan»): todas las combinaciones, en tres tamaños de ventana.
     */
    void menusNeverTouch()
    {
        auto p = project();
        PageEditor e;
        e.resize(1440, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        e.setDocumentsVisible(true);
        auto rail = e.findChild<SideRail*>();
        auto gear = e.findChild<QToolButton*>("tuerca");
        auto cork = e.findChild<CorkPage*>();
        QStringList wrong;
        const auto check = [&](const QString& _what) {
            QTest::qWait(480);
            // Con la máquina ocupada las animaciones duran más: se espera a que todo termine de moverse.
            for (int turn = 0; turn < 60; ++turn) {
                const auto panels = e.findChildren<GlassPanel*>();
                if (std::none_of(panels.cbegin(), panels.cend(), [](GlassPanel* _p) { return _p->isMoving(); })) {
                    break;
                }
                QTest::qWait(50);
            }
            QList<QPair<QString, QRect>> pieces;
            const auto add = [&](const QString& _name, QWidget* _w) {
                if (_w->isVisible()) {
                    pieces.append({ _name, QRect(_w->mapTo(&e, QPoint()), _w->size()) });
                }
            };
            for (auto panel : e.findChildren<GlassPanel*>()) {
                add(panel->objectName(), panel);
            }
            for (auto bar : e.findChildren<QFrame*>()) {
                if (bar->objectName().startsWith("widgetFlotante")) {
                    add(bar->objectName(), bar);
                }
            }
            for (auto button : e.findChildren<QToolButton*>()) {
                if (dynamic_cast<GlassButton*>(button)) {
                    add(button->objectName() + button->toolTip().left(8), button);
                }
            }
            if (pieces.size() < 4) {
                wrong << _what + QStringLiteral(": faltan piezas");
            }
            for (int i = 0; i < pieces.size(); ++i) {
                const QRect a = pieces.at(i).second;
                if (!e.rect().adjusted(8, 8, -8, -8).contains(a)) {
                    wrong << _what + QStringLiteral(": se sale ") + pieces.at(i).first;
                }
                for (int j = i + 1; j < pieces.size(); ++j) {
                    const QRect b = pieces.at(j).second;
                    const int gap = std::max({ a.left() - b.right(), b.left() - a.right(), a.top() - b.bottom(), b.top() - a.bottom() }) - 1;
                    if (gap < 8) {
                        wrong << QStringLiteral("%1: %2 y %3 a %4 px").arg(_what, pieces.at(i).first, pieces.at(j).first).arg(gap);
                    }
                }
            }
        };
        for (const QSize size : { QSize(1440, 900), QSize(1000, 760), QSize(720, 640) }) {
            const QString s = QString::number(size.width());
            e.resize(size);
            check(s + " hoja");
            rail->button(SideRail::Documents)->click();
            check(s + " documentos");
            gear->click(); // de una tarjeta a otra
            check(s + " mesa");
            gear->click();
            e.showCork();
            check(s + " corcho");
            cork->setDrawerOpen(true);
            check(s + " corcho y hojas");
            rail->button(SideRail::Export)->click();
            check(s + " corcho, hojas y exportar");
            rail->button(SideRail::Export)->click();
            cork->setDrawerOpen(false);
            e.openDocument("texto.md");
        }
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join("\n")));
        QSettings().remove("corcho/cajon-abierto");
    }

    /** ⌘Z y ⇧⌘Z en lo que no es texto (el autor, 22-dic): documentos, versiones, fichas, El proyecto. */
    void undoReachesEverything()
    {
        QTemporaryDir folder;
        QString error;
        auto p = ProjectFolder::create(folder.path(), "Deshacer", Manuscript::Kind::Screenplay, &error);
        QVERIFY2(p.isValid(), qPrintable(error));
        QVERIFY(p.writeDocument("texto.md", "INT. CASA - DÍA\n\nANA\nHola.\n", &error));
        const auto notes = p.addDocument(Manuscript::Kind::Novel, "Notas", "Una nota.\n", &error);
        QVERIFY(!notes.file.isEmpty());
        QVERIFY(p.setDocumentColor(notes.file, "#ff0000", &error));
        const auto ana = p.addMemoryEntry(ProjectFolder::kCharactersFolder, "ANA", &error);
        const auto bruno = p.addMemoryEntry(ProjectFolder::kCharactersFolder, "BRUNO", &error);
        QVERIFY(!ana.file.isEmpty() && !bruno.file.isEmpty());
        PageEditor e;
        e.resize(1300, 850);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        const auto card = [&] { // lo que dice la ficha, sin importar en qué orden van sus apartados
            QStringList all{ p.title(), p.author(), p.hiddenItems().join('/') };
            for (const auto& d : p.documents()) {
                all << d.file + '|' + d.title + '|' + d.version + '|' + p.documentColor(d.file);
            }
            return all.join('\n').toUtf8();
        };
        const auto bytes = [&](const QString& _file) {
            QFile file(p.documentPath(_file));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(no está)");
        };
        // Cada cosa, ida y vuelta dos veces: el proyecto queda idéntico.
        const auto roundTrip = [&](const char* _what, const QString& _file, const std::function<void()>& _do) {
            const QByteArray cardBefore = card(), before = bytes(_file);
            _do();
            const QByteArray cardAfter = card(), after = bytes(_file);
            QVERIFY2(cardAfter != cardBefore || after != before, _what);
            for (int i = 0; i < 2; ++i) {
                e.undo();
                QVERIFY2(card() == cardBefore, qPrintable(QStringLiteral("%1\nantes:\n%2\nahora:\n%3").arg(_what, QString::fromUtf8(cardBefore), QString::fromUtf8(card()))));
                QVERIFY2(bytes(_file) == before, _what);
                e.redo();
                QVERIFY2(card() == cardAfter, _what);
                QVERIFY2(bytes(_file) == after, _what);
            }
            e.undo();
        };
        QVERIFY(e.openDocument(notes.file));
        roundTrip("quitar", notes.file, [&] { QCOMPARE(e.removeDocument(notes.file), QString()); });
        QCOMPARE(p.documentColor(notes.file), QStringLiteral("#ff0000"));
        QVERIFY(e.openDocument("texto.md"));
        roundTrip("renombrar", notes.file, [&] { QCOMPARE(e.renameDocument(notes.file, "Apuntes"), QString()); });
        roundTrip("color", notes.file, [&] { e.setCurrentColor("#00ff00", notes.file); });
        roundTrip("mover", notes.file, [&] { e.moveCurrentDocument(-1, notes.file); });
        roundTrip("version", "texto V.2.0.md", [&] { QCOMPARE(e.createVersion("texto.md", "V.2.0", false), QString()); });
        QVERIFY(e.openDocument(bruno.file));
        roundTrip("ficha quitada", bruno.file, [&] { QCOMPARE(e.removeDocument(bruno.file), QString()); });
        QVERIFY(e.openDocument(bruno.file));
        QCOMPARE(e.renameDocument(bruno.file, "BRUNO DÍAZ"), QString());
        QVERIFY(bytes(bruno.file) == "(no está)");
        e.undo();
        QVERIFY(bytes(bruno.file) != "(no está)");
        QVERIFY(bytes("personajes/BRUNO DÍAZ.md") == "(no está)");

        // Lo escrito en una versión nueva no se pierde al deshacerla y rehacerla.
        QVERIFY(e.openDocument("texto.md"));
        QCOMPARE(e.createVersion("texto.md", "V.3.0", false), QString());
        const QString created = p.groupOf("texto.md").versions.last().file;
        auto view = e.findChild<PageView*>();
        view->writer()->textCursor().insertText("Más. ");
        QVERIFY(e.saveNow());
        const QByteArray written = bytes(created);
        QVERIFY(written.contains("Más."));
        e.undo(); // lo último fue escribir: primero el texto
        QVERIFY(e.saveNow());
        QVERIFY(QFileInfo::exists(p.documentPath(created)));
        QVERIFY(!bytes(created).contains("Más."));
        e.redo();
        QVERIFY(e.saveNow());
        QCOMPARE(bytes(created), written);

        // Un archivo que ocupó su lugar no se pisa.
        QVERIFY(e.openDocument("texto.md"));
        QCOMPARE(e.removeDocument(notes.file), QString());
        {
            QFile other(p.documentPath(notes.file));
            QVERIFY(other.open(QIODevice::WriteOnly));
            other.write("de otro programa");
        }
        e.undo();
        QCOMPARE(bytes(notes.file), QByteArray("de otro programa"));
        QVERIFY(QFile::remove(p.documentPath(notes.file)));

        // El proyecto: cada campo, el póster y las casillas, en el orden en que se cambiaron.
        e.showProjectPage();
        QTest::qWait(400);
        auto page = e.findChild<ProjectPage*>();
        QLineEdit *title = nullptr, *tagline = nullptr;
        for (auto line : page->findChildren<QLineEdit*>()) {
            (line->accessibleName() == "Título" ? title : line->accessibleName() == "Frase gancho" ? tagline : title) = line;
        }
        for (auto line : page->findChildren<QLineEdit*>()) {
            if (line->accessibleName() == "Título") {
                title = line;
            }
        }
        QVERIFY(title && tagline);
        title->setFocus();
        title->setCursorPosition(title->text().size());
        QTest::keyClicks(title, " bien");
        tagline->setFocus();
        QTest::keyClicks(tagline, "Una frase");
        emit title->editingFinished();
        emit tagline->editingFinished();
        QCOMPARE(p.title(), QStringLiteral("Deshacer bien"));
        QCOMPARE(p.tagline(), QStringLiteral("Una frase"));
        auto check = page->findChildren<QCheckBox*>().first();
        check->click();
        QVERIFY(!p.hiddenItems().isEmpty());
        e.undo();
        QVERIFY(p.hiddenItems().isEmpty());
        e.undo();
        QCOMPARE(p.tagline(), QString());
        QCOMPARE(p.title(), QStringLiteral("Deshacer bien"));
        e.undo();
        QCOMPARE(p.title(), QStringLiteral("Deshacer"));
        for (int i = 0; i < 3; ++i) {
            e.redo();
        }
        QCOMPARE(p.title(), QStringLiteral("Deshacer bien"));
        QCOMPARE(p.tagline(), QStringLiteral("Una frase"));
        QVERIFY(!p.hiddenItems().isEmpty());
        e.closeScreen();
    }

    /** De una pantalla a otra (El proyecto, Memoria) y de vuelta, el documento sigue donde se dejó. */
    void closingAScreenKeepsThePlace()
    {
        QTemporaryDir folder;
        QString error, text;
        auto p = ProjectFolder::create(folder.path(), "Lugar", Manuscript::Kind::Screenplay, &error);
        QVERIFY2(p.isValid(), qPrintable(error));
        for (int i = 0; i < 120; ++i) {
            text += QStringLiteral("INT. CASA %1 - DÍA\n\nAna entra y busca la llave número %1.\n\n").arg(i);
        }
        QVERIFY(p.writeDocument("texto.md", text, &error));
        QVERIFY(p.ensureMemoryEntry(ProjectFolder::kCharactersFolder, "ANA", &error));
        PageEditor e;
        e.resize(1400, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        QVERIFY(e.openDocument("texto.md"));
        auto view = e.findChild<PageView*>();
        auto cursor = view->writer()->textCursor();
        cursor.setPosition(view->writer()->document()->characterCount() * 2 / 3);
        view->writer()->setTextCursor(cursor);
        QTest::qWait(200);
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum() / 2);
        const int scroll = view->verticalScrollBar()->value();
        const int position = cursor.position();
        auto rail = e.findChild<SideRail*>();
        for (bool throughProject : { false, true }) {
            if (throughProject) {
                rail->button(SideRail::Project)->click();
                QTest::qWait(500);
            }
            rail->button(SideRail::Memory)->click();
            QTest::qWait(500);
            e.closeScreen();
            QTest::qWait(500);
            QCOMPARE(view->writer()->textCursor().position(), position);
            QCOMPARE(view->verticalScrollBar()->value(), scroll);
        }
    }

    /** Al abrir una hoja del corcho, los botones de ubicación y de documentos se van con un fundido y vuelven igual. */
    void roundButtonsFadeAwayWhileEditingASheet()
    {
        auto p = project();
        PageEditor e;
        e.resize(1400, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        e.showCork();
        auto cork = e.findChild<CorkPage*>();
        auto sheet = cork->addPage("texto.md", 0, QPointF(0, 0));
        GlassButton* center = nullptr;
        for (auto button : e.findChildren<QToolButton*>()) {
            if (button->toolTip().startsWith(QStringLiteral("Ir a donde están"))) {
                center = dynamic_cast<GlassButton*>(button);
            }
        }
        auto drawer = dynamic_cast<GlassButton*>(cork->findChild<QToolButton*>("botonCajon"));
        QVERIFY(center && drawer);
        QTRY_VERIFY(center->isVisible() && drawer->isVisible() && center->opacity() == 1 && drawer->opacity() == 1);
        cork->editDocument(sheet);
        // Recién pedido: siguen ahí, desvaneciéndose (no se van de golpe).
        const auto halfway = [&](GlassButton* _button) {
            return _button->isVisible() && _button->opacity() > 0.02 && _button->opacity() < 0.98;
        };
        QTest::qWait(60);
        QVERIFY2(halfway(center) && halfway(drawer), qPrintable(QStringLiteral("%1 %2").arg(center->opacity()).arg(drawer->opacity())));
        QTRY_VERIFY(!center->isVisible() && !drawer->isVisible());
        QVERIFY(cork->closeDocument());
        QTest::qWait(60);
        QVERIFY2(halfway(center) && halfway(drawer), qPrintable(QStringLiteral("%1 %2").arg(center->opacity()).arg(drawer->opacity())));
        QTRY_VERIFY(center->isVisible() && drawer->isVisible() && center->opacity() == 1 && drawer->opacity() == 1);
    }

    /** El logo de Aula es el mismo círculo de vidrio en todos lados: se lee y no trae cuadro detrás. */
    void theAulaLogoLooksTheSameEverywhere()
    {
        auto p = project();
        PageEditor e;
        e.resize(1400, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        auto logo = e.findChild<QToolButton*>("logoAula");
        QVERIFY(logo && logo->isVisible());
        const QRect place = logo->geometry();
        const auto check = [&](const QString& _where) {
            QVERIFY2(logo->isVisible() && logo->geometry() == place, qPrintable(_where));
            const qreal c = contrast(e, logo, { 12, 12, 12, 12 });
            QVERIFY2(c > 3, qPrintable(QStringLiteral("%1: contraste %2").arg(_where).arg(c)));
            // La esquina del botón es la mesa, no un cuadro (en promedio: la mesa tiene grano).
            const QImage frame = e.grab().toImage();
            const qreal ratio = e.devicePixelRatioF();
            const auto average = [&](const QPoint& _local) {
                qreal sum = 0;
                for (int y = 0; y < 5; ++y) {
                    for (int x = 0; x < 5; ++x) {
                        sum += frame.pixelColor((QPointF(logo->mapTo(&e, _local + QPoint(x, y))) * ratio).toPoint()).lightness();
                    }
                }
                return sum / 25;
            };
            const qreal inside = average({ 0, 0 }), outside = average({ -7, -3 });
            QVERIFY2(std::abs(inside - outside) < 26, qPrintable(QStringLiteral("%1: %2 y %3").arg(_where).arg(inside).arg(outside)));
        };
        QTest::qWait(300);
        for (bool hover : { false, true }) {
            QTest::mouseMove(&e, hover ? logo->mapTo(&e, logo->rect().center()) : QPoint(e.width() - 5, 5));
            QTest::qWait(150);
            check(hover ? "documento, con el ratón" : "documento");
        }
        {
            const auto before = Glass::settings();
            auto glass = before;
            glass.light = true;
            Glass::setSettings(glass);
            QTest::qWait(150);
            check("vidrio claro");
            Glass::setSettings(before);
        }
        QTest::mouseMove(&e, QPoint(e.width() - 5, 5));
        e.showCork();
        auto cork = e.findChild<CorkPage*>();
        auto sheet = cork->addPage("texto.md", 0, QPointF(0, 0));
        QTest::qWait(400);
        check("corcho");
        cork->editDocument(sheet);
        QTest::qWait(900);
        check("hoja abierta");
        QVERIFY(cork->closeDocument());
    }

    /** El corcho llega a la orilla izquierda, por debajo de la cápsula, y la cápsula no se mueve de lugar. */
    void theCorkGoesUnderTheRail()
    {
        auto p = project();
        PageEditor e;
        e.resize(1400, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        e.setDocumentsVisible(true);
        QTest::qWait(500);
        auto rail = e.findChild<SideRail*>();
        QVERIFY(rail && rail->isVisible());
        const QRect place = rail->geometry();
        e.showCork();
        QTest::qWait(500);
        auto cork = e.findChild<CorkPage*>();
        QVERIFY(cork->isVisible());
        QCOMPARE(cork->mapTo(&e, QPoint()).x(), 0);
        QCOMPARE(rail->geometry(), place);
        e.openDocument("texto.md");
        QTest::qWait(500);
        QVERIFY(!cork->isVisible());
        QCOMPARE(rail->geometry(), place);
    }

    /** Al abrir una hoja del corcho el panel izquierdo se cierra, y al cerrarla vuelve (el autor, 21-dic). */
    void openingASheetClosesThePanel()
    {
        auto p = project();
        PageEditor e;
        e.resize(1400, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        e.setDocumentsVisible(true);
        e.showCork();
        auto cork = e.findChild<CorkPage*>();
        auto sheet = cork->addPage("texto.md", 0, QPointF(0, 0));
        QVERIFY(sheet);
        cork->editDocument(sheet);
        QVERIFY(cork->documentView());
        QTRY_VERIFY(!e.documentsVisible());
        QVERIFY(cork->closeDocument());
        QTRY_VERIFY(e.documentsVisible());
        // Si estaba cerrado de antes, se queda cerrado.
        e.setDocumentsVisible(false);
        cork->editDocument(sheet);
        QVERIFY(cork->closeDocument());
        QTest::qWait(400);
        QVERIFY(!e.documentsVisible());
    }

    void sameDocumentOnTheLeftAndOnTheCork()
    {
        auto p = project();
        PageEditor e;
        e.resize(1400, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        add(left(e), " A LA IZQUIERDA");
        e.showCork();
        auto cork = e.findChild<CorkPage*>();
        QVERIFY(cork && cork->isVisible());
        auto sheet = cork->addPage("texto.md", 0, QPointF(0, 0));
        QVERIFY(sheet);
        cork->editDocument(sheet);
        QVERIFY(cork->documentView());
        auto writer = cork->documentView()->writer();
        // La hoja del corcho ya trae lo escrito a la izquierda (se guardó antes de abrirla).
        QVERIFY2(writer->document()->toPlainText().contains("A LA IZQUIERDA"), "la hoja no trae lo de la izquierda");
        QTextCursor c(writer->document());
        c.movePosition(QTextCursor::End);
        c.insertText(" EN EL CORCHO");
        QVERIFY(cork->closeDocument());
        QVERIFY(disk(p, "texto.md").contains("A LA IZQUIERDA"));
        QVERIFY(disk(p, "texto.md").contains("EN EL CORCHO"));
        // De vuelta al guion: se ve lo del corcho y se sigue escribiendo sin conflicto.
        e.openDocument("texto.md");
        QTRY_VERIFY(left(e)->document()->toPlainText().contains("EN EL CORCHO"));
        add(left(e), " Y DESPUES");
        QVERIFY(e.saveAll());
        const QString saved = disk(p, "texto.md");
        QVERIFY(saved.contains("A LA IZQUIERDA"));
        QVERIFY(saved.contains("EN EL CORCHO"));
        QVERIFY(saved.contains("Y DESPUES"));
        QVERIFY2(conflicts(p).isEmpty(), qPrintable(conflicts(p).join(", ")));
        // Al volver al corcho, la hoja clavada ya trae lo escrito a la izquierda (se quedaba con lo viejo).
        e.showCork();
        QTRY_VERIFY(sheet->documentImageWidth() > 0);
        QTest::qWait(300);
        const QImage pinned = sheet->documentImage();
        e.openDocument("texto.md");
        add(left(e), " Y ESTO TAMBIEN");
        e.showCork();
        QVERIFY(sheet->documentImage() != pinned);
        // Y al revés: con la hoja abierta en el corcho, ⌘Z va a la hoja, no al guion de la izquierda.
        e.showCork();
        cork->editDocument(sheet);
        writer = cork->documentView()->writer();
        c = QTextCursor(writer->document());
        c.movePosition(QTextCursor::End);
        writer->setTextCursor(c);
        QTest::keyClicks(cork->documentView()->viewport(), "BORRABLE");
        QVERIFY(writer->document()->toPlainText().contains("BORRABLE"));
        for (int i = 0; i < 5 && writer->document()->toPlainText().contains("BORRABLE"); ++i) {
            e.undo();
        }
        QVERIFY(!writer->document()->toPlainText().contains("BORRABLE"));
        QVERIFY(left(e)->document()->toPlainText().contains("Y DESPUES"));
        QVERIFY(cork->closeDocument());
        QVERIFY(!disk(p, "texto.md").contains("BORRABLE"));
        QVERIFY(conflicts(p).isEmpty());
    }

    void statisticsDoNotDependOnWhatIsOpen()
    {
        auto p = project();
        QString script;
        for (int i = 1; i <= 120; ++i) {
            script += QString("INT. CASA %1 - NOCHE\n\n%2\n\nROLÁN\n(bajito)\n%3\n\nVERO\nNo, Rolan.\n\n")
                          .arg(i % 7)
                          .arg(QString("Rolán mira a Vero y espera. ").repeated(1 + i % 9),
                               QString("Hay que irse ya. ").repeated(1 + i % 5));
        }
        p.writeDocument("texto.md", script);
        const auto shown = [](PageEditor& _e) {
            QStringList cells;
            for (auto table : _e.findChild<StatisticsPage*>()->findChildren<QTableWidget*>()) {
                for (int r = 0; r < table->rowCount(); ++r) {
                    for (int c = 0; c < table->columnCount(); ++c) {
                        cells << table->item(r, c)->text();
                    }
                }
            }
            return cells;
        };
        PageEditor e;
        e.resize(1200, 800);
        e.show();
        QVERIFY(e.open(p));
        QVERIFY(e.openDocument("texto.md"));
        e.showStatistics();
        const QStringList fromTheSheet = shown(e);
        QVERIFY(fromTheSheet.size() > 120 * 5);
        QVERIFY(e.openDocument("sinopsis.md"));
        e.showStatistics();
        QCOMPARE(shown(e), fromTheSheet);
    }

    /**
     * Armar Ajustes no abre ventanas (23-dic): una etiqueta mostrada antes de tener dónde ir le hacía a macOS abrir una por
     * renglón, y el arranque se detenía 224 ms.
     */
    void buildingSettingsOpensNoWindows()
    {
        struct Watch : QObject {
            QStringList opened;
            bool eventFilter(QObject* _watched, QEvent* _event) override
            {
                if (_event->type() == QEvent::Show && _watched->isWidgetType() && static_cast<QWidget*>(_watched)->isWindow()) {
                    opened << QString("%1 %2").arg(_watched->metaObject()->className(), _watched->objectName());
                }
                return false;
            }
        } watch;
        qApp->installEventFilter(&watch);
        SettingsDialog dialog("izquierda", {});
        dialog.addFolderLevels();
        qApp->removeEventFilter(&watch);
        QVERIFY2(watch.opened.isEmpty(), qPrintable(watch.opened.join(" / ")));
    }

    /** Ajustes armado por pasos (en su lugar primero, vestido después) se ve igual que hecho de una vez. */
    void settingsDressedLaterLookTheSame()
    {
        const auto look = [](bool _later) {
            QWidget home;
            home.setStyleSheet("QLabel { color: #808080; }"); // la pantalla de vidrio trae su propio estilo
            home.resize(1000, 700);
            QMenuBar menu;
            menu.addMenu("Archivo")->addAction("Abrir");
            SettingsDialog dialog("izquierda", {}, nullptr, _later);
            dialog.addShortcuts(&menu);
            dialog.addFolderLevels();
            dialog.setWindowFlags(Qt::Widget);
            dialog.setParent(&home);
            dialog.resize(home.size());
            dialog.dressUp();
            dialog.show();
            home.ensurePolished();
            return home.grab().toImage();
        };
        const QImage once = look(false), later = look(true);
        QVERIFY(once.width() >= 1000);
        QCOMPARE(later, once);
    }

    /** Ajustes › Carpetas: se ve hasta el nivel alcanzado; lo demás, silueta con candado, y no se vuelve a cerrar. */
    void folderLevelsUnlockAsProjectsGrow()
    {
        const QString before = QSettings().value("proyectos/ubicacion").toString();
        const QString home = m_root.filePath("niveles");
        QDir().mkpath(home);
        QString error;
        ProjectFolder p = ProjectFolder::create(home, "La que crece", Manuscript::Kind::Screenplay, &error);
        QVERIFY2(p.isValid(), qPrintable(error));
        // Unas 20 hojas de guion, sin repetirse: mil puntos y el documento, nivel 2.
        QString pages;
        for (int i = 0; pages.size() < 20 * 1130; ++i) {
            pages += QString("Camina%1 hacia%1 donde%1 mira%1 algo%1.\n\n").arg(i);
        }
        QVERIFY(p.writeText(pages));
        QSettings().setValue("proyectos/ubicacion", home);
        QSettings().setValue("proyectos/recientes", QStringList());
        QSettings().remove("proyectos/nivel-mas-alto");
        const int level = ProjectContents::read(p.path(), {}).level();
        QCOMPARE(level, 2);
        const auto locked = [](const QWidget& _w) {
            QList<int> all;
            for (int i = 0; i <= ProjectContents::kLevels; ++i) {
                if (_w.findChild<QWidget*>(QString("nivel-%1").arg(i))->property("bloqueado").toBool()) {
                    all.append(i);
                }
            }
            return all;
        };
        {
            LevelGallery gallery;
            QCOMPARE(locked(gallery).size(), 10); // al principio, solo la vacía
            QTRY_COMPARE(locked(gallery), (QList<int> { 3, 4, 5, 6, 7, 8, 9, 10 }));
            bool said = false;
            for (auto label : gallery.findChildren<QLabel*>()) {
                said = said || (label->text().contains("Nivel 2") && label->text().contains("para el nivel 3"));
            }
            QVERIFY(said);
            // La barra: de qué proyecto, cuánto lleva y, al posarse, de qué sale.
            QCOMPARE(gallery.findChild<QComboBox*>("proyectoNivel")->currentText(), QString("La que crece"));
            // La tabla de tiempos: solo los niveles que faltan, desde donde va hoy.
            const QStringList rows = gallery.findChild<QWidget*>("tiemposNivel")->property("renglones").toStringList();
            QCOMPARE(rows.size(), 1 + 8);
            QVERIFY(rows.first().endsWith("8 horas"));
            const auto now = ProjectContents::read(p.path(), {});
            QVERIFY2(rows.at(1).startsWith("Nivel 3, " + LevelGallery::timeFor(1440 - now.points.total(), 1)), qPrintable(rows.at(1)));
            QCOMPARE(LevelGallery::timeFor(1, 8), QString("1 día"));
            QCOMPARE(LevelGallery::timeFor(75 * 10, 1), QString("2 semanas"));
            QCOMPARE(LevelGallery::timeFor(75 * 130, 1), QString("6 meses"));
            QCOMPARE(LevelGallery::timeFor(75 * 260 * 8, 8), QString("1 año"));
            QCOMPARE(LevelGallery::timeFor(75 * 650, 1), QString("2.5 años"));
            auto bar = gallery.findChild<QWidget*>("progresoNivel");
            const double share = bar->property("avance").toDouble();
            QVERIFY2(share > 0.3 && share < 0.6, qPrintable(QString::number(share)));
            QVERIFY(bar->toolTip().contains("Guion"));
            QVERIFY(QFile::exists(QDir(p.path()).filePath(ProjectContents::kRecordFile)));
        }
        // Sin el proyecto, lo descubierto sigue a la vista.
        QSettings().setValue("proyectos/ubicacion", m_root.filePath("vacia"));
        LevelGallery again;
        QTest::qWait(200);
        QCOMPARE(locked(again).size(), 8);

        // AULA_CAPTURA_NIVELES=<png>: la sección como se ve en Ajustes (AULA_NIVEL, hasta cuál).
        if (const QString out = qEnvironmentVariable("AULA_CAPTURA_NIVELES"); !out.isEmpty()) {
            Preferences::noteFolderLevel(qEnvironmentVariableIntValue("AULA_NIVEL"));
            QSettings().setValue("proyectos/ubicacion", qEnvironmentVariable("AULA_PROYECTOS_DE", home));
            SettingsDialog dialog("izquierda", {});
            dialog.addFolderLevels();
            auto sections = dialog.findChild<QListWidget*>("secciones");
            sections->setCurrentRow(sections->count() - 1);
            dialog.resize(860, 2060);
            dialog.show();
            QTest::qWait(1500);
            QImage shot(dialog.size(), QImage::Format_ARGB32_Premultiplied);
            shot.fill(QColor(38, 40, 46)); // en la app, detrás va el vidrio
            dialog.render(&shot, QPoint(), QRegion(), QWidget::DrawChildren);
            QVERIFY(shot.save(out));
        }
        QSettings().setValue("proyectos/ubicacion", before);
        QSettings().remove("proyectos/nivel-mas-alto");
    }

    /**
     * ¿Aguanta un proyecto de nivel 10? (el autor, 21-dic.) Uno inventado: 130 versiones de un guion de 110
     * hojas, 160 textos de prosa, 1000 fichas y 900 papeles en el corcho. Abrirlo, escribir y guardar no
     * pueden tardar más que un respiro. AULA_NIVEL10_COMPARAR=<proyecto> mide también ese, en una copia.
     */
    void aLevelTenProjectStaysUsable()
    {
        const auto measure = [this](const QString& _path, const QString& _label) {
            QHash<QString, qint64> took;
            QElapsedTimer clock;
            const auto note = [&](const QString& _what) {
                took[_what] = clock.elapsed();
                qInfo().noquote() << _label << _what << took[_what] << "ms";
                clock.restart();
            };
            clock.start();
            const auto contents = ProjectContents::read(_path, {});
            note("contar para la carpeta");
            qInfo().noquote() << _label << "puntos" << contents.points.total() << "nivel" << contents.level();
            ProjectFolder p(_path);
            PageEditor e;
            e.resize(1400, 900);
            e.show();
            clock.restart();
            if (!e.open(p)) {
                return took;
            }
            QCoreApplication::processEvents();
            note("abrir");
            const QString main = p.mainDocument().file;
            e.openDocument(p.currentScreenplayFile());
            QCoreApplication::processEvents();
            note("abrir el guion");
            auto writer = left(e);
            qint64 worst = 0;
            for (int i = 0; i < 40; ++i) {
                QElapsedTimer key;
                key.start();
                add(writer, "a");
                QCoreApplication::processEvents();
                worst = std::max(worst, key.elapsed());
            }
            took["la peor tecla"] = worst;
            qInfo().noquote() << _label << "la peor tecla" << worst << "ms";
            clock.restart();
            e.saveAll();
            note("guardar");
            e.showStatistics();
            QCoreApplication::processEvents();
            note("estadísticas");
            e.showCork();
            QCoreApplication::processEvents();
            note("corcho");
            e.refreshMemory();
            QCoreApplication::processEvents();
            note("rehacer el panel");
            e.backupNow();
            note("copia de seguridad");
            return took;
        };

        const QString home = m_root.filePath("nivel10");
        QString error;
        ProjectFolder p = ProjectFolder::create(home, "El legendario", Kind::Screenplay, &error);
        QVERIFY2(p.isValid(), qPrintable(error));
        QString script;
        for (int scene = 0; script.size() < 110 * 1130; ++scene) {
            script += QString("INT. LUGAR %1 - NOCHE\n\nPERSONAJE %2 camina despacio hacia la ventana y mira la calle vacía.\n\n"
                              "PERSONAJE %2\n¿Quién anda ahí a estas horas de la noche?\n\nPERSONAJE %3\nNadie. Duérmete ya.\n\n")
                          .arg(scene % 90).arg(scene % 60).arg(scene % 47);
        }
        const QString prose = QString("Un párrafo de tratamiento que cuenta lo que pasa y no se detiene demasiado.\n\n").repeated(380);
        auto documents = p.documents();
        for (int i = 0; i < 130; ++i) {
            const QString file = QString("texto V.%1.md").arg(i + 2);
            QString fresh; // cada versión, reescrita entera
            for (int k = 0; fresh.size() < script.size(); ++k) {
                fresh += QString("INT. LUGAR %1 - NOCHE\n\nCamina%2x%3 despacio%2y%3 hacia%2z%3 la ventana%2x%3 y mira%2w%3.\n\n"
                                 "PERSONAJE %4\n¿Quién%2x%3 anda%2y%3 ahí%2z%3 a estas%2w%3 horas%2v%3?\n\n").arg(k % 90).arg(i).arg(k).arg(k % 60);
            }
            put(p, file, fresh);
            documents.append({ file, Kind::Screenplay, documents.last().title, QString("V.%1").arg(i + 2) });
            documents.last().title = p.mainDocument().title;
        }
        for (int i = 0; i < 160; ++i) {
            const QString file = QString("tratamiento %1.md").arg(i);
            QString fresh;
            for (int k = 0; fresh.size() < prose.size(); ++k) {
                fresh += QString("Un párrafo%1 de tratamiento%2 que cuenta%1 lo que%2 pasa%1 y no%2 se detiene demasiado%1.\n\n").arg(i).arg(k);
            }
            put(p, file, fresh);
            documents.append({ file, Kind::Novel, "Tratamiento", QString("V.%1").arg(i + 1) });
        }
        QVERIFY2(p.setDocuments(documents, &error), qPrintable(error));
        for (const QString folder : { QStringLiteral("personajes"), QStringLiteral("locaciones") }) {
            QDir(p.path()).mkpath(folder);
            for (int i = 0; i < 500; ++i) {
                put(p, QString("%1/%2 %3.md").arg(folder, folder == "personajes" ? "PERSONAJE" : "LUGAR").arg(i),
                    "---\nrol: secundario\n---\n\n## Descripción\n\nAlgo que contar de esta ficha.\n");
            }
        }
        QDir(p.path()).mkpath(".aula");
        QJsonArray items;
        for (int i = 0; i < 900; ++i) {
            items.append(QJsonObject { { "id", QString("n%1").arg(i) }, { "tipo", "postit" }, { "x", (i % 30) * 230 },
                                       { "y", (i / 30) * 230 }, { "ancho", 200 }, { "alto", 200 }, { "texto", "Una idea suelta" },
                                       { "color", "#f9c6d3" }, { "chincheta", "#c23b2e" } });
        }
        put(p, ".aula/corcho.json", QString::fromUtf8(QJsonDocument(QJsonObject { { "elementos", items } }).toJson()));
        const auto contents = ProjectContents::read(p.path(), {});
        qInfo() << contents.points.breakdown();
        QCOMPARE(contents.level(), 10);
        if (const QString real = qEnvironmentVariable("AULA_NIVEL10_COMPARAR"); !real.isEmpty()) {
            const QString copy = m_root.filePath("comparar");
            QCOMPARE(QProcess::execute("/usr/bin/ditto", { real, copy }), 0);
            measure(copy, "comparado:");
        }
        const auto took = measure(p.path(), "nivel 10:");
        QVERIFY(took.contains("guardar"));
        QVERIFY(took.value("abrir") < 4000);
        QVERIFY(took.value("la peor tecla") < 200);
        QVERIFY(took.value("guardar") < 1000);
    }

    /** Todo a la escala de los objetos de verdad (el autor), en centímetros. */
    void foldersKeepTheirRealSize()
    {
        const QRectF folder = FolderArt::outline(FolderArt::Body::Folder).boundingRect();
        const QRectF binder = FolderArt::outline(FolderArt::Body::Binder).boundingRect();
        QVERIFY(std::abs(folder.width() - 24.1) < 0.2 && std::abs(folder.height() - 30.8) < 0.3);
        QVERIFY(std::abs(binder.height() - 29.2) < 0.1);
        // La tapa, 26,7; lo demás es el lomo, visto de canto.
        const QRectF book = FolderArt::outline(FolderArt::Body::Book).boundingRect();
        QVERIFY(std::abs(book.height() - 30.2) < 0.1);
        QVERIFY2(book.width() > 24.6 && book.width() < 26.3, qPrintable(QString::number(book.width())));
        QVERIFY2(binder.width() > 26.7 && binder.width() < 28.2, qPrintable(QString::number(binder.width())));
    }
};

QTEST_MAIN(TestEditor)
#include "test_editor.moc"
