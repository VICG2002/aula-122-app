#include "main_window.h"

#include <QLineEdit>
#include "app/settings_history.h"
#include "theme/motion.h"
#include "project_flight.h"
#include "window_chrome.h"
#include "window_drag.h"

#include <functional>
#include <memory>

#include <QActionGroup>

#include "app/fault_report.h"
#include "app/fault_sender.h"
#include "app/updates.h"
#include "app/preferences.h"
#include "app/settings_dialog.h"
#include "editor/page_editor.h"
#include "import/importer.h"
#include "projects/create_project_dialog.h"
#include "projects/projects_view.h"
#include "projects/recent_projects.h"
#include "storage/backups.h"
#include "storage/cloud.h"
#include "storage/project_folder.h"
#include "theme/desk.h"
#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/theme.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include "theme/widgets.h"
#include <QCryptographicHash>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>
#include <QFileDialog>
#include <QMenuBar>
#include <QElapsedTimer>
#include <QMessageBox>
#include <QShortcut>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QThreadPool>
#include <QTimer>
#include <QStandardPaths>

namespace {
/** El logo que abre Ajustes en la pantalla de proyectos: de ahí sale la hoja. */
QRect settingsButtonRect(QWidget* _projects, const char* _name = "botonAjustes")
{
    if (auto button = _projects->findChild<QWidget*>(_name); button && button->isVisible()) {
        return QRect(button->mapTo(_projects, QPoint()), button->size());
    }
    return QRect(_projects->rect().bottomRight() - QPoint(80, 80), QSize(58, 58));
}
} // namespace

MainWindow::MainWindow(QWidget* _parent)
    : QMainWindow(_parent)
    , m_stack(new QStackedWidget(this))
    , m_projects(new ProjectsView(this))
    , m_editor(new PageEditor(this))
{
    WindowChrome::prepare(this);
    WindowDrag::install(this);
    // La pantalla de proyectos es solo el tapete (el autor, 21-dic): sin el panel izquierdo de STARC;
    // la frase va en un post-it y el logo, que abre Ajustes, abajo a la derecha.
    m_stack->addWidget(m_projects);
    m_stack->addWidget(m_editor);
    setCentralWidget(m_stack);

    connect(m_projects, &ProjectsView::settingsPressed, this, &MainWindow::showSettings);
    connect(m_projects, &ProjectsView::createProjectPressed, this, &MainWindow::createProject);
    connect(m_projects, &ProjectsView::importPressed, this, &MainWindow::importFile);
    connect(m_projects, &ProjectsView::projectOpenRequested, this, &MainWindow::openFolder);
    m_sheet = new PageSheet(m_projects);
    m_sheet->lookBehind = [this] {
        // Lo que tapa la hoja, sin ella. No se pinta nada entre esconderla y volverla a mostrar.
        m_sheet->hide();
        const QPixmap look = m_projects->grab();
        m_sheet->show();
        return look;
    };
    m_projects->installEventFilter(this); // la hoja mide lo que la pantalla
    connect(m_sheet, &PageSheet::closeRequested, this, [this] {
        closeCreate();
        closeSettings();
        closeUpdate();
    });
    connect(m_editor, &PageEditor::settingsRequested, this, &MainWindow::showSettings);
    connect(m_editor, &PageEditor::pageLeft, this, [this](QWidget* _page) {
        if (m_update && _page == m_update) {
            m_update->deleteLater();
            m_update = nullptr;
        }
        if (m_settings && _page == m_settings) {
            m_settings->done(0); // guarda lo que se quedó a medio escribir
            m_settings->deleteLater();
            m_settings = nullptr;
            m_spareTimer->start(1200);
        }
    });
    m_spareTimer = new QTimer(this);
    m_spareTimer->setSingleShot(true);
    connect(m_spareTimer, &QTimer::timeout, this, &MainWindow::prepareSettings);
    connect(m_editor, &PageEditor::screensPrepared, m_spareTimer, [this] { m_spareTimer->start(600); });
    qApp->installEventFilter(this); // para saber si alguien está tocando algo
    connect(m_editor, &PageEditor::backRequested, this, &MainWindow::showProjects);
    connect(m_editor, &PageEditor::documentsVisibilityChanged, this, &MainWindow::updateActions);
    connect(m_editor, &PageEditor::documentChanged, this, [this] {
        updateTitle();
        updateActions();
    });
    connect(Theme::instance(), &Theme::changed, this,
            [] { qApp->setStyleSheet(Theme::styleSheet()); });
    // La letra de los menús va con el vidrio, claro u oscuro. Solo si eso cambió: poner la hoja de estilo
    // de toda la app cuesta, y los deslizadores del vidrio avisan en cada paso.
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, [light = Glass::settings().light]() mutable {
        if (light != Glass::settings().light) {
            light = Glass::settings().light;
            qApp->setStyleSheet(Theme::styleSheet());
        }
    });

    m_patience = new QTimer(this);
    m_patience->setSingleShot(true);
    connect(m_patience, &QTimer::timeout, this, [this] {
        failOpening(tr("iCloud no responde y el proyecto no está completo en la Mac. Inténtalo en un momento."));
    });

    SettingsHistory::instance(); // desde ahora anota la mesa y el vidrio
    buildMenus();

    // Con menos, los menús de la izquierda ya no caben uno sobre otro sin tocarse.
    // La ventana más chica en que cabe todo; con los widgets grandes, crece con ellos.
    const auto smallest = [this] {
        const qreal more = std::max<qreal>(1, Widgets::factor());
        setMinimumSize(qRound(720 * more), qRound(640 * more));
    };
    smallest();
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, smallest);
    QSettings settings;
    if (!restoreGeometry(settings.value("ventana/geometria").toByteArray())) {
        resize(1280, 800);
    }
    showProjects();
    // La mesa de los documentos, lista antes de abrir el primero; después del tapete y las carpetas.
    QTimer::singleShot(900, this, [this] { Desk::instance()->prepare(this); });
}

bool MainWindow::openProject(const QString& _path, bool _backedUp)
{
    m_opening.clear();
    m_patience->stop();
    const ProjectFolder project(_path);
    if (!project.isValid()) {
        QMessageBox::warning(this, tr("Abrir proyecto"),
                             tr("«%1» no es un proyecto de Aula 122: le falta %2.")
                                 .arg(_path, ProjectFolder::kProjectFile));
        return false;
    }
    if (!readyToLeave()) {
        return false;
    }
    if (m_flight && m_flight->returning()) {
        delete m_flight;
    }
    // La capa va encima desde antes de cambiar de pantalla, con lo que se estaba viendo.
    if (!m_flight && m_stack->isVisible()) {
        const bool leaving = m_stack->currentWidget() == m_projects;
        const auto folder = leaving ? m_projects->folderLook(_path) : ProjectsView::FolderLook();
        m_flight = new ProjectFlight(m_stack, leaving ? projectsLook(_path) : m_editor->grab());
        m_flight->setFolder(folder.look, folder.at, folder.body);
    }
    QString error;
    if (!m_editor->open(project, &error, _backedUp)) {
        if (m_flight) {
            m_flight->cancel();
        }
        QMessageBox::warning(this, tr("Abrir proyecto"), error);
        return false;
    }
    m_sheet->hideNow();
    if (m_update) { // se fue con la hoja; volverá a salir en la próxima revisión
        m_update->deleteLater();
        m_update = nullptr;
    }
    RecentProjects::touch(project.path());
    m_stack->setCurrentWidget(m_editor);
    m_editor->focusWriter();
    updateTitle();
    updateActions();
    if (m_flight) {
        m_flight->raise();
        // En la próxima vuelta, con las hojas y los menús ya en su lugar.
        QTimer::singleShot(0, m_flight, [this] { m_flight->openInto(m_editor, [this] { return m_editor->pageRect(); }); });
    }
    return true;
}

QPixmap MainWindow::projectsLook(const QString& _path)
{
    m_projects->setFolderHidden(_path, true);
    const QPixmap look = m_projects->grab();
    m_projects->setFolderHidden(_path, false);
    return look;
}

void MainWindow::openFolder(const QString& _path)
{
    if (m_flight && m_flight->returning()) {
        delete m_flight;
    }
    if (m_flight || !m_opening.isEmpty()) {
        return; // ya va en camino
    }
    if (m_editor->hasProject() && !readyToLeave()) {
        return;
    }
    if (m_stack->isVisible()) {
        const bool fromProjects = m_stack->currentWidget() == m_projects;
        const auto folder = fromProjects ? m_projects->folderLook(_path) : ProjectsView::FolderLook();
        m_flight = new ProjectFlight(m_stack, fromProjects ? projectsLook(_path) : m_editor->grab());
        m_flight->setFolder(folder.look, folder.at, folder.body);
        m_flight->setSharper(folder.cm, folder.draw);
    }
    m_opening = _path;
    // Dos cosas a la vez: la carpeta sube, y en otros hilos se baja lo que esté solo en iCloud y se hace la copia de
    // seguridad. El proyecto no se abre hasta que las dos terminan: en este hilo nunca se espera a un archivo.
    struct Steps {
        bool lifted = false;
        bool loaded = false;
    };
    auto steps = std::make_shared<Steps>();
    const auto go = [this, _path, steps] {
        if (!steps->lifted || !steps->loaded || m_opening != _path) {
            return; // falta la otra mitad, o ya se fue a otra parte
        }
        if (m_flight) {
            m_flight->setNote({});
        }
        if (!openProject(_path, true) && m_flight) {
            m_flight->cancel();
        }
    };
    m_patience->start(s_patienceMs);
    m_fetch = Cloud::fetch(_path, this);
    QElapsedTimer since;
    since.start();
    m_fetch->progress = [this, since](int _ready, int _total) {
        m_patience->start(s_patienceMs); // va llegando
        // Si es cosa de un momento, no se dice nada.
        if (m_flight && _ready < _total && (_ready == 0 ? _total > 12 : since.elapsed() > 500)) {
            m_flight->setNote(tr("Bajando de iCloud: %1 de %2 · Esc para dejarlo").arg(_ready).arg(_total));
        }
    };
    m_fetch->done = [this, _path, steps, go](const QStringList& _failed) {
        if (m_opening != _path) {
            return;
        }
        if (!_failed.isEmpty()) {
            failOpening(tr("No se pudo bajar el proyecto de iCloud. Sigue a salvo allá: revisa tu internet."));
            return;
        }
        m_editor->prepareToOpen(ProjectFolder(_path)); // el guion, a pedacitos mientras la carpeta sube
        // La copia puede tardar si también hay fotos que bajar; se dice, y tampoco se espera para siempre.
        m_patience->start(3 * s_patienceMs);
        const auto loaded = [steps, go] {
            steps->loaded = true;
            go();
        };
        if (!Preferences::flag(Preferences::Flag::Backups)) {
            loaded();
            return;
        }
        Cloud::pool()->start([_path, loaded, self = QPointer<MainWindow>(this), folder = Preferences::backupsFolder(),
                              keep = Preferences::backupsCount()] {
            QString error;
            if (Backups::make(_path, folder, keep, &error).isEmpty()) {
                qWarning("No se pudo hacer la copia de seguridad: %s", qUtf8Printable(error));
            }
            QMetaObject::invokeMethod(qApp, [self, loaded] {
                if (self) {
                    loaded();
                }
            }, Qt::QueuedConnection);
        });
    };
    const auto lifted = [this, _path, steps, go] {
        if (m_opening != _path) {
            return;
        }
        if (!ProjectFolder(_path).isValid()) {
            // La carpeta subió y no hay qué abrir: regresa a su lugar y lo dice.
            failOpening(QFileInfo(_path).isDir() ? tr("Esa carpeta no tiene un proyecto de Aula 122.")
                                                 : tr("No se encuentra la carpeta «%1».").arg(QFileInfo(_path).fileName()));
            return;
        }
        steps->lifted = true;
        go();
    };
    if (!m_flight) {
        lifted();
        return;
    }
    auto leave = new QShortcut(Qt::Key_Escape, m_flight);
    connect(leave, &QShortcut::activated, this, &MainWindow::stopOpening);
    // Si la ventana cambia de tamaño a medio vuelo, la capa se quita: se abre sin ella, en cuanto esté todo.
    connect(m_flight, &QObject::destroyed, this, lifted);
    m_flight->lift(lifted);
}

void MainWindow::failOpening(const QString& _why)
{
    qWarning("No se abrió el proyecto: %s", qUtf8Printable(_why));
    stopOpening();
    Motion::toast(this, _why, true);
}

MainWindow::~MainWindow()
{
    // Cerrar con una carpeta todavía en camino: que al deshacerse no intente abrir nada (cierre inesperado del 22-dic).
    stopOpening();
    delete m_flight;
}

void MainWindow::stopOpening()
{
    if (m_opening.isEmpty()) {
        return;
    }
    m_opening.clear();
    m_editor->dropPrepared();
    m_patience->stop();
    if (m_fetch) {
        m_fetch->cancel();
    }
    if (m_flight) {
        m_flight->setNote({});
        m_flight->cancel();
    }
}

void MainWindow::showEvent(QShowEvent* _event)
{
    QMainWindow::showEvent(_event);
    WindowChrome::hideTitle(this);
}

void MainWindow::changeEvent(QEvent* _event)
{
    QMainWindow::changeEvent(_event);
    if (_event->type() == QEvent::WindowStateChange) {
        WindowChrome::hideTitle(this);
    }
}

void MainWindow::closeEvent(QCloseEvent* _event)
{
    if (!readyToLeave()) {
        _event->ignore();
        return;
    }
    stopOpening();
    m_editor->closeProject(); // con su copia de seguridad
    QSettings settings;
    settings.setValue("ventana/geometria", saveGeometry());
    _event->accept();
}

bool MainWindow::readyToLeave()
{
    // Lo escrito en un campo (título, autor) se guarda al perder el foco.
    if (QWidget* field = QApplication::focusWidget(); field && m_editor->isAncestorOf(field)) {
        field->clearFocus();
    }
    if (m_editor->saveAll()) {
        return true;
    }
    const QStringList rescued = m_editor->rescued();
    const QString where = rescued.isEmpty()
        ? tr("Tampoco se pudo hacer una copia: si sigues, se pierden los últimos cambios.")
        : tr("Lo escrito quedó a salvo en:\n%1").arg(rescued.join('\n'));
    return QMessageBox::warning(this, tr("No se pudo guardar"),
                                tr("No se pudo guardar el texto en el proyecto.\n\n%1").arg(where),
                                QMessageBox::Cancel | QMessageBox::Ignore, QMessageBox::Cancel)
        == QMessageBox::Ignore;
}

void MainWindow::buildMenus()
{
    // macOS pone "Acerca de" en el menú de la app por su papel, no por el menú donde se agrega.
    auto help = new QMenu(this);
    auto about = help->addAction(tr("Acerca de Aula 122"), this, [this] {
        QMessageBox::about(this, tr("Aula 122"),
                           tr("<b>Aula 122</b> %1<br>Escritura de guion, novela y poesía sobre "
                              "archivos .md.<br>Diez50 · GPLv3, heredada de STARC.")
                               .arg(QApplication::applicationVersion()));
    });
    about->setMenuRole(QAction::AboutRole);
    // "Ajustes…" (⌘,) va al menú de la app, como en todo programa de Mac.
    auto preferences = help->addAction(tr("Ajustes…"), QKeySequence::Preferences, this,
                                       &MainWindow::showSettings);
    preferences->setMenuRole(QAction::PreferencesRole);

    // --- Archivo
    auto file = menuBar()->addMenu(tr("Archivo"));
    file->addAction(tr("Nuevo proyecto…"), QKeySequence::New, this, &MainWindow::createProject);
    file->addAction(tr("Abrir proyecto…"), QKeySequence::Open, this,
                    &MainWindow::chooseProjectToOpen);
    m_recentMenu = file->addMenu(tr("Abrir reciente"));
    connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::fillRecentMenu);
    file->addAction(tr("Importar…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I), this,
                    &MainWindow::importFile);
    file->addSeparator();
    m_projectActions.append(file->addAction(tr("Nuevo documento…"),
                                            QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), this,
                                            [this] { m_editor->newDocument(); }));
    m_projectActions.append(file->addAction(tr("Añadir PDF al proyecto…"), this, [this] { m_editor->importPdf(); }));
    m_projectActions.append(file->addAction(tr("Nueva versión del documento…"),
                                            QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N), this,
                                            [this] { m_editor->addVersion(); }));
    m_projectActions.append(file->addAction(tr("Cambiar nombre del documento…"), this,
                                            [this] { m_editor->renameCurrentDocument(); }));
    m_projectActions.append(file->addAction(tr("Quitar documento del proyecto…"), this,
                                            [this] { m_editor->removeCurrentDocument(); }));
    file->addSeparator();
    m_projectActions.append(file->addAction(tr("Guardar"), QKeySequence::Save, this,
                                            [this] { m_editor->saveAll(); }));
    auto exportMenu = file->addMenu(tr("Exportar"));
    m_projectActions.append(exportMenu->addAction(tr("Exportar…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E),
                                                  this, [this] { m_editor->exportWithLastFormat(); }));
    exportMenu->addSeparator();
    m_projectActions.append(exportMenu->addAction(tr("PDF…"), this,
                                                  [this] { m_editor->exportDocument(Exporter::Format::Pdf); }));
    m_projectActions.append(exportMenu->addAction(tr("Word (.docx)…"), this,
                                                  [this] { m_editor->exportDocument(Exporter::Format::Word); }));
    m_screenplayActions.append(exportMenu->addAction(tr("Fountain…"), this,
                                                     [this] { m_editor->exportDocument(Exporter::Format::Fountain); }));
    m_projectActions.append(exportMenu->addAction(tr("Markdown (.md)…"), this,
                                                  [this] { m_editor->exportDocument(Exporter::Format::Markdown); }));
    m_projectActions.append(file->addAction(tr("Mostrar en Finder"),
                                            QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R), this,
                                            &MainWindow::revealInFinder));
    file->addSeparator();
    m_projectActions.append(file->addAction(tr("Cerrar proyecto"), QKeySequence::Close, this,
                                            &MainWindow::showProjects));

    // --- Edición: los atajos los atiende el propio texto cuando tiene el foco; el menú sirve
    // para verlos y para usarlos con el ratón.
    auto edit = menuBar()->addMenu(tr("Edición"));
    // Deshacer sirve en todas partes, también en los proyectos y en Ajustes.
    edit->addAction(tr("Deshacer"), QKeySequence::Undo, this, [this] { travel(true); });
    edit->addAction(tr("Rehacer"), QKeySequence::Redo, this, [this] { travel(false); });
    edit->addSeparator();
    m_projectActions.append(
        edit->addAction(tr("Cortar"), QKeySequence::Cut, this, [this] { m_editor->cut(); }));
    m_projectActions.append(
        edit->addAction(tr("Copiar"), QKeySequence::Copy, this, [this] { m_editor->copy(); }));
    m_projectActions.append(
        edit->addAction(tr("Pegar"), QKeySequence::Paste, this, [this] { m_editor->paste(); }));
    m_projectActions.append(edit->addAction(tr("Seleccionar todo"), QKeySequence::SelectAll, this,
                                            [this] { m_editor->selectAll(); }));
    edit->addSeparator();
    m_projectActions.append(edit->addAction(tr("Buscar…"), QKeySequence::Find, this,
                                            [this] { m_editor->startSearch(); }));
    m_projectActions.append(edit->addAction(tr("Buscar siguiente"), QKeySequence::FindNext, this,
                                            [this] { m_editor->findText(false); }));
    m_projectActions.append(edit->addAction(tr("Buscar anterior"), QKeySequence::FindPrevious,
                                            this, [this] { m_editor->findText(true); }));

    // --- Ver
    auto view = menuBar()->addMenu(tr("Ver"));
    m_toggleDocuments = view->addAction(tr("Mostrar documentos"));
    m_toggleDocuments->setCheckable(true);
    m_toggleDocuments->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_1));
    connect(m_toggleDocuments, &QAction::toggled, this,
            [this](bool _on) { m_editor->setDocumentsVisible(_on); });
    m_projectActions.append(m_toggleDocuments);
    m_projectActions.append(view->addAction(tr("Documento anterior"),
                                            QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Up), this,
                                            [this] { m_editor->previousDocument(); }));
    m_projectActions.append(view->addAction(tr("Documento siguiente"),
                                            QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Down), this,
                                            [this] { m_editor->nextDocument(); }));
    view->addSeparator();
    auto zoomIn = view->addAction(tr("Acercar"), this, [this] { m_editor->zoomIn(); });
    zoomIn->setShortcuts({ QKeySequence::ZoomIn, QKeySequence(Qt::CTRL | Qt::Key_Equal) });
    auto zoomOut = view->addAction(tr("Alejar"), QKeySequence::ZoomOut, this,
                                   [this] { m_editor->zoomOut(); });
    auto actual = view->addAction(tr("Tamaño real"), QKeySequence(Qt::CTRL | Qt::Key_0), this,
                                  [this] { m_editor->zoomActualSize(); });
    auto width = view->addAction(tr("Ajustar al ancho"),
                                 QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_0), this,
                                 [this] { m_editor->zoomToWidth(); });
    m_projectActions << zoomIn << zoomOut << actual << width;
    view->addSeparator();
    auto fullScreen = view->addAction(tr("Pantalla completa"), QKeySequence::FullScreen, this,
                                      [this] { isFullScreen() ? showNormal() : showFullScreen(); });
    Q_UNUSED(fullScreen)
    view->addAction(tr("Proyectos"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P), this,
                    &MainWindow::showProjects);

    // --- Formato. Los atajos de los bloques del guion son los de STARC (⌘ en Mac).
    auto format = menuBar()->addMenu(tr("Formato"));
    m_projectActions.append(format->addAction(tr("Tipografía…"), QKeySequence(Qt::CTRL | Qt::Key_T),
                                              this, [this] { m_editor->chooseFont(); }));
    format->addSeparator();
    // Negrita, itálica y subrayado, en las hojas y en los cuadros de las fichas.
    m_projectActions.append(format->addAction(tr("Negrita"), QKeySequence::Bold, this,
                                              [this] { m_editor->toggleEmphasis(Manuscript::Bold); }));
    m_projectActions.append(format->addAction(tr("Itálica"), QKeySequence::Italic, this,
                                              [this] { m_editor->toggleEmphasis(Manuscript::Italic); }));
    m_projectActions.append(format->addAction(tr("Subrayado"), QKeySequence::Underline, this,
                                              [this] { m_editor->toggleEmphasis(Manuscript::Underline); }));
    format->addSeparator();
    using Manuscript::Block;
    const QList<QPair<Block, int>> blocks = {
        { Block::SceneHeading, Qt::Key_1 }, { Block::Action, Qt::Key_3 },
        { Block::Character, Qt::Key_4 },    { Block::Parenthetical, Qt::Key_5 },
        { Block::Dialogue, Qt::Key_6 },     { Block::Shot, Qt::Key_8 },
        { Block::Transition, Qt::Key_9 },
    };
    auto screenplay = format->addMenu(tr("Guion"));
    for (const auto& [block, key] : blocks) {
        m_screenplayActions.append(screenplay->addAction(
            Manuscript::blockDisplayName(block), QKeySequence(Qt::CTRL | key), this,
            [this, block = block] { m_editor->setBlockType(block); }));
    }
    screenplay->addSeparator();
    auto sceneNumbers = screenplay->addMenu(tr("Número de escena"));
    auto sceneGroup = new QActionGroup(this);
    for (const auto& [value, label] : QList<QPair<QString, QString>>{
             { "izquierda", tr("A la izquierda") },
             { "ambos", tr("A los dos lados") },
             { "ninguno", tr("Sin número") } }) {
        auto action = sceneNumbers->addAction(label, this,
                                              [this, value = value] { m_editor->setSceneNumbers(value); });
        action->setCheckable(true);
        action->setChecked(m_editor->sceneNumbers() == value);
        action->setData(value);
        sceneGroup->addAction(action);
        m_sceneNumberActions.append(action);
    }
    auto titlePage = format->addMenu(tr("Página de título"));
    const QList<QPair<Block, QString>> alignments = {
        { Block::TitleMain, tr("Título de la obra") },
        { Block::TitleLeft, tr("Alinear a la izquierda") },
        { Block::TitleCenter, tr("Centrar") },
        { Block::TitleRight, tr("Alinear a la derecha") },
    };
    // ⌘U es subrayar (como en todos lados); el título de la obra pasa a ⇧⌘U.
    const QList<int> alignKeys = { Qt::SHIFT | Qt::Key_U, Qt::Key_L, Qt::Key_E, Qt::Key_R };
    for (int i = 0; i < alignments.size(); ++i) {
        const auto block = alignments.at(i).first;
        m_titlePageActions.append(titlePage->addAction(
            alignments.at(i).second, QKeySequence(Qt::CTRL | alignKeys.at(i)), this,
            [this, block] { m_editor->setBlockType(block); }));
    }

    // --- Widget: qué iconos llevan las barras flotantes (el autor, 22-dic).
    auto widget = menuBar()->addMenu(tr("Widget"));
    QList<QAction*> icons;
    for (const auto& group : Widgets::groups()) {
        auto menu = widget->addMenu(group.name);
        for (const auto& item : group.items) {
            auto action = menu->addAction(item.name, this, [id = item.id](bool _on) { Widgets::setShown(id, _on); });
            action->setCheckable(true);
            action->setChecked(Widgets::shown(item.id));
            action->setData(item.id);
            icons.append(action);
        }
    }
    widget->addSeparator();
    auto allIcons = widget->addAction(tr("Mostrar todos los iconos"), this, [] { Widgets::showAll(); });
    const auto markIcons = [icons, allIcons] {
        bool all = true;
        for (auto action : icons) {
            action->setChecked(Widgets::shown(action->data().toString()));
            all = all && action->isChecked();
        }
        allIcons->setEnabled(!all);
    };
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, markIcons);
    markIcons();

    // --- Ventana
    auto window = menuBar()->addMenu(tr("Ventana"));
    window->addAction(tr("Minimizar"), QKeySequence(Qt::CTRL | Qt::Key_M), this,
                      &QWidget::showMinimized);
    window->addAction(tr("Zoom"), this,
                      [this] { isMaximized() ? showNormal() : showMaximized(); });

    // --- Ayuda (lleva "Acerca de", que macOS mueve al menú de la app)
    auto helpMenu = menuBar()->addMenu(tr("Ayuda"));
    helpMenu->addAction(about);
    helpMenu->addAction(tr("Qué se puede importar"), this, [this] {
        QMessageBox::information(
            this, tr("Importar"),
            tr("<b>Archivo › Importar… (⇧⌘I)</b> crea un proyecto nuevo a partir de:<br><br>"
               "· STARC (.starc) y KIT Scenarist (.kitsp)<br>"
               "· Word (.docx, .doc), RTF, OpenDocument (.odt) y HTML<br>"
               "· Google Docs: descárgalo como Word (.docx) y luego impórtalo<br>"
               "· Final Draft (.fdx), Fountain, Markdown y texto<br>"
               "· PDF de guion (lee el texto; un PDF escaneado no tiene texto)<br><br>"
               "El archivo original no se toca."));
    });

    helpMenu->addSeparator();
    helpMenu->addAction(tr("Buscar una versión nueva…"), this, [this] { checkUpdates(true); });
    helpMenu->addAction(tr("Reportar un fallo…"), this, [this] { FaultReport::ask(this); });

    // Qt adivina el papel de una acción en macOS por su texto: "Quitar…" lo tomaría por
    // "Quit" y lo pondría en el lugar de Salir (y en ⌘Q). Solo "Acerca de" tiene papel.
    const std::function<void(QMenu*)> noRoles = [&](QMenu* _menu) {
        for (auto action : _menu->actions()) {
            if (action != about && action != preferences) {
                action->setMenuRole(QAction::NoRole);
            }
            if (action->menu()) {
                noRoles(action->menu());
            }
        }
    };
    for (auto action : menuBar()->actions()) {
        if (action->menu()) {
            noRoles(action->menu());
        }
    }

    updateActions();
}

void MainWindow::updateActions()
{
    const bool open = m_editor->hasProject() && m_stack->currentWidget() == m_editor;
    const auto kind = m_editor->documentKind();
    for (auto action : m_projectActions) {
        action->setEnabled(open);
    }
    for (auto action : m_screenplayActions) {
        action->setEnabled(open && kind == Manuscript::Kind::Screenplay);
    }
    for (auto action : m_titlePageActions) {
        action->setEnabled(open && kind == Manuscript::Kind::TitlePage);
    }
    if (m_toggleDocuments) {
        const QSignalBlocker blocker(m_toggleDocuments);
        m_toggleDocuments->setChecked(m_editor->documentsVisible() || !open);
    }
}

void MainWindow::fillRecentMenu()
{
    m_recentMenu->clear();
    const auto paths = RecentProjects::paths();
    for (const auto& path : paths) {
        if (!ProjectFolder::isProject(path)) {
            continue;
        }
        // El título está en la ficha; si solo está en iCloud, el nombre de la carpeta (leerla detendría el menú).
        const bool here = !Cloud::isMissing(QDir(path).filePath(ProjectFolder::kProjectFile));
        m_recentMenu->addAction(here ? ProjectFolder(path).title() : QFileInfo(path).fileName(), this,
                                [this, path] { openFolder(path); });
    }
    if (m_recentMenu->isEmpty()) {
        m_recentMenu->addAction(tr("Sin proyectos recientes"))->setEnabled(false);
    }
}

void MainWindow::revealInFinder()
{
    const QString path = m_editor->project().path();
    if (path.isEmpty()) {
        return;
    }
    // "open -R" selecciona la carpeta en Finder en vez de entrar en ella.
    if (!QProcess::startDetached("open", { "-R", path })) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}

void MainWindow::importFile()
{
    QSettings settings;
    const QString start = settings
                              .value("importar/ubicacion",
                                     QStandardPaths::writableLocation(
                                         QStandardPaths::DocumentsLocation))
                              .toString();
    const QString filePath = QFileDialog::getOpenFileName(this, tr("Importar"), start,
                                                          Importer::fileFilter());
    if (filePath.isEmpty()) {
        return;
    }
    settings.setValue("importar/ubicacion", QFileInfo(filePath).absolutePath());

    const QString parent = RecentProjects::folder();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto result = Importer::importAsProject(filePath, parent);
    QApplication::restoreOverrideCursor();
    if (!result.project.isValid()) {
        QMessageBox::warning(this, tr("Importar"), result.error);
        return;
    }
    openProject(result.project.path());
    if (!result.notes.isEmpty()) {
        QMessageBox::information(this, tr("Importado"), result.notes.join("\n\n"));
    }
}

void MainWindow::showProjects()
{
    if (!readyToLeave()) {
        return;
    }
    const bool leaving = m_stack->currentWidget() == m_editor && m_editor->hasProject() && m_editor->isVisible();
    const QString path = m_editor->project().path();
    const QRectF page = leaving ? m_editor->pageRect() : QRectF();
    stopOpening();
    if (m_flight) {
        delete m_flight;
    }
    if (leaving) {
        m_flight = new ProjectFlight(m_stack, m_editor->grab());
    }
    m_editor->closeProject(true); // su copia de seguridad, en otro hilo
    m_projects->reload();
    m_stack->setCurrentWidget(m_projects);
    updateTitle();
    updateActions();
    if (m_flight) {
        m_flight->raise();
        QTimer::singleShot(0, m_flight, [this, path, page] {
            const auto folder = m_projects->folderLook(path);
            m_flight->setFolder(folder.look, folder.at, folder.body);
            m_flight->closeInto(folder.look.isNull() ? m_projects->grab() : projectsLook(path), page);
        });
    }
    m_spareTimer->start(2500);
}

void MainWindow::createProject()
{
    if (m_stack->currentWidget() != m_projects) {
        showProjects();
    }
    if (m_create) {
        return;
    }
    closeSettings();
    closeUpdate();
    m_create = new CreateProjectDialog(m_sheet);
    connect(m_create, &CreateProjectDialog::cancelled, this, &MainWindow::closeCreate);
    connect(m_create, &CreateProjectDialog::projectCreated, this, [this](const QString& _path) {
        if (openProject(_path)) {
            m_create->deleteLater(); // la hoja ya se fue con el proyecto abierto
            m_create = nullptr;
        } else {
            closeCreate();
        }
    });
    m_sheet->present(m_create, tr("Nuevo proyecto"), settingsButtonRect(m_projects, "botonCrear"), m_sheet->lookBehind());
    // El cursor, cuando lo de adentro ya se ve: escondido no puede tener el foco.
    connect(m_sheet->panel(), &GlassPanel::opened, m_create, &CreateProjectDialog::begin);
}

void MainWindow::closeCreate()
{
    if (!m_create) {
        return;
    }
    m_sheet->dismiss(settingsButtonRect(m_projects, "botonCrear"), m_sheet->lookBehind());
    m_create->deleteLater();
    m_create = nullptr;
}

Updates::Host MainWindow::updatesHost()
{
    return { [this](const Updates::Release& _release) { showUpdate(_release); },
             [this] {
                 return !m_sheet->isOpen() && !m_editor->isScreenOpen() && !m_create && !m_settings && !m_flight && m_opening.isEmpty();
             } };
}

void MainWindow::checkUpdates(bool _asked)
{
    Updates::check(this, updatesHost(), _asked);
}

void MainWindow::watchUpdates()
{
    Updates::watch(this, updatesHost());
}

void MainWindow::showUpdate(const Updates::Release& _release)
{
    if (m_update) {
        return;
    }
    closeCreate();
    closeSettings();
    auto notice = new UpdateNotice(this, _release);
    connect(notice, &UpdateNotice::left, this, &MainWindow::closeUpdate);
    showNotice(notice, tr("Versión nueva"));
}

void MainWindow::askAboutFaults(const QString& _what)
{
    if (m_update) {
        return;
    }
    auto question = new FaultQuestion(this, _what);
    connect(question, &FaultQuestion::left, this, &MainWindow::closeUpdate);
    // Cerrarla sin contestar no es un sí ni un no: se vuelve a preguntar si hay otro cierre, no en cada arranque.
    connect(question, &QObject::destroyed, qApp, [] {
        if (FaultSender::answer() == FaultSender::Answer::NotAsked) {
            FaultSender::collect();
        }
    });
    showNotice(question, tr("Fallos"));
}

void MainWindow::watchFaults()
{
    const bool crashed = FaultReport::crashedLastTime();
    if (crashed) {
        qWarning("La vez pasada Aula se cerró de golpe: hay un informe de macOS");
    }
    const bool handled = FaultSender::watch(this, updatesHost().isFree, [this](const QString& _what) { askAboutFaults(_what); });
    if (crashed && !handled) {
        Motion::toast(this, tr("La vez pasada Aula se cerró de golpe. En Ayuda › Reportar un fallo se guarda qué pasó."), true);
    }
}

void MainWindow::showNotice(QWidget* _notice, const QString& _title)
{
    m_update = _notice;
    if (settingsInEditor()) {
        m_editor->showPage(m_update, _title);
        return;
    }
    m_sheet->present(m_update, _title, settingsButtonRect(m_projects), m_sheet->lookBehind());
}

void MainWindow::closeUpdate()
{
    if (!m_update) {
        return;
    }
    if (!m_sheet->isOpen()) {
        m_editor->closeScreen(); // avisa con pageLeft
        return;
    }
    m_sheet->dismiss(settingsButtonRect(m_projects), m_sheet->lookBehind());
    m_update->deleteLater();
    m_update = nullptr;
}

void MainWindow::chooseProjectToOpen()
{
    const QString start = RecentProjects::folder();
    const QString dir
        = QFileDialog::getExistingDirectory(this, tr("Abrir la carpeta de un proyecto"), start);
    if (!dir.isEmpty()) {
        openFolder(dir);
    }
}

void MainWindow::updateTitle()
{
    if (m_stack->currentWidget() == m_editor && m_editor->project().isValid()) {
        setWindowTitle(QString("%1 — Aula 122").arg(m_editor->project().title()));
    } else {
        setWindowTitle("Aula 122");
    }
}

void MainWindow::showSettings()
{
    if (m_settings) {
        closeSettings(); // el mismo atajo los cierra
        return;
    }
    closeCreate();
    closeUpdate();
    // Casi siempre ya está armado (`prepareSettings`). Si algún ajuste cambió desde entonces, se arma otro.
    SettingsDialog* dialog = nullptr;
    if (m_spareSettings && m_spareKey == settingsKey()) {
        dialog = m_spareSettings;
        m_spareSettings = nullptr;
    } else {
        dropSpareSettings();
        dialog = makeSettings();
    }
    dialog->dressUp(); // si se pidió con los pasos a medias
    m_settings = dialog;
    if (settingsInEditor()) {
        m_editor->showPage(dialog, tr("Ajustes"));
        return;
    }
    m_sheet->present(dialog, tr("Ajustes"), settingsButtonRect(m_projects), m_sheet->lookBehind());
}

bool MainWindow::settingsInEditor() const
{
    return m_stack->currentWidget() == m_editor && m_editor->project().isValid();
}

QString MainWindow::settingsKey() const
{
    // Todo lo que Ajustes muestra: si algo de esto cambia, lo armado ya no sirve. Lo que cambia a cada rato y no se ve ahí
    // (dónde quedó cada carpeta, la vista del corcho, la ventana, en qué documento y en qué renglón se iba) no cuenta.
    QCryptographicHash hash(QCryptographicHash::Md5);
    const QSettings settings;
    for (const QString& key : settings.allKeys()) {
        static const auto apart = { "proyectos/carpetas/", "proyectos/colores/", "proyectos/recientes", "corcho/", "ventana/",
                                    "ultimo-documento/", "lugar-en-documento/", "panel-plegado/", "actualizaciones/revisado",
                                    "actualizaciones/saltada", "fallos/visto" };
        if (std::any_of(apart.begin(), apart.end(), [&key](const char* _one) { return key.startsWith(QLatin1String(_one)); })) {
            continue;
        }
        hash.addData(key.toUtf8());
        const QVariant value = settings.value(key);
        hash.addData(value.canConvert<QByteArray>() ? value.toByteArray() : value.toStringList().join('\n').toUtf8());
    }
    return QString::fromLatin1(hash.result().toHex()) + (settingsInEditor() ? m_editor->project().path() : QString())
        + m_editor->sceneNumbers();
}

void MainWindow::dropSpareSettings()
{
    if (m_spareSettings) {
        m_spareSettings->deleteLater();
        m_spareSettings = nullptr;
    }
}

void MainWindow::prepareSettings()
{
    // Armar Ajustes cuesta unos 50 ms: se hace antes de pedirlo y solo si nadie toca nada (`m_sinceInput`), nunca a medio gesto.
    if (!isVisible() || m_settings || m_create || m_flight || !m_opening.isEmpty() || m_sheet->isOpen()
        || (m_sinceInput.isValid() && m_sinceInput.elapsed() < 900) || QApplication::activePopupWidget()
        || (settingsInEditor() && m_editor->isBusy())) {
        m_spareTimer->start(700);
        return;
    }
    const QString key = settingsKey();
    // Un paso por vuelta, para no detener la ventana de una vez. En su lugar antes de vestirlo: mudarlo ya vestido
    // vuelve a calcular todos sus estilos.
    if (!m_spareSettings || m_spareKey != key) {
        dropSpareSettings();
        m_spareSettings = makeSettings();
        m_spareKey = key;
        m_spareStep = 0;
    } else {
        switch (++m_spareStep) {
        case 1:
            settingsInEditor() ? m_editor->adoptPage(m_spareSettings) : void(m_sheet->adopt(m_spareSettings));
            break;
        case 2:
            m_spareSettings->dressUp();
            break;
        case 3:
            settingsInEditor() ? m_editor->warmPage(m_spareSettings) : m_sheet->warmUp(m_spareSettings);
            return;
        default:
            return; // ya está listo
        }
    }
    m_spareTimer->start(60);
}

SettingsDialog* MainWindow::makeSettings()
{
    auto dialog = new SettingsDialog(m_editor->sceneNumbers(),
                          m_editor->project().isValid() ? m_editor->project().path() : QString(), this, true);
    PageSheet::setIdealSize(dialog, 1120, 760);
    dialog->addShortcuts(menuBar());
    dialog->addFolderLevels();
    connect(dialog, &SettingsDialog::editorSettingsChanged, this, [this] { m_editor->applyPreferences(); });
    connect(dialog, &SettingsDialog::backupRequested, this, [this, dialog] {
        QString error;
        const QString path = m_editor->backupNow(&error);
        dialog->showBackupResult(path, error);
    });
    connect(dialog, &SettingsDialog::relaunchRequested, this, &MainWindow::relaunch);
    connect(dialog, &SettingsDialog::sceneNumbersChanged, this, [this](const QString& _where) {
        m_editor->setSceneNumbers(_where);
        for (auto action : std::as_const(m_sceneNumberActions)) {
            action->setChecked(action->data().toString() == _where);
        }
    });
    connect(dialog, &SettingsDialog::projectsFolderChanged, this, [this] { m_projects->reload(); });
    connect(dialog, &SettingsDialog::matColorChanged, this, [this] {
        m_projects->refreshMat();
        m_sheet->refreshBehind(); // se ve detrás del vidrio
    });
    connect(dialog, &SettingsDialog::authorChanged, this,
            [this](const QString& _author, const QString& _previous) {
                // El autor de Ajustes rige en la página de título de todos los proyectos que no
                // tengan autor propio (autor: en _proyecto.md), no solo en el abierto.
                const QString open = m_editor->project().isValid()
                                         ? QDir::cleanPath(m_editor->project().path())
                                         : QString();
                QStringList failed;
                for (const QString& path : RecentProjects::all()) {
                    const ProjectFolder project(path);
                    if (!project.author().isEmpty()) {
                        continue;
                    }
                    if (QDir::cleanPath(path) == open) {
                        m_editor->applyAuthor(_author, _previous);
                        continue;
                    }
                    QString error;
                    if (!project.setTitlePageAuthor(_author, _previous, &error, true)) {
                        failed.append(project.title());
                    }
                }
                if (!failed.isEmpty()) {
                    QMessageBox::warning(this, tr("Autor"),
                                         tr("No se pudo poner el autor en la página de título de: %1")
                                             .arg(failed.join(", ")));
                }
            });
    connect(dialog, &SettingsDialog::memorySettingsChanged, this,
            [this] { m_editor->refreshMemory(); });
    // Dentro de la hoja de vidrio, no en su propia ventana.
    dialog->setWindowFlags(Qt::Widget);
    dialog->setMinimumSize(0, 0);
    return dialog;
}

void MainWindow::travel(bool _back)
{
    // Un campo que se está escribiendo fuera del editor (el nombre de un proyecto nuevo, el buscador).
    auto line = qobject_cast<QLineEdit*>(QApplication::focusWidget());
    const bool apart = m_settings || m_create || m_stack->currentWidget() != m_editor;
    if (line && apart && (_back ? line->isUndoAvailable() : line->isRedoAvailable())) {
        _back ? line->undo() : line->redo();
        return;
    }
    if (m_settings) {
        QString label, error;
        auto history = SettingsHistory::instance();
        if (!history->can(_back, m_settings)) {
            return;
        }
        const bool done = history->travel(_back, m_settings, &label, &error);
        Motion::toast(this, (done ? _back ? tr("Se deshizo: %1") : tr("Se rehízo: %1") : tr("Ya no se puede cambiar: %1")).arg(label),
                      !done);
        return;
    }
    if (m_create) {
        return;
    }
    if (m_stack->currentWidget() == m_editor) {
        _back ? m_editor->undo() : m_editor->redo();
    } else {
        m_projects->travel(_back);
    }
}

void MainWindow::relaunch()
{
    const QString project = m_editor->project().isValid() ? m_editor->project().path() : QString();
    if (!close()) {
        return; // algo no se pudo guardar: no se cierra
    }
    // Ya está todo guardado y el proyecto cerrado: nadie más escribe en él cuando abra la otra.
    QStringList arguments;
    QDir bundle(QCoreApplication::applicationDirPath());
    if (bundle.cdUp() && bundle.cdUp() && bundle.dirName().endsWith(".app")) {
        arguments << "-n" << bundle.path();
        if (!project.isEmpty()) {
            arguments << "--args" << project;
        }
        QProcess::startDetached("/usr/bin/open", arguments);
    } else {
        QProcess process;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.remove("QT_SCALE_FACTOR"); // el de antes
        process.setProcessEnvironment(environment);
        process.setProgram(QCoreApplication::applicationFilePath());
        process.setArguments(project.isEmpty() ? QStringList() : QStringList { project });
        process.startDetached();
    }
    qApp->quit();
}

void MainWindow::closeSettings()
{
    if (!m_settings) {
        return;
    }
    if (!m_sheet->isOpen()) {
        m_editor->closeScreen(); // avisa con pageLeft
        return;
    }
    if (QWidget* field = QApplication::focusWidget(); field && m_settings->isAncestorOf(field)) {
        field->clearFocus();
    }
    // Lo que queda a la vista: el tapete pudo cambiar de color.
    m_sheet->dismiss(settingsButtonRect(m_projects), m_sheet->lookBehind());
    m_settings->done(0);
    m_settings->deleteLater();
    m_settings = nullptr;
    m_spareTimer->start(1200); // el de la próxima vez
}

bool MainWindow::eventFilter(QObject* _watched, QEvent* _event)
{
    switch (_event->type()) {
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::KeyPress:
    case QEvent::Wheel:
    case QEvent::NativeGesture:
        m_sinceInput.start();
        break;
    default:
        break;
    }
    if (_watched == m_projects && _event->type() == QEvent::Resize && m_sheet->isOpen()) {
        m_sheet->setGeometry(m_projects->rect());
    }
    return QMainWindow::eventFilter(_watched, _event);
}
