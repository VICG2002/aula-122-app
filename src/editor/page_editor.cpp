#include "theme/motion.h"
#include "theme/menus.h"
#include <QTime>
#include "projects/recent_projects.h"
#include "app/settings_history.h"
#include "theme/steady_animation.h"
#include "page_editor.h"

#include "credential.h"

#include "carried_card.h"

#include "document/work_time.h"
#include "editor/emphasis.h"
#include "editor/export_dialog.h"
#include "storage/autosaves.h"
#include "storage/app_state.h"
#include <QThreadPool>
#include <QPointer>
#include <QJsonObject>
#include "proofing.h"
#include <QPlainTextEdit>

#include "document/spelling.h"
#include "storage/backups.h"
#include "storage/cloud.h"

#include "page_format.h"
#include "page_view.h"
#include "pane_bar.h"
#include "pdf_pages.h"
#include "storage/marks.h"
#include "compare_pane.h"
#include "project_page.h"
#include "ficha_page.h"
#include "statistics_page.h"
#include "cork_page.h"
#include "memory_page.h"
#include "side_menus.h"
#include "theme/desk.h"
#include "theme/glass.h"
#include "document/ficha.h"
#include "storage/memory_tidy.h"
#include "app/preferences.h"
#include "app/window_drag.h"
#include "theme/flat_button.h"
#include "theme/theme.h"
#include "theme/widgets.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QProcess>
#include <QTextBlock>
#include "storage/file_watch.h"
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QHeaderView>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QMenu>
#include <QMessageBox>
#include <QLabel>
#include <QMimeData>
#include <QDropEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QTextCursor>
#include <QTextDocument>
#include <QKeySequence>
#include <QResizeEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QGuiApplication>
#include <QFrame>
#include <QElapsedTimer>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVariantAnimation>

namespace {
constexpr int kAutosaveDelayMs = 2000;
/** Aunque no se deje de escribir, nunca pasa más de esto sin guardar. */
constexpr int kMaximumUnsavedMs = 10000;
/** Si no se pudo guardar, se intenta otra vez. */
constexpr int kRetryDelayMs = 10000;
/** Un archivo que aparece vacío o ilegible se mira varias veces antes de creerlo. */
constexpr int kDiskChecks = 4;
constexpr int kDiskCheckMs = 500;
constexpr int kCountDelayMs = 300;
constexpr auto kLastDocumentGroup = "ultimo-documento";
constexpr auto kPlacesGroup = "lugar-en-documento"; // por documento: lo que se veía arriba y el cursor
// Lo plegado del panel lateral, por proyecto: se queda como se dejó, también al volver a abrir.
constexpr auto kCollapsedGroup = "panel-plegado";
constexpr auto kSidebarVisibleKey = "editor/documentos-visibles";
constexpr auto kSceneNumbersKey = "editor/numeros-de-escena";
// Lo que flota a la izquierda.
using Menus::kMargin;
using Menus::kStack;
// Los círculos de la esquina, del tamaño que toca a la ventana.
int aulaButtonSize() { return Widgets::px(58); }
int roundButton() { return Widgets::px(44); }
constexpr int kCardWidth = 352;
/** Lo que se deja a la izquierda de una pantalla completa: la cápsula y su aire. */
int screenInset() { return kMargin + SideRail::widthNow() + kMargin; }

// Lo que guarda cada renglón del panel.
constexpr int kFileRole = Qt::UserRole;      // el archivo que abre
constexpr int kTypeRole = Qt::UserRole + 1;  // qué es (ItemType)
constexpr int kKeyRole = Qt::UserRole + 2;   // su nombre estable, para recordar si está plegado
constexpr int kFolderRole = Qt::UserRole + 3; // la carpeta de la memoria
constexpr int kNameRole = Qt::UserRole + 4;   // el nombre completo de una ficha
/** Clave de los grupos "Fuera del guion vigente": esos van plegados si no se abren. */
constexpr auto kOutsidePrefix = "fuera/";

enum ItemType {
    DocumentItem = 1, // un documento sin versiones (la página de título)
    GroupItem,        // un documento con sus versiones (el guion)
    VersionItem,      // una versión
    MemoryItem,       // "Memoria"
    FolderItem,       // "Personajes", "Locaciones"
    EntryItem,        // una ficha de la memoria
    StatisticsItem,   // "Estadísticas"
    OutsideItem,      // "Fuera del guion vigente", dentro de Personajes o Locaciones
    CorkBoardItem,    // "Corcho"
};

/** Las fichas de una carpeta del panel, a cualquier profundidad. */
QList<QTreeWidgetItem*> entriesUnder(QTreeWidgetItem* _item)
{
    QList<QTreeWidgetItem*> entries;
    for (int i = 0; i < _item->childCount(); ++i) {
        auto child = _item->child(i);
        if (child->data(0, kTypeRole).toInt() == EntryItem) {
            entries.append(child);
        }
        entries.append(entriesUnder(child));
    }
    return entries;
}

int typeOf(const QTreeWidgetItem* _item)
{
    return _item ? _item->data(0, kTypeRole).toInt() : 0;
}

bool opensAFile(const QTreeWidgetItem* _item)
{
    const int type = typeOf(_item);
    return type == DocumentItem || type == VersionItem || type == EntryItem;
}

const char* glyphFor(Manuscript::Kind _kind)
{
    switch (_kind) {
    case Manuscript::Kind::Screenplay:
        return Theme::kIconScreenplay;
    case Manuscript::Kind::Poem:
        return Theme::kIconPoem;
    case Manuscript::Kind::TitlePage:
        return Theme::kIconTitlePage;
    case Manuscript::Kind::Pdf:
        return Theme::kIconPdf;
    case Manuscript::Kind::Novel:
        break;
    }
    return Theme::kIconNovel;
}

/**
 * El pin del autor (21-dic): la gota con su hueco y el aro en el suelo. Es un trazo, calcado de la imagen que mandó: la imagen,
 * de 631 píxeles, se reducía doce veces de golpe y salía dentada junto a los demás iconos, que son letras (el autor, 23-dic).
 */
constexpr QSizeF kPinSize(500, 631);
QPainterPath locationPin()
{
    QPainterPath ground, hollow, drop, tip, eye;
    ground.addEllipse(QPointF(250, 554.5), 250, 76);
    hollow.addEllipse(QPointF(250, 546), 170.5, 45);
    drop.addEllipse(QPointF(250, 194.7), 194.7, 194.7);
    tip.addPolygon(QPolygonF({ QPointF(71.5, 278), QPointF(428.5, 278), QPointF(250, 561.5) }));
    tip.closeSubpath();
    eye.addEllipse(QPointF(250, 194.7), 86, 86);
    return ground.subtracted(hollow).united(drop.united(tip)).subtracted(eye);
}

/** El botón de ubicación del corcho: un alfiler de mapa crema, del tamaño del logo. */
QIcon locationButtonIcon(int _size)
{
    const QColor cream = Glass::ink();
    QIcon icon;
    for (const qreal ratio : { 1.0, 2.0 }) {
        QPixmap pixmap(QSize(_size, _size) * ratio);
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal scale = _size * 0.8 / kPinSize.height();
        painter.translate((_size - kPinSize.width() * scale) / 2, (_size - kPinSize.height() * scale) / 2);
        painter.scale(scale, scale);
        painter.fillPath(locationPin(), cream);
        painter.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}

QString settingsKeyFor(const QString& _path)
{
    QString key = _path;
    return key.replace('/', '|');
}
} // namespace

PageEditor::PageEditor(QWidget* _parent)
    : QWidget(_parent)
    , m_topBar(new QWidget(this))
    , m_title(new QLabel(m_topBar))
    , m_blockType(new QLabel(m_topBar))
    , m_pages(new QLabel(m_topBar))
    , m_words(new QLabel(m_topBar))
    , m_zoom(new QLabel(m_topBar))
    , m_status(new QLabel(m_topBar))
    , m_tree(new GlassTree(this))
    , m_banner(new QWidget(this))
    , m_bannerText(new QLabel(m_banner))
    , m_view(new PageView(this))
    , m_projectPage(new ProjectPage(this))
    , m_fichaPage(new FichaPage(this))
    , m_statisticsPage(new StatisticsPage(this))
    , m_saveTimer(new QTimer(this))
    , m_countTimer(new QTimer(this))
    , m_watcher(new FileWatch(this))
{
    // Sin barra superior: los datos (páginas, palabras, zoom) quedan guardados para una futura
    // pestaña de estadísticas.
    auto top = new QHBoxLayout(m_topBar);
    top->setContentsMargins(Theme::px8, Theme::px4, Theme::px16, Theme::px4);
    top->setSpacing(Theme::px16);
    top->addWidget(m_title);
    m_blockType->hide(); // el bloque se ve y se elige abajo, en el selector
    top->addStretch();
    top->addWidget(m_pages);
    top->addWidget(m_words);
    top->addWidget(m_zoom);
    top->addWidget(m_status);
    m_topBar->hide();

    // Aviso de cambios hechos fuera
    auto loadTheirs = new FlatButton({}, tr("Cargar la de fuera"), m_banner);
    auto keepMine = new FlatButton({}, tr("Conservar la mía"), m_banner);
    m_bannerText->setWordWrap(true);
    auto banner = new QHBoxLayout(m_banner);
    banner->setContentsMargins(Theme::px24, Theme::px8, Theme::px16, Theme::px8);
    banner->addWidget(m_bannerText, 1);
    banner->addWidget(loadTheirs);
    banner->addWidget(keepMine);
    m_banner->setAutoFillBackground(true);
    m_banner->hide();

    // El árbol del proyecto: sus documentos (con sus versiones) y la memoria. Se ve en la
    // pantalla de Memoria, desde Personajes o desde Locaciones.
    m_tree->setFrameShape(QFrame::NoFrame);
    m_tree->setColumnCount(2);
    m_tree->header()->hide();
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_tree->header()->resizeSection(1, 58); // caben cuatro cifras (Rolán pasa de 1000)
    m_tree->setIndentation(22);
    m_tree->setIconSize(QSize(18, 18));
    m_tree->setExpandsOnDoubleClick(false);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tree->setTextElideMode(Qt::ElideRight);
    m_tree->setFocusPolicy(Qt::NoFocus);
    m_tree->setAnimated(true);
    auto pages = new QVBoxLayout;
    pages->setContentsMargins({});
    pages->setSpacing(0);
    pages->addWidget(m_banner);
    // Las hojas, y a su derecha la segunda al comparar lado a lado.
    m_compare = new ComparePane(this);
    m_compare->hide();
    m_split = new QSplitter(Qt::Horizontal, this);
    m_split->setChildrenCollapsible(false);
    m_split->setHandleWidth(1);
    m_split->addWidget(m_view);
    m_split->addWidget(m_compare);
    pages->addWidget(m_split, 1);
    // Lo que se ve a pantalla completa: una lámina de vidrio que crece desde la cápsula.
    m_memoryPage = new MemoryPage(m_tree, m_fichaPage, this);
    m_sheet = new PageSheet(this);
    m_sheet->setLeftInset(screenInset());
    m_sheet->add(m_projectPage);
    m_sheet->add(m_memoryPage);
    m_sheet->add(m_statisticsPage);
    connect(m_sheet, &PageSheet::closeRequested, this, &PageEditor::closeScreen);
    m_sheet->lookBehind = [this] { return behindScreen(); };
    connect(m_memoryPage, &MemoryPage::newEntryRequested, this, &PageEditor::newMemoryEntry);
    connect(m_memoryPage, &MemoryPage::menuRequested, this,
            [this](const QPoint& _at) { showItemMenu(MemoryItem, {}, {}, _at); });
    connect(m_memoryPage, &MemoryPage::folderChosen, this, [this](const QString& _folder) {
        m_memoryPage->setFolder(_folder);
        showMemory();
    });
    // El corcho no va en el acomodo: ocupa todo el ancho, debajo de la cápsula (placeFloating).
    m_corkPage = new CorkPage(this);
    m_corkPage->hide();
    m_corkPage->importPdfs = [this](const QStringList& _paths) { return importPdf(_paths, false); };
    auto body = new QHBoxLayout;
    body->setContentsMargins({});
    body->setSpacing(0);
    body->addLayout(pages, 1);

    // Flotantes, todo de vidrio: la cápsula de iconos a la izquierda, la tuerca y el logo de Aula
    // en la esquina, que la recoge y la despliega.
    m_rail = new SideRail(this);
    connect(m_rail, &SideRail::pressed, this, &PageEditor::onRailPressed);
    m_aulaButton = new GlassButton(this, aulaButtonSize());
    m_aulaButton->setObjectName("logoAula");
    const auto paintLogo = [this] {
        // El logo es de líneas finas y translúcidas: sobre el vidrio se perdía. Encimado y del color
        // de lo escrito (claro en el ahumado, oscuro en el claro), se lee.
        const QPixmap line(":/images/aula.png");
        QPixmap strong(line.size());
        strong.fill(Qt::transparent);
        QPainter painter(&strong);
        for (int i = 0; i < 3; ++i) {
            painter.drawPixmap(0, 0, line);
        }
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(strong.rect(), Glass::ink());
        painter.end();
        m_aulaButton->setIcon(QIcon(strong));
    };
    paintLogo();
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, paintLogo);
    m_aulaButton->setToolTip(tr("Menú (⌥⌘1)"));
    m_gearButton = new GlassButton(this, roundButton());
    m_gearButton->setObjectName("tuerca");
    m_gearButton->setGlyph(Theme::kIconSettings, 22);
    m_gearButton->setToolTip(tr("Mesa, vidrio y ajustes"));
    connect(m_gearButton, &QToolButton::clicked, this, [this] { toggleCard(m_deskCard, m_gearButton); });
    m_documentsCard = new DocumentsCard(this);
    m_documentsCard->openFile = [this](const QString& _file) { openFromList(_file); };
    m_documentsCard->compareFile = [this](const QString& _file) {
        m_documentsCard->dismiss();
        compareWith(_file);
    };
    m_documentsCard->newDocument = [this] { newDocument(); };
    m_documentsCard->importPdf = [this] { importPdf(); };
    m_documentsCard->createVersion = [this](const QString& _source, const QString& _name, bool _blank) {
        return createVersion(_source, _name, _blank);
    };
    m_documentsCard->showMenu = [this](const QString& _file, bool _version, const QPoint& _at) {
        const auto kind = m_project.findDocument(_file).kind;
        const bool single = kind == Manuscript::Kind::TitlePage || kind == Manuscript::Kind::Pdf;
        showItemMenu(_version ? VersionItem : single ? DocumentItem : GroupItem, _file, {}, _at);
    };
    connect(m_documentsCard, &DocumentsCard::resized, this, [this](const QPixmap& _before) {
        if (m_documentsCard->isOpen()) {
            m_documentsCard->changeTo(cardRect(m_documentsCard), _before);
        }
    });
    m_exportCard = new ExportCard(this);
    connect(m_exportCard, &ExportCard::chosen, this,
            [this](int _format) { exportDocument(Exporter::Format(_format)); });
    m_deskCard = new DeskCard(this);
    // Quién cede cuando no caben, Esc y el clic afuera: `Menus::Keeper`.
    m_cards = { m_documentsCard, m_exportCard, m_deskCard };
    // De la tarjeta a la pantalla completa: la tarjeta se recoge, o quedaba encimada en los ajustes.
    connect(m_deskCard, &DeskCard::allSettings, this, [this] {
        m_deskCard->dismiss();
        emit settingsRequested();
    });
    connect(m_deskCard, &DeskCard::resized, this, [this](const QPixmap& _before) {
        if (m_deskCard->isOpen()) {
            m_deskCard->changeTo(cardRect(m_deskCard), _before);
        }
    });
    // En el corcho, encima de la tuerca: un alfiler de mapa que lleva de vuelta a donde están las
    // cosas (el autor, 21-dic: el corcho es tan grande que uno se pierde).
    m_centerButton = new GlassButton(this, roundButton());
    m_centerButton->setObjectName("ubicacion");
    m_centerButton->setIcon(locationButtonIcon(roundButton() - 12));
    m_centerButton->setCursor(Qt::PointingHandCursor);
    m_centerButton->setFocusPolicy(Qt::NoFocus);
    m_centerButton->setToolTip(tr("Ir a donde están las cosas del corcho (⌘0 para el 100 %)"));
    m_centerButton->hide();
    connect(m_centerButton, &QToolButton::clicked, this, [this] { m_corkPage->goHome(); });
    connect(m_corkPage, &CorkPage::documentEditorToggled, this, &PageEditor::placeFloating);
    // Al abrir una hoja del corcho la cápsula se recoge (el autor, 21-dic) y al cerrarla vuelve, si
    // estaba desplegada.
    connect(m_corkPage, &CorkPage::documentEditorToggled, this, [this] {
        if (auto sheet = m_corkPage->documentView()) {
            sheet->setAids(m_view->aids()); // corrector y marcatextos, como en las demás hojas
        }
        if (m_corkPage->documentView() || m_corkPage->deckOpen()) {
            if (documentsVisible()) {
                m_railClosedForSheet = true;
                setDocumentsVisible(false);
            }
        } else if (m_railClosedForSheet) {
            m_railClosedForSheet = false;
            setDocumentsVisible(true);
        }
    });
    // El widget flota sobre las hojas y no se desplaza con ellas: lupa, búsqueda, tipo de bloque
    // y la marca de guardado. Al comparar, cada hoja tiene el suyo.
    m_bar = new PaneBar(m_view);
    connect(m_bar, &PaneBar::blockChosen, this, &PageEditor::setBlockType);
    m_compare->bar()->hide();
    m_compare->view()->installEventFilter(this);
    m_compare->view()->viewport()->installEventFilter(this);
    connect(m_compare->bar(), &PaneBar::blockChosen, this, &PageEditor::setBlockType);
    connect(m_compare, &ComparePane::closeRequested, this, &PageEditor::closeCompare);
    connect(m_compare, &ComparePane::saved, this, [this] {
        if (m_compare->kind() == Manuscript::Kind::Screenplay) {
            updateMemoryCounts();
        }
    });
    // Se escribe en la hoja que tiene el foco: su widget es el que se ve.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* _now) {
        if (!comparing() || !_now) {
            return;
        }
        if (m_compare->isAncestorOf(_now)) {
            setCompareActive(true);
        } else if (_now == m_view || m_view->isAncestorOf(_now)) {
            setCompareActive(false);
        }
    });
    m_view->installEventFilter(this);
    m_view->viewport()->installEventFilter(this); // para soltarle un PDF

    setSceneNumbers(QSettings().value(kSceneNumbersKey).toString());

    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->setSpacing(0);
    layout->addLayout(body, 1);
    m_screen = m_view;
    if (QSettings().value(kSidebarVisibleKey, true).toBool()) {
        m_rail->openFrom({}, railRect());
    } else {
        m_gearButton->hide();
    }

    connect(m_aulaButton, &QToolButton::clicked, this,
            [this] { setDocumentsVisible(!documentsVisible()); });

    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(kAutosaveDelayMs);
    // Copia de seguridad cada 20 minutos mientras el proyecto está abierto (solo si cambió).
    m_backupTimer = new QTimer(this);
    m_backupTimer->setInterval(20 * 60 * 1000);
    connect(m_backupTimer, &QTimer::timeout, this, &PageEditor::backupInBackground);
    // Con el proyecto abierto, macOS puede sacar de la Mac lo que lleva rato sin usarse: se vuelve a bajar.
    const auto keepHere = [this] {
        if (m_project.isValid() && !m_keepingHere) {
            m_keepingHere = Cloud::fetch(m_project.path(), this);
        }
    };
    connect(m_backupTimer, &QTimer::timeout, this, keepHere);
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [keepHere](Qt::ApplicationState _state) {
        if (_state == Qt::ApplicationActive) {
            keepHere();
        }
    });
    m_workClock = new QTimer(this);
    m_workClock->setInterval(1000);
    connect(m_workClock, &QTimer::timeout, this, &PageEditor::tickWorkTime);
    // Se trabaja en todo el proyecto, no solo en el documento: el corcho, las fichas, la pestaña
    // del proyecto y la hoja de comparar también cuentan (el autor, 20-dic). Una tecla que escribe
    // (letras, borrar, Intro, pegar) es escribir; cualquier otra tecla, clic o rueda, actividad.
    {
        class ActivityWatch : public QObject
        {
        public:
            ActivityWatch(PageEditor* _editor)
                : QObject(_editor)
                , m_editor(_editor)
            {
            }
            bool eventFilter(QObject* _watched, QEvent* _event) override
            {
                const auto type = _event->type();
                if (type != QEvent::KeyPress && type != QEvent::MouseButtonPress && type != QEvent::Wheel
                    && type != QEvent::NativeGesture && type != QEvent::InputMethod) {
                    return false;
                }
                auto widget = qobject_cast<QWidget*>(_watched);
                if (!widget || !(widget == m_editor || m_editor->isAncestorOf(widget))) {
                    return false;
                }
                bool writing = type == QEvent::InputMethod
                    && !static_cast<QInputMethodEvent*>(_event)->commitString().isEmpty();
                if (type == QEvent::KeyPress) {
                    auto key = static_cast<QKeyEvent*>(_event);
                    const bool command = key->modifiers() & (Qt::ControlModifier | Qt::MetaModifier);
                    writing = key->matches(QKeySequence::Paste) || key->matches(QKeySequence::Cut)
                        || (!command
                            && (key->key() == Qt::Key_Backspace || key->key() == Qt::Key_Delete
                                || key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter
                                || (!key->text().isEmpty() && key->text().at(0).isPrint())));
                }
                m_editor->m_sinceActivity.restart();
                if (writing) {
                    m_editor->m_sinceWriting.restart();
                    m_editor->m_documentSteps.last = m_editor->m_memorySteps.last = false; // ⌘Z vuelve a ser del texto
                }
                return false;
            }

        private:
            PageEditor* m_editor;
        };
        qApp->installEventFilter(new ActivityWatch(this));
    }
    m_workClock->start();
    m_countTimer->setSingleShot(true);
    m_countTimer->setInterval(kCountDelayMs);

    connect(m_saveTimer, &QTimer::timeout, this, &PageEditor::saveNow);
    connect(m_countTimer, &QTimer::timeout, this, &PageEditor::updateWordCount);
    connect(m_view, &PageView::pageCountChanged, this, [this](int _count) {
        m_pages->setText(_count == 1 ? tr("1 página") : tr("%1 páginas").arg(_count));
    });
    // Y mientras se trabaja, por si la app se cierra de golpe.
    m_placeTimer = new QTimer(this);
    m_placeTimer->setSingleShot(true);
    m_placeTimer->setInterval(3000);
    connect(m_placeTimer, &QTimer::timeout, this, &PageEditor::rememberPlace);
    connect(m_view->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        if (!m_placeTimer->isActive()) {
            m_placeTimer->start();
        }
    });
    connect(m_view, &PageView::zoomChanged, this,
            [this](qreal _zoom) { m_zoom->setText(QString("%1 %").arg(qRound(_zoom * 100))); });
    connect(m_watcher, &FileWatch::fileChanged, this, [this] {
        // QSaveFile y muchos editores escriben a un temporal y renombran: dar un respiro
        // para que el archivo nuevo ya esté en su lugar.
        QTimer::singleShot(150, this, &PageEditor::onFileChanged);
    });
    connect(loadTheirs, &FlatButton::clicked, this, [this] {
        QString theirs;
        QString error;
        if (!m_document.takeTheirs(currentMarkdown(), &theirs, &error)) {
            m_status->setToolTip(error);
            setStatus(tr("No se pudo cargar la versión del disco"), true);
            return;
        }
        m_banner->hide();
        applyExternalText(theirs); // la de aquí quedó en su copia aparte
    });
    connect(m_projectPage, &ProjectPage::titleChanged, this, [this](const QString& _title) {
        m_title->setText(_title);
        emit documentChanged(); // para que la ventana tome el título nuevo
    });
    connect(m_projectPage, &ProjectPage::visibleItemsChanged, this,
            &PageEditor::reloadDocumentList);
    connect(m_projectPage, &ProjectPage::authorChanged, this, &PageEditor::applyAuthor);
    connect(m_fichaPage, &FichaPage::changed, this, &PageEditor::onTextChanged);
    // La foto se guarda al momento, junto a la ficha (no espera al guardado del texto).
    const auto setPhoto = [this](const QString& _source) {
        if (!ProjectFolder::isMemoryFile(m_file)) {
            return;
        }
        QString error;
        const QString file = m_file;
        const auto before = ProjectUndo::readImage(m_project.memoryPhotoPath(file));
        if (!m_project.setMemoryPhoto(file, _source, &error)) {
            m_status->setToolTip(error);
            setStatus(tr("No se pudo poner la foto"), true);
        } else {
            const auto after = ProjectUndo::readImage(m_project.memoryPhotoPath(file));
            const auto put = [this, file](const ProjectUndo::Image& _image, QString* _error) {
                if (m_project.findDocument(file).file.isEmpty()) {
                    return false;
                }
                const bool done = ProjectUndo::putPhoto(m_project, file, _image, _error);
                if (m_file == file) {
                    m_fichaPage->setPhoto(m_project.memoryPhotoPath(file));
                }
                return done;
            };
            remember(m_memorySteps, tr("la foto"), [put, before](QString* _error) { return put(before, _error); },
                     [put, after](QString* _error) { return put(after, _error); });
        }
        m_fichaPage->setPhoto(m_project.memoryPhotoPath(m_file));
    };
    connect(m_fichaPage, &FichaPage::photoChosen, this, setPhoto);
    connect(m_fichaPage, &FichaPage::photoRemoved, this, [setPhoto] { setPhoto(QString()); });
    connect(m_fichaPage, &FichaPage::credentialLifted, this, &PageEditor::carryCredential);
    connect(m_statisticsPage, &StatisticsPage::sceneActivated, this, &PageEditor::goToScene);
    for (auto bar : { m_bar, m_compare->bar() }) {
        connect(bar, &PaneBar::typographyChosen, this,
                [this](const QString& _file, const ProjectFolder::Typography& _before, const ProjectFolder::Typography& _after) {
                    const auto put = [this, _file](const ProjectFolder::Typography& _to) {
                        applyTypography(_file, _to);
                        return true;
                    };
                    remember(m_documentSteps, tr("la letra"), [put, _before](QString*) { return put(_before); },
                             [put, _after](QString*) { return put(_after); });
                });
    }
    connect(m_corkPage, &CorkPage::errorOccurred, this,
            [this](const QString& _message, const QString& _detail) {
                m_status->setToolTip(_detail);
                setStatus(_message, true);
                QMessageBox::warning(this, tr("Corcho"), _detail.isEmpty() ? _message
                                                                          : _message + "\n\n" + _detail);
            });
    connect(m_corkPage, &CorkPage::statusMessage, this,
            [this](const QString& _message) { setStatus(_message); });
    connect(m_fichaPage, &FichaPage::sceneActivated, this, [this](int _number) {
        goToScene(m_project.currentScreenplayFile(), _number);
    });
    connect(m_projectPage, &ProjectPage::errorOccurred, this,
            [this](const QString& _message, const QString& _detail) {
                m_status->setToolTip(_detail);
                setStatus(_message, true);
            });
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* _item, int) {
        switch (typeOf(_item)) {
        case DocumentItem:
        case VersionItem:
        case EntryItem:
            openFromList(_item->data(0, kFileRole).toString());
            break;
        case StatisticsItem:
            showStatistics();
            break;
        case CorkBoardItem:
            showCork();
            break;
        case GroupItem: {
            // Si ya está abierta una de sus versiones, solo se pliega o despliega; si no, abre
            // la más reciente (la de arriba).
            bool open = false;
            for (int i = 0; i < _item->childCount(); ++i) {
                const QString file = _item->child(i)->data(0, kFileRole).toString();
                open = open || file == m_file || file == m_compare->file();
            }
            if (open) {
                _item->setExpanded(!_item->isExpanded());
            } else if (_item->childCount() > 0) {
                _item->setExpanded(true);
                openFromList(_item->child(0)->data(0, kFileRole).toString());
            }
            break;
        }
        default:
            _item->setExpanded(!_item->isExpanded());
            break;
        }
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* _item, int) {
        switch (typeOf(_item)) {
        case DocumentItem:
        case GroupItem:
        case EntryItem:
            renameCurrentDocument();
            break;
        default:
            break; // las versiones no se renombran con doble clic
        }
    });
    // Se recuerda lo plegado; de los grupos "Fuera del guion vigente", lo desplegado.
    connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* _item) {
        const QString key = _item->data(0, kKeyRole).toString();
        if (key.startsWith(QLatin1String(kOutsidePrefix))) {
            m_collapsed.insert(key);
        } else {
            m_collapsed.remove(key);
        }
        saveCollapsed();
    });
    connect(m_tree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* _item) {
        const QString key = _item->data(0, kKeyRole).toString();
        if (key.startsWith(QLatin1String(kOutsidePrefix))) {
            m_collapsed.remove(key);
        } else {
            m_collapsed.insert(key);
        }
        saveCollapsed();
    });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, &PageEditor::showTreeMenu);
    connect(keepMine, &FlatButton::clicked, this, [this] {
        QString error;
        if (!m_document.keepMine(currentMarkdown(), &error)) {
            m_status->setToolTip(error);
            setStatus(tr("No se pudo guardar"), true);
            return;
        }
        m_banner->hide();
        saveNow(); // la de fuera quedó en su copia aparte
    });
    connect(Theme::instance(), &Theme::changed, this, &PageEditor::applyTheme);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this,
            [this] { m_centerButton->setIcon(locationButtonIcon(roundButton() - 12)); });
    // Otro tamaño de ventana: la cápsula y los círculos también crecen o se achican.
    const auto sizeButtons = [this] {
        m_aulaButton->setSide(aulaButtonSize());
        m_gearButton->setSide(roundButton());
        m_gearButton->setGlyph(Theme::kIconSettings, Widgets::px(22));
        m_centerButton->setSide(roundButton());
        m_centerButton->setIcon(locationButtonIcon(roundButton() - 12));
        m_sheet->setLeftInset(documentsVisible() ? screenInset() : 0);
        placeFloating();
    };
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, sizeButtons);
    // Desde Ajustes, lo que se ve detrás cambia también: va con las barras ya en su tamaño nuevo.
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, [this] {
        QTimer::singleShot(0, this, [this] {
            if (m_sheet->isOpen()) {
                m_sheet->refreshBehind();
            }
        });
    });
    connect(Desk::instance(), &Desk::changed, this, &PageEditor::deskChanged);
    connect(Desk::instance(), &Desk::aboutToChange, this, [this] {
        m_deskLook = m_screen == m_view && !m_sheet->isOpen() ? lookBehind() : QPixmap();
    });

    m_zoom->setText(QString("%1 %").arg(qRound(m_view->zoom() * 100)));
    applyTheme();
}

namespace {
/** El último documento abierto en este proyecto; si ya no está, el principal. */
QString fileToOpen(const ProjectFolder& _project)
{
    const QString last = QSettings().value(QString("%1/%2").arg(kLastDocumentGroup, settingsKeyFor(_project.path()))).toString();
    return _project.findDocument(last).file.isEmpty() ? _project.mainDocument().file : last;
}

qreal sizeIn(const ProjectFolder& _project, const QString& _file)
{
    const qreal own = _file.isEmpty() ? 0 : _project.documentTypography(_file).size;
    return own > 0 ? own : PageFormat::kFontSize;
}

QString fontIn(const ProjectFolder& _project, Manuscript::Kind _kind, const QString& _file)
{
    if (!_file.isEmpty()) {
        if (const QString own = _project.documentTypography(_file).family; !own.isEmpty()) {
            return own;
        }
    }
    // La tipografía elegida es la del proyecto: rige sus documentos del tipo del proyecto y la
    // portada. Un documento de otro tipo (notas en prosa dentro de un guion) usa la suya.
    const auto projectKind = _project.kind();
    const QString chosen = _project.fontFamily();
    if (_kind == Manuscript::Kind::TitlePage || _kind == projectKind) {
        return chosen.isEmpty() ? Manuscript::defaultFontFamily(projectKind) : chosen;
    }
    return Manuscript::defaultFontFamily(_kind);
}
} // namespace

void PageEditor::prepareToOpen(const ProjectFolder& _project)
{
    if (!_project.isValid()) {
        return;
    }
    const auto document = _project.findDocument(fileToOpen(_project));
    if (document.kind != Manuscript::Kind::Screenplay || document.file.isEmpty()) {
        return;
    }
    QString error;
    const QString text = _project.readDocument(document.file, &error);
    if (error.isEmpty()) { // si no se pudo leer, se dice al abrirlo
        m_view->composeAhead(document.kind, fontIn(_project, document.kind, document.file), sizeIn(_project, document.file),
                             _project.documentPath(document.file), text);
    }
}

void PageEditor::dropPrepared()
{
    m_view->dropAhead();
}

bool PageEditor::open(const ProjectFolder& _project, QString* _error, bool _backedUp)
{
    closeProject();
    if (!_project.isValid()) {
        if (_error) {
            *_error = tr("No se encuentra la carpeta del proyecto.");
        }
        return false;
    }
    m_project = _project;
    m_sinceActivity.restart(); // abrir el proyecto ya es ponerse a trabajar
    {
        QSettings settings;
        settings.beginGroup(kCollapsedGroup);
        const QStringList saved = settings.value(settingsKeyFor(_project.path())).toStringList();
        m_collapsed = QSet<QString>(saved.begin(), saved.end());
    }
    // Antes de escribir nada, una copia de cómo estaba.
    applyRescueFolder();
    if (!_backedUp) {
        backupNow();
    }
    // Si la página de título ya dice una versión, el documento principal la toma como suya.
    m_project.adoptTitlePageVersion();
    m_title->setText(_project.title());
    // «El proyecto» no se ve al abrir: se llena después, con calma (`prepareScreens`), o al pedirla (`showProjectPage`).
    m_openingProject = true;
    const auto counted = qScopeGuard([this] {
        m_openingProject = false;
        m_openingCounts.clear();
    });
    reloadDocumentList();
    m_backupTimer->start();

    const QString file = fileToOpen(_project);
    QString error;
    if (!openDocument(file)) {
        m_project = ProjectFolder();
        if (_error) {
            *_error = m_status->toolTip().isEmpty() ? tr("No se pudo abrir el proyecto.")
                                                    : m_status->toolTip();
        }
        return false;
    }
    // Ya que la hoja se posó: el corcho, listo por si se abre.
    // Todo eso espera a que no pase nada más: ni teclas, ni ratón, ni una pantalla abriéndose encima.
    m_corkPage->isBusy = [this] {
        return (m_sinceWriting.isValid() && m_sinceWriting.elapsed() < 1200)
            || (m_sinceActivity.isValid() && m_sinceActivity.elapsed() < 600) || m_sheet->isOpen()
            || Menus::Keeper::instance()->open(Menus::Role::Card, this)
            || (m_sinceMenu.isValid() && m_sinceMenu.elapsed() < 600);
    };
    disconnect(m_corkPage, &CorkPage::texturesReady, this, nullptr); // solo el proyecto de ahora
    QElapsedTimer opened;
    opened.start();
    connect(m_corkPage, &CorkPage::texturesReady, this, [this, opened] {
        QTimer::singleShot(std::max<qint64>(500, 900 - opened.elapsed()), this, &PageEditor::prepareCork);
    }, Qt::SingleShotConnection);
    m_corkPage->readAhead(m_project);
    QTimer::singleShot(900, this, [this, path = m_project.path()] {
        if (m_project.path() == path) {
            prepareCork();
        }
    });
    return true;
}

void PageEditor::prepareCork()
{
    if (!m_project.isValid() || !isVisible() || !m_corkPage->isHidden()) {
        return;
    }
    if (m_corkPage->texturesAreReady() && m_corkPage->isBusy()) {
        if (!m_corkWaiting) {
            m_corkWaiting = true;
            QTimer::singleShot(300, this, [this] {
                m_corkWaiting = false;
                prepareCork();
            });
        }
        return;
    }
    m_corkPage->setCurrentDocument(m_file); // las hojas del menú de la derecha, de lo que está abierto
    m_corkPage->warmUp(m_project);
    if (m_corkPage->texturesAreReady()) {
        QTimer::singleShot(400, this, &PageEditor::prepareScreens);
    }
}

void PageEditor::prepareScreens()
{
    if (!m_project.isValid() || !isVisible() || m_screensReady > 2) {
        return;
    }
    if (!m_corkPage->isBusy()) {
        switch (m_screensReady++) {
        case 0: {
            m_fichaPage->prepare();
            QStringList photos;
            for (const auto& entry : m_project.memoryEntries(ProjectFolder::kCharactersFolder)) {
                if (const QString photo = m_project.memoryPhotoPath(entry.file); !photo.isEmpty()) {
                    photos.append(photo);
                }
            }
            Credential::warm(photos);
            break;
        }
        case 1:
            m_projectPage->setProject(m_project);
            m_sheet->warmUp(m_projectPage);
            break;
        default:
            m_sheet->warmUp(m_memoryPage);
            emit screensPrepared();
            break;
        }
    }
    QTimer::singleShot(300, this, &PageEditor::prepareScreens);
}

qreal PageEditor::sizeFor(const QString& _file) const
{
    return sizeIn(m_project, _file);
}

QString PageEditor::fontFor(Manuscript::Kind _kind, const QString& _file) const
{
    return fontIn(m_project, _kind, _file);
}

QString PageEditor::currentFilePath() const
{
    return m_file.isEmpty() ? QString() : m_project.documentPath(m_file);
}

bool PageEditor::openDocument(const QString& _file)
{
    if (!m_project.isValid()) {
        return false;
    }
    if (m_screen == m_projectPage) {
        m_projectPage->saveNow();
    }
    if (_file == m_file && m_view->writer()) {
        if (fichaOpen()) {
            m_memoryPage->setHasFicha(true);
        }
        showOnly(fichaOpen() ? static_cast<QWidget*>(m_memoryPage) : m_view);
        selectCurrentDocumentInList();
        if (!fichaOpen()) {
            m_view->focusWriter();
        }
        return true;
    }

    const ProjectFolder::Document document = m_project.findDocument(_file);
    if (document.file.isEmpty()) {
        return false;
    }
    rememberPlace();
    // Lo pendiente del documento anterior se guarda antes de cambiar. Si no se puede, no se
    // cambia: soltarlo sería perderlo (saveNow ya avisó y lo rescató).
    if (!saveNow()) {
        selectCurrentDocumentInList();
        return false;
    }
    // Un documento no se abre dos veces: si estaba a la derecha, se deja de comparar.
    if (comparing() && _file == m_compare->file()) {
        closeCompare();
        if (comparing()) {
            return false;
        }
    }

    // Un PDF que no se puede abrir se dice antes de soltar lo que hay.
    std::shared_ptr<PdfPages> pdf;
    if (document.kind == Manuscript::Kind::Pdf) {
        pdf = PdfPages::of(m_project.documentPath(_file));
        if (!pdf->isValid()) {
            setStatus(tr("No se pudo abrir «%1»: %2").arg(document.title, pdf->error()), true);
            m_status->setToolTip(pdf->error());
            selectCurrentDocumentInList();
            return false;
        }
    }

    // La página de título gana el autor si su renglón está vacío (nunca se pisa lo escrito).
    if (document.kind == Manuscript::Kind::TitlePage) {
        m_project.setTitlePageAuthor(effectiveAuthor());
    }

    QString error;
    if (!m_watcher->files().isEmpty()) {
        m_watcher->removePaths(m_watcher->files());
    }
    // Abrir una versión del guion la pone en la página de título (ya guardado lo anterior,
    // por si lo abierto era la página de título misma).
    syncTitlePageVersion(document);

    // Lo que se ve ahora, antes de que las hojas cambien de texto: de ahí sale la ficha.
    if (ProjectFolder::isMemoryFile(_file) && !m_sheet->isOpen()) {
        m_behind = lookBehind();
    }
    // Y en qué parte del documento se estaba: al cerrar la ficha se vuelve ahí. Aunque ya hubiera otra
    // pantalla abierta (de El proyecto a Memoria): las hojas siguen debajo, en su lugar.
    if (ProjectFolder::isMemoryFile(_file) && !m_file.isEmpty() && !fichaOpen() && m_view->writer()) {
        m_lastScroll = m_view->verticalScrollBar()->value();
        m_lastCursor = m_view->writer()->textCursor().position();
        m_lastPlace = m_file;
    }

    QString text;
    if (!m_document.open(m_project, _file, &text, &error)) {
        m_behind = {};
        setStatus(tr("No se pudo leer %1").arg(_file), true);
        m_status->setToolTip(error);
        watchFile();
        return false;
    }

    m_file = _file;
    m_kind = document.kind;
    m_checks = 0;
    m_unsavedSince.invalidate();
    m_banner->hide();

    // Las hojas recuerdan su historial: al volver a un documento, ⌘Z sigue donde iba.
    bool kept = false;
    auto writer = m_view->reset(m_kind, fontFor(m_kind, fichaOpen() ? QString() : m_file),
                                fichaOpen() || pdf ? QString() : currentFilePath(), &kept,
                                fichaOpen() ? PageFormat::kFontSize : sizeFor(m_file));
    fillBlockChooser();
    m_loading = true;
    auto paragraphs = Manuscript::parse(m_kind, text);
    const QString canonical = Manuscript::write(m_kind, paragraphs);
    if (paragraphs.isEmpty() && m_kind == Manuscript::Kind::TitlePage) {
        const auto main = m_project.groupOf(m_project.mainDocument().file);
        paragraphs = Manuscript::titlePageTemplate(
            m_project.title(), m_project.kind(),
            main.versions.isEmpty() ? QString(Manuscript::kFirstVersion)
                                    : main.versions.last().version,
            effectiveAuthor());
    }
    // Si la hoja llegó compuesta con este mismo texto, ya no hay nada que poner.
    if (!m_view->cameWith(text)
        && (!kept || Manuscript::write(m_kind, writer->paragraphs()) != Manuscript::write(m_kind, paragraphs))) {
        writer->setParagraphs(paragraphs, kept); // si ya se conocía, el cambio se puede deshacer
    }
    if (pdf) {
        m_view->showPdf(pdf, marks(), _file);
    } else if (!fichaOpen()) {
        writer->setMarks(marks()->marks(_file), kept);
    }
    m_bar->place(); // el marcatextos, según lo abierto
    writer->document()->setModified(false);
    m_loading = false;
    // Lo limpio es lo que había en disco: abrir un archivo escrito con otro estilo (Fountain
    // hecho a mano, por ejemplo) no cuenta como un cambio, y no se reescribe.
    m_document.setClean(canonical);
    if (!kept) {
        connect(writer->document(), &QTextDocument::contentsChanged, this,
                &PageEditor::onTextChanged);
        connect(writer, &WriterItem::cursorMoved, this, &PageEditor::onCursorMoved);
        auto cursor = writer->textCursor();
        cursor.movePosition(m_kind == Manuscript::Kind::TitlePage ? QTextCursor::Start
                                                                  : QTextCursor::End);
        writer->setTextCursor(cursor);
    }
    if (!fichaOpen()) { // donde se dejó, también al volver a abrir el proyecto (el autor, 22-dic)
        const auto saved = QSettings().value(QString("%1/%2").arg(kPlacesGroup, settingsKeyFor(currentFilePath()))).toList();
        if (saved.size() == 2) {
            m_view->setPlace({ saved.at(0).toReal(), saved.at(1).toInt() });
        }
    }
    m_lastBlock = writer->textCursor().blockNumber();

    // Una ficha de la memoria se ve con su plantilla, no en hojas.
    if (ProjectFolder::isMemoryFile(_file)) {
        loadFicha(text);
        m_document.setClean(m_fichaPage->markdown());
        const QString folder = _file.section('/', 0, 0);
        m_lastFicha[folder] = _file;
        m_memoryPage->setFolder(folder);
        m_memoryPage->setHasFicha(true);
        showOnly(m_memoryPage);
    } else {
        m_lastDocument = _file;
        if (m_corkPage->hasProject()) {
            m_corkPage->setCurrentDocument(_file); // y sus hojas, listas para clavarse
        }
        showOnly(m_returnToCork ? static_cast<QWidget*>(m_corkPage) : m_view);
    }
    selectCurrentDocumentInList();
    updatePaneNames();
    if (comparing() && !fichaOpen()) {
        setCompareActive(false); // se escribe en lo que se acaba de abrir
    }

    QSettings settings;
    settings.beginGroup(kLastDocumentGroup);
    settings.setValue(settingsKeyFor(m_project.path()), _file);
    settings.endGroup();

    m_status->setToolTip({});
    updateWordCount();
    updateBlockLabel();
    setStatus(tr("Guardado"));
    watchFile();
    if (m_screen == m_view) {
        m_view->focusWriter();
    }
    // Las cuentas del panel son las del guion que se ve (o las del vigente, si no es un guion).
    if (m_openingProject || m_countedFile
        != (m_kind == Manuscript::Kind::Screenplay ? m_file : m_project.currentScreenplayFile())) {
        updateMemoryCounts();
    }
    refreshDocumentsCard();
    emit documentChanged();
    publishState();
    return true;
}

Marks* PageEditor::marks()
{
    auto all = Marks::of(m_project.path());
    if (m_marks != all) {
        m_marks = all;
        connect(all, &Marks::changed, this, [this](const QString& _file) {
            m_sinceWriting.restart(); // subrayar también es trabajar, y ⌘Z es de lo subrayado
            m_documentSteps.last = m_memorySteps.last = false;
            if (_file != m_file || !m_view->writer()) {
                return;
            }
            if (m_view->isPdf()) {
                setStatus(tr("Guardado"));
            } else {
                m_view->writer()->setMarks(m_marks->marks(_file), true); // cambió desde el corcho
            }
        });
        connect(all, &Marks::failed, this, [this](const QString& _why) {
            m_status->setToolTip(_why);
            setStatus(tr("No se pudo guardar lo subrayado"), true);
        });
    }
    return all;
}

PageView* PageEditor::pdfWithTheKeys() const
{
    auto view = activeView();
    return view->isPdf() && view->isVisible() && !m_sheet->isOpen() ? view : nullptr;
}

QStringList PageEditor::importPdf(QStringList _paths, bool _open)
{
    if (!m_project.isValid()) {
        return {};
    }
    if (_paths.isEmpty()) {
        QSettings settings;
        const QString start = settings.value("importar/ubicacion", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
        _paths = QFileDialog::getOpenFileNames(this, tr("Añadir PDF al proyecto"), start, tr("PDF (*.pdf)"));
        if (_paths.isEmpty()) {
            return {};
        }
        settings.setValue("importar/ubicacion", QFileInfo(_paths.first()).absolutePath());
    }
    const QString was = m_file;
    QStringList added, problems;
    for (const QString& path : std::as_const(_paths)) {
        const QString name = QFileInfo(path).fileName();
        if (Cloud::isMissing(path)) {
            problems << tr("«%1» está solo en iCloud: ábrelo una vez en Finder para bajarlo.").arg(name);
            continue;
        }
        if (const auto look = PdfPages::of(path); !look->isValid()) {
            problems << tr("«%1»: %2").arg(name, look->error());
            continue;
        }
        QString error;
        const auto document = m_project.addPdf(path, &error);
        if (document.file.isEmpty()) {
            problems << tr("«%1»: %2").arg(name, error);
            continue;
        }
        added << document.file;
    }
    if (!added.isEmpty()) {
        reloadDocumentList();
        if (_open) {
            openDocument(added.last());
        }
        for (const QString& file : std::as_const(added)) {
            rememberCreated(file, tr("añadir «%1»").arg(m_project.findDocument(file).title), was);
        }
        refreshDocumentsCard();
    }
    if (!problems.isEmpty()) {
        QMessageBox::warning(this, tr("Añadir PDF"), problems.join("\n\n"));
    }
    return added;
}

bool PageEditor::fichaOpen() const
{
    return ProjectFolder::isMemoryFile(m_file);
}

void PageEditor::showOnly(QWidget* _page)
{
    m_sinceMenu.start();
    const bool screen = _page != m_view && _page != m_corkPage;
    QWidget* left = m_extraPage && m_extraPage != _page ? m_extraPage : nullptr;
    // De qué icono sale la pantalla, y a cuál regresa.
    const auto itemOf = [this](QWidget* _which) {
        return _which == m_projectPage     ? SideRail::Project
            : _which == m_memoryPage       ? SideRail::Memory
            : _which == m_statisticsPage   ? SideRail::Statistics
            : _which == m_corkPage         ? SideRail::Cork
                                           : SideRail::Documents;
    };
    // Entre las hojas y el corcho: el corcho baja desde arriba y sale hacia abajo.
    const bool cork = !screen && (_page == m_corkPage || m_screen == m_corkPage);
    const QPixmap before = !screen && !m_sheet->isOpen() && m_screen && m_screen != _page ? lookBehind() : QPixmap();
    const auto origin = [&](QWidget* _which) {
        QWidget* button = qobject_cast<ExportDialog*>(_which) ? m_rail->button(SideRail::Export)
            : _which == m_extraPage ? static_cast<QWidget*>(m_gearButton) : m_rail->button(itemOf(_which));
        if (!documentsVisible() || !button) {
            button = m_aulaButton;
        }
        return QRect(button->mapTo(this, QPoint()), button->size());
    };
    if (screen) {
        if (GlassPanel* card = Menus::Keeper::instance()->open(Menus::Role::Card, this)) {
            card->leave(); // antes de retratar lo de atrás y aunque ya haya otra pantalla
        }
        Menus::Keeper::instance()->forgetWaiting();
        if (!m_sheet->isOpen() && m_behind.isNull()) {
            m_behind = lookBehind();
        }
        const QString title = _page == m_projectPage ? tr("El proyecto")
            : _page == m_memoryPage                  ? tr("Memoria")
            : _page == m_statisticsPage              ? tr("Estadísticas")
                                                     : m_extraTitle;
        m_sheet->present(_page, title, origin(_page), m_behind);
        m_behind = {};
        m_split->hide();
        m_corkPage->hide();
        m_screen = _page;
    } else {
        const QRect to = origin(m_screen);
        m_corkBehind = _page == m_corkPage;
        // Las hojas viven en el divisor (con la segunda al comparar).
        m_split->setVisible(_page == m_view);
        m_corkPage->setVisible(_page == m_corkPage);
        m_screen = _page;
        if (m_sheet->isOpen()) {
            placeFloating();
            m_sheet->dismiss(to, lookBehind());
        }
    }
    m_rail->setCurrent(_page == m_extraPage ? -1 : itemOf(_page));
    placeFloating();
    if (cork && !before.isNull()) {
        const bool in = _page == m_corkPage;
        const QPixmap after = lookBehind();
        if (Motion::lower(this, in ? after : before, in ? before : after, in)) {
            placeFloating();
        }
    } else {
        dissolveFrom(before);
    }
    if (left) {
        m_extraPage = nullptr;
        emit pageLeft(left);
    }
}

QRectF PageEditor::pageRect() const
{
    if (m_screen != m_view || !m_view->writer()) {
        return {};
    }
    return m_view->pageRectOnScreen(m_view->pageAtCenter()).translated(m_view->viewport()->mapTo(this, QPoint()));
}

QPixmap PageEditor::behindScreen()
{
    // Una ficha se abre en las mismas hojas que esperan atrás: mientras esté, no se pueden retratar.
    if (fichaOpen() || !m_sheet->isOpen()) {
        return {};
    }
    QWidget* page = m_corkBehind ? static_cast<QWidget*>(m_corkPage) : m_split;
    // Se muestra un momento, sin que llegue a pintarse en la ventana: así toma su medida de ahora.
    page->show();
    if (page == m_corkPage) {
        m_corkPage->setGeometry(rect());
    }
    const QPixmap picture = lookBehind();
    page->hide();
    return picture;
}

void PageEditor::deskChanged()
{
    if (m_sheet->isOpen()) {
        m_sheet->refreshBehind();
        return;
    }
    // Elegir otro color o que llegue la textura: se funde con lo que había, no cambia de golpe.
    if (m_screen == m_view && isVisible() && !m_deskLook.isNull() && m_deskLook.size() == size() * devicePixelRatioF()) {
        dissolveFrom(m_deskLook, 220);
    }
    m_deskLook = {};
    update();
    m_view->viewport()->update();
    m_compare->view()->viewport()->update();
}

void PageEditor::dissolveFrom(const QPixmap& _before, int _ms)
{
    if (_before.isNull()) {
        return;
    }
    if (Motion::dissolve(this, _before, lookBehind(), _ms)) {
        placeFloating(); // los flotantes, encima
    }
}

QPixmap PageEditor::lookBehind()
{
    if (!isVisible()) {
        return {};
    }
    if (layout()) {
        layout()->activate(); // lo que se acaba de mostrar toma ya su lugar
    }
    const qreal ratio = devicePixelRatioF();
    QPixmap picture(size() * ratio);
    picture.setDevicePixelRatio(ratio);
    QPainter p(&picture);
    Desk::instance()->paint(&p, this, rect());
    for (QWidget* page : { static_cast<QWidget*>(m_split), static_cast<QWidget*>(m_corkPage) }) {
        if (!page->isHidden()) {
            page->render(&p, page->pos(), QRegion(), QWidget::DrawChildren);
        }
    }
    return picture;
}

void PageEditor::closeScreen()
{
    if (!m_sheet->isOpen()) {
        return;
    }
    if (m_screen == m_projectPage) {
        m_projectPage->saveNow();
    }
    if (fichaOpen()) {
        // La ficha ocupa el lugar del documento: se vuelve al que estaba.
        QString file = m_lastDocument;
        if (m_project.findDocument(file).file.isEmpty()) {
            file = m_project.mainDocument().file;
        }
        m_returnToCork = m_corkBehind;
        openDocument(file);
        m_returnToCork = false;
        if (file == m_file && file == m_lastPlace && m_view->writer()) {
            auto cursor = m_view->writer()->textCursor();
            cursor.setPosition(std::min(m_lastCursor, cursor.document()->characterCount() - 1));
            m_view->writer()->setTextCursor(cursor);
            m_view->verticalScrollBar()->setValue(m_lastScroll);
        }
    } else {
        showOnly(m_corkBehind ? static_cast<QWidget*>(m_corkPage) : m_view);
        selectCurrentDocumentInList();
    }
    if (m_screen == m_corkPage) {
        m_corkPage->setFocus();
    } else if (m_screen == m_view) {
        // Dar el foco lleva la vista al cursor; aquí se vuelve justo a lo que se estaba viendo.
        auto bar = m_view->verticalScrollBar();
        const int scroll = bar->value();
        m_view->focusWriter();
        bar->setValue(scroll);
        QTimer::singleShot(0, bar, [bar, scroll] { bar->setValue(scroll); });
    }
}

void PageEditor::warmPage(QWidget* _page)
{
    m_sheet->warmUp(_page);
}

void PageEditor::adoptPage(QWidget* _page)
{
    m_sheet->adopt(_page);
}

bool PageEditor::isBusy() const
{
    return m_sheet->isOpen() || (m_corkPage->isBusy && m_corkPage->isBusy()) || m_corkPage->isVisible();
}

bool PageEditor::isScreenOpen() const
{
    return m_sheet->isOpen();
}

void PageEditor::showPage(QWidget* _page, const QString& _title)
{
    saveNow();
    if (m_screen == m_projectPage) {
        m_projectPage->saveNow();
    }
    m_extraPage = _page;
    m_extraTitle = _title;
    showOnly(_page);
}

void PageEditor::showMemory()
{
    if (!hasProject()) {
        return;
    }
    const QString folder = m_memoryPage->folder();
    QString file = m_lastFicha.value(folder);
    if (m_project.findDocument(file).file.isEmpty()) {
        // La primera de la lista: quien más sale en el guion.
        file.clear();
        for (QTreeWidgetItemIterator it(m_tree); *it && file.isEmpty(); ++it) {
            const QString candidate = (*it)->data(0, kFileRole).toString();
            if (typeOf(*it) == EntryItem && candidate.startsWith(folder + '/')) {
                file = candidate;
            }
        }
    }
    if (!file.isEmpty()) {
        openDocument(file);
        return;
    }
    if (!saveNow()) {
        return;
    }
    m_memoryPage->setHasFicha(false);
    showOnly(m_memoryPage);
}

void PageEditor::loadFicha(const QString& _text)
{
    const auto document = m_project.findDocument(m_file);
    const bool characters
        = m_file.startsWith(QLatin1String(ProjectFolder::kCharactersFolder) + '/');
    const auto type = characters ? Ficha::Type::Character : Ficha::Type::Location;

    // Bajo el nombre, cuánto aparece en el guion vigente.
    QString subtitle;
    QVector<QPair<int, QString>> scenes;
    if (const QString screenplay = m_project.currentScreenplayFile(); !screenplay.isEmpty()) {
        const auto paragraphs = Manuscript::parse(Manuscript::Kind::Screenplay,
                                                  m_project.readDocument(screenplay));
        const QString folder = characters ? ProjectFolder::kCharactersFolder
                                          : ProjectFolder::kLocationsFolder;
        const auto counts = ProjectFolder::countAppearances(paragraphs, folder, { document.title });
        const auto count = counts.value(document.title.simplified().toUpper());
        QStringList headings;
        for (const auto& paragraph : paragraphs) {
            if (paragraph.type == Manuscript::Block::SceneHeading) {
                headings.append(paragraph.text.simplified());
            }
        }
        for (const int number : count.sceneNumbers) {
            if (number > 0 && number <= headings.size()) {
                scenes.append({ number, headings.at(number - 1) });
            }
        }
        if (count.scenes > 0) {
            subtitle.clear(); // ya lo dice «Sale en N escenas»
        } else {
            subtitle = tr("Todavía no aparece en el guion");
        }
    }
    m_fichaPage->setProject(m_project, m_file);
    m_fichaPage->setPhoto(m_project.memoryPhotoPath(m_file));
    m_fichaPage->setFicha(type, document.title, _text, subtitle, m_file);
    m_fichaPage->setScenes(scenes);
}

void PageEditor::showStatistics()
{
    if (!hasProject()) {
        return;
    }
    saveNow();
    if (m_screen == m_projectPage) {
        m_projectPage->saveNow();
    }
    QVector<StatisticsPage::Version> versions;
    QString current;
    for (const auto& group : m_project.documentGroups()) {
        if (group.kind != Manuscript::Kind::Screenplay) {
            continue;
        }
        for (const auto& version : group.versions) {
            versions.append({ version.file, group.versions.size() > 1
                                                ? QString("%1 %2").arg(group.title, version.version)
                                                : group.title });
            if (version.file == m_file) {
                current = version.file;
            }
        }
    }
    if (current.isEmpty()) {
        current = m_project.currentScreenplayFile();
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    m_statisticsPage->setVersions(versions, current,
                                  [this](const QString& _file) { return computeStatistics(_file); });
    loadOtherDays();
    showWorkTime();
    QApplication::restoreOverrideCursor();
    showOnly(m_statisticsPage);
    selectCurrentDocumentInList();
}

Statistics::Report PageEditor::computeStatistics(const QString& _file)
{
    // Lo abierto con lo que aún no se guarda; lo demás, como está en disco.
    QVector<Manuscript::Paragraph> paragraphs;
    QVector<qreal> pages;
    if (_file == m_file && m_view->writer()) {
        paragraphs = m_view->writer()->paragraphs();
        // Ya está compuesto en la hoja: no hace falta componerlo otra vez.
        pages = m_view->blockPages();
    } else {
        paragraphs = Manuscript::parse(Manuscript::Kind::Screenplay, m_project.readDocument(_file));
    }
    if (pages.size() != paragraphs.size() + 1) {
        // La página compuesta con el formato estándar, en una vista que no se muestra.
        PageView measure;
        auto writer
            = measure.reset(Manuscript::Kind::Screenplay, fontFor(Manuscript::Kind::Screenplay));
        writer->setParagraphs(paragraphs, false);
        measure.layoutPageCount();
        pages = measure.blockPages();
    }
    QStringList known;
    for (const auto& entry : m_project.memoryEntries(ProjectFolder::kCharactersFolder)) {
        known.append(entry.title);
    }
    return Statistics::compute(paragraphs, pages, known);
}

void PageEditor::goToScene(const QString& _file, int _number)
{
    if (!openDocument(_file)) {
        return;
    }
    auto writer = m_view->writer();
    if (!writer) {
        return;
    }
    int scene = 0;
    const auto paragraphs = writer->paragraphs();
    for (int i = 0; i < paragraphs.size(); ++i) {
        if (paragraphs.at(i).type == Manuscript::Block::SceneHeading && ++scene == _number) {
            QTextCursor cursor(writer->document()->findBlockByNumber(i));
            writer->setTextCursor(cursor);
            m_view->revealCursor();
            m_view->focusWriter();
            return;
        }
    }
}

void PageEditor::showProjectPage()
{
    if (!hasProject()) {
        return;
    }
    saveNow();
    m_projectPage->setProject(m_project); // vuelve a leer los documentos para las casillas
    showOnly(m_projectPage);
    selectCurrentDocumentInList();
}

namespace {
/**
 * El árbol anima lo que se despliega, también si lo despliega el programa: Memoria llegaba con el grupo plegado y se abría ya a la
 * vista (23-dic). La animación es solo para lo que se pica.
 */
class NoTreeAnimation
{
public:
    explicit NoTreeAnimation(QTreeWidget* _tree)
        : m_tree(_tree)
        , m_before(_tree->isAnimated())
    {
        m_tree->setAnimated(false);
    }
    ~NoTreeAnimation() { m_tree->setAnimated(m_before); }

private:
    QTreeWidget* m_tree;
    bool m_before;
};
} // namespace

void PageEditor::selectCurrentDocumentInList()
{
    const NoTreeAnimation still(m_tree);
    const QSignalBlocker blocker(m_tree);
    m_tree->setCurrentItem(nullptr);
    m_tree->clearSelection();
    if (m_screen == m_corkPage) {
        for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
            if (typeOf(*it) == CorkBoardItem) {
                m_tree->setCurrentItem(*it);
            }
        }
        return;
    }
    if (m_screen != m_view && m_screen != m_memoryPage) {
        return;
    }
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        const QString active = comparing() && m_compareActive ? m_compare->file() : m_file;
        if (opensAFile(*it) && (*it)->data(0, kFileRole).toString() == active) {
            m_tree->setCurrentItem(*it);
            // Con la lista escondida, Qt deja para cuando se muestre el llegar hasta el elegido, y con él desplegar su grupo: ya se veía.
            m_tree->scrollToItem(*it);
            return;
        }
    }
}

void PageEditor::reloadDocumentList()
{
    const NoTreeAnimation still(m_tree);
    const QSignalBlocker blocker(m_tree);
    const int scrolled = m_tree->verticalScrollBar()->value();
    m_memoryPage->setFolders({}); // suelta los renglones que se van
    m_tree->clear();
    if (!m_project.isValid()) {
        return;
    }
    applyPreferences(); // los nombres de la memoria cuentan como palabras conocidas
    const QStringList hidden = m_project.hiddenItems();
    const auto colors = m_project.documentColors();
    const auto& c = Glass::palette();
    const QColor iconColor = Theme::between(c.onBackground, c.background);
    auto makeItem = [&](QTreeWidgetItem* _item, const QString& _text, int _type, const QString& _key,
                        const QString& _file = {}, const char* _glyph = nullptr) {
        _item->setText(0, _text);
        if (_glyph) {
            _item->setIcon(0, Theme::glyphIcon(_glyph, iconColor, 18));
        }
        _item->setData(0, kTypeRole, _type);
        _item->setData(0, kKeyRole, _key);
        _item->setData(0, kFileRole, _file);
        return _item;
    };

    // Los documentos: la página de título sola; los demás, desplegables con sus versiones.
    for (const auto& group : m_project.documentGroups()) {
        if (hidden.contains(group.title)) {
            continue;
        }
        if (group.kind == Manuscript::Kind::TitlePage || group.kind == Manuscript::Kind::Pdf) {
            auto item = makeItem(new QTreeWidgetItem(m_tree), group.title, DocumentItem,
                                 group.title, group.versions.first().file, glyphFor(group.kind));
            item->setToolTip(0, group.versions.first().file);
            continue;
        }
        auto item = makeItem(new QTreeWidgetItem(m_tree), group.title, GroupItem, group.title, {},
                             glyphFor(group.kind));
        item->setToolTip(0, Manuscript::kindDisplayName(group.kind));
        // La versión más reciente arriba; la primera, al final.
        for (auto it = group.versions.crbegin(); it != group.versions.crend(); ++it) {
            const auto& version = *it;
            auto child = makeItem(new QTreeWidgetItem(item), version.version, VersionItem,
                                  version.file, version.file, Theme::kIconText);
            const QString color = colors.value(version.file);
            if (QColor::isValidColorName(color)) {
                child->setIcon(0, Theme::glyphIcon(Theme::kIconText, QColor(color), 18));
            }
            child->setToolTip(0, version.file);
        }
    }

    // La memoria del proyecto: personajes y locaciones. Se acomoda según el guion vigente (el
    // abierto con lo no guardado, o el de disco).
    QVector<Manuscript::Paragraph> screenplay;
    if (!m_file.isEmpty() && m_kind == Manuscript::Kind::Screenplay && m_view->writer()) {
        screenplay = m_view->writer()->paragraphs();
    } else if (const QString file = m_project.currentScreenplayFile(); !file.isEmpty()) {
        screenplay = Manuscript::parse(Manuscript::Kind::Screenplay, m_project.readDocument(file));
        m_openingCountsOf = file;
    }
    const QString characters = ProjectFolder::kCharactersFolder;
    const QString locations = ProjectFolder::kLocationsFolder;
    const QList<QPair<QString, QString>> folders = {
        { characters, tr("Personajes") },
        { locations, tr("Locaciones") },
    };
    // El corcho de las ideas, en todo proyecto, antes de la memoria.
    if (!hidden.contains(QStringLiteral("corcho"))) {
        auto cork = makeItem(new QTreeWidgetItem(m_tree), tr("Corcho"), CorkBoardItem, "corcho", {},
                             Theme::kIconCorkBoard);
        cork->setToolTip(0, tr("Para vomitar las ideas: post-its, fichas, fotos e hilos"));
    }
    QTreeWidgetItem* memory = nullptr;
    QList<QPair<QString, QTreeWidgetItem*>> shownFolders;
    // La casilla "Memoria" de la pestaña del proyecto apaga la memoria entera.
    const bool memoryOff = hidden.contains(ProjectFolder::kMemoryKey);
    for (const auto& folder : folders) {
        if (memoryOff || hidden.contains(ProjectFolder::memoryKey(folder.first))) {
            continue;
        }
        if (!memory) {
            memory = makeItem(new QTreeWidgetItem(m_tree), tr("Memoria"), MemoryItem, "memoria",
                              {}, Theme::kIconMemory);
        }
        const bool isCharacters = folder.first == characters;
        auto item = makeItem(new QTreeWidgetItem(memory), folder.second, FolderItem,
                             ProjectFolder::memoryKey(folder.first), {},
                             isCharacters ? Theme::kIconCharacters : Theme::kIconLocations);
        item->setData(0, kFolderRole, folder.first);
        // Arriba lo que está en el guion vigente; lo demás, en un grupo plegado. Una sublocación
        // ("INSTITUTO MORELOS - BAÑO") va dentro de su locación si esa tiene ficha.
        auto entries = m_project.memoryEntries(folder.first);
        QStringList names;
        for (const auto& entry : entries) {
            names.append(entry.title);
        }
        const auto counts = ProjectFolder::countAppearances(screenplay, folder.first, names);
        if (m_openingProject) {
            m_openingCounts.insert(folder.first, counts);
        }
        // De quien más aparece a quien menos: el mismo número que se ve a la derecha
        // (personajes: réplicas y menciones; locaciones: escenas). Empates, por nombre.
        const auto weight = [&](const ProjectFolder::Document& _entry) {
            const auto count = counts.value(_entry.title.simplified().toUpper());
            return isCharacters ? count.total() : count.scenes;
        };
        std::stable_sort(entries.begin(), entries.end(),
                         [&](const ProjectFolder::Document& _a, const ProjectFolder::Document& _b) {
                             const int a = weight(_a);
                             const int b = weight(_b);
                             if (a != b) {
                                 return a > b;
                             }
                             return QString::localeAwareCompare(_a.title, _b.title) < 0;
                         });
        QTreeWidgetItem* outside = nullptr;
        int outsideCount = 0;
        QHash<QString, QTreeWidgetItem*> byKey; // identidad → ficha, para las sublocaciones
        static const QRegularExpression separator(R"(\s*[-–—]\s*)");
        auto place = [&](const ProjectFolder::Document& _entry, bool _children) {
            const auto count = counts.value(_entry.title.simplified().toUpper());
            const bool used = count.total() + count.scenes > 0 || screenplay.isEmpty();
            QString shown = _entry.title;
            QTreeWidgetItem* parent = nullptr;
            if (!isCharacters) {
                const auto match = separator.match(_entry.title);
                if (match.hasMatch() && match.capturedStart() > 0
                    && match.capturedEnd() < _entry.title.size()) {
                    parent = byKey.value(ProjectFolder::nameKey(_entry.title.left(match.capturedStart())));
                    if (parent) {
                        shown = _entry.title.mid(match.capturedEnd());
                    }
                }
            }
            if (_children != (parent != nullptr)) {
                return;
            }
            if (!parent) {
                if (used) {
                    parent = item;
                } else {
                    if (!outside) {
                        outside = makeItem(new QTreeWidgetItem(), {}, OutsideItem,
                                           kOutsidePrefix + folder.first);
                        outside->setToolTip(0, tr("Fichas que no aparecen en el guion vigente"));
                    }
                    parent = outside;
                    ++outsideCount;
                }
            }
            auto entryItem = makeItem(new QTreeWidgetItem(parent), shown, EntryItem, _entry.file,
                                      _entry.file,
                                      isCharacters ? Theme::kIconCharacter : Theme::kIconLocation);
            entryItem->setData(0, kNameRole, _entry.title);
            if (!_children) {
                byKey.insert(ProjectFolder::nameKey(_entry.title), entryItem);
            }
        };
        for (const auto& entry : entries) {
            place(entry, false);
        }
        for (const auto& entry : entries) {
            place(entry, true);
        }
        if (outside) {
            outside->setText(0, tr("Fuera del guion vigente (%1)").arg(outsideCount));
            outside->setForeground(0, Theme::between(c.onBackground, c.background));
            item->addChild(outside);
        }
        shownFolders.append({ folder.first, item });
    }

    // Las estadísticas del guion, al final (antes de "Añadir documento").
    bool hasScreenplay = false;
    for (const auto& group : m_project.documentGroups()) {
        hasScreenplay = hasScreenplay || group.kind == Manuscript::Kind::Screenplay;
    }
    if (hasScreenplay && !hidden.contains(QStringLiteral("estadisticas"))) {
        auto item = makeItem(new QTreeWidgetItem(m_tree), tr("Estadísticas"), StatisticsItem,
                             "estadisticas", {}, Theme::kIconStatistics);
        item->setToolTip(0, tr("La película en números y gráficas: duración, escenas, "
                               "locaciones y reparto"));
    }

    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        if ((*it)->childCount() > 0) {
            const QString key = (*it)->data(0, kKeyRole).toString();
            (*it)->setExpanded(key.startsWith(QLatin1String(kOutsidePrefix))
                                   ? m_collapsed.contains(key)
                                   : !m_collapsed.contains(key));
        }
    }
    if (!m_openingProject) {
        updateMemoryCounts();
    }
    m_memoryPage->setFolders(shownFolders);
    selectCurrentDocumentInList();
    m_tree->verticalScrollBar()->setValue(scrolled);

    // La cápsula enseña lo que el proyecto despliega.
    m_rail->setShown(SideRail::Cork, !hidden.contains(QStringLiteral("corcho")));
    m_rail->setShown(SideRail::Memory, !shownFolders.isEmpty());
    m_rail->setShown(SideRail::Statistics, hasScreenplay && !hidden.contains(QStringLiteral("estadisticas")));
    refreshDocumentsCard();
    placeFloating();
}

void PageEditor::saveCollapsed()
{
    if (!m_project.isValid()) {
        return;
    }
    QStringList keys(m_collapsed.begin(), m_collapsed.end());
    keys.sort();
    QSettings settings;
    settings.beginGroup(kCollapsedGroup);
    settings.setValue(settingsKeyFor(m_project.path()), keys);
}

void PageEditor::updateMemoryCounts()
{
    const bool show = Preferences::showAppearances();
    m_countedFile = !m_file.isEmpty() && m_kind == Manuscript::Kind::Screenplay
        ? m_file
        : m_project.currentScreenplayFile();
    QVector<Manuscript::Paragraph> screenplay;
    bool loaded = false;
    const QColor muted = Theme::between(Glass::palette().onBackground, Glass::palette().background);
    QFont font = Theme::font(Theme::FontRole::Caption);
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        auto memory = m_tree->topLevelItem(i);
        if (typeOf(memory) != MemoryItem) {
            continue;
        }
        for (int f = 0; f < memory->childCount(); ++f) {
            auto folder = memory->child(f);
            const QString name = folder->data(0, kFolderRole).toString();
            const bool characters = name == QLatin1String(ProjectFolder::kCharactersFolder);
            const auto entries = entriesUnder(folder);
            if (!show) {
                for (auto entry : entries) {
                    entry->setText(1, {});
                    entry->setToolTip(0, entry->data(0, kNameRole).toString());
                }
                continue;
            }
            // Al abrir, `reloadDocumentList` acaba de contar este mismo guion.
            const bool known = m_openingProject && m_countedFile == m_openingCountsOf && m_openingCounts.contains(name);
            if (!loaded && !known) {
                // El guion abierto, con lo que aún no se guarda; si no, el vigente en disco. Al
                // abrir un proyecto todavía no hay archivo y la hoja es la del proyecto anterior.
                if (!m_file.isEmpty() && m_kind == Manuscript::Kind::Screenplay && m_view->writer()) {
                    screenplay = m_view->writer()->paragraphs();
                } else if (const QString file = m_project.currentScreenplayFile(); !file.isEmpty()) {
                    screenplay = Manuscript::parse(Manuscript::Kind::Screenplay,
                                                   m_project.readDocument(file));
                }
                loaded = true;
            }
            QStringList names;
            for (auto entry : entries) {
                names.append(entry->data(0, kNameRole).toString());
            }
            const auto counts = known ? m_openingCounts.value(name) : ProjectFolder::countAppearances(screenplay, name, names);
            for (auto entry : entries) {
                const QString full = entry->data(0, kNameRole).toString();
                const auto count = counts.value(full.simplified().toUpper());
                const int number = characters ? count.total() : count.scenes;
                entry->setText(1, number > 0 ? QString::number(number) : QString());
                entry->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
                entry->setForeground(1, muted);
                entry->setFont(1, font);
                entry->setToolTip(
                    0, characters
                           ? tr("%1\nEn %2 escenas · %3 réplicas · %4 veces en la acción")
                                 .arg(full)
                                 .arg(count.scenes)
                                 .arg(count.dialogues)
                                 .arg(count.actions)
                           : tr("%1\nEn %2 escenas").arg(full).arg(count.scenes));
                entry->setToolTip(1, entry->toolTip(0));
            }
        }
    }
}

void PageEditor::refreshMemory()
{
    reloadDocumentList();
}

QString PageEditor::backupNow(QString* _error)
{
    if (!m_project.isValid() || !Preferences::flag(Preferences::Flag::Backups)) {
        return {};
    }
    saveAll();
    return Backups::make(m_project.path(), Preferences::backupsFolder(), Preferences::backupsCount(),
                         _error);
}

void PageEditor::backupInBackground()
{
    if (!m_project.isValid() || !Preferences::flag(Preferences::Flag::Backups)) {
        return;
    }
    saveAll();
    const QString project = m_project.path();
    const QString folder = Preferences::backupsFolder();
    const int keep = Preferences::backupsCount();
    QPointer<PageEditor> self(this);
    Cloud::pool()->start([self, project, folder, keep] {
        QString error;
        if (!Backups::make(project, folder, keep, &error).isEmpty()) {
            return;
        }
        qWarning("No se pudo hacer la copia de seguridad: %s", qUtf8Printable(error));
        QMetaObject::invokeMethod(
            qApp,
            [self, error] {
                if (self) {
                    self->m_status->setToolTip(error);
                    self->setStatus(tr("No se pudo hacer la copia de seguridad"), true);
                }
            },
            Qt::QueuedConnection);
    });
}

void PageEditor::applyRescueFolder()
{
    OpenDocument::setRescueFolder(Preferences::backupsFolder() + "/_rescate");
    // Los autoguardados de cada documento van aparte del proyecto y de las copias, con los archivos de la app.
    Autosaves::setFolder(Preferences::flag(Preferences::Flag::Backups)
                             ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/autoguardado"
                             : QString());
}

void PageEditor::applyPreferences()
{
    using Preferences::Flag;
    applyRescueFolder(); // la carpeta de copias pudo cambiar con el proyecto abierto
    if (Preferences::flag(Flag::SpellCheck)) {
        Spelling::instance().load(Preferences::dictionary());
    }
    Statistics::setSecondsPerPage(Preferences::secondsPerPage());

    WritingAids aids;
    aids.spelling = Preferences::flag(Flag::SpellCheck) && Spelling::instance().isLoaded();
    aids.punctuation = Preferences::flag(Flag::PunctuationCheck);
    aids.skipUppercase = Preferences::flag(Flag::SkipUppercase);
    aids.avoidDoubleSpaces = Preferences::flag(Flag::AvoidDoubleSpaces);
    aids.ellipsis = Preferences::flag(Flag::Ellipsis);
    aids.emDash = Preferences::flag(Flag::EmDash);
    aids.doubleCapitals = Preferences::flag(Flag::DoubleCapitals);
    const QString quotes = Preferences::quotes();
    aids.quotes = quotes == QLatin1String("latinas")    ? WritingAids::Quotes::Latin
        : quotes == QLatin1String("inglesas") ? WritingAids::Quotes::English
                                              : WritingAids::Quotes::Straight;
    aids.highlightLine = Preferences::flag(Flag::HighlightLine);
    aids.typewriter = Preferences::flag(Flag::Typewriter);
    aids.marker = Preferences::flag(Flag::Marker);
    // Los nombres de la memoria no son faltas: «Pirro», «Violeta», «Morelos».
    if (m_project.isValid()) {
        static const QRegularExpression separator(R"([^\p{L}\p{N}]+)");
        for (const auto& entry : m_project.memoryEntries(ProjectFolder::kCharactersFolder)) {
            aids.characters.append(entry.title);
        }
        for (const QString folder : { "personajes", "locaciones" }) {
            for (const auto& entry : m_project.memoryEntries(folder)) {
                for (const QString& word : entry.title.split(separator, Qt::SkipEmptyParts)) {
                    aids.knownWords.insert(ProjectFolder::nameKey(word));
                }
            }
        }
    }
    m_view->setAids(aids);
    m_compare->view()->setAids(aids);
    m_corkPage->applyMarker();
    m_bar->place();
    m_compare->bar()->place();

    // Las fichas y la página del proyecto se revisan con lo mismo que el guion.
    Proofing::Settings proofing;
    proofing.spelling = aids.spelling;
    proofing.punctuation = aids.punctuation;
    proofing.skipUppercase = aids.skipUppercase;
    proofing.knownWords = aids.knownWords;
    Proofing::setSettings(proofing);
}

void PageEditor::tidyMemory()
{
    if (!hasProject()) {
        return;
    }
    saveNow();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto plan = MemoryTidy::plan(m_project);
    QApplication::restoreOverrideCursor();
    if (plan.isEmpty()) {
        QMessageBox::information(this, tr("Ordenar la memoria"),
                                 tr("La memoria ya está en orden: no hay fichas repetidas ni vacías "
                                    "fuera de los guiones."));
        return;
    }
    QMessageBox box(QMessageBox::Question, tr("Ordenar la memoria"),
                    tr("Se juntan %1 fichas repetidas (por un acento o un guion) y %2 fichas vacías "
                       "que no aparecen en ninguna versión del guion van a la carpeta _papelera "
                       "del proyecto. No se borra nada, y una ficha con datos nunca sale.")
                        .arg(plan.merges.size())
                        .arg(plan.discards.size()),
                    QMessageBox::Ok | QMessageBox::Cancel, this);
    box.setDetailedText(MemoryTidy::describe(plan).join('\n'));
    box.button(QMessageBox::Ok)->setText(tr("Ordenar"));
    if (box.exec() != QMessageBox::Ok) {
        return;
    }
    // Si lo abierto es una ficha que se va, se pasa antes al documento principal.
    if (ProjectFolder::isMemoryFile(m_file)) {
        bool leaving = plan.discards.contains(m_file);
        for (const auto& merge : plan.merges) {
            leaving = leaving || merge.others.contains(m_file) || merge.keep == m_file;
        }
        if (leaving) {
            openDocument(m_project.mainDocument().file);
        }
    }
    QString error;
    const auto before = ProjectUndo::readMemory(m_project);
    if (!MemoryTidy::apply(m_project, plan, &error)) {
        QMessageBox::warning(this, tr("Ordenar la memoria"), error);
    }
    rememberMemory(before, tr("ordenar la memoria"));
    reloadDocumentList();
}

void PageEditor::onCursorMoved()
{
    m_sinceActivity.restart();
    updateBlockLabel();
    auto writer = m_view->writer();
    if (!writer || m_loading || m_kind != Manuscript::Kind::Screenplay) {
        return;
    }
    const int current = writer->textCursor().blockNumber();
    if (m_lastBlock >= 0 && m_lastBlock != current) {
        createMemoryFromBlock(m_lastBlock, true);
    }
    m_lastBlock = current;
}

void PageEditor::createMemoryFromBlock(int _blockNumber, bool _headingsToo)
{
    auto writer = m_view->writer();
    if (!writer || !m_project.isValid() || m_kind != Manuscript::Kind::Screenplay) {
        return;
    }
    const QStringList hidden = m_project.hiddenItems();
    if (hidden.contains(ProjectFolder::kMemoryKey)) {
        return;
    }
    const QTextBlock block = writer->document()->findBlockByNumber(_blockNumber);
    if (!block.isValid() || block.text().trimmed().isEmpty()) {
        return;
    }
    using Manuscript::Block;
    const auto typeOfBlock = [](const QTextBlock& _block) {
        return PageFormat::blockType(Manuscript::Kind::Screenplay, _block.blockFormat());
    };
    QString folder;
    QString name;
    const Block type = typeOfBlock(block);
    if (type == Block::Dialogue && Preferences::createCharactersOnDialogue()) {
        // El personaje que dice este diálogo: el renglón de personaje de arriba.
        for (auto previous = block.previous(); previous.isValid(); previous = previous.previous()) {
            const Block previousType = typeOfBlock(previous);
            if (previousType == Block::Character) {
                folder = ProjectFolder::kCharactersFolder;
                name = ProjectFolder::characterName(previous.text());
                break;
            }
            if (previousType != Block::Dialogue && previousType != Block::Parenthetical) {
                break;
            }
        }
    } else if (type == Block::SceneHeading && _headingsToo
               && Preferences::createLocationsOnHeading()) {
        folder = ProjectFolder::kLocationsFolder;
        name = ProjectFolder::locationName(block.text());
    }
    if (name.isEmpty() || hidden.contains(ProjectFolder::memoryKey(folder))) {
        return;
    }
    QString error;
    if (m_project.ensureMemoryEntry(folder, name, &error)) {
        // Sin desplegar Memoria: el panel se queda como el autor lo dejó.
        reloadDocumentList();
    } else if (!error.isEmpty()) {
        m_status->setToolTip(error);
        setStatus(tr("No se pudo crear la ficha de %1").arg(name), true);
    }
}

void PageEditor::showTreeMenu(const QPoint& _pos)
{
    auto item = m_tree->itemAt(_pos);
    const int type = typeOf(item);
    if (type != EntryItem && type != FolderItem) {
        showItemMenu(MemoryItem, {}, {}, m_tree->viewport()->mapToGlobal(_pos));
        return;
    }
    showItemMenu(type, item->data(0, kFileRole).toString(), item->data(0, kFolderRole).toString(),
                 m_tree->viewport()->mapToGlobal(_pos));
}

void PageEditor::showItemMenu(int type, const QString& target, const QString& folder, const QPoint& _at)
{
    // El menú no abre nada: actúa sobre lo tocado. En un documento con versiones, _target es su
    // versión más reciente.
    // Para cambiar nombre o quitar, lo tocado se abre antes (esas acciones siguen a lo abierto).
    auto openingFirst = [this, target](void (PageEditor::*_action)()) {
        return [this, target, _action] {
            if (!target.isEmpty() && target != m_file) {
                openDocument(target);
            }
            (this->*_action)();
        };
    };

    QMenu menu(this);
    // Comparar lado a lado: lo abierto se queda a la izquierda y lo tocado se abre a la
    // derecha; las dos hojas se editan a la vez.
    if (m_screen == m_view && !fichaOpen() && !target.isEmpty() && target != m_file
        && !ProjectFolder::isMemoryFile(target) && target != m_compare->file()) {
        menu.addAction(tr("Comparar lado a lado"), this, [this, target] { compareWith(target); });
        menu.addSeparator();
    }
    if (comparing()) {
        menu.addAction(tr("Cerrar la comparación"), this, &PageEditor::closeCompare);
        menu.addSeparator();
    }
    switch (type) {
    case MemoryItem:
        menu.addAction(tr("Traer los personajes del guion"), this,
                       [this] { fillMemoryFromScreenplay(ProjectFolder::kCharactersFolder); });
        menu.addAction(tr("Traer las locaciones del guion"), this,
                       [this] { fillMemoryFromScreenplay(ProjectFolder::kLocationsFolder); });
        menu.addSeparator();
        menu.addAction(tr("Ordenar la memoria…"), this, &PageEditor::tidyMemory);
        break;
    case FolderItem: {
        const bool characters = folder == QLatin1String(ProjectFolder::kCharactersFolder);
        menu.addAction(characters ? tr("Nuevo personaje…") : tr("Nueva locación…"), this,
                       [this, folder] { newMemoryEntry(folder); });
        menu.addAction(characters ? tr("Traer los personajes del guion")
                                  : tr("Traer las locaciones del guion"),
                       this, [this, folder] { fillMemoryFromScreenplay(folder); });
        break;
    }
    case EntryItem:
        menu.addAction(tr("Cambiar nombre…"), this,
                       openingFirst(&PageEditor::renameCurrentDocument));
        menu.addSeparator();
        menu.addAction(tr("Quitar la ficha…"), this,
                       openingFirst(&PageEditor::removeCurrentDocument));
        break;
    case VersionItem: {
        menu.addAction(tr("Crear una versión a partir de esta…"), this,
                       [this, target] { addVersion(target); });
        auto colors = menu.addMenu(tr("Color"));
        const QString current = m_project.documentColor(target);
        const QList<QPair<QString, QString>> palette = {
            { "#fe0000", tr("Rojo") },     { "#ff7401", tr("Naranja") }, { "#ffd302", tr("Amarillo") },
            { "#00c853", tr("Verde") },    { "#06e3e4", tr("Turquesa") }, { "#0046f4", tr("Azul") },
            { "#4f18ff", tr("Violeta") },  { "#e91e63", tr("Rosa") },    { "#8d6e63", tr("Café") },
            { "#9e9e9e", tr("Gris") },
        };
        for (const auto& [hex, name] : palette) {
            QPixmap swatch(28, 28);
            swatch.setDevicePixelRatio(2);
            swatch.fill(Qt::transparent);
            QPainter painter(&swatch);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(hex));
            painter.drawEllipse(QRectF(1, 1, 12, 12));
            painter.end();
            auto action = colors->addAction(QIcon(swatch), name, this,
                                            [this, target, hex = hex] { setCurrentColor(hex, target); });
            action->setCheckable(true);
            action->setChecked(current.compare(hex, Qt::CaseInsensitive) == 0);
        }
        colors->addSeparator();
        colors->addAction(tr("Sin color"), this, [this, target] { setCurrentColor({}, target); })
            ->setEnabled(!current.isEmpty());
        menu.addSeparator();
        menu.addAction(tr("Quitar esta versión…"), this,
                       openingFirst(&PageEditor::removeCurrentDocument));
        break;
    }
    case DocumentItem:
    case GroupItem: {
        if (type == GroupItem) {
            menu.addAction(tr("Nueva versión en blanco…"), this,
                           [this, target] { addVersion(target, true); });
        }
        menu.addAction(tr("Nuevo documento…"), this, &PageEditor::newDocument);
        menu.addSeparator();
        menu.addAction(tr("Cambiar nombre…"), this,
                       openingFirst(&PageEditor::renameCurrentDocument));
        menu.addAction(tr("Subir"), this, [this, target] { moveCurrentDocument(-1, target); });
        menu.addAction(tr("Bajar"), this, [this, target] { moveCurrentDocument(1, target); });
        if (type == DocumentItem || m_project.groupOf(target).versions.size() <= 1) {
            menu.addSeparator();
            menu.addAction(tr("Quitar del proyecto…"), this,
                           openingFirst(&PageEditor::removeCurrentDocument));
        }
        break;
    }
    default:
        menu.addAction(tr("Nuevo documento…"), this, &PageEditor::newDocument);
        break;
    }
    menu.exec(_at);
}

QStringList PageEditor::openableFiles() const
{
    QStringList files;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        if (opensAFile(*it)) {
            files.append((*it)->data(0, kFileRole).toString());
        }
    }
    return files;
}

void PageEditor::syncTitlePageVersion(const ProjectFolder::Document& _document)
{
    if (_document.version.isEmpty()) {
        return;
    }
    const auto main = m_project.groupOf(m_project.mainDocument().file);
    if (_document.kind != main.kind || _document.title != main.title) {
        return;
    }
    QString error;
    if (!m_project.setTitlePageVersion(_document.version, &error)) {
        m_status->setToolTip(error);
        setStatus(tr("No se pudo poner la versión en la página de título"), true);
    }
}

void PageEditor::fillBlockChooser()
{
    m_bar->fillBlocks(m_kind);
    m_bar->setDocument(m_project, fichaOpen() ? QString() : m_file, fichaOpen() ? Manuscript::Kind::Screenplay : m_kind);
}

QRect PageEditor::railRect() const
{
    const QSize size = m_rail->wanted();
    // Centrada a lo alto, sin tocar lo de la esquina.
    // Con una pantalla encima del corcho se guarda su lugar al botón de ubicación: la cápsula no brinca.
    const bool center = m_corkBehind;
    const int corner = height() - kMargin - aulaButtonSize() - kStack - roundButton()
        - (center ? kStack + roundButton() : 0);
    const int y = std::max(kMargin, std::min((height() - size.height()) / 2, corner - kMargin - size.height()));
    return QRect(QPoint(kMargin, y), size);
}

QRect PageEditor::cardRect(GlassCard* _card) const
{
    // Centradas en la ventana (el autor), junto a la cápsula. Con la misma orilla en los cuatro lados.
    const int x = kMargin + SideRail::widthNow() + kMargin;
    const int full = Widgets::px(kCardWidth);
    const int wanted = _card == m_documentsCard ? m_documentsCard->preferredWidth(full) : full;
    const int w = std::min(wanted, width() - x - kMargin);
    // Siempre debajo de la barra de arriba, que no se mueve (el autor, 21-dic): nunca se enciman.
    int top = m_screen == m_corkPage ? m_corkPage->barsBottom(x, x + w) : m_bar->bottomEdge();
    if (m_screen != m_corkPage && comparing() && x + w > m_view->width()) {
        top = std::max(top, m_compare->bar()->bottomEdge());
    }
    top += kMargin;
    const int h = std::min(_card->wantedHeight(w), height() - top - kMargin);
    return QRect(x, std::max(top, (height() - h) / 2), w, h);
}

void PageEditor::toggleCard(GlassCard* _card, QWidget* _anchor)
{
    m_sinceMenu.start();
    if (!hasProject()) {
        return;
    }
    // Una tarjeta nunca se encima en una pantalla (el autor, 22-dic): primero se cierra la pantalla. La tuerca,
    // con los ajustes abiertos, solo los cierra: de ahí salieron.
    auto keeper = Menus::Keeper::instance();
    if (m_sheet->isOpen()) {
        const bool settings = _card == m_deskCard && m_screen == m_extraPage;
        closeScreen();
        if (!settings) {
            keeper->openAfter(m_sheet->panel(), _card, [this, _card, _anchor] {
                if (!_card->isOpen() && !m_sheet->isOpen()) {
                    toggleCard(_card, _anchor);
                }
            });
        }
        return;
    }
    if (keeper->waiting()) {
        const bool same = keeper->waiting() == _card; // se arrepintió antes de que saliera
        keeper->forgetWaiting();
        if (same) {
            return;
        }
    }
    if (_card->isOpen()) {
        _card->dismiss();
        return;
    }
    if (_card == m_documentsCard) {
        m_documentsCard->refresh(m_project, m_file, m_compare->file(), m_screen == m_view && !fichaOpen());
        m_documentsCard->reset();
    }
    _card->setAnchor(_anchor);
    // Encima de las hojas, que no se mueven (el autor, 22-dic: «se mueve algo en el documento abierto detrás»).
    _card->open(cardRect(_card));
}

void PageEditor::refreshDocumentsCard()
{
    if (m_documentsCard->isOpen()) {
        m_documentsCard->refresh(m_project, m_file, m_compare->file(), m_screen == m_view && !fichaOpen());
        if (!m_documentsCard->isMoving()) {
            m_documentsCard->place(cardRect(m_documentsCard));
        }
    }
}

void PageEditor::onRailPressed(int _item)
{
    const auto toggle = [this](QWidget* _page, void (PageEditor::*_show)()) {
        if (m_screen == _page) {
            closeScreen();
        } else {
            (this->*_show)();
        }
    };
    switch (_item) {
    case SideRail::Projects:
        emit backRequested();
        break;
    case SideRail::Project:
        toggle(m_projectPage, &PageEditor::showProjectPage);
        break;
    case SideRail::Documents:
        toggleCard(m_documentsCard, m_rail->button(SideRail::Documents));
        break;
    case SideRail::Cork:
        if (m_screen == m_corkPage) {
            showOnly(m_view); // el mismo icono lleva de vuelta a las hojas
            selectCurrentDocumentInList();
            m_view->focusWriter();
        } else {
            showCork();
        }
        break;
    case SideRail::Memory:
        toggle(m_memoryPage, &PageEditor::showMemory);
        break;
    case SideRail::Statistics:
        toggle(m_statisticsPage, &PageEditor::showStatistics);
        break;
    case SideRail::Export:
        toggleCard(m_exportCard, m_rail->button(SideRail::Export));
        break;
    }
}

void PageEditor::placeFloating()
{
    // El selector, arriba al centro de las hojas, sin encimarse con los menús de la izquierda.
    m_corkPage->setLeftInset(documentsVisible() ? kMargin + SideRail::widthNow() + kMargin : 0);
    m_bar->place();
    if (comparing()) {
        m_compare->bar()->place();
    }
    if (m_corkPage->isVisibleTo(this)) {
        const QRect area(0, m_topBar->isVisible() ? m_topBar->height() : 0, width(),
                         height() - (m_topBar->isVisible() ? m_topBar->height() : 0));
        if (m_corkPage->geometry() != area) {
            m_corkPage->setGeometry(area);
        }
        m_corkPage->lower();
    }
    if (m_sheet->isOpen() && m_sheet->geometry() != rect()) {
        m_sheet->setGeometry(rect());
    }
    // La esquina: el logo y, encima, la tuerca (y en el corcho, volver a donde están las cosas).
    m_aulaButton->move(kMargin + 2, height() - kMargin - m_aulaButton->height());
    const int column = kMargin + (SideRail::widthNow() - roundButton()) / 2;
    m_gearButton->move(column, m_aulaButton->y() - kStack - roundButton());
    m_centerButton->move(column, (documentsVisible() ? m_gearButton->y() : m_aulaButton->y()) - kStack - roundButton());
    // Al abrir una hoja del corcho se va con un fundido y al cerrarla vuelve igual (el autor, 21-dic:
    // «desaparecen sin más»). Fuera del corcho, al instante.
    const bool onCork = hasProject() && m_screen == m_corkPage;
    m_centerButton->fade(onCork && !m_corkPage->documentView() && !m_corkPage->deckOpen(), onCork ? Menus::kButtonMs : 0);
    if (m_rail->isOpen() && m_rail->finalRect() != railRect()) {
        m_rail->place(railRect());
    }
    for (GlassCard* card : std::as_const(m_cards)) {
        if (card->isOpen() && !card->isMoving() && card->finalRect() != cardRect(card)) {
            card->place(cardRect(card));
        }
    }
    for (QWidget* widget : { static_cast<QWidget*>(m_centerButton), static_cast<QWidget*>(m_gearButton),
                             static_cast<QWidget*>(m_rail), static_cast<QWidget*>(m_aulaButton),
                             static_cast<QWidget*>(m_documentsCard), static_cast<QWidget*>(m_exportCard),
                             static_cast<QWidget*>(m_deskCard) }) {
        widget->raise();
    }
}

PageView* PageEditor::activeView() const
{
    // Un documento abierto sobre el corcho: los atajos de las hojas (⌘1…, ⌘F, ⌘Z) van a él.
    if (m_screen == m_corkPage && m_corkPage->documentView()) {
        return m_corkPage->documentView();
    }
    return comparing() && m_compareActive ? m_compare->view() : m_view;
}

PaneBar* PageEditor::activeBar() const
{
    if (m_screen == m_corkPage && m_corkPage->documentEditor()) {
        return m_corkPage->documentEditor()->bar();
    }
    return comparing() && m_compareActive ? m_compare->bar() : m_bar;
}

Manuscript::Kind PageEditor::activeKind() const
{
    if (m_screen == m_corkPage && m_corkPage->documentEditor()) {
        return m_corkPage->documentEditor()->kind();
    }
    return comparing() && m_compareActive ? m_compare->kind() : m_kind;
}

bool PageEditor::comparing() const
{
    return !m_compare->file().isEmpty();
}

void PageEditor::setCompareActive(bool _active)
{
    m_compareActive = _active && comparing();
    // Cada hoja tiene su widget al centro; se ve el de la hoja donde se escribe.
    m_bar->setVisible(!m_compareActive);
    m_compare->bar()->setVisible(m_compareActive);
    placeFloating();
    selectCurrentDocumentInList(); // en el panel se marca lo de la hoja activa
    publishState();
}

void PageEditor::updatePaneNames()
{
    if (!comparing()) {
        m_bar->setName({}, false);
        return;
    }
    const auto document = m_project.findDocument(m_file);
    m_bar->setName(document.version.isEmpty() ? document.title
                                              : document.title + " · " + document.version,
                   false);
}

void PageEditor::openFromList(const QString& _file)
{
    if (comparing() && m_compareActive && m_screen == m_view
        && !ProjectFolder::isMemoryFile(_file)) {
        if (_file == m_compare->file()) {
            m_compare->view()->focusWriter();
        } else if (_file == m_file) {
            setCompareActive(false);
            m_view->focusWriter();
        } else {
            QString error;
            const auto kind = m_project.findDocument(_file).kind;
            if (!m_compare->open(m_project, _file, fontFor(kind, _file), &error)) {
                setStatus(tr("No se pudo abrir %1").arg(_file), true);
                m_status->setToolTip(error);
                return;
            }
            m_compare->view()->focusWriter();
        }
        selectCurrentDocumentInList();
        return;
    }
    openDocument(_file);
}

void PageEditor::compareWith(const QString& _file)
{
    if (!hasProject() || _file.isEmpty() || _file == m_file || fichaOpen()
        || ProjectFolder::isMemoryFile(_file)) {
        return;
    }
    saveNow();
    QString error;
    const bool wasComparing = comparing();
    const auto kind = m_project.findDocument(_file).kind;
    if (!m_compare->open(m_project, _file, fontFor(kind, _file), &error)) {
        setStatus(tr("No se pudo abrir %1").arg(_file), true);
        m_status->setToolTip(error);
        return;
    }
    if (!wasComparing || m_zoomBeforeCompare <= 0) {
        m_zoomBeforeCompare = m_view->zoom();
    }
    showOnly(m_view);
    m_compare->show();
    // Mitad y mitad.
    const int half = std::max(1, m_split->width() / 2);
    m_split->setSizes({ half, half });
    updatePaneNames();
    setCompareActive(true);
    refreshDocumentsCard();
    m_compare->view()->focusWriter();
    // Ya repartido el ancho, que cada hoja quepa en su mitad.
    QTimer::singleShot(0, this, [this] {
        m_view->zoomToWidth();
        m_compare->view()->zoomToWidth();
        placeFloating();
    });
}

void PageEditor::closeCompare()
{
    if (!comparing()) {
        return;
    }
    if (!m_compare->close()) {
        return; // no se pudo guardar: la hoja se queda, con su aviso
    }
    m_compare->hide();
    setCompareActive(false);
    updatePaneNames();
    const qreal zoom = m_zoomBeforeCompare;
    m_zoomBeforeCompare = 0;
    QTimer::singleShot(0, this, [this, zoom] {
        if (zoom > 0) {
            m_view->setZoom(zoom);
        }
        placeFloating();
    });
    if (!fichaOpen()) {
        m_view->focusWriter();
    }
}

void PageEditor::resizeEvent(QResizeEvent* _event)
{
    QWidget::resizeEvent(_event);
    placeFloating();
}

bool PageEditor::eventFilter(QObject* _watched, QEvent* _event)
{
    // Un PDF soltado sobre las hojas entra al proyecto.
    if (_event->type() == QEvent::DragEnter || _event->type() == QEvent::DragMove || _event->type() == QEvent::Drop) {
        auto drop = static_cast<QDropEvent*>(_event);
        QStringList paths;
        for (const QUrl& url : drop->mimeData()->urls()) {
            if (url.isLocalFile() && ProjectFolder::isPdf(url.toLocalFile())) {
                paths << url.toLocalFile();
            }
        }
        if (!paths.isEmpty()) {
            drop->setDropAction(Qt::CopyAction);
            drop->accept();
            if (_event->type() == QEvent::Drop) {
                QTimer::singleShot(0, this, [this, paths] { importPdf(paths); });
            }
            return true;
        }
    }
    if ((_watched == m_view || (m_compare && _watched == m_compare->view())) && (_event->type() == QEvent::Resize || _event->type() == QEvent::Show)) {
        // Al terminar el cambio de tamaño, cuando la vista ya acomodó su área visible.
        QTimer::singleShot(0, this, &PageEditor::placeFloating);
    }
    return QWidget::eventFilter(_watched, _event);
}

void PageEditor::startSearch()
{
    if (!hasProject()) {
        return;
    }
    activeBar()->startSearch();
}

void PageEditor::closeSearch()
{
    activeBar()->closeSearch();
}

void PageEditor::findText(bool _backward, bool _fromSelectionStart)
{
    activeBar()->find(_backward, _fromSelectionStart);
}

QString PageEditor::sceneNumbers() const
{
    switch (m_view->sceneNumbers()) {
    case PageView::SceneNumbers::Both:
        return "ambos";
    case PageView::SceneNumbers::None:
        return "ninguno";
    case PageView::SceneNumbers::Left:
        break;
    }
    return "izquierda";
}

void PageEditor::setSceneNumbers(const QString& _where)
{
    const auto where = _where == "ambos"     ? PageView::SceneNumbers::Both
        : _where == "ninguno" ? PageView::SceneNumbers::None
                              : PageView::SceneNumbers::Left;
    m_view->setSceneNumbers(where);
    m_compare->view()->setSceneNumbers(where);
    QSettings().setValue(kSceneNumbersKey, sceneNumbers());
}

void PageEditor::newDocument()
{
    if (!m_project.isValid()) {
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Nuevo documento"));
    auto name = new QLineEdit(&dialog);
    name->setPlaceholderText(tr("Notas, Sinopsis, Segunda versión…"));
    auto kind = new QComboBox(&dialog);
    for (auto option : { Manuscript::Kind::Screenplay, Manuscript::Kind::Novel,
                         Manuscript::Kind::Poem, Manuscript::Kind::TitlePage }) {
        kind->addItem(Manuscript::kindDisplayName(option), int(option));
    }
    kind->setCurrentIndex(kind->findData(int(m_project.kind())));
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Crear"));
    auto form = new QFormLayout;
    form->addRow(tr("Nombre"), name);
    form->addRow(tr("Tipo"), kind);
    auto layout = new QVBoxLayout(&dialog);
    layout->addLayout(form);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.setMinimumWidth(380);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const auto chosen = Manuscript::Kind(kind->currentData().toInt());
    QString text;
    if (chosen == Manuscript::Kind::TitlePage) {
        const auto main = m_project.groupOf(m_project.mainDocument().file);
        text = Manuscript::write(
            chosen, Manuscript::titlePageTemplate(
                        m_project.title(), m_project.kind(),
                        main.versions.isEmpty() ? QString(Manuscript::kFirstVersion)
                                                : main.versions.last().version,
                        effectiveAuthor()));
    }
    QString error;
    const auto document = m_project.addDocument(chosen, name->text(), text, &error);
    if (document.file.isEmpty()) {
        QMessageBox::warning(this, tr("Nuevo documento"), error);
        return;
    }
    const QString was = m_file;
    reloadDocumentList();
    openDocument(document.file);
    rememberCreated(document.file, tr("crear «%1»").arg(document.title), was);
}

void PageEditor::renameCurrentDocument()
{
    if (!m_project.isValid() || m_file.isEmpty()) {
        return;
    }
    const auto document = m_project.findDocument(m_file);
    const bool memory = ProjectFolder::isMemoryFile(m_file);
    bool ok = false;
    const QString title = QInputDialog::getText(
        this, memory ? tr("Cambiar nombre de la ficha") : tr("Cambiar nombre"), tr("Nombre"),
        QLineEdit::Normal, document.title, &ok);
    if (!ok || title.trimmed().isEmpty() || title.simplified() == document.title) {
        return;
    }
    if (const QString error = renameDocument(m_file, title); !error.isEmpty()) {
        QMessageBox::warning(this, tr("Cambiar nombre"), error);
    }
}

QString PageEditor::renameDocument(const QString& _file, const QString& _title)
{
    const QString before = m_project.findDocument(_file).title;
    QString error;
    auto now = std::make_shared<QString>();
    if (!applyRename(_file, _title, now.get(), &error)) {
        return error.isEmpty() ? tr("No se pudo cambiar el nombre.") : error;
    }
    if (*now == _file && m_project.findDocument(*now).title == before) {
        return {};
    }
    auto old = std::make_shared<QString>(_file);
    remember(stepsFor(_file), tr("cambiar el nombre de «%1»").arg(before),
             [this, before, now, old](QString* _error) { return applyRename(*now, before, old.get(), _error); },
             [this, _title, now, old](QString* _error) { return applyRename(*old, _title, now.get(), _error); });
    return {};
}

bool PageEditor::applyRename(const QString& _file, const QString& _title, QString* _now, QString* _error)
{
    *_now = _file;
    if (!ProjectFolder::isMemoryFile(_file)) {
        if (!m_project.renameDocument(_file, _title, _error)) {
            return false;
        }
        reloadDocumentList();
        emit documentChanged();
        return true;
    }
    // La ficha se llama como su archivo: se guarda, se renombra y se sigue en el nuevo.
    const bool open = m_file == _file;
    if (open && !saveNow()) {
        *_error = tr("No se pudieron guardar los últimos cambios.");
        return false;
    }
    const QString folder = _file.section('/', 0, 0);
    QStringList before;
    for (const auto& entry : m_project.memoryEntries(folder)) {
        before.append(entry.file);
    }
    if (open && !m_watcher->files().isEmpty()) {
        m_watcher->removePaths(m_watcher->files());
    }
    if (!m_project.renameDocument(_file, _title, _error)) {
        if (open) {
            watchFile();
        }
        return false;
    }
    for (const auto& entry : m_project.memoryEntries(folder)) {
        if (!before.contains(entry.file)) {
            *_now = entry.file;
        }
    }
    // Su credencial en el corcho, si tiene, la sigue.
    if (QFileInfo::exists(m_project.documentPath(CorkBoard::kFile)) && m_corkPage->setProject(m_project)) {
        m_corkPage->fileRenamed(_file, *_now);
    }
    if (open) {
        m_file = *_now;
        m_document.setFile(m_file);
        watchFile();
        QSettings settings;
        settings.beginGroup(kLastDocumentGroup);
        settings.setValue(settingsKeyFor(m_project.path()), m_file);
        settings.endGroup();
    }
    reloadDocumentList();
    emit documentChanged();
    return true;
}

void PageEditor::renameCurrentVersion()
{
    const auto document = m_project.findDocument(m_file);
    if (document.version.isEmpty()) {
        return;
    }
    bool ok = false;
    const QString version = QInputDialog::getText(this, tr("Cambiar nombre de la versión"),
                                                  tr("Versión"), QLineEdit::Normal,
                                                  document.version, &ok);
    if (!ok || version.simplified().isEmpty() || version.simplified() == document.version) {
        return;
    }
    QString error;
    if (!m_project.setVersion(m_file, version, &error)) {
        QMessageBox::warning(this, tr("Cambiar nombre de la versión"), error);
        return;
    }
    syncTitlePageVersion(m_project.findDocument(m_file));
    reloadDocumentList();
    emit documentChanged();
    const auto put = [this, file = m_file](const QString& _version, QString* _error) {
        if (!m_project.setVersion(file, _version, _error)) {
            return false;
        }
        if (file == m_file) {
            syncTitlePageVersion(m_project.findDocument(file));
        }
        reloadDocumentList();
        emit documentChanged();
        return true;
    };
    remember(m_documentSteps, tr("cambiar el nombre de la versión"),
             [put, was = document.version](QString* _error) { return put(was, _error); },
             [put, version](QString* _error) { return put(version, _error); });
}

void PageEditor::setCurrentColor(const QString& _color, const QString& _file)
{
    const QString file = _file.isEmpty() ? m_file : _file;
    if (!m_project.isValid() || file.isEmpty()) {
        return;
    }
    QString error;
    const QString before = m_project.documentColor(file);
    const auto put = [this, file](const QString& _to, QString* _error) {
        const bool done = m_project.setDocumentColor(file, _to, _error);
        reloadDocumentList();
        return done;
    };
    if (!put(_color, &error)) {
        QMessageBox::warning(this, tr("Color"), error);
        return;
    }
    if (before != _color) {
        remember(m_documentSteps, tr("el color"), [put, before](QString* _error) { return put(before, _error); },
                 [put, _color](QString* _error) { return put(_color, _error); });
    }
}

void PageEditor::addVersion(const QString& _file, bool _blank)
{
    if (!m_project.isValid()) {
        return;
    }
    // La copia sale de lo abierto, si es de ese documento; si no, de su última versión.
    QString source = _file.isEmpty() ? m_file : _file;
    const auto group = m_project.groupOf(source);
    if (group.versions.isEmpty() || group.kind == Manuscript::Kind::TitlePage || group.kind == Manuscript::Kind::Pdf) {
        return;
    }
    QString from;
    for (const auto& version : group.versions) {
        if (version.file == source) {
            from = version.version;
        }
    }
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, _blank ? tr("Nueva versión en blanco") : tr("Nueva versión"),
        _blank ? tr("Nueva versión de «%1», en blanco.").arg(group.title)
               : tr("Nueva versión de «%1». Empieza como copia de la %2.").arg(group.title, from),
        QLineEdit::Normal, m_project.nextVersion(source), &ok);
    if (!ok || name.simplified().isEmpty()) {
        return;
    }
    if (const QString error = createVersion(source, name, _blank); !error.isEmpty()) {
        QMessageBox::warning(this, tr("Nueva versión"), error);
    }
}

QString PageEditor::createVersion(const QString& _source, const QString& _name, bool _blank)
{
    // La copia sale del disco: lo pendiente de las dos hojas tiene que estar ahí.
    if (!saveAll()) {
        return tr("No se pudieron guardar los últimos cambios, así que no se creó.");
    }
    QString error;
    const auto created = m_project.addVersion(_source, _name, &error, !_blank);
    if (created.file.isEmpty()) {
        return error.isEmpty() ? tr("No se pudo crear la versión.") : error;
    }
    m_collapsed.remove(m_project.groupOf(created.file).title);
    const QString was = m_file;
    reloadDocumentList();
    openDocument(created.file);
    rememberCreated(created.file, tr("crear la versión %1").arg(created.version), was);
    return {};
}

void PageEditor::moveCurrentDocument(int _delta, const QString& _file)
{
    auto groups = m_project.documentGroups();
    const auto current = m_project.groupOf(_file.isEmpty() ? m_file : _file);
    int index = -1;
    for (int i = 0; i < groups.size(); ++i) {
        if (groups.at(i).kind == current.kind && groups.at(i).title == current.title) {
            index = i;
        }
    }
    if (index < 0) {
        return;
    }
    // Salta lo que no se despliega: subir es pasar al de arriba que se ve.
    const QStringList hidden = m_project.hiddenItems();
    int target = index + _delta;
    while (target >= 0 && target < groups.size() && hidden.contains(groups.at(target).title)) {
        target += _delta;
    }
    if (target < 0 || target >= groups.size()) {
        return;
    }
    groups.move(index, target);
    QVector<ProjectFolder::Document> documents;
    for (const auto& group : std::as_const(groups)) {
        documents += group.versions;
    }
    QString error;
    QStringList before, after;
    for (const auto& document : m_project.documents()) {
        before.append(document.file);
    }
    for (const auto& document : std::as_const(documents)) {
        after.append(document.file);
    }
    if (!m_project.setDocuments(documents, &error)) {
        QMessageBox::warning(this, tr("Mover documento"), error);
        return;
    }
    reloadDocumentList();
    const auto put = [this](const QStringList& _order, QString* _error) {
        const bool done = ProjectUndo::putInOrder(m_project, _order, _error);
        reloadDocumentList();
        return done;
    };
    remember(m_documentSteps, tr("mover «%1»").arg(current.title), [put, before](QString* _error) { return put(before, _error); },
             [put, after](QString* _error) { return put(after, _error); });
}

void PageEditor::newMemoryEntry(const QString& _folder)
{
    if (!m_project.isValid()) {
        return;
    }
    const bool characters = _folder == QLatin1String(ProjectFolder::kCharactersFolder);
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, characters ? tr("Nuevo personaje") : tr("Nueva locación"), tr("Nombre"),
        QLineEdit::Normal, {}, &ok);
    if (!ok || name.trimmed().isEmpty()) {
        return;
    }
    QString error;
    const auto entry = m_project.addMemoryEntry(_folder, name, &error);
    if (entry.file.isEmpty()) {
        QMessageBox::warning(this, characters ? tr("Nuevo personaje") : tr("Nueva locación"),
                             error);
        return;
    }
    m_collapsed.remove("memoria");
    m_collapsed.remove(ProjectFolder::memoryKey(_folder));
    const QString was = m_file;
    reloadDocumentList();
    openDocument(entry.file);
    rememberCreated(entry.file, tr("crear la ficha «%1»").arg(entry.title), was);
}

void PageEditor::fillMemoryFromScreenplay(const QString& _folder)
{
    if (!m_project.isValid()) {
        return;
    }
    saveNow();
    const bool characters = _folder == QLatin1String(ProjectFolder::kCharactersFolder);
    QString error;
    const auto before = ProjectUndo::readMemory(m_project);
    const int created = m_project.fillMemoryFromScreenplay(_folder, &error);
    rememberMemory(before, characters ? tr("traer los personajes del guion") : tr("traer las locaciones del guion"));
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Memoria"), error);
    } else if (created == 0) {
        QMessageBox::information(this, tr("Memoria"),
                                 characters ? tr("Todos los personajes del guion ya tienen ficha.")
                                            : tr("Todas las locaciones del guion ya tienen ficha."));
    } else {
        QMessageBox::information(
            this, tr("Memoria"),
            characters ? tr("Se crearon %n fichas de personaje.", nullptr, created)
                       : tr("Se crearon %n fichas de locación.", nullptr, created));
    }
    m_collapsed.remove("memoria");
    m_collapsed.remove(ProjectFolder::memoryKey(_folder));
    reloadDocumentList();
}

void PageEditor::removeCurrentDocument()
{
    if (!m_project.isValid() || m_file.isEmpty()) {
        return;
    }
    const bool memory = ProjectFolder::isMemoryFile(m_file);
    const auto documents = m_project.documents();
    if (!memory && documents.size() <= 1) {
        QMessageBox::information(this, tr("Quitar documento"),
                                 tr("Es el único documento del proyecto."));
        return;
    }
    const auto document = m_project.findDocument(m_file);
    const auto group = m_project.groupOf(m_file);
    QString what;
    if (memory) {
        what = tr("La ficha «%1» se mueve a la carpeta _papelera del proyecto. No se borra.")
                   .arg(document.title);
    } else if (group.versions.size() > 1) {
        what = tr("La versión %1 de «%2» sale de la lista y su archivo se mueve a la carpeta "
                  "_papelera del proyecto. No se borra.")
                   .arg(document.version, document.title);
    } else {
        what = tr("«%1» sale de la lista y su archivo se mueve a la carpeta _papelera del "
                  "proyecto. No se borra.")
                   .arg(document.title);
    }
    const auto answer = QMessageBox::question(this, tr("Quitar"), what,
                                              QMessageBox::Ok | QMessageBox::Cancel,
                                              QMessageBox::Cancel);
    if (answer != QMessageBox::Ok) {
        return;
    }
    if (const QString error = removeDocument(m_file); !error.isEmpty()) {
        QMessageBox::warning(this, tr("Quitar"), error);
    }
}

QString PageEditor::removeDocument(const QString& _file)
{
    const auto document = m_project.findDocument(_file);
    QString error;
    auto taken = std::make_shared<ProjectUndo::Taken>();
    if (!takeOut(_file, taken.get(), &error)) {
        return error.isEmpty() ? tr("No se pudo quitar.") : error;
    }
    remember(stepsFor(_file), tr("quitar «%1»").arg(document.version.isEmpty() ? document.title : document.version),
             [this, taken](QString* _error) { return putBack(*taken, _error); },
             [this, taken, _file](QString* _error) { return takeOut(_file, taken.get(), _error); });
    return {};
}

bool PageEditor::takeOut(const QString& _file, ProjectUndo::Taken* _taken, QString* _error, const QString& _then)
{
    const bool memory = ProjectFolder::isMemoryFile(_file), open = m_file == _file;
    if (!saveAll()) { // a la papelera se iría sin lo último
        *_error = tr("No se pudieron guardar los últimos cambios.");
        return false;
    }
    if (comparing() && m_compare->file() == _file) {
        closeCompare();
    }
    const auto documents = m_project.documents();
    int index = 0;
    for (int i = 0; i < documents.size(); ++i) {
        if (documents.at(i).file == _file) {
            index = i;
        }
    }
    if (open && !m_watcher->files().isEmpty()) {
        m_watcher->removePaths(m_watcher->files());
    }
    if (!ProjectUndo::takeOut(m_project, _file, _taken, _error)) {
        if (open) {
            watchFile();
        }
        return false;
    }
    if (open) {
        m_file.clear();
        m_document.close();
    }
    reloadDocumentList();
    if (open) {
        const auto remaining = m_project.documents();
        if (!_then.isEmpty() && !m_project.findDocument(_then).file.isEmpty()) {
            openDocument(_then);
        } else {
            openDocument(memory ? m_project.mainDocument().file
                                : remaining.at(std::min<int>(index, int(remaining.size()) - 1)).file);
        }
    }
    return true;
}

bool PageEditor::putBack(const ProjectUndo::Taken& _taken, QString* _error)
{
    if (!ProjectUndo::putBack(m_project, _taken, _error)) {
        return false;
    }
    reloadDocumentList();
    openDocument(_taken.document.file);
    return true;
}

void PageEditor::rememberCreated(const QString& _file, const QString& _label, const QString& _before)
{
    auto taken = std::make_shared<ProjectUndo::Taken>();
    remember(stepsFor(_file), _label,
             [this, taken, _file, _before](QString* _error) { return takeOut(_file, taken.get(), _error, _before); },
             [this, taken](QString* _error) { return putBack(*taken, _error); });
}

void PageEditor::rememberMemory(const ProjectUndo::Memory& _before, const QString& _label)
{
    const auto after = ProjectUndo::readMemory(m_project);
    if (after == _before) {
        return;
    }
    const auto move = [this](const ProjectUndo::Memory& _from, const ProjectUndo::Memory& _to, QString* _error) {
        if (!saveAll()) {
            *_error = tr("No se pudieron guardar los últimos cambios.");
            return false;
        }
        // La ficha abierta puede ser de las que se van: se suelta antes.
        const bool memory = m_screen == m_memoryPage;
        if (ProjectFolder::isMemoryFile(m_file) && _from.value(m_file) != _to.value(m_file)) {
            openDocument(m_project.mainDocument().file);
        }
        int left = 0;
        const bool done = ProjectUndo::moveMemory(m_project, _from, _to, &left, _error);
        reloadDocumentList();
        if (memory && m_screen != m_memoryPage) {
            showMemory();
        }
        if (left > 0) {
            setStatus(tr("%n fichas cambiaron después y se quedaron como están.", nullptr, left));
        }
        return done;
    };
    remember(m_memorySteps, _label, [move, _before, after](QString* _error) { return move(after, _before, _error); },
             [move, _before, after](QString* _error) { return move(_before, after, _error); });
}

void PageEditor::applyTypography(const QString& _file, const ProjectFolder::Typography& _typography)
{
    m_project.setDocumentTypography(_file, _typography);
    for (auto view : { m_view, comparing() ? m_compare->view() : nullptr }) {
        if (!view || !view->writer() || (view == m_view ? m_file : m_compare->file()) != _file) {
            continue;
        }
        auto document = view->writer()->document();
        const bool modified = document->isModified();
        const bool loading = m_loading;
        m_loading = true; // la letra se guarda aparte, no es un cambio del texto
        view->writer()->setFontFamily(fontFor(m_project.findDocument(_file).kind, _file));
        view->writer()->setFontSize(sizeFor(_file));
        m_loading = loading;
        document->setModified(modified);
        view->viewport()->update();
    }
    m_bar->refreshText();
    m_compare->bar()->refreshText();
}

PageEditor::FileHistory& PageEditor::stepsFor(const QString& _file)
{
    return ProjectFolder::isMemoryFile(_file) ? m_memorySteps : m_documentSteps;
}

PageEditor::FileHistory* PageEditor::activeSteps()
{
    // Con la tarjeta de Documentos abierta, lo de los documentos; si no, solo si fue lo último.
    if (m_documentsCard->isOpen()) {
        return &m_documentSteps;
    }
    if (m_screen == m_memoryPage) {
        return m_memorySteps.last ? &m_memorySteps : nullptr;
    }
    if (m_screen == m_view && m_memorySteps.last) { // se quitó la ficha abierta y se volvió a la hoja
        return &m_memorySteps;
    }
    return m_screen == m_view && m_documentSteps.last ? &m_documentSteps : nullptr;
}

void PageEditor::remember(FileHistory& _history, const QString& _label, std::function<bool(QString*)> _undo,
                          std::function<bool(QString*)> _redo)
{
    if (_history.steps.travelling()) {
        return;
    }
    _history.steps.add(_label, std::move(_undo), std::move(_redo));
    m_documentSteps.last = m_memorySteps.last = false;
    _history.last = true;
}

bool PageEditor::travelFiles(FileHistory& _history, bool _back)
{
    if (!_history.steps.can(_back)) {
        return false;
    }
    QString label, error;
    const bool done = _history.steps.travel(_back, &label, &error);
    m_documentSteps.last = m_memorySteps.last = false;
    // Si no se pudo, el paso se queda por si luego sí, pero ⌘Z vuelve a ser del texto.
    _history.last = done;
    if (done) {
        Motion::toast(this, (_back ? tr("Se deshizo: %1") : tr("Se rehízo: %1")).arg(label));
    } else {
        m_status->setToolTip(error);
        Motion::toast(this, error.isEmpty() ? tr("No se pudo: %1").arg(label) : error, true);
    }
    return true;
}

void PageEditor::nextDocument()
{
    const QStringList files = openableFiles();
    const int at = files.indexOf(m_file);
    if (at >= 0 && at + 1 < files.size()) {
        openDocument(files.at(at + 1));
    }
}

void PageEditor::previousDocument()
{
    const QStringList files = openableFiles();
    const int at = files.indexOf(m_file);
    if (at > 0) {
        openDocument(files.at(at - 1));
    }
}

void PageEditor::setDocumentsVisible(bool _visible)
{
    if (documentsVisible() == _visible) {
        return;
    }
    QSettings().setValue(kSidebarVisibleKey, _visible);
    emit documentsVisibilityChanged(_visible);

    // La cápsula sale del logo y vuelve a él.
    const QRect home(m_aulaButton->geometry().center() - QPoint(15, 15), QSize(30, 30));
    if (_visible) {
        m_rail->openFrom(home, railRect());
    } else {
        m_rail->closeTo(home); // y se lleva sus tarjetas
    }
    m_gearButton->fade(_visible, Menus::kButtonMs);
    placeFloating();
}

bool PageEditor::documentsVisible() const
{
    return m_rail->isOpen(); // mientras se mueve, cuenta a dónde va
}

Manuscript::Kind PageEditor::documentKind() const
{
    return m_kind;
}

namespace {
/**
 * El campo de texto donde se está escribiendo (ficha, pestaña del proyecto, búsqueda), si no
 * es el guion. Los atajos del menú Edición le tocan a él: antes iban siempre al guion, y ⌘Z
 * o ⌘V en una ficha deshacían o pegaban en un guion que ni se veía.
 */
QWidget* focusedField()
{
    QWidget* focus = QApplication::focusWidget();
    if (qobject_cast<QLineEdit*>(focus) || qobject_cast<QPlainTextEdit*>(focus)) {
        return focus;
    }
    return nullptr;
}

template <typename LineAction, typename PlainAction>
bool onField(LineAction _line, PlainAction _plain)
{
    QWidget* field = focusedField();
    if (auto line = qobject_cast<QLineEdit*>(field)) {
        (line->*_line)();
        return true;
    }
    if (auto plain = qobject_cast<QPlainTextEdit*>(field)) {
        (plain->*_plain)();
        return true;
    }
    return false;
}
} // namespace

void PageEditor::toggleEmphasis(Manuscript::Style _style)
{
    if (m_screen == m_corkPage && (corkHasTheKeys() || m_corkPage->documentView())) {
        m_corkPage->toggleEmphasis(_style);
        return;
    }
    // En un cuadro de varias líneas (fichas, logline), ahí; en las hojas, en la que tiene el foco.
    if (auto plain = qobject_cast<QPlainTextEdit*>(focusedField())) {
        Emphasis::toggle(plain, _style);
        return;
    }
    if (writerHasTheText()) {
        activeView()->writer()->toggleEmphasis(_style);
        activeView()->focusWriter();
    }
}

bool PageEditor::fichaHasTheText() const
{
    // La ficha se ve y no se escribe en otro campo (la búsqueda).
    const auto field = focusedField();
    return fichaOpen() && m_screen == m_memoryPage && (!field || m_fichaPage->isAncestorOf(field));
}

bool PageEditor::corkHasTheKeys() const
{
    // El corcho se ve y el foco no está en otro campo (la búsqueda, el panel).
    const auto field = focusedField();
    return m_screen == m_corkPage && !m_corkPage->documentView() && (!field || m_corkPage->isAncestorOf(field));
}

void PageEditor::carryCredential(const QPixmap& _look, const QRect& _onScreen, const QPoint& _mouse)
{
    const QString file = m_file;
    if (!m_project.isValid() || !ProjectFolder::isMemoryFile(file) || m_carried) {
        return;
    }
    // La credencial queda en la mano y, debajo, la Memoria se quita y llega el corcho.
    m_carried = new CarriedCard(this, _look, QRect(mapFromGlobal(_onScreen.topLeft()), _onScreen.size()), mapFromGlobal(_mouse));
    showCork();
    if (m_screen != m_corkPage) {
        delete m_carried;
        return;
    }
    m_carried->raise();
    // Toma la medida que tendrá clavada.
    m_carried->setFinalWidth(CorkBoard::defaultSize(CorkBoard::Kind::Credential).width() * m_corkPage->zoom());
    m_carried->dropped = [this, file](const QPoint& _center) {
        m_corkPage->addCredential(file, m_corkPage->boardPoint(m_corkPage->mapFrom(this, _center)));
        m_corkPage->setFocus();
    };
}

void PageEditor::showCork()
{
    if (!m_project.isValid()) {
        return;
    }
    saveNow();
    if (m_screen == m_projectPage) {
        m_projectPage->saveNow();
    }
    QString error;
    if (!m_corkPage->setProject(m_project, &error)) {
        QMessageBox::warning(this, tr("Corcho"),
                             tr("El corcho de este proyecto no se pudo leer, así que no se abre "
                                "(para no escribir encima).\n\n%1").arg(error));
        return;
    }
    m_corkPage->refreshCredentials();
    m_corkPage->refreshSheets(); // lo escrito en la hoja de la izquierda
    m_corkPage->arriveComplete();
    showOnly(m_corkPage);
    m_corkPage->setCurrentDocument(m_file);
    selectCurrentDocumentInList();
    m_corkPage->setFocus();
}

bool PageEditor::writerHasTheText() const
{
    // El guion solo recibe los atajos si es lo que se ve.
    return activeView()->writer() && !activeView()->isPdf() && activeView()->isVisible() && !m_sheet->isOpen();
}

void PageEditor::undo()
{
    travel(true);
}

void PageEditor::redo()
{
    travel(false);
}

void PageEditor::travel(bool _back)
{
    if (m_deskCard->isOpen()) {
        QString label, error;
        if (SettingsHistory::instance()->travel(_back, nullptr, &label, &error)) {
            Motion::toast(this, (_back ? tr("Se deshizo: %1") : tr("Se rehízo: %1")).arg(label));
        }
        return;
    }
    if (m_screen == m_projectPage) {
        _back ? m_projectPage->undo() : m_projectPage->redo();
        return;
    }
    // El nombre de una versión nueva o el buscador, mientras se escriben, tienen el suyo.
    auto line = qobject_cast<QLineEdit*>(focusedField());
    const bool typing = line && !m_fichaPage->isAncestorOf(line) && (_back ? line->isUndoAvailable() : line->isRedoAvailable());
    if (auto steps = typing ? nullptr : activeSteps(); steps && travelFiles(*steps, _back)) {
        return;
    }
    if (corkHasTheKeys()) {
        _back ? m_corkPage->undo() : m_corkPage->redo();
        return;
    }
    if (fichaHasTheText()) {
        _back ? m_fichaPage->undo() : m_fichaPage->redo();
        return;
    }
    if (_back ? onField(&QLineEdit::undo, &QPlainTextEdit::undo) : onField(&QLineEdit::redo, &QPlainTextEdit::redo)) {
        return;
    }
    if (auto pdf = pdfWithTheKeys()) {
        const QString file = pdf == m_view ? m_file : pdf == m_compare->view() ? m_compare->file() : m_corkPage->documentFile();
        _back ? marks()->undo(file) : marks()->redo(file);
        return;
    }
    if (writerHasTheText()) {
        auto writer = activeView()->writer();
        _back ? writer->undo() : writer->redo();
        activeView()->focusWriter();
    }
}

void PageEditor::cut()
{
    if (corkHasTheKeys()) {
        m_corkPage->cut();
        return;
    }
    if (onField(&QLineEdit::cut, &QPlainTextEdit::cut) || !writerHasTheText()) {
        return;
    }
    activeView()->writer()->cut();
    activeView()->focusWriter();
}

void PageEditor::copy()
{
    if (corkHasTheKeys()) {
        m_corkPage->copy();
        return;
    }
    if (onField(&QLineEdit::copy, &QPlainTextEdit::copy)) {
        return;
    }
    if (auto pdf = pdfWithTheKeys()) {
        pdf->copyPicked();
        return;
    }
    if (!writerHasTheText()) {
        return;
    }
    activeView()->writer()->copy();
}

void PageEditor::paste()
{
    if (corkHasTheKeys()) {
        m_corkPage->paste();
        return;
    }
    if (onField(&QLineEdit::paste, &QPlainTextEdit::paste)) {
        return;
    }
    if (writerHasTheText()) {
        activeView()->writer()->paste();
        activeView()->focusWriter();
    }
}

void PageEditor::selectAll()
{
    if (corkHasTheKeys()) {
        m_corkPage->selectAll();
        return;
    }
    if (onField(&QLineEdit::selectAll, &QPlainTextEdit::selectAll) || !writerHasTheText()) {
        return;
    }
    auto cursor = activeView()->writer()->textCursor();
    cursor.select(QTextCursor::Document);
    activeView()->writer()->setTextCursor(cursor);
    activeView()->focusWriter();
}

QString PageEditor::currentMarkdown() const
{
    if (fichaOpen()) {
        return m_fichaPage->markdown();
    }
    return m_view->writer() ? Manuscript::write(m_kind, m_view->writer()->paragraphs())
                            : QString();
}

bool PageEditor::hasLocalChanges() const
{
    if (fichaOpen()) {
        return m_fichaPage->isModified();
    }
    return m_view->writer() && m_view->writer()->document()->isModified();
}

bool PageEditor::saveNow()
{
    flushWorkTime(); // el tiempo se guarda con todo lo demás (también al salir de Aula)
    m_saveTimer->stop();
    // Aunque la carpeta haya desaparecido (disco desconectado, iCloud): sin dónde guardar, se rescata.
    if (!m_view->writer() || m_file.isEmpty()) {
        return true;
    }
    const QString text = currentMarkdown();
    const bool wasInConflict = m_document.inConflict();
    QString error;
    const auto saved = m_document.save(text, &error);
    if (saved == OpenDocument::Saved::Failed) {
        qWarning("No se pudo guardar %s: %s", qUtf8Printable(m_file), qUtf8Printable(error));
        m_status->setToolTip(m_document.rescuePath().isEmpty()
                                 ? error
                                 : tr("%1\nEl texto está en %2").arg(error, m_document.rescuePath()));
        setStatus(tr("No se pudo guardar"), true);
        m_saveTimer->start(kRetryDelayMs);
        return false;
    }
    m_unsavedSince.invalidate();
    if (saved == OpenDocument::Saved::Aside) {
        // Nadie ha elegido versión: el archivo no se pisa. Lo de aquí va a su copia aparte.
        if (!wasInConflict) {
            showConflict(tr("%1 cambió fuera de Aula 122 y aquí hay cambios sin guardar.").arg(m_file));
        }
        setStatus(tr("Tu versión está en %1").arg(QFileInfo(m_document.asidePath()).fileName()),
                  true);
        return true;
    }
    if (fichaOpen() && m_fichaPage->isModified()) {
        // Las hojas (que usa exportar) siguen a la ficha.
        m_fichaPage->setModified(false);
        m_loading = true;
        m_view->writer()->setParagraphs(Manuscript::parse(m_kind, text), false);
        m_loading = false;
    }
    if (!fichaOpen() && !m_view->isPdf()) {
        marks()->setMarks(m_file, m_view->writer()->marks());
    }
    m_view->writer()->document()->setModified(false);
    m_status->setToolTip({});
    setStatus(tr("Guardado"));
    watchFile();
    if (m_kind == Manuscript::Kind::Screenplay && saved == OpenDocument::Saved::Written) {
        // Un diálogo a medio escribir ya tiene a su personaje completo arriba; un encabezado a
        // medio escribir, no: ese espera a que el cursor lo deje.
        createMemoryFromBlock(m_view->writer()->textCursor().blockNumber(), false);
        updateMemoryCounts();
    }
    publishState();
    return true;
}

bool PageEditor::saveAll()
{
    flushWorkTime();
    rememberPlace();
    if (m_screen == m_projectPage) {
        m_projectPage->saveNow();
    }
    const bool left = saveNow();
    const bool right = !comparing() || m_compare->saveNow();
    const bool cork = m_corkPage->saveNow();
    marks()->save();
    return left && right && cork;
}

QStringList PageEditor::rescued() const
{
    QStringList paths{ m_document.rescuePath() };
    if (comparing()) {
        paths.append(m_compare->rescuePath());
    }
    paths.removeAll(QString());
    return paths;
}

void PageEditor::rememberPlace()
{
    if (m_loading || !m_project.isValid() || m_file.isEmpty() || fichaOpen() || !m_view->writer()) {
        return;
    }
    const auto place = m_view->place();
    QSettings().setValue(QString("%1/%2").arg(kPlacesGroup, settingsKeyFor(currentFilePath())),
                         QVariantList { place.top, place.cursor });
}

void PageEditor::closeProject(bool _backupLater)
{
    rememberPlace();
    m_placeTimer->stop();
    if (!m_project.path().isEmpty() && _backupLater) {
        backupInBackground();
    } else if (!m_project.path().isEmpty()) {
        saveAll();
        backupNow();
    }
    // Quien cierra ya preguntó si algo no se pudo guardar (MainWindow::readyToLeave).
    if (comparing()) {
        m_compare->release();
        m_compare->hide();
        setCompareActive(false);
        updatePaneNames();
        if (m_zoomBeforeCompare > 0) {
            m_view->setZoom(m_zoomBeforeCompare);
        }
        m_zoomBeforeCompare = 0;
    }
    m_saveTimer->stop();
    m_backupTimer->stop();
    if (!m_watcher->files().isEmpty()) {
        m_watcher->removePaths(m_watcher->files());
    }
    m_banner->hide();
    m_view->forgetKept();
    m_compare->view()->forgetKept();
    m_fichaPage->forgetHistory();
    m_otherDays.clear();
    m_documentSteps = {};
    m_memorySteps = {};
    m_projectPage->setProject(ProjectFolder());
    m_corkPage->closeProject();
    if (m_project.isValid()) {
        m_marks = nullptr;
        Marks::drop(m_project.path());
    }
    // Todo cerrado, sin animar: el proyecto que se abra empieza en sus hojas.
    for (GlassCard* card : { static_cast<GlassCard*>(m_documentsCard), static_cast<GlassCard*>(m_exportCard),
                             static_cast<GlassCard*>(m_deskCard) }) {
        card->hideNow();
    }
    m_sheet->hideNow();
    m_corkBehind = false;
    m_lastDocument.clear();
    m_lastPlace.clear();
    m_lastFicha.clear();
    if (m_screen != m_view) {
        showOnly(m_view);
    }
    m_project = ProjectFolder();
    m_document.close();
    m_file.clear();
    publishState();
}

void PageEditor::publishState()
{
    QJsonObject state;
    if (m_project.isValid() && !m_file.isEmpty()) {
        state["proyecto"] = m_project.path();
        state["titulo"] = m_project.title();
        state["documento"] = m_file;
        state["sin_guardar"] = hasLocalChanges();
        if (m_compare && comparing()) {
            state["comparando"] = m_compare->file();
            state["hoja_activa"] = m_compareActive ? m_compare->file() : m_file;
        }
    }
    AppState::publish(state);
}

ProjectFolder PageEditor::project() const
{
    return m_project;
}

bool PageEditor::hasProject() const
{
    return m_project.isValid() && m_view->writer() && !m_file.isEmpty();
}

void PageEditor::zoomIn()
{
    if (m_screen == m_corkPage && !m_corkPage->documentView()) {
        m_corkPage->zoomIn();
        return;
    }
    activeView()->zoomIn();
}

void PageEditor::zoomOut()
{
    if (m_screen == m_corkPage && !m_corkPage->documentView()) {
        m_corkPage->zoomOut();
        return;
    }
    activeView()->zoomOut();
}

void PageEditor::zoomActualSize()
{
    if (m_screen == m_corkPage && !m_corkPage->documentView()) {
        m_corkPage->zoomActualSize();
        return;
    }
    activeView()->setZoom(1.0);
}

void PageEditor::zoomToWidth()
{
    if (m_screen == m_corkPage && !m_corkPage->documentView()) {
        m_corkPage->zoomToFit();
        return;
    }
    activeView()->zoomToWidth();
}

void PageEditor::setBlockType(Manuscript::Block _type)
{
    if (!hasProject()) {
        return;
    }
    // Solo bloques del mismo tipo de documento: un encabezado de escena no cabe en un poema.
    const auto kind = activeKind();
    if (kind == Manuscript::Kind::Pdf) {
        return;
    }
    const bool fits = kind == Manuscript::Kind::Screenplay
        ? int(_type) >= int(Manuscript::Block::SceneHeading)
            && int(_type) < int(Manuscript::Block::TitleLeft)
        : kind == Manuscript::Kind::TitlePage ? int(_type) >= int(Manuscript::Block::TitleLeft)
                                                : int(_type) < int(Manuscript::Block::SceneHeading);
    if (!fits) {
        return;
    }
    activeView()->writer()->setCurrentBlockType(_type);
    activeView()->focusWriter();
}

void PageEditor::chooseFont()
{
    if (!hasProject()) {
        return;
    }
    const auto projectKind = m_project.kind();
    const QString defaultFamily = Manuscript::defaultFontFamily(projectKind);

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Tipografía"));
    auto label = new QLabel(tr("Tipografía de «%1». La de un %2 nuevo es %3.")
                                .arg(m_project.title(),
                                     Manuscript::kindDisplayName(projectKind).toLower(),
                                     defaultFamily),
                            &dialog);
    label->setWordWrap(true);
    auto fonts = new QFontComboBox(&dialog);
    fonts->setCurrentFont(QFont(m_view->writer()->fontFamily()));
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto reset = buttons->addButton(tr("Usar %1").arg(defaultFamily),
                                    QDialogButtonBox::ResetRole);
    auto layout = new QVBoxLayout(&dialog);
    layout->addWidget(label);
    layout->addWidget(fonts);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(reset, &QPushButton::clicked, &dialog, [&] {
        fonts->setCurrentFont(QFont(defaultFamily));
        dialog.accept();
    });
    dialog.setMinimumWidth(420);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const QString family = fonts->currentFont().family();
    QString error;
    // Si es la de su tipo, no se anota: el proyecto sigue a la tipografía por defecto.
    const QString before = m_project.fontFamily(), after = family == defaultFamily ? QString() : family;
    const auto put = [this](const QString& _family, QString* _error) {
        if (!m_project.setFontFamily(_family, _error)) {
            return false;
        }
        applyTypography(m_file, m_project.documentTypography(m_file)); // la suya, si tiene, manda
        if (comparing()) {
            applyTypography(m_compare->file(), m_project.documentTypography(m_compare->file()));
        }
        return true;
    };
    if (!put(after, &error)) {
        setStatus(tr("No se pudo guardar la tipografía"), true);
        m_status->setToolTip(error);
        return;
    }
    if (before != after) {
        remember(m_documentSteps, tr("la tipografía"), [put, before](QString* _error) { return put(before, _error); },
                 [put, after](QString* _error) { return put(after, _error); });
    }
    m_view->focusWriter();
}

void PageEditor::paintEvent(QPaintEvent* _event)
{
    QPainter painter(this);
    Desk::instance()->paint(&painter, this, _event->rect());
}

void PageEditor::applyTheme()
{
    update();
    m_view->viewport()->update();
    const auto& c = Theme::color();
    const QString muted = Theme::between(c.onBackground, c.background).name();

    QPalette barPalette = m_topBar->palette();
    barPalette.setColor(QPalette::Window, c.background);
    m_topBar->setPalette(barPalette);
    m_title->setFont(Theme::font(Theme::FontRole::Subtitle2));
    m_title->setStyleSheet(QString("color: %1;").arg(c.onBackground.name()));
    m_blockType->setFont(Theme::font(Theme::FontRole::Overline));
    m_blockType->setStyleSheet(QString("color: %1;").arg(c.accent.name()));
    for (auto label : { m_pages, m_words, m_zoom }) {
        label->setFont(Theme::font(Theme::FontRole::Caption));
        label->setStyleSheet(QString("color: %1;").arg(muted));
    }
    m_status->setFont(Theme::font(Theme::FontRole::Caption));

    m_bar->applyTheme();
    m_compare->bar()->applyTheme();
    m_split->setStyleSheet(QString("QSplitter::handle { background: %1; }")
                               .arg(Theme::nearby(c.surface).name()));

    QPalette bannerPalette = m_banner->palette();
    bannerPalette.setColor(QPalette::Window, Theme::between(c.background, c.accent));
    m_banner->setPalette(bannerPalette);
    m_bannerText->setFont(Theme::font(Theme::FontRole::Body2));
    m_bannerText->setStyleSheet(QString("color: %1;").arg(c.onBackground.name()));
    if (m_project.isValid()) {
        reloadDocumentList(); // los iconos del árbol van del color del tema
    }
    update();
}

void PageEditor::onTextChanged()
{
    m_countTimer->start();
    if (m_loading || m_file.isEmpty()) {
        return;
    }
    m_sinceWriting.restart();
    m_sinceActivity.restart();
    if (!m_documentSteps.steps.travelling() && !m_memorySteps.steps.travelling()) {
        m_documentSteps.last = m_memorySteps.last = false;
    }
    setStatus(tr("Sin guardar"));
    // A los 2 s de dejar de escribir; sin pausas, cada 10 s.
    if (!m_unsavedSince.isValid()) {
        m_unsavedSince.start();
    }
    m_saveTimer->start(qBound(0, int(kMaximumUnsavedMs - m_unsavedSince.elapsed()),
                              kAutosaveDelayMs));
    publishState();
}

void PageEditor::onFileChanged()
{
    if (!m_project.isValid()) {
        return;
    }
    if (m_document.inConflict() || m_file.isEmpty()) {
        return; // al elegir se lee lo que haya en ese momento
    }
    watchFile();
    if (m_view->isPdf()) {
        m_view->refreshPdf();
        return;
    }

    QString onDisk;
    const auto disk = m_document.check(&onDisk);
    if (disk == OpenDocument::Disk::Same) {
        m_checks = 0;
        return; // lo escribimos nosotros
    }
    if (disk != OpenDocument::Disk::Changed && ++m_checks < kDiskChecks) {
        // A medio escribir o todavía bajando de iCloud: se mira otra vez.
        QTimer::singleShot(kDiskCheckMs, this, &PageEditor::onFileChanged);
        return;
    }
    m_checks = 0;
    switch (disk) {
    case OpenDocument::Disk::Missing:
        setStatus(tr("%1 ya no está en disco; se vuelve a crear al guardar").arg(m_file), true);
        return;
    case OpenDocument::Disk::Unreadable:
        setStatus(tr("No se puede leer %1 en disco").arg(m_file), true);
        return;
    case OpenDocument::Disk::Emptied:
        // Nunca se vacía la hoja sola: puede ser otro programa a medias.
        m_document.startConflict();
        showConflict(tr("%1 quedó vacío en el disco.").arg(m_file));
        saveNow();
        return;
    default:
        break;
    }
    if (hasLocalChanges()) {
        m_document.startConflict();
        showConflict(tr("%1 cambió fuera de Aula 122 y aquí hay cambios sin guardar.").arg(m_file));
        saveNow();
        return;
    }
    applyExternalText(onDisk);
}

void PageEditor::showConflict(const QString& _why)
{
    m_bannerText->setText(
        tr("%1 ¿Cuál versión se queda? La otra queda en una copia aparte.").arg(_why));
    m_banner->show();
}

void PageEditor::applyExternalText(const QString& _text)
{
    auto writer = m_view->writer();
    if (!writer) {
        return;
    }
    const int position = writer->textCursor().position();
    const int scroll = m_view->verticalScrollBar()->value();

    qInfo("Recargado desde el disco: %s", qUtf8Printable(m_file));
    // Reemplazo en un solo paso de deshacer: el cambio externo se puede revertir con ⌘Z.
    m_loading = true;
    writer->setParagraphs(Manuscript::parse(m_kind, _text), true);
    m_loading = false;

    writer->document()->setModified(false);
    if (fichaOpen()) {
        loadFicha(_text);
    }
    m_document.accept(_text, currentMarkdown());
    auto cursor = writer->textCursor();
    cursor.setPosition(std::min(position, writer->document()->characterCount() - 1));
    writer->setTextCursor(cursor);
    m_view->verticalScrollBar()->setValue(scroll);
    updateWordCount();
    updateBlockLabel();
    setStatus(tr("Actualizado desde el disco"));
}

void PageEditor::watchFile()
{
    const QString path = currentFilePath();
    if (QFileInfo::exists(path) && !m_watcher->files().contains(path)) {
        m_watcher->addPath(path);
    }
}

void PageEditor::setStatus(const QString& _text, bool _isError)
{
    const auto& c = Theme::color();
    // Palomita verde: lo que se ve es lo que está en disco. Tache rojo: falta guardar o falló.
    const bool saved = !_isError
        && (_text == tr("Guardado") || _text == tr("Actualizado desde el disco"));
    m_bar->setSaved(saved, m_status->toolTip().isEmpty() || saved
                               ? _text
                               : _text + "\n" + m_status->toolTip());
    // Lo que no es el ir y venir de guardar se avisa abajo, un momento. Un mismo error que se
    // repite (el reintento de guardar cada 10 s) no se vuelve a avisar en medio minuto.
    if (_isError || (_text != tr("Guardado") && _text != tr("Sin guardar"))) {
        static QString lastText;
        static QElapsedTimer lastTime;
        if (_text != lastText || !lastTime.isValid() || lastTime.elapsed() > 30000) {
            Motion::toast(this, _text, _isError);
            lastText = _text;
            lastTime.restart();
        }
    }
    m_status->setText(_text);
    m_status->setStyleSheet(QString("color: %1;").arg(
        _isError ? c.error.name() : Theme::between(c.onBackground, c.background).name()));
}

void PageEditor::updateWordCount()
{
    if (!m_view->writer()) {
        return;
    }
    int words = 0;
    for (auto block = m_view->writer()->document()->begin(); block.isValid(); block = block.next()) {
        const QString text = block.text();
        bool inWord = false;
        for (const QChar c : text) {
            const bool letter = !c.isSpace();
            words += letter && !inWord;
            inWord = letter;
        }
    }
    m_words->setText(words == 1 ? tr("1 palabra") : tr("%1 palabras").arg(words));
}

void PageEditor::updateBlockLabel()
{
    if (!m_view->writer()) {
        return;
    }
    const auto block = m_view->writer()->currentBlockType();
    m_blockType->setText(Manuscript::blockDisplayName(block));
    m_bar->showBlock(block);
}

void PageEditor::focusWriter()
{
    m_view->focusWriter();
}

QString PageEditor::effectiveAuthor() const
{
    const QString own = m_project.isValid() ? m_project.author() : QString();
    return own.isEmpty() ? Preferences::authorName() : own;
}

void PageEditor::applyAuthor(const QString& _author, const QString& _previous)
{
    if (!m_project.isValid()) {
        return;
    }
    saveNow();
    QString error;
    // Se cambió a propósito: el renglón del autor sigue lo que se escribió, diga lo que diga.
    if (!m_project.setTitlePageAuthor(_author, _previous, &error, true)) {
        m_status->setToolTip(error);
        setStatus(tr("No se pudo poner el autor en la página de título"), true);
        return;
    }
    if (m_kind == Manuscript::Kind::TitlePage && !m_file.isEmpty()) {
        const QString onDisk = m_project.readDocument(m_file);
        if (onDisk != currentMarkdown()) {
            applyExternalText(onDisk);
        }
    }
}

void PageEditor::showExportMenu()
{
    if (!hasProject()) {
        return;
    }
    // Con la cápsula desplegada, su tarjeta; si no, un menú donde esté el ratón.
    if (documentsVisible()) {
        toggleCard(m_exportCard, m_rail->button(SideRail::Export));
        return;
    }
    QMenu menu(this);
    const auto add = [&](Exporter::Format _format, const QString& _label) {
        menu.addAction(_label, this, [this, _format] { exportDocument(_format); });
    };
    add(Exporter::Format::Pdf, tr("PDF…"));
    add(Exporter::Format::Word, tr("Word (.docx)…"));
    add(Exporter::Format::Fountain, tr("Fountain…"));
    add(Exporter::Format::Markdown, tr("Markdown (.md)…"));
    menu.exec(QCursor::pos());
}

namespace {
QString formatName(Exporter::Format _format)
{
    switch (_format) {
    case Exporter::Format::Word:
        return "word";
    case Exporter::Format::Fountain:
        return "fountain";
    case Exporter::Format::Markdown:
        return "markdown";
    case Exporter::Format::Pdf:
        break;
    }
    return "pdf";
}

Exporter::Format formatFromName(const QString& _name)
{
    return _name == "word"       ? Exporter::Format::Word
        : _name == "fountain"    ? Exporter::Format::Fountain
        : _name == "markdown"    ? Exporter::Format::Markdown
                                 : Exporter::Format::Pdf;
}
} // namespace

void PageEditor::exportDocument(Exporter::Format _format)
{
    if (!hasProject()) {
        return;
    }
    // Se exporta lo que está en el disco: si no se pudo guardar, saldría sin lo último.
    if (!saveAll()) {
        QMessageBox::warning(this, tr("Exportar"),
                             tr("No se pudieron guardar los últimos cambios, así que lo exportado "
                                "saldría sin ellos. Guarda primero y vuelve a exportar."));
        return;
    }

    // Qué exportar se elige en una hoja de vidrio, como Ajustes (el autor, 22-dic). Al aceptar, la hoja se
    // recoge y sigue `exportChosen`; si el proyecto se cierra mientras, la hoja se va con él.
    auto dialog = new ExportDialog(m_project, m_file, _format, this);
    dialog->setWindowFlags(Qt::Widget);
    PageSheet::setIdealSize(dialog, 560, dialog->idealHeight() + 84);
    connect(dialog, &QDialog::finished, this, [this, dialog](int _result) {
        const auto chosen = dialog->selection();
        if (m_extraPage == dialog) {
            closeScreen(); // `pageLeft`: quien la dio la borra
        }
        if (_result == QDialog::Accepted) {
            // En la próxima vuelta: el panel de guardar de macOS detiene lo que se esté moviendo.
            QTimer::singleShot(260, this, [this, chosen, path = m_project.path()] {
                if (m_project.isValid() && m_project.path() == path) {
                    exportChosen(chosen);
                }
            });
        }
    });
    connect(this, &PageEditor::pageLeft, dialog, [dialog](QWidget* _left) {
        if (_left == dialog) {
            dialog->deleteLater();
        }
    });
    showPage(dialog, tr("Exportar"));
}

void PageEditor::exportChosen(const ExportDialog::Selection& chosen)
{
    const auto format = chosen.format;
    if (format != Exporter::Format::Markdown) {
        Preferences::setExportWithTitlePage(chosen.titlePage);
    }
    Preferences::setExportFormat(formatName(format));
    Preferences::setExportOneFile(chosen.oneFile);

    // Lo que no se pueda leer no se exporta en blanco: se avisa y no se escribe nada.
    QString readError;
    const auto read = [&](const QString& _file) {
        return readError.isEmpty() ? m_project.readDocument(_file, &readError) : QString();
    };
    // La página de título, ya leída, para ponerla delante.
    QVector<Manuscript::Paragraph> titlePage;
    if (chosen.titlePage) {
        for (const auto& document : m_project.documents()) {
            if (document.kind == Manuscript::Kind::TitlePage) {
                titlePage = Manuscript::parse(Manuscript::Kind::TitlePage,
                                              read(document.file));
                break;
            }
        }
    }

    // Cada cosa elegida es un archivo posible: su nombre y sus partes.
    struct Item {
        QString name;
        QVector<Exporter::Part> parts;
    };
    QVector<Item> items;
    for (const auto& document : chosen.documents) {
        Item item;
        item.name = document.title;
        if (!document.version.isEmpty()) {
            item.name += ' ' + document.version;
        }
        item.parts.append({ document.kind,
                            Manuscript::parse(document.kind, read(document.file)),
                            fontFor(document.kind, document.file), sizeFor(document.file) });
        items.append(item);
    }
    const auto addMemory = [&](const char* _folder, const QString& _name) {
        Item item;
        item.name = _name;
        for (const auto& entry : m_project.memoryEntries(_folder)) {
            item.parts.append({ entry.kind,
                                Manuscript::parse(entry.kind, read(entry.file)),
                                fontFor(entry.kind), PageFormat::kFontSize });
        }
        if (!item.parts.isEmpty()) {
            items.append(item);
        }
    };
    if (chosen.characters) {
        addMemory(ProjectFolder::kCharactersFolder, tr("Personajes"));
    }
    if (chosen.locations) {
        addMemory(ProjectFolder::kLocationsFolder, tr("Locaciones"));
    }
    if (!readError.isEmpty()) {
        QMessageBox::warning(this, tr("Exportar"), readError);
        return;
    }
    if (items.isEmpty() && titlePage.isEmpty()) {
        return;
    }

    static const QRegularExpression forbidden(R"([/:\\?*"<>|])");
    const auto clean = [](QString _name) { return _name.replace(forbidden, "-").trimmed(); };
    const QString extension = Exporter::extension(format);
    const QString filter = QString("%1 (*.%2)").arg(Exporter::displayName(format), extension);

    // Lo que va en cada archivo: todo junto, o cada documento con la página de título delante.
    QVector<Item> files;
    if (chosen.oneFile || items.size() <= 1) {
        Item all;
        if (!titlePage.isEmpty()) {
            all.parts.append({ Manuscript::Kind::TitlePage, titlePage,
                               fontFor(Manuscript::Kind::TitlePage) });
        }
        QStringList names;
        for (const auto& item : items) {
            all.parts += item.parts;
            names.append(item.name);
        }
        // "Faro - Guion V.4.0.pdf"; con varias cosas, solo el proyecto.
        all.name = names.size() == 1 ? QString("%1 - %2").arg(m_project.title(), names.first())
                                     : names.isEmpty()
                ? QString("%1 - %2").arg(m_project.title(), tr("Página de título"))
                : m_project.title();
        files.append(all);
    } else {
        for (auto item : items) {
            const bool memory = item.name == tr("Personajes") || item.name == tr("Locaciones");
            if (!titlePage.isEmpty() && !memory) {
                item.parts.prepend({ Manuscript::Kind::TitlePage, titlePage,
                                     fontFor(Manuscript::Kind::TitlePage) });
            }
            item.name = QString("%1 - %2").arg(m_project.title(), item.name);
            files.append(item);
        }
    }

    QStringList paths;
    if (files.size() == 1) {
        QString path = QFileDialog::getSaveFileName(
            this, tr("Exportar a %1").arg(Exporter::displayName(format)),
            QDir(Preferences::exportFolder()).filePath(clean(files.first().name) + '.' + extension),
            filter);
        if (path.isEmpty()) {
            return;
        }
        if (!path.endsWith('.' + extension, Qt::CaseInsensitive)) {
            path += '.' + extension;
        }
        paths.append(path);
        Preferences::setExportFolder(QFileInfo(path).absolutePath());
    } else {
        const QString folder = QFileDialog::getExistingDirectory(
            this, tr("Carpeta para los %1 archivos").arg(files.size()), Preferences::exportFolder());
        if (folder.isEmpty()) {
            return;
        }
        Preferences::setExportFolder(folder);
        QStringList existing;
        for (const auto& file : files) {
            // Dos documentos con el mismo nombre no van al mismo archivo.
            const QString base = QDir(folder).filePath(clean(file.name));
            QString path = base + '.' + extension;
            for (int n = 2; paths.contains(path, Qt::CaseInsensitive); ++n) {
                path = QString("%1 %2.%3").arg(base).arg(n).arg(extension);
            }
            paths.append(path);
            if (QFileInfo::exists(path)) {
                existing.append(QFileInfo(path).fileName());
            }
        }
        if (!existing.isEmpty()
            && QMessageBox::question(this, tr("Exportar"),
                                     tr("Ya existen en esa carpeta:\n\n%1\n\n¿Reemplazarlos?")
                                         .arg(existing.join('\n')))
                != QMessageBox::Yes) {
            return;
        }
    }

    // Los números de escena: los del editor, o los que pida Ajustes › Exportar.
    const QString where = Preferences::exportSceneNumbers();
    const auto numbers = where == "izquierda" ? PageView::SceneNumbers::Left
        : where == "ambos"                    ? PageView::SceneNumbers::Both
        : where == "ninguno"                  ? PageView::SceneNumbers::None
                                              : m_view->sceneNumbers();

    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    for (int i = 0; i < files.size(); ++i) {
        if (!Exporter::write(format, paths.at(i), files.at(i).parts, numbers, &error)) {
            QApplication::restoreOverrideCursor();
            QMessageBox::warning(this, tr("Exportar"), error);
            return;
        }
    }
    QApplication::restoreOverrideCursor();
    // Lo exportado, seleccionado en Finder.
    if (Preferences::exportReveal()) {
        QProcess::startDetached("open", { "-R", paths.first() });
    } else {
        setStatus(tr("Exportado: %1").arg(QFileInfo(paths.first()).fileName()));
    }
}

void PageEditor::exportWithLastFormat()
{
    exportDocument(formatFromName(Preferences::exportFormat()));
}

void PageEditor::tickWorkTime()
{
    const QString path = m_project.isValid() ? m_project.path() : QString();
    if (path != m_workProject) {
        flushWorkTime();
        m_workProject = path;
        m_sessionWriting = 0;
        m_sessionThinking = 0;
        m_sessionPlaces.clear();
    }
    // Solo cuenta con el proyecto a la vista y Aula al frente.
    if (path.isEmpty() || !isVisible() || !window()->isActiveWindow()) {
        return;
    }
    const QString place = workPlace();
    const int hour = QTime::currentTime().hour();
    if (m_sinceWriting.isValid() && m_sinceWriting.elapsed() < WorkTime::kWritingSeconds * 1000) {
        ++m_pendingWriting;
        ++m_sessionWriting;
        ++m_pendingPlaces[place].writing;
        ++m_pendingHours[hour].writing;
        ++m_sessionPlaces[place].writing;
    } else if (m_sinceActivity.isValid()
               && m_sinceActivity.elapsed() < WorkTime::kIdleSeconds * 1000) {
        ++m_pendingThinking;
        ++m_sessionThinking;
        ++m_pendingPlaces[place].thinking;
        ++m_pendingHours[hour].thinking;
        ++m_sessionPlaces[place].thinking;
    } else {
        return;
    }
    if (m_pendingWriting + m_pendingThinking >= 60) {
        flushWorkTime();
    }
    if (m_screen == m_statisticsPage) {
        showWorkTime();
    }
}

void PageEditor::flushWorkTime()
{
    if (m_workProject.isEmpty() || (m_pendingWriting == 0 && m_pendingThinking == 0)) {
        return;
    }
    if (Cloud::isMissing(WorkTime::filePath(m_workProject))) {
        // macOS lo dejó solo en iCloud: leerlo aquí congelaba la app (34 s el 22-dic). Se suma en otro hilo.
        Cloud::pool()->start([project = m_workProject, day = QDate::currentDate(), places = m_pendingPlaces, hours = m_pendingHours] {
            if (!WorkTime::add(project, day, places, hours)) {
                qWarning("No se pudo sumar el tiempo de trabajo (iCloud)");
            }
        });
        m_pendingWriting = 0;
        m_pendingThinking = 0;
        m_pendingPlaces.clear();
        m_pendingHours.clear();
        return;
    }
    // Si no se pudo escribir (disco lleno), se intenta en el siguiente minuto.
    if (WorkTime::add(m_workProject, QDate::currentDate(), m_pendingPlaces, m_pendingHours)) {
        m_pendingWriting = 0;
        m_pendingThinking = 0;
        m_pendingPlaces.clear();
        m_pendingHours.clear();
    }
}

QString PageEditor::workPlace() const
{
    if (m_screen == m_corkPage) {
        // Un documento abierto encima del corcho cuenta como ese documento.
        if (auto editor = m_corkPage->documentEditor()) {
            return editor->file();
        }
        return WorkTime::kCork;
    }
    if (m_screen == m_statisticsPage) {
        return WorkTime::kStatistics;
    }
    if (m_screen == m_projectPage) {
        return WorkTime::kProject;
    }
    if (comparing() && m_compareActive) {
        return m_compare->file();
    }
    return m_file;
}

void PageEditor::loadOtherDays()
{
    // La racha es de quien escribe, no de un proyecto: los demás se leen aparte (están en iCloud).
    const QString open = QDir::cleanPath(m_project.path());
    QPointer<PageEditor> self(this);
    Cloud::pool()->start([self, open, paths = RecentProjects::all()] {
        QVector<QVector<WorkTime::Day>> all;
        for (const QString& path : paths) {
            if (QDir::cleanPath(path) != open) {
                all.append(WorkTime::load(path));
            }
        }
        QMetaObject::invokeMethod(qApp, [self, open, days = WorkTime::merge(all)] {
            if (self && self->m_project.isValid() && QDir::cleanPath(self->m_project.path()) == open) {
                self->m_otherDays = days;
                if (self->m_screen == self->m_statisticsPage) {
                    self->showWorkTime();
                }
            }
        });
    });
}

void PageEditor::showWorkTime()
{
    if (!m_project.isValid()) {
        return;
    }
    auto days = WorkTime::load(m_project.path());
    // Lo que todavía no se guarda también cuenta.
    if (m_workProject == m_project.path() && (m_pendingWriting > 0 || m_pendingThinking > 0)) {
        const QDate today = QDate::currentDate();
        if (days.isEmpty() || days.last().date != today) {
            days.append({ today, 0, 0 });
        }
        days.last().writing += m_pendingWriting;
        days.last().thinking += m_pendingThinking;
        for (auto it = m_pendingPlaces.cbegin(); it != m_pendingPlaces.cend(); ++it) {
            days.last().places[it.key()].writing += it.value().writing;
            days.last().places[it.key()].thinking += it.value().thinking;
        }
        for (auto it = m_pendingHours.cbegin(); it != m_pendingHours.cend(); ++it) {
            days.last().hours[it.key()].writing += it.value().writing;
            days.last().hours[it.key()].thinking += it.value().thinking;
        }
    }
    m_statisticsPage->setHabits(WorkTime::habits(WorkTime::merge({ days, m_otherDays }), QDate::currentDate()));
    // Cómo se llama cada lugar: el documento con su versión, la ficha, el corcho.
    QMap<QString, StatisticsPage::Place> names;
    for (const auto& document : m_project.documents()) {
        StatisticsPage::Place place;
        if (ProjectFolder::isMemoryFile(document.file)) {
            place.name = QFileInfo(document.file).completeBaseName();
            place.group = document.file.startsWith("locaciones/") ? tr("Locaciones") : tr("Personajes");
        } else {
            place.name = document.title;
            if (!document.version.isEmpty()) {
                place.name += "  " + document.version;
            }
            place.group = tr("Documentos");
        }
        names.insert(document.file, place);
    }
    names.insert(WorkTime::kCork, { tr("Corcho"), tr("Corcho") });
    names.insert(WorkTime::kProject, { tr("Pestaña del proyecto"), tr("Proyecto") });
    names.insert(WorkTime::kStatistics, { tr("Estadísticas"), tr("Proyecto") });
    m_statisticsPage->setWorkTime(days, m_sessionWriting, m_sessionThinking, m_sessionPlaces, names);
}
