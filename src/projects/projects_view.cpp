#include "projects_view.h"
#include "theme/menu_rules.h"

#include "theme/steady_animation.h"
#include <memory>
#include "cutting_mat.h"
#include "folder_art.h"
#include "logo_sticker.h"
#include "project_folder_item.h"
#include "quote_note.h"
#include "recent_projects.h"
#include "app/preferences.h"
#include "board/board_view.h"
#include "theme/flat_button.h"
#include "theme/motion.h"
#include "theme/glass.h"
#include "theme/memory.h"
#include "theme/theme.h"
#include "theme/widgets.h"

#include <QAbstractButton>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGraphicsScene>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QSettings>
#include <QScrollBar>
#include <QTimer>
#include <QTimerEvent>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QWindow>

#include <array>
#include <cmath>

namespace {

/** A qué distancia de arriba flota el widget (como en las hojas, `pane_bar.cpp`). */
constexpr int kFloatingMargin = Menus::kBarTop;
/** Lo que se deja entre un papel y otro al acomodarlos solos (cm). */
constexpr qreal kGapCm = 1.2;
constexpr qreal kMinZoom = 0.08; // el del corcho
constexpr qreal kMaxZoom = 2.5;
QString colorKey(const QString& _path)
{
    return QStringLiteral("proyectos/colores/")
        + QString::fromLatin1(QCryptographicHash::hash(_path.toUtf8(), QCryptographicHash::Md5).toHex());
}

/** Un círculo de color, como los del corcho. */
QIcon swatch(const QColor& _color, int _size)
{
    QPixmap pixmap((QSizeF(_size, _size) * Widgets::iconRatio()).toSize());
    pixmap.setDevicePixelRatio(Widgets::iconRatio());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(0, 0, 0, 60), 1));
    painter.setBrush(_color);
    painter.drawEllipse(QRectF(1, 1, _size - 2, _size - 2));
    return QIcon(pixmap);
}

} // namespace

/** El tapete sin fin, con sus papeles: la misma vista que el corcho, en centímetros. */
class MatView : public BoardView
{
public:
    MatView(QGraphicsScene* _scene, ProjectsView* _owner)
        : BoardView(_scene, _owner)
        , m_owner(_owner)
    {
        setAlignment(Qt::AlignLeft | Qt::AlignTop);
        setResizeAnchor(QGraphicsView::NoAnchor);
        // Al pasear, el tapete ya pintado se recorre y solo se pinta la franja que entra.
        setCacheMode(QGraphicsView::CacheBackground);
    }
    qreal minZoom() const override { return kMinZoom; }
    qreal maxZoom() const override { return kMaxZoom; }

protected:
    qreal smartZoom() const override { return std::abs(zoom() - 1.0) < 0.01 ? m_owner->fitZoom() : 1.0; }
    void zoomChanged() override
    {
        resetCachedContent();
        m_owner->updateSceneRect();
    }
    void settledDown() override
    {
        repaintMat(); // ahora a la medida exacta
        m_owner->preparePapers();
    }

public:
    /** Escondido: Qt guarda el tapete ya pintado, del tamaño de la ventana. Vuelve con `keepBackground`. */
    bool dropBackground()
    {
        if (cacheMode() == QGraphicsView::CacheNone) {
            return false;
        }
        resetCachedContent(); // en este orden: así Qt suelta la imagen
        setCacheMode(QGraphicsView::CacheNone);
        return true;
    }
    void keepBackground() { setCacheMode(QGraphicsView::CacheBackground); }
    /** El tapete cambió (color, imagen nueva, medida exacta): se vuelve a pintar entero. */
    void repaintMat()
    {
        resetCachedContent();
        viewport()->update();
    }

protected:

    void drawBackground(QPainter* _painter, const QRectF& _area) override
    {
        // La mesa no depende del tema: es un objeto, como el corcho.
        CuttingMat::instance().paint(_painter, _area, baseScale() * zoom(), devicePixelRatioF(), settled(), this);
    }

    void mousePressEvent(QMouseEvent* _event) override
    {
        if (startsPan(_event) || itemAt(_event->position().toPoint())) {
            BoardView::mousePressEvent(_event);
            return;
        }
        const bool add = _event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
        if (!add) {
            m_owner->select(nullptr);
        }
        // Desde lo vacío se elige un área, como en el escritorio (el autor, 22-dic). La ventana se arrastra de su franja de arriba.
        if (_event->button() == Qt::LeftButton) {
            setFocus(Qt::MouseFocusReason);
            startMarquee(_event->position().toPoint(), add);
        }
        _event->accept();
    }
    QVector<Target> marqueeTargets() override
    {
        QVector<Target> targets;
        for (auto paper : m_owner->papers()) {
            targets.append({ paper->isVisible() ? QRectF(paper->pos(), paper->sizeCm()) : QRectF(), paper->selected() });
        }
        return targets;
    }
    void marqueeDone(const QVector<bool>& _chosen) override
    {
        QList<MatPaper*> chosen;
        const auto papers = m_owner->papers();
        for (int i = 0; i < papers.size() && i < _chosen.size(); ++i) {
            if (_chosen.at(i)) {
                chosen.append(papers.at(i));
            }
        }
        m_owner->selectAll(chosen);
    }
    void mouseDoubleClickEvent(QMouseEvent* _event) override
    {
        if (itemAt(_event->position().toPoint())) {
            BoardView::mouseDoubleClickEvent(_event);
        } else if (_event->button() == Qt::LeftButton) {
            window()->isMaximized() ? window()->showNormal() : window()->showMaximized();
        }
    }

private:
    ProjectsView* m_owner = nullptr;
};

/**
 * El logo de Aula 122 con su disco negro (el autor, 21-dic: «que regrese lo negro del logo para que
 * se distinga» sobre el tapete), como una calcomanía redonda en la mesa, con su sombra. Abre Ajustes.
 * No se mueve con el tapete: es parte de la ventana.
 */
class LogoButton : public QAbstractButton
{
public:
    explicit LogoButton(QWidget* _parent)
        : QAbstractButton(_parent)
    {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
        setToolTip(QObject::tr("Ajustes de Aula 122"));
        setAttribute(Qt::WA_TranslucentBackground);
    }

    /** Lo que se deja alrededor del disco para su sombra, según su tamaño. */
    static int shadowFor(int _disc) { return std::max(5, int(std::round(_disc * 0.09))); }
    void setPad(int _pad)
    {
        if (m_pad != _pad) {
            m_pad = _pad;
            m_sticker = {};
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const qreal dpr = devicePixelRatioF();
        const bool hover = underMouse();
        if (m_sticker.isNull() || m_sticker.size() != size() * dpr || m_hover != hover) {
            m_hover = hover;
            m_sticker = logoSticker(size(), m_pad, dpr, hover ? 0.56 : 0.40);
        }
        painter.drawImage(rect(), m_sticker);
    }
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }

private:
    QImage m_sticker;
    bool m_hover = false;
    int m_pad = 6;
};

ProjectsView::ProjectsView(QWidget* _parent)
    : QWidget(_parent)
    , m_scene(new QGraphicsScene(this))
    , m_view(new MatView(m_scene, this))
    , m_emptyPage(new QWidget(this))
    , m_emptyLabel(new QLabel(tr("Aquí aparecerá la lista de tus proyectos."), m_emptyPage))
    , m_emptyCreate(new FlatButton({}, tr("¡Es hora de crear el primero!"), m_emptyPage))
    , m_toolbar(new QFrame(this))
    , m_quote(new QuoteNote)
    , m_logo(new LogoButton(this))
{
    // Papeles que se mueven: buscar por índice cuesta más que mirarlos todos (son decenas).
    m_scene->setItemIndexMethod(QGraphicsScene::NoIndex);
    m_scene->addItem(m_quote);
    watch(m_quote);
    m_view->setBaseScale(CuttingMat::pixelsPerCm(this));
    loadMat();
    m_logo->setObjectName("botonAjustes");
    connect(m_logo, &QAbstractButton::clicked, this, &ProjectsView::settingsPressed);

    // Página vacía (encima del tapete)
    auto emptyLayout = new QVBoxLayout(m_emptyPage);
    emptyLayout->addStretch();
    emptyLayout->addWidget(m_emptyLabel, 0, Qt::AlignHCenter);
    emptyLayout->addSpacing(Theme::px8);
    emptyLayout->addWidget(m_emptyCreate, 0, Qt::AlignHCenter);
    emptyLayout->addStretch();
    m_emptyPage->hide();

    // El widget flotante del resto de Aula (la píldora de las hojas y del corcho, el autor, 21-dic):
    // sin nada elegido, crear e importar; con una carpeta elegida, su color.
    m_toolbar->setObjectName("widgetFlotante");
    auto toolbarLayout = new QHBoxLayout(m_toolbar);
    toolbarLayout->setSpacing(Theme::px4);
    m_createGroup = new QWidget(m_toolbar);
    auto createLayout = new QHBoxLayout(m_createGroup);
    createLayout->setContentsMargins({});
    createLayout->setSpacing(Theme::px4);
    auto makeButton = [this](const char* _icon, const QString& _tip) {
        auto button = new QToolButton(m_createGroup);
        button->setText(QString::fromUtf8(_icon));
        button->setToolTip(_tip);
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
        return button;
    };
    auto create = makeButton(Theme::kIconCreate, tr("Crear proyecto"));
    auto importing = makeButton(Theme::kIconImport, tr("Importar un guion o un documento (⇧⌘I)"));
    create->setObjectName("botonCrear");
    importing->setObjectName("botonImportar");
    createLayout->addWidget(create);
    createLayout->addWidget(importing);
    m_toolbarButtons = { create, importing };
    // Con nada elegido (un clic en el tapete), también el color del tapete, como el de una tarjeta
    // (el autor, 21-dic): el círculo del de ahora; al abrirse, azul y verde.
    m_matButton = new QToolButton(m_createGroup);
    m_matButton->setObjectName("desplegableTapete");
    m_matButton->setIconSize(QSize(18, 18));
    m_matButton->setToolTip(tr("Color del tapete"));
    m_matButton->setCursor(Qt::PointingHandCursor);
    m_matButton->setFocusPolicy(Qt::NoFocus);
    m_matButton->setPopupMode(QToolButton::InstantPopup);
    createLayout->addSpacing(Theme::px4);
    createLayout->addWidget(m_matButton);
    {
        auto menu = new QMenu(m_matButton);
        auto row = new QWidget(menu);
        auto rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(8, 6, 8, 6);
        rowLayout->setSpacing(4);
        const QList<QPair<QString, QString>> mats = { { "azul", tr("Azul") }, { "verde", tr("Verde") } };
        for (const auto& [id, name] : mats) {
            auto dot = new QToolButton(row);
            dot->setObjectName("puntoTapete");
            dot->setProperty("tapete", id);
            dot->setIconSize(QSize(20, 20));
            dot->setToolTip(name);
            dot->setCheckable(true);
            dot->setAutoExclusive(true); // solo el de ahora queda marcado
            dot->setCursor(Qt::PointingHandCursor);
            dot->setAutoRaise(true);
            connect(dot, &QToolButton::clicked, this, [this, menu, id = id] {
                menu->close();
                const QString before = Preferences::matColor();
                if (id == before) {
                    return;
                }
                const auto put = [this](const QString& _id) {
                    Preferences::setMatColor(_id);
                    refreshMat();
                    emit matColorChanged();
                    return true;
                };
                put(id);
                m_history.add(tr("el color del tapete"), [put, before](QString*) { return put(before); },
                              [put, id](QString*) { return put(id); });
            });
            rowLayout->addWidget(dot);
        }
        auto action = new QWidgetAction(menu);
        action->setDefaultWidget(row);
        menu->addAction(action);
        connect(menu, &QMenu::aboutToShow, this, [row] {
            for (auto dot : row->findChildren<QToolButton*>("puntoTapete")) {
                dot->setChecked(dot->property("tapete").toString() == Preferences::matColor());
            }
        });
        m_matButton->setMenu(menu);
        updateMatButton();
    }
    toolbarLayout->addWidget(m_createGroup);

    m_selectionGroup = new QWidget(m_toolbar);
    auto selectionLayout = new QHBoxLayout(m_selectionGroup);
    selectionLayout->setContentsMargins({});
    m_colorButton = new QToolButton(m_selectionGroup);
    m_colorButton->setObjectName("desplegableColor");
    m_colorButton->setIconSize(QSize(18, 18));
    m_colorButton->setToolTip(tr("Color de la carpeta"));
    m_colorButton->setCursor(Qt::PointingHandCursor);
    m_colorButton->setFocusPolicy(Qt::NoFocus);
    m_colorButton->setPopupMode(QToolButton::InstantPopup);
    selectionLayout->addWidget(m_colorButton);
    toolbarLayout->addWidget(m_selectionGroup);
    m_selectionGroup->hide();
    m_toolbar->adjustSize();
    m_toolbar->raise();
    GlassSkin::install(m_toolbar, Widgets::barRadius());

    connect(create, &QToolButton::clicked, this, &ProjectsView::createProjectPressed);
    connect(importing, &QToolButton::clicked, this, &ProjectsView::importPressed);
    connect(m_emptyCreate, &FlatButton::clicked, this, &ProjectsView::createProjectPressed);
    connect(Theme::instance(), &Theme::changed, this, &ProjectsView::applyTheme);
    // Otro tamaño de ventana, o se prendió o apagó un icono (menú Widget).
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, [this] {
        applyTheme();
        updateMatButton();
        showSelectionTools();
    });

    m_fitted = m_view->generation();
    applyTheme();
    reload();
    // Con un proyecto abierto nadie ve el tapete: las carpetas, a la mitad, y sin el fondo ya pintado. La del proyecto abierto se
    // queda nítida: es la que regresa volando al cerrarlo.
    Memory::watch(this, QStringLiteral("carpetas del tapete"),
                  [this] {
                      qint64 bytes = 0;
                      for (auto paper : papers()) {
                          bytes += paper->bytes();
                      }
                      return bytes;
                  },
                  [this](Memory::Want _want) {
                      if (isVisible() || !m_away.isValid() || (_want == Memory::Want::Unused && m_away.elapsed() < Memory::quietMs())) {
                          return false;
                      }
                      bool any = m_view->dropBackground();
                      for (auto folder : std::as_const(m_folders)) {
                          if (_want == Memory::Want::Unseen || QDir::cleanPath(folder->path()) != m_opened) {
                              any = folder->rest() || any;
                          }
                      }
                      return any;
                  });
}

QWidget* ProjectsView::surface() const
{
    return m_view->viewport();
}

qreal ProjectsView::zoom() const
{
    return m_view->zoom();
}

qreal ProjectsView::viewCm() const
{
    return m_view->baseScale() * m_view->zoom();
}

QPointF ProjectsView::offset() const
{
    return m_view->mapToScene(0, 0);
}

void ProjectsView::panBy(const QPointF& _delta)
{
    m_view->panBy(_delta.toPoint());
}

void ProjectsView::zoomBy(qreal _factor, const QPointF& _anchor)
{
    m_view->setZoom(m_view->zoom() * _factor, _anchor.toPoint());
}

QRect ProjectsView::screenRect(const MatPaper* _paper) const
{
    return m_view->mapFromScene(QRectF(_paper->pos(), _paper->sizeCm())).boundingRect();
}

ProjectsView::FolderLook ProjectsView::folderLook(const QString& _path) const
{
    for (auto folder : m_folders) {
        if (QDir::cleanPath(folder->path()) == QDir::cleanPath(_path) && !folder->look().isNull()) {
            const QRectF at = m_view->mapFromScene(folder->lookOnScene()).boundingRect();
            if (at.intersects(QRectF(m_view->viewport()->rect()))) {
                m_opened = QDir::cleanPath(_path);
                return { folder->look(), at, m_view->mapFromScene(QRectF(folder->pos(), folder->sizeCm())).boundingRect(),
                         folder->sizeCm().width(),
                         [contents = folder->contents(), color = folder->color()](qreal _scale) { return FolderArt::paint(contents, color, _scale); } };
            }
        }
    }
    return {};
}

void ProjectsView::setFolderHidden(const QString& _path, bool _hidden)
{
    for (auto folder : m_folders) {
        if (QDir::cleanPath(folder->path()) == QDir::cleanPath(_path)) {
            folder->setOpacity(_hidden ? 0 : 1);
        }
    }
}

QList<MatPaper*> ProjectsView::papers() const
{
    QList<MatPaper*> all { m_quote };
    for (auto folder : m_folders) {
        all.append(folder);
    }
    return all;
}

QPointF ProjectsView::gridOriginCm() const
{
    return CuttingMat::gridOrigin(1.0);
}

bool ProjectsView::settling() const
{
    return !settlingWhy().isEmpty();
}

QString ProjectsView::settlingWhy() const
{
    if (!m_view->settled()) {
        return QStringLiteral("zoom");
    }
    if (CuttingMat::instance().pending()) {
        return QStringLiteral("tapete");
    }
    const qreal device = viewCm() * devicePixelRatioF();
    for (auto paper : papers()) {
        if (!paper->isVisible()) {
            continue;
        }
        auto folder = qobject_cast<ProjectFolderItem*>(paper);
        if (paper->busy() || (folder && folder->reading())) {
            return QStringLiteral("papel");
        }
        if (inView(paper) && !paper->ready(device)) {
            return QStringLiteral("nitidez");
        }
    }
    return {};
}

bool ProjectsView::inView(const MatPaper* _paper) const
{
    return m_view->mapToScene(m_view->viewport()->rect()).boundingRect().intersects(_paper->sceneBoundingRect());
}

void ProjectsView::preparePapers()
{
    // Quieta la vista: cada papel a su medida, primero lo que se ve. Lo de afuera, a la del 100 %
    // como mucho (de cerca, una carpeta pesa 20 MB: solo las que se miran).
    if (!isVisible()) {
        return;
    }
    // Hasta saber en qué va cada proyecto no se sabe cuánto mide (carpeta, binder o libro), ni el zoom con
    // que se ve todo: dibujar antes era dibujar dos veces. Si uno tarda (iCloud), no se le espera más.
    if (!m_impatient) {
        for (auto folder : std::as_const(m_folders)) {
            if (!folder->known()) {
                if (!m_patience.isActive()) {
                    m_patience.start(350, this);
                }
                return;
            }
        }
    }
    const qreal ratio = devicePixelRatioF();
    const qreal device = viewCm() * ratio;
    const qreal resting = std::min(device, m_view->baseScale() * ratio);
    for (auto paper : papers()) {
        if (!paper->isVisible()) {
            continue;
        }
        const bool seen = inView(paper);
        if (seen) {
            paper->prepare(device, 10);
        } else if (!paper->ready(paper->lookScale()) || paper->lookScale() > resting * 1.5
                   || paper->lookScale() < resting * 0.7) {
            paper->prepare(resting, 0);
        }
    }
}

void ProjectsView::timerEvent(QTimerEvent* _event)
{
    if (_event->timerId() == m_patience.timerId()) {
        m_patience.stop();
        m_impatient = true;
        preparePapers();
        return;
    }
    QWidget::timerEvent(_event);
}

void ProjectsView::loadMat()
{
    QPointer<MatView> view(m_view);
    CuttingMat::instance().preload(CuttingMat::texelsPerCm(m_view->baseScale(), devicePixelRatioF()), [view] {
        if (view) {
            view->repaintMat();
        }
    });
}

void ProjectsView::watch(MatPaper* _paper)
{
    connect(_paper, &MatPaper::pressed, this, [this, _paper](bool _add) {
        auto now = chosen();
        if (_add) {
            now.contains(_paper) ? void(now.removeAll(_paper)) : now.append(_paper);
            selectAll(now);
        } else if (!_paper->selected()) {
            select(_paper);
        }
        m_grabbed.clear();
        now = chosen();
        if (!now.contains(_paper)) {
            now = { _paper };
        }
        // Lo que se toma queda encima, en el orden que ya tenía.
        std::stable_sort(now.begin(), now.end(), [](MatPaper* _a, MatPaper* _b) { return _a->zValue() < _b->zValue(); });
        for (auto paper : std::as_const(now)) {
            paper->setZValue(++m_top);
            m_grabbed.append({ paper, paper->pos(), paper->placed() });
        }
    });
    // Un clic en uno de varios elegidos, sin arrastrar: queda solo ese.
    connect(_paper, &MatPaper::clicked, this, [this, _paper] { select(_paper); });
    connect(_paper, &MatPaper::moved, this, [this, _paper] {
        QPointF by;
        for (const auto& one : std::as_const(m_grabbed)) {
            if (one.paper == _paper) {
                by = _paper->pos() - one.from;
            }
        }
        for (const auto& one : std::as_const(m_grabbed)) {
            if (one.paper && one.paper != _paper) {
                one.paper->setPos(one.from + by);
            }
        }
    });
    connect(_paper, &MatPaper::dropped, this, [this] {
        // Se queda donde se soltó, como en el corcho (el autor, 21-dic: «parecen estar apegados al
        // grid»); solo no se sale de las reglas. Varios, juntos: no se deshace su acomodo.
        const QPointF origin = gridOriginCm();
        QPointF back;
        for (const auto& one : std::as_const(m_grabbed)) {
            if (one.paper) {
                back.setX(std::max(back.x(), origin.x() + 0.2 - one.paper->x()));
                back.setY(std::max(back.y(), origin.y() + 0.2 - one.paper->y()));
            }
        }
        struct Step {
            QString key;
            QPointF from;
            bool placed;
            QPointF to;
        };
        QList<Step> steps;
        QSettings settings;
        for (const auto& one : std::as_const(m_grabbed)) {
            if (one.paper) {
                one.paper->setPos(one.paper->pos() + back);
                one.paper->setPlaced(true);
                settings.setValue(one.paper->key(), one.paper->pos());
                steps.append({ one.paper->key(), one.from, one.placed, one.paper->pos() });
            }
        }
        m_grabbed.clear();
        updateSceneRect();
        m_history.add(tr("mover"),
                      [this, steps](QString*) {
                          bool any = false;
                          for (const auto& step : steps) {
                              any = putPaper(step.key, step.from, step.placed) || any;
                          }
                          return any;
                      },
                      [this, steps](QString*) {
                          bool any = false;
                          for (const auto& step : steps) {
                              any = putPaper(step.key, step.to, true) || any;
                          }
                          return any;
                      });
    });
}

QColor ProjectsView::matSwatch(const QString& _id)
{
    // El color de cada tapete, como se ve (`CuttingMat::baseColor`).
    return _id == "verde" ? QColor(0x1f, 0x6a, 0x47) : QColor(66, 148, 204);
}

void ProjectsView::updateMatButton()
{
    m_matButton->setIcon(swatch(matSwatch(Preferences::matColor()), 18));
    for (auto dot : m_matButton->menu()->findChildren<QToolButton*>("puntoTapete")) {
        dot->setIcon(swatch(matSwatch(dot->property("tapete").toString()), 20));
    }
}

void ProjectsView::refreshMat()
{
    updateMatButton();
    CuttingMat::reloadColor();
    loadMat();
    m_view->repaintMat();
}

void ProjectsView::reload()
{
    // Lo elegido no sobrevive: con algo elegido el widget mostraría el color en vez de crear y
    // abrir (el autor, 21-dic: «se perdieron los iconos»).
    select(nullptr);
    QSettings settings;
    const auto restore = [&settings](MatPaper* _paper) {
        const QVariant saved = settings.value(_paper->key());
        if (saved.isValid() && saved.canConvert<QPointF>()) {
            _paper->setPos(saved.toPointF());
            _paper->setPlaced(true);
        }
    };
    restore(m_quote);

    // Las carpetas que ya estaban se quedan, con su imagen: solo se vuelven a leer (en otro hilo) y
    // se rehacen si algo cambió. Así, volver de un proyecto no hace esperar.
    const auto paths = RecentProjects::withProjectsIn(RecentProjects::folder());
    QHash<QString, ProjectFolderItem*> before;
    for (auto folder : std::as_const(m_folders)) {
        before.insert(folder->path(), folder);
    }
    m_folders.clear();
    for (const auto& path : paths) {
        auto folder = before.take(path);
        if (folder) {
            folder->refresh();
        } else {
            folder = new ProjectFolderItem(path);
            m_scene->addItem(folder);
            watch(folder);
            connect(folder, &MatPaper::doubleClicked, this, [this, folder] {
                emit projectOpenRequested(folder->path()); // si ya no está, quien la abre lo dice
            });
            connect(folder, &ProjectFolderItem::openRequested, this, &ProjectsView::projectOpenRequested);
            connect(folder, &ProjectFolderItem::resized, this, [this] {
                const bool untouched = m_fitted == m_view->generation();
                arrange();
                if (untouched) {
                    showAll();
                }
            });
            // En cola: las dos señales salen del menú de la carpeta, y reload() la borra.
            connect(
                folder, &ProjectFolderItem::removeRequested, this,
                [this](const QString& _path) {
                    RecentProjects::remove(_path);
                    reload();
                    m_history.add(tr("quitar «%1» de la lista").arg(QFileInfo(_path).fileName()),
                                  [this, _path](QString*) {
                                      RecentProjects::touch(_path);
                                      reload();
                                      return true;
                                  },
                                  [this, _path](QString*) {
                                      RecentProjects::remove(_path);
                                      reload();
                                      return true;
                                  });
                },
                Qt::QueuedConnection);
            connect(folder, &ProjectFolderItem::trashRequested, this, &ProjectsView::moveToTrash,
                    Qt::QueuedConnection);
        }
        folder->setColor(settings.value(colorKey(path)).value<QColor>());
        restore(folder);
        m_folders.append(folder);
    }
    for (auto gone : std::as_const(before)) {
        m_scene->removeItem(gone);
        gone->deleteLater();
    }
    m_quote->setVisible(!paths.isEmpty());
    m_emptyPage->setVisible(paths.isEmpty());
    m_toolbar->setVisible(!paths.isEmpty());
    arrange();
    placeToolbar();
    placeLogo();
    if (m_fitted == m_view->generation()) { // El autor no ha tocado el zoom: se sigue viendo todo
        showAll();
    }
    preparePapers();
}

void ProjectsView::arrange()
{
    // Lo que nunca se movió se acomoda en hileras sobre la cuadrícula (la esquina en un cruce, desde
    // la línea 1, con aire), sin encimarse con lo que el autor ya puso a mano. Las carpetas miden lo
    // de verdad, así que se prueban varios anchos de hilera y se queda el que deja ver todo más
    // cerca en esta ventana.
    const auto all = papers();
    const QPointF origin = gridOriginCm();
    const qreal left = origin.x() + 1;
    const auto lay = [&](qreal _right, qreal _top) {
        QList<QRectF> taken;
        const auto occupy = [&taken](const QRectF& _r) {
            taken.append(_r.adjusted(-kGapCm, -kGapCm, kGapCm, kGapCm));
        };
        for (auto paper : all) {
            if (paper->placed()) {
                occupy(QRectF(paper->pos(), paper->sizeCm()));
            }
        }
        QHash<MatPaper*, QPointF> spots;
        qreal x = left;
        qreal y = origin.y() + _top;
        qreal rowCells = 0;
        for (auto paper : all) {
            if (paper->placed()) {
                continue;
            }
            const QSizeF size = paper->sizeCm();
            for (int guard = 0; guard < 4000; ++guard) {
                if (x > left && x + size.width() > _right) {
                    x = left;
                    y += std::max<qreal>(rowCells, 1);
                    rowCells = 0;
                }
                const QRectF spot(QPointF(x, y), size);
                if (std::none_of(taken.cbegin(), taken.cend(), [&](const QRectF& _o) { return _o.intersects(spot); })) {
                    break;
                }
                x += 1;
                rowCells = std::max<qreal>(rowCells, 1);
            }
            spots.insert(paper, QPointF(x, y));
            occupy(QRectF(QPointF(x, y), size));
            x += std::ceil(size.width() + kGapCm);
            rowCells = std::max(rowCells, std::ceil(size.height() + kGapCm));
        }
        return spots;
    };
    QHash<MatPaper*, QPointF> best;
    qreal closest = 0;
    const qreal column = std::ceil(FolderArt::kWidthCm + kGapCm);
    for (int columns = 1; columns <= std::max<int>(1, int(m_folders.size())); ++columns) {
        // Con lugar para la ficha de la frase en la hilera, o sin él.
        for (const qreal extra : { 0.0, std::ceil(m_quote->sizeCm().width() + kGapCm) }) {
            // La primera hilera empieza donde acaba la barra flotante, que mide lo mismo a cualquier
            // zoom: se acomoda una vez para saber el zoom y otra con ese lugar libre.
            qreal zoom = 1;
            qreal top = 1;
            QHash<MatPaper*, QPointF> spots;
            for (int turn = 0; turn < 3; ++turn) {
                spots = lay(left + columns * column + extra, top);
                QRectF bounds;
                for (auto paper : all) {
                    if (paper->isVisible()) {
                        bounds |= QRectF(spots.value(paper, paper->pos()), paper->sizeCm());
                    }
                }
                zoom = zoomFor(bounds);
                const qreal bar = (kFloatingMargin + m_toolbar->sizeHint().height()) / (zoom * m_view->baseScale());
                const qreal below = std::max(1.0, std::ceil(bar + 0.6 - origin.y()));
                if (below <= top) {
                    break;
                }
                top = below;
            }
            if (zoom > closest * 1.001) {
                closest = zoom;
                best = spots;
            }
        }
    }
    for (auto it = best.cbegin(); it != best.cend(); ++it) {
        it.key()->setPos(it.value());
    }
    updateSceneRect();
}

qreal ProjectsView::zoomFor(const QRectF& _bounds) const
{
    // Desde la orilla del tapete (con sus reglas) hasta el final de lo que hay, con un poco de aire.
    const qreal base = m_view->baseScale();
    return std::clamp(std::min(width() / (_bounds.right() + kGapCm) / base, height() / (_bounds.bottom() + kGapCm) / base),
                      kMinZoom, 1.0);
}

qreal ProjectsView::fitZoom() const
{
    QRectF bounds;
    for (auto paper : papers()) {
        if (paper->isVisible()) {
            bounds |= QRectF(paper->pos(), paper->sizeCm());
        }
    }
    return zoomFor(bounds);
}

void ProjectsView::showAll()
{
    const qreal zoom = fitZoom();
    const qreal scale = zoom * m_view->baseScale();
    m_view->setView(QPointF(width() / scale, height() / scale) / 2, zoom);
    // Justo en la esquina del tapete, con sus reglas a la vista.
    m_view->horizontalScrollBar()->setValue(m_view->horizontalScrollBar()->minimum());
    m_view->verticalScrollBar()->setValue(m_view->verticalScrollBar()->minimum());
    m_fitted = m_view->generation();
    m_view->settleNow();
}

void ProjectsView::updateSceneRect()
{
    // El tapete empieza en su orilla (con las reglas): no se va más allá de ella. Hacia la derecha
    // y hacia abajo se puede pasear hasta media pantalla más allá de lo último.
    const qreal v = viewCm();
    const QSizeF view(m_view->viewport()->width() / v, m_view->viewport()->height() / v);
    qreal right = 0;
    qreal bottom = 0;
    for (auto paper : papers()) {
        if (paper->isVisible()) {
            right = std::max(right, paper->x() + paper->sizeCm().width() + 2);
            bottom = std::max(bottom, paper->y() + paper->sizeCm().height() + 2);
        }
    }
    m_view->setSceneRect(0, 0, std::max(right, view.width()) + view.width() / 2,
                         std::max(bottom, view.height()) + view.height() / 2);
}

void ProjectsView::select(MatPaper* _paper)
{
    selectAll(_paper ? QList<MatPaper*>{ _paper } : QList<MatPaper*>{});
}

QList<MatPaper*> ProjectsView::chosen() const
{
    QList<MatPaper*> list;
    for (const auto& paper : m_selected) {
        if (paper) {
            list.append(paper);
        }
    }
    return list;
}

QList<ProjectFolderItem*> ProjectsView::chosenFolders() const
{
    QList<ProjectFolderItem*> list;
    for (auto paper : chosen()) {
        if (auto folder = qobject_cast<ProjectFolderItem*>(paper)) {
            list.append(folder);
        }
    }
    return list;
}

void ProjectsView::selectAll(const QList<MatPaper*>& _papers)
{
    const auto before = chosen();
    if (before == _papers && before.size() == m_selected.size()) {
        return;
    }
    for (auto paper : before) {
        if (!_papers.contains(paper)) {
            paper->setSelected(false);
        }
    }
    m_selected.clear();
    for (auto paper : _papers) {
        paper->setSelected(true);
        m_selected.append(paper);
    }
    showSelectionTools();
}

void ProjectsView::showSelectionTools()
{
    const auto folders = chosenFolders();
    auto folder = folders.isEmpty() ? nullptr : folders.first(); // con varias, el color de la primera; se pintan todas
    m_createGroup->setVisible(folder == nullptr);
    m_selectionGroup->setVisible(folder != nullptr);
    if (folder) {
        // Un desplegable de color, como los del corcho: el círculo del color de ahora; al abrirse,
        // los círculos de todos (el nombre, en el globo).
        m_colorButton->setIcon(swatch(folder->color(), 18));
        auto menu = new QMenu(m_colorButton);
        auto row = new QWidget(menu);
        auto rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(8, 6, 8, 6);
        rowLayout->setSpacing(4);
        for (const auto& [color, name] : FolderArt::colors()) {
            auto dot = new QToolButton(row);
            dot->setObjectName("puntoColor");
            dot->setIcon(swatch(color, 20));
            dot->setIconSize(QSize(20, 20));
            dot->setToolTip(name);
            dot->setCheckable(true);
            dot->setAutoExclusive(true); // solo el de ahora queda marcado
            dot->setChecked(color == folder->color());
            dot->setCursor(Qt::PointingHandCursor);
            dot->setAutoRaise(true);
            connect(dot, &QToolButton::clicked, this, [this, menu, color = color] {
                menu->close();
                QList<QPair<QString, QVariant>> before;
                for (auto folder : chosenFolders()) { // las de ahora: la lista se pudo recargar con el menú abierto
                    before.append({ folder->path(), QSettings().value(colorKey(folder->path())) });
                }
                if (before.isEmpty()) {
                    return;
                }
                const auto paintAll = [this, before, color](QString*) {
                    for (const auto& [path, old] : before) {
                        paintFolder(path, color);
                    }
                    return true;
                };
                paintAll(nullptr);
                m_history.add(before.size() == 1 ? tr("el color de la carpeta") : tr("el color de %1 carpetas").arg(before.size()),
                              [this, before](QString*) {
                                  for (const auto& [path, old] : before) {
                                      paintFolder(path, old);
                                  }
                                  return true;
                              },
                              paintAll);
            });
            rowLayout->addWidget(dot);
        }
        auto action = new QWidgetAction(menu);
        action->setDefaultWidget(row);
        menu->addAction(action);
        if (auto old = m_colorButton->menu()) {
            old->deleteLater();
        }
        m_colorButton->setMenu(menu);
    }
    // Un botón que se acaba de mostrar en una barra visible no cuenta en su medida hasta la
    // siguiente vuelta: medida sin él, la barra lo recortaba y se perdían los iconos de crear y
    // abrir (el autor, 21-dic). Se activa el acomodo antes de medir, y otra vez en la siguiente.
    m_createGroup->layout()->activate();
    m_toolbar->layout()->activate();
    placeToolbar();
    QTimer::singleShot(0, m_toolbar, [this] {
        m_toolbar->layout()->activate();
        placeToolbar();
    });
}

void ProjectsView::moveToTrash(const QString& _path)
{
    const QString name = QFileInfo(_path).fileName();
    const auto answer = QMessageBox::question(
        this, tr("Mover a la papelera"),
        tr("«%1» y todos sus archivos se mueven a la Papelera de macOS. No se borran: se pueden "
           "recuperar desde la Papelera mientras no la vacíes.")
            .arg(name),
        QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Ok) {
        return;
    }
    auto inTrash = std::make_shared<QString>();
    const auto trash = [this, _path, name, inTrash](QString* _error) {
        if (!QFile::moveToTrash(_path, inTrash.get())) {
            *_error = tr("No se pudo mover «%1» a la papelera.").arg(name);
            return false;
        }
        RecentProjects::remove(_path);
        reload();
        return true;
    };
    QString error;
    if (!trash(&error)) {
        QMessageBox::warning(this, tr("Mover a la papelera"), error);
        return;
    }
    m_history.add(tr("mover «%1» a la papelera").arg(name),
                  [this, _path, name, inTrash](QString* _error) {
                      // Entera y sin pisar nada; si macOS no deja tocar la Papelera, se dice cómo.
                      if (QFileInfo::exists(_path) || inTrash->isEmpty() || !QDir().rename(*inTrash, _path)) {
                          *_error = QFileInfo::exists(_path)
                              ? tr("Ya hay otra carpeta llamada «%1» en su lugar.").arg(name)
                              : tr("«%1» sigue en la Papelera de macOS: ábrela, clic derecho y «Sacar de la Papelera».").arg(name);
                          return false;
                      }
                      RecentProjects::touch(_path);
                      reload();
                      return true;
                  },
                  trash);
}

bool ProjectsView::putPaper(const QString& _key, const QPointF& _at, bool _placed)
{
    for (auto paper : papers()) {
        if (paper->key() != _key) {
            continue;
        }
        const QPointF from = paper->pos();
        paper->setPlaced(_placed);
        if (_placed) {
            QSettings().setValue(_key, _at);
        } else {
            QSettings().remove(_key);
            arrange(); // vuelve a su hilera
        }
        const QPointF to = _placed ? _at : paper->pos();
        paper->setZValue(++m_top);
        paper->setPos(from);
        auto move = new SteadyAnimation(this);
        move->setDuration(Menus::kSlideMs);
        move->setEasingCurve(QEasingCurve::OutCubic);
        move->setStartValue(from);
        move->setEndValue(to);
        connect(move, &QVariantAnimation::valueChanged, paper, [paper](const QVariant& _v) { paper->setPos(_v.toPointF()); });
        connect(move, &QVariantAnimation::finished, this, &ProjectsView::updateSceneRect);
        move->start(QAbstractAnimation::DeleteWhenStopped);
        return true;
    }
    return false; // ya no está en el tapete
}

bool ProjectsView::paintFolder(const QString& _path, const QVariant& _color)
{
    if (_color.isValid()) {
        QSettings().setValue(colorKey(_path), _color);
    } else {
        QSettings().remove(colorKey(_path));
    }
    for (auto folder : std::as_const(m_folders)) {
        if (folder->path() == _path) {
            folder->setColor(_color.value<QColor>());
            if (folder->selected()) {
                m_colorButton->setIcon(swatch(folder->color(), 18));
            }
        }
    }
    return true;
}

void ProjectsView::travel(bool _back)
{
    QString label, error;
    if (!m_history.can(_back)) {
        return;
    }
    if (m_history.travel(_back, &label, &error)) {
        Motion::toast(this, (_back ? tr("Se deshizo: %1") : tr("Se rehízo: %1")).arg(label));
    } else {
        Motion::toast(this, error.isEmpty() ? tr("Ya no se puede deshacer: %1").arg(label) : error, true);
        m_history.drop(_back);
    }
}

void ProjectsView::resizeEvent(QResizeEvent* _event)
{
    QWidget::resizeEvent(_event);
    m_view->setGeometry(rect());
    m_emptyPage->setGeometry(rect());
    const qreal base = CuttingMat::pixelsPerCm(this);
    if (!qFuzzyCompare(base, m_view->baseScale())) { // otra pantalla
        m_view->setBaseScale(base);
        loadMat();
    }
    const bool untouched = m_fitted == m_view->generation();
    arrange();
    if (untouched) {
        showAll();
    }
    placeToolbar();
    placeLogo();
}

void ProjectsView::showEvent(QShowEvent* _event)
{
    m_view->keepBackground();
    CuttingMat::instance().wake();
    const bool untouched = m_fitted == m_view->generation();
    arrange();
    if (untouched) {
        showAll();
    }
    QWidget::showEvent(_event);
    preparePapers();
}

void ProjectsView::hideEvent(QHideEvent* _event)
{
    select(nullptr); // al volver, crear y abrir
    QWidget::hideEvent(_event);
    if (_event->spontaneous()) {
        return; // se minimizó la ventana
    }
    m_away.start();
    // Como en STARC: cada vez que se vuelve a la pantalla de proyectos, otra frase. Se elige, se acomoda y se dibuja al
    // salir, cuando nadie la ve: si se cambia al volver, se alcanza a ver la anterior, y como la ficha puede cambiar de
    // tamaño (15,2 o 20,3 cm de ancho), las carpetas brincan (el autor, 22-dic).
    m_quote->nextQuote();
    const bool untouched = m_fitted == m_view->generation();
    arrange();
    if (untouched) {
        showAll();
    }
    // Directo: `preparePapers` no hace nada con la pantalla escondida, y así se dibujaba al volver.
    m_quote->prepare(viewCm() * devicePixelRatioF(), 10);
}

void ProjectsView::placeLogo()
{
    // 2,25 cm de disco (el autor, 21-dic: un 25 % más chico), a 0,6 cm de la orilla de abajo y de
    // la derecha. No cambia con el zoom: es de la ventana, no del tapete.
    const int disc = int(std::round(2.25 * m_view->baseScale()));
    const int pad = LogoButton::shadowFor(disc);
    const int side = disc + 2 * pad;
    const int margin = int(std::round(0.6 * m_view->baseScale())) - pad;
    m_logo->setPad(pad);
    m_logo->setGeometry(width() - side - margin, height() - side - margin, side, side);
    m_logo->raise();
}

void ProjectsView::placeToolbar()
{
    // Sin ningún icono prendido no queda una cápsula vacía.
    const bool folder = !m_selectionGroup->isHidden();
    const bool any = folder ? !m_colorButton->isHidden()
                            : !m_matButton->isHidden()
            || std::any_of(m_toolbarButtons.cbegin(), m_toolbarButtons.cend(), [](auto _b) { return !_b->isHidden(); });
    GlassSkin::of(m_toolbar)->setOpacity(any ? 1 : 0);
    m_toolbar->adjustSize();
    m_toolbar->move((width() - m_toolbar->width()) / 2, kFloatingMargin);
    m_toolbar->raise();
}

void ProjectsView::applyTheme()
{
    const auto& c = Theme::color();
    m_emptyLabel->setFont(Theme::font(Theme::FontRole::H6));
    m_emptyLabel->setStyleSheet(QString("color: %1;").arg(c.onSurface.name()));
    // El mismo vidrio y las mismas medidas que el widget de las hojas y el del corcho.
    using Widgets::px;
    const int button = px(34);
    const int edge = (Widgets::barHeight() - button) / 2;
    m_toolbar->setFixedHeight(Widgets::barHeight());
    GlassSkin::of(m_toolbar)->setRadius(Widgets::barRadius());
    m_toolbar->layout()->setContentsMargins(edge, edge, edge, edge);
    m_toolbar->setStyleSheet(
        Glass::styleSheet()
        + QStringLiteral("QFrame#widgetFlotante { background: transparent; }"
                         "QToolButton { min-height: %1px; max-height: %1px; border-radius: %2px; padding: 0 %3px; }")
              .arg(button).arg(button / 2).arg(px(9)));
    for (auto button : std::as_const(m_toolbarButtons)) {
        button->setFont(Theme::iconFont(px(20)));
    }
    m_matButton->setIconSize(px(18, 18));
    m_colorButton->setIconSize(px(18, 18));
    m_toolbarButtons.at(0)->setVisible(Widgets::shown("proyectos/crear"));
    m_toolbarButtons.at(1)->setVisible(Widgets::shown("proyectos/importar"));
    m_matButton->setVisible(Widgets::shown("proyectos/tapete"));
    m_colorButton->setVisible(Widgets::shown("proyectos/color"));
    m_toolbar->adjustSize();
    placeToolbar();
    m_toolbar->update();
}
