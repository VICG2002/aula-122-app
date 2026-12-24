#include <QPdfWriter>
#include <QPointingDevice>
#include <QWindow>
#include <qpa/qwindowsysteminterface.h>
#include <thread>
#include <QAction>
#include "app/project_flight.h"
#include "storage/cloud.h"
#include "film.h"

#include "app/main_window.h"
#include "app/hitches.h"
#include "app/preferences.h"
#include "app/settings_dialog.h"
#include "editor/cork_items.h"
#include "editor/cork_page.h"
#include "editor/page_editor.h"
#include "editor/page_view.h"
#include "editor/side_menus.h"
#include "editor/statistics_page.h"
#include "projects/cutting_mat.h"
#include "projects/folder_art.h"
#include "projects/project_folder_item.h"
#include "board/board_view.h"
#include "projects/projects_view.h"
#include "projects/mat_paper.h"
#include "projects/quote_note.h"
#include "storage/cork_board.h"
#include "storage/project_folder.h"
#include "theme/widgets.h"
#include "theme/app_style.h"
#include "theme/desk.h"
#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/menus.h"
#include "theme/memory.h"
#include "theme/motion.h"
#include "theme/parallel.h"
#include "theme/theme.h"

#include <QComboBox>
#include <QCryptographicHash>
#include <QGraphicsView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>

/**
 * La app entera, usada como la usa el autor, filmada cuadro por cuadro: ninguna animación pasa de
 * 16,7 ms de trabajo por cuadro, nada destella y nada cambia de golpe.
 *
 *   AULA_FILMAR=<carpeta>          guarda una tira con los cuadros de cada toma
 *   AULA_PROYECTO=<carpeta>        usa una copia de ese proyecto (el original no se toca)
 *   QT_SCALE_FACTOR=2              como en una pantalla Retina
 */
class TestFluidity : public QObject
{
    Q_OBJECT

    QTemporaryDir m_root;
    MainWindow* m_window = nullptr;
    PageEditor* m_editor = nullptr;
    QString m_path;
    QStringList m_wrong;
    qreal m_blink = 0.003; //!< parte de la ventana que puede ir y volver
    qreal m_worst = 34; //!< ms que se le permiten al cuadro más caro de la toma

    static void settle(int _ms = 700) { QTest::qWait(_ms); }

    /** Filma _act dos veces: una para medir y otra para ver. _undo la deja como estaba. */
    void shoot(const QString& _name, const std::function<void()>& _act, const std::function<void()>& _undo,
               qreal _maxJump = 0.25, int _ms = 800)
    {
        auto& film = Film::instance();
        film.start(m_window, false);
        _act();
        QTest::qWait(_ms);
        const auto times = film.stop();
        _undo();
        settle();
        film.start(m_window, true);
        _act();
        QTest::qWait(_ms);
        const auto pictures = film.stop();
        judge(Film::judge(_name, times, pictures), _maxJump);
    }
    void judge(const Film::Result& _r, qreal _maxJump)
    {
        QStringList works;
        qInfo().noquote() << QStringLiteral("%1 %2 cuadros · trabajo mediana %3, p95 %4, peor %5 ms · tarde %6 (a 120: %11) · destello %7 % (%8) · salto %9 % (%10)")
                                 .arg(_r.name, -34).arg(_r.shots.size(), 3).arg(_r.median, 0, 'f', 1).arg(_r.p95, 0, 'f', 1)
                                 .arg(_r.worst, 0, 'f', 1).arg(_r.late).arg(_r.blink * 100, 0, 'f', 1).arg(_r.blinkAt)
                                 .arg(_r.jump * 100, 0, 'f', 1).arg(_r.jumpAt).arg(_r.late120);
        if (const QString folder = qEnvironmentVariable("AULA_FILMAR"); !folder.isEmpty()) {
            Film::save(_r, folder);
        }
        if (_r.late > 2) {
            m_wrong << QStringLiteral("%1: %2 cuadros tarde").arg(_r.name).arg(_r.late);
        }
        // Los dos primeros cuadros retratan y acomodan antes de que algo se mueva: un poco más de tiempo ahí
        // no se ve. Ya en movimiento, ninguno pasa de dos cuadros de pantalla.
        if (_r.worst > std::max(m_worst, 60.0)) {
            m_wrong << QStringLiteral("%1: un cuadro de %2 ms").arg(_r.name).arg(_r.worst, 0, 'f', 0);
        }
        if (_r.moving > m_worst) {
            m_wrong << QStringLiteral("%1: un cuadro de %2 ms ya en movimiento").arg(_r.name).arg(_r.moving, 0, 'f', 0);
        }
        if (_r.blink > m_blink) {
            m_wrong << QStringLiteral("%1: destello en %2 % de la ventana").arg(_r.name).arg(_r.blink * 100, 0, 'f', 1);
        }
        if (_r.jump > _maxJump) {
            m_wrong << QStringLiteral("%1: %2 % cambia de golpe").arg(_r.name).arg(_r.jump * 100, 0, 'f', 1);
        }
    }

    /** Con AULA_FILMAR, la ventana (y el menú abierto encima) como imagen. */
    void keep(const QString& _name, QWidget* _popup = nullptr)
    {
        const QString folder = qEnvironmentVariable("AULA_FILMAR");
        if (folder.isEmpty()) {
            return;
        }
        QPixmap look = m_window->grab();
        if (_popup) {
            QPainter p(&look);
            p.drawPixmap(m_window->mapFromGlobal(_popup->mapToGlobal(QPoint())), _popup->grab());
        }
        look.save(folder + '/' + _name + ".png");
    }

    static void copyFolder(const QString& _from, const QString& _to)
    {
        QDir().mkpath(_to);
        for (const auto& f : QDir(_from).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot)) {
            if (f.isDir()) {
                copyFolder(f.filePath(), _to + '/' + f.fileName());
            } else {
                QFile::copy(f.filePath(), _to + '/' + f.fileName());
            }
        }
    }
    QString makeProject(const QString& _title, int _scenes, bool _cork)
    {
        QString error;
        auto p = ProjectFolder::create(m_root.filePath("proyectos"), _title, Manuscript::Kind::Screenplay, &error);
        if (!p.isValid()) {
            qFatal("%s", qPrintable(error));
        }
        QString text;
        for (int i = 0; i < _scenes; ++i) {
            text += QStringLiteral("INT. CASA %1 - DÍA\n\nAna entra, deja las bolsas sobre la mesa y busca la llave %1.\n\n"
                                   "ANA\n¿Dónde la dejaste? Llevo una hora buscándola.\n\nROLÁN\nEn el cajón.\n\n").arg(i);
        }
        p.writeDocument("texto.md", text, &error);
        const QString path = p.path();
        p.addDocument(Manuscript::Kind::Novel, "Sinopsis", QString("Una sinopsis con sus párrafos.\n\n").repeated(20));
        for (const QString name : { "ANA", "ROLÁN", "PIRRO" }) {
            p.ensureMemoryEntry(ProjectFolder::kCharactersFolder, name, &error);
        }
        // Con póster y foto de locación, de líneas finas: si se estiran o se recorren, se nota.
        p.ensureMemoryEntry(ProjectFolder::kLocationsFolder, "CASA", &error);
        const QString place = p.memoryEntries(ProjectFolder::kLocationsFolder).value(0).file;
        for (const QSize& size : { QSize(1141, 1730), QSize(1600, 1000) }) {
            QImage picture(size, QImage::Format_RGB32);
            picture.fill(QColor(196, 120, 70));
            QPainter draw(&picture);
            for (int i = 0; i < size.height(); i += 60) {
                draw.fillRect(0, i, size.width(), 22, QColor(30, 50, 90));
                draw.fillRect(i, 0, 14, size.height(), QColor(235, 225, 190));
            }
            draw.end();
            const QString file = m_root.filePath("imagen-de-prueba.jpg");
            picture.save(file, "JPG", 92);
            size.width() < size.height() ? p.setCoverImage(file, &error) : p.setMemoryPhoto(place, file, &error);
        }
        if (!_cork) {
            return path;
        }
        
        QDir().mkpath(path + "/corcho");
        QImage photo(1600, 1200, QImage::Format_RGB32);
        QPainter paint(&photo);
        QLinearGradient sky(0, 0, 0, 1200);
        sky.setColorAt(0, QColor(60, 110, 170));
        sky.setColorAt(1, QColor(210, 160, 110));
        paint.fillRect(photo.rect(), sky);
        paint.end();
        QJsonArray items;
        for (int i = 0; i < 30; ++i) {
            const bool picture = i % 5 == 4;
            const QString file = QStringLiteral("corcho/foto-%1.jpg").arg(i);
            if (picture) {
                photo.save(path + '/' + file);
            }
            QJsonObject item { { "id", QString::number(i) }, { "tipo", picture ? "foto" : "postit" }, { "x", (i % 6) * 260 },
                               { "y", (i / 6) * 260 }, { "ancho", picture ? 320 : 200 }, { "alto", picture ? 240 : 200 } };
            item[picture ? "archivo" : "texto"] = picture ? file : QStringLiteral("Una idea para la escena %1").arg(i);
            items.append(item);
        }
        QDir().mkpath(path + "/.aula");
        QFile board(path + "/.aula/corcho.json");
        if (!board.open(QIODevice::WriteOnly)) {
            qFatal("no se pudo escribir el corcho de prueba");
        }
        board.write(QJsonDocument(QJsonObject { { "version", 1 }, { "elementos", items }, { "hilos", QJsonArray() } }).toJson());
        return path;
    }

    QToolButton* rail(SideRail::Item _item) const { return m_editor->findChild<SideRail*>()->button(_item); }
    void openProject()
    {
        if (!m_editor->hasProject()) {
            QVERIFY(m_window->openProject(m_path));
            settle(1300); // el corcho se empieza a preparar a los 900 ms, y con una tarjeta abierta espera
        }
        m_editor->setDocumentsVisible(true);
        settle(600);
    }

    /** Con el corcho a la vista desde cero: si otra prueba lo dejó abierto, picarle lo cerraba (23-dic). */
    void openCork()
    {
        auto cork = m_editor->findChild<CorkPage*>();
        if (cork->isVisible()) {
            rail(SideRail::Cork)->click();
            settle(900);
        }
        rail(SideRail::Cork)->click();
    }

private slots:
    void initTestCase()
    {
        if (!qEnvironmentVariableIsSet("AULA_QUIETO_MS")) {
            qputenv("AULA_QUIETO_MS", "5000"); // la memoria se suelta muchas veces durante las pruebas: nada debe notarse
        }
        QStandardPaths::setTestModeEnabled(true);
        QSettings().clear();
        QSettings().setValue("proyectos/ubicacion", m_root.filePath("proyectos"));
        QSettings().setValue("revision/ortografia", false);
        Preferences::setBackupsFolder(m_root.filePath("copias"));
        qputenv("AULA_ESTADO", m_root.filePath("estado.json").toUtf8());
        QDir().mkpath(m_root.filePath("proyectos"));
        const QString real = qEnvironmentVariable("AULA_PROYECTO");
        m_path = m_root.filePath("proyectos/Uno");
        if (real.isEmpty()) {
            m_path = makeProject("Los perdidos", 120, true);
        } else {
            copyFolder(real, m_path);
        }
        makeProject("La casa de enfrente", 30, false);
        makeProject("Ensayo general", 10, false);
        // Un aviso que espera respuesta detendría la prueba sin decir por qué.
        auto watch = new QTimer(this);
        connect(watch, &QTimer::timeout, this, [this] {
            if (auto box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                m_wrong << "aviso inesperado: " + box->text();
                box->close();
            }
        });
        watch->start(300);
        QElapsedTimer clock;
        clock.start();
        CuttingMat::warmUp(); // como main()
        m_window = new MainWindow;
        const qint64 built = clock.elapsed();
        m_window->resize(1440, 900);
        m_window->setAttribute(Qt::WA_ShowWithoutActivating); // en la Mac de verdad, sin quitarle el foco a nadie
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window));
        const qint64 first = clock.elapsed();
        while (m_window->findChild<ProjectsView*>()->settling() && clock.elapsed() < 20000) {
            QTest::qWait(4);
        }
        qInfo() << "arranque: ventana armada" << built << "ms, primer cuadro" << first << "ms, todo listo" << clock.elapsed() << "ms";
        m_editor = m_window->findChild<PageEditor*>();
        settle(2500); // tapete y carpetas, listos
    }
    void cleanupTestCase() { delete m_window; }
    void init()
    {
        m_wrong.clear();
        m_worst = 34;
        m_blink = 0.003;
    }
    void cleanup()
    {
        if (!m_wrong.isEmpty()) {
            QFAIL(qPrintable("\n  " + m_wrong.join("\n  ")));
        }
    }

    /** Que el medidor sirva: un cuadrito que se ve un solo cuadro tiene que notarse. */
    void theMeterSeesABlink()
    {
        openProject();
        auto& film = Film::instance();
        film.start(m_window, true);
        QWidget square(m_window);
        square.setStyleSheet("background: #ff00ff;");
        square.setGeometry(500, 300, 160, 160);
        QTimer::singleShot(100, &square, [&square] { square.show(); });
        QTimer::singleShot(130, &square, [&square] { square.hide(); });
        QTest::qWait(400);
        const auto seen = Film::judge("medidor", {}, film.stop());
        qInfo() << "destello forzado" << seen.blink * 100 << "%";
        QVERIFY(seen.blink > 0.003);
    }

    /**
     * Un tamaño de widget, el mismo en cualquier ventana, y otros dos a elegir en Ajustes: todo cambia
     * parejo, con las letras (el autor, 22-dic). Y todos con la misma orilla: cada barra es una cápsula.
     */
    void widgetsGrowEvenly()
    {
        openProject();
        m_editor->showCork();
        settle(900);
        auto cork = m_window->findChild<CorkPage*>();
        const int usual = Widgets::barHeight();
        for (const QSize size : { QSize(760, 660), QSize(1680, 1000) }) {
            m_window->resize(size);
            settle(400);
            QCOMPARE(Widgets::barHeight(), usual);
        }
        QHash<int, QList<qreal>> measures;
        for (const int index : { 1, 0, 2 }) { // mediano, chico, grande: el orden del desplegable es chico, mediano, grande
            m_window->showSettings();
            settle(600);
            auto sizes = m_window->findChild<QComboBox*>("tamanoWidgets");
            QVERIFY(sizes);
            sizes->setCurrentIndex(index);
            emit sizes->activated(index);
            settle(300);
            keep(QStringLiteral("ajustes-tamano-%1").arg(index));
            m_window->closeSettings();
            settle(600);
            QStringList seen;
            for (auto bar : m_window->findChildren<QFrame*>()) {
                if (bar->objectName().startsWith("widgetFlotante")) {
                    QCOMPARE(bar->height(), Widgets::barHeight());
                    QCOMPARE(GlassSkin::of(bar)->radius(), Widgets::barRadius());
                    seen << bar->objectName();
                }
            }
            QVERIFY(seen.size() >= 4);
            auto rail = m_window->findChild<SideRail*>();
            QCOMPARE(rail->width(), SideRail::widthNow());
            QCOMPARE(GlassSkin::of(rail)->radius(), rail->width() / 2.0);
            for (auto any : m_window->findChildren<QToolButton*>()) {
                if (auto button = dynamic_cast<GlassButton*>(any)) {
                    QCOMPARE(GlassSkin::of(button)->radius(), button->width() / 2.0);
                }
            }
            cork->addNote(CorkBoard::Kind::PostIt);
            settle(400);
            keep(QStringLiteral("barras-corcho-%1").arg(index));
            cork->undo();
            this->rail(SideRail::Documents)->click();
            settle(700);
            auto card = m_editor->findChild<DocumentsCard*>();
            QVERIFY(card->isOpen());
            keep(QStringLiteral("documentos-%1").arg(index));
            auto row = card->findChild<QWidget*>("renglonDocumento");
            QVERIFY(row);
            measures[index] = { qreal(Widgets::barHeight()), qreal(rail->width()), qreal(card->finalRect().width()),
                                qreal(row->height()), qreal(Widgets::font(Theme::FontRole::Body1).pixelSize()) };
            this->rail(SideRail::Documents)->click();
            settle(500);
        }
        // Cada medida, y la letra, con el mismo factor (a un píxel de redondeo por lado).
        for (int i = 0; i < measures[1].size(); ++i) {
            for (const auto& [index, factor] : { std::pair(0, 0.84), std::pair(2, 1.2) }) {
                const qreal wanted = measures[1].at(i) * factor;
                QVERIFY2(std::abs(measures[index].at(i) - wanted) <= 1.5,
                         qPrintable(QStringLiteral("medida %1 en %2: %3, no %4").arg(i).arg(index).arg(measures[index].at(i)).arg(wanted)));
            }
        }
        Widgets::setStep(Widgets::Step::Medium);
        settle(300);
        m_window->resize(1440, 900);
        settle();
    }

    /** ⌘Z en Ajustes, en la tuerca y en la pantalla de proyectos (el autor, 22-dic). */
    void undoInSettingsAndProjects()
    {
        openProject();
        const auto key = [this](bool _back) {
            for (auto action : m_window->findChildren<QAction*>()) {
                if (action->text() == (_back ? "Deshacer" : "Rehacer")) {
                    QVERIFY(action->isEnabled());
                    action->trigger();
                }
            }
            settle(500);
        };
        m_window->showSettings();
        settle(700);
        auto sizes = m_window->findChild<QComboBox*>("tamanoWidgets");
        sizes->setCurrentIndex(2);
        emit sizes->activated(2);
        QCOMPARE(Widgets::step(), Widgets::Step::Large);
        const auto glass = Glass::settings();
        auto other = glass;
        other.tone = glass.tone == "azul" ? "verde" : "azul";
        Glass::setSettings(other);
        key(true);
        QCOMPARE(Glass::settings().tone, glass.tone);
        QCOMPARE(Widgets::step(), Widgets::Step::Large);
        key(true);
        QCOMPARE(Widgets::step(), Widgets::Step::Medium);
        m_window->closeSettings(); // cerrar y volver a abrir no borra el historial
        settle(700);
        m_window->showSettings();
        settle(700);
        key(false);
        QCOMPARE(Widgets::step(), Widgets::Step::Large);
        key(true);
        QCOMPARE(Widgets::step(), Widgets::Step::Medium);
        m_window->closeSettings();
        settle(700);

        m_window->showProjects();
        settle(1400);
        ProjectFolderItem* folder = nullptr;
        for (auto item : m_window->findChild<ProjectsView*>()->findChild<QGraphicsView*>()->scene()->items()) {
            if (auto found = dynamic_cast<ProjectFolderItem*>(item)) {
                folder = found;
            }
        }
        QVERIFY(folder);
        const QPointF before = folder->pos();
        emit folder->pressed(false);
        folder->setPos(before + QPointF(6, 4));
        emit folder->dropped();
        const QPointF after = folder->pos();
        QVERIFY(after != before);
        key(true);
        QCOMPARE(folder->pos(), before);
        key(false);
        QCOMPARE(folder->pos(), after);
        key(true);
    }

    /** Documentos mide lo de siempre y Versiones un 20 % menos (el autor, 22-dic). */
    void theVersionsMenuIsNarrower()
    {
        openProject();
        m_editor->openDocument("texto.md");
        settle();
        rail(SideRail::Documents)->click();
        settle(900);
        auto card = m_editor->findChild<DocumentsCard*>();
        QVERIFY(card && card->isOpen());
        QCOMPARE(card->width(), 352);
        for (auto row : card->findChildren<QWidget*>("renglonDocumento")) {
            QVERIFY(row->height() <= 66);
        }
        keep("menu-documentos");
        card->showVersions("texto.md");
        settle(900);
        QCOMPARE(card->width(), 282);
        for (auto row : card->findChildren<QWidget*>("renglonVersion")) {
            QVERIFY(row->height() <= 50);
        }
        keep("menu-versiones");
        card->findChild<QPushButton*>("contorno")->click();
        settle(900);
        QCOMPARE(card->width(), 352);
        keep("menu-nueva-version");
        card->dismiss();
        settle(700);
    }

    /**
     * Lo que tarda el corcho en verse completo la primera vez (el autor, 22-dic). Con AULA_PROYECTO_FIJO=<copia> el
     * proyecto no cambia de carpeta y la segunda corrida ya encuentra la caché, como en la app de verdad.
     */
    void theCorkArrivesComplete()
    {
        const QString fixed = qEnvironmentVariable("AULA_PROYECTO_FIJO");
        const int wait = qEnvironmentVariableIntValue("AULA_ESPERA");
        if (const auto view = qEnvironmentVariable("AULA_VISTA").split(','); view.size() == 3) { // x,y,zoom: cómo se dejó
            const QString path = ProjectFolder(fixed.isEmpty() ? m_path : fixed).path();
            QSettings().setValue("corcho/vista/" + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Md5).toHex()),
                                 QVariantList { view[0].toDouble(), view[1].toDouble(), view[2].toDouble() });
        }
        QVERIFY(m_window->openProject(fixed.isEmpty() ? m_path : fixed));
        QTest::qWait(wait > 0 ? wait : 1200);
        auto cork = m_window->findChild<CorkPage*>();
        QElapsedTimer clock;
        clock.start();
        rail(SideRail::Cork)->click();
        // Mientras baja se ve una foto fija: lo que le falte en este momento, falta toda la bajada (medio segundo).
        QStringList blurry;
        const qint64 leaves = clock.elapsed();
        {
            const QRectF view = cork->view()->mapToScene(cork->view()->viewport()->rect()).boundingRect();
            for (auto item : cork->view()->scene()->items(view)) {
                auto note = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr;
                if (note && !note->isSharp(cork->view()->zoom() * m_window->devicePixelRatioF())) {
                    qInfo().noquote() << "  no está nítido:" << note->item().file.right(20) << note->state() << cork->view()->zoom() * m_window->devicePixelRatioF();
                    blurry << QString::number(int(note->kind())) + (note->sketched() ? "b" : note->showsSomething() ? "~" : " EN BLANCO");
                }
            }
        }
        qInfo().noquote() << "empieza a bajar a los" << leaves << "ms; le falta:" << (blurry.isEmpty() ? QString("nada") : blurry.join(' '));
        QList<QPair<qint64, QImage>> seen;
        while (clock.elapsed() < 4000) {
            QTest::qWait(clock.elapsed() < 1200 ? 15 : 200);
            QImage look(cork->size() / 4, QImage::Format_RGB32);
            const qint64 at = clock.elapsed();
            look = cork->grab().toImage().scaled(cork->size() / 4, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
            seen.append({ at, look });
        }
        const QImage last = seen.last().second;
        const auto differs = [&](const QImage& _a) {
            int wrong = 0;
            for (int y = 0; y < last.height(); ++y) {
                for (int x = 0; x < last.width(); ++x) {
                    const QRgb a = _a.pixel(x, y), b = last.pixel(x, y);
                    wrong += std::abs(qGray(a) - qGray(b)) > 24;
                }
            }
            return 100.0 * wrong / (last.width() * last.height());
        };
        qint64 complete = 0;
        for (const auto& [at, look] : seen) {
            if (differs(look) > 0.4) {
                complete = at;
            }
        }
        // Papel por papel: cuándo quedó como se queda (los de la vista).
        QHash<int, QPair<qint64, int>> byKind;
        for (auto item : cork->view()->scene()->items()) {
            auto note = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr;
            const QRect full = note ? cork->view()->mapFromScene(note->sceneBoundingRect()).boundingRect() : QRect();
            const QRect place = QRect(full.topLeft() / 4, full.size() / 4) & last.rect();
            if (!note || place.width() < 6 || place.height() < 6) {
                continue;
            }
            qint64 ready = 0;
            for (const auto& [at, look] : seen) {
                int wrong = 0;
                for (int y = place.top(); y <= place.bottom(); ++y) {
                    for (int x = place.left(); x <= place.right(); ++x) {
                        wrong += std::abs(qGray(look.pixel(x, y)) - qGray(last.pixel(x, y))) > 14;
                    }
                }
                if (wrong > place.width() * place.height() / 100) {
                    ready = at;
                }
            }
            auto& kind = byKind[int(note->kind())];
            kind.first = qMax(kind.first, ready);
            ++kind.second;
        }
        for (auto it = byKind.cbegin(); it != byKind.cend(); ++it) {
            qInfo().noquote() << QStringLiteral("  tipo %1 (%2 a la vista): el último, a los %3 ms").arg(it.key()).arg(it->second).arg(it->first);
        }
        qInfo() << "corcho completo a los" << complete << "ms (primer cuadro a los" << seen.first().first << "ms, le faltaba"
                << differs(seen.first().second) << "%)";
        QVERIFY(complete < 4000);
        m_editor->openDocument("texto.md");
        settle();
    }

    /** El menú Widget apaga y prende cada icono al momento, y se recuerda. */
    void theWidgetMenuHidesIcons()
    {
        openProject();
        m_editor->showCork();
        settle(900);
        QAction* photo = nullptr;
        QMenu* menu = nullptr;
        for (auto top : m_window->menuBar()->actions()) {
            if (top->text() == "Widget") {
                menu = top->menu();
            }
        }
        QVERIFY(menu);
        QList<QAction*> all;
        for (auto sub : menu->actions()) {
            if (sub->menu()) {
                all += sub->menu()->actions();
            }
        }
        for (auto action : std::as_const(all)) {
            if (action->data().toString() == "corcho/foto") {
                photo = action;
            }
        }
        QVERIFY(photo && photo->isChecked());
        auto button = m_window->findChild<QToolButton*>("botonFoto");
        QVERIFY(button->isVisible());
        photo->trigger();
        QVERIFY(!button->isVisible());
        QVERIFY(QSettings().value("widget/ocultos").toStringList().contains("corcho/foto"));
        // Sin nada prendido, la app sigue: ni una cápsula vacía ni un tropiezo, en ninguna barra.
        for (auto action : std::as_const(all)) {
            if (action->isChecked()) {
                action->trigger();
            }
        }
        auto cork = m_window->findChild<CorkPage*>();
        QCOMPARE(GlassSkin::of(cork->findChild<QFrame*>("widgetFlotante"))->opacity(), 0.0);
        cork->addNote(CorkBoard::Kind::PostIt);
        settle(400);
        cork->undo();
        m_editor->openDocument("texto.md");
        settle();
        keep("sin-iconos");
        Widgets::showAll();
        settle(300);
        QVERIFY(photo->isChecked() && !button->isHidden());
        QVERIFY(QSettings().value("widget/ocultos").toStringList().isEmpty());
        for (auto b : m_window->findChildren<QToolButton*>()) {
            QVERIFY2(!b->toolTip().contains("⌫"), "el bote ya no va en la barra");
        }
    }

    /** Clics de verdad en la tarjeta de la mesa: cada color, cada mesa y «Todos los ajustes». */
    void deskCardAnswersRealClicks()
    {
        openProject();
        auto gear = m_editor->findChild<QToolButton*>("tuerca");
        QTest::mouseClick(gear, Qt::LeftButton);
        settle();
        auto card = m_editor->findChild<DeskCard*>();
        QVERIFY(card && card->isOpen());
        auto kinds = static_cast<SwatchRow*>(card->findChild<QWidget*>("mesas"));
        auto vinyl = static_cast<SwatchRow*>(card->findChild<QWidget*>("coloresVinil"));
        const auto pick = [](SwatchRow* _row, int _i) { QTest::mouseClick(_row, Qt::LeftButton, {}, _row->center(_i)); };
        auto all = card->findChild<QWidget*>("todosLosAjustes");
        // De una mesa a otra; con el vinil salen sus colores, y la tarjeta crece para que quepan.
        for (int i : { 1, 2, 3, 0 }) {
            pick(kinds, i);
            settle();
            QCOMPARE(Desk::instance()->kind(), kinds->key(i));
            QCOMPARE(vinyl->isVisible(), i == 0);
            QVERIFY(card->rect().contains(QRect(all->mapTo(card, QPoint()), all->size())));
            QVERIFY(all->height() >= all->minimumSizeHint().height());
        }
        for (int i = 0; i < vinyl->count() - 1; ++i) { // el último abre el selector
            pick(vinyl, i);
            settle(350);
            QCOMPARE(Desk::instance()->vinyl(), QColor(vinyl->key(i)));
            QCOMPARE(vinyl->current().toLower(), vinyl->key(i).toLower());
        }
        pick(vinyl, 0);
        settle(900);
        shoot("cambiar color del vinil", [&] { pick(vinyl, 3); }, [&] { pick(vinyl, 0); }, 0.6);
        keep("mesa-de-color");
        QTest::mouseClick(all, Qt::LeftButton);
        settle(900);
        QVERIFY(!card->isVisible());
        auto settings = m_window->findChild<SettingsDialog*>();
        QVERIFY(settings && settings->isVisible());
        keep("todos-los-ajustes");
        // Y lo que está en medio de la pantalla es Ajustes, no la tarjeta encima.
        QWidget* middle = m_window->childAt(m_window->rect().center());
        QVERIFY(middle && settings->isAncestorOf(middle));
        m_window->closeSettings();
        settle();
    }

    /** El color de una carpeta, con clics: el elegido se ve, y se funde con el de antes. */
    void folderColorAnswersRealClicks()
    {
        m_window->showProjects();
        settle(900);
        auto view = m_window->findChild<ProjectsView*>();
        auto button = view->findChild<QToolButton*>("desplegableColor");
        ProjectFolderItem* folder = nullptr;
        for (auto item : view->findChild<QGraphicsView*>()->scene()->items()) {
            if (auto one = dynamic_cast<ProjectFolderItem*>(item)) {
                folder = one;
            }
        }
        QVERIFY(folder);
        auto mat = view->findChild<QGraphicsView*>();
        const QPoint at = mat->mapFromScene(folder->sceneBoundingRect().center());
        QTest::mouseClick(mat->viewport(), Qt::LeftButton, {}, at);
        settle(400);
        QVERIFY(button->isVisible());
        const auto pick = [&](int _i) {
            auto menu = button->menu();
            menu->popup(button->mapToGlobal(QPoint(0, button->height())));
            QTest::qWait(200);
            if (_i == 4) {
                keep("menu-de-color", menu);
            }
            QTest::mouseClick(menu->findChildren<QToolButton*>("puntoColor").at(_i), Qt::LeftButton);
            int marked = 0;
            for (auto dot : menu->findChildren<QToolButton*>("puntoColor")) {
                marked += dot->isChecked();
            }
            QCOMPARE(marked, 1);
        };
        QSet<QRgb> seen;
        for (int i = 0; i < FolderArt::colors().size(); ++i) {
            pick(i);
            settle(600);
            QCOMPARE(folder->color(), FolderArt::colors().at(i).first);
            seen.insert(view->grab().toImage().pixelColor((mat->mapTo(view, at) + QPoint(-20, 0)) * view->devicePixelRatioF()).rgb());
        }
        qInfo() << "colores distintos a la vista:" << seen.size() << "de" << FolderArt::colors().size();
        QVERIFY(seen.size() >= FolderArt::colors().size() - 1);
        keep("carpeta-de-color");
        shoot("cambiar color de carpeta", [&] { pick(3); }, [&] { pick(7); });
    }

    /** El clic derecho es de vidrio: deja pasar lo de abajo, tiene esquina redonda y abre enseguida. */
    void contextMenusAreGlass()
    {
        openProject();
        QMenu menu(m_window);
        menu.addAction("Crear una versión a partir de esta…");
        menu.addAction("Comparar lado a lado");
        menu.addSeparator();
        auto more = menu.addMenu("Color");
        more->addAction("Rojo");
        more->addAction("Azul");
        menu.addAction("Quitar esta versión…")->setEnabled(false);
        qreal worst = 0;
        for (int i = 0; i < 6; ++i) {
            QElapsedTimer clock;
            clock.start();
            menu.popup(m_window->mapToGlobal(QPoint(330, 260)));
            QCoreApplication::processEvents();
            worst = std::max(worst, clock.nsecsElapsed() / 1e6);
            QTest::qWait(200);
            if (i == 5) {
                break;
            }
            menu.close();
            QTest::qWait(200);
        }
        qInfo() << "abrir un menú, el peor:" << worst << "ms";
        QVERIFY(GlassSkin::of(&menu));
        const QImage look = menu.grab().toImage();
        QVERIFY(look.pixelColor(1, 1).alpha() < 40);
        QVERIFY(look.pixelColor(look.width() / 2, 12).alpha() > 200);
        keep("menu-de-vidrio", &menu);
        menu.setActiveAction(more->menuAction());
        more->popup(menu.mapToGlobal(QPoint(menu.width() - 6, 60)));
        QTest::qWait(200);
        keep("submenu-de-vidrio", more);
        QVERIFY(worst < 40);
        menu.close();
        settle();
    }

    /** Media hora de uso apretada en un minuto: todo se abre y se cierra, también a medio camino. */
    void longUse()
    {
        openProject();
        auto& film = Film::instance();
        auto gear = m_editor->findChild<QToolButton*>("tuerca");
        const QList<QToolButton*> all { rail(SideRail::Documents), rail(SideRail::Project), rail(SideRail::Export), gear,
                                        rail(SideRail::Cork), rail(SideRail::Memory), rail(SideRail::Documents),
                                        rail(SideRail::Statistics) };
        quint32 dice = 7;
        const auto next = [&dice](int _of) {
            dice = dice * 1664525 + 1013904223;
            return int((dice >> 8) % quint32(_of));
        };
        const auto round = [&](int _clicks) {
            film.start(m_window, false);
            for (int i = 0; i < _clicks; ++i) {
                all.at(next(all.size()))->click();
                QTest::qWait(60 + next(300)); // a veces sin dejar que termine
            }
            return Film::judge("uso", film.stop(), {});
        };
        round(20); // la primera vez se arma todo
        const auto first = round(60), last = round(60);
        for (const auto* r : { &first, &last }) {
            qInfo().noquote() << QStringLiteral("uso prolongado: mediana %1, p95 %2, peor %3 ms, tarde %4")
                                     .arg(r->median, 0, 'f', 1).arg(r->p95, 0, 'f', 1).arg(r->worst, 0, 'f', 1).arg(r->late);
        }
        QVERIFY(last.p95 < 16.7);
        QVERIFY(last.median < first.median * 1.5 + 1); // no se va cansando
        m_editor->closeScreen();
        settle(900);
        keep("tras-uso-prolongado");
        QVERIFY(m_editor->findChildren<QWidget*>("fundidoDePantalla").isEmpty());
        QVERIFY(m_window->findChildren<QWidget*>("menuQueSeVa").isEmpty());
    }

    /**
     * Una sesión larga (el autor, 23-dic): entrar y salir de los proyectos, el corcho, las hojas y los menús una y otra vez. La
     * memoria sube al principio y se queda; no crece con las horas. AULA_VUELTAS=<n> la alarga; AULA_PROYECTOS=<carpeta> usa
     * una copia de proyectos de verdad; AULA_SOSTENER=1 se detiene al final de cada etapa, para verla con vmmap o malloc_history.
     */
    void longSession()
    {
        const auto hold = [](const QString& _what) {
            qInfo().noquote() << QStringLiteral("%1 MB  %2").arg(Memory::footprint() >> 20, 5).arg(_what);
            for (const auto& one : Memory::holders()) {
                if (one.bytes >> 20) {
                    qInfo().noquote() << QStringLiteral("          %1 MB  %2").arg(one.bytes >> 20, 5).arg(one.name);
                }
            }
            if (qEnvironmentVariableIsSet("AULA_SOSTENER")) {
                QFile mark(qEnvironmentVariable("AULA_SOSTENER"));
                if (mark.open(QIODevice::WriteOnly)) {
                    mark.write(_what.toUtf8());
                    mark.close();
                }
                while (mark.exists()) {
                    QTest::qWait(100);
                }
            }
        };
        QStringList paths;
        if (const QString real = qEnvironmentVariable("AULA_PROYECTOS"); !real.isEmpty()) {
            const QStringList names = QDir(real).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const auto& name : names) {
                paths << m_root.filePath("proyectos/" + name);
                copyFolder(real + '/' + name, paths.last());
            }
        } else {
            paths << m_path << m_root.filePath("proyectos/La casa de enfrente") << m_root.filePath("proyectos/Ensayo general");
        }
        m_window->showProjects();
        settle(3000);
        hold("proyectos, al llegar");
        const auto visit = [&](const QString& _path) {
            QVERIFY(m_window->openProject(_path));
            settle(500);
            auto view = m_editor->findChild<PageView*>();
            for (int i = 0; i < 12; ++i) {
                view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum() * i / 11);
                QTest::qWait(16);
            }
            rail(SideRail::Cork)->click();
            settle(900);
            auto cork = m_editor->findChild<CorkPage*>();
            for (auto seen : cork->findChildren<QGraphicsView*>()) {
                auto board = dynamic_cast<BoardView*>(seen);
                if (!board) {
                    continue;
                }
                for (const qreal factor : { 1.3, 1.3, 1.3, 1.3, 0.5, 0.5, 0.5, 1.6, 1.6 }) {
                    board->setZoomCentered(board->zoom() * factor);
                    QTest::qWait(30);
                }
            }
            settle(300);
            rail(SideRail::Cork)->click();
            for (const auto item : { SideRail::Documents, SideRail::Memory, SideRail::Statistics, SideRail::Project }) {
                rail(item)->click();
                QTest::qWait(350);
            }
            m_editor->closeScreen();
            settle(300);
        };
        visit(paths.first());
        hold("un proyecto usado");
        settle(Memory::quietMs() * 3 / 2 + 1500);
        hold("ese proyecto, quieto un rato");
        m_window->showProjects();
        settle(1500);
        hold("de vuelta en proyectos");
        const int turns = std::max(2, qEnvironmentVariableIntValue("AULA_VUELTAS"));
        QVector<qint64> after;
        for (int turn = 0; turn < turns; ++turn) {
            for (const auto& path : std::as_const(paths)) {
                visit(path);
            }
            m_window->showProjects();
            settle(1000);
            after << (Memory::footprint() >> 20);
            hold(QStringLiteral("vuelta %1").arg(turn + 1));
        }
        settle(Memory::quietMs() * 3 / 2 + 1500);
        hold("proyectos, quieto un rato");
        QVERIFY2(after.last() < after.first() * 1.25 + 60, qPrintable(QStringLiteral("de %1 a %2 MB").arg(after.first()).arg(after.last())));
    }

    /** Doble clic en la carpeta: se levanta, va al centro y se abre en su hoja. */
    void aFolderFliesOpen()
    {
        m_worst = 110; // el proyecto se lee entero en un cuadro, con la carpeta casi quieta (era 450)
        m_blink = 0.025; // la tapa gira y pasa por delante de todo: visto cuadro por cuadro, no parpadea
        m_window->showProjects();
        QSettings().remove("ultimo-documento"); // el proyecto se abre donde se dejó, y otra prueba pudo dejarlo en una ficha
        settle(1200);
        keep("proyectos");
        shoot("doble clic en la carpeta", [this] { m_window->openFolder(m_path); }, [this] { m_window->showProjects(); settle(900); }, 0.25, 1500);
        QCOMPARE(m_editor->project().path(), QDir::cleanPath(m_path));
        // Con la Mac ocupada el vuelo tarda más que la toma: se espera a que termine y suelte el foco.
        QElapsedTimer landing;
        landing.start();
        QTRY_VERIFY_WITH_TIMEOUT(m_window->findChildren<QWidget*>("pasoDeProyecto").isEmpty(), 5000);
        qInfo() << "la carpeta aterrizó" << landing.elapsed() << "ms después de la toma";
        // Se llega listo para escribir: la hoja tiene el foco y su cursor parpadea.
        m_window->activateWindow();
        QTRY_VERIFY_WITH_TIMEOUT(QApplication::activeWindow() == m_window, 2000);
        QVERIFY2(qobject_cast<PageView*>(QApplication::focusWidget()),
                 QApplication::focusWidget() ? QApplication::focusWidget()->metaObject()->className() : "sin foco");
        // Dos veces seguidas no estorba: se abre una vez.
        m_window->showProjects();
        settle(1200);
        m_window->openFolder(m_path);
        m_window->openFolder(m_path);
        settle(1500);
        QVERIFY(m_window->findChildren<QWidget*>("pasoDeProyecto").isEmpty());
        QVERIFY(m_editor->hasProject());
        // Ni abrir otra vez con la carpeta todavía de regreso: el doble clic no se pierde.
        m_window->showProjects();
        settle(150);
        m_window->openFolder(m_path);
        settle(1800);
        QVERIFY(m_editor->hasProject());
        QVERIFY(m_window->findChildren<QWidget*>("pasoDeProyecto").isEmpty());
        // Y volver a medio vuelo tampoco.
        m_window->showProjects();
        settle(1200);
        m_window->openFolder(m_path);
        settle(120);
        m_window->showProjects();
        settle(1500);
        QVERIFY(m_window->findChildren<QWidget*>("pasoDeProyecto").isEmpty());
    }

    /** Cada cuadro del vuelo se pinta por franjas en varios núcleos: igual que en uno solo, sin costuras entre franjas. */
    void theFlightLooksTheSameInPieces()
    {
        QWidget host;
        host.resize(1100, 760);
        host.show();
        const auto stripes = [&](QColor _a, QColor _b) {
            // A la escala de la pantalla, como los retratos de verdad: a otra, cada franja estiraría su pedazo por separado.
            QPixmap look(host.size() * host.devicePixelRatioF());
            look.setDevicePixelRatio(host.devicePixelRatioF());
            QPainter p(&look);
            for (int i = 0; i < host.height(); i += 9) {
                p.fillRect(0, i, host.width(), 9, (i / 9) % 2 ? _a : _b);
            }
            return look;
        };
        QPixmap folder = stripes(QColor(214, 180, 120), QColor(150, 110, 60)).copy(0, 0, 300, 400);
        QPointer<ProjectFlight> flight = new ProjectFlight(&host, stripes(Qt::darkCyan, Qt::cyan));
        flight->setFolder(folder, QRectF(200, 150, 220, 293), QRectF(206, 156, 208, 281));
        const auto same = [&](const char* _when) {
            Parallel::setAlone(true);
            const QImage alone = flight->grab().toImage();
            Parallel::setAlone(false);
            const QImage shared = flight->grab().toImage();
            QCOMPARE(alone.size(), shared.size());
            int worst = 0;
            for (int y = 0; y < alone.height(); ++y) {
                for (int x = 0; x < alone.width(); ++x) {
                    const QRgb a = alone.pixel(x, y), b = shared.pixel(x, y);
                    worst = std::max({ worst, std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b)) });
                }
            }
            QVERIFY2(worst <= 4, qPrintable(QStringLiteral("%1: difieren en %2").arg(_when).arg(worst)));
        };
        same("quieta");
        flight->openInto(stripes(Qt::darkGreen, Qt::white), QRectF(250, 40, 600, 776));
        int looked = 0;
        for (int i = 0; i < 8; ++i) { // la tapa girando, la hoja saliendo y la pantalla llegando
            QTest::qWait(90);
            if (!flight || flight->isHidden()) {
                break; // al llegar se borra sola
            }
            same(qPrintable(QStringLiteral("abriéndose, paso %1").arg(i)));
            ++looked;
        }
        QVERIFY(looked >= 3);
    }

    /** La pantalla que llega se retrata por franjas, entre cuadro y cuadro: tiene que salir igual que de una sola vez. */
    void theArrivalIsPhotographedWhole()
    {
        openProject();
        settle(600);
        auto host = m_editor->parentWidget();
        QPointer<ProjectFlight> flight = new ProjectFlight(host, m_editor->grab());
        flight->openInto(m_editor, [this] { return m_editor->pageRect(); });
        QVERIFY(flight->destination().isNull()); // no se hizo de golpe
        QTRY_VERIFY_WITH_TIMEOUT(!flight || !flight->destination().isNull(), 3000);
        QVERIFY(flight);
        const QImage strips = flight->destination().toImage().convertToFormat(QImage::Format_RGB32);
        const QImage whole = m_editor->grab().toImage().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(strips.size(), whole.size());
        QRect where;
        int other = 0;
        for (int y = 0; y < whole.height(); ++y) {
            for (int x = 0; x < whole.width(); ++x) {
                const QRgb a = strips.pixel(x, y), b = whole.pixel(x, y);
                if (std::max({ std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b)) }) > 2) {
                    ++other;
                    where |= QRect(x, y, 1, 1);
                }
            }
        }
        qInfo() << "puntos distintos" << other << where;
        const qreal ratio = whole.devicePixelRatio();
        // El cursor de escribir puede haber parpadeado entre una y otra: nada más.
        QVERIFY2(other == 0 || (where.width() <= 4 * ratio && where.height() <= 26 * ratio),
                 qPrintable(QString("%1 puntos, %2,%3 %4×%5").arg(other).arg(where.x()).arg(where.y()).arg(where.width()).arg(where.height())));
        QTRY_VERIFY_WITH_TIMEOUT(!flight, 4000); // y termina sola
    }

    /**
     * El autor, 23-dic: «debajo de los iconos del menú de la izquierda vi que se hace una especie de subrayado naranja». El vidrio
     * de lo que llega se retrataba a pedazos y en cada costura difuminaba lo último que tuvo debajo: el corcho.
     */
    void theArrivalForgetsTheCork()
    {
        openProject();
        auto glass = Glass::settings();
        const auto before = glass;
        glass.tone = "neutro"; // sin color propio se nota más
        Glass::setSettings(glass);
        const auto back = qScopeGuard([before] { Glass::setSettings(before); });
        auto cork = m_editor->findChild<CorkPage*>();
        if (!cork->isVisible()) {
            rail(SideRail::Cork)->click();
            settle(900);
        }
        QVERIFY(cork->isVisible() && rail(SideRail::Cork)->isVisible());
        m_window->showProjects();
        settle(1200);
        m_window->openFolder(m_path);
        QPointer<ProjectFlight> flight;
        QTRY_VERIFY_WITH_TIMEOUT((flight = static_cast<ProjectFlight*>(m_window->findChild<QWidget*>("pasoDeProyecto"))) && !flight->destination().isNull(), 6000);
        const QImage arrives = flight->destination().toImage().convertToFormat(QImage::Format_RGB32);
        QTRY_VERIFY_WITH_TIMEOUT(!flight, 5000);
        QVERIFY(!cork->isVisible());
        settle(300);
        const QImage after = m_editor->grab().toImage().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(arrives.size(), after.size());
        const qreal ratio = after.devicePixelRatio();
        const auto capsule = m_editor->findChild<QWidget*>("capsula");
        const QRect at = QRectF(QPointF(capsule->mapTo(m_editor, QPoint())) * ratio, QSizeF(capsule->size()) * ratio).toRect();
        int other = 0;
        for (int y = at.top(); y < at.bottom(); ++y) {
            for (int x = at.left(); x < at.right(); ++x) {
                const QRgb a = arrives.pixel(x, y), b = after.pixel(x, y);
                other += std::max({ std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b)) }) > 4;
            }
        }
        QVERIFY2(other == 0, qPrintable(QString("%1 puntos de la cápsula no llegan como se quedan").arg(other)));
    }

    /**
     * El autor, 22-dic: «se trabó en cuanto quise abrir una carpeta de proyecto». macOS había dejado los archivos solo
     * en iCloud y la ventana se detenía leyéndolos. Aquí todos faltan y cada uno tarda: la ventana nunca espera.
     */
    void aProjectOnlyInICloudNeverFreezes()
    {
        static QMutex mutex;
        static QSet<QString> here;
        static std::atomic_bool offline;
        static std::atomic_int onMain;
        here.clear();
        offline = false;
        onMain = 0;
        const auto forget = qScopeGuard([] { Cloud::pretend({}, {}); });
        m_window->showProjects();
        settle(1200);
        Cloud::pretend([](const QString& _file) { const QMutexLocker lock(&mutex); return !here.contains(_file); },
                       [](const QString& _file) {
                           onMain += QThread::currentThread() == qApp->thread();
                           QThread::msleep(offline ? 5 : 120);
                           const QMutexLocker lock(&mutex);
                           if (!offline) {
                               here.insert(_file);
                           }
                           return !offline;
                       });
        const int missing = int(Cloud::missing(m_path).size());
        QVERIFY(missing > 3);
        // Un latido cada 5 ms: el hueco más largo entre dos es lo que la ventana estuvo detenida.
        QElapsedTimer beat;
        qint64 worst = 0;
        QTimer heart;
        connect(&heart, &QTimer::timeout, this, [&] { worst = std::max(worst, beat.restart()); });
        const auto flight = [this] {
            auto all = m_window->findChildren<QWidget*>("pasoDeProyecto");
            return all.isEmpty() ? nullptr : static_cast<ProjectFlight*>(all.first());
        };

        // Esc a medio camino: la carpeta regresa y no se abre nada.
        m_window->openFolder(m_path);
        QTest::qWait(80);
        m_window->activateWindow(); // otra prueba pudo dejar el foco en otra ventana
        QTest::qWait(20);
        QTest::keyClick(m_window, Qt::Key_Escape);
        settle(2500);
        QVERIFY(!m_editor->hasProject());
        QVERIFY(!flight());

        // Se abre cuando todo bajó, y mientras la ventana sigue viva.
        {
            const QMutexLocker lock(&mutex);
            here.clear();
        }
        QString said;
        bool sharp = false, shot = false;
        beat.start();
        heart.start(5);
        m_window->openFolder(m_path);
        QElapsedTimer clock;
        clock.start();
        while (!m_editor->hasProject() && clock.elapsed() < 60000) {
            QTest::qWait(5);
            sharp = sharp || (flight() && flight()->sharp());
            if (flight() && !flight()->note().isEmpty()) {
                said = flight()->note();
                if (const QString to = qEnvironmentVariable("AULA_CAPTURA_ICLOUD"); !to.isEmpty() && sharp && !shot) {
                    shot = true; // una sola: guardarla detiene la ventana
                    m_window->grab().save(to + "/bajando.png");
                }
            }
        }
        settle(900); // y lo que tarda en armarse y crecer
        heart.stop();
        qInfo() << missing << "archivos en iCloud; abrió a los" << clock.elapsed() << "ms; la ventana se detuvo a lo más" << worst << "ms;" << said;
        QVERIFY(m_editor->hasProject());
        if (clock.elapsed() > 3500) {
            QVERIFY(sharp); // tanta espera se mira de cerca
        }
        qInfo() << "nítida:" << sharp;
        QVERIFY(Cloud::missing(m_path).isEmpty()); // antes de abrirlo ya estaba todo
        QCOMPARE(onMain.load(), 0);
        QVERIFY(worst < 250 || qEnvironmentVariableIsSet("AULA_CAPTURA_ICLOUD")); // lo que cuesta armar el proyecto; esperar a los archivos serían segundos
        if (missing > 12) {
            QVERIFY(said.contains("iCloud"));
        }
        settle(1500);

        // El reloj de trabajo también se fue a iCloud: volver a Proyectos no lo espera (34 s el 22-dic).
        m_window->showProjects();
        settle(1500);

        // Sin internet: lo dice, no abre a medias y la carpeta vuelve a su lugar.
        {
            const QMutexLocker lock(&mutex);
            here.clear();
        }
        const auto said2 = [this] {
            auto toast = m_window->findChild<QWidget*>("avisoFlotante", Qt::FindDirectChildrenOnly);
            const QString text = toast && toast->isVisible() ? toast->property("texto").toString() : QString();
            if (toast) {
                toast->hide();
            }
            return text;
        };
        offline = true;
        m_window->openFolder(m_path);
        settle(2500);
        QVERIFY(!m_editor->hasProject());
        QVERIFY(!flight());
        QVERIFY(said2().contains("internet"));

        // iCloud no contesta nunca: no se queda acercándose para siempre.
        static std::atomic_bool stuck;
        stuck = true;
        const auto release = qScopeGuard([] { stuck = false; });
        Cloud::pretend([](const QString& _file) { return stuck && _file.endsWith(".md"); },
                       [](const QString&) {
                           while (stuck) {
                               QThread::msleep(5);
                           }
                           return true;
                       });
        MainWindow::setPatience(700);
        m_window->openFolder(m_path);
        settle(3500);
        MainWindow::setPatience(20000);
        QVERIFY(!m_editor->hasProject());
        QVERIFY(!flight());
        QVERIFY(said2().contains("iCloud no responde"));
        stuck = false;
        settle(200);
        Cloud::pretend({}, {});
        m_window->openFolder(m_path); // con internet otra vez, abre
        settle(2500);
        QVERIFY(m_editor->hasProject());

        // La carpeta ya no está (se movió desde Finder): sube, regresa y lo dice.
        m_window->showProjects();
        settle(1500);
        const QString away = m_root.filePath("en otra parte");
        QVERIFY(QDir().rename(m_path, away));
        shoot("la carpeta no se encuentra", [this] { m_window->openFolder(m_path); }, [] {}, 1, 1800);
        if (const QString to = qEnvironmentVariable("AULA_CAPTURA_ICLOUD"); !to.isEmpty()) {
            m_window->grab().save(to + "/no-se-encuentra.png");
        }
        const QString lost = said2();
        QVERIFY(QDir().rename(away, m_path));
        QVERIFY(!m_editor->hasProject());
        QVERIFY(!flight());
        QVERIFY2(lost.contains("No se encuentra"), qPrintable(lost));
    }

    /** Cerrar la app con una carpeta todavía en camino la cerraba de golpe (el autor, 22-dic). */
    void closingWithAFolderOnItsWay()
    {
        const auto forget = qScopeGuard([] { Cloud::pretend({}, {}); });
        for (const int wait : { 0, 60, 300, 700, 1100 }) {
            for (const bool slow : { false, true }) {
                if (slow) {
                    Cloud::pretend([](const QString& _file) { return _file.endsWith(".md"); },
                                   [](const QString&) { QThread::msleep(200); return true; });
                } else {
                    Cloud::pretend({}, {});
                }
                auto window = new MainWindow;
                window->resize(1000, 700);
                window->setAttribute(Qt::WA_ShowWithoutActivating);
                window->show();
                QTest::qWait(400);
                window->openFolder(m_path);
                QTest::qWait(wait);
                if (wait % 200) {
                    window->close();
                }
                delete window;
                QTest::qWait(60);
            }
        }
    }

    /**
     * El autor, 22-dic: «cada que se abre el menú y un menú en el submenú se mueve algo en el documento
     * abierto detrás». Con cada menú abierto, y en cada cuadro mientras se abre y se cierra, las hojas no se
     * mueven ni un píxel: lo que queda alrededor se ve igual que antes (oscurecido, si es una pantalla).
     */
    void nothingMovesBehindTheMenus_data()
    {
        QTest::addColumn<bool>("cork");
        QTest::newRow("hojas") << false;
        QTest::newRow("corcho") << true;
    }
    void nothingMovesBehindTheMenus()
    {
        QFETCH(bool, cork);
        openProject();
        m_editor->closeScreen();
        settle();
        if (auto page = m_editor->findChild<CorkPage*>(); page->isVisible() != cork) {
            rail(cork ? SideRail::Cork : SideRail::Documents)->click();
            settle(1500);
        }
        auto view = m_editor->findChild<PageView*>();
        if (!cork) {
            view->focusWriter();
            QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->viewport()->rect().center());
        }
        settle(500);
        const QSize sizes[] = { { 1440, 900 }, { 920, 620 } };
        for (const QSize& size : sizes) {
            m_window->resize(size);
            settle(900);
            const QImage before = m_window->grab().toImage().convertToFormat(QImage::Format_RGB32);
            const QRectF page = view->pageRectOnScreen(0);
            const QPoint capsule = rail(SideRail::Documents)->mapTo(m_window, QPoint());
            const auto check = [&](const QString& _name, bool _dimmed) {
                const QImage now = m_window->grab().toImage().convertToFormat(QImage::Format_RGB32);
                const qreal ratio = now.devicePixelRatio();
                QRegion skip;
                // Sin pantalla, la barra de menús va dentro de la ventana; en la Mac está fuera y no se oscurece.
                skip += QRect(0, 0, m_window->width(), m_window->menuBar()->isNativeMenuBar() ? 0 : m_window->menuBar()->height() + 1);
                for (auto panel : m_editor->findChildren<GlassPanel*>()) {
                    if (panel->isVisible()) {
                        skip += QRect(panel->mapTo(m_window, QPoint()), panel->size()).adjusted(-44, -44, 44, 60);
                    }
                }
                for (auto button : m_editor->findChildren<QToolButton*>()) {
                    if (dynamic_cast<GlassButton*>(button)) {
                        skip += QRect(button->mapTo(m_window, QPoint()), button->size()).adjusted(-24, -24, 24, 24);
                    }
                }
                if (auto bar = view->findChild<QWidget*>("widgetFlotante")) {
                    skip += QRect(bar->mapTo(m_window, QPoint()), bar->size()).adjusted(-24, -24, 24, 24);
                }
                const auto under = [&](int _v, int _ink) { return _dimmed ? _v + (_ink - _v) * 64 / 255 : _v; };
                int moved = 0;
                QRect where;
                for (int y = 0; y < now.height(); y += 2) {
                    for (int x = 0; x < now.width(); x += 2) {
                        const QPoint at(int(x / ratio), int(y / ratio));
                        const QRgb a = before.pixel(x, y), b = now.pixel(x, y);
                        if (std::max({ std::abs(under(qRed(a), 8) - qRed(b)), std::abs(under(qGreen(a), 9) - qGreen(b)),
                                       std::abs(under(qBlue(a), 14) - qBlue(b)) }) > 8 && !skip.contains(at)) {
                            ++moved;
                            where |= QRect(at, QSize(1, 1));
                        }
                    }
                }
                if (moved > 60) { // el cursor que parpadea mide menos
                    m_wrong << QStringLiteral("%1 (%2): cambian %3 puntos en %4,%5 %6x%7").arg(_name).arg(size.width()).arg(moved)
                                   .arg(where.x()).arg(where.y()).arg(where.width()).arg(where.height());
                    before.save(QDir(qEnvironmentVariable("AULA_FILMAR", QDir::tempPath())).filePath("antes-" + QString::number(size.width()) + ".png"));
                    keep("se-mueve-" + QString::number(size.width()) + "-" + QString(_name).replace(' ', '-'));
                }
            };
            // Y en el camino: la hoja, siempre en el mismo lugar.
            qreal far = 0;
            QTimer watch;
            connect(&watch, &QTimer::timeout, &watch, [&] {
                if (rail(SideRail::Documents)->mapTo(m_window, QPoint()) != capsule) {
                    far = std::max(far, qreal(std::abs(rail(SideRail::Documents)->mapTo(m_window, QPoint()).y() - capsule.y())));
                }
                if (view->isVisible()) {
                    const QRectF now = view->pageRectOnScreen(0);
                    far = std::max({ far, std::abs(now.x() - page.x()), std::abs(now.y() - page.y()), std::abs(now.width() - page.width()) });
                }
            });
            const auto tour = [&](const QString& _name, bool _dimmed, const std::function<void()>& _open, const std::function<void()>& _close) {
                far = 0;
                watch.start(3);
                _open();
                settle(900);
                check(_name, _dimmed);
                _close();
                settle(900);
                check(_name + " cerrado", false);
                watch.stop();
                if (far > 0.01) {
                    m_wrong << QStringLiteral("%1 (%2): la hoja o la cápsula se movió %3 px").arg(_name).arg(size.width()).arg(far, 0, 'f', 1);
                }
            };
            auto gear = m_editor->findChild<QToolButton*>("tuerca");
            const auto press = [](QAbstractButton* _b) { return [_b] { QTest::mouseClick(_b, Qt::LeftButton); }; };
            tour("documentos", false, press(rail(SideRail::Documents)), press(rail(SideRail::Documents)));
            tour("exportar", false, press(rail(SideRail::Export)), press(rail(SideRail::Export)));
            tour("mesa", false, press(gear), press(gear));
            tour("versiones", false, [&] {
                press(rail(SideRail::Documents))();
                settle(900);
                QTest::mouseClick(m_editor->findChildren<QToolButton*>("verVersiones").last(), Qt::LeftButton);
            }, press(rail(SideRail::Documents)));
            QMenu menu(m_window);
            menu.addAction("Uno");
            tour("clic derecho", false, [&] { menu.popup(m_window->mapToGlobal(QPoint(30, 60))); QTest::qWait(300); menu.close(); }, [] {});
            tour("proyecto", true, press(rail(SideRail::Project)), press(rail(SideRail::Project)));
            tour("estadisticas", true, press(rail(SideRail::Statistics)), press(rail(SideRail::Statistics)));
            tour("memoria", true, press(rail(SideRail::Memory)), press(rail(SideRail::Memory)));
            tour("ajustes", true, [&] { m_window->showSettings(); }, [&] { m_window->closeSettings(); });
        }
        m_window->resize(1440, 900);
        settle(900);
    }

    /**
     * El autor, 22-dic: la tarjeta de documentos quedó encimada en Memoria, y picar la tuerca con Ajustes abiertos
     * los tapó con la tarjeta de la mesa. Nunca una tarjeta y una pantalla a la vez; la tuerca cierra Ajustes.
     */
    void cardsAndScreensNeverOverlap()
    {
        openProject();
        m_editor->closeScreen();
        settle();
        auto gear = m_editor->findChild<QToolButton*>("tuerca");
        auto sheet = m_editor->findChild<PageSheet*>();
        const QList<GlassCard*> cards = m_editor->findChildren<GlassCard*>();
        const auto openCards = [&] { return std::count_if(cards.begin(), cards.end(), [](GlassCard* _c) { return _c->isOpen(); }); };
        QTimer watch;
        int both = 0;
        connect(&watch, &QTimer::timeout, &watch, [&] { both += sheet->isOpen() && openCards() > 0; });
        watch.start(5);
        const auto click = [](QAbstractButton* _b) { QTest::mouseClick(_b, Qt::LeftButton); };
        for (const QSize& size : { QSize(920, 640), QSize(1440, 900) }) {
            m_window->resize(size);
            settle();
            // La tuerca, luego todos los ajustes, y otra vez la tuerca: se cierran y ya.
            click(gear);
            settle();
            click(m_editor->findChild<DeskCard*>()->findChild<QAbstractButton*>("todosLosAjustes"));
            settle(1000);
            QVERIFY(m_window->findChild<SettingsDialog*>()->isVisible());
            click(gear);
            settle(1000);
            QVERIFY(!sheet->isOpen());
            QCOMPARE(int(openCards()), 0);
            // Con cada pantalla abierta, pedir una tarjeta la cierra primero.
            for (auto screen : { SideRail::Memory, SideRail::Project, SideRail::Statistics }) {
                click(rail(screen));
                settle(900);
                QVERIFY(sheet->isOpen());
                click(rail(SideRail::Documents));
                settle(1100);
                QVERIFY(!sheet->isOpen());
                QCOMPARE(int(openCards()), 1);
                click(rail(screen)); // y al revés
                settle(900);
                QVERIFY(sheet->isOpen());
                QCOMPARE(int(openCards()), 0);
                click(rail(screen));
                settle();
            }
        }
        QCOMPARE(both, 0);
        m_window->resize(1440, 900);
        settle();
    }

    /**
     * El autor, 23-dic: «los menús deberían tener su propio sistema que les diga cómo comportarse». Las reglas de `Menus::Keeper`, con
     * todos los que hay: quien no diga su papel, falla aquí.
     */
    void theMenusShareOneSystem()
    {
        openProject();
        m_editor->closeScreen();
        m_window->resize(1440, 900);
        settle(900);
        for (auto panel : m_window->findChildren<GlassPanel*>()) {
            QVERIFY2(panel->role() != Menus::Role::None, qPrintable(panel->objectName() + " no dice qué papel tiene"));
        }
        auto cork = m_editor->findChild<CorkPage*>();
        auto sheet = m_editor->findChild<PageSheet*>();
        auto drawer = m_editor->findChild<GlassPanel*>("cajonDocumentos");
        const auto documents = m_editor->findChild<DocumentsCard*>();
        const auto exporting = m_editor->findChild<ExportCard*>();
        const auto click = [](QAbstractButton* _b) { QTest::mouseClick(_b, Qt::LeftButton); };
        const auto escape = [this] { QTest::keyClick(m_window, Qt::Key_Escape); };
        if (!cork->isVisible()) { // la prueba anterior pudo dejarlo abierto
            click(rail(SideRail::Cork));
        }
        settle(1100);
        // Con lugar para los dos, conviven; Esc cierra la tarjeta y el menú de hojas se queda.
        cork->setDrawerOpen(true);
        settle();
        click(rail(SideRail::Documents));
        settle();
        QVERIFY(drawer->isOpen() && documents->isOpen());
        escape();
        settle();
        QVERIFY(drawer->isOpen() && !documents->isOpen());
        // Si no caben, queda el último que se pidió.
        m_window->resize(720, 640);
        cork->setDrawerWidth(400);
        settle();
        click(rail(SideRail::Documents));
        settle();
        QVERIFY(!drawer->isOpen() && documents->isOpen());
        cork->setDrawerOpen(true);
        settle();
        QVERIFY(drawer->isOpen() && !documents->isOpen());
        cork->setDrawerOpen(false);
        m_window->resize(1440, 900);
        settle();
        // Con una pantalla abierta, la última tarjeta que se pide es la que sale; pedirla dos veces la suelta.
        click(rail(SideRail::Memory));
        settle(900);
        click(rail(SideRail::Documents));
        click(rail(SideRail::Export));
        settle(1100);
        QVERIFY(!sheet->isOpen() && !documents->isOpen() && exporting->isOpen());
        click(rail(SideRail::Memory));
        settle(900);
        QVERIFY(!exporting->isOpen());
        click(rail(SideRail::Documents));
        click(rail(SideRail::Documents));
        settle(1100);
        QVERIFY(!sheet->isOpen() && !documents->isOpen());
        // La cápsula se lleva su tarjeta.
        click(rail(SideRail::Documents));
        settle();
        m_editor->setDocumentsVisible(false);
        settle();
        QVERIFY(!documents->isOpen());
        m_editor->setDocumentsVisible(true);
        settle();
        // Esc cierra la pantalla.
        click(rail(SideRail::Statistics));
        settle(900);
        escape();
        settle(900);
        QVERIFY(!sheet->isOpen());
        click(rail(SideRail::Cork));
        settle(900);
    }

    /**
     * El autor, 22-dic: «las ventanas deberían fácilmente adaptar su distribución según el tamaño de la ventana para
     * no dejar espacios vacíos o muy apretados». Cada pantalla, en cuatro tamaños: nada cortado por los lados.
     */
    void everyScreenFitsEverySize_data()
    {
        QTest::addColumn<QSize>("size");
        for (const QSize& size : { QSize(720, 640), QSize(920, 640), QSize(1440, 900), QSize(2100, 1200) }) {
            QTest::newRow(qPrintable(QString::number(size.width()))) << size;
        }
    }
    void everyScreenFitsEverySize()
    {
        QFETCH(QSize, size);
        openProject();
        auto sheet = m_editor->findChild<PageSheet*>();
        const auto inside = [this](const QString& _name, QWidget* _screen) {
            keep(_name);
            const QRect room(_screen->mapTo(m_window, QPoint()), _screen->size());
            for (auto w : _screen->findChildren<QWidget*>()) {
                const bool counts = qobject_cast<QLabel*>(w) || qobject_cast<QAbstractButton*>(w) || qobject_cast<QLineEdit*>(w)
                    || qobject_cast<QComboBox*>(w) || qobject_cast<QPlainTextEdit*>(w);
                if (!counts || !w->isVisible() || w->width() < 2 || w->height() < 2) {
                    continue;
                }
                const QRect at(w->mapTo(m_window, QPoint()), w->size());
                // Cortado a los lados: por la pantalla o por lo que se desplaza de arriba abajo.
                QRect seen = room;
                for (auto p = w->parentWidget(); p && p != _screen; p = p->parentWidget()) {
                    seen.setLeft(std::max(seen.left(), p->mapTo(m_window, QPoint()).x()));
                    seen.setRight(std::min(seen.right(), p->mapTo(m_window, QPoint()).x() + p->width() - 1));
                }
                if (at.left() < seen.left() - 1 || at.right() > seen.right() + 1) {
                    m_wrong << QStringLiteral("%1: «%2» %3 se corta (%4–%5 de %6–%7)").arg(_name, w->objectName(), w->metaObject()->className())
                                   .arg(at.left()).arg(at.right()).arg(seen.left()).arg(seen.right());
                }
                // Un botón o un rótulo de un renglón, con su texto completo.
                if (auto b = qobject_cast<QAbstractButton*>(w); b && b->text().size() > 2 && b->width() < b->minimumSizeHint().width() - 1) {
                    m_wrong << QStringLiteral("%1: el botón «%2» no cabe").arg(_name, b->text());
                }
            }
        };
        m_window->resize(size);
        settle(500);
        const QString wide = QString::number(size.width());
        m_editor->showMemory();
        settle(700);
        inside("t-memoria-" + wide, sheet->panel());
        m_editor->closeScreen();
        settle(500);
        rail(SideRail::Project)->click();
        settle(700);
        inside("t-proyecto-" + wide, sheet->panel());
        rail(SideRail::Statistics)->click();
        settle(700);
        const auto tabs = sheet->panel()->findChildren<QPushButton*>();
        for (auto tab : tabs) {
            if (tab->isCheckable() && tab->isVisible()) {
                tab->click();
                settle(150);
                inside("t-estadisticas-" + wide + "-" + tab->text(), sheet->panel());
            }
        }
        m_editor->closeScreen();
        settle(500);
        m_window->showSettings();
        settle(700);
        inside("t-ajustes-" + wide, sheet->panel());
        auto sections = sheet->panel()->findChild<QListWidget*>("secciones");
        for (int i = 1; i < sections->count(); ++i) {
            sections->setCurrentRow(i);
            settle(150);
            inside("t-ajustes-" + wide + "-" + sections->item(i)->text(), sheet->panel());
        }
        m_window->closeSettings();
        settle(500);
        m_editor->exportDocument(Exporter::Format::Pdf);
        settle(600);
        inside("t-exportar-" + wide, sheet->panel());
        m_editor->closeScreen();
        settle(500);
        for (const auto& [name, button] : QList<QPair<QString, QToolButton*>> { { "documentos", rail(SideRail::Documents) },
                                                                              { "exportar", rail(SideRail::Export) },
                                                                              { "mesa", m_editor->findChild<QToolButton*>("tuerca") } }) {
            button->click();
            settle(500);
            for (auto card : m_editor->findChildren<GlassCard*>()) {
                if (card->isOpen()) {
                    inside("t-" + name + "-" + wide, card);
                }
            }
            button->click();
            settle(300);
        }
        m_window->resize(1440, 900);
        settle(500);
    }

    /**
     * El autor, 22-dic: «algunas pestañas al abrir se reacomodan un poco y parece que se traban». Lo que se ve
     * crecer es una foto tomada al picar: si después algo cambia de lugar o de texto, al llegar brinca.
     */
    void screensArriveSettled()
    {
        openProject();
        auto sheet = m_editor->findChild<PageSheet*>();
        struct Piece {
            QRect at;
            QString text;
        };
        const auto pieces = [&](QWidget* _root) {
            QHash<QWidget*, Piece> all;
            for (auto w : _root->findChildren<QWidget*>()) {
                if (w->isVisibleTo(_root) && !w->inherits("QScrollBar")) {
                    auto label = qobject_cast<QLabel*>(w);
                    auto button = qobject_cast<QAbstractButton*>(w);
                    all.insert(w, { QRect(w->mapTo(_root, QPoint()), w->size()), label ? label->text() : button ? button->text() : QString() });
                }
            }
            return all;
        };
        const auto check = [&](const QString& _name, GlassPanel* _panel, const std::function<void()>& _act) {
            QWidget* _root = _panel->content(); // escondido mientras crece: lo que cuenta es dónde está cada cosa
            QElapsedTimer clock;
            clock.start();
            _act();
            const qint64 took = clock.elapsed();
            const auto first = pieces(_root);
            settle(480);
            const auto last = pieces(_root);
            int moved = 0, other = 0, late = 0;
            QString who;
            for (auto it = last.cbegin(); it != last.cend(); ++it) {
                if (!first.contains(it.key())) {
                    ++late;
                } else if (first[it.key()].at != it->at) {
                    ++moved;
                } else if (first[it.key()].text != it->text) {
                    ++other;
                } else {
                    continue;
                }
                if (who.isEmpty()) {
                    const QRect a = first.value(it.key()).at, b = it->at;
                    who = QStringLiteral("%1 «%2» %3 (%4,%5 %6×%7 → %8,%9 %10×%11)").arg(it.key()->metaObject()->className(), it.key()->objectName(), it->text.left(24))
                              .arg(a.x()).arg(a.y()).arg(a.width()).arg(a.height()).arg(b.x()).arg(b.y()).arg(b.width()).arg(b.height());
                }
            }
            qInfo().noquote() << QStringLiteral("%1 %2 ms al picar · se mueven %3 · cambian de texto %4 · llegan tarde %5 %6")
                                     .arg(_name, -28).arg(took, 4).arg(moved).arg(other).arg(late).arg(who);
            if (moved + late > 0) { // un texto que llega en su lugar ya apartado no mueve nada
                m_wrong << QStringLiteral("%1 se reacomoda: %2").arg(_name, who);
            }
        };
        for (const QString& again : { QString(), QString(" otra vez") }) {
            check("proyecto" + again, sheet->panel(), [&] { rail(SideRail::Project)->click(); });
            check("proyecto a memoria" + again, sheet->panel(), [&] { rail(SideRail::Memory)->click(); });
            check("memoria a estadísticas" + again, sheet->panel(), [&] { rail(SideRail::Statistics)->click(); });
            for (auto tab : sheet->panel()->findChildren<QPushButton*>()) {
                if (tab->isCheckable() && tab->isVisible()) {
                    check("  pestaña " + tab->text() + again, sheet->panel(), [&] { tab->click(); });
                }
            }
            m_editor->closeScreen();
            settle(380);
            check("memoria" + again, sheet->panel(), [&] { rail(SideRail::Memory)->click(); });
            m_editor->closeScreen();
            settle(380);
            check("estadísticas" + again, sheet->panel(), [&] { rail(SideRail::Statistics)->click(); });
            m_editor->closeScreen();
            settle(380);
            check("exportar" + again, sheet->panel(), [&] { m_editor->exportDocument(Exporter::Format::Pdf); });
            keep("exportar");
            m_editor->closeScreen();
            settle(380);
            check("ajustes" + again, sheet->panel(), [&] { m_window->showSettings(); });
            auto sections = sheet->panel()->findChild<QListWidget*>("secciones");
            for (int i = 1; i < sections->count(); ++i) {
                check("  sección " + sections->item(i)->text() + again, sheet->panel(), [&] { sections->setCurrentRow(i); });
            }
            m_window->closeSettings();
            settle(380);
            for (auto item : { SideRail::Documents, SideRail::Export }) {
                rail(item)->click();
                GlassCard* card = nullptr;
                for (auto c : m_editor->findChildren<GlassCard*>()) {
                    card = c->isOpen() ? c : card;
                }
                QVERIFY(card);
                rail(item)->click();
                settle(340);
                check((item == SideRail::Documents ? "documentos" : "tarjeta exportar") + again, card, [&] { rail(item)->click(); });
                rail(item)->click();
                settle(340);
            }
        }
    }

    /**
     * El autor, 22-dic: «al abrir el widget de menú el póster se reescala». Lo que crece es una foto tomada al
     * picar: cada imagen tiene que salir ahí con la medida, el recorte y la nitidez con que se queda.
     */
    void picturesArriveSettled_data()
    {
        QTest::addColumn<QSize>("size");
        for (const QSize& size : { QSize(720, 640), QSize(920, 700), QSize(1010, 760), QSize(1250, 890), QSize(1440, 900), QSize(2100, 1200) }) {
            QTest::newRow(qPrintable(QString::number(size.width()))) << size;
        }
    }
    void picturesArriveSettled()
    {
        QFETCH(QSize, size);
        openProject();
        m_editor->closeScreen();
        m_window->resize(size);
        settle(120); // sin darle tiempo a nada de prepararse
        const auto check = [&](const QString& _name, const std::function<GlassPanel*()>& _open) {
            GlassPanel* panel = _open();
            QImage first = panel->photo().toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            settle(600);
            QImage last = panel->photo().toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            if (first.size() != last.size()) {
                m_wrong << _name + ": cambia de tamaño";
                return;
            }
            // La credencial llega borrosa a propósito y se funde con la nítida: ahí se comparan las dos igual de borrosas. Si se
            // mueve o cambia de tamaño, se sigue notando.
            if (auto card = panel->findChild<QWidget*>("credencial"); card && card->isVisible()) {
                const qreal ratio = first.devicePixelRatio();
                const QRect at(card->mapTo(panel, QPoint()) * ratio, card->size() * ratio);
                for (QImage* image : { &first, &last }) {
                    QImage plain = image->copy(at);
                    plain.setDevicePixelRatio(1);
                    const QImage soft = plain.scaled(plain.size() / 10, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                            .scaled(plain.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                    image->setDevicePixelRatio(1);
                    QPainter painter(image);
                    painter.setCompositionMode(QPainter::CompositionMode_Source);
                    painter.drawImage(at.topLeft(), soft);
                }
            }
            int changed = 0;
            QRect box;
            for (int y = 0; y < last.height(); ++y) {
                const auto a = reinterpret_cast<const QRgb*>(first.constScanLine(y)), b = reinterpret_cast<const QRgb*>(last.constScanLine(y));
                for (int x = 0; x < last.width(); ++x) {
                    if (std::max({ std::abs(qRed(a[x]) - qRed(b[x])), std::abs(qGreen(a[x]) - qGreen(b[x])), std::abs(qBlue(a[x]) - qBlue(b[x])),
                                   std::abs(qAlpha(a[x]) - qAlpha(b[x])) }) > 24) {
                        ++changed;
                        box |= QRect(x, y, 1, 1);
                    }
                }
            }
            qInfo().noquote() << QStringLiteral("%1 · %2: %3 puntos distintos (%4,%5 %6×%7)").arg(size.width()).arg(_name, -22).arg(changed)
                                     .arg(box.x()).arg(box.y()).arg(box.width()).arg(box.height());
            // El cursor que parpadea en un campo no cuenta.
            if (changed > 200) {
                m_wrong << QStringLiteral("%1: %2 puntos cambian al llegar").arg(_name).arg(changed);
                if (const QString folder = qEnvironmentVariable("AULA_FILMAR"); !folder.isEmpty()) {
                    QDir().mkpath(folder);
                    first.save(folder + QStringLiteral("/llega-%1-%2-a.png").arg(size.width()).arg(_name));
                    last.save(folder + QStringLiteral("/llega-%1-%2-b.png").arg(size.width()).arg(_name));
                }
            }
        };
        auto sheet = m_editor->findChild<PageSheet*>();
        const auto screen = [&](SideRail::Item _item) {
            return [this, sheet, _item] { rail(_item)->click(); return sheet->panel(); };
        };
        // La segunda vuelta (con todo ya en memoria) basta en un tamaño: donde antes brincaba.
        for (const QString& again : size.width() == 1010 ? QStringList { QString(), " otra vez" } : QStringList { QString() }) {
            check("proyecto" + again, screen(SideRail::Project));
            check("proyecto a memoria" + again, screen(SideRail::Memory));
            check("memoria a proyecto" + again, screen(SideRail::Project));
            check("a estadísticas" + again, screen(SideRail::Statistics));
            m_editor->closeScreen();
            settle(380);
            check("memoria" + again, screen(SideRail::Memory));
            for (const char* folder : { ProjectFolder::kCharactersFolder, ProjectFolder::kLocationsFolder }) {
                const auto entries = ProjectFolder(m_path).memoryEntries(folder);
                for (int i = 0; i < std::min<int>(2, int(entries.size())); ++i) {
                    m_editor->openDocument(entries[i].file);
                    settle(500);
                    m_editor->closeScreen();
                    settle(380);
                    check("ficha " + QFileInfo(entries[i].file).completeBaseName() + again, screen(SideRail::Memory));
                }
            }
            m_editor->closeScreen();
            settle(380);
            check("ajustes" + again, [&] { m_window->showSettings(); return sheet->panel(); });
            m_window->closeSettings();
            settle(380);
            for (auto button : QList<QToolButton*> { rail(SideRail::Documents), rail(SideRail::Export), m_editor->findChild<QToolButton*>("tuerca") }) {
                check("tarjeta " + button->objectName() + again, [&]() -> GlassPanel* {
                    button->click();
                    for (auto c : m_editor->findChildren<GlassCard*>()) {
                        if (c->isOpen()) {
                            return c;
                        }
                    }
                    qFatal("no abrió ninguna tarjeta");
                });
                button->click();
                settle(340);
            }
        }
        m_window->resize(1440, 900);
        settle(500);
    }

    /**
     * El autor, 22-dic: «al abrir menús los elementos de la pestaña en el fondo se siguen moviendo como en glitch».
     * Cuadro por cuadro, con cada pestaña de fondo: fuera del menú, nada cambia de lugar ni de color.
     */
    void theBackgroundHoldsStill_data()
    {
        QTest::addColumn<QString>("tab");
        for (const char* tab : { "hoja", "corcho", "memoria", "proyecto", "estadisticas", "ajustes", "proyectos" }) {
            QTest::newRow(tab) << QString(tab);
        }
    }
    void theBackgroundHoldsStill()
    {
        QFETCH(QString, tab);
        openProject();
        m_editor->closeScreen();
        auto view = m_editor->findChild<PageView*>();
        QWidget* root = m_editor;
        if (tab == "corcho") {
            rail(SideRail::Cork)->click();
            settle(1500);
        } else if (tab == "memoria") {
            m_editor->showMemory();
        } else if (tab == "proyecto") {
            rail(SideRail::Project)->click();
        } else if (tab == "estadisticas") {
            rail(SideRail::Statistics)->click();
        } else if (tab == "ajustes") {
            m_window->showSettings();
        } else if (tab == "proyectos") {
            m_window->showProjects();
            root = m_window->findChild<ProjectsView*>();
            settle(1500);
        } else {
            view->focusWriter();
        }
        settle(900);
        const auto places = [&] {
            QHash<QWidget*, QRect> all;
            for (auto w : root->findChildren<QWidget*>()) {
                if (w->isVisible()) {
                    all.insert(w, QRect(w->mapTo(m_window, QPoint()), w->size()));
                }
            }
            return all;
        };
        const auto run = [&](const QString& _name, const std::function<void()>& _open, const std::function<void()>& _close,
                             const std::function<QRegion()>& _area) {
            auto& film = Film::instance();
            const auto before = places();
            QHash<QWidget*, QRect> moved;
            QTimer watch;
            connect(&watch, &QTimer::timeout, &watch, [&] {
                const auto now = places();
                for (auto it = before.cbegin(); it != before.cend(); ++it) {
                    if (const auto at = now.constFind(it.key()); at != now.cend() && *at != *it && !_area().contains(*it)) {
                        moved.insert(it.key(), *at);
                    }
                }
            });
            watch.start(4);
            film.start(m_window, true);
            _open();
            QTest::qWait(450);
            const QRegion open = _area();
            _close();
            QTest::qWait(500);
            const auto shots = film.stop();
            watch.stop();
            int most = 0, at = -1;
            QRect where;
            for (size_t i = 1; i < shots.size(); ++i) {
                const QImage &a = shots[0].look, &b = shots[i].look;
                if (a.size() != b.size()) {
                    continue;
                }
                const qreal scale = qreal(a.width()) / m_window->width();
                int n = 0;
                QRect box;
                for (int y = 0; y < a.height(); ++y) {
                    for (int x = 0; x < a.width(); ++x) {
                        const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
                        if (std::max({ std::abs(qRed(p) - qRed(q)), std::abs(qGreen(p) - qGreen(q)), std::abs(qBlue(p) - qBlue(q)) }) > 9
                            && !open.contains(QPoint(int(x / scale), int(y / scale)))) {
                            ++n;
                            box |= QRect(int(x / scale), int(y / scale), 1, 1);
                        }
                    }
                }
                if (n > most) {
                    most = n, at = int(i), where = box;
                }
            }
            QStringList who;
            for (auto it = moved.cbegin(); it != moved.cend() && who.size() < 4; ++it) {
                who << QStringLiteral("%1«%2»").arg(it.key()->metaObject()->className(), it.key()->objectName());
            }
            qInfo().noquote() << QStringLiteral("%1 · %2: %3 puntos en el cuadro %4 de %5 (%6,%7 %8×%9) · se mueven %10 %11")
                                     .arg(tab, _name).arg(most).arg(at).arg(shots.size()).arg(where.x()).arg(where.y())
                                     .arg(where.width()).arg(where.height()).arg(moved.size()).arg(who.join(' '));
            if (most > 40 || !moved.isEmpty()) {
                m_wrong << QStringLiteral("%1 · %2: el fondo cambia (%3 puntos, %4 piezas)").arg(tab, _name).arg(most).arg(moved.size());
                if (const QString folder = qEnvironmentVariable("AULA_FILMAR"); !folder.isEmpty() && at > 0) {
                    shots[0].look.save(folder + "/fondo-" + tab + '-' + _name + "-a.png");
                    shots[size_t(at)].look.save(folder + "/fondo-" + tab + '-' + _name + "-b.png");
                }
            }
        };
        const auto popupArea = [&] {
            QRegion area;
            for (auto w : QApplication::topLevelWidgets()) {
                if (w->isVisible() && w->windowType() == Qt::Popup) {
                    area += QRect(m_window->mapFromGlobal(w->mapToGlobal(QPoint())), w->size()).adjusted(-3, -3, 3, 3);
                }
            }
            return area;
        };
        // Un clic derecho y los desplegables que haya a la vista.
        QMenu menu(m_window);
        for (int i = 0; i < 7; ++i) {
            menu.addAction(QStringLiteral("Una opción cualquiera %1").arg(i));
        }
        run("clic derecho", [&] { menu.popup(m_window->mapToGlobal(QPoint(620, 300))); }, [&] { menu.close(); }, popupArea);
        int boxes = 0;
        for (auto box : root->findChildren<QComboBox*>()) {
            const QRect at(box->mapTo(m_window, QPoint()), box->size());
            if (box->isVisible() && box->isEnabled() && box->count() > 1 && at.bottom() < m_window->height() - 40 && at.top() > 0 && ++boxes < 4) {
                run("desplegable " + QString::number(boxes),
                    [&] { QTest::mouseClick(box, Qt::LeftButton); }, [&] { box->hidePopup(); }, [&, at] { return popupArea() + at.adjusted(-6, -6, 6, 6); });
            }
        }
        if (tab == "hoja" || tab == "corcho") {
            const auto cards = [&] {
                QRegion area;
                for (auto panel : root->findChildren<GlassPanel*>()) {
                    if (panel->isVisible()) {
                        area += panel->finalRect().adjusted(-44, -44, 44, 60);
                        // Al cerrarse va hacia su botón, abajo a la izquierda.
                        area += QRect(0, panel->finalRect().top(), panel->finalRect().right(), m_window->height());
                    }
                }
                auto bar = rail(SideRail::Documents)->parentWidget();
                area += QRect(bar->mapTo(m_window, QPoint()), bar->size()).adjusted(-24, -24, 24, 24);
                area += QRect(0, m_window->height() - 260, 140, 260);
                return area;
            };
            for (auto item : { SideRail::Documents, SideRail::Export }) {
                run(item == SideRail::Documents ? "documentos" : "exportar", [&] { rail(item)->click(); }, [&] { rail(item)->click(); }, cards);
            }
            auto gear = m_editor->findChild<QToolButton*>("tuerca");
            run("mesa", [&] { gear->click(); }, [&] { gear->click(); }, cards);
        }
        if (tab == "ajustes") {
            m_window->closeSettings();
        }
        settle(500);
    }

    /** «Nuevo proyecto» también es una hoja de vidrio: abre con el cursor puesto, avisa sin empujar y crea. */
    void creatingAProjectOnGlass()
    {
        m_window->activateWindow();
        m_window->showProjects();
        settle(900);
        auto view = m_window->findChild<ProjectsView*>();
        auto sheet = view->findChild<PageSheet*>();
        const auto create = view->findChild<QToolButton*>("botonCrear");
        QVERIFY(create);
        shoot("nuevo-proyecto", [&] { create->click(); }, [&] { sheet->closeRequested(); });
        sheet->closeRequested(); // la segunda toma la deja abierta
        settle(500);
        QVERIFY(!sheet->isOpen());
        create->click();
        settle(600);
        auto page = sheet->findChild<QWidget*>("nuevoProyecto");
        QVERIFY(page && page->isVisible());
        const auto fields = page->findChildren<QLineEdit*>();
        // Otra prueba pudo dejar otra ventana activa: con la app en segundo plano, hasFocus() es falso aunque el campo lo tenga.
        m_window->activateWindow();
        QTRY_VERIFY_WITH_TIMEOUT(fields.at(0)->hasFocus(), 2000);
        keep("nuevo-proyecto");
        // Dentro de la carpeta de la prueba: el proyecto se queda abierto para las que siguen.
        const QString folder = m_root.filePath("creados");
        QVERIFY(QDir().mkpath(folder));
        fields.at(1)->setText(folder);
        const QRect before = fields.at(1)->geometry();
        auto accept = page->findChild<QPushButton*>("lleno");
        accept->click(); // sin nombre: avisa
        settle(200);
        QVERIFY(!page->findChild<QLabel*>("error")->text().isEmpty());
        QCOMPARE(fields.at(1)->geometry(), before);
        QTest::keyClick(m_window, Qt::Key_Escape);
        settle(500);
        QVERIFY(!sheet->isOpen());
        create->click();
        settle(600);
        page = sheet->findChild<QWidget*>("nuevoProyecto");
        page->findChildren<QLineEdit*>().at(1)->setText(folder);
        page->findChildren<QLineEdit*>().at(0)->setText("De vidrio");
        page->findChild<QPushButton*>("lleno")->click();
        settle(900);
        QCOMPARE(m_editor->project().title(), QString("De vidrio"));
        QVERIFY(!sheet->isOpen());
    }

    /** Los menús de clic derecho, con aire: renglones de al menos 34 y texto lejos de la orilla (el autor, 22-dic). */
    void contextMenusHaveRoom()
    {
        openProject();
        QMenu menu(m_window);
        menu.addAction("Comparar lado a lado");
        menu.addSeparator();
        auto one = menu.addAction("Cambiar nombre…");
        auto two = menu.addAction("Crear una versión a partir de esta…");
        auto marked = menu.addAction("Marcado");
        marked->setCheckable(true);
        marked->setChecked(true);
        menu.addAction("Apagado")->setEnabled(false);
        auto sub = menu.addMenu("Color");
        QPixmap dot(28, 28);
        dot.fill(QColor("#00c853"));
        dot.setDevicePixelRatio(2);
        for (const QString& name : { QString("Verde"), QString("Azul") }) {
            auto action = sub->addAction(QIcon(dot), name);
            action->setIconVisibleInMenu(true);
            action->setCheckable(true);
            action->setChecked(name == "Verde");
        }
        menu.addSeparator();
        menu.addAction("Quitar esta versión…")->setShortcut(QKeySequence("Ctrl+Backspace"));
        menu.popup(m_window->mapToGlobal(QPoint(500, 200)));
        settle(300);
        QVERIFY(menu.actionGeometry(one).height() >= 33);
        QVERIFY(menu.actionGeometry(two).top() - menu.actionGeometry(one).top() >= 34);
        QVERIFY(menu.width() > menu.fontMetrics().horizontalAdvance(two->text()) + 50);
        keep("menu", &menu);
        menu.close();
        sub->popup(m_window->mapToGlobal(QPoint(500, 200)));
        settle(300);
        keep("menu-color", sub);
        sub->close();
        settle(300);
    }

    void openingAndLeavingAProject()
    {
        m_blink = 0.025; // la tapa que gira
        m_worst = 500; // carga con la carpeta quieta en el centro: ese cuadro no se nota
        shoot("abrir un proyecto", [this] { m_window->openProject(m_path); }, [this] { m_window->showProjects(); }, 0.25, 1300);
        shoot("volver a proyectos", [this] { m_window->showProjects(); }, [this] { m_window->openProject(m_path); }, 0.25, 1300);
    }

    void settingsFromProjects()
    {
        m_window->showProjects();
        settle();
        settle(4500); // sin tocar nada, Ajustes se arma solo (`MainWindow::prepareSettings`)
        m_worst = 60; // y el primer cuadro ya no espera
        m_blink = 0.005; // sale chico del logo y se va hacia la izquierda: lo que descubre al moverse cuenta como que «va y vuelve» (0,3 %)
        shoot("ajustes desde proyectos", [this] { m_window->showSettings(); }, [this] { m_window->closeSettings(); });
        m_worst = 34;
        shoot("cerrar ajustes en proyectos", [this] { m_window->closeSettings(); }, [this] { m_window->showSettings(); });
    }

    void cards()
    {
        openProject();
        auto gear = m_editor->findChild<QToolButton*>("tuerca");
        const QList<QPair<QString, QToolButton*>> all { { "documentos", rail(SideRail::Documents) },
                                                        { "exportar", rail(SideRail::Export) }, { "mesa", gear } };
        for (const auto& [name, button] : all) {
            const auto click = [button = button] { button->click(); };
            shoot("tarjeta " + name + " abre", click, click);
            shoot("tarjeta " + name + " cierra", click, click);
        }
        auto documents = rail(SideRail::Documents);
        documents->click();
        settle();
        m_blink = 0.01; // la que se va descubre un pedazo de hoja y la que llega lo tapa: visto cuadro por cuadro, no parpadea
        shoot("de documentos a mesa", [gear] { gear->click(); }, [documents] { documents->click(); });
        m_blink = 0.003;
        gear->click();
        settle();
    }

    void screens()
    {
        openProject();
        for (const auto& [name, item] : QList<QPair<QString, SideRail::Item>> { { "proyecto", SideRail::Project },
                                                                                { "memoria", SideRail::Memory },
                                                                                { "estadisticas", SideRail::Statistics } }) {
            auto button = rail(item);
            const auto click = [button] { button->click(); };
            shoot("pantalla " + name + " abre", click, click);
            shoot("pantalla " + name + " cierra", click, click);
        }
        auto project = rail(SideRail::Project), memory = rail(SideRail::Memory);
        project->click();
        settle();
        shoot("de proyecto a memoria", [memory] { memory->click(); }, [project] { project->click(); });
        m_editor->closeScreen();
        settle();
        m_worst = 170; // se arma antes de empezar a moverse
        shoot("ajustes abre", [this] { m_window->showSettings(); }, [this] { m_window->closeSettings(); });
        m_worst = 34;
        shoot("ajustes cierra", [this] { m_window->closeSettings(); }, [this] { m_window->showSettings(); });
    }

    /** Estadísticas recuerda la última pestaña: abre y cierra igual de bien con cualquiera (la de Tiempo costaba 35 ms por pintado). */
    void statisticsFromEveryTab()
    {
        openProject();
        auto button = rail(SideRail::Statistics);
        const auto click = [button] { button->click(); };
        click();
        settle();
        QList<QPushButton*> tabs;
        for (auto tab : m_editor->findChild<StatisticsPage*>()->findChildren<QPushButton*>()) {
            if (tab->isCheckable()) {
                tabs.append(tab);
            }
        }
        QCOMPARE(tabs.size(), 6);
        for (auto tab : std::as_const(tabs)) {
            tab->click();
            settle();
            m_editor->closeScreen();
            settle();
            shoot("estadisticas · " + tab->text() + " abre", click, click);
            shoot("estadisticas · " + tab->text() + " cierra", click, click);
            click();
            settle();
        }
        tabs.first()->click();
        m_editor->closeScreen();
        settle();
    }

    void theRail()
    {
        openProject();
        shoot("capsula se recoge", [this] { m_editor->setDocumentsVisible(false); }, [this] { m_editor->setDocumentsVisible(true); });
        shoot("capsula se despliega", [this] { m_editor->setDocumentsVisible(true); }, [this] { m_editor->setDocumentsVisible(false); });
    }

    /** Clic sostenido en la credencial: se levanta, llega el corcho y se queda donde se suelta. */
    void aCredentialGoesToTheCork()
    {
        ProjectFolder project(m_path);
        const QString file = project.memoryEntries(ProjectFolder::kCharactersFolder).value(0).file;
        if (qEnvironmentVariableIsEmpty("AULA_PROYECTO")) {
            QVERIFY(project.writeDocument(file, "---\nrol: principal\nedad: 18\ngenero: femenino\n---\n# ANA\n\n## Nombre real\nAna Lucía Rangel Montes\n\n"
                "## Fecha de nacimiento\n14/03/2008\n\n## Lugar de nacimiento\nPuebla\n\n## Zona de residencia/entorno\nCalle 5 de Mayo 122, col. Centro, Puebla\n\n"
                "## Trabajo/ocupación\nEstudiante de preparatoria\n"));
            QImage face(900, 1200, QImage::Format_RGB32);
            face.fill(QColor("#9FB4C4"));
            QPainter p(&face);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor("#3A2A26"));
            p.drawEllipse(QPointF(450, 460), 250, 300);
            p.setBrush(QColor("#7A3040"));
            p.drawEllipse(QPointF(450, 1220), 400, 360);
            p.setBrush(QColor("#D9A583"));
            p.drawEllipse(QPointF(450, 500), 190, 240);
            p.end();
            const QString picture = m_root.filePath("cara.jpg");
            QVERIFY(face.save(picture) && project.setMemoryPhoto(file, picture));
        }
        QVERIFY(!file.isEmpty());
        openProject();
        auto cork = m_editor->findChild<CorkPage*>();
        QVERIFY(cork->setProject(project));
        m_blink = 0.01; // la credencial pasa sobre los papeles y los deja como estaban, igual que la carpeta
        m_worst = 120; // el corcho se arma por primera vez en el cuadro en que se levanta
        const auto pick = [&] {
            QVERIFY(m_editor->openDocument(file));
            settle(900);
        };
        const auto card = [this] { return m_editor->findChild<QWidget*>("credencial"); };
        pick();
        QVERIFY(card() && card()->isVisible());
        keep("ficha con credencial");
        const QSize whole = m_window->size();
        m_window->resize(720, 640);
        settle(600);
        keep("ficha angosta");
        QVERIFY(card()->mapTo(m_window, QPoint(card()->width(), 0)).x() < m_window->width() - 20);
        m_window->resize(whole);
        settle(900);
        const QPoint target = m_editor->rect().center() + QPoint(180, 90);
        const auto carry = [&] {
            QWidget* from = card();
            const QPoint grip = from->rect().center() + QPoint(60, 0);
            QTest::mousePress(from, Qt::LeftButton, {}, grip);
            QTest::qWait(380);
            auto held = m_editor->findChild<QWidget*>("credencialEnLaMano");
            QVERIFY(held);
            const QPoint start = from->mapTo(m_editor, grip);
            for (int i = 1; i <= 24; ++i) {
                const QPointF at = QPointF(start) + QPointF(target - start) * (i / 24.0);
                QMouseEvent move(QEvent::MouseMove, at, m_editor->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
                QApplication::sendEvent(m_editor, &move);
                QTest::qWait(14);
            }
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(target), m_editor->mapToGlobal(QPointF(target)), Qt::LeftButton, Qt::NoButton, {});
            QApplication::sendEvent(m_editor, &release);
        };
        const int before = int(cork->board().items.size());
        shoot("credencial al corcho", carry, pick, 0.6, 900);
        const auto items = cork->board().items;
        QCOMPARE(int(items.size()), before + 2); // se filma dos veces
        QCOMPARE(items.last().kind, CorkBoard::Kind::Credential);
        QCOMPARE(items.last().file, file);
        QVERIFY(!m_editor->findChild<QWidget*>("credencialEnLaMano"));
        keep("credencial en el corcho");
    }

    /** Lo que se toma de la barra del corcho sale del botón, va en la mano y se posa donde se suelta. */
    void papersAreCarriedFromTheToolbar()
    {
        m_window->resize(1440, 900);
        openProject();
        auto cork = m_editor->findChild<CorkPage*>();
        QVERIFY(cork->setProject(ProjectFolder(m_path)));
        openCork();
        settle(2500);
        m_blink = 0.01; // pasa sobre el corcho y lo deja como estaba
        const int before = int(cork->board().items.size());
        const auto pick = [&] {
            QTest::keyClick(cork->view()->viewport(), Qt::Key_Escape); // deja de escribir
            cork->view()->scene()->clearSelection(); // la barra, con lo que se puede añadir
            settle(900);
        };
        pick();
        const auto carry = [&] {
            auto button = cork->findChild<QToolButton*>("botonPostit");
            QVERIFY(button->isVisible());
            const QPoint start = button->mapTo(cork, button->rect().center()), target = cork->rect().center() + QPoint(180, 90);
            QTest::mousePress(button, Qt::LeftButton, {}, button->rect().center());
            QTest::qWait(380);
            QVERIFY(cork->findChild<QWidget*>("papelEnLaMano"));
            for (int i = 1; i <= 24; ++i) {
                const QPointF at = QPointF(start) + QPointF(target - start) * (i / 24.0);
                QMouseEvent move(QEvent::MouseMove, at, cork->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
                QApplication::sendEvent(cork, &move);
                QTest::qWait(14);
            }
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(target), cork->mapToGlobal(QPointF(target)), Qt::LeftButton, Qt::NoButton, {});
            QApplication::sendEvent(cork, &release);
        };
        shoot("post-it de la barra al corcho", carry, pick, 0.6, 900);
        QCOMPARE(int(cork->board().items.size()), before + 2); // se filma dos veces
        QVERIFY(!cork->findChild<QWidget*>("papelEnLaMano"));
        QTest::keyClick(cork->view()->viewport(), Qt::Key_Escape); // deja de escribir
    }

    /** La barra del corcho cambia de cara al elegir un papel, y no pierde cuadros. */
    void theCorkToolbarTransforms()
    {
        openProject();
        auto cork = m_editor->findChild<CorkPage*>();
        openCork();
        settle(2500);
        CorkNote* note = nullptr;
        for (auto item : cork->view()->scene()->items()) {
            if (auto n = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr) {
                note = n;
                break;
            }
        }
        QVERIFY(note);
        const auto pick = [&] { note->setSelected(true); };
        const auto leave = [&] { cork->view()->scene()->clearSelection(); };
        leave();
        settle();
        shoot("barra-del-corcho elige", pick, leave);
        pick();
        settle();
        shoot("barra-del-corcho suelta", leave, pick);
    }

    /** Una ficha se acerca y se va, y un PDF clavado se abre encima (el autor, 22-dic). */
    void cardsAndPdfsComeClose()
    {
        openProject();
        auto cork = m_editor->findChild<CorkPage*>();
        if (!cork->isVisible()) {
            rail(SideRail::Cork)->click();
        }
        settle(2500);
        const QString path = m_root.filePath("Un contrato.pdf");
        {
            QPdfWriter writer(path);
            writer.setResolution(72);
            QPainter painter(&writer);
            for (int page = 0; page < 4; ++page) {
                if (page > 0) {
                    writer.newPage();
                }
                // Una mancha de color y no renglones: negros sobre blanco, al pasar «van y vuelven» (de 2 a 9 %) sin que
                // nada parpadee. Con esto, el movimiento casi no cuenta y una hoja en blanco un cuadro, sí.
                painter.fillRect(QRect(40, 60, 500, 700), QColor(150, 190, 225));
                painter.drawText(60, 100, "Un contrato");
            }
        }
        const auto added = m_editor->importPdf({ path }, false);
        QCOMPARE(added.size(), 1);
        const auto steps = [&] { return cork->board().items.size(); };
        const auto before = steps();
        const QPointF center = cork->view()->mapToScene(cork->view()->viewport()->rect().center());
        auto card = cork->addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Lines, center - QPointF(500, 100), false);
        QVERIFY(card);
        card->setText(QString("Lo que falta de la escena, con sus dudas. ").repeated(4));
        cork->commit();
        settle(900);
        const auto open = [&] { cork->openDeck(card); };
        const auto close = [&] { cork->closeDeck(); };
        shoot("ficha se acerca", open, close);
        open();
        settle(900);
        shoot("ficha regresa", close, open);
        close();
        settle(900);
        auto sheet = cork->addPage(added.first(), 0, center);
        QVERIFY(sheet);
        settle(1200);
        QVERIFY(sheet->documentImageWidth() > 0);
        const auto openSheet = [&] { cork->editDocument(sheet); };
        const auto closeSheet = [&] { cork->closeDocument(); };
        m_blink = 0.003;
        shoot("pdf se abre", openSheet, closeSheet);
        openSheet();
        settle(1200);
        shoot("pdf regresa", closeSheet, openSheet);
        closeSheet();
        settle(1200);
        while (steps() > before) {
            m_editor->undo();
        }
        settle(600);
        rail(SideRail::Cork)->click();
        settle(900);
    }

    /** Acercar una hoja: con letras grandes cada cuadro costaba 95 ms, y ninguna prueba lo medía (el autor, 22-dic: «brincan al hacer zoom»). */
    void zoomingAPageStaysSmooth()
    {
        openProject();
        if (m_editor->findChild<CorkPage*>()->isVisible()) { // otra prueba lo dejó abierto
            rail(SideRail::Cork)->click();
            settle(1200);
        }
        // La que se ve: tras abrir una hoja del corcho hay otra, escondida.
        PageView* view = nullptr;
        for (auto page : m_editor->findChildren<PageView*>()) {
            if (page->isVisible()) {
                view = page;
            }
        }
        QVERIFY(view);
        const qreal before = view->zoom();
        // La primera vez de cada medida Qt hace sus letras: la mediana es lo que se siente.
        for (const auto& [from, to] : { std::pair{ 0.6, 1.4 }, { 1.4, 3.0 }, { 3.0, 5.0 }, { 5.0, 0.6 } }) {
            QList<double> costs;
            for (int i = 0; i <= 24; ++i) {
                view->setZoom(from + (to - from) * i / 24);
                QElapsedTimer clock;
                clock.start();
                view->viewport()->repaint();
                costs.append(clock.nsecsElapsed() / 1e6);
            }
            std::sort(costs.begin(), costs.end());
            qInfo() << "hoja de" << from << "a" << to << ": mediana" << costs.at(12) << "peor" << costs.last() << "ms";
            QVERIFY2(costs.at(12) < 16.7, "acercar una hoja va lento");
            QVERIFY2(costs.last() < 34, "un cuadro del zoom se trabó");
        }
        // Al soltar, la letra queda a su medida exacta.
        view->setZoom(4.0);
        QTRY_VERIFY_WITH_TIMEOUT(!view->isZooming(), 1000);
        settle(300);
        const QImage left = view->viewport()->grab().toImage();
        view->viewport()->repaint();
        QCOMPARE(left, view->viewport()->grab().toImage());
        view->setZoom(4.0001);
        const QImage moving = view->viewport()->grab().toImage();
        QVERIFY(view->isZooming());
        settle(300);
        QVERIFY(moving != view->viewport()->grab().toImage());
        view->setZoom(before);
        settle();
    }

    /** La frase del tapete se cambia al salir, no al volver (el autor, 22-dic: «brincan al cambiar justo cuando sales»). */
    void theQuoteIsReadyOnReturn()
    {
        auto projects = m_window->findChild<ProjectsView*>();
        auto quote = projects->quoteNote();
        m_window->showProjects();
        settle(900);
        QSet<QString> seen;
        for (int i = 0; i < 6; ++i) {
            const QString before = quote->quote();
            openProject();
            QVERIFY(quote->quote() != before);
            const QString next = quote->quote();
            const int renders = quote->renders();
            const qreal scale = quote->lookScale();
            const bool wasBusy = quote->busy();
            const auto places = [projects, quote] {
                QStringList all { QStringLiteral("%1 %2 %3 %4").arg(quote->x()).arg(quote->y()).arg(quote->sizeCm().width()).arg(quote->sizeCm().height()) };
                for (auto item : quote->scene()->items()) {
                    all << QStringLiteral("%1 %2").arg(item->x()).arg(item->y());
                }
                return all;
            };
            m_window->showProjects();
            QCOMPARE(quote->quote(), next);
            const auto was = places(); // desde el primer cuadro
            settle(1200);
            QCOMPARE(quote->quote(), next);
            QCOMPARE(places(), was);
            QVERIFY2(quote->renders() == renders, // ya estaba dibujada: ni fundido ni otra medida
                     qPrintable(QStringLiteral("vuelta %1: %2 imágenes, eran %3; de %4 a %5 píxeles por cm; %6").arg(i).arg(quote->renders()).arg(renders)
                                    .arg(scale).arg(quote->lookScale()).arg(wasBusy ? "venía en camino" : "nadie la había pedido")));
            seen << next;
        }
        QVERIFY(seen.size() > 2);
    }

    /**
     * El corcho sigue al pellizco (el autor, 22-dic: «las texturas siguen tardando en actualizarse cuando se hace zoom in»): se
     * abre en frío, se acerca de «ver todo» a lo más cerca sobre varios papeles, y se mide lo que cuesta cada cuadro y cuánto
     * tarda en quedar nítido lo que se ve desde que se suelta.
     */
    /** La bitácora mide de cuadro a cuadro: moverse sin parar no es un tirón, detenerse sí. */
    void theLogCountsOnlyRealHitches()
    {
        auto hitches = new Hitches(qApp); // de qApp, para no quedar conectado a medias si algo falla
        const auto cleanup = qScopeGuard([&] { delete hitches; });
        QWidget box;
        box.resize(60, 60);
        box.show();
        settle(200);
        const auto run = [&](int _busy, int _times) {
            hitches->forget();
            QEventLoop loop;
            int left = _times;
            std::function<void()> next = [&] {
                QEvent before(QEvent::UpdateRequest);
                QCoreApplication::sendEvent(&box, &before);
                QElapsedTimer spin; // trabajo, no espera
                spin.start();
                while (spin.elapsed() < _busy) { }
                QEvent frame(QEvent::UpdateRequest);
                QCoreApplication::sendEvent(&box, &frame);
                // Lo siguiente ya está en la cola: nunca hay una pausa.
                if (--left > 0) {
                    QMetaObject::invokeMethod(&box, next, Qt::QueuedConnection);
                } else {
                    loop.quit();
                }
            };
            QMetaObject::invokeMethod(&box, next, Qt::QueuedConnection);
            loop.exec();
            settle(30);
            return hitches->seen();
        };
        QCOMPARE(run(10, 40).count, 0); // 400 ms seguidos de cuadros de 10
        const auto one = run(90, 1);
        QCOMPARE(one.count, 1);
        QVERIFY2(one.worst >= 90 && one.worst < 200, qPrintable(QString::number(one.worst)));
    }

    /**
     * Para medir, no para aprobar: una ventana de verdad, dentro del ciclo de eventos de macOS, con pellizcos y paseos a 120 por
     * segundo. AULA_COMO_EN_USO=1 QT_QPA_PLATFORM=cocoa AULA_PROYECTO=<copia> build/test_fluidity likeRealUse
     */
    void likeRealUse()
    {
        if (!qEnvironmentVariableIsSet("AULA_COMO_EN_USO")) {
            QSKIP("AULA_COMO_EN_USO=1 para medir");
        }
        auto hitches = new Hitches(qApp);
        const auto cleanup = qScopeGuard([&] {
            delete hitches;
            QSettings().setValue("revision/ortografia", false);
        });
        QSettings().setValue("revision/ortografia", true);
        m_window->resize(1511, 890);
        m_window->raise(); m_window->activateWindow();
        openProject();
        auto cork = m_editor->findChild<CorkPage*>();
        const auto round = [&](const QString& _name, BoardView* view, const std::function<void(QPointF, QPointF, int)>& _send, int _count, int _every) {
            hitches->forget();
            const QPointF local = view->viewport()->mapTo(m_window, view->viewport()->rect().center());
            const QPointF global = m_window->mapToGlobal(local);
            Film::instance().start(m_window, false);
            std::thread fingers([&] {
                for (int i = 0; i < _count; ++i) { _send(local, global, i); std::this_thread::sleep_for(std::chrono::milliseconds(_every)); }
            });
            QEventLoop loop; QTimer::singleShot(int(_count * _every * 1.25) + 500, Qt::PreciseTimer, &loop, &QEventLoop::quit); loop.exec();
            fingers.join();
            QVector<qreal> work;
            for (const auto& frame : Film::instance().stop()) {
                work << frame.work;
            }
            std::sort(work.begin(), work.end());
            const auto at = [](const QVector<qreal>& v, qreal q) { return v.isEmpty() ? 0 : v.at(std::min<int>(v.size() - 1, int(v.size() * q))); };
            qInfo().noquote() << QStringLiteral("%1: %2 cuadros; trabajo mediana %3, p95 %4, peor %5 ms; más de 16,7: %6; bitácora: %7 tirones, el peor %8 ms")
                                     .arg(_name).arg(work.size()).arg(at(work, .5), 0, 'f', 1).arg(at(work, .95), 0, 'f', 1).arg(at(work, 1), 0, 'f', 1)
                                     .arg(std::count_if(work.cbegin(), work.cend(), [](qreal _w) { return _w > 16.7; }))
                                     .arg(hitches->seen().count).arg(hitches->seen().worst);
        };
        auto handle = m_window->windowHandle();
        const auto pad = QPointingDevice::primaryPointingDevice();
        const auto pinch = [&](QPointF l, QPointF g, int i) {
            const qreal v = (i / 90) % 2 ? -0.04 : 0.042;
            QWindowSystemInterface::handleGestureEventWithRealValue(handle, 0, pad, Qt::ZoomNativeGesture, v, l, g);
        };
        const auto scroll = [&](QPointF l, QPointF g, int i) {
            const int s = (i / 60) % 2 ? -14 : 14;
            QWindowSystemInterface::handleWheelEvent(handle, 0, l, g, QPoint(s, s), QPoint(s, s) * 4, Qt::NoModifier, Qt::ScrollUpdate, Qt::MouseEventSynthesizedBySystem);
        };
        for (int k = 0; k < 2; ++k) {
            rail(SideRail::Cork)->click();
            const QString n = k ? "otra vez " : "primera ";
            round(n + "pellizco", cork->view(), pinch, 360, 8);
            round(n + "pasear", cork->view(), scroll, 360, 8);
            rail(SideRail::Cork)->click();
            settle(500);
        }
        m_window->showProjects();
        settle(1500);
        auto view = dynamic_cast<BoardView*>(m_window->findChild<ProjectsView*>()->findChild<QGraphicsView*>());
        round("tapete pellizco", view, pinch, 360, 8);
        round("tapete pasear", view, scroll, 360, 8);
    }
    void theCorkFollowsThePinch()
    {
        QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)); // la de las pruebas
        for (const bool again : { false, true }) {
            openProject();
            auto cork = m_editor->findChild<CorkPage*>();
            const auto notes = [cork](bool _seen) {
                QList<CorkNote*> all;
                const QRectF seen = cork->view()->mapToScene(cork->view()->viewport()->rect()).boundingRect();
                for (auto item : cork->view()->scene()->items()) {
                    if (item->type() == CorkNote::Type && (!_seen || item->sceneBoundingRect().intersects(seen))) {
                        all << static_cast<CorkNote*>(item);
                    }
                }
                return all;
            };
            const auto missing = [&](bool _sharp) {
                const qreal device = cork->view()->zoom() * m_window->devicePixelRatioF();
                QStringList left;
                for (auto note : notes(true)) {
                    if (_sharp ? !note->isSharp(device) : !note->showsSomething()) {
                        left << QString::number(int(note->kind()));
                    }
                }
                return left;
            };
            const auto wait = [&](bool _sharp, QString* _last) {
                QElapsedTimer clock;
                clock.start();
                for (QStringList left = missing(_sharp); !left.isEmpty() && clock.elapsed() < 6000; left = missing(_sharp)) {
                    *_last = left.join(' ');
                    QTest::qWait(4);
                }
                if (clock.elapsed() >= 6000) {
                    const qreal device = cork->view()->zoom() * m_window->devicePixelRatioF();
                    for (auto note : notes(true)) {
                        if (!note->isSharp(device)) {
                            qInfo().noquote() << "atorado:" << int(note->kind()) << note->item().file << note->state() << device;
                        }
                    }
                }
                return clock.elapsed();
            };
            QString last;
            openCork();
            QTRY_VERIFY(cork->isVisible() && cork->hasProject());
            const qint64 shown = wait(false, &last);
            const qint64 sharp = shown + wait(true, &last);
            qInfo().noquote() << (again ? "corcho otra vez:" : "corcho en frío:") << "se ve todo a los" << shown << "ms, nítido a los" << sharp << "(último: tipo" << last << ")";
            settle(900);
            auto view = cork->view();
            QList<QPointF> targets;
            for (auto kind : { CorkBoard::Kind::Page, CorkBoard::Kind::Photo, CorkBoard::Kind::Credential, CorkBoard::Kind::PostIt }) {
                for (auto note : notes(false)) {
                    if (note->kind() == kind) {
                        targets << note->sceneBoundingRect().center();
                        break;
                    }
                }
            }
            QVector<qreal> work;
            QVector<qint64> until;
            for (const int kSteps : { 40, 9 }) { // despacio y de un tirón
            for (const QPointF& target : std::as_const(targets)) {
                const qreal from = view->zoom(), to = view->maxZoom();
                Film::instance().start(m_window, false);
                for (int i = 1; i <= kSteps; ++i) {
                    view->setView(target, from * std::pow(to / from, i / qreal(kSteps)));
                    QTest::qWait(16);
                }
                for (const auto& frame : Film::instance().stop()) {
                    work << frame.work;
                }
                last.clear();
                until << wait(true, &last);
                qInfo().noquote() << "  en" << kSteps << "pasos, de" << from << "a" << to << "nítido" << until.last() << "ms después; último, tipo" << last;
                if (targets.indexOf(target) == 0) {
                    keep(QStringLiteral("pellizco-%1").arg(again));
                }
                settle(300);
                view->setView(target, from);
                settle(500);
            }
            }
            std::sort(work.begin(), work.end());
            const int late = int(std::count_if(work.cbegin(), work.cend(), [](qreal _w) { return _w > 16.7; }));
            const qint64 slowest = until.isEmpty() ? 0 : *std::max_element(until.cbegin(), until.cend());
            qInfo().noquote() << QStringLiteral("pellizco: %1 cuadros, mediana %2, p95 %3, peor %4 ms, tarde %5; nítido, lo más, a los %6 ms")
                                     .arg(work.size()).arg(work.value(work.size() / 2), 0, 'f', 1).arg(work.value(work.size() * 95 / 100), 0, 'f', 1)
                                     .arg(work.isEmpty() ? 0 : work.last(), 0, 'f', 1).arg(late).arg(slowest);
            if (!qEnvironmentVariableIsSet("AULA_SOLO_MEDIR")) {
                QVERIFY2(slowest < 600, "lo que se ve tarda en quedar nítido");
                QVERIFY2(late <= work.size() / 10, "el pellizco se traba");
            }
            rail(SideRail::Cork)->click();
            settle(600);
            m_window->showProjects();
            settle(900);
        }
    }

    /** Lo mismo en el tapete de los proyectos: acercarse de un tirón a una carpeta y que quede nítida enseguida. */
    void theMatFollowsThePinch()
    {
        m_window->showProjects();
        settle(1500);
        auto projects = m_window->findChild<ProjectsView*>();
        auto view = dynamic_cast<BoardView*>(projects->findChild<QGraphicsView*>());
        QTest::qWait(5000); // sin nada que hacer, las medidas de más cerca se dejan dibujadas (`FolderArt::ahead`)
        QElapsedTimer drawing;
        drawing.start();
        FolderArt::waitForCache();
        qInfo() << "medidas de cerca, dibujadas en" << drawing.elapsed() << "ms más";
        qint64 blurry = 0;
        const qreal from = view->zoom();
        const QPointF back = view->mapToScene(view->viewport()->rect().center());
        qint64 slowest = 0;
        QVector<qreal> work;
        for (const auto item : projects->quoteNote()->scene()->items()) {
            if (work.size() > 400) {
                break;
            }
            Film::instance().start(m_window, false);
            for (int i = 1; i <= 9; ++i) {
                view->setView(item->sceneBoundingRect().center(), from * std::pow(3.0, i / 9.0));
                QTest::qWait(16);
            }
            QElapsedTimer clock;
            clock.start();
            QString last;
            const auto soft = [&] { // la que se ve se queda corta
                const qreal device = projects->viewCm() * m_window->devicePixelRatioF();
                const QRectF seen = view->mapToScene(view->viewport()->rect()).boundingRect();
                for (auto one : view->scene()->items(seen)) {
                    if (auto paper = dynamic_cast<MatPaper*>(one); paper && paper->isVisible() && paper->lookScale() < device * 0.98) {
                        return true;
                    }
                }
                return false;
            };
            qint64 soon = 0;
            while (projects->settling() && clock.elapsed() < 5000) {
                last = projects->settlingWhy();
                if (soft()) {
                    soon = clock.elapsed();
                }
                QTest::qWait(2);
            }
            const qint64 took = clock.elapsed();
            for (const auto& frame : Film::instance().stop()) {
                work << frame.work;
            }
            slowest = std::max(slowest, took);
            qInfo().noquote() << "tapete: se deja de ver borroso a los" << soon << "ms; a su medida exacta a los" << took << "(último:" << last << ")";
            blurry = std::max(blurry, soon);
            view->setView(back, from);
            settle(700);
        }
        std::sort(work.begin(), work.end());
        const int late = int(std::count_if(work.cbegin(), work.cend(), [](qreal _w) { return _w > 16.7; }));
        qInfo().noquote() << QStringLiteral("tapete: %1 cuadros, mediana %2, p95 %3, peor %4 ms, tarde %5").arg(work.size()).arg(work.value(work.size() / 2), 0, 'f', 1)
                                 .arg(work.value(work.size() * 95 / 100), 0, 'f', 1).arg(work.last(), 0, 'f', 1).arg(late);
        if (!qEnvironmentVariableIsSet("AULA_SOLO_MEDIR")) {
            QVERIFY2(late <= work.size() / 20, "el tapete se traba al acercarse"); // 60 cuadros por segundo
            QVERIFY2(blurry < 200, "las carpetas se ven borrosas al acercarse");
            QVERIFY2(slowest < 900, "las carpetas tardan en quedar nítidas");
        }
    }

    void theCork()
    {
        openProject();
        m_editor->setDocumentsVisible(false); // con una tarjeta abierta, preparar el corcho espera
        auto cork = m_editor->findChild<CorkPage*>();
        auto button = rail(SideRail::Cork);
        const auto click = [button] { button->click(); };
        // Al abrir el proyecto el corcho se fue preparando: cuando baja, sus fotos ya están (el autor, 22-dic).
        settle(2500);
        int photos = 0, blank = 0;
        const auto count = [&] {
            photos = blank = 0;
            for (auto item : cork->view()->scene()->items()) {
                if (auto note = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr;
                    note && note->item().kind == CorkBoard::Kind::Photo) {
                    ++photos;
                    // Las que se van a ver: lo que queda fuera de la vista se lee al llegar a ello.
                    blank += note->photoWidth() == 0
                        && cork->view()->mapToScene(cork->view()->viewport()->rect()).boundingRect().intersects(note->sceneBoundingRect());
                }
            }
        };
        count();
        // Con cientos de fotos nunca vistas, leerlas todas toma un poco más.
        QElapsedTimer reading;
        reading.start();
        while (photos > 60 && blank > 0 && reading.elapsed() < 5000) {
            settle(200);
            count();
        }
        qInfo() << "las fotos terminaron de leerse a los" << 2500 + reading.elapsed() << "ms";
        qInfo() << "antes de abrir el corcho:" << photos << "fotos," << blank << "sin leer, zoom" << cork->view()->zoom();
        QVERIFY2(photos > 0, qPrintable(QStringLiteral("proyecto %1, texturas listas %2, ocupado %3, papeles %4, bytes en el archivo %5")
                                            .arg(m_editor->project().path()).arg(cork->texturesAreReady()).arg(cork->isBusy && cork->isBusy())
                                            .arg(cork->board().items.size())
                                            .arg(QFileInfo(m_editor->project().documentPath(CorkBoard::kFile)).size())));
        QCOMPARE(blank, 0);
        // La primera vez, con todo por cargar: solo se mide.
        auto& film = Film::instance();
        film.start(m_window, false);
        click();
        settle(1800);
        const auto first = Film::judge("corcho", film.stop(), {});
        qInfo() << "zoom ya abierto" << cork->view()->zoom();
        qInfo() << "corcho, la primera vez: el peor cuadro" << first.worst << "ms, tarde" << first.late;
        settle(900);
        keep("corcho");
        QVERIFY(first.worst < 120);
        click();
        settle();
        // Baja recorriendo la ventana entera: por cada lugar pasan orillas y papeles, así que lo que «va y
        // vuelve» y lo que cambia de un cuadro a otro es el movimiento mismo (medido:
        // de 2 a 5 % y 30 %). Un destello de verdad, con la ventana entera, pasaría de la mitad.
        m_blink = 0.12;
        shoot("corcho abre", click, click, 0.4);
        // Con cientos de papeles, un solo paso del corcho cambia más de la mitad de los puntos: es que se mueve, no que brinque (filmado, 23-dic).
        shoot("corcho cierra", click, click, cork->board().items.size() > 300 ? 0.6 : 0.4);
        m_blink = 0.003;
        if (!cork->isVisible()) {
            click();
            settle(1200);
        }
        QVERIFY(cork->isVisible());
        cork->setDrawerOpen(false);
        settle();
        shoot("menu de hojas abre", [cork] { cork->setDrawerOpen(true); }, [cork] { cork->setDrawerOpen(false); });
        shoot("menu de hojas cierra", [cork] { cork->setDrawerOpen(false); }, [cork] { cork->setDrawerOpen(true); });
        click();
        settle();
    }
};

int main(int argc, char** argv)
{
    QCoreApplication::setOrganizationName("PruebaAula");
    // Cada toma puede correr en su propio proceso, a la vez que otras, sin pisarse los ajustes.
    QCoreApplication::setApplicationName("PruebaFluidez" + qEnvironmentVariable("AULA_PRUEBA"));
    QApplication::setAttribute(Qt::AA_DontShowIconsInMenus);
    FilmApplication app(argc, argv);
    Theme::loadFonts();
    Motion::install();
    QApplication::setFont(Theme::font(Theme::FontRole::Body2));
    QApplication::setStyle(new AppStyle);
    app.setStyleSheet(Theme::styleSheet());
    TestFluidity test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_fluidity.moc"
