#include "cork_page.h"
#include "theme/menu_rules.h"
#include "editor/ficha_page.h"
#include "editor/cork_texture.h"
#include "editor/cork_paper.h"
#include "theme/textures.h"
#include "theme/ink_wear.h"
#include "cork_photos.h"
#include "theme/steady_animation.h"
#include <QLocale>
#include "cork_items.h"
#include "pdf_pages.h"
#include "theme/memory.h"
#include "theme/sketches.h"
#include "theme/turns.h"
#include "card_deck.h"
#include "cork_documents.h"
#include "compare_pane.h"
#include "page_format.h"
#include "theme/motion.h"
#include "page_view.h"
#include "marker.h"
#include "pane_bar.h"

#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/theme.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QVariantAnimation>
#include <QFileInfo>
#include "storage/file_watch.h"
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QScrollBar>
#include <QSettings>
#include <QStyleOptionGraphicsItem>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QPropertyAnimation>
#include <QGraphicsOpacityEffect>
#include "storage/cloud.h"
#include "video_links.h"
#include "carried_card.h"

#include <QBuffer>
#include <QRegularExpression>

#include <QPointer>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QThreadPool>
#include <QThread>
#include <QElapsedTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QDrag>
#include <QGridLayout>
#include <QScrollArea>
#include <QSlider>
#include <QStandardPaths>
#include <QWidgetAction>
#include <QFontDatabase>
#include <QDateTime>

#include <cmath>

// ---------------------------------------------------------------------------------------------
// El panel de la derecha: las miniaturas de los documentos del proyecto, para arrastrarlas al
// corcho como hojas carta (el autor, 20-dic).

namespace {

constexpr auto kToolbarExpandedKey = "corcho/barra-ampliada";
constexpr auto kDrawerOpenKey = "corcho/cajon-abierto";
constexpr auto kPhotoFolderKey = "corcho/carpeta-fotos";
constexpr auto kPageMime = "application/x-aula-hoja";
constexpr int kDrawerWidth = 196; //!< el ancho de inicio del menú de hojas
constexpr int kDrawerMinWidth = 140;
constexpr int kDrawerWide = 460; //!< el otro ancho del doble clic en su agarradera
constexpr int kDrawerMaxWidth = 720;
constexpr int kDrawerTwoColumns = 330; //!< desde aquí, dos hojas por fila
constexpr auto kDrawerWidthKey = "corcho/ancho-cajon";
constexpr int kDrawerMargin = Menus::kMargin;
/** El círculo que abre las hojas, del tamaño que toca a la ventana. */
inline int drawerButtonSide() { return Widgets::px(56); }

/** Una miniatura que se arrastra al corcho (y, con un clic, hace lo que se le pida). */
/**
 * La hoja que vuela entre el corcho y el documento. Cubre toda la página y pinta la hoja en una
 * posición con decimales (sin saltos de un píxel) con una sombra barata de capas: el efecto de
 * sombra de Qt se rehacía en cada cuadro y la animación se veía a saltos (el autor, 21-dic).
 */
class CorkFlight : public QLabel
{
public:
    explicit CorkFlight(QWidget* _parent)
        : QLabel(_parent)
    {
        setObjectName("hojaEnVuelo");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }
    /** Cómo se ve al salir y al llegar: la copia exacta de lo que había en pantalla en cada lado. */
    void setLooks(const QPixmap& _start, const QPixmap& _end)
    {
        // Como QImage: se pintan desde varios hilos.
        m_start = _start.toImage();
        m_sheet = _end.isNull() ? m_start : _end.toImage();
        m_start.setDevicePixelRatio(1);
        m_sheet.setDevicePixelRatio(1);
        m_drawn = {};
    }
    /** De 0 (se ve como al salir) a 1 (como al llegar). */
    void setMix(qreal _mix) { m_mix = qBound(0.0, _mix, 1.0); }
    /** Solo para comprobar las pruebas de parpadeo: un cuadro oscuro en lugar de la hoja. */
    void setBlank(bool _blank) { m_blank = _blank; }
    void setSheetRect(const QRectF& _rect, qreal _opacity = 1.0)
    {
        const QRectF dirty = shadowRect(m_rect) | shadowRect(_rect);
        m_rect = _rect;
        m_opacity = _opacity;
        setProperty("hoja", _rect);
        update(dirty.toAlignedRect().adjusted(-2, -2, 2, 2));
    }
    QRectF sheetRect() const { return m_rect; }

protected:
    static QRectF shadowRect(const QRectF& _r) { return _r.adjusted(-26, -20, 26, 34); }
    void paintEvent(QPaintEvent*) override
    {
        if (m_rect.isEmpty() || m_sheet.isNull()) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setOpacity(m_opacity);
        painter.setPen(Qt::NoPen);
        // La sombra solo alrededor: debajo de la hoja, al desvanecerse ésta, se transparentaba y
        // la oscurecía entera por un instante (se veía como un parpadeo al posarse).
        painter.save();
        // (Con rectángulos, no con una figura: recortar con una figura cuesta en cada cuadro.)
        const QRect inner = m_rect.toAlignedRect().adjusted(1, 1, -1, -1);
        painter.setClipRegion(QRegion(shadowRect(m_rect).toAlignedRect().adjusted(-4, -4, 4, 4)) - QRegion(inner));
        for (int i = 6; i >= 1; --i) {
            painter.setBrush(QColor(40, 24, 10, 16));
            painter.drawRoundedRect(m_rect.adjusted(-i * 3.0, -i * 2.0, i * 3.0, i * 3.0 + 8), i * 3.0, i * 3.0);
        }
        painter.restore();
        if (m_blank) {
            painter.fillRect(m_rect, QColor(30, 20, 10));
            return;
        }
        // Al llegar mide casi lo que la ventana: estirarla y desvanecerla en un solo núcleo eran 20 ms por cuadro a 2× (23-dic). Se
        // arma por franjas, entre núcleos, a la medida de la pantalla; y ya posada, mientras se desvanece, no se vuelve a armar.
        const qreal ratio = devicePixelRatioF();
        const QRect area = QRectF(m_rect.topLeft() * ratio, m_rect.size() * ratio).toAlignedRect() & QRect(QPoint(), (QSizeF(size()) * ratio).toSize());
        if (area.isEmpty()) {
            return;
        }
        if (const Drawn now { m_rect, m_mix, area }; !m_drawn.is(now)) {
            m_drawn = now;
            if (m_face.width() < area.width() || m_face.height() < area.height()) {
                m_face = QImage(m_face.size().expandedTo(area.size()), QImage::Format_ARGB32_Premultiplied);
            }
            uchar* const bits = m_face.bits();
            const auto line = m_face.bytesPerLine();
            Parallel::rows(area.height(), 64, [&](int _from, int _to) {
                QImage band(bits + _from * line, area.width(), _to - _from, line, QImage::Format_ARGB32_Premultiplied);
                band.fill(Qt::transparent);
                QPainter p(&band);
                p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
                p.translate(-area.x(), -area.y() - _from);
                p.scale(ratio, ratio);
                // Las dos son opacas: la de llegada entera y encima la de salida desvaneciéndose. Así nunca
                // hay un cuadro en que se transparente el corcho (lo que pasa si las dos van a medias).
                p.drawImage(m_rect, m_sheet, QRectF(m_sheet.rect()));
                if (!m_start.isNull() && m_mix < 1.0) {
                    p.setOpacity(1.0 - m_mix);
                    p.drawImage(m_rect, m_start, QRectF(m_start.rect()));
                }
            });
        }
        QImage face(m_face.constBits(), area.width(), area.height(), m_face.bytesPerLine(), QImage::Format_ARGB32_Premultiplied);
        face.setDevicePixelRatio(ratio);
        painter.setRenderHint(Motion::kExactCopy);
        painter.drawImage(QPointF(area.topLeft()) / ratio, face);
    }

private:
    /** De qué es lo que ya está armado en m_face. */
    struct Drawn {
        QRectF rect;
        qreal mix = -1;
        QRect area;
        bool is(const Drawn& _other) const { return rect == _other.rect && mix == _other.mix && area == _other.area; }
    };
    QImage m_start;
    QImage m_sheet;
    QImage m_face;
    Drawn m_drawn;
    qreal m_mix = 1.0;
    bool m_blank = false;
    QRectF m_rect;
    qreal m_opacity = 1.0;
};

/** El corcho oscurecido detrás de la hoja abierta (el autor, 21-dic: «darle tantito énfasis a la hoja»). */
class CorkDim : public QWidget
{
public:
    explicit CorkDim(QWidget* _parent)
        : QWidget(_parent)
    {
        setObjectName("fondoHoja");
    }
    void setLevel(qreal _level)
    {
        m_level = _level;
        update();
    }
    qreal level() const { return m_level; }
    /**
     * Una foto fija del corcho: con ella el oscurecido es opaco y, mientras se anima o vuela la
     * hoja encima, el corcho de abajo no se vuelve a pintar cuadro por cuadro (60 fps).
     */
    void setSnapshot(const QPixmap& _snapshot)
    {
        m_snapshot = _snapshot;
        setAttribute(Qt::WA_OpaquePaintEvent, !_snapshot.isNull());
        update();
    }
    /** Cambia un pedazo de la foto fija. */
    void patch(const QPoint& _at, const QPixmap& _part)
    {
        if (m_snapshot.isNull() || _part.isNull()) {
            return;
        }
        QPainter(&m_snapshot).drawPixmap(_at, _part);
        update(QRect(_at, _part.deviceIndependentSize().toSize()));
    }
    static constexpr int kAlpha = 88;

protected:
    void paintEvent(QPaintEvent* _event) override
    {
        QPainter painter(this);
        if (!m_snapshot.isNull()) {
            painter.setRenderHint(Motion::kExactCopy);
            painter.drawPixmap(_event->rect(), m_snapshot,
                               QRectF(QPointF(_event->rect().topLeft()) * m_snapshot.devicePixelRatio(),
                                      QSizeF(_event->rect().size()) * m_snapshot.devicePixelRatio()));
        }
        painter.fillRect(_event->rect(), QColor(14, 9, 5, qRound(kAlpha * m_level)));
    }

private:
    qreal m_level = 0;
    QPixmap m_snapshot;
};

class CorkThumb : public QLabel
{
public:
    CorkThumb(const QString& _file, int _page, QWidget* _parent)
        : QLabel(_parent)
        , m_file(_file)
        , m_page(_page)
    {
        setCursor(Qt::OpenHandCursor);
    }
    /** La hoja tal como caería en el corcho (a su escala) y dónde se toma. */
    std::function<QPair<QPixmap, QPoint>()> dragImage;
    QString file() const { return m_file; }
    int page() const { return m_page; }

protected:
    void mousePressEvent(QMouseEvent* _event) override
    {
        m_from = _event->pos();
        m_pressed = _event->button() == Qt::LeftButton;
    }
    void mouseMoveEvent(QMouseEvent* _event) override
    {
        if (!m_pressed || (_event->pos() - m_from).manhattanLength() < QApplication::startDragDistance()) {
            return;
        }
        m_pressed = false;
        auto drag = new QDrag(this);
        auto data = new QMimeData;
        data->setData(kPageMime, QString("%1\n%2").arg(m_file).arg(m_page).toUtf8());
        drag->setMimeData(data);
        // Se arrastra la hoja carta a la escala del corcho (el autor, 21-dic: que se vea del tamaño
        // que tendrá junto a los post-its), tomada de donde caerá.
        if (dragImage) {
            const auto [pixmap, hotSpot] = dragImage();
            if (!pixmap.isNull()) {
                drag->setPixmap(pixmap);
                drag->setHotSpot(hotSpot);
            }
        } else if (!pixmap().isNull()) {
            drag->setPixmap(pixmap());
        }
        drag->exec(Qt::CopyAction);
    }
    void mouseReleaseEvent(QMouseEvent*) override { m_pressed = false; }

private:
    QString m_file;
    int m_page = 0;
    QPoint m_from;
    bool m_pressed = false;
};

} // namespace

/**
 * La agarradera del menú de hojas: toda su orilla izquierda. Es un widget aparte, encima de lo demás: antes
 * la orilla era del menú, la tapaba la lista y ni el cursor cambiaba (el autor, 22-dic: no se sabía que
 * se podía hacer más ancho). Doble clic: angosto o ancho.
 */
class DrawerGrip : public QWidget
{
public:
    static constexpr int kWidth = 16;
    DrawerGrip(CorkPage* _page, GlassPanel* _drawer)
        : QWidget(_drawer)
        , m_page(_page)
        , m_drawer(_drawer)
    {
        setObjectName("agarraderaCajon");
        setCursor(Qt::SizeHorCursor);
        setAttribute(Qt::WA_Hover);
        setToolTip(QObject::tr("Arrastra para hacerlo más ancho o más angosto. Doble clic: de uno a otro."));
    }

protected:
    void mousePressEvent(QMouseEvent* _event) override
    {
        if (_event->button() == Qt::LeftButton) {
            m_held = true;
            m_grabX = _event->globalPosition().x();
            m_grabWidth = m_page->drawerWidth();
            update();
        }
        _event->accept();
    }
    void mouseMoveEvent(QMouseEvent* _event) override
    {
        if (m_held) {
            m_page->setDrawerWidth(qRound(m_grabWidth + m_grabX - _event->globalPosition().x()));
        }
        _event->accept();
    }
    void mouseReleaseEvent(QMouseEvent* _event) override
    {
        if (std::exchange(m_held, false)) {
            m_page->drawerWidthChosen();
            update();
        }
        _event->accept();
    }
    void mouseDoubleClickEvent(QMouseEvent* _event) override
    {
        m_page->setDrawerWidth(m_page->drawerWidth() < kDrawerTwoColumns ? kDrawerWide : kDrawerWidth);
        m_page->drawerWidthChosen();
        _event->accept();
    }
    void paintEvent(QPaintEvent*) override
    {
        if (m_drawer->isMoving()) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        const bool lit = m_held || underMouse();
        QColor bar = Glass::ink();
        bar.setAlpha(lit ? 235 : 130);
        painter.setBrush(bar);
        const qreal wide = lit ? 5 : 4, high = lit ? 64 : 52;
        painter.drawRoundedRect(QRectF(8 - wide / 2, (height() - high) / 2, wide, high), wide / 2, wide / 2);
    }

private:
    CorkPage* m_page;
    GlassPanel* m_drawer;
    bool m_held = false;
    qreal m_grabX = 0;
    int m_grabWidth = 0;
};

/**
 * Las hojas de los documentos, a la derecha del corcho: un círculo de vidrio en la esquina que se
 * vuelve este menú, centrado a lo alto (el autor, 21-dic: «el círculo está bien abajo a la derecha, el
 * menú con todas las hojas es el que debe de estar en el centro»). Arriba, qué documento (con sus
 * versiones); de inicio sigue lo que está abierto a la izquierda, y lo que se elija se recuerda por
 * proyecto. Debajo, sus páginas, tal como salen en el editor, para arrastrarlas.
 */
class CorkDrawer : public GlassPanel
{
public:
    explicit CorkDrawer(CorkPage* _page)
        : GlassPanel(_page, Widgets::kPanelRadius)
        , m_page(_page)
        , m_timer(new QTimer(this))
    {
        setObjectName("cajonDocumentos");
        setRole(Menus::Role::Drawer, [_page] { _page->setDrawerOpen(false); });
        content()->setMouseTracking(true);
        auto outer = new QVBoxLayout(content());
        outer->setContentsMargins(0, 14, 0, 0);
        outer->setSpacing(6);
        auto header = new QHBoxLayout;
        header->setContentsMargins(14, 0, 10, 0);
        header->setSpacing(0);
        m_chooser = new QToolButton;
        m_chooser->setObjectName("selectorCajon");
        m_chooser->setPopupMode(QToolButton::InstantPopup);
        m_chooser->setToolButtonStyle(Qt::ToolButtonTextOnly);
        m_chooser->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        m_chooser->setCursor(Qt::PointingHandCursor);
        m_chooser->setFocusPolicy(Qt::NoFocus);
        header->addWidget(m_chooser);
        header->addStretch();
        outer->addLayout(header);
        m_grip = new DrawerGrip(m_page, this);
        m_grip->raise();
        m_relayout = new QTimer(this);
        m_relayout->setSingleShot(true);
        m_relayout->setInterval(140);
        QObject::connect(m_relayout, &QTimer::timeout, this, [this] { redrawThumbs(); });
        m_scroll = new QScrollArea;
        m_scroll->setWidgetResizable(true);
        m_scroll->setFrameShape(QFrame::NoFrame);
        m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        outer->addWidget(m_scroll, 1);
        QObject::connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { tend(); });
        m_timer->setInterval(0);
        QObject::connect(m_timer, &QTimer::timeout, this, [this] { renderSome(); });
    }

    /** Vuelve a leer la lista del proyecto y muestra el documento elegido. */
    /** Al abrirlo: si es el mismo documento y no cambió, sus miniaturas siguen valiendo (rehacerlas, 45 ms). */
    void freshen()
    {
        const QString file = shownFile();
        if (file.isEmpty() || file != m_shown || !m_grid || metrics() != qMakePair(m_columns, m_thumbWidth)
            || m_page->documents()->version(file) != m_version) {
            reload();
            return;
        }
        buildMenu(file); // los nombres y las versiones sí pudieron cambiar
    }
    void reload()
    {
        m_timer->stop();
        m_pending.clear();
        const QString file = shownFile();
        buildMenu(file);
        // El mismo documento (se guardó, se volvió a abrir el cajón): cada miniatura conserva la
        // imagen que tenía mientras se rehace, y la lista no se mueve. Antes se vaciaban todas y se
        // llenaban de una en una: parpadeaban en cada guardado (el autor, 21-dic).
        QHash<int, QPixmap> previous;
        int scrolled = 0;
        if (file == m_shown && m_scroll->widget()) {
            for (auto label : m_scroll->widget()->findChildren<QLabel*>("paginaCajon")) {
                auto thumb = static_cast<CorkThumb*>(label);
                const QPixmap shown = thumb->pixmap();
                if (!shown.isNull()) {
                    previous.insert(thumb->page(), shown);
                }
            }
            scrolled = m_scroll->verticalScrollBar()->value();
        }
        auto list = new QWidget;
        list->setObjectName("listaCajon");
        auto grid = new QGridLayout(list);
        grid->setContentsMargins(18, 6, 12, 18);
        grid->setHorizontalSpacing(14);
        grid->setVerticalSpacing(14);
        m_grid = grid;
        m_cells.clear();
        m_shown = file;
        const auto [columns, thumbWidth] = metrics();
        m_columns = columns;
        m_thumbWidth = thumbWidth;
        const int pages = file.isEmpty() ? 0 : m_page->documents()->pageCount(file);
        m_version = m_page->documents()->version(file);
        if (!file.isEmpty()) {
            for (int i = 0; i < pages; ++i) {
                auto cell = new QWidget(list);
                auto cellBox = new QVBoxLayout(cell);
                cellBox->setContentsMargins(0, 0, 0, 0);
                cellBox->setSpacing(2);
                auto thumb = new CorkThumb(file, i, cell);
                thumb->setObjectName("paginaCajon");
                thumb->setScaledContents(true); // al cambiar el ancho, la de antes estirada mientras
                thumb->setFixedSize(thumbWidth, thumbHeight(file, i, thumbWidth));
                if (previous.contains(i)) {
                    thumb->setPixmap(previous.value(i));
                } else if (i < kAhead) {
                    // Nunca en blanco: la borrosa de la última vez, y la nítida la sustituye.
                    if (const QImage sketch = Sketches::find(sketchKey(file, i)); !sketch.isNull()) {
                        thumb->setPixmap(QPixmap::fromImage(sketch));
                    }
                }
                thumb->setToolTip(QObject::tr("Página %1: arrástrala al corcho").arg(i + 1));
                thumb->dragImage = [this, file, i] { return sheetForDrag(file, i); };
                cellBox->addWidget(thumb, 0, Qt::AlignHCenter);
                auto number = new QLabel(QString::number(i + 1), cell);
                number->setObjectName("pistaCajon");
                number->setAlignment(Qt::AlignHCenter);
                cellBox->addWidget(number);
                grid->addWidget(cell, i / columns, i % columns, Qt::AlignTop);
                m_cells.append(cell);
                m_pending.append({ thumb, thumbWidth });
            }
        }
        grid->setRowStretch(grid->rowCount(), 1);
        m_scroll->setWidget(list);
        if (scrolled > 0) {
            list->adjustSize();
            m_scroll->verticalScrollBar()->setValue(scrolled);
        }
        for (auto label : list->findChildren<QLabel*>("pistaCajon")) {
            label->setFont(Theme::font(Theme::FontRole::Body2));
        }
        m_timer->start();
    }
    void setCurrent(const QString& _file) { m_current = _file; }
    /**
     * Con el menú cerrado: deja hechas las hojas que se van a ver al abrirlo (el autor, 23-dic: «se tardó en que se vieran
     * reflejadas las hojas»). Falso si todavía hay que volver a preguntar.
     */
    bool prepare()
    {
        if (!m_page->documents()->prepare(shownFile())) {
            return false; // componiéndose, a pedacitos
        }
        freshen();
        return true;
    }
    /** Las primeras, sin las cuales el menú se ve vacío, ¿ya están? (para las pruebas) */
    int blankAhead() const
    {
        int blank = m_cells.isEmpty() ? 1 : 0;
        for (int i = 0; i < std::min<int>(kAhead, m_cells.size()); ++i) {
            const auto thumb = m_cells.at(i)->findChild<QLabel*>("paginaCajon");
            blank += !thumb || thumb->pixmap().isNull();
        }
        return blank;
    }
    /** Cuántas hojas por fila y de qué ancho caben con el ancho de ahora. */
    QPair<int, int> metrics() const
    {
        const int wide = m_page->drawerWidth();
        const int columns = wide >= kDrawerTwoColumns ? 2 : 1;
        const int available = wide - 18 - 12 - 9; // márgenes y la barra de desplazamiento
        return { columns, qMax(80, (available - (columns - 1) * 14) / columns) };
    }
    int thumbHeight(const QString& _file, int _pageIndex, int _width) const
    {
        const QSizeF size = m_page->documents()->pageSize(_file, _pageIndex); // en un PDF, cada página la suya
        return qRound(_width * size.height() / size.width());
    }
    /** Llegó una página de un PDF: su miniatura. */
    void pageArrived(const QString& _file, int _pageIndex)
    {
        if (_file != m_shown || (!isVisible() && _pageIndex >= kAhead)) {
            return;
        }
        if (auto cell = m_cells.value(_pageIndex)) {
            if (auto thumb = cell->findChild<QLabel*>("paginaCajon")) {
                m_pending.append({ static_cast<CorkThumb*>(thumb), m_thumbWidth });
                m_timer->start();
            }
        }
    }
    int columns() const { return m_columns; }
    int thumbWidth() const { return m_thumbWidth; }
    /** El ancho cambió: las mismas miniaturas, de otro tamaño (y de otra fila), sin rehacerlas. */
    void relayout()
    {
        const auto [columns, thumbWidth] = metrics();
        if (!m_grid || (columns == m_columns && thumbWidth == m_thumbWidth)) {
            return;
        }
        m_columns = columns;
        m_thumbWidth = thumbWidth;
        for (auto cell : std::as_const(m_cells)) {
            m_grid->removeWidget(cell);
        }
        for (int i = 0; i < m_cells.size(); ++i) {
            if (auto thumb = m_cells.at(i)->findChild<QLabel*>("paginaCajon")) {
                thumb->setFixedSize(thumbWidth, thumbHeight(m_shown, i, thumbWidth));
            }
            m_grid->addWidget(m_cells.at(i), i / columns, i % columns, Qt::AlignTop);
        }
        m_relayout->start(); // nítidas cuando se deje de arrastrar
    }
    void redrawThumbs()
    {
        m_pending.clear();
        for (auto cell : std::as_const(m_cells)) {
            if (auto thumb = cell->findChild<QLabel*>("paginaCajon")) {
                m_pending.append({ static_cast<CorkThumb*>(thumb), m_thumbWidth });
            }
        }
        m_timer->start();
    }
    /** El documento que se muestra ahora (para las pruebas). */
    QString shown() const { return m_shown; }
    /** Elige un documento ("" = seguir lo abierto a la izquierda) y lo recuerda. */
    void choose(const QString& _file)
    {
        QSettings().setValue(settingsKey(), _file);
        reload();
    }
    QToolButton* chooser() const { return m_chooser; }

private:
    QString settingsKey() const
    {
        return QStringLiteral("corcho/cajon-documento/")
            + QString::fromLatin1(QCryptographicHash::hash(m_page->m_project.path().toUtf8(),
                                                           QCryptographicHash::Md5).toHex());
    }
    /** Lo elegido, si sigue existiendo; si no, lo abierto a la izquierda; si no, el principal. */
    QString shownFile() const
    {
        const ProjectFolder project = m_page->m_project;
        if (!project.isValid()) {
            return {};
        }
        const QString chosen = QSettings().value(settingsKey()).toString();
        if (!chosen.isEmpty() && !project.findDocument(chosen).file.isEmpty()) {
            return chosen;
        }
        if (!m_current.isEmpty() && !project.findDocument(m_current).file.isEmpty()) {
            return m_current;
        }
        for (const auto& group : project.documentGroups()) {
            if (!group.versions.isEmpty()) {
                return group.versions.last().file;
            }
        }
        return {};
    }
    QString label(const ProjectFolder::Document& _document) const
    {
        return _document.version.isEmpty() ? _document.title : _document.title + QStringLiteral("  ") + _document.version;
    }
    void buildMenu(const QString& _shown)
    {
        const ProjectFolder project = m_page->m_project;
        auto menu = new QMenu(m_chooser);
        menu->setToolTipsVisible(true);
        const bool following = QSettings().value(settingsKey()).toString().isEmpty();
        auto follow = menu->addAction(QObject::tr("Lo abierto a la izquierda"), m_chooser, [this] { choose({}); });
        follow->setCheckable(true);
        follow->setChecked(following);
        menu->addSeparator();
        for (const auto& group : project.documentGroups()) {
            if (group.versions.isEmpty()) {
                continue;
            }
            const auto add = [&](QMenu* _menu, const ProjectFolder::Document& _document, const QString& _text) {
                auto action = _menu->addAction(_text, m_chooser, [this, file = _document.file] { choose(file); });
                action->setCheckable(true);
                action->setChecked(!following && _document.file == _shown);
            };
            if (group.versions.size() == 1) {
                add(menu, group.versions.first(), label(group.versions.first()));
                continue;
            }
            // Con versiones: un submenú, la más nueva arriba (como en el panel).
            auto sub = menu->addMenu(group.title);
            for (int i = group.versions.size() - 1; i >= 0; --i) {
                const auto& version = group.versions.at(i);
                add(sub, version, version.version.isEmpty() ? version.title : version.version);
                if (!following && version.file == _shown) {
                    sub->setTitle(QStringLiteral("● ") + group.title);
                }
            }
        }
        delete m_chooser->menu();
        m_chooser->setMenu(menu);
        const auto document = project.findDocument(_shown);
        const QString text = _shown.isEmpty() ? QObject::tr("Sin documentos") : label(document);
        m_chooserText = text;
        elideChooser();
        m_chooser->setToolTip(following ? QObject::tr("%1 (lo abierto a la izquierda)").arg(text) : text);
    }

    void elideChooser()
    {
        m_chooser->setText(QFontMetrics(m_chooser->font()).elidedText(m_chooserText + QStringLiteral("  ⌄"),
                                                                      Qt::ElideMiddle, m_page->drawerWidth() - 46));
    }

protected:
    void resizeEvent(QResizeEvent* _event) override
    {
        GlassPanel::resizeEvent(_event);
        if (m_grip) {
            m_grip->setGeometry(0, 40, DrawerGrip::kWidth, std::max(0, height() - 80));
        }
        relayout();
        if (!m_chooserText.isEmpty()) {
            elideChooser();
        }
    }

public:
    /** La hoja carta a la escala con que se ve el corcho, con su sombra, para arrastrarla. */
    QPair<QPixmap, QPoint> sheetForDrag(const QString& _file, int _pageIndex) const
    {
        const qreal ratio = qMax<qreal>(1, devicePixelRatioF());
        const QSizeF size = m_page->sheetSize(_file, _pageIndex);
        // A la escala del corcho, con un tope (de muy cerca una hoja no cabe en la pantalla).
        const qreal zoom = qMin(m_page->view()->zoom(), 900.0 / size.height());
        const QSize sheet = (size * zoom * ratio).toSize().expandedTo(QSize(24, 30));
        const int margin = qRound(10 * ratio);
        QImage image(sheet + QSize(2 * margin, 2 * margin), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            for (int i = margin; i > 0; i -= qMax(1, margin / 5)) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(40, 24, 10, 10));
                painter.drawRoundedRect(QRectF(margin - i * 0.4, margin + i * 0.3, sheet.width() + i * 0.8, sheet.height() + i * 0.6), i, i);
            }
            const QRect paper(margin, margin, sheet.width(), sheet.height());
            painter.fillRect(paper, CorkDocuments::paper(_file));
            const QImage ink = m_page->documents()->render(_file, _pageIndex, sheet.width());
            if (!ink.isNull())
                painter.drawImage(paper.topLeft(), ink.scaled(sheet, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
            painter.setPen(QPen(QColor(0, 0, 0, 40), 1));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(paper.adjusted(0, 0, -1, -1));
        }
        // Un poco transparente, para ver dónde caerá.
        QImage faded(image.size(), QImage::Format_ARGB32_Premultiplied);
        faded.fill(Qt::transparent);
        {
            QPainter painter(&faded);
            painter.setOpacity(0.9);
            painter.drawImage(0, 0, image);
        }
        QPixmap pixmap = QPixmap::fromImage(faded);
        pixmap.setDevicePixelRatio(ratio);
        // Donde la toma el ratón es donde cae (addPage pone ahí el centro de arriba, a 20 unidades).
        const QPoint hotSpot(qRound((margin + sheet.width() / 2.0) / ratio), qRound((margin + 20 * zoom * ratio) / ratio));
        return { pixmap, hotSpot };
    }

private:
    /** Las miniaturas se pintan de a poco (un documento largo tiene decenas de páginas). */
    void renderSome()
    {
        QElapsedTimer clock;
        clock.start();
        const bool open = m_page->drawerOpen() && m_page->isVisible();
        if (!open && m_page->isBusy && m_page->isBusy()) {
            m_timer->setInterval(300); // nadie lo ha abierto: primero lo que se está haciendo
            return;
        }
        m_timer->setInterval(0);
        while (!m_pending.isEmpty() && clock.elapsed() < (isMoving() || !open ? 4 : 12)) {
            auto [thumb, width] = m_pending.takeAt(nextThumb());
            if (!thumb) {
                continue;
            }
            const qreal ratio = qMax<qreal>(1, devicePixelRatioF());
            const QImage ink = m_page->documents()->render(thumb->file(), thumb->page(), qRound(width * ratio));
            if (ink.isNull() && !thumb->pixmap().isNull()) {
                continue; // la de un PDF viene en camino: se queda la que hay
            }
            QImage sheet(ink.size().isEmpty() ? QSize(qRound(width * ratio),
                                                      qRound(thumbHeight(thumb->file(), thumb->page(), width) * ratio))
                                              : ink.size(),
                         QImage::Format_ARGB32_Premultiplied);
            sheet.fill(CorkDocuments::paper(thumb->file()));
            {
                QPainter painter(&sheet);
                painter.drawImage(0, 0, ink);
                painter.setPen(QColor(0, 0, 0, 40));
                painter.drawRect(sheet.rect().adjusted(0, 0, -1, -1));
            }
            QPixmap pixmap = QPixmap::fromImage(sheet);
            pixmap.setDevicePixelRatio(ratio);
            thumb->setPixmap(isNear(thumb) ? pixmap : small(pixmap));
            if (thumb->page() < kAhead && !ink.isNull()) {
                Sketches::keep(sketchKey(thumb->file(), thumb->page()), m_version, sheet);
            }
        }
        if (m_pending.isEmpty()) {
            m_timer->stop();
        }
    }

    /** Las que se ven y las de una pantalla más arriba y más abajo; cerrado, las primeras. */
    bool isNear(const CorkThumb* _thumb) const
    {
        if (!isVisible()) {
            return _thumb->page() < kAhead;
        }
        const QSize seen = m_scroll->viewport()->size();
        return QRect(0, -seen.height(), seen.width(), seen.height() * 3)
            .intersects(QRect(_thumb->mapTo(m_scroll->viewport(), QPoint()), _thumb->size()));
    }
    /** A la cuarta parte por lado: estirada nunca se ve en blanco, y un guion de 120 hojas pesa 3 MB en vez de 40. */
    static QPixmap small(const QPixmap& _whole)
    {
        QPixmap pixmap = _whole.scaledToWidth(std::max(24, _whole.width() / 4), Qt::SmoothTransformation);
        pixmap.setDevicePixelRatio(1);
        return pixmap;
    }

public:
    qint64 bytes() const
    {
        qint64 all = 0;
        for (auto cell : std::as_const(m_cells)) {
            if (auto thumb = cell->findChild<QLabel*>("paginaCajon")) {
                const QPixmap shown = thumb->pixmap();
                all += qint64(shown.width()) * shown.height() * 4;
            }
        }
        return all;
    }
    /** Nítidas solo las de alrededor: las demás se guardan chicas y se rehacen al acercarse. Dice si soltó algo. */
    bool tend()
    {
        bool any = false;
        const int whole = qRound(m_thumbWidth * qMax<qreal>(1, devicePixelRatioF()));
        for (auto cell : std::as_const(m_cells)) {
            auto label = cell->findChild<QLabel*>("paginaCajon");
            if (!label) {
                continue;
            }
            auto thumb = static_cast<CorkThumb*>(label);
            const int width = thumb->pixmap().width();
            if (width == 0) {
                continue; // todavía no se hace: está en la fila
            }
            if (isNear(thumb)) {
                const auto same = [thumb](const auto& _one) { return _one.first == thumb; };
                if (width < whole / 2 && std::none_of(m_pending.cbegin(), m_pending.cend(), same)) {
                    m_pending.append({ thumb, m_thumbWidth });
                    m_timer->start();
                }
            } else if (width > whole / 2) {
                thumb->setPixmap(small(thumb->pixmap()));
                any = true;
            }
        }
        return any;
    }

private:
    /** De las que faltan, la primera que se ve; si todas las que se ven ya están, la que sigue. */
    int nextThumb() const
    {
        if (isVisible()) {
            const QRect seen(QPoint(), m_scroll->viewport()->size());
            for (int i = 0; i < m_pending.size(); ++i) {
                const auto& thumb = m_pending.at(i).first;
                if (thumb && seen.intersects(QRect(thumb->mapTo(m_scroll->viewport(), QPoint()), thumb->size()))) {
                    return i;
                }
            }
        }
        return 0;
    }
    QString sketchKey(const QString& _file, int _pageIndex) const
    {
        return QStringLiteral("cajon|%1|%2|%3").arg(m_page->m_project.path(), _file).arg(_pageIndex);
    }
    static constexpr int kAhead = 12; //!< con esto se llena el menú más alto

    CorkPage* m_page;
    QToolButton* m_chooser = nullptr;
    QScrollArea* m_scroll = nullptr;
    QTimer* m_timer;
    QString m_current;
    QString m_shown;
    QList<QPair<QPointer<CorkThumb>, int>> m_pending;
    QString m_version; //!< de qué versión del archivo son las miniaturas
    QTimer* m_relayout = nullptr;

public:
    void applyTheme()
    {
        content()->setStyleSheet(
            Glass::styleSheet()
            + QStringLiteral("QScrollArea, QWidget#listaCajon { background: transparent; }"
                             "QLabel#pistaCajon { color: %1; }"
                             "QToolButton#selectorCajon { padding: 6px 8px; margin-left: -4px; text-align: left; }")
                  .arg(Glass::css(Glass::mute())));
        m_scroll->viewport()->setAutoFillBackground(false);
        for (auto label : content()->findChildren<QLabel*>("pistaCajon")) {
            label->setFont(Theme::font(Theme::FontRole::Body2));
        }
        QFont font = Theme::formFieldFont();
        font.setPixelSize(15);
        font.setWeight(QFont::Medium);
        m_chooser->setFont(font);
    }

private:
    QGridLayout* m_grid = nullptr;
    QList<QWidget*> m_cells;
    int m_columns = 1;
    int m_thumbWidth = 0;
    DrawerGrip* m_grip = nullptr;
    QString m_chooserText;
};

// ---------------------------------------------------------------------------------------------

CorkPage::CorkPage(QWidget* _parent)
    : QWidget(_parent)
    , m_scene(new QGraphicsScene(this))
    , m_saveTimer(new QTimer(this))
    , m_editTimer(new QTimer(this))
    , m_diskTimer(new QTimer(this))
    , m_photoTimer(new QTimer(this))
    , m_watcher(new FileWatch(this))
    , m_renderTimer(new QTimer(this))
{
    m_documents = std::make_unique<CorkDocuments>();
    m_documents->pageArrived = [this](const QString& _file, int _page) { pdfArrived(_file, _page); };
    connect(Marker::instance(), &Marker::changed, this, [this] {
        refreshMarker();
        m_view->showCursor();
    });
    m_pageTimer = new QTimer(this);
    m_pageTimer->setSingleShot(true);
    m_pageTimer->setInterval(0);
    connect(m_pageTimer, &QTimer::timeout, this, &CorkPage::renderDocumentPages);
    m_liveTimer = new QTimer(this);
    m_liveTimer->setSingleShot(true);
    m_liveTimer->setInterval(30);
    connect(m_liveTimer, &QTimer::timeout, this, [this] {
        if (!documentEditorOpen()) {
            return;
        }
        QElapsedTimer clock;
        clock.start();
        freshenSheets(m_documentEditor->file(), false);
        // Con muchas copias muy grandes, que escribir siga yendo primero.
        m_liveTimer->setInterval(std::clamp(int(clock.elapsed()) * 3, 30, 250));
    });
    m_renderTimer->setSingleShot(true);
    m_renderTimer->setInterval(0);
    connect(m_renderTimer, &QTimer::timeout, this, &CorkPage::renderPending);
    m_scene->setItemIndexMethod(QGraphicsScene::NoIndex);
    m_view = new CorkView(this, m_scene);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->addWidget(m_view);

    m_emptyHint = new QLabel(m_view->viewport());
    m_emptyHint->setAlignment(Qt::AlignCenter);
    m_emptyHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_emptyHint->setText(tr("Doble clic en el corcho para un post-it.\n"
                            "Arriba, fichas y fotos; a la derecha, las hojas de tus documentos.\n"
                            "Mantén presionada una chincheta para tender un hilo."));
    buildToolbar();
    m_drawerWidth = QSettings().value(kDrawerWidthKey, kDrawerWidth).toInt();
    m_drawer = new CorkDrawer(this);
    Memory::watch(this, QStringLiteral("corcho"),
                  [this] {
                      qint64 bytes = 0;
                      for (auto item : m_scene->items()) {
                          bytes += item->type() == CorkNote::Type ? static_cast<CorkNote*>(item)->cacheBytes() : 0;
                      }
                      for (const auto& tile : std::as_const(m_mapTiles)) {
                          bytes += tile.sizeInBytes();
                      }
                      return bytes;
                  },
                  [this](Memory::Want _want) {
                      const bool spare = _want == Memory::Want::Unseen;
                      if (isHidden() && !spare && m_away.isValid() && m_away.elapsed() < Memory::quietMs()) {
                          return false;
                      }
                      bool any = trimCaches(spare);
                      if (isHidden() && !m_mapTiles.isEmpty()) {
                          m_mapTiles.clear();
                          m_mapDirty.clear();
                          any = true;
                      }
                      return any;
                  });
    Memory::watch(m_drawer, QStringLiteral("menú de hojas"), [this] { return m_drawer->bytes(); },
                  [this](Memory::Want) { return m_drawer->tend(); });
    m_drawer->hide();
    m_drawerButton = new GlassButton(this, drawerButtonSide());
    m_drawerButton->setObjectName("botonCajon");
    m_drawerButton->setToolTip(tr("Documentos del proyecto: arrastra sus hojas al corcho"));
    connect(m_drawer, &GlassPanel::opened, this, &CorkPage::drawerSettled);
    connect(m_drawer, &GlassPanel::closed, this, &CorkPage::drawerSettled);
    connect(m_drawerButton, &QToolButton::clicked, this, [this] { setDrawerOpen(!drawerOpen()); });

    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(800);
    connect(m_saveTimer, &QTimer::timeout, this, [this] { saveNow(); });
    m_editTimer->setSingleShot(true);
    m_editTimer->setInterval(QApplication::doubleClickInterval());
    connect(m_editTimer, &QTimer::timeout, this, [this] {
        if (m_pendingEdit) {
            m_pendingEdit->startEditing(m_pendingEditPos);
        }
        m_pendingEdit = nullptr;
    });
    m_diskTimer->setSingleShot(true);
    m_diskTimer->setInterval(300);
    connect(m_diskTimer, &QTimer::timeout, this, &CorkPage::checkDisk);
    connect(m_watcher, &FileWatch::fileChanged, m_diskTimer, qOverload<>(&QTimer::start));
    connect(m_watcher, &FileWatch::directoryChanged, m_diskTimer, qOverload<>(&QTimer::start));
    m_photoTimer->setSingleShot(true);
    m_photoTimer->setInterval(0);
    connect(m_photoTimer, &QTimer::timeout, this, &CorkPage::loadPhotos);
    m_toolbarTimer = new QTimer(this);
    m_toolbarTimer->setSingleShot(true);
    m_toolbarTimer->setInterval(0);
    connect(m_toolbarTimer, &QTimer::timeout, this, &CorkPage::refreshToolbar);
    connect(m_scene, &QGraphicsScene::selectionChanged, m_toolbarTimer, qOverload<>(&QTimer::start));
    // Un clic en el papel donde se escribe no le quita el teclado; quien termina la escritura lo dice (`finishEditing`).
    m_scene->setStickyFocus(true);
    m_holdTimer = new QTimer(this);
    m_holdTimer->setSingleShot(true);
    m_holdTimer->setInterval(320);
    connect(m_holdTimer, &QTimer::timeout, this, [this] {
        if (auto action = std::exchange(m_holdAction, nullptr)) {
            action(m_holdPos);
        }
    });
    connect(m_scene, &QGraphicsScene::selectionChanged, this, [this] {
        const int chosen = int(m_scene->selectedItems().size());
        if ((chosen > 12) != std::exchange(m_chosen, chosen) > 12) {
            m_view->viewport()->update(); // se levantan o se posan todos
        }
        // El recorte termina si la foto deja de estar elegida.
        if (m_cropping && !m_cropping->isSelected()) {
            setCropping(m_cropping, false);
        }
        // La chincheta elegida se suelta si su papel deja de ser lo único elegido.
        if (m_pinFocus && (!m_pinFocus->isSelected() || chosen != 1)) {
            CorkNote* before = std::exchange(m_pinFocus, nullptr);
            before->update();
        }
        // Elegir otra cosa termina la escritura en curso.
        for (auto item : m_scene->items()) {
            if (item->type() == CorkNote::Type) {
                auto note = static_cast<CorkNote*>(item);
                if (note->editing() && !note->isSelected()) {
                    editingFinished(note);
                }
            }
        }
    });
    applyTheme();
}

CorkPage::~CorkPage()
{
    saveNow();
    // Que ningún hilo conteste a una página que ya no existe, y que los elementos se vayan
    // mientras la página todavía está entera (ver CorkNote::~CorkNote).
    m_reading.clear();
    m_painting.clear();
    m_reading.waitForDone();
    m_painting.waitForDone();
    delete m_deck; // sus fichas ampliadas avisan a la página al irse
    m_deck = nullptr;
    m_scene->clear();
}

void CorkPage::buildToolbar()
{
    // Las medidas las pone styleToolbar: dependen del tamaño de la ventana (Widgets).
    m_toolbar = new QFrame(this);
    m_toolbar->setObjectName("widgetFlotante");
    auto outer = new QHBoxLayout(m_toolbar);
    outer->setSpacing(2);
    // Dos caras: crear (sin nada elegido) y lo elegido (ver refreshToolbar).
    m_createGroup = new QWidget(m_toolbar);
    auto layout = new QHBoxLayout(m_createGroup);
    layout->setContentsMargins({});
    layout->setSpacing(2);
    outer->addWidget(m_createGroup);
    m_selectionGroup = new QWidget(m_toolbar);
    m_selectionGroup->hide();
    outer->addWidget(m_selectionGroup);

    const auto addButton = [this, layout](const QString& _id, const QString& _tip, const std::function<QIcon()>& _icon,
                                          const QSize& _size, const std::function<void()>& _action) {
        auto button = new QToolButton(m_createGroup);
        button->setToolTip(_tip);
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
        connect(button, &QToolButton::clicked, this, _action);
        layout->addWidget(button);
        m_barIcons.append({ _id, button, _icon, _size });
        return button;
    };
    // Los de crear también se toman: sostenidos o arrastrados, su papel sale de la barra y se suelta donde se quiera.
    m_pickTimer = new QTimer(this);
    m_pickTimer->setSingleShot(true);
    m_pickTimer->setInterval(320);
    connect(m_pickTimer, &QTimer::timeout, this, &CorkPage::pickFromBar);
    const auto carries = [this](QToolButton* _button, CorkBoard::Kind _kind, CorkBoard::Ruling _ruling = CorkBoard::Ruling::Blank) {
        _button->setToolTip(tr("%1. Clic: al centro; sostenido, lo llevas a donde quieras").arg(_button->toolTip()));
        m_barPapers.insert(_button, { _kind, _ruling });
        _button->installEventFilter(this);
        return _button;
    };

    // Crear: un post-it (del último color elegido; el color se cambia ya clavado), las tres
    // fichas y fotos. Sin letreros ni colores aquí (el autor, 20-dic).
    auto postIt = addButton("corcho/postit", tr("Post-it"), [] {
        const QColor color(QSettings().value(kPostItColorKey).toString());
        return postItIcon(color.isValid() ? color : CorkBoard::postItColors().first().first);
    }, QSize(22, 18), [this] { addNote(CorkBoard::Kind::PostIt); });
    postIt->setObjectName("botonPostit");
    carries(postIt, CorkBoard::Kind::PostIt);
    const QColor line(120, 165, 205);
    const std::tuple<CorkBoard::Ruling, QString, QString> cards[] = {
        { CorkBoard::Ruling::Blank, QStringLiteral("corcho/ficha"), tr("Ficha en blanco") },
        { CorkBoard::Ruling::Grid, QStringLiteral("corcho/ficha-cuadricula"), tr("Ficha con cuadrícula") },
        { CorkBoard::Ruling::Lines, QStringLiteral("corcho/ficha-renglones"), tr("Ficha con renglones") },
    };
    for (const auto& [ruling, id, tip] : cards) {
        carries(addButton(id, tip, [ruling = ruling, line] { return cardIcon(ruling, line); }, QSize(22, 16),
                          [this, ruling = ruling] { addNote(CorkBoard::Kind::Card, {}, ruling); }),
                CorkBoard::Kind::Card, ruling);
    }
    auto photo = addButton("corcho/foto", tr("Fotos (también se arrastran desde Finder o se pegan, igual que el link de un video)"),
                           [] { return polaroidIcon(Widgets::px(26)); }, QSize(26, 26), [this] { choosePhotos(); });
    photo->setObjectName("botonFoto");
    carries(photo, CorkBoard::Kind::Photo);
    auto pin = addButton("corcho/chincheta", tr("Chincheta suelta, para tender hilos"),
              [] { return pinSwatch(QColor(QSettings().value(kPinColorKey).toString()).isValid()
                                        ? QColor(QSettings().value(kPinColorKey).toString()) : CorkBoard::pinColors().first().first); },
              QSize(18, 18), [this] { addNote(CorkBoard::Kind::Pin, {}, CorkBoard::Ruling::Blank, QPointF(qQNaN(), qQNaN()), false); });
    pin->setObjectName("botonChincheta");
    carries(pin, CorkBoard::Kind::Pin);
    // El marcatextos: solo si hay hojas a las que sirva, y a su derecha el color mientras se tiene en la mano.
    m_markerButton = new QToolButton(m_toolbar);
    m_markerButton->setObjectName("marcatextos");
    m_markerButton->setToolTip(tr("Marcatextos: arrastra sobre el texto de una hoja para subrayarlo (Esc lo deja)"));
    m_markerButton->setCheckable(true);
    m_inkButton = new QToolButton(m_toolbar);
    m_inkButton->setObjectName("tintaMarcatextos");
    m_inkButton->setToolTip(tr("Color del marcatextos"));
    m_inkButton->setPopupMode(QToolButton::InstantPopup);
    auto inks = new QMenu(m_inkButton);
    connect(inks, &QMenu::aboutToShow, this, [inks] { Marker::instance()->fillInks(inks); });
    m_inkButton->setMenu(inks);
    for (auto button : { m_markerButton, m_inkButton }) {
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
        button->hide();
        outer->addWidget(button);
    }
    connect(m_markerButton, &QToolButton::clicked, this, [] { Marker::instance()->toggle(); });
    m_zoomButton = new QToolButton(m_toolbar);
    m_zoomButton->setObjectName("zoomCorcho");
    m_zoomButton->setToolTip(tr("Zoom: clic para ver todo; ⌘0, tamaño real"));
    m_zoomButton->setCursor(Qt::PointingHandCursor);
    m_zoomButton->setFocusPolicy(Qt::NoFocus);
    connect(m_zoomButton, &QToolButton::clicked, this, &CorkPage::zoomToFit);
    m_zoomLabel = new QLabel(m_zoomButton);
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    m_zoomLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto zoomLayout = new QHBoxLayout(m_zoomButton);
    zoomLayout->setContentsMargins(6, 0, 6, 0);
    zoomLayout->addWidget(m_zoomLabel);
    outer->addWidget(m_zoomButton);
    // El disquete, como en las hojas (el autor, 21-dic): verde guardado, rojo con cambios por guardar.
    m_saveMark = new Motion::IconSwap(m_toolbar);
    m_saveMark->setObjectName("disqueteCorcho");
    outer->addWidget(m_saveMark);

    GlassSkin::install(m_toolbar, Widgets::barRadius());
    m_moreOpen = QSettings().value(kToolbarExpandedKey, false).toBool();
    m_moreBar = new QFrame(this);
    m_moreBar->setObjectName("widgetFlotanteMas");
    m_moreBar->hide();
    GlassSkin::install(m_moreBar, Widgets::barRadius());
    // Otro tamaño de ventana, o se prendió o apagó un icono (menú Widget).
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, [this] {
        applyTheme();
        refreshToolbar();
    });
}

void CorkPage::styleToolbar()
{
    using Widgets::px;
    const int height = Widgets::barHeight();
    const int button = px(34);
    const int edge = (height - button) / 2;
    const QString sheet = Glass::styleSheet()
        + QStringLiteral("QFrame#widgetFlotante, QFrame#widgetFlotanteMas { background: transparent; }"
                         "QToolButton { min-height: %1px; max-height: %1px; border-radius: %2px; padding: 0 %3px; }"
                         "QToolButton#desplegable { padding: 0 %4px; }")
              .arg(button).arg(button / 2).arg(px(7)).arg(px(10));
    for (QFrame* bar : { m_toolbar, m_moreBar }) {
        bar->setStyleSheet(sheet);
        bar->setFixedHeight(height);
        GlassSkin::of(bar)->setRadius(height / 2.0);
    }
    m_toolbar->layout()->setContentsMargins(edge, edge, edge, edge);
    m_saveMark->setFixedSize(px(18, 18));
    m_zoomButton->setFixedWidth(px(58));
    m_zoomLabel->setFont(Widgets::font(Theme::FontRole::Body2));
    for (const auto& entry : std::as_const(m_barIcons)) {
        entry.button->setIcon(entry.icon());
        entry.button->setIconSize(px(entry.size.width(), entry.size.height()));
        entry.button->setVisible(Widgets::shown(entry.id));
    }
    m_zoomButton->setVisible(Widgets::shown("corcho/zoom"));
    refreshMarker();
    const bool mark = Widgets::shown("corcho/guardado");
    m_saveMark->setVisible(mark);
    m_savedShown = -1;
    showSaved(!m_saveTimer->isActive());
    m_toolbar->layout()->setContentsMargins(edge, edge, mark ? px(16) : edge, edge);
}

QList<CorkThread*> CorkPage::selectedThreads() const
{
    QList<CorkThread*> threads;
    for (auto item : m_scene->selectedItems()) {
        if (auto thread = qgraphicsitem_cast<CorkThread*>(item)) {
            threads.append(thread);
        }
    }
    return threads;
}

namespace {

/** Las letras que se ofrecen en los papeles: de máquina, de libro, de mano. Solo las instaladas. */
QStringList noteFonts()
{
    static QStringList fonts;
    if (fonts.isEmpty()) {
        const QStringList wanted = { "Helvetica Neue", "Avenir Next", "Futura", "Gill Sans", "Georgia",
                                     "Times New Roman", "Baskerville", "American Typewriter", "Courier New",
                                     "Marker Felt", "Noteworthy", "Chalkboard SE", "Bradley Hand", "Snell Roundhand" };
        const QStringList installed = QFontDatabase::families();
        for (const QString& family : wanted) {
            if (installed.contains(family)) {
                fonts.append(family);
            }
        }
        if (fonts.isEmpty()) {
            fonts.append("Helvetica Neue");
        }
    }
    return fonts;
}

const QList<int> kFontSizes = { 10, 12, 13, 15, 17, 19, 22, 26, 30, 36, 44, 54, 64 };

/**
 * El tamaño de un papel en centímetros, para la barra («7,6 × 7,6 cm»). El autor mide en centímetros
 * (20-dic): todo lo que se muestra va en cm y mm; las pulgadas solo quedan dentro, porque los
 * papeles de verdad (post-its, fichas, carta) se fabrican en pulgadas.
 */
QString centimetersText(const QSizeF& _size)
{
    const auto number = [](qreal _units) {
        const qreal cm = _units / CorkBoard::kUnitsPerInch * 2.54;
        QString text = QLocale(QLocale::Spanish, QLocale::Mexico).toString(cm, 'f', 1);
        if (text.endsWith(QStringLiteral(".0")) || text.endsWith(QStringLiteral(",0"))) {
            text.chop(2);
        }
        return text.replace('.', ',');
    };
    return QStringLiteral("%1 × %2 cm").arg(number(_size.width()), number(_size.height()));
}

} // namespace

QMenu* CorkPage::sizeMenu(const QList<CorkNote*>& _notes, QWidget* _parent)
{
    auto menu = new QMenu(tr("Tamaño"), _parent);
    menu->setToolTipsVisible(true);
    if (_notes.isEmpty()) {
        return menu;
    }
    // Cada tamaño con su dibujo a escala (el más grande llena el cuadro) y su medida, sin más
    // texto (el autor, 21-dic); el nombre («Clásico», «Postal») va en el globo.
    const auto kind = _notes.first()->kind();
    const auto presets = CorkBoard::sizePresets(kind);
    qreal largest = 1;
    for (const auto& preset : presets) {
        const QSizeF target = _notes.first()->sizeFor(preset.first);
        largest = std::max({ largest, target.width(), target.height() });
    }
    const QColor fill = kind == CorkBoard::Kind::PostIt
        ? (_notes.first()->item().color.isValid() ? _notes.first()->item().color : CorkBoard::postItColors().first().first)
        : kind == CorkBoard::Kind::Card
        ? (_notes.first()->item().color.isValid() ? _notes.first()->item().color : CorkBoard::cardColors().first().first)
        : kind == CorkBoard::Kind::Page ? CorkDocuments::paper(_notes.first()->item().file)
                                        : QColor("#F6F4EE");
    const auto shapeIcon = [fill](const QSizeF& _size, qreal _largest) {
        constexpr int kBox = 22;
        QPixmap pixmap(QSize(kBox, kBox) * 2);
        pixmap.setDevicePixelRatio(2);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        const QSizeF shown = _size / _largest * (kBox - 2);
        const QRectF r(QPointF((kBox - shown.width()) / 2, (kBox - shown.height()) / 2), shown);
        painter.setPen(QPen(QColor(0, 0, 0, 90), 0.8));
        painter.setBrush(fill);
        painter.drawRoundedRect(r, 1.2, 1.2);
        return QIcon(pixmap);
    };
    for (const auto& [inches, name] : presets) {
        const QSizeF target = _notes.first()->sizeFor(inches);
        auto action = menu->addAction(shapeIcon(target, largest), centimetersText(target));
        action->setIconVisibleInMenu(true);
        // «Carta» solo si lo es: un PDF puede medir otra cosa.
        action->setToolTip(kind == CorkBoard::Kind::Page && _notes.first()->isPdf() && inches.width() > 8 ? tr("Tamaño de la página") : name);
        action->setCheckable(true);
        action->setChecked(std::abs(target.width() - _notes.first()->size().width()) < 1.5
                           && std::abs(target.height() - _notes.first()->size().height()) < 1.5);
        connect(action, &QAction::triggered, this, [this, _notes, inches = inches] {
            bool refused = false;
            for (auto note : _notes) {
                if (note->kind() == _notes.first()->kind()) {
                    refused = !note->setSize(note->sizeFor(inches)) || refused;
                }
            }
            if (refused) {
                emit statusMessage(tr("En ese tamaño el texto ya no cabe: achica la letra o deja el papel más grande."));
            }
            commit();
            QTimer::singleShot(0, this, &CorkPage::refreshToolbar);
        });
    }
    menu->addSeparator();
    const auto growIcon = [](bool _bigger) {
        QPixmap pixmap(QSize(22, 22) * 2);
        pixmap.setDevicePixelRatio(2);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor(200, 200, 205), 1.4, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(6, 11), QPointF(16, 11));
        if (_bigger) {
            painter.drawLine(QPointF(11, 6), QPointF(11, 16));
        }
        return QIcon(pixmap);
    };
    auto bigger = menu->addAction(growIcon(true), tr("Más grande"), this, [this, _notes] {
        for (auto note : _notes) {
            note->setSize(note->size() * 1.15);
        }
        commit();
        QTimer::singleShot(0, this, &CorkPage::refreshToolbar);
    });
    bigger->setIconVisibleInMenu(true);
    auto smaller = menu->addAction(growIcon(false), tr("Más chico"), this, [this, _notes] {
        bool refused = false;
        for (auto note : _notes) {
            refused = !note->setSize(note->size() / 1.15) || refused;
        }
        if (refused) {
            emit statusMessage(tr("Más chico ya no cabe el texto."));
        }
        commit();
        QTimer::singleShot(0, this, &CorkPage::refreshToolbar);
    });
    smaller->setIconVisibleInMenu(true);
    return menu;
}

void CorkPage::refreshToolbar()
{
    const QRect before = m_toolbar->isVisible() ? m_toolbar->geometry() : QRect();
    const auto notes = selectedNotes();
    const auto threads = selectedThreads();
    const bool any = !notes.isEmpty() || !threads.isEmpty();
    CorkNote* pin = (m_pinFocus && notes.size() == 1 && notes.first() == m_pinFocus) ? m_pinFocus : nullptr;
    refreshMarker(false);
    // El post-it de crear, del color con que nacerá.
    for (const auto& entry : std::as_const(m_barIcons)) {
        if (entry.id == QLatin1String("corcho/postit")) {
            entry.button->setIcon(entry.icon());
        }
    }
    const auto wanted = [](const char* _id) { return Widgets::shown(QLatin1String(_id)); };
    // Se rehace la cara de lo elegido (es poca cosa) con lo que ahora está elegido.
    delete m_selectionGroup->layout();
    qDeleteAll(m_selectionGroup->findChildren<QWidget*>(Qt::FindDirectChildrenOnly));
    auto mainLayout = new QHBoxLayout(m_selectionGroup);
    mainLayout->setContentsMargins({});
    mainLayout->setSpacing(2);
    // Lo que se puede plegar en «más» si la pestaña es angosta: la letra y el tamaño.
    if (m_moreBar) {
        delete m_moreBar->layout();
        qDeleteAll(m_moreBar->findChildren<QWidget*>(Qt::FindDirectChildrenOnly));
    }
    auto extras = new QWidget(m_selectionGroup);
    auto extrasLayout = new QHBoxLayout(extras);
    extrasLayout->setContentsMargins({});
    extrasLayout->setSpacing(2);
    QHBoxLayout* layout = mainLayout; // a dónde van los botones que se están poniendo
    const auto& c = Theme::color();
    const QColor muted = Theme::between(c.onBackground, c.background);
    bool first = true;
    const auto section = [&]() {
        if (!first) {
            layout->addSpacing(12);
        }
        first = false;
    };
    const auto applied = [this](const std::function<void()>& _action) {
        return [this, _action] {
            _action();
            commit();
            // Después de que termine el clic: el botón que se tocó se va con la cara vieja.
            QTimer::singleShot(0, this, &CorkPage::refreshToolbar);
        };
    };
    const auto button = [&](const QIcon& _icon, const QString& _tip, bool _checked, const std::function<void()>& _action,
                            bool _checkable = true) {
        auto b = new QToolButton(m_selectionGroup);
        b->setIcon(_icon);
        b->setIconSize(Widgets::px(22, 18));
        b->setToolTip(_tip);
        b->setCheckable(_checkable);
        b->setChecked(_checked);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QToolButton::clicked, this, applied(_action));
        layout->addWidget(b);
        return b;
    };
    const auto textButton = [&](const QString& _text, const QString& _tip, const QFont& _font) {
        auto b = new QToolButton(m_selectionGroup);
        b->setText(_text);
        b->setToolTip(_tip);
        b->setFont(_font);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setPopupMode(QToolButton::InstantPopup);
        b->setObjectName("desplegable");
        layout->addWidget(b);
        return b;
    };
    // Un desplegable de color: el círculo del color de ahora; al abrirse, los círculos de todos
    // (sin nombres: el color basta; el nombre queda en el globo).
    const auto colorChooser = [&](const QString& _tip, const QVector<QPair<QColor, QString>>& _colors,
                                  const QColor& _current, const std::function<void(const QColor&)>& _apply) {
        auto b = new QToolButton(m_selectionGroup);
        b->setObjectName("desplegableColor");
        b->setIcon(swatch(_current, 18));
        b->setIconSize(Widgets::px(18, 18));
        b->setToolTip(_tip);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        // Los menús se llenan al abrirse: armarlos en cada clic a un papel costaba un par de cuadros.
        auto menu = new QMenu(b);
        connect(menu, &QMenu::aboutToShow, this, [menu, applied, _colors, _current, _apply] {
        if (!menu->isEmpty()) {
            return;
        }
        auto row = new QWidget(menu);
        auto rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(8, 6, 8, 6);
        rowLayout->setSpacing(4);
        for (const auto& [color, name] : _colors) {
            auto dot = new QToolButton(row);
            dot->setObjectName("puntoColor");
            dot->setIcon(swatch(color, 20));
            dot->setIconSize(QSize(20, 20));
            dot->setToolTip(name);
            dot->setCheckable(true);
            dot->setChecked(color == _current);
            dot->setCursor(Qt::PointingHandCursor);
            dot->setAutoRaise(true);
            const auto apply = applied([_apply, color = color] { _apply(color); });
            connect(dot, &QToolButton::clicked, menu, [menu, apply] {
                menu->close();
                apply();
            });
            rowLayout->addWidget(dot);
        }
        auto action = new QWidgetAction(menu);
        action->setDefaultWidget(row);
        menu->addAction(action);
        });
        b->setMenu(menu);
        b->setPopupMode(QToolButton::InstantPopup);
        layout->addWidget(b);
    };

    QList<CorkNote*> postIts, cards, photos, pages, texts;
    for (auto note : notes) {
        switch (note->kind()) {
        case CorkBoard::Kind::PostIt:
            postIts.append(note);
            texts.append(note);
            break;
        case CorkBoard::Kind::Card:
            cards.append(note);
            texts.append(note);
            break;
        case CorkBoard::Kind::Photo:
            photos.append(note);
            if (note->hasText() && !m_cropping) {
                texts.append(note);
            }
            break;
        case CorkBoard::Kind::Credential:
        case CorkBoard::Kind::Pin:
            break;
        case CorkBoard::Kind::Page:
            pages.append(note);
            break;
        }
    }
    // Las sueltas no tienen otra cosa que elegir: siempre dan las opciones de la chincheta.
    QList<CorkNote*> pins;
    const bool loose = !notes.isEmpty() && std::all_of(notes.cbegin(), notes.cend(), [](CorkNote* _note) { return _note->isPin(); });
    if (loose) {
        pins = notes;
    } else if (pin) {
        pins.append(pin);
    }
    if (!pins.isEmpty()) {
        // La chincheta elegida: con qué va clavado (en su color) y su color.
        section();
        const QColor pinNow = pins.first()->pinColor();
        for (const auto& [style, name] : CorkBoard::pinStyles()) {
            if (loose && style == CorkBoard::PinStyle::Tape) {
                continue; // la cinta sola no sujeta nada
            }
            button(pinSwatch(pinNow, style), name, pins.first()->pinStyle() == style, [pins, style = style] {
                for (auto pin : pins) {
                    pin->setPinStyle(style);
                    pin->layoutText(); // la cinta y el alfiler bajan o suben el texto
                }
                QSettings().setValue(kPinStyleKey, CorkBoard::pinStyleName(style));
            });
        }
        layout->addSpacing(6);
        colorChooser(tr("Color de la chincheta"), CorkBoard::pinColors(), pinNow, [pins](const QColor& _color) {
            for (auto pin : pins) {
                pin->setPinColor(_color);
            }
            QSettings().setValue(kPinColorKey, _color.name());
        });
    } else {
        if (!postIts.isEmpty() && wanted("elegido/color")) {
            section();
            colorChooser(tr("Color del post-it"), CorkBoard::postItColors(), postIts.first()->item().color,
                         [postIts](const QColor& _color) {
                             for (auto note : postIts) {
                                 note->setColor(_color);
                             }
                             QSettings().setValue(kPostItColorKey, _color.name());
                         });
        }
        if (!cards.isEmpty()) {
            section();
            const QColor cardColor = cards.first()->item().color.isValid() ? cards.first()->item().color
                                                                            : CorkBoard::cardColors().first().first;
            if (wanted("elegido/color"))
                colorChooser(tr("Color de la ficha"), CorkBoard::cardColors(), cardColor, [this, cards](const QColor& _color) {
                for (auto note : withDeckMates(cards)) { // un conjunto comparte color
                    note->setColor(_color);
                }
            });
            layout->addSpacing(4);
            const QColor line(120, 165, 205);
            const QList<QPair<CorkBoard::Ruling, QString>> rulings
                = { { CorkBoard::Ruling::Blank, tr("En blanco") },
                    { CorkBoard::Ruling::Grid, tr("Cuadrícula") },
                    { CorkBoard::Ruling::Lines, tr("Renglones") } };
            for (const auto& [ruling, name] : rulings) {
                if (!wanted("elegido/tipo")) {
                    break;
                }
                // Las fichas de la barra, del color de la elegida.
                QIcon icon = cardIcon(ruling, line);
                {
                    QPixmap tinted = icon.pixmap(QSize(22, 15), 2.0);
                    QPainter painter(&tinted);
                    painter.setCompositionMode(QPainter::CompositionMode_Multiply);
                    painter.fillRect(QRectF(0, 0, tinted.width(), tinted.height()), cardColor);
                    painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                    painter.drawPixmap(0, 0, icon.pixmap(QSize(22, 15), 2.0));
                    icon = QIcon(tinted);
                }
                button(icon, name, cards.first()->item().ruling == ruling, [this, cards, ruling = ruling] {
                    for (auto note : cards) {
                        note->setRuling(ruling);
                        if (!note->textFits()) {
                            overflow(note, [](QTextCursor&) {}); // las rayas bajan el texto: lo que sobra, a la siguiente
                        }
                    }
                });
            }
            if (postIts.isEmpty() && photos.isEmpty() && pages.isEmpty()) {
                layout->addSpacing(4);
                CorkNote* lead = cards.first();
                bool together = cards.size() > 1;
                for (auto note : cards) {
                    together = together && !lead->deck().isEmpty() && note->deck() == lead->deck();
                }
                if (cards.size() > 1 && !together) {
                    button(glyph(Glyph::Deck, muted), tr("Hacer un conjunto: se numeran y comparten color"), false,
                           [this, cards] { makeDeck(cards); }, false)->setObjectName("botonConjunto");
                } else if (cards.size() == 1) {
                    if (lead->deckTotal() > 1) {
                        auto where = new QLabel(QStringLiteral("%1 / %2").arg(lead->deckOrder()).arg(lead->deckTotal()), m_selectionGroup);
                        where->setObjectName("numeroFicha");
                        layout->addWidget(where);
                    }
                    auto more = button(glyph(Glyph::Plus, muted), tr("Otra ficha a la derecha, en el mismo conjunto"), false, [] {}, false);
                    more->setObjectName("botonOtraFicha");
                    more->setIconSize(Widgets::px(18, 18));
                    disconnect(more, &QToolButton::clicked, nullptr, nullptr);
                    connect(more, &QToolButton::clicked, this, [this, id = lead->id()] {
                        QTimer::singleShot(0, this, [this, id] { addCardAfter(id); });
                    });
                }
            }
        }
        // Post-it o ficha (el autor, 20-dic: el post-it junto a las fichas): se cambia uno por otro
        // sin perder lo escrito. Al post-it le toca el último color de post-it; a la ficha, blanca.
        if (!postIts.isEmpty() && cards.isEmpty() && wanted("elegido/tipo")) {
            layout->addSpacing(4);
            const QColor line(120, 165, 205);
            button(postItIcon(postIts.first()->item().color), tr("Post-it"), true, [] {});
            const QList<QPair<CorkBoard::Ruling, QString>> rulings
                = { { CorkBoard::Ruling::Blank, tr("Volverlo ficha en blanco") },
                    { CorkBoard::Ruling::Grid, tr("Volverlo ficha con cuadrícula") },
                    { CorkBoard::Ruling::Lines, tr("Volverlo ficha con renglones") } };
            for (const auto& [ruling, name] : rulings) {
                button(cardIcon(ruling, line), name, false, [this, postIts, ruling = ruling] {
                    for (auto note : postIts) {
                        if (!note->setKind(CorkBoard::Kind::Card, CorkBoard::cardColors().first().first, ruling)) {
                            textIsFull(note);
                        }
                    }
                });
            }
        }
        if (!cards.isEmpty() && postIts.isEmpty() && wanted("elegido/tipo")) {
            QColor postItColor(QSettings().value(kPostItColorKey).toString());
            if (!postItColor.isValid()) {
                postItColor = CorkBoard::postItColors().first().first;
            }
            button(postItIcon(postItColor), tr("Volverlo post-it"), false, [this, cards, postItColor] {
                for (auto note : cards) {
                    if (!note->setKind(CorkBoard::Kind::PostIt, postItColor, CorkBoard::Ruling::Blank)) {
                        textIsFull(note);
                    }
                }
            });
        }
        if (!texts.isEmpty()
            && (wanted("elegido/tipografia") || wanted("elegido/cuerpo") || wanted("elegido/enfasis") || wanted("elegido/alineacion"))) {
            // La letra: tipografía y tamaño, negrita, itálica y subrayado, y dónde va el texto.
            layout = extrasLayout;
            section();
            CorkNote* lead = texts.first();
            QFont shown(lead->fontFamily());
            shown.setPixelSize(Widgets::px(13));
            auto family = textButton(lead->fontFamily(), tr("Tipografía: %1").arg(lead->fontFamily()), shown);
            family->setProperty("tipografia", true);
            auto families = new QMenu(family);
            connect(families, &QMenu::aboutToShow, this, [this, families, applied, texts, lead] {
            if (!families->isEmpty()) {
                return;
            }
            for (const QString& name : noteFonts()) {
                auto action = families->addAction(name);
                QFont font(name);
                font.setPixelSize(15);
                action->setFont(font);
                action->setCheckable(true);
                action->setChecked(name == lead->fontFamily());
                connect(action, &QAction::triggered, this, applied([this, texts, name] {
                    bool refused = false;
                    for (auto note : texts) {
                        refused = !note->setTypography(name, note->item().fontSize) || refused;
                    }
                    if (refused) {
                        emit statusMessage(tr("Con esa letra el texto ya no cabe: agranda el papel."));
                    }
                }));
            }
            });
            family->setMenu(families);
            family->setVisible(wanted("elegido/tipografia"));
            QFont plain = Widgets::font(Theme::FontRole::Body2);
            auto size = textButton(QString::number(qRound(lead->fontSize())), tr("Tamaño de la letra"), plain);
            auto sizes = new QMenu(size);
            for (int points : kFontSizes) {
                auto action = sizes->addAction(QString::number(points));
                action->setCheckable(true);
                action->setChecked(qRound(lead->fontSize()) == points);
                connect(action, &QAction::triggered, this, applied([this, texts, points] {
                    bool refused = false;
                    for (auto note : texts) {
                        refused = !note->setTypography(note->fontFamily(), points) || refused;
                    }
                    if (refused) {
                        emit statusMessage(tr("Con esa letra el texto ya no cabe: agranda el papel."));
                    }
                }));
            }
            size->setMenu(sizes);
            size->setVisible(wanted("elegido/cuerpo"));
            layout->addSpacing(4);
            const QList<QPair<Manuscript::Style, QString>> styles
                = { { Manuscript::Bold, tr("Negrita (⌘B)") }, { Manuscript::Italic, tr("Itálica (⌘I)") },
                    { Manuscript::Underline, tr("Subrayado (⌘U)") } };
            for (const auto& [style, tip] : styles) {
                if (!wanted("elegido/enfasis")) {
                    break;
                }
                QFont font = plain;
                font.setPixelSize(Widgets::px(14));
                font.setBold(style == Manuscript::Bold);
                font.setItalic(style == Manuscript::Italic);
                font.setUnderline(style == Manuscript::Underline);
                auto b = new QToolButton(m_selectionGroup);
                b->setText(style == Manuscript::Bold ? "B" : style == Manuscript::Italic ? "I" : "U");
                b->setFont(font);
                b->setToolTip(tip);
                b->setCursor(Qt::PointingHandCursor);
                b->setFocusPolicy(Qt::NoFocus);
                b->setFixedWidth(Widgets::px(34));
                connect(b, &QToolButton::clicked, this, [this, style = style] { toggleEmphasis(style); });
                layout->addWidget(b);
            }
            layout->addSpacing(4);
            const QList<QPair<CorkBoard::HAlign, Glyph>> horizontal
                = { { CorkBoard::HAlign::Left, Glyph::AlignLeft }, { CorkBoard::HAlign::Center, Glyph::AlignCenter },
                    { CorkBoard::HAlign::Right, Glyph::AlignRight } };
            const QStringList horizontalTips = { tr("A la izquierda"), tr("Al centro"), tr("A la derecha") };
            const bool aligned = wanted("elegido/alineacion");
            for (int i = 0; aligned && i < horizontal.size(); ++i) {
                const auto align = horizontal.at(i).first;
                button(glyph(horizontal.at(i).second, muted), horizontalTips.at(i), lead->align() == align, [texts, align] {
                    for (auto note : texts) {
                        note->setAlignment(align);
                    }
                })->setIconSize(Widgets::px(18, 18));
            }
            const QList<QPair<CorkBoard::VAlign, Glyph>> vertical
                = { { CorkBoard::VAlign::Top, Glyph::AlignTop }, { CorkBoard::VAlign::Middle, Glyph::AlignMiddle },
                    { CorkBoard::VAlign::Bottom, Glyph::AlignBottom } };
            const QStringList verticalTips = { tr("Arriba"), tr("En medio"), tr("Abajo") };
            for (int i = 0; aligned && i < vertical.size(); ++i) {
                const auto valign = vertical.at(i).first;
                button(glyph(vertical.at(i).second, muted), verticalTips.at(i), lead->valign() == valign, [texts, valign] {
                    for (auto note : texts) {
                        note->setVerticalAlignment(valign);
                    }
                })->setIconSize(Widgets::px(18, 18));
            }
        }
        layout = mainLayout;
        if (!photos.isEmpty()) {
            section();
            CorkNote* photo = photos.first();
            const bool cropping = photos.size() == 1 && m_cropping == photo;
            if (photos.size() == 1 && (cropping || wanted("elegido/recortar"))) {
                auto crop = button(glyph(Glyph::Crop, muted), cropping ? tr("Terminar el recorte (Esc)")
                                                                     : tr("Recortar: mueve la foto dentro del marco y "
                                                                          "jala sus orillas y esquinas para el ancho y el alto (doble clic)"),
                                   cropping, [] {});
                crop->setIconSize(Widgets::px(18, 18));
                disconnect(crop, &QToolButton::clicked, nullptr, nullptr);
                connect(crop, &QToolButton::clicked, this, [this, photo, cropping] { setCropping(photo, !cropping); });
            }
            if (!cropping && wanted("elegido/escribir")) {
                // El lápiz: abre debajo de la foto el espacio para escribir, y lo quita.
                const bool on = photo->hasCaption();
                auto pencil = button(glyph(Glyph::Edit, muted), on ? tr("Quitar el espacio para escribir (lo escrito se guarda)")
                                                                   : tr("Escribir debajo de la foto, como en una polaroid"),
                                     on, [this, photos, on] {
                                         finishEditing();
                                         for (auto note : photos) {
                                             note->setCaption(!on);
                                         }
                                         if (!on && photos.size() == 1) {
                                             m_view->setFocus();
                                             photos.first()->startEditing();
                                         }
                                     });
                pencil->setObjectName("lapizFoto");
                pencil->setIconSize(Widgets::px(18, 18));
            }
            if (cropping) {
                auto zoom = new QSlider(Qt::Horizontal, m_selectionGroup);
                zoom->setRange(100, 600);
                zoom->setValue(qRound(photo->cropZoom() * 100));
                zoom->setFixedWidth(Widgets::px(110));
                zoom->setToolTip(tr("Acercar la foto dentro del marco"));
                zoom->setFocusPolicy(Qt::NoFocus);
                connect(zoom, &QSlider::valueChanged, this, [photo](int _value) { photo->setCropZoom(_value / 100.0); });
                connect(zoom, &QSlider::sliderReleased, this, [this] { commit(); });
                layout->addSpacing(6);
                layout->addWidget(zoom);
                layout->addSpacing(6);
                auto reset = textButton(tr("Restablecer"), tr("La foto entera, desde el centro"),
                                        Widgets::font(Theme::FontRole::Body2));
                connect(reset, &QToolButton::clicked, this, applied([photo] { photo->resetCrop(); }));
                auto done = textButton(tr("Listo"), tr("Terminar el recorte (Esc)"), Widgets::font(Theme::FontRole::Body2));
                connect(done, &QToolButton::clicked, this, [this, photo] { setCropping(photo, false); });
            }
        }
        if (!pages.isEmpty() && wanted("elegido/paginas")) {
            section();
            CorkNote* page = pages.first();
            if (pages.size() == 1) {
                const int count = m_documents->pageCount(page->item().file);
                QString title = m_documents->title(page->item().file);
                auto name = new QLabel(QFontMetrics(Widgets::font(Theme::FontRole::Body2)).elidedText(title, Qt::ElideRight, Widgets::px(180)),
                                       m_selectionGroup);
                name->setToolTip(title);
                name->setContentsMargins(Widgets::px(8), 0, 0, 0); // que no toque la orilla redonda
                layout->addWidget(name);
                layout->addSpacing(6);
                // Flechas grandes (el autor, 21-dic: «están muy chiquitas»).
                auto previous = button(glyph(Glyph::Previous, Theme::color().onBackground, 22), tr("Página anterior"),
                                       false, [] {}, false);
                previous->setIconSize(Widgets::px(22, 22));
                previous->setFixedWidth(Widgets::px(34));
                disconnect(previous, &QToolButton::clicked, nullptr, nullptr);
                previous->setEnabled(page->documentPage() > 0);
                connect(previous, &QToolButton::clicked, this,
                        applied([page] { page->setDocumentPage(page->documentPage() - 1); }));
                auto where = new QLabel(QStringLiteral("%1 / %2").arg(page->documentPage() + 1).arg(qMax(1, count)),
                                        m_selectionGroup);
                layout->addWidget(where);
                auto next = button(glyph(Glyph::Next, Theme::color().onBackground, 22), tr("Página siguiente"), false,
                                   [] {}, false);
                next->setIconSize(Widgets::px(22, 22));
                next->setFixedWidth(Widgets::px(34));
                disconnect(next, &QToolButton::clicked, nullptr, nullptr);
                next->setEnabled(page->documentPage() + 1 < count);
                connect(next, &QToolButton::clicked, this,
                        applied([page] { page->setDocumentPage(page->documentPage() + 1); }));
                layout->addSpacing(6);
                auto edit = button(glyph(Glyph::Edit, muted), tr("Editar el documento (doble clic)"), false,
                                   [] {}, false);
                if (page->isPdf()) {
                    edit->setObjectName("lapizHoja");
                    edit->hide(); // no se edita: el doble clic lo abre
                }
                edit->setIconSize(Widgets::px(18, 18));
                disconnect(edit, &QToolButton::clicked, nullptr, nullptr);
                connect(edit, &QToolButton::clicked, this, [this, page] {
                    QTimer::singleShot(0, this, [this, page] { editDocument(page); });
                });
            }
        }
        if (!threads.isEmpty() && wanted("elegido/color")) {
            section();
            colorChooser(tr("Color del hilo"), CorkBoard::threadColors(), threads.first()->color(),
                         [threads](const QColor& _color) {
                             for (auto thread : threads) {
                                 thread->setColor(_color);
                             }
                             QSettings().setValue(kThreadColorKey, _color.name());
                         });
        }
        // El tamaño del papel: los de verdad, y más grande o más chico.
        bool sameKind = !notes.isEmpty();
        for (auto note : notes) {
            sameKind = sameKind && note->kind() == notes.first()->kind();
        }
        if (sameKind && m_cropping == nullptr && wanted("elegido/tamano")) {
            layout = extrasLayout;
            section();
            auto size = textButton(centimetersText(notes.first()->size()), tr("Tamaño del papel"),
                                   Widgets::font(Theme::FontRole::Body2));
            size->setMenu(sizeMenu(notes, size));
            layout = mainLayout;
        }
    }
    // Lo plegable va en su lugar; si no cabe, se cambia más abajo por el botón «más».
    QToolButton* more = nullptr;
    if (extrasLayout->count() > 0) {
        mainLayout->addWidget(extras);
        more = new QToolButton(m_selectionGroup);
        more->setObjectName("botonMas");
        more->setIcon(glyph(Glyph::More, muted));
        more->setIconSize(Widgets::px(18, 18));
        more->setToolTip(tr("Letra y tamaño"));
        more->setCheckable(true);
        more->setCursor(Qt::PointingHandCursor);
        more->setFocusPolicy(Qt::NoFocus);
        more->hide();
        mainLayout->addWidget(more);
    } else {
        delete extras;
        extras = nullptr;
    }
    for (auto label : m_selectionGroup->findChildren<QLabel*>()) {
        label->setFont(Widgets::font(Theme::FontRole::Body2));
    }
    const bool wasCreating = m_createGroup->isVisible();
    m_createGroup->setVisible(!any);
    m_selectionGroup->setVisible(any);
    // El ancho se vuelve a medir de cero. Los botones nuevos se muestran ya: puestos en una barra
    // visible, Qt los mostraría hasta la próxima vuelta y la medida no los contaría (la barra se
    // quedaba con el ancho de lo elegido antes).
    for (auto child : m_selectionGroup->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        if (!child->testAttribute(Qt::WA_WState_ExplicitShowHide) || !child->isHidden()) {
            child->setVisible(true);
        }
    }
    const auto measure = [&] {
        mainLayout->invalidate();
        mainLayout->activate();
        m_toolbar->layout()->invalidate();
        m_toolbar->layout()->activate();
        m_toolbar->adjustSize();
    };
    // De inicio, la barra va en su forma más reducida: la letra y el tamaño quedan detrás de «⋯»
    // (el autor, 21-dic: «el widget por defecto de cada cosa debería ser su versión más reducida a
    // menos que se expanda»). Ampliada, va todo en la barra si cabe y, si no, en una segunda barra
    // debajo. Lo que se eligió se recuerda (`corcho/barra-ampliada`).
    m_moreBar->hide();
    if (extras) {
        more->show();
        more->setChecked(m_moreOpen);
        more->setToolTip(m_moreOpen ? tr("Menos opciones") : tr("Letra y tamaño"));
        connect(more, &QToolButton::toggled, this, [this](bool _open) {
            m_moreOpen = _open;
            QSettings().setValue(kToolbarExpandedKey, _open);
            refreshToolbar();
        });
        bool inline_ = false;
        if (m_moreOpen) {
            measure();
            inline_ = m_toolbar->width() <= PaneBar::roomOver(this);
        }
        if (!inline_) {
            mainLayout->removeWidget(extras);
            auto moreLayout = new QHBoxLayout(m_moreBar);
            const int edge = (Widgets::barHeight() - Widgets::px(34)) / 2;
            moreLayout->setContentsMargins(edge, edge, edge, edge);
            moreLayout->addWidget(extras);
            extras->show();
            m_moreBar->setVisible(m_moreOpen);
            // Más angosto todavía: la tipografía se muestra como «Aa» (el nombre, en el globo).
            m_moreBar->adjustSize();
            if (m_moreBar->sizeHint().width() > PaneBar::roomOver(this)) {
                for (auto family : extras->findChildren<QToolButton*>()) {
                    if (family->property("tipografia").toBool()) {
                        family->setText(QStringLiteral("Aa"));
                        m_moreBar->layout()->invalidate();
                    }
                }
            }
        }
    }
    measure();
    if (m_toolbarAnimation) {
        m_toolbarAnimation->stop();
    }
    placeToolbar();
    // La barra se transforma: cambia de ancho deslizándose y lo nuevo aparece con un fundido, en
    // vez de saltar. Solo si de verdad cambió.
    const QRect after = m_toolbar->geometry();
    if (before.isValid() && (before.width() != after.width() || wasCreating == any)) {
        auto grow = new SteadyAnimation(m_toolbar);
        grow->setDuration(Menus::kBarMs);
        grow->setStartValue(before);
        grow->setEndValue(after);
        grow->setEasingCurve(QEasingCurve::OutCubic);
        connect(grow, &QVariantAnimation::valueChanged, m_toolbar, [this](const QVariant& _v) { m_toolbar->setGeometry(_v.toRect()); });
        m_toolbar->setGeometry(before);
        m_toolbarAnimation = grow;
        grow->start(QAbstractAnimation::DeleteWhenStopped);
        Motion::fadeIn(any ? m_selectionGroup : m_createGroup, Menus::kBarMs);
    }
}

void CorkPage::applyTheme()
{
    const QColor ink = Glass::ink();
    styleToolbar();
    m_drawerButton->setSide(drawerButtonSide());
    m_drawerButton->setIcon(glyph(Glyph::Documents, ink, 24));
    m_drawerButton->setIconSize(Widgets::px(24, 24));
    m_drawer->applyTheme();
    m_emptyHint->setStyleSheet(QStringLiteral("QLabel { color: rgba(40, 28, 16, 150); background: rgba(255, 250, 240, 120);"
                                              " border-radius: %1px; padding: 16px 24px; }")
                                   .arg(Widgets::kPanelRadius));
    QFont hint = Theme::font(Theme::FontRole::Body1);
    m_emptyHint->setFont(hint);
    placeToolbar();
}

void CorkPage::placeToolbar()
{
    if (!m_toolbar) {
        return;
    }
    m_toolbar->adjustSize();
    // Con todos los iconos apagados no queda una cápsula vacía.
    bool some = !m_zoomButton->isHidden() || !m_saveMark->isHidden() || !m_selectionGroup->isHidden();
    for (const auto& entry : std::as_const(m_barIcons)) {
        some = some || (!m_createGroup->isHidden() && !entry.button->isHidden());
    }
    GlassSkin::of(m_toolbar)->setOpacity(some ? 1 : 0);
    // Siempre al centro de la ventana: abrir un menú a la izquierda o a la derecha no la mueve
    // (el autor, 21-dic). Ellos se abren debajo.
    const QRect free = freeArea();
    m_toolbar->move(PaneBar::leftFor(this, m_toolbar->width()), Menus::kBarTop);
    m_toolbar->raise();
    if (m_moreBar && m_moreBar->isVisible()) {
        m_moreBar->adjustSize();
        m_moreBar->move(PaneBar::leftFor(this, m_moreBar->width()), m_toolbar->geometry().bottom() + Menus::kBarGap);
        m_moreBar->raise();
    }
    if (m_drawer) {
        m_drawerButton->move(width() - kDrawerMargin - drawerButtonSide(), height() - kDrawerMargin - drawerButtonSide());
        if (m_drawer->isOpen() && !m_drawer->isMoving() && m_drawer->finalRect() != drawerRect()) {
            m_drawer->place(drawerRect());
        }
        m_drawer->raise();
        m_drawerButton->raise();
    }
    placeDocumentEditor();
    if (m_emptyHint) {
        m_emptyHint->adjustSize();
        m_emptyHint->move(free.center() - QPoint(m_emptyHint->width() / 2, m_emptyHint->height() / 2));
    }
}

void CorkPage::updateZoomLabel()
{
    if (m_zoomLabel) {
        m_zoomLabel->setText(QString("%1 %").arg(qRound(m_view->zoom() * 100)));
    }
}

void CorkPage::updateEmptyHint()
{
    bool empty = true;
    for (auto item : m_scene->items()) {
        empty = empty && item->type() != CorkNote::Type;
    }
    m_emptyHint->setVisible(empty && hasProject());
    placeToolbar();
}

void CorkPage::resizeEvent(QResizeEvent* _event)
{
    QWidget::resizeEvent(_event);
    placeToolbar();
    // Con otro ancho, la barra puede necesitar plegarse (o volver a abrirse completa).
    if (m_toolbarTimer && _event->size().width() != _event->oldSize().width()) {
        m_toolbarTimer->start();
    }
}

void CorkPage::showEvent(QShowEvent* _event)
{
    QWidget::showEvent(_event);
    placeToolbar();
    if (m_measuring) {
        return;
    }
    m_view->setFocus();
    // Los documentos pudieron cambiar en el editor: se rehacen solo las hojas de los que cambiaron. Marcarlas todas las volvía a
    // pintar cada vez que se mostraba el corcho (el autor, 23-dic: «otras ocasiones que no pude identificar»).
    refreshSheets();
    if (drawerOpen()) {
        m_drawer->reload();
    } else if (QSettings().value(kDrawerOpenKey, false).toBool() && hasProject()) {
        // El cajón como se dejó.
        QTimer::singleShot(0, this, [this] { setDrawerOpen(true); });
    }
}

void CorkPage::hideEvent(QHideEvent* _event)
{
    if (m_measuring) {
        QWidget::hideEvent(_event);
        return;
    }
    m_away.start();
    m_pickTimer->stop();
    delete m_inHand; // escondido, nadie lo soltaría
    closeDocument();
    if (m_cropping) {
        setCropping(m_cropping, false);
    }
    finishEditing();
    saveNow();
    saveViewState();
    QWidget::hideEvent(_event);
}

// --- Proyecto ---

void CorkPage::takeSize()
{
    if (!parentWidget() || !parentWidget()->isVisible() || !isHidden()) {
        return;
    }
    // Qt no acomoda lo que está escondido: se muestra y se esconde sin llegar a pintarse, y sin tocar
    // el foco (quien escribe sigue escribiendo).
    m_measuring = true;
    show();
    setGeometry(parentWidget()->rect());
    layout()->activate();
    hide();
    m_measuring = false;
}

void CorkPage::warmUp(const ProjectFolder& _project)
{
    // Con el proyecto recién abierto y nadie esperando: el corcho se arma y sus fotos se leen al tamaño en que
    // se van a ver, para que baje ya completo (el autor, 22-dic: «tardan mucho en aparecer»).
    // Primero, en otro hilo, las texturas (la foto 4K, los papeles, la cinta, la tinta): hacerlas aquí detenía
    // la ventana 100 ms justo cuando se empieza a escribir.
    if (!m_texturesReady) {
        warmTextures(_project.path());
        return;
    }
    if (hasProject() || !QFileInfo::exists(_project.documentPath(CorkBoard::kFile))) {
        return;
    }
    if (!setProject(_project)) {
        return; // si no se puede leer, se avisa al abrirlo
    }
    m_warming = true;
    QTimer::singleShot(0, this, [this] { // ya con su zoom
        prepareVisible();
        for (const auto& item : m_committed.items) { // y todos los tamaños, para la próxima vez
            if (item.kind == CorkBoard::Kind::Photo && !item.file.isEmpty()) {
                const QString path = photoPath(item.file);
                CorkPhotos::keepAllSizes(path, CorkPhotos::place(path));
            }
        }
    });
}

void CorkPage::warmTextures(const QString& _projectPath)
{
    if (m_texturesReady || m_warmingTextures) {
        return;
    }
    m_warmingTextures = true;
    Turns::line(Turns::Turn::Soon).start([self = QPointer<CorkPage>(this), _projectPath] {
        CorkTexture::instance().loadAhead();
        CorkPaper::warmUp();
        InkWear::warmUp();
        Textures::count("corcho-cinta-");
        Credential::Data blank; // el papel y el plastificado, iguales en todas
        blank.name = QStringLiteral("A");
        Credential::render(blank, CorkNote::kPageLeast, {});
        Credential::render(blank, qRound(FichaPage::kCredentialWidth * qApp->devicePixelRatio()), {}); // la de Memoria
        Turns::toScreen([self, _projectPath] {
            if (self) {
                self->m_texturesReady = true;
                self->m_warmingTextures = false;
                emit self->texturesReady(_projectPath);
            }
        });
    });
}

void CorkPage::readAhead(const ProjectFolder& _project)
{
    const QString path = _project.path(), board = _project.documentPath(CorkBoard::kFile);
    if (!QFileInfo::exists(board)) {
        return;
    }
    const QByteArray key = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Md5).toHex();
    const QVariantList view = QSettings().value(kViewKey + QString::fromLatin1(key)).toList();
    const qreal device = (view.size() == 3 ? view.at(2).toReal() : 0) * devicePixelRatioF();
    Turns::line(Turns::Turn::Seen).start([path, board, device] {
        QFile file(board);
        CorkBoard all;
        if (!file.open(QIODevice::ReadOnly) || !CorkBoard::fromJson(file.readAll(), &all)) {
            return; // al abrir el corcho se dice
        }
        QStringList sketches;
        for (const auto& item : std::as_const(all.items)) {
            sketches.append(sketchKeyFor(path, item.id));
        }
        Sketches::load(sketches);
        if (device <= 0) {
            return; // nunca se ha abierto: no se sabe a qué tamaño
        }
        static std::atomic<qint64> taken; // no más de lo que cabe en la memoria de `Sketches`
        taken = 0;
        for (const auto& item : std::as_const(all.items)) {
            const int step = CorkNote::pageStep(int(std::ceil(item.rect.width() * device)));
            if (item.kind == CorkBoard::Kind::Page || item.kind == CorkBoard::Kind::Credential) {
                Turns::line(Turns::Turn::Soon).start([path, item, step] {
                    if (taken < Memory::share(80)) {
                        taken += item.kind == CorkBoard::Kind::Page
                            ? Sketches::loadWhole(pageKey(path, item.file, item.page, step))
                            : Credential::loadKept(ProjectFolder(path), item.file, item.layout, step);
                    }
                });
            }
        }
    });
    warmTextures(path);
}

void CorkPage::prepareVisible()
{
    const qreal device = m_view->zoom() * devicePixelRatioF();
    const QRectF seen = m_view->mapToScene(m_view->viewport()->rect()).boundingRect();
    for (auto item : m_scene->items(seen)) {
        auto note = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr;
        if (!note) {
            continue;
        }
        const auto kind = note->item().kind;
        if (kind == CorkBoard::Kind::Photo && !note->noPhotoYet() && note->photoWidth() == 0) {
            requestPhoto(note, int(std::ceil(note->photoRect().width() / qMax(0.05, note->effectiveCrop().width()) * device)));
        } else {
            if (kind == CorkBoard::Kind::Page || kind == CorkBoard::Kind::Credential) {
                note->askFor(renderScale(device)); // antes de pintar el papel: así sale ya con su página
            }
            note->prepare(renderScale(device));
        }
    }
}

void CorkPage::arriveComplete()
{
    const bool warmed = std::exchange(m_warming, false);
    if (!hasProject() || !isHidden()) {
        return;
    }
    if (!warmed) {
        takeSize();
    }
    prepareVisible();
    if (!m_photoRequests.isEmpty()) {
        m_photoTimer->stop();
        loadPhotos();
    }
    // Lo que está en la caché sale en milisegundos. Lo que nunca se ha visto se hace aquí mismo, hasta donde alcance: mientras baja,
    // el corcho es una foto, y lo que le falte ahora se ve vacío todo el camino. A la foto de una credencial nueva no se le espera (puede
    // estar en iCloud): baja con sus datos y se funde encima.
    constexpr int kMost = 180;
    QElapsedTimer clock;
    clock.start();
    m_arriving = true;
    while (!m_pageRequests.isEmpty() && clock.elapsed() < kMost) {
        m_pageTimer->stop();
        renderDocumentPages();
        m_looks.waitForDone(std::max(0, kMost - int(clock.elapsed())));
        Turns::deliver();
        renderDocumentPages();
        PdfPages::waitForDone(std::max(0, kMost - int(clock.elapsed())));
        Turns::deliver(); // `pdfArrived` la pide otra vez, ya lista
    }
    m_arriving = false;
    // Si hay que leer fotos originales, no se les espera más que esto.
    m_reading.waitForDone(std::max(0, 120 - int(clock.elapsed())));
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
    // Y los papeles, en todos los núcleos: baja nítido, o borroso si a algo todavía le falta su página.
    prepareVisible();
    m_renderTimer->stop();
    for (auto note : std::exchange(m_renderQueue, {})) {
        m_queued.remove(note);
        note->renderWanted();
    }
    m_painting.waitForDone(150);
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
    m_wholeFrame = true;
    QTimer::singleShot(0, this, [this] { m_wholeFrame = false; });
}

bool CorkPage::setProject(const ProjectFolder& _project, QString* _error)
{
    if (hasProject() && m_project.path() == _project.path()) {
        return true;
    }
    closeProject();
    takeSize();
    CorkBoard board;
    CorkFile file;
    if (!file.open(_project, &board, _error)) {
        return false;
    }
    m_project = _project;
    m_documents->setProject(_project);
    m_marks = Marks::of(_project.path());
    connect(m_marks, &Marks::changed, this, &CorkPage::marksChanged);
    m_file = file;
    m_saved = board;
    m_committed = board;
    m_undo.clear();
    m_undoItems = 0;
    m_redo.clear();
    // Otro proyecto: nada se reutiliza (una copia del proyecto tendría los mismos ids).
    m_rebuilding = true;
    clearMap();
    m_photoRequests.clear();
    m_photoWanted.clear();
    m_scene->clear();
    m_rebuilding = false;
    rebuild(board);
    const QString path = m_file.path();
    QDir(_project.path()).mkpath(".aula");
    m_watcher->addPath(QFileInfo(path).absolutePath());
    if (QFileInfo::exists(path)) {
        m_watcher->addPath(path);
    }
    restoreViewState();
    updateEmptyHint();
    if (drawerOpen()) {
        m_drawer->reload();
    } else {
        prepareDrawer(); // componer el documento aquí detenía la ventana
    }
    m_videoJobs.clear();
    fetchVideos(); // los que se pegaron sin internet
    return true;
}

void CorkPage::closeProject()
{
    if (!hasProject()) {
        return;
    }
    delete m_inHand;
    closeDocument();
    closeDeck();
    finishEditing();
    if (m_cropping) {
        setCropping(m_cropping, false);
    }
    saveNow();
    saveViewState();
    if (!m_watcher->files().isEmpty()) {
        m_watcher->removePaths(m_watcher->files());
    }
    if (!m_watcher->directories().isEmpty()) {
        m_watcher->removePaths(m_watcher->directories());
    }
    m_saveTimer->stop();
    cancelScheduledEdit();
    rebuild({});
    m_file.close();
    m_documents->clear();
    if (m_marks) {
        m_marks->disconnect(this);
    }
    m_marks = nullptr;
    m_sheetStamps.clear();
    m_unknown.clear();
    m_project = ProjectFolder();
    m_drawer->reload();
    m_saved = {};
    m_committed = {};
    m_undo.clear();
    m_undoItems = 0;
    m_redo.clear();
    updateEmptyHint();
}

bool CorkPage::hasProject() const
{
    return m_file.isOpen();
}

CorkView* CorkPage::view() const
{
    return m_view;
}

qreal CorkPage::zoom() const
{
    return m_view->zoom();
}

CorkBoard CorkPage::board() const
{
    CorkBoard board;
    QList<CorkNote*> notes;
    QList<CorkThread*> threads;
    for (auto item : m_scene->items(Qt::AscendingOrder)) {
        if (item->type() == CorkNote::Type) {
            notes.append(static_cast<CorkNote*>(item));
        } else if (item->type() == CorkThread::Type) {
            auto thread = static_cast<CorkThread*>(item);
            if (thread->to()) {
                threads.append(thread);
            }
        }
    }
    std::stable_sort(notes.begin(), notes.end(),
                     [](CorkNote* _a, CorkNote* _b) { return _a->zValue() < _b->zValue(); });
    for (auto note : notes) {
        board.items.append(note->current());
    }
    // Los hilos, en el orden en que se crearon (se guarda en su zValue).
    std::stable_sort(threads.begin(), threads.end(),
                     [](CorkThread* _a, CorkThread* _b) { return _a->zValue() < _b->zValue(); });
    for (auto thread : threads) {
        board.threads.append(thread->current());
    }
    return board;
}

void CorkPage::rebuild(const CorkBoard& _board)
{
    // Solo cambia lo que cambió (21-dic): antes se borraba y rehacía todo el corcho en cada ⌘Z,
    // y con cientos de fotos cada deshacer volvía a cargar todas (parpadeaban) y tardaba.
    m_rebuilding = true;
    QSet<QString> selected;
    for (auto note : selectedNotes()) {
        selected.insert(note->id());
    }
    cancelScheduledEdit();
    m_dragThread = nullptr;
    m_threadFrom = nullptr;
    m_connectFrom = nullptr;
    m_copies.clear();
    QHash<QString, CorkNote*> existing;
    QList<QGraphicsItem*> threads;
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type) {
            existing.insert(static_cast<CorkNote*>(item)->id(), static_cast<CorkNote*>(item));
        } else if (item->type() == CorkThread::Type) {
            threads.append(item);
        }
    }
    // Los hilos se rehacen (son baratos); van primero, porque apuntan a los papeles.
    for (auto thread : threads) {
        mapChanged(thread->sceneBoundingRect());
        m_scene->removeItem(thread);
        delete thread;
    }
    m_z = 0;
    QHash<QString, CorkNote*> byId;
    for (const auto& item : _board.items) {
        CorkNote* note = existing.take(item.id);
        if (note) {
            const CorkBoard::Item now = note->current();
            if (!(now == item)) {
                CorkBoard::Item moved = now;
                moved.rect.moveTopLeft(item.rect.topLeft());
                if (moved == item) {
                    note->setPos(item.rect.topLeft()); // solo se movió: conserva sus imágenes
                } else {
                    m_scene->removeItem(note);
                    delete note;
                    note = nullptr;
                }
            }
        }
        if (!note) {
            note = new CorkNote(this, item);
            m_scene->addItem(note);
            mapChanged(note->sceneBoundingRect());
        }
        note->setZValue(++m_z);
        note->setSelected(selected.contains(item.id));
        note->setThreaded(false);
        byId.insert(item.id, note);
    }
    for (auto gone : std::as_const(existing)) {
        m_scene->removeItem(gone);
        delete gone;
    }
    qreal threadZ = kThreadZ;
    for (const auto& thread : _board.threads) {
        auto from = byId.value(thread.from);
        auto to = byId.value(thread.to);
        if (!from || !to) {
            continue;
        }
        auto item = new CorkThread(this, from, to, thread.color);
        item->setZValue(++threadZ);
        m_scene->addItem(item);
        from->setThreaded(true);
        to->setThreaded(true);
    }
    m_rebuilding = false;
    numberDecks();
    refreshDeck();
    updateEmptyHint();
    refreshMarker();
}

void CorkPage::commit()
{
    if (!hasProject() || m_rebuilding) {
        return;
    }
    numberDecks();
    refreshDeck();
    const CorkBoard now = board();
    if (now == m_committed) {
        return;
    }
    m_undo.append(m_committed);
    // Miles de pasos en un corcho normal; en uno enorme, menos: cada uno es el tablero entero.
    m_undoItems += m_committed.items.size();
    while (m_undo.size() > 200 && (m_undo.size() > 3000 || m_undoItems > 300000)) {
        m_undoItems -= m_undo.first().items.size();
        m_undo.removeFirst();
    }
    m_redo.clear();
    m_committed = now;
    updateEmptyHint();
    refreshMarker();
    scheduleSave();
}

void CorkPage::scheduleSave()
{
    m_saveTimer->start();
    showSaved(false);
}

void CorkPage::showSaved(bool _saved, const QString& _why)
{
    if (!m_saveMark) {
        return;
    }
    if (m_savedShown == int(_saved) && _why.isEmpty()) {
        return;
    }
    m_savedShown = int(_saved);
    m_saveMark->setPixmap(PaneBar::saveMark(_saved, m_saveMark->size(), devicePixelRatioF()));
    m_saveMark->setToolTip(!_why.isEmpty() ? _why : _saved ? tr("El corcho está guardado") : tr("Sin guardar todavía"));
}

bool CorkPage::saveNow()
{
    m_saveTimer->stop();
    if (!hasProject()) {
        return true;
    }
    QString error;
    CorkBoard theirs;
    const CorkBoard now = board();
    switch (m_file.save(now, &error, &theirs)) {
    case CorkFile::Saved::Nothing:
        showSaved(true);
        return true;
    case CorkFile::Saved::Written:
        showSaved(true);
        if (!error.isEmpty()) {
            emit statusMessage(error); // se guardó, y lo que había estaba dañado: dice dónde quedó
        }
        m_saved = now;
        if (!m_watcher->files().contains(m_file.path())) {
            m_watcher->addPath(m_file.path());
        }
        return true;
    case CorkFile::Saved::Aside:
        emit statusMessage(tr("Otro programa cambió el corcho: se muestra el suyo y lo de aquí "
                              "quedó en «%1».")
                               .arg(QFileInfo(m_file.asidePath()).fileName()));
        takeTheirs(theirs);
        showSaved(true);
        return true;
    case CorkFile::Saved::Failed:
        showSaved(false, tr("No se pudo guardar: %1").arg(error));
        emit errorOccurred(tr("No se pudo guardar el corcho"), error);
        scheduleSave();
        return false;
    }
    return true;
}

void CorkPage::checkDisk()
{
    if (!hasProject()) {
        return;
    }
    if (!isHidden()) {
        refreshSheets(); // escondido, al volver a mostrarse
    }
    const QString path = m_file.path();
    if (QFileInfo::exists(path) && !m_watcher->files().contains(path)) {
        m_watcher->addPath(path);
    }
    CorkBoard theirs;
    if (!m_file.changedOnDisk(&theirs)) {
        return;
    }
    if (board() == m_saved && !editingText()) {
        // Sin cambios aquí: se toma lo de fuera (y se puede deshacer).
        m_file.accept();
        takeTheirs(theirs);
    }
    // Con cambios aquí, el próximo guardado lo nota y aparta una copia.
}

void CorkPage::takeTheirs(const CorkBoard& _theirs)
{
    finishEditing();
    m_undo.append(board());
    m_undoItems += m_undo.last().items.size();
    m_redo.clear();
    m_saved = _theirs;
    m_committed = _theirs;
    rebuild(_theirs);
}

// --- Edición ---

void CorkPage::undo()
{
    // Escribiendo, primero lo escrito aquí; agotado, los pasos del corcho (así una ficha que se desbordó
    // a la siguiente regresa entera).
    CorkNote* writing = writingNote();
    if (writing && writing->text()->document()->isUndoAvailable()) {
        writing->text()->document()->undo();
        return;
    }
    commit();
    if (m_undo.isEmpty()) {
        return;
    }
    finishEditing();
    if (!m_undo.last().marks.isEmpty()) {
        const Step step = m_undo.takeLast();
        m_redo.append(step);
        if (!Marks::of(m_project.path())->apply(step.marks, true)) {
            undo(); // ya se había deshecho desde la otra vista: el paso anterior
        }
        return;
    }
    m_redo.append(m_committed);
    m_committed = m_undo.takeLast();
    m_undoItems -= m_committed.items.size();
    rebuild(m_committed);
    scheduleSave();
}

void CorkPage::redo()
{
    CorkNote* writing = writingNote();
    if (writing && writing->text()->document()->isRedoAvailable()) {
        writing->text()->document()->redo();
        return;
    }
    if (m_redo.isEmpty()) {
        return;
    }
    if (writing && !(board() == m_committed)) {
        return; // se escribió algo después de deshacer: rehacer lo borraría
    }
    finishEditing();
    if (!m_redo.last().marks.isEmpty()) {
        const Step step = m_redo.takeLast();
        m_undo.append(step);
        if (!Marks::of(m_project.path())->apply(step.marks, false)) {
            redo();
        }
        return;
    }
    m_undo.append(m_committed);
    m_undoItems += m_committed.items.size();
    m_committed = m_redo.takeLast();
    rebuild(m_committed);
    scheduleSave();
}

bool CorkPage::editingText() const
{
    if (m_deckOpen && m_deck->editingNote()) {
        return true;
    }
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type && static_cast<CorkNote*>(item)->editing()) {
            return true;
        }
    }
    return false;
}

void CorkPage::cut()
{
    if (auto note = writingNote()) {
        {
            auto cursor = note->text()->textCursor();
            if (cursor.hasSelection()) {
                QApplication::clipboard()->setText(cursor.selectedText().replace(QChar::ParagraphSeparator, '\n'));
                cursor.removeSelectedText();
            }
            return;
        }
    }
}

void CorkPage::copy()
{
    if (auto note = writingNote()) {
        {
            const auto cursor = note->text()->textCursor();
            if (cursor.hasSelection()) {
                QApplication::clipboard()->setText(cursor.selectedText().replace(QChar::ParagraphSeparator, '\n'));
            }
            return;
        }
    }
    // Sin escribir: el texto de lo elegido.
    QStringList texts;
    for (auto note : selectedNotes()) {
        if (!note->videoLink().isEmpty()) {
            texts.append(note->videoLink()); // de un video, su link: pegado aquí vuelve a ser el video
        } else if (!note->current().text.isEmpty()) {
            texts.append(note->current().text);
        }
    }
    if (!texts.isEmpty()) {
        QApplication::clipboard()->setText(texts.join("\n\n"));
    }
}

void CorkPage::paste()
{
    if (auto note = writingNote()) {
        {
            // Solo lo que cabe en el papel (⌘V del menú llega aquí, no a la tecla); en una ficha, lo demás
            // sigue en las de la derecha.
            const QString text = QApplication::clipboard()->text();
            if (const QStringList videos = VideoLinks::in(text);
                videos.size() == 1 && note->kind() == CorkBoard::Kind::Photo && note->text()->document()->isEmpty()) {
                // Debajo de una foto, en blanco: la foto se queda y lo escrito es el nombre del video.
                note->setVideoLink(videos.first());
                note->setText(VideoLinks::placeholder(videos.first()));
                note->fitVideoName();
                finishEditing();
                commit();
                m_videoJobs.remove(videos.first());
                fetchVideos();
                return;
            }
            const auto edit = [text](QTextCursor& _cursor) { _cursor.insertText(text, _cursor.charFormat()); };
            if (note->kind() == CorkBoard::Kind::Card && !note->fitsAfter(edit)) {
                overflow(note, edit);
                return;
            }
            const QString fitting = note->fittingPrefix(text);
            auto cursor = note->text()->textCursor();
            cursor.insertText(fitting);
            note->text()->setTextCursor(cursor);
            if (fitting.size() < text.size()) {
                textIsFull(note);
            }
            return;
        }
    }
    const QMimeData* data = QApplication::clipboard()->mimeData();
    if (!data) {
        return;
    }
    QStringList images, pdfs;
    for (const QUrl& url : data->urls()) {
        if (url.isLocalFile() && isImageFile(url.toLocalFile())) {
            images.append(url.toLocalFile());
        } else if (url.isLocalFile() && ProjectFolder::isPdf(url.toLocalFile())) {
            pdfs.append(url.toLocalFile());
        }
    }
    if (!pdfs.isEmpty()) {
        pinPdfsSoon(pdfs, QPointF(qQNaN(), qQNaN()));
    }
    if (!images.isEmpty()) {
        addPhotos(images);
    } else if (const QStringList videos = videosIn(data); !videos.isEmpty()) {
        addVideos(videos);
    } else if (!pdfs.isEmpty()) {
        return;
    } else if (data->hasImage()) {
        QString error;
        const QString file = m_file.addPhoto(qvariant_cast<QImage>(data->imageData()), &error);
        if (file.isEmpty()) {
            emit errorOccurred(tr("No se pudo pegar la imagen"), error);
            return;
        }
        addPhotos({ photoPath(file) });
    } else if (data->hasText()) {
        addText(data->text());
    }
}

void CorkPage::selectAll()
{
    if (auto note = writingNote()) {
        {
            auto cursor = note->text()->textCursor();
            cursor.select(QTextCursor::Document);
            note->text()->setTextCursor(cursor);
            return;
        }
    }
    // Con un solo aviso: uno por papel recorría el corcho entero cada vez.
    {
        const QSignalBlocker quiet(m_scene);
        for (auto item : m_scene->items()) {
            if (item->type() == CorkNote::Type) {
                item->setSelected(true);
            }
        }
    }
    emit m_scene->selectionChanged();
}

// --- Zoom ---

void CorkPage::zoomIn()
{
    m_view->setZoomCentered(m_view->zoom() * 1.25);
}

void CorkPage::zoomOut()
{
    m_view->setZoomCentered(m_view->zoom() / 1.25);
}

void CorkPage::zoomActualSize()
{
    m_view->setZoomCentered(1.0);
}

void CorkPage::zoomToFit()
{
    QRectF bounds;
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type) {
            bounds |= item->sceneBoundingRect();
        }
    }
    if (bounds.isEmpty()) {
        m_view->setView(QPointF(0, 0), 1.0);
        return;
    }
    bounds.adjust(-60, -90, 60, 60);
    const QSize area = m_view->viewport()->size();
    const qreal zoom = std::min({ area.width() / bounds.width(), area.height() / bounds.height(), 1.0 });
    m_view->setView(bounds.center(), zoom);
}

void CorkPage::goHome()
{
    QRectF bounds;
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type) {
            bounds |= item->sceneBoundingRect();
        }
    }
    QPointF center(0, 0);
    qreal zoom = 1.0;
    if (!bounds.isEmpty()) {
        bounds.adjust(-60, -90, 60, 60);
        // Que quepa en lo que se ve libre (entre el panel y el cajón) y quede centrado ahí.
        const QRect free = freeArea();
        zoom = std::min({ free.width() / bounds.width(), free.height() / bounds.height(), 1.0 });
        const QPointF viewCenter = QRectF(m_view->viewport()->rect()).center();
        const QPointF freeCenter = QRectF(free).center() - QPointF(m_view->viewport()->mapTo(this, QPoint()));
        center = bounds.center() + (viewCenter - freeCenter) / zoom;
    }
    m_view->travelTo(center, zoom);
}

void CorkPage::saveViewState()
{
    if (!hasProject()) {
        return;
    }
    const QByteArray key = QCryptographicHash::hash(m_project.path().toUtf8(), QCryptographicHash::Md5).toHex();
    const QPointF center = m_view->center();
    QSettings().setValue(kViewKey + QString::fromLatin1(key),
                         QVariantList{ center.x(), center.y(), m_view->zoom() });
}

void CorkPage::restoreViewState()
{
    const QByteArray key = QCryptographicHash::hash(m_project.path().toUtf8(), QCryptographicHash::Md5).toHex();
    const QVariantList view = QSettings().value(kViewKey + QString::fromLatin1(key)).toList();
    if (view.size() == 3) {
        m_view->setView(QPointF(view.at(0).toReal(), view.at(1).toReal()), view.at(2).toReal());
    } else {
        // La primera vez: el centro del corcho, o lo que ya haya clavado (cuando ya se sepa el
        // tamaño de la vista; si antes se movió el zoom, se respeta).
        const int generation = m_view->generation();
        QTimer::singleShot(0, this, [this, generation] {
            if (m_view->generation() != generation) {
                return;
            }
            bool any = false;
            for (auto item : m_scene->items()) {
                any = any || item->type() == CorkNote::Type;
            }
            if (any) {
                zoomToFit();
            } else {
                m_view->setView(QPointF(0, 0), 1.0);
            }
        });
    }
}

// --- Elementos ---

qreal CorkPage::nextZ()
{
    return ++m_z;
}

QPointF CorkPage::newItemPosition(const QSizeF& _size)
{
    // Al centro de lo que se ve, en cascada para no taparse uno a otro.
    const QPointF center = m_view->center();
    const qreal offset = (m_cascade++ % 6) * 26;
    return center - QPointF(_size.width() / 2, _size.height() / 2) + QPointF(offset, offset);
}

CorkNote* CorkPage::addNote(CorkBoard::Kind _kind, const QColor& _color, CorkBoard::Ruling _ruling,
                            const QPointF& _at, bool _edit)
{
    if (!hasProject()) {
        return nullptr;
    }
    finishEditing();
    CorkBoard::Item item = freshItem(_kind, _color, _ruling);
    item.id = CorkBoard::newId();
    const QSizeF size = item.rect.size();
    item.rect.moveTopLeft(std::isnan(_at.x()) ? newItemPosition(size) : _at);
    auto note = new CorkNote(this, item);
    note->setZValue(nextZ());
    m_scene->addItem(note);
    m_scene->clearSelection();
    note->setSelected(true);
    commit();
    if (_edit) {
        m_view->setFocus();
        note->startEditing();
    }
    return note;
}

CorkBoard::Item CorkPage::freshItem(CorkBoard::Kind _kind, const QColor& _color, CorkBoard::Ruling _ruling)
{
    CorkBoard::Item item;
    item.kind = _kind;
    item.ruling = _ruling;
    QColor color = _color;
    if (!color.isValid() && _kind == CorkBoard::Kind::PostIt) {
        color = QColor(QSettings().value(kPostItColorKey).toString());
        if (!color.isValid()) {
            color = CorkBoard::postItColors().first().first;
        }
    } else if (!color.isValid()) {
        color = CorkBoard::cardColors().first().first;
    }
    item.color = _kind == CorkBoard::Kind::Pin ? QColor() : color;
    item.pin = newPinColor();
    item.pinStyle = newPinStyle();
    if (_kind == CorkBoard::Kind::Pin && item.pinStyle == CorkBoard::PinStyle::Tape) {
        item.pinStyle = CorkBoard::PinStyle::Ball;
    }
    item.rect = QRectF(QPointF(), CorkBoard::defaultSize(_kind));
    return item;
}

void CorkPage::pickFromBar()
{
    m_pickTimer->stop();
    const QPointer<QToolButton> button = std::exchange(m_pressedButton, nullptr);
    if (!button || !hasProject() || m_inHand) {
        return;
    }
    finishEditing();
    button->setDown(false); // ya no es un clic
    // Y que el botón lo sepa: si no, al regresar a él y soltar (tras Esc) volvía a contar como clic.
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(-1, -1), button->mapToGlobal(QPointF(-1, -1)), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(button, &release);
    const BarPaper what = m_barPapers.value(button);
    const qreal zoom = m_view->zoom(), device = devicePixelRatioF();
    CorkBoard::Item item = freshItem(what.kind, {}, what.ruling);
    item.id = CorkBoard::newId();
    CorkNote paper(this, item);
    const qreal scale = zoom * device;
    auto look = paper.lookAt(scale);
    look.lifted = true;
    // Se toma por donde va su chincheta; así, donde se suelta queda clavado.
    const QPointF grip = paper.pinLocal();
    const QRectF area = NoteLook::areaOf(paper.size());
    const QImage image = look.drawn(scale);
    m_inHand = new CarriedPaper(this, QPixmap::fromImage(image), QSizeF(image.size()) / device, (grip - area.topLeft()) * zoom,
                                QRectF(QPointF(button->mapTo(this, QPoint())), QSizeF(button->size())), mapFromGlobal(m_pressedAt));
    m_inHand->accepts = [this](const QPointF& _mouse) {
        // Solo en el corcho: ni sobre la barra ni sobre otro menú, que son para arrepentirse.
        QWidget* under = window()->childAt(mapTo(window(), _mouse.toPoint()));
        return under && (under == m_view || m_view->isAncestorOf(under));
    };
    m_inHand->dropped = [this, what, grip](const QPointF& _mouse) { dropFromBar(what, _mouse, grip); };
}

void CorkPage::dropFromBar(const BarPaper& _paper, const QPointF& _mouse, const QPointF& _grip)
{
    const QPointF at = m_view->mapToScene(m_view->viewport()->mapFrom(this, _mouse.toPoint()));
    if (_paper.kind == CorkBoard::Kind::Photo) {
        // Primero se posa el marco vacío; luego se elige la foto, que queda en ese lugar.
        m_inHand->landed = [this, at] { QTimer::singleShot(0, this, [this, at] { choosePhotos(at); }); };
        return;
    }
    auto note = addNote(_paper.kind, {}, _paper.ruling, at - _grip, _paper.kind != CorkBoard::Kind::Pin);
    if (!note) {
        return;
    }
    // Ya está clavado (y se puede escribir en él); se ve en cuanto el de la mano se posa encima.
    note->setOpacity(0);
    const auto show = [page = QPointer<CorkPage>(this), id = note->id()] {
        if (auto found = page ? page->note(id) : nullptr) {
            found->setOpacity(1);
        }
    };
    m_inHand->landed = show;
    connect(m_inHand, &QObject::destroyed, this, show); // pase lo que pase, nunca se queda escondido
}

void CorkPage::choosePhotos(const QPointF& _at)
{
    if (!hasProject()) {
        return;
    }
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Clavar fotos en el corcho"), QSettings().value(kPhotoFolderKey, QDir::homePath()).toString(),
        tr("Imágenes (*.jpg *.jpeg *.png *.heic *.tif *.tiff *.gif *.webp *.bmp)"));
    if (!files.isEmpty()) {
        QSettings().setValue(kPhotoFolderKey, QFileInfo(files.first()).absolutePath());
        addPhotos(files, _at);
    }
}

QString CorkPage::photoPath(const QString& _relative) const
{
    return m_file.absolute(_relative);
}

void CorkPage::addPhotos(const QStringList& _files, const QPointF& _at)
{
    if (!hasProject()) {
        return;
    }
    finishEditing();
    m_scene->clearSelection();
    QPointF at = _at;
    QStringList failed;
    for (const QString& source : _files) {
        // Una imagen que ya está en corcho/ (pegada) no se vuelve a copiar.
        QString relative;
        QString error;
        const QString photos = QDir(m_project.path()).filePath(CorkBoard::kPhotosFolder);
        if (QFileInfo(source).absolutePath() == QFileInfo(photos).absoluteFilePath()) {
            relative = QString("%1/%2").arg(CorkBoard::kPhotosFolder, QFileInfo(source).fileName());
        } else {
            relative = m_file.addPhoto(source, &error);
        }
        if (relative.isEmpty()) {
            failed.append(error);
            continue;
        }
        QImageReader reader(photoPath(relative));
        reader.setAutoTransform(true);
        QSize size = reader.size();
        if (reader.transformation() & QImageIOHandler::TransformationRotate90) {
            size.transpose();
        }
        // Del tamaño de una ficha (el autor, 20-dic): el lado largo, 5 pulgadas.
        const qreal longSide = CorkBoard::inches(5);
        const qreal aspect = size.isEmpty() ? 4.0 / 3.0 : qreal(size.width()) / size.height();
        const qreal inner = longSide - 2 * kPhotoBorder;
        const qreal width = aspect >= 1 ? longSide : inner * aspect + 2 * kPhotoBorder;
        const qreal height = aspect >= 1 ? inner / aspect + 2 * kPhotoBorder : longSide;
        CorkBoard::Item item;
        item.id = CorkBoard::newId();
        item.kind = CorkBoard::Kind::Photo;
        item.file = relative;
        item.pin = newPinColor();
        item.pinStyle = newPinStyle();
        const QSizeF itemSize(width, height);
        item.rect = QRectF(std::isnan(at.x()) ? newItemPosition(itemSize) : at - QPointF(width / 2, 20), itemSize);
        if (!std::isnan(at.x())) {
            at += QPointF(30, 30);
        }
        auto note = new CorkNote(this, item);
        note->setZValue(nextZ());
        m_scene->addItem(note);
        note->setSelected(true);
    }
    commit();
    if (!failed.isEmpty()) {
        emit errorOccurred(tr("Algunas fotos no se pudieron clavar"), failed.join('\n'));
    }
}

QStringList CorkPage::videosIn(const QMimeData* _data)
{
    if (_data->hasText()) {
        if (const QStringList links = VideoLinks::in(_data->text()); !links.isEmpty()) {
            return links;
        }
    }
    // Arrastrada desde el navegador, la dirección puede venir aparte de su título.
    QStringList urls;
    for (const QUrl& url : _data->urls()) {
        urls.append(url.toString(QUrl::FullyEncoded));
    }
    return VideoLinks::in(urls.join(' '));
}

void CorkPage::addVideos(const QStringList& _links, const QPointF& _at)
{
    if (!hasProject()) {
        return;
    }
    finishEditing();
    m_scene->clearSelection();
    QPointF at = _at;
    for (const QString& link : _links) {
        CorkBoard::Item item;
        item.id = CorkBoard::newId();
        item.kind = CorkBoard::Kind::Photo;
        item.link = link;
        item.caption = true;
        item.text = VideoLinks::placeholder(link);
        item.align = CorkBoard::HAlign::Center;
        item.valign = CorkBoard::VAlign::Middle;
        item.pin = newPinColor();
        item.pinStyle = newPinStyle();
        // El tamaño de las demás fotos, con la forma de un video; si resulta vertical, cambia al llegar.
        const qreal width = CorkBoard::inches(5);
        const QSizeF size(width, (width - 2 * kPhotoBorder) * 9 / 16 + 2 * kPhotoBorder + CorkNote::captionBand(width));
        item.rect = QRectF(std::isnan(at.x()) ? newItemPosition(size) : at - QPointF(width / 2, 20), size);
        if (!std::isnan(at.x())) {
            at += QPointF(30, 30);
        }
        auto note = new CorkNote(this, item);
        note->fitVideoName();
        note->setZValue(nextZ());
        m_scene->addItem(note);
        note->setSelected(true);
        m_videoJobs.remove(link); // si antes no se pudo, pegarlo otra vez vuelve a intentar
    }
    commit();
    fetchVideos();
}

void CorkPage::fetchVideos()
{
    if (!hasProject()) {
        return;
    }
    for (const auto& item : std::as_const(m_committed.items)) {
        if (!CorkNote::isVideoPending(item) || m_videoJobs.contains(item.link)) {
            continue;
        }
        m_videoJobs.insert(item.link);
        // En los hilos que esperan (los de iCloud): los de dibujar no se detienen por internet.
        Cloud::pool()->start([self = QPointer<CorkPage>(this), project = m_project.path(), link = item.link] {
            const auto found = VideoLinks::look(link);
            QByteArray jpeg;
            if (!found.picture.isNull()) {
                QBuffer buffer(&jpeg);
                buffer.open(QIODevice::WriteOnly);
                found.picture.convertToFormat(QImage::Format_RGB32).save(&buffer, "JPG", 92);
            }
            if (!qApp) {
                return; // se cerró la app mientras contestaban
            }
            QMetaObject::invokeMethod(qApp, [self, project, link, name = found.name, jpeg, size = found.picture.size()] {
                if (!self || !self->hasProject() || self->m_project.path() != project || (name.isEmpty() && jpeg.isEmpty())) {
                    return;
                }
                QString file, error;
                const auto& items = self->m_committed.items;
                const bool wanted = std::any_of(items.cbegin(), items.cend(), [&](const CorkBoard::Item& _item) {
                    return _item.link == link && _item.file.isEmpty(); // a una foto que ya tiene imagen, solo su nombre
                });
                if (wanted && !jpeg.isEmpty()) {
                    // Con el nombre del video, para reconocerla en la carpeta (y en Obsidian).
                    QString title = name.isEmpty() ? VideoLinks::placeholder(link) : name;
                    title.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|#^\\[\\].\\x00-\\x1f]")), QStringLiteral(" "));
                    file = self->m_file.addPhoto(jpeg, title.simplified().left(60).trimmed() + QStringLiteral(".jpg"), &error);
                    if (file.isEmpty()) {
                        emit self->errorOccurred(tr("No se pudo guardar la miniatura del video"), error);
                    }
                }
                self->videoArrived(link, name, file, size);
            }, Qt::QueuedConnection);
        });
    }
}

void CorkPage::videoArrived(const QString& _link, const QString& _name, const QString& _file, const QSize& _source)
{
    const auto waits = [&](const CorkBoard::Item& _item) { return _item.link == _link && CorkNote::isVideoPending(_item); };
    // En los pasos de ⌘Z (y en lo último guardado como paso), igual que en el corcho.
    QHash<QString, QPair<CorkBoard::Item, CorkBoard::Item>> done;
    const auto complete = [&](CorkBoard* _board) {
        for (auto& item : _board->items) {
            if (!waits(item)) {
                continue;
            }
            auto known = done.constFind(item.id);
            if (known == done.constEnd() || !(known->first == item)) {
                CorkNote trial(this, item);
                trial.completeVideo(_name, _file, _source);
                known = done.insert(item.id, { item, trial.current() });
            }
            item = known->second;
        }
    };
    complete(&m_committed);
    for (auto* steps : { &m_undo, &m_redo }) {
        for (auto& step : *steps) {
            if (std::any_of(step.items.cbegin(), step.items.cend(), waits)) {
                complete(&step);
            }
        }
    }
    for (auto item : m_scene->items()) {
        if (auto note = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr; note && waits(note->current())) {
            note->completeVideo(_name, _file, _source);
        }
    }
    scheduleSave();
}

void CorkPage::requestPhoto(CorkNote* _note, int _width)
{
    if (m_rebuilding || _note->noPhotoYet()) {
        return;
    }
    m_photoRequests.insert(_note, qMax(16, _width));
    m_photoTimer->start();
}

void CorkPage::loadPhotos()
{
    // De lo más lejano del centro de la vista a lo más cercano: lo último que se pide se lee
    // primero, así que las fotos llegan del centro hacia afuera (donde se está mirando).
    const QPointF middle = m_view->mapToScene(m_view->viewport()->rect().center());
    QList<std::pair<CorkNote*, int>> requests;
    requests.reserve(m_photoRequests.size());
    for (auto it = m_photoRequests.cbegin(); it != m_photoRequests.cend(); ++it) {
        requests.append({it.key(), it.value()});
    }
    m_photoRequests.clear();
    const auto distance = [middle](CorkNote* _note) {
        const QPointF d = _note->sceneBoundingRect().center() - middle;
        return d.x() * d.x() + d.y() * d.y();
    };
    std::sort(requests.begin(), requests.end(),
              [&](const auto& _a, const auto& _b) { return distance(_a.first) > distance(_b.first); });
    for (auto it = requests.cbegin(); it != requests.cend(); ++it) {
        CorkNote* note = it->first;
        // Por escalones (potencias de dos del tamaño pedido): al acercarse se carga más, al
        // alejarse menos, sin recargar en cada paso del zoom.
        int step = 64;
        while (step < it->second) {
            step *= 2;
        }
        const QString id = note->id();
        // Al alejarse, la foto que ya se tiene más grande sirve (se reduce al pintarla): no se lee
        // otra más chica, que se vería igual. Con 2000 fotos, cambiarlas por las chicas rehacía
        // mil imágenes al alejarse y otras ochocientas al quedarse quieta la vista (21-dic, noche).
        // La memoria la cuida trimCaches: pasando de 160 MB, las que no se ven bajan (shrinkPhoto).
        if (note->photoStep() > step) {
            step = note->photoStep();
        }
        m_photoWanted.insert(id, step);
        {
            QMutexLocker lock(&m_wantedLock);
            m_wantedShared.insert(id, step);
        }
        if (note->photoStep() == step || m_photoLoading.value(id) == step) {
            continue;
        }
        m_photoLoading.insert(id, step);
        const QString path = photoPath(note->item().file);
        // Leer y reducir una foto de cámara cuesta decenas de milisegundos: en otro hilo. Y lo
        // reducido se guarda en la caché de la Mac (fuera del proyecto): al volver a abrir el
        // corcho, las fotos salen de ahí al momento, sin leer el original (que en iCloud puede
        // ni estar bajado).
        const QString cache = CorkPhotos::place(path);
        const bool first = note->photoWidth() == 0;
        // Se pidió hace un momento: el cuadro de ahora cuenta como visto.
        const auto seen = note->seenFrame();
        seen->store(qMax(seen->load(), m_frame), std::memory_order_relaxed);
        m_reading.start([this, id, path, step, cache, seen, first] {
            // Si al tocarle el turno ya se pide otro tamaño (el zoom siguió), no se lee: así los
            // escalones de paso no hacen esperar a los que se ven.
            {
                QMutexLocker lock(&m_wantedLock);
                // Ni si ya no se ve: tras un pellizco, las fotos que pasaron por la vista se
                // seguían leyendo enteras (70 ms cada PNG de 4K) y las que se ven esperaban casi
                // un segundo (21-dic, noche). Se vuelve a pedir en cuanto se vea otra vez.
                const bool gone = m_frameShared.load(std::memory_order_relaxed) - seen->load(std::memory_order_relaxed) > 6;
                if (m_wantedShared.value(id, step) != step || gone) {
                    lock.unlock();
                    QMetaObject::invokeMethod(this, [this, id, step] {
                        if (m_photoLoading.value(id) == step) {
                            m_photoLoading.remove(id);
                        }
                        // «Visto» es «pintado hace poco», y Qt solo repinta lo que cambió: una
                        // foto quieta a la vista puede pasar cuadros sin pintarse. Si de verdad se
                        // ve (o la pide otro tamaño), se vuelve a pedir; si no, se pedirá al verse.
                        if (auto found = this->note(id); found && found->photoStep() != m_photoWanted.value(id, step)
                            && found->sceneBoundingRect().intersects(
                                m_view->mapToScene(m_view->viewport()->rect()).boundingRect())) {
                            requestPhoto(found, m_photoWanted.value(id, step));
                        }
                    }, Qt::QueuedConnection);
                    return;
                }
            }
            const auto deliver = [this, id](const QImage& _image, const QSize& _shown, int _step) {
                QMetaObject::invokeMethod(this, [this, id, _image, _shown, _step] {
                    photoLoaded(id, _image, _shown, _step);
                }, Qt::QueuedConnection);
            };
            QSize shown;
            QImage image = CorkPhotos::cached(cache, step, &shown);
            if (image.isNull()) {
                // Mientras se lee la buena, la chica que haya: nunca un marco vacío si ya se vio una vez.
                if (first) {
                    for (int less : { 256, 128, 512, 64 }) {
                        QSize size;
                        if (const QImage quick = less < step ? CorkPhotos::cached(cache, less, &size) : QImage(); !quick.isNull()) {
                            deliver(quick, size, less);
                            break;
                        }
                    }
                }
                image = CorkPhotos::original(path, step, &shown);
                deliver(image, shown, step);
                CorkPhotos::keep(image, cache, step, shown);
                CorkPhotos::keepAllSizes(path, cache); // en silencio, para la próxima vez
                return;
            }
            deliver(image, shown, step);
        }, ++m_photoOrder); // lo último pedido (lo que se ve ahora) primero
    }
}

void CorkPage::photoLoaded(const QString& _id, const QImage& _image, const QSize& _shown, int _step)
{
    const bool latest = !m_photoWanted.contains(_id) || m_photoWanted.value(_id) == _step;
    if (m_photoLoading.value(_id) == _step) {
        m_photoLoading.remove(_id);
    }
    auto found = note(_id);
    if (!found) {
        return;
    }
    const bool hasOne = found->photoWidth() > 0;
    // Se leen en varios hilos: una lectura vieja (otro tamaño) puede llegar después de la que
    // se pidió al final. Antes se ponía igual, y una foto nítida se volvía borrosa un momento y
    // luego nítida otra vez: el parpadeo de las fotos (el autor, 21-dic). Ahora una lectura vieja
    // solo entra si acerca la foto a la que se pidió al final, o si no había ninguna.
    if (!latest && hasOne) {
        const int wanted = m_photoWanted.value(_id);
        const auto distance = [wanted](int _s) { return std::abs(std::log2(qMax(1, _s)) - std::log2(qMax(1, wanted))); };
        if (_image.isNull() || distance(_step) >= distance(found->photoStep())) {
            return;
        }
    }
    // Una lectura fallida no borra una foto que ya se ve (el archivo puede estar bajando de
    // iCloud); si el archivo de verdad ya no está, sí se avisa.
    if (_image.isNull() && hasOne && QFileInfo::exists(photoPath(found->item().file))) {
        return;
    }
    found->setPhoto(_image, _shown, _step);
    if (m_warming) {
        found->prepare(renderScale(m_view->zoom() * devicePixelRatioF()));
    }
}

qreal CorkPage::renderScale(qreal _deviceScale) const
{
    return m_view->renderScale(_deviceScale);
}

bool CorkPage::viewSettledNow() const
{
    return m_view->settled();
}

void CorkPage::scheduleRender(CorkNote* _note)
{
    if (!m_queued.contains(_note)) {
        m_queued.insert(_note);
        m_renderQueue.append(_note);
    }
    if (!m_renderTimer->isActive()) {
        m_renderTimer->start();
    }
}

quint64 CorkPage::renderElsewhere(CorkNote* _note, const NoteLook& _look, qreal _scale, int _halves, quint64 _key)
{
    const quint64 flight = ++m_flights;
    m_flying.insert(flight, _note);
    // Lo del centro de la vista, primero: es donde se está mirando.
    const QPointF middle = m_view->mapToScene(m_view->viewport()->rect().center());
    const int far = int(qMin(1e6, QLineF(_note->sceneBoundingRect().center(), middle).length()));
    const auto seen = _note->seenFrame();
    seen->store(qMax(seen->load(), m_frame), std::memory_order_relaxed);
    m_painting.start([this, flight, look = _look, _scale, _halves, _key, seen] {
        // Lo que ya salió de la vista no se pinta: tras un pellizco haría esperar a lo que se ve.
        const bool gone = m_frameShared.load(std::memory_order_relaxed) - seen->load(std::memory_order_relaxed) > 6;
        const QImage image = gone ? QImage() : CorkNote::finished(look, _scale, _halves);
        QMetaObject::invokeMethod(this, [this, flight, image, _scale, _key] {
            if (auto note = m_flying.take(flight)) {
                note->rendered(flight, image, _scale, _key);
            }
        }, Qt::QueuedConnection);
    }, -far);
    return flight;
}

bool CorkPage::mayFade()
{
    if (!m_fadeWindow.isValid() || m_fadeWindow.elapsed() > 200) {
        m_fadeWindow.start();
        m_fades = 0;
    }
    return ++m_fades <= 24;
}

QString CorkPage::sketchKey(const QString& _noteId) const
{
    return sketchKeyFor(m_project.path(), _noteId);
}

void CorkPage::renderPending()
{
    QElapsedTimer clock;
    clock.start();
    // En movimiento, solo lo que deja libre el cuadro (16,7 ms): con mil fotos, pintar ya se lleva 10 o 12.
    const qreal most = m_view->settled() ? 4 : qBound(0.5, 13 - m_lastFrame, 4.0);
    while (!m_renderQueue.isEmpty() && clock.nsecsElapsed() / 1e6 < most) {
        CorkNote* next = m_renderQueue.takeFirst();
        m_queued.remove(next);
        next->renderWanted();
    }
    if (!m_renderQueue.isEmpty()) {
        m_renderTimer->start();
    }
}

void CorkPage::fadeOn(CorkNote* _note)
{
    if (m_fading.isEmpty()) {
        QTimer::singleShot(12, this, [this] {
            const auto notes = std::exchange(m_fading, {});
            for (auto note : notes) {
                note->update();
            }
        });
    }
    m_fading.insert(_note);
}

struct CorkPage::Births {
    QVector<CorkNote::Birth> list;
    qreal each = 0.1; //!< lo que cuesta cada uno, en ms, ya repartido
};

bool CorkPage::bear(CorkNote* _note, qreal _scale, bool _urgent)
{
    if (!m_births) {
        m_births = std::make_unique<Births>();
    }
    // Unos 3 ms juntándolos y otros 4 pintándolos entre los núcleos, según lo que costaron los últimos.
    const int most = int(qBound(6.0, 4 / m_births->each, 60.0));
    if (!_urgent && !m_wholeFrame && (m_births->list.size() >= most || (m_frameClock.isValid() && m_frameClock.elapsed() >= 4))) {
        return false;
    }
    m_births->list.append(_note->birth(_scale));
    _note->setBornIn(m_frame);
    return true;
}

void CorkPage::bearAll()
{
    if (!m_births || m_births->list.isEmpty()) {
        return;
    }
    const auto list = std::exchange(m_births->list, {});
    QElapsedTimer clock;
    clock.start();
    QVector<QImage> images(list.size());
    QImage* const out = images.data();
    Parallel::rows(int(list.size()), 1, [&](int _from, int _to) {
        for (int i = _from; i < _to; ++i) {
            out[i] = CorkNote::finished(list.at(i).look, list.at(i).scale, list.at(i).halves);
        }
    });
    if (list.size() >= 4) {
        m_births->each = std::max(0.01, (m_births->each + clock.nsecsElapsed() / 1e6 / list.size()) / 2);
    }
    for (int i = 0; i < list.size(); ++i) {
        list.at(i).note->born(images.at(i), list.at(i).scale);
    }
}

void CorkPage::rememberNote(CorkNote* _note)
{
    m_byId.insert(_note->id(), _note);
}

int CorkPage::papersPending() const
{
    return int(m_renderQueue.size() + m_flying.size());
}

void CorkPage::forgetNote(CorkNote* _note)
{
    if (_note->scene()) {
        mapChanged(_note->sceneBoundingRect());
    }
    m_renderQueue.removeAll(_note);
    m_queued.remove(_note);
    m_fading.remove(_note);
    if (m_byId.value(_note->id()) == _note) {
        m_byId.remove(_note->id());
    }
    m_flying.removeIf([_note](const auto& _one) { return _one.value() == _note; });
    m_pageRequests.remove(_note);
    if (m_cropping == _note) {
        m_cropping = nullptr;
    }
    if (m_editedPage == _note) {
        m_editedPage = nullptr;
    }
    m_photoRequests.remove(_note);
    if (m_pendingEdit == _note) {
        m_pendingEdit = nullptr;
    }
    if (m_pinFocus == _note) {
        m_pinFocus = nullptr;
    }
    if (m_threadFrom == _note) {
        m_threadFrom = nullptr;
    }
}

void CorkPage::setMapShowing(bool _showing)
{
    if (_showing == m_mapShowing) {
        return;
    }
    m_mapShowing = _showing;
    if (!_showing) {
        // De cerca otra vez: los mosaicos se sueltan (se rehacen al volver a alejarse).
        clearMap();
    }
}

void CorkPage::clearMap()
{
    m_mapTiles.clear();
    m_mapDirty.clear();
}

void CorkPage::mapChanged(const QRectF& _sceneRect)
{
    if (m_mapTiles.isEmpty() || m_renderingMap || _sceneRect.isEmpty()) {
        return;
    }
    const qreal span = kMapTile / kMapScale;
    const QRectF r = _sceneRect.adjusted(-24, -24, 24, 24); // con la sombra
    for (int y = int(std::floor(r.top() / span)); y <= int(std::floor(r.bottom() / span)); ++y) {
        for (int x = int(std::floor(r.left() / span)); x <= int(std::floor(r.right() / span)); ++x) {
            if (m_mapTiles.contains(QPoint(x, y))) {
                m_mapDirty.insert(QPoint(x, y));
            }
        }
    }
}

void CorkPage::paintMap(QPainter* _painter, const QRectF& _sceneRect, qreal _deviceScale)
{
    Q_UNUSED(_deviceScale);
    const qreal span = kMapTile / kMapScale;
    QElapsedTimer clock;
    clock.start();
    bool pending = false;
    bool made = false;
    _painter->save();
    _painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    for (int y = int(std::floor(_sceneRect.top() / span)); y <= int(std::floor(_sceneRect.bottom() / span)); ++y) {
        for (int x = int(std::floor(_sceneRect.left() / span)); x <= int(std::floor(_sceneRect.right() / span)); ++x) {
            const QPoint key(x, y);
            const QRectF source(x * span, y * span, span, span);
            auto found = m_mapTiles.find(key);
            const bool missing = found == m_mapTiles.end();
            // Uno que falta se hace ya; uno que cambió, si queda tiempo en este cuadro (si no, el
            // viejo un momento más).
            // Con tope también para los que faltan (al abrir un tablero enorme se hacían todos en un
            // cuadro: 250 ms); siempre al menos uno.
            const bool time = clock.elapsed() < 10 || !made;
            if (missing && !time) {
                pending = true;
                continue;
            }
            if (missing || (m_mapDirty.contains(key) && time)) {
                made = true;
                if (m_scene->items(source).isEmpty()) {
                    m_mapTiles.insert(key, QImage());
                } else {
                    QImage tile(kMapTile, kMapTile, QImage::Format_ARGB32_Premultiplied);
                    tile.fill(Qt::transparent);
                    QPainter painter(&tile);
                    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
                    m_renderingMap = true;
                    m_scene->render(&painter, QRectF(0, 0, kMapTile, kMapTile), source, Qt::IgnoreAspectRatio);
                    m_renderingMap = false;
                    m_mapTiles.insert(key, tile);
                }
                m_mapDirty.remove(key);
                found = m_mapTiles.find(key);
            } else if (m_mapDirty.contains(key)) {
                pending = true;
            }
            if (!found->isNull()) {
                _painter->drawImage(source, *found);
            }
        }
    }
    _painter->restore();
    if (pending) {
        QTimer::singleShot(0, m_view->viewport(), qOverload<>(&QWidget::update));
    }
}

void CorkPage::viewSettled()
{
    for (auto item : m_scene->items(m_view->mapToScene(m_view->viewport()->rect()).boundingRect())) {
        if (item->type() == CorkNote::Type) {
            static_cast<CorkNote*>(item)->keepSketch();
        }
    }
    trimCaches();
}

bool CorkPage::trimCaches(bool _spare)
{
    constexpr int kFarPhotoWidth = 192;
    // Escondido, solo lo que hace falta para volver a bajar completo; si a la computadora le falta memoria, nada.
    const bool away = isHidden() && !m_measuring;
    const qint64 kBudget = _spare ? 0 : Memory::share(away ? 64 : 160);
    qint64 total = 0;
    QList<CorkNote*> notes;
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type) {
            auto note = static_cast<CorkNote*>(item);
            total += note->cacheBytes();
            notes.append(note);
        }
    }
    if (total <= kBudget) {
        return false;
    }
    const qint64 before = total;
    // Primero lo que hace más que no se ve.
    // Escondido, primero lo que más pesa: unas cuantas páginas grandes hacían soltar cientos de fotos chicas, y el corcho bajaba
    // con todas en blanco (23-dic, con un proyecto de nivel 10).
    std::sort(notes.begin(), notes.end(), [away](CorkNote* _a, CorkNote* _b) {
        return away ? _a->cacheBytes() > _b->cacheBytes() : _a->lastFrame() < _b->lastFrame();
    });
    for (auto note : notes) {
        if (total <= kBudget * 3 / 4 || (!away && note->lastFrame() >= m_frame - 1)) {
            break;
        }
        total -= note->cacheBytes();
        _spare || away ? note->dropCache() : note->shrinkCache();
        // Lejos de la vista, la foto también se reduce: con cientos de fotos, sus imágenes
        // grandes eran lo que llenaba la memoria (900 MB con 300). La nítida vuelve de la
        // caché del disco en cuanto se ve.
        if (away) {
            note->forgetSource();
        } else {
            note->shrinkPhoto(kFarPhotoWidth);
        }
        total += note->cacheBytes();
    }
    return total < before;
}

CorkNote* CorkPage::note(const QString& _id) const
{
    if (auto known = m_byId.value(_id); known && known->scene() == m_scene) {
        return known;
    }
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type && static_cast<CorkNote*>(item)->id() == _id) {
            return static_cast<CorkNote*>(item);
        }
    }
    return nullptr;
}

QList<CorkNote*> CorkPage::selectedNotes() const
{
    QList<CorkNote*> notes;
    for (auto item : m_scene->selectedItems()) {
        if (item->type() == CorkNote::Type) {
            notes.append(static_cast<CorkNote*>(item));
        }
    }
    return notes;
}

CorkNote* CorkPage::noteAt(const QPointF& _scenePos, CorkNote* _except) const
{
    for (auto item : m_scene->items(_scenePos)) {
        if (item->type() == QGraphicsTextItem::Type) {
            item = item->parentItem();
        }
        if (item && item->type() == CorkNote::Type && item != _except) {
            return static_cast<CorkNote*>(item);
        }
    }
    return nullptr;
}

void CorkPage::noteGeometryChanged(CorkNote* _note)
{
    if (m_rebuilding) {
        return;
    }
    // Antes se recorría todo el corcho por cada papel movido: con 200 elegidos entre 1 400
    // papeles eran 280 000 vueltas por cuadro. El índice se rehace solo si nació o murió un hilo.
    if (m_threadsOfGeneration != g_threadGeneration) {
        m_threadsOf.clear();
        for (auto item : m_scene->items(Qt::AscendingOrder)) {
            if (item->type() == CorkThread::Type) {
                auto thread = static_cast<CorkThread*>(item);
                if (thread->from()) {
                    m_threadsOf[thread->from()].append(thread);
                }
                if (thread->to() && thread->to() != thread->from()) {
                    m_threadsOf[thread->to()].append(thread);
                }
            }
        }
        m_threadsOfGeneration = g_threadGeneration;
    }
    const auto found = m_threadsOf.constFind(_note);
    if (found == m_threadsOf.constEnd()) {
        return;
    }
    for (auto item : *found) {
        static_cast<CorkThread*>(item)->updateGeometry();
    }
}

void CorkPage::bringToFront(const QList<CorkNote*>& _notes)
{
    QList<CorkNote*> notes = _notes;
    std::sort(notes.begin(), notes.end(), [](CorkNote* _a, CorkNote* _b) { return _a->zValue() < _b->zValue(); });
    for (auto note : notes) {
        note->setZValue(nextZ());
    }
}

void CorkPage::dragCopies(const QPointF& _offset)
{
    if (!hasProject()) {
        return;
    }
    if (m_copies.isEmpty()) {
        auto originals = selectedNotes();
        std::sort(originals.begin(), originals.end(),
                  [](CorkNote* _a, CorkNote* _b) { return _a->zValue() < _b->zValue(); });
        QHash<CorkNote*, CorkNote*> copyOf;
        QHash<QString, QString> decks; // las copias forman su propio conjunto, no se meten al del original
        m_scene->clearSelection();
        for (auto original : std::as_const(originals)) {
            // Las fotos comparten el archivo de corcho/: quitar una nunca lo borra.
            CorkBoard::Item item = original->current();
            item.id = CorkBoard::newId();
            if (!item.deck.isEmpty()) {
                if (!decks.contains(item.deck)) {
                    decks.insert(item.deck, CorkBoard::newId());
                }
                item.deck = decks.value(item.deck);
            }
            auto copy = new CorkNote(this, item);
            copy->takeImages(*original);
            copy->setZValue(nextZ());
            m_scene->addItem(copy);
            copy->setSelected(true);
            copyOf.insert(original, copy);
            m_copies.append({ copy, item.rect.topLeft() });
        }
        // Los hilos entre lo duplicado también se copian; los que van a otros papeles, no.
        QList<CorkThread*> threads;
        qreal z = kThreadZ;
        for (auto item : m_scene->items()) {
            if (item->type() == CorkThread::Type) {
                auto thread = static_cast<CorkThread*>(item);
                z = qMax(z, thread->zValue());
                if (copyOf.contains(thread->from()) && copyOf.contains(thread->to())) {
                    threads.append(thread);
                }
            }
        }
        std::sort(threads.begin(), threads.end(),
                  [](CorkThread* _a, CorkThread* _b) { return _a->zValue() < _b->zValue(); });
        for (auto thread : std::as_const(threads)) {
            auto copy = new CorkThread(this, copyOf.value(thread->from()), copyOf.value(thread->to()), thread->color());
            copy->setZValue(++z);
            m_scene->addItem(copy);
            copyOf.value(thread->from())->setThreaded(true);
            copyOf.value(thread->to())->setThreaded(true);
        }
    }
    for (const auto& copy : std::as_const(m_copies)) {
        copy.first->setPos(copy.second + _offset);
    }
}

void CorkPage::dropCopies()
{
    if (m_copies.isEmpty()) {
        return; // un clic con ⌥
    }
    m_copies.clear();
    commit();
}

void CorkPage::sendToBack(const QList<CorkNote*>& _notes)
{
    qreal lowest = 0;
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type) {
            lowest = qMin(lowest, item->zValue());
        }
    }
    QList<CorkNote*> notes = _notes;
    std::sort(notes.begin(), notes.end(), [](CorkNote* _a, CorkNote* _b) { return _a->zValue() > _b->zValue(); });
    for (auto note : notes) {
        note->setZValue(--lowest);
    }
    commit();
}

void CorkPage::scheduleEdit(CorkNote* _note, const QPointF& _local)
{
    m_pendingEdit = _note;
    m_pendingEditPos = _local;
    m_editTimer->start();
}

bool CorkPage::resumeWriting(QKeyEvent* _event)
{
    // El autor, 23-dic: «poder mover el post-it y continuar escribiendo sin tener que darle doble clic». La barra espaciadora
    // no: con ella se pasea el corcho.
    const QString typed = _event->text();
    if (typed.isEmpty() || !typed.at(0).isPrint() || typed.at(0).isSpace()
        || (_event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier))) {
        return false;
    }
    const auto notes = selectedNotes();
    if (notes.size() != 1 || !notes.first()->hasText() || m_pinFocus || m_cropping || m_connectFrom || overlayOpen()) {
        return false;
    }
    startWriting(notes.first());
    if (m_deckOpen) {
        QApplication::sendEvent(m_deck, _event);
    } else {
        QApplication::sendEvent(m_scene, _event);
    }
    return true;
}

void CorkPage::cancelScheduledEdit()
{
    m_editTimer->stop();
    m_pendingEdit = nullptr;
}

void CorkPage::finishEditing(CorkNote* _except)
{
    if (m_deckOpen) {
        if (auto mirror = m_deck->editingNote(); mirror && mirror != _except) {
            editingFinished(mirror);
        }
    }
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type) {
            auto note = static_cast<CorkNote*>(item);
            if (note != _except && note->editing()) {
                editingFinished(note);
            }
        }
    }
}

void CorkPage::editingFinished(CorkNote* _note)
{
    if (!_note || !_note->editing()) {
        return;
    }
    _note->stopEditing();
    commit();
}

void CorkPage::deleteSelection()
{
    QList<QGraphicsItem*> doomed;
    QVector<CorkBoard::Item> removed;
    const auto selected = m_scene->selectedItems();
    for (auto item : selected) {
        if (item->type() == CorkNote::Type) {
            auto note = static_cast<CorkNote*>(item);
            removed.append(note->current());
            doomed.append(note);
            m_photoRequests.remove(note);
            if (m_pendingEdit == note) {
                cancelScheduledEdit();
            }
            // Sus hilos se van con él.
            for (auto other : m_scene->items()) {
                if (other->type() == CorkThread::Type) {
                    auto thread = static_cast<CorkThread*>(other);
                    if ((thread->from() == note || thread->to() == note) && !doomed.contains(thread)) {
                        doomed.append(thread);
                    }
                }
            }
        } else if (item->type() == CorkThread::Type && !doomed.contains(item)) {
            doomed.append(item);
        }
    }
    if (doomed.isEmpty()) {
        return;
    }
    // Primero los hilos (apuntan a los elementos).
    std::stable_sort(doomed.begin(), doomed.end(), [](QGraphicsItem* _a, QGraphicsItem* _b) {
        return _a->type() == CorkThread::Type && _b->type() != CorkThread::Type;
    });
    for (auto item : doomed) {
        m_scene->removeItem(item);
        delete item;
    }
    refreshThreadedPins();
    m_file.trash(removed);
    commit();
}

void CorkPage::refreshThreadedPins()
{
    QSet<CorkNote*> threaded;
    for (auto item : m_scene->items()) {
        if (item->type() == CorkThread::Type) {
            auto thread = static_cast<CorkThread*>(item);
            threaded.insert(thread->from());
            threaded.insert(thread->to());
        }
    }
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type) {
            auto note = static_cast<CorkNote*>(item);
            note->setThreaded(threaded.contains(note));
        }
    }
}

// --- Colores y menús ---

void CorkPage::chooseColor(CorkNote* _note, const QPoint& _screenPos)
{
    finishEditing();
    if (!_note->isSelected()) {
        m_scene->clearSelection();
        _note->setSelected(true);
    }
    const auto notes = selectedNotes();
    QMenu menu(this);
    if (_note->kind() == CorkBoard::Kind::Photo) {
        // Una foto no tiene color de papel: el doble clic cambia su chincheta.
        choosePinColor(_note, _screenPos);
        return;
    }
    const auto palette = _note->kind() == CorkBoard::Kind::PostIt ? CorkBoard::postItColors()
                                                                  : CorkBoard::cardColors();
    for (const auto& [color, name] : palette) {
        auto action = menu.addAction(swatch(color), name, this, [this, notes, color = color] {
            for (auto note : withDeckMates(notes)) {
                if (note->kind() != CorkBoard::Kind::Photo) {
                    note->setColor(color);
                }
                if (note->kind() == CorkBoard::Kind::PostIt) {
                    QSettings().setValue(kPostItColorKey, color.name());
                }
            }
            commit();
        });
        action->setCheckable(true);
        action->setChecked(_note->item().color == color);
    }
    if (_note->kind() == CorkBoard::Kind::Card) {
        menu.addSeparator();
        const QColor line(120, 165, 205);
        const QList<QPair<CorkBoard::Ruling, QString>> rulings
            = { { CorkBoard::Ruling::Blank, tr("En blanco") },
                { CorkBoard::Ruling::Grid, tr("Cuadrícula") },
                { CorkBoard::Ruling::Lines, tr("Renglones") } };
        for (const auto& [ruling, name] : rulings) {
            auto action = menu.addAction(cardIcon(ruling, line), name, this, [this, notes, ruling = ruling] {
                for (auto note : notes) {
                    if (note->kind() == CorkBoard::Kind::Card) {
                        note->setRuling(ruling);
                        if (!note->textFits()) {
                            overflow(note, [](QTextCursor&) {});
                        }
                    }
                }
                commit();
            });
            action->setCheckable(true);
            action->setChecked(_note->item().ruling == ruling);
        }
    }
    menu.addSeparator();
    addPinMenu(&menu, notes, _note);
    // Iconos visibles en este menú: son los colores mismos.
    for (auto action : menu.actions()) {
        action->setIconVisibleInMenu(true);
    }
    menu.exec(_screenPos);
}

void CorkPage::addPinMenu(QMenu* _menu, const QList<CorkNote*>& _notes, CorkNote* _current)
{
    auto pins = _menu->addMenu(pinSwatch(_current->pinColor()), tr("Chincheta"));
    for (const auto& [color, name] : CorkBoard::pinColors()) {
        auto action = pins->addAction(pinSwatch(color), name, this, [this, _notes, color = color] {
            for (auto note : _notes) {
                note->setPinColor(color);
            }
            QSettings().setValue(kPinColorKey, color.name());
            commit();
        });
        action->setCheckable(true);
        action->setChecked(_current->pinColor() == color);
        action->setIconVisibleInMenu(true);
    }
    pins->addSeparator();
    const bool loose = std::any_of(_notes.cbegin(), _notes.cend(), [](CorkNote* _note) { return _note->isPin(); });
    for (const auto& [style, name] : CorkBoard::pinStyles()) {
        if (loose && style == CorkBoard::PinStyle::Tape) {
            continue;
        }
        auto action = pins->addAction(pinSwatch(_current->pinColor(), style), name, this,
                                      [this, _notes, style = style] {
                                          for (auto note : _notes) {
                                              note->setPinStyle(style);
                                          }
                                          QSettings().setValue(kPinStyleKey, CorkBoard::pinStyleName(style));
                                          commit();
                                      });
        action->setCheckable(true);
        action->setChecked(_current->pinStyle() == style);
        action->setIconVisibleInMenu(true);
    }
    pins->menuAction()->setIconVisibleInMenu(true);
}

void CorkPage::choosePinColor(CorkNote* _note, const QPoint& _screenPos)
{
    finishEditing();
    if (!_note->isSelected()) {
        m_scene->clearSelection();
        _note->setSelected(true);
    }
    const auto notes = selectedNotes();
    QMenu menu(this);
    menu.addSection(tr("Chincheta"));
    for (const auto& [color, name] : CorkBoard::pinColors()) {
        auto action = menu.addAction(pinSwatch(color), name, this, [this, notes, color = color] {
            for (auto note : notes) {
                note->setPinColor(color);
            }
            QSettings().setValue(kPinColorKey, color.name());
            commit();
        });
        action->setCheckable(true);
        action->setChecked(_note->pinColor() == color);
        action->setIconVisibleInMenu(true);
    }
    if (_note->kind() == CorkBoard::Kind::Photo) {
        menu.addSeparator();
        menu.addAction(tr("Abrir la foto"), this, [this, _note] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(photoPath(_note->item().file)));
        });
    }
    menu.exec(_screenPos);
}

QColor CorkPage::newThreadColor()
{
    const QColor color(QSettings().value(kThreadColorKey).toString());
    return color.isValid() ? color : CorkBoard::threadColors().first().first;
}

QColor CorkPage::newPinColor()
{
    const QColor color(QSettings().value(kPinColorKey).toString());
    return color.isValid() ? color : CorkBoard::pinColors().first().first;
}

CorkBoard::PinStyle CorkPage::newPinStyle()
{
    return CorkBoard::pinStyleFromName(QSettings().value(kPinStyleKey).toString());
}

QList<CorkThread*> CorkPage::threadsToColor(CorkThread* _thread) const
{
    // El tocado y, si estaba elegido, todos los hilos elegidos con él.
    QList<CorkThread*> threads{ _thread };
    if (_thread->isSelected()) {
        for (auto item : m_scene->selectedItems()) {
            if (auto other = qgraphicsitem_cast<CorkThread*>(item); other && other != _thread) {
                threads.append(other);
            }
        }
    }
    return threads;
}

void CorkPage::chooseThreadColor(CorkThread* _thread, const QPoint& _screenPos)
{
    const auto threads = threadsToColor(_thread);
    QMenu menu(this);
    menu.addSection(tr("Hilo"));
    for (const auto& [color, name] : CorkBoard::threadColors()) {
        auto action = menu.addAction(threadSwatch(color), name, this, [this, threads, color = color] {
            for (auto thread : threads) {
                thread->setColor(color);
            }
            QSettings().setValue(kThreadColorKey, color.name());
            commit();
        });
        action->setCheckable(true);
        action->setChecked(_thread->color() == color);
        action->setIconVisibleInMenu(true);
    }
    menu.exec(_screenPos);
}

void CorkPage::noteMenu(CorkNote* _note, const QPoint& _screenPos)
{
    finishEditing();
    const auto notes = selectedNotes();
    QMenu menu(this);
    if (_note->hasText() && notes.size() == 1) {
        menu.addAction(tr("Escribir"), this, [this, _note] { startWriting(_note); });
    }
    if (_note->kind() == CorkBoard::Kind::Card) {
        QList<CorkNote*> cards;
        bool inDeck = false, together = true;
        for (auto note : notes) {
            if (note->kind() == CorkBoard::Kind::Card) {
                cards.append(note);
                inDeck = inDeck || !note->deck().isEmpty();
                together = together && !note->deck().isEmpty() && note->deck() == _note->deck();
            }
        }
        if (cards.size() == 1) {
            menu.addAction(tr("Otra ficha a la derecha"), this, [this, id = _note->id()] { addCardAfter(id); });
        } else if (!together) {
            menu.addAction(tr("Hacer un conjunto"), this, [this, cards] {
                makeDeck(cards);
                commit();
            });
        }
        if (inDeck) {
            menu.addAction(tr("Elegir todo el conjunto"), this, [this, cards] {
                for (auto note : withDeckMates(cards)) {
                    note->setSelected(true);
                }
            });
            menu.addAction(tr("Sacar del conjunto"), this, [this, cards] {
                leaveDeck(cards);
                commit();
            });
        }
    }
    if (const QString video = _note->videoLink(); !video.isEmpty() && notes.size() == 1) {
        menu.addAction(tr("Abrir el video"), this, [video] { Links::open(video); });
        menu.addAction(tr("Copiar el vínculo"), this, [video] { QApplication::clipboard()->setText(video); });
        menu.addAction(tr("Quitar el vínculo"), this, [this, _note] {
            _note->setVideoLink({});
            commit();
        });
    }
    if (_note->kind() == CorkBoard::Kind::Photo && !_note->noPhotoYet()) {
        menu.addAction(tr("Abrir la foto"), this, [this, _note] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(photoPath(_note->item().file)));
        });
    }
    if (_note->kind() == CorkBoard::Kind::Photo && notes.size() == 1) {
        menu.addAction(_note->cropping() ? tr("Terminar el recorte") : tr("Recortar"), this,
                       [this, _note] { setCropping(_note, !_note->cropping()); });
    }
    if (_note->kind() == CorkBoard::Kind::Photo) {
        menu.addAction(_note->hasCaption() ? tr("Quitar el espacio para escribir") : tr("Escribir debajo de la foto"), this,
                       [this, notes, on = !_note->hasCaption()] {
                           for (auto note : notes) {
                               note->setCaption(on);
                           }
                           commit();
                           refreshToolbar();
                       });
    }
    if (_note->kind() == CorkBoard::Kind::Page && notes.size() == 1) {
        menu.addAction(_note->isPdf() ? tr("Abrir el PDF") : tr("Editar el documento"), this, [this, _note] { editDocument(_note); });
        const QPointF at = _note->mapFromScene(m_view->mapToScene(m_view->viewport()->mapFromGlobal(_screenPos)));
        if (const QString mark = _note->takesMarker() && _note->paper().contains(at)
                ? m_documents->markAt(_note->item().file, _note->documentPage(), _note->onSheet(at)) : QString();
            !mark.isEmpty()) {
            menu.addAction(tr("Quitar el subrayado"), this, [this, file = _note->item().file, mark] {
                rememberMarks(Marks::of(m_project.path())->erase(file, mark));
            });
        }
    }
    if (_note->hasText() && _note->kind() != CorkBoard::Kind::Photo) {
        menu.addAction(tr("Color…"), this, [this, _note, _screenPos] { chooseColor(_note, _screenPos); });
    }
    bool sameKind = true;
    for (auto note : notes) {
        sameKind = sameKind && note->kind() == _note->kind();
    }
    if (sameKind && !_note->isPin()) {
        menu.addMenu(sizeMenu(notes, &menu));
    }
    addPinMenu(&menu, notes, _note);
    menu.addAction(tr("Conectar con un hilo…"), this, [this, _note] { connectNext(_note); });
    menu.addSeparator();
    menu.addAction(tr("Traer al frente"), this, [this, notes] {
        bringToFront(notes);
        commit();
    });
    menu.addAction(tr("Enviar atrás"), this, [this, notes] { sendToBack(notes); });
    menu.addSeparator();
    menu.addAction(notes.size() > 1 ? tr("Quitar %1 del corcho").arg(notes.size())
                                    : tr("Quitar del corcho"),
                   this, &CorkPage::deleteSelection);
    menu.exec(_screenPos);
}

void CorkPage::threadMenu(CorkThread* _thread, const QPoint& _screenPos)
{
    const auto threads = threadsToColor(_thread);
    QMenu menu(this);
    auto colors = menu.addMenu(threadSwatch(_thread->color()), tr("Color del hilo"));
    colors->menuAction()->setIconVisibleInMenu(true);
    for (const auto& [color, name] : CorkBoard::threadColors()) {
        auto action = colors->addAction(threadSwatch(color), name, this, [this, threads, color = color] {
            for (auto thread : threads) {
                thread->setColor(color);
            }
            QSettings().setValue(kThreadColorKey, color.name());
            commit();
        });
        action->setCheckable(true);
        action->setChecked(_thread->color() == color);
        action->setIconVisibleInMenu(true);
    }
    menu.addAction(tr("Quitar el hilo"), this, [this, _thread] { removeThread(_thread); });
    menu.exec(_screenPos);
}

void CorkPage::boardMenu(const QPointF& _scenePos, const QPoint& _screenPos)
{
    finishEditing();
    QMenu menu(this);
    auto postIts = menu.addMenu(tr("Post-it"));
    for (const auto& [color, name] : CorkBoard::postItColors()) {
        auto action = postIts->addAction(swatch(color), name, this, [this, color = color, _scenePos] {
            QSettings().setValue(kPostItColorKey, color.name());
            addNote(CorkBoard::Kind::PostIt, color, CorkBoard::Ruling::Blank, _scenePos);
        });
        action->setIconVisibleInMenu(true);
    }
    auto cards = menu.addMenu(tr("Ficha"));
    const QColor line(120, 165, 205);
    const QList<QPair<CorkBoard::Ruling, QString>> rulings = { { CorkBoard::Ruling::Blank, tr("En blanco") },
                                                               { CorkBoard::Ruling::Grid, tr("Cuadrícula") },
                                                               { CorkBoard::Ruling::Lines, tr("Renglones") } };
    for (const auto& [ruling, name] : rulings) {
        auto action = cards->addAction(cardIcon(ruling, line), name, this, [this, ruling = ruling, _scenePos] {
            addNote(CorkBoard::Kind::Card, {}, ruling, _scenePos);
        });
        action->setIconVisibleInMenu(true);
    }
    menu.addAction(tr("Foto…"), this, [this] { choosePhotos(); });
    menu.addAction(tr("Chincheta suelta"), this, [this, _scenePos] {
        const QSizeF size = CorkBoard::defaultSize(CorkBoard::Kind::Pin);
        addNote(CorkBoard::Kind::Pin, {}, CorkBoard::Ruling::Blank, _scenePos - QPointF(size.width() / 2, size.height() / 2), false);
    });
    const QMimeData* data = QApplication::clipboard()->mimeData();
    if (data && (data->hasImage() || data->hasText() || data->hasUrls())) {
        menu.addAction(tr("Pegar"), this, &CorkPage::paste);
    }
    menu.addSeparator();
    menu.addAction(tr("Ver todo"), this, &CorkPage::zoomToFit);
    menu.addAction(tr("Tamaño real"), this, &CorkPage::zoomActualSize);
    menu.exec(_screenPos);
}

// --- Hilos ---

void CorkPage::startHold(const QPointF& _scenePos, const std::function<void(const QPointF&)>& _action)
{
    m_holdPos = _scenePos;
    m_holdAction = _action;
    m_holdTimer->start();
}

void CorkPage::trackPress(const QPointF& _scenePos)
{
    m_holdPos = _scenePos;
}

void CorkPage::releaseHold()
{
    m_holdTimer->stop();
    m_holdAction = nullptr;
}

void CorkPage::setPinFocus(CorkNote* _note)
{
    if (m_pinFocus == _note) {
        return;
    }
    CorkNote* before = m_pinFocus;
    m_pinFocus = _note;
    if (before) {
        before->update();
    }
    if (_note) {
        if (!_note->isSelected() || m_scene->selectedItems().size() != 1) {
            m_scene->clearSelection();
            _note->setSelected(true);
        }
        m_pinFocus = _note; // elegir el papel no la suelta
        _note->update();
    }
    m_toolbarTimer->start();
}

void CorkPage::startRewire(CorkThread* _thread, const QPointF& _scenePos)
{
    if (m_dragThread || !_thread->from() || !_thread->to()) {
        return;
    }
    // Se suelta la punta más cercana a donde se tomó; la otra sigue clavada.
    const bool nearFrom = QLineF(_scenePos, _thread->from()->pinScene()).length()
        < QLineF(_scenePos, _thread->to()->pinScene()).length();
    CorkNote* kept = nearFrom ? _thread->to() : _thread->from();
    m_rewiring = _thread;
    _thread->setSelected(false);
    // Transparente, no escondido: escondido, Qt le quitaría el ratón y el arrastre se perdería.
    _thread->setOpacity(0.0);
    startThread(kept, _scenePos, _thread->color());
}

void CorkPage::startThread(CorkNote* _from, const QPointF& _scenePos, const QColor& _color)
{
    finishEditing();
    releaseHold();
    m_threadFrom = _from;
    m_dragThread = new CorkThread(this, _from, nullptr, _color.isValid() ? _color : newThreadColor());
    m_dragThread->setZValue(kDraggedThreadZ);
    m_dragThread->setLooseEnd(_scenePos);
    m_scene->addItem(m_dragThread);
    m_view->showCursor();
}

void CorkPage::moveThread(const QPointF& _scenePos)
{
    if (!m_dragThread) {
        return;
    }
    // Se pega a la chincheta del elemento que está debajo.
    if (auto target = noteAt(_scenePos, m_threadFrom)) {
        m_dragThread->setLooseEnd(target->pinScene());
    } else {
        m_dragThread->setLooseEnd(_scenePos);
    }
}

void CorkPage::endThread(const QPointF& _scenePos)
{
    if (!m_dragThread) {
        return;
    }
    CorkNote* from = m_threadFrom;
    const QColor color = m_dragThread->color();
    m_scene->removeItem(m_dragThread);
    delete m_dragThread;
    m_dragThread = nullptr;
    m_threadFrom = nullptr;
    CorkThread* old = m_rewiring;
    m_rewiring = nullptr;
    CorkNote* target = noteAt(_scenePos, from);
    if (!old) {
        if (target) {
            addThread(from, target, color);
        }
        return;
    }
    // Desanclado: si cae en otro papel, el hilo pasa ahí (con su color); soltado otra vez en su
    // papel, vuelve a su lugar; soltado en el corcho vacío, se quita (el autor, 20-dic: queda en
    // _papelera/corcho.jsonl y ⌘Z lo regresa).
    const CorkNote* before = old->from() == from ? old->to() : old->from();
    if (target == before) {
        old->setOpacity(1.0);
        return;
    }
    m_scene->removeItem(old);
    if (!target) {
        m_file.trashThread(old->current());
        QTimer::singleShot(0, this, [old] { delete old; });
        refreshThreadedPins();
        commit();
        return;
    }
    // Quien lo soltó puede ser el propio hilo, todavía dentro de su evento: se borra después.
    QTimer::singleShot(0, this, [old] { delete old; });
    if (!addThread(from, target, color)) {
        commit(); // ya estaban unidos: el hilo viejo se fue y queda el que había
    }
    refreshThreadedPins();
}

void CorkPage::connectNext(CorkNote* _from)
{
    m_connectFrom = _from;
    m_view->showCursor();
    emit statusMessage(tr("Haz clic en el elemento que quieres unir con un hilo (Esc cancela)."));
}

bool CorkPage::connectingFrom(CorkNote* _target)
{
    if (!m_connectFrom) {
        return false;
    }
    CorkNote* from = m_connectFrom;
    m_connectFrom = nullptr;
    if (from != _target) {
        addThread(from, _target);
    }
    return true;
}

bool CorkPage::addThread(CorkNote* _from, CorkNote* _to, const QColor& _color)
{
    if (!_from || !_to || _from == _to) {
        return false;
    }
    qreal z = kThreadZ;
    for (auto item : m_scene->items()) {
        if (item->type() == CorkThread::Type) {
            auto thread = static_cast<CorkThread*>(item);
            if ((thread->from() == _from && thread->to() == _to)
                || (thread->from() == _to && thread->to() == _from)) {
                return false; // ya están unidos
            }
            z = qMax(z, thread->zValue());
        }
    }
    auto thread = new CorkThread(this, _from, _to, _color.isValid() ? _color : newThreadColor());
    thread->setZValue(z + 1);
    m_scene->addItem(thread);
    _from->setThreaded(true);
    _to->setThreaded(true);
    commit();
    return true;
}

void CorkPage::removeThread(CorkThread* _thread)
{
    m_scene->removeItem(_thread);
    delete _thread;
    refreshThreadedPins();
    commit();
}

// --- Texto ---

void CorkPage::textIsFull(CorkNote* _note)
{
    Q_UNUSED(_note)
    // Una vez cada tanto: si se sigue tecleando, no se llena la pantalla de avisos.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastFullNotice > 2500) {
        m_lastFullNotice = now;
        emit statusMessage(tr("Ya no cabe más en este papel: agrándalo o achica la letra."));
    }
}

void CorkPage::toggleEmphasis(Manuscript::Style _style)
{
    if (auto view = documentView()) {
        if (auto writer = view->writer()) {
            writer->toggleEmphasis(_style);
            view->focusWriter();
        }
        return;
    }
    if (auto note = writingNote()) {
        // La negrita es más ancha: si con ella ya no cabe, no se pone.
        if (!note->fitsAfter([_style](QTextCursor& _cursor) { Emphasis::toggle(_cursor, _style); })) {
            textIsFull(note);
            return;
        }
        auto cursor = note->text()->textCursor();
        Emphasis::toggle(cursor, _style);
        note->text()->setTextCursor(cursor);
        scheduleSave();
        return;
    }
    bool any = false;
    for (auto note : selectedNotes()) {
        if (note->hasText()) {
            if (!note->toggleEmphasis(_style)) {
                textIsFull(note);
            }
            any = true;
        }
    }
    if (any) {
        commit();
    }
}

// --- Conjuntos de fichas (el autor, 22-dic) ---
//
// Las fichas de un conjunto van numeradas y comparten color; el rayado es de cada una. Lo que ya no cabe en
// una sigue en otra a su derecha: la primera vez se crea; después, lo que se siga desbordando entra en esa
// misma (`continued`), nunca en una que el autor escribió aparte.

CorkNote* CorkPage::writingNote() const
{
    if (m_deckOpen) {
        if (auto mirror = m_deck->editingNote()) {
            return mirror;
        }
    }
    for (auto note : selectedNotes()) {
        if (note->editing()) {
            return note;
        }
    }
    return nullptr;
}

CorkNote* CorkPage::realOf(CorkNote* _note) const
{
    return _note && _note->mirror() ? note(_note->id()) : _note;
}

void CorkPage::startWriting(CorkNote* _note)
{
    if (_note->kind() == CorkBoard::Kind::Card) {
        openDeck(_note);
    } else {
        _note->startEditing();
    }
}

QList<CorkNote*> CorkPage::deckOf(CorkNote* _note) const
{
    if (!_note || _note->deck().isEmpty()) {
        return _note ? QList<CorkNote*>{ _note } : QList<CorkNote*>();
    }
    QList<CorkNote*> mates;
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type && static_cast<CorkNote*>(item)->deck() == _note->deck()) {
            mates.append(static_cast<CorkNote*>(item));
        }
    }
    std::sort(mates.begin(), mates.end(), [](CorkNote* _a, CorkNote* _b) {
        return _a->deckOrder() != _b->deckOrder() ? _a->deckOrder() < _b->deckOrder() : _a->id() < _b->id();
    });
    return mates;
}

QList<CorkNote*> CorkPage::withDeckMates(const QList<CorkNote*>& _cards) const
{
    QList<CorkNote*> all;
    for (auto note : _cards) {
        for (auto mate : deckOf(note)) {
            if (!all.contains(mate)) {
                all.append(mate);
            }
        }
    }
    return all;
}

void CorkPage::numberDecks()
{
    QHash<QString, CorkNote*> decks;
    for (auto item : m_scene->items()) {
        if (item->type() != CorkNote::Type) {
            continue;
        }
        auto note = static_cast<CorkNote*>(item);
        if (!note->deck().isEmpty()) {
            decks.insert(note->deck(), note);
        } else if (note->deckTotal() > 0) {
            note->setDeckNumber(0, 0);
        }
    }
    for (auto one : std::as_const(decks)) {
        const auto mates = deckOf(one);
        if (mates.size() == 1) {
            one->setDeck({}, 0, false);
            one->setDeckNumber(0, 0);
            continue;
        }
        for (int i = 0; i < mates.size(); ++i) {
            mates.at(i)->setDeckNumber(i + 1, int(mates.size()));
        }
    }
}

void CorkPage::makeDeck(const QList<CorkNote*>& _notes)
{
    if (_notes.size() < 2) {
        return;
    }
    // Como se leen en el corcho: por renglones, de izquierda a derecha.
    QList<CorkNote*> left = _notes, sorted;
    while (!left.isEmpty()) {
        std::sort(left.begin(), left.end(), [](CorkNote* _a, CorkNote* _b) { return _a->y() < _b->y(); });
        const qreal bottom = left.first()->y() + left.first()->size().height() / 2;
        QList<CorkNote*> row;
        while (!left.isEmpty() && left.first()->y() <= bottom) {
            row.append(left.takeFirst());
        }
        std::sort(row.begin(), row.end(), [](CorkNote* _a, CorkNote* _b) { return _a->x() < _b->x(); });
        sorted += row;
    }
    const QString deck = CorkBoard::newId();
    const QColor color = sorted.first()->item().color;
    for (int i = 0; i < sorted.size(); ++i) {
        sorted.at(i)->setDeck(deck, i + 1, false);
        sorted.at(i)->setColor(color);
    }
}

void CorkPage::leaveDeck(const QList<CorkNote*>& _notes)
{
    for (auto note : _notes) {
        // La que seguía de esta ya no la continúa: si no, un desborde entraría en la equivocada.
        const auto mates = deckOf(note);
        if (const int at = int(mates.indexOf(note)); at >= 0 && at + 1 < mates.size()) {
            auto next = mates.at(at + 1);
            next->setDeck(next->deck(), next->deckOrder(), false);
        }
        note->setDeck({}, 0, false);
        note->setDeckNumber(0, 0);
    }
}

CorkNote* CorkPage::newCardAfter(CorkNote* _after, bool _continued)
{
    CorkBoard::Item item = _after->current();
    if (item.deck.isEmpty()) {
        item.deck = CorkBoard::newId();
        _after->setDeck(item.deck, 1, false);
        item.order = 1;
    }
    const auto mates = deckOf(_after);
    const int at = int(mates.indexOf(_after));
    for (int i = 0; i < mates.size(); ++i) {
        mates.at(i)->setDeck(item.deck, i < at + 1 ? i + 1 : i + 2, mates.at(i)->continued());
    }
    item.order = at + 2;
    item.continued = _continued;
    item.id = CorkBoard::newId();
    item.text.clear();
    item.spans.clear();
    const qreal gap = CorkBoard::inches(0.3);
    QRectF place(QPointF(_after->x() + _after->size().width() + gap, _after->y()), _after->size());
    const auto rectOf = [](CorkNote* _note) { return QRectF(_note->pos(), _note->size()); };
    // Las que siguen en su conjunto, si estorban, se recorren a la derecha.
    QList<CorkNote*> later;
    bool blocked = false;
    for (int i = at + 1; i < mates.size(); ++i) {
        const QRectF rect = rectOf(mates.at(i));
        if (rect.left() > _after->x() && std::abs(rect.top() - place.top()) < place.height() / 2) {
            later.append(mates.at(i));
            blocked = blocked || rect.intersects(place);
        }
    }
    if (blocked) {
        for (auto mate : std::as_const(later)) {
            mate->moveBy(place.width() + gap, 0);
        }
    }
    // Y si ahí hay otro papel, pasando ese papel.
    for (int tries = 0; tries < 40; ++tries) {
        qreal past = 0;
        for (auto other : m_scene->items(place.adjusted(2, 2, -2, -2), Qt::IntersectsItemBoundingRect)) {
            if (other->type() == CorkNote::Type && rectOf(static_cast<CorkNote*>(other)).intersects(place)) {
                past = std::max(past, rectOf(static_cast<CorkNote*>(other)).right() + gap);
            }
        }
        if (past <= place.left()) {
            break;
        }
        place.moveLeft(past);
    }
    item.rect = place;
    auto card = new CorkNote(this, item);
    card->setZValue(nextZ());
    m_scene->addItem(card);
    mapChanged(card->sceneBoundingRect());
    return card;
}

void CorkPage::addCardAfter(const QString& _id)
{
    auto after = note(_id);
    if (!after || after->kind() != CorkBoard::Kind::Card) {
        return;
    }
    finishEditing();
    auto card = newCardAfter(after, false);
    m_scene->clearSelection();
    card->setSelected(true);
    if (m_deckOpen) {
        m_deck->setCurrent(card->id());
    }
    commit();
    if (m_deckOpen) {
        m_deck->goTo(card->id(), true);
        m_deck->write(card->id());
    } else {
        m_view->setFocus();
        m_view->ensureVisible(card, 40, 40);
        card->startEditing();
    }
    m_toolbarTimer->start();
}

void CorkPage::overflow(CorkNote* _note, const std::function<void(QTextCursor&)>& _edit)
{
    CorkNote* card = realOf(_note);
    if (!card || card->kind() != CorkBoard::Kind::Card || !hasProject()) {
        textIsFull(_note);
        return;
    }
    CorkNote::Passage carry = _note->passageAfter(_edit);
    // Un tope para lo pegado (unas cien fichas): más es un documento, no fichas.
    constexpr int kMost = 30000;
    if (carry.text.size() > kMost) {
        emit statusMessage(tr("Es demasiado texto para fichas: agrégalo como documento."));
        return;
    }
    if (card->fittingLength(carry) == 0) {
        textIsFull(_note); // ni una letra: la letra es más grande que el papel
        return;
    }
    const bool writing = _note->editing();
    _note->stopEditing();
    commit(); // la ficha llena, tal como estaba, es su propio paso de ⌘Z
    CorkNote* target = nullptr;
    int cursorAt = 0;
    for (CorkNote* now = card;;) {
        int cut = now->fittingLength(carry);
        if (cut <= 0) {
            cut = 1; // (no pasa: las que siguen miden lo mismo; pero nunca un ciclo sin fin)
        }
        const auto split = [&carry](int _head, int _tail) {
            CorkNote::Passage head{ carry.text.left(_head), {}, 0 }, tail{ carry.text.mid(_tail), {}, carry.cursor - _tail };
            for (const auto& span : std::as_const(carry.spans)) {
                const int end = span.start + span.length;
                if (span.start < _head) {
                    head.spans.append({ span.start, qMin(end, _head) - span.start, span.style });
                }
                if (end > _tail) {
                    const int from = qMax(span.start, _tail);
                    tail.spans.append({ from - _tail, end - from, span.style });
                }
            }
            return qMakePair(head, tail);
        };
        if (cut >= carry.text.size()) {
            now->setText(carry.text, carry.spans);
            now->invalidate();
            if (!target) {
                target = now;
                cursorAt = qMax(0, carry.cursor);
            }
            break;
        }
        // Se corta entre palabras (o a media palabra, si no hay dónde).
        int tailAt = cut;
        QChar joint = QLatin1Char(' ');
        if (carry.text.at(cut).isSpace()) {
            joint = carry.text.at(cut);
            tailAt = cut + 1;
        } else {
            int space = cut - 1;
            while (space > 0 && !carry.text.at(space).isSpace()) {
                --space;
            }
            if (space > 0 && cut - space <= 40) {
                joint = carry.text.at(space);
                cut = space;
                tailAt = space + 1;
            } else if (carry.text.at(cut).isLowSurrogate() && cut > 1) {
                tailAt = --cut;
            }
        }
        auto [head, tail] = split(cut, tailAt);
        now->setText(head.text, head.spans);
        now->invalidate();
        if (!target && carry.cursor <= cut) {
            target = now;
            cursorAt = carry.cursor;
        }
        const auto mates = deckOf(now);
        const int at = int(mates.indexOf(now));
        CorkNote* next = at + 1 < mates.size() && mates.at(at + 1)->continued() ? mates.at(at + 1) : newCardAfter(now, true);
        const auto before = next->current();
        if (!before.text.isEmpty()) {
            const int shift = tail.text.size() + 1;
            tail.text += (joint == QLatin1Char('\n') ? joint : QChar(' ')) + before.text;
            for (const auto& span : before.spans) {
                tail.spans.append({ span.start + shift, span.length, span.style });
            }
        }
        carry = tail;
        now = next;
    }
    if (writing) {
        m_scene->clearSelection();
        target->setSelected(true);
        if (m_deckOpen) {
            m_deck->setCurrent(target->id());
        }
    }
    commit();
    if (!writing) {
        return;
    }
    if (m_deckOpen) {
        m_deck->goTo(target->id(), true);
        m_deck->write(target->id(), cursorAt);
    } else {
        m_view->ensureVisible(target, 40, 40);
        target->startEditing();
        auto cursor = target->text()->textCursor();
        cursor.setPosition(qMin(cursorAt, target->text()->document()->characterCount() - 1));
        target->text()->setTextCursor(cursor);
    }
    m_toolbarTimer->start();
}

void CorkPage::addText(const QString& _text, const QPointF& _at)
{
    const QString text = _text.trimmed();
    if (text.isEmpty() || !hasProject()) {
        return;
    }
    auto note = addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, _at, false);
    const auto put = [text](QTextCursor& _cursor) { _cursor.insertText(text); };
    if (note->fitsAfter(put)) {
        note->setText(text);
        commit();
        return;
    }
    // No cabe en un post-it: en fichas, tantas como hagan falta. Nada se pierde (el autor, 22-dic: en un post-it,
    // solo lo que cabe; una ficha sigue en otra). Un solo paso de ⌘Z con todo.
    note->setKind(CorkBoard::Kind::Card, CorkBoard::cardColors().first().first, CorkBoard::Ruling::Blank);
    const int steps = m_undo.size();
    overflow(note, put);
    if (note->current().text.isEmpty()) {
        if (note->fitsAfter(put)) {
            note->setText(text); // en una ficha sí cabía entero
            commit();
        } else {
            undo(); // demasiado texto: no queda una ficha vacía
            undo();
        }
        return;
    }
    while (m_undo.size() > steps) {
        m_undoItems -= m_undo.last().items.size();
        m_undo.removeLast();
    }
}

void CorkPage::ensureBackdrop()
{
    if (!m_documentBackdrop) {
        m_documentBackdrop = new CorkDim(this);
        m_documentBackdrop->installEventFilter(this);
    }
}

void CorkPage::openDeck(CorkNote* _note, const QPointF& _local)
{
    if (!_note || _note->kind() != CorkBoard::Kind::Card || !hasProject() || overlayOpen()) {
        return;
    }
    finishEditing();
    if (m_cropping) {
        setCropping(m_cropping, false);
    }
    ensureBackdrop();
    if (!m_deck) {
        m_deck = new CardDeck(this);
    }
    m_scene->clearSelection();
    _note->setSelected(true);
    const QString id = _note->id();
    const QPixmap pinned = pinnedLook(id);
    m_deckOpen = true;
    if (drawerOpen()) {
        slideDrawer(false);
    }
    m_drawerButton->fade(false, 240);
    _note->setOpacity(0);
    dimCork(true);
    m_deck->setGeometry(rect());
    refreshDeck();
    m_deck->setCurrent(id);
    m_deck->show();
    m_deck->goTo(id, false);
    // El orden, como con las hojas: las fichas ampliadas esperan debajo del corcho oscurecido.
    m_deck->raise();
    m_documentBackdrop->raise();
    m_drawer->raise();
    m_drawerButton->raise();
    m_toolbar->raise();
    m_moreBar->raise();
    int position = -1;
    if (auto mirror = m_deck->card(id); mirror && !std::isnan(_local.x())) {
        position = mirror->text()->document()->documentLayout()->hitTest(mirror->text()->mapFromParent(_local), Qt::FuzzyHit);
    }
    const QImage landing = m_deck->look(id);
    m_deck->write(id, position);
    m_deck->readyLetters();
    m_deck->setOthersOpacity(0);
    m_deck->setProperty("revelado", false);
    const QRectF start = noteRectOnPage(id);
    flySheet(id, pinned, landing, [start] { return start; }, [this, id] { return m_deck->cardRect(id); },
             [this](qreal _t) {
                 if (!m_deckOpen) {
                     return;
                 }
                 if (!m_deck->property("revelado").toBool()) {
                     m_deck->setProperty("revelado", true);
                     m_deck->raise();
                     if (m_flight) {
                         m_flight->raise();
                     }
                     m_toolbar->raise();
                     m_moreBar->raise();
                 }
                 m_deck->setOthersOpacity(_t);
             });
    emit documentEditorToggled();
}

void CorkPage::closeDeck()
{
    if (!m_deckOpen) {
        return;
    }
    if (auto mirror = m_deck->editingNote()) {
        editingFinished(mirror);
    }
    const QString id = m_deck->current();
    const QRectF from = m_deck->cardRect(id);
    const QPixmap open = QPixmap::fromImage(m_deck->look(id));
    const bool seen = from.intersects(QRectF(rect()));
    m_deckOpen = false;
    m_deck->hide();
    m_deck->clearCards();
    // Mientras se escribía, el corcho de atrás era una foto fija: se aclara ya con lo nuevo.
    QPixmap landing;
    if (note(id)) {
        note(id)->setOpacity(1);
        landing = pinnedLook(id);
        if (seen) {
            note(id)->setOpacity(0);
        }
    }
    static_cast<CorkDim*>(m_documentBackdrop)->setSnapshot(m_view->grab());
    dimCork(false);
    if (drawerOpen()) {
        slideDrawer(true);
    }
    m_drawerButton->fade(true, 240);
    if (!landing.isNull() && seen) {
        flySheet(id, open, landing.toImage(), [from] { return from; }, [this, id] { return noteRectOnPage(id); }, {});
    }
    m_toolbar->raise();
    refreshToolbar();
    m_view->setFocus();
    emit documentEditorToggled();
}

void CorkPage::closeDeckSoon()
{
    QTimer::singleShot(0, this, &CorkPage::closeDeck); // quien lo pide puede ser la ficha que se va
}

void CorkPage::refreshDeck()
{
    if (!m_deckOpen || m_rebuilding) {
        return;
    }
    CorkNote* lead = note(m_deck->current());
    if (!lead) {
        for (auto chosen : selectedNotes()) {
            lead = chosen->kind() == CorkBoard::Kind::Card ? chosen : lead;
        }
    }
    for (const auto& id : m_deck->ids()) { // la que se veía ya no está: otra de las mismas
        if (!lead) {
            lead = note(id);
        }
    }
    if (!lead || lead->kind() != CorkBoard::Kind::Card) {
        closeDeckSoon();
        return;
    }
    m_deck->setCards(deckOf(lead));
    if (m_deck->current() != lead->id()) {
        m_deck->goTo(lead->id(), false);
        deckMoved();
    }
}

void CorkPage::deckTyped(CorkNote* _mirror)
{
    m_deck->setMoving(false); // lo que se teclea se ve entero y ya
    if (auto real = realOf(_mirror)) {
        const auto now = _mirror->current();
        real->setText(now.text, now.spans);
    }
}

void CorkPage::deckMoved()
{
    // La barra muestra las opciones de la ficha que se tiene enfrente.
    if (auto real = note(m_deck->current()); real && !real->isSelected()) {
        m_scene->clearSelection();
        real->setSelected(true);
    }
}

void CorkPage::writeInDeck(CorkNote* _mirror, const QPointF& _local)
{
    if (auto other = m_deck->editingNote(); other && other != _mirror) {
        editingFinished(other);
    }
    m_deck->write(_mirror->id());
    _mirror->startEditing(_local);
    deckMoved();
}

// --- Fotos: recortar ---

void CorkPage::setCropping(CorkNote* _note, bool _on)
{
    if (!_note || _note->kind() != CorkBoard::Kind::Photo) {
        return;
    }
    if (_on) {
        if (m_cropping && m_cropping != _note) {
            setCropping(m_cropping, false);
        }
        finishEditing();
        m_cropping = _note;
        _note->setCropping(true);
        if (!_note->isSelected()) {
            m_scene->clearSelection();
            _note->setSelected(true);
        }
    } else {
        if (m_cropping == _note) {
            m_cropping = nullptr;
        }
        _note->setCropping(false);
        commit();
    }
    m_toolbarTimer->start();
}

// --- Hojas de los documentos ---

CorkNote* CorkPage::addPage(const QString& _file, int _page, const QPointF& _at)
{
    if (!hasProject() || m_project.findDocument(_file).file.isEmpty()) {
        return nullptr;
    }
    finishEditing();
    CorkBoard::Item item;
    item.id = CorkBoard::newId();
    item.kind = CorkBoard::Kind::Page;
    item.file = _file;
    item.page = qMax(0, _page);
    item.pin = newPinColor();
    item.pinStyle = newPinStyle();
    const QSizeF size = sheetSize(_file, item.page);
    item.rect = QRectF(std::isnan(_at.x()) ? newItemPosition(size) : _at - QPointF(size.width() / 2, 20), size);
    auto note = new CorkNote(this, item);
    note->setZValue(nextZ());
    m_scene->addItem(note);
    m_scene->clearSelection();
    note->setSelected(true);
    commit();
    return note;
}

CorkNote* CorkPage::addCredential(const QString& _file, const QPointF& _center)
{
    if (!hasProject() || !ProjectFolder::isMemoryFile(_file)) {
        return nullptr;
    }
    finishEditing();
    CorkBoard::Item item;
    item.id = CorkBoard::newId();
    item.kind = CorkBoard::Kind::Credential;
    item.file = _file;
    item.pin = newPinColor();
    item.pinStyle = newPinStyle();
    const QSizeF size = CorkBoard::defaultSize(item.kind);
    item.rect = QRectF(std::isnan(_center.x()) ? newItemPosition(size) : _center - QPointF(size.width() / 2, size.height() / 2), size);
    auto note = new CorkNote(this, item);
    note->setZValue(nextZ());
    int step = CorkNote::kPageLeast;
    while (step < size.width() * m_view->zoom() * devicePixelRatioF() && step < CorkNote::kPageMost) {
        step = std::min(step * 2, CorkNote::kPageMost);
    }
    // Ya pintada desde el primer cuadro: la que se soltó no parpadea.
    note->setDocumentImage(Credential::render(Credential::of(m_project, _file), step, item.layout));
    m_scene->addItem(note);
    m_scene->clearSelection();
    note->setSelected(true);
    m_credentialStamps.insert(_file, Credential::stamp(m_project, _file));
    commit();
    return note;
}

QPointF CorkPage::boardPoint(const QPoint& _here) const
{
    return m_view->mapToScene(m_view->viewport()->mapFrom(this, _here));
}

void CorkPage::refreshCredentials()
{
    if (!hasProject()) {
        return;
    }
    QHash<QString, QString> now;
    for (auto item : m_scene->items()) {
        if (item->type() != CorkNote::Type) {
            continue;
        }
        auto note = static_cast<CorkNote*>(item);
        if (note->kind() != CorkBoard::Kind::Credential) {
            continue;
        }
        const QString file = note->item().file;
        if (!now.contains(file)) {
            now.insert(file, Credential::stamp(m_project, file));
        }
        if (m_credentialStamps.value(file) != now.value(file)) {
            note->markDocumentStale();
        }
    }
    m_credentialStamps = now;
}

QImage CorkPage::credentialSketch(const CorkBoard::Item& _item, bool* _current)
{
    QString then;
    const QImage image = Credential::sketch(m_project, _item.file, _item.layout, &then);
    const QString now = Credential::stamp(m_project, _item.file);
    *_current = !image.isNull() && then == now;
    if (!m_credentialStamps.contains(_item.file)) {
        m_credentialStamps.insert(_item.file, now); // para saber después si la ficha cambió (`refreshCredentials`)
    }
    return image;
}

void CorkPage::renderCredential(CorkNote* _note, int _step)
{
    // En otro hilo, por la foto: leer un PNG 4K tarda, y si está solo en iCloud hay que esperar a que baje (el autor, 22-dic:
    // «las ines tardaron en abrir en el corcho»).
    const auto item = _note->item();
    const QString stamp = Credential::stamp(m_project, item.file);
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(item.file, item.layout).arg(_step).arg(stamp);
    _note->setCredentialStep(_step);
    if (!m_credentialStamps.contains(item.file)) {
        m_credentialStamps.insert(item.file, stamp);
    }
    if (m_credentialJobs.contains(key)) {
        return;
    }
    m_credentialJobs.insert(key);
    const bool blank = _note->documentImageWidth() == 0;
    const auto arrived = [self = QPointer<CorkPage>(this), path = m_project.path(), item, stamp, key, _step](const QImage& _image, bool _final) {
        Turns::toScreen([=] {
            if (!self) {
                return;
            }
            if (_final) {
                self->m_credentialJobs.remove(key);
            }
            if (self->m_project.path() != path) {
                return;
            }
            const bool current = Credential::stamp(self->m_project, item.file) == stamp;
            for (auto any : self->m_scene->items()) {
                auto note = any->type() == CorkNote::Type ? static_cast<CorkNote*>(any) : nullptr;
                if (!note || note->kind() != CorkBoard::Kind::Credential || note->item().file != item.file
                    || note->item().layout != item.layout) {
                    continue;
                }
                if (!_final) {
                    if (note->documentImageWidth() == 0) {
                        note->setDocumentImage(_image);
                        note->awaitDocument();
                    }
                } else if (note->credentialStep() == _step || note->documentImageWidth() == 0) {
                    note->setDocumentImage(_image);
                    if (!current) { // la ficha cambió mientras se pintaba: se pide otra vez
                        note->markDocumentStale();
                    }
                }
            }
        });
    };
    const auto make = [path = m_project.path(), item, stamp, _step, blank, arrived] {
        const ProjectFolder project(path);
        auto data = Credential::of(project, item.file);
        if (blank && !data.photoPath.isEmpty()) {
            // La primera vez no hay boceto: sus datos sin la foto, que es lo que tarda.
            auto early = data;
            early.photoPath.clear();
            arrived(Credential::render(early, CorkNote::kPageLeast, item.layout), false);
        }
        const QImage card = Credential::render(data, _step, item.layout);
        arrived(card, true);
        Credential::keep(card, project, item.file, item.layout, stamp);
    };
    m_looks.start([path = m_project.path(), item, stamp, _step, arrived, make] {
        if (const QImage kept = Credential::kept(ProjectFolder(path), item.file, item.layout, _step, stamp); !kept.isNull()) {
            arrived(kept, true);
        } else {
            Cloud::pool()->start(make);
        }
    });
}

void CorkPage::fileRenamed(const QString& _from, const QString& _to)
{
    if (_from == _to || !hasProject()) {
        return;
    }
    // La credencial sigue a su ficha; no es un paso de ⌘Z (el nombre se cambió en otra parte).
    CorkBoard now = board();
    bool any = false;
    const auto follow = [&](CorkBoard& _board) {
        for (auto& item : _board.items) {
            if (item.kind == CorkBoard::Kind::Credential && item.file == _from) {
                item.file = _to;
                any = true;
            }
        }
    };
    for (auto& step : m_undo) {
        follow(step);
    }
    for (auto& step : m_redo) {
        follow(step);
    }
    any = false;
    follow(now);
    if (any) {
        rebuild(now);
        m_committed = now;
        saveNow();
    }
}

void CorkPage::requestDocumentPage(CorkNote* _note, int _width)
{
    if (m_rebuilding) {
        return;
    }
    m_pageRequests.insert(_note, qMax(64, _width));
    m_pageTimer->start();
}

QString CorkPage::pageKey(const QString& _project, const QString& _file, int _page, int _step)
{
    constexpr int kLook = 1; // quien cambie cómo se ve una página lo sube
    return QStringLiteral("hoja|%1|%2|%3|%4|%5").arg(kLook).arg(_project, _file).arg(_page).arg(_step);
}

QString CorkPage::lastingStamp(const QString& _file) const
{
    const QFileInfo info(m_project.documentPath(_file));
    const QFileInfo letters(QDir(m_project.path()).filePath(".aula/letra.json"));
    QString marks;
    for (const Mark& mark : Marks::of(m_project.path())->marks(_file)) {
        marks += QStringLiteral("%1 %2 %3 %4;").arg(mark.color).arg(mark.page).arg(mark.start).arg(mark.length);
        for (const QRectF& r : mark.strokes) {
            marks += QStringLiteral("%1 %2 %3 %4,").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
        }
    }
    return QStringLiteral("%1|%2|%3|%4|%5")
        .arg(info.lastModified().toMSecsSinceEpoch())
        .arg(info.size())
        .arg(letters.exists() ? letters.lastModified().toMSecsSinceEpoch() : 0)
        .arg(m_documents->fontFor(m_documents->kind(_file)),
             marks.isEmpty() ? QString() : QString::fromLatin1(QCryptographicHash::hash(marks.toUtf8(), QCryptographicHash::Md5).toHex()));
}

void CorkPage::lookUpPages()
{
    QHash<QString, QString> stamps;
    const QString open = documentEditorOpen() ? m_documentEditor->file() : QString();
    for (auto it = m_pageRequests.begin(); it != m_pageRequests.end();) {
        CorkNote* note = it.key();
        const auto item = note->item();
        const int step = CorkNote::pageStep(it.value());
        if (item.kind == CorkBoard::Kind::Credential) {
            it = m_pageRequests.erase(it);
            renderCredential(note, step);
            continue;
        }
        ++it;
        if (item.file == open) {
            continue; // lo que se está escribiendo no está en ninguna caché
        }
        if (!stamps.contains(item.file)) {
            stamps.insert(item.file, lastingStamp(item.file));
        }
        const QString key = pageKey(m_project.path(), item.file, item.page, step), stamp = stamps.value(item.file);
        const QString id = key + QLatin1Char('|') + stamp;
        if (m_lookups.contains(id) || m_unknown.contains(id)) {
            continue;
        }
        m_lookups.insert(id);
        m_looks.start([self = QPointer<CorkPage>(this), project = m_project.path(), file = item.file, page = item.page, step, key, stamp, id] {
            const QImage found = Sketches::whole(key, stamp);
            Turns::toScreen([=] {
                if (!self) {
                    return;
                }
                self->m_lookups.remove(id);
                if (self->m_project.path() != project) {
                    return;
                }
                // Si el documento cambió mientras se leía, se busca otra vez con lo de ahora.
                if (!found.isNull() && self->lastingStamp(file) == stamp) {
                    for (auto it = self->m_pageRequests.begin(); it != self->m_pageRequests.end();) {
                        const auto& one = it.key()->item();
                        if (one.kind != CorkBoard::Kind::Page || one.file != file || one.page != page || CorkNote::pageStep(it.value()) != step) {
                            ++it;
                            continue;
                        }
                        CorkNote* note = it.key();
                        it = self->m_pageRequests.erase(it);
                        note->setDocumentImage(found, page);
                    }
                    self->rememberSheet(file, self->sheetStamp(file));
                } else if (found.isNull()) {
                    self->m_unknown.insert(id);
                }
                if (!self->m_pageRequests.isEmpty()) {
                    self->m_pageTimer->start();
                }
            });
        });
    }
}

void CorkPage::renderDocumentPages()
{
    lookUpPages();
    // Una página cuesta unos milisegundos (más la primera vez, que compone el documento): de a
    // pocas, sin trabar el corcho.
    // Escondido, preparándose: componer un documento cuesta unos 30 ms, así que espera a que nadie teclee y
    // va de uno en uno. Si se abre el corcho, no espera nada.
    const bool ahead = isHidden() && !m_arriving;
    if (ahead && isBusy && isBusy()) {
        if (!m_pageRequests.isEmpty()) {
            QTimer::singleShot(300, m_pageTimer, qOverload<>(&QTimer::start));
        }
        return;
    }
    QElapsedTimer clock;
    clock.start();
    QHash<QString, QString> stamps;
    const auto stampOf = [&](const QString& _file) {
        if (!stamps.contains(_file)) {
            stamps.insert(_file, lastingStamp(_file));
        }
        return stamps.value(_file);
    };
    const auto isComing = [&](CorkNote* _one, int _wanted) { // viene de la caché: no se hace
        const auto& item = _one->item();
        return m_lookups.contains(pageKey(m_project.path(), item.file, item.page, CorkNote::pageStep(_wanted)) + QLatin1Char('|')
                                  + stampOf(item.file));
    };
    while (clock.elapsed() < (m_arriving ? 60 : ahead ? 1 : 10)) {
        auto it = m_pageRequests.begin();
        while (it != m_pageRequests.end() && isComing(it.key(), it.value())) {
            ++it;
        }
        if (it == m_pageRequests.end()) {
            return; // lo que queda avisa al llegar
        }
        CorkNote* note = it.key();
        if (ahead && !m_documents->prepare(note->item().file)) {
            QTimer::singleShot(30, m_pageTimer, qOverload<>(&QTimer::start)); // se compone a pedacitos
            return;
        }
        const int step = CorkNote::pageStep(it.value());
        m_pageRequests.erase(it);
        const auto item = note->item();
        const QString stamp = stampOf(item.file);
        const QString before = sheetStamp(item.file); // si cambia mientras se compone, se nota después
        // Las demás hojas de la misma página, en este mismo cuadro: dos copias nunca se ven distintas.
        QList<QPair<CorkNote*, int>> group{ { note, step } };
        for (auto other = m_pageRequests.begin(); other != m_pageRequests.end();) {
            const auto& twin = other.key()->item();
            if (twin.kind != CorkBoard::Kind::Page || twin.file != item.file || twin.page != item.page) {
                ++other;
                continue;
            }
            group.append({ other.key(), CorkNote::pageStep(other.value()) });
            other = m_pageRequests.erase(other);
        }
        QHash<int, QImage> bySize;
        QSet<int> provisional;
        for (const auto& [twin, size] : std::as_const(group)) {
            if (!bySize.contains(size)) {
                bool exact = true;
                const QImage ink = sheetInk(item.file, item.page, size, &exact);
                if (!exact && (ink.isNull() || twin->shownDocumentPage() == item.page)) {
                    continue; // un PDF se dibuja en otro hilo: pdfArrived la vuelve a pedir
                }
                bySize.insert(size, ink);
                if (!exact) {
                    provisional.insert(size);
                } else if (!ink.isNull() && !(documentEditorOpen() && m_documentEditor->file() == item.file)) {
                    const QString key = pageKey(m_project.path(), item.file, item.page, size);
                    Sketches::keepWhole(key, stamp, ink);
                    m_unknown.remove(key + QLatin1Char('|') + stamp);
                }
            }
            if (group.size() > 1) {
                twin->showDocumentImage(bySize.value(size), item.page);
            } else {
                twin->setDocumentImage(bySize.value(size), item.page);
            }
            if (provisional.contains(size)) {
                twin->awaitDocument();
            }
        }
        if (!note->documentMissing()) { // la que no se pudo leer se vuelve a intentar al regresar (`refreshSheets`)
            rememberSheet(item.file, before);
        }
    }
    if (!m_pageRequests.isEmpty()) {
        m_pageTimer->start();
    }
}

void CorkPage::watchSheet(const QString& _file)
{
    // Lo que cambie otro programa también llega. Al guardarse, el archivo se reemplaza por otro y la vigilancia se pierde: se
    // vuelve a poner cada vez que se pinta la hoja.
    const QString path = m_project.documentPath(_file);
    if (!m_watcher->files().contains(path) && QFileInfo::exists(path)) {
        m_watcher->addPath(path);
    }
}

void CorkPage::rememberSheet(const QString& _file, const QString& _stamp)
{
    m_sheetStamps.insert(_file, _stamp);
    watchSheet(_file);
}

QString CorkPage::sheetStamp(const QString& _file) const
{
    const QFileInfo info(m_project.documentPath(_file));
    if (!info.exists()) {
        return {};
    }
    const QFileInfo letters(QDir(m_project.path()).filePath(".aula/letra.json"));
    return QStringLiteral("%1 %2 %3 %4")
        .arg(info.lastModified().toMSecsSinceEpoch())
        .arg(info.size())
        .arg(letters.exists() ? letters.lastModified().toMSecsSinceEpoch() : 0)
        .arg(m_documents->fontFor(m_documents->kind(_file)))
        + QLatin1Char(' ') + QString::number(Marks::of(m_project.path())->version(_file));
}

QSizeF CorkPage::sheetSize(const QString& _file, int _page) const
{
    // A la escala real, como todo en el corcho: un PDF, con la medida de su página.
    const QSizeF size = m_documents->pageSize(_file, _page) / 72.0;
    return ProjectFolder::isPdf(_file) ? QSizeF(CorkBoard::inches(size.width()), CorkBoard::inches(size.height()))
                                       : CorkBoard::defaultSize(CorkBoard::Kind::Page);
}

QString CorkPage::documentFile() const
{
    return documentEditorOpen() ? m_documentEditor->file() : QString();
}

void CorkPage::pdfArrived(const QString& _file, int _page)
{
    for (auto item : m_scene->items()) {
        auto note = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr;
        if (note && note->kind() == CorkBoard::Kind::Page && note->item().file == _file && note->documentPage() == _page
            && (note->documentStale() || note->documentImageWidth() == 0)) {
            // Se pone ya, sin esperar a que la vista se repinte: mientras el corcho baja no lo hace (era casi un segundo).
            note->askFor(renderScale(m_view->zoom() * devicePixelRatioF()));
        }
    }
    m_drawer->pageArrived(_file, _page);
}

void CorkPage::marksChanged(const QString& _file)
{
    if (!hasProject()) {
        return;
    }
    if (isHidden()) {
        return; // al volver, refreshSheets
    }
    for (auto item : m_scene->items()) {
        auto note = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr;
        if (note && note->kind() == CorkBoard::Kind::Page && note->item().file == _file) {
            note->markDocumentStale();
        }
    }
    freshenSheets(_file); // las que se ven, ya
    rememberSheet(_file, sheetStamp(_file));
    if (drawerOpen()) {
        m_drawer->freshen();
    }
}

void CorkPage::highlight(CorkNote* _note, const QPointF& _from, const QPointF& _to)
{
    rememberMarks(m_documents->highlight(_note->item().file, _note->documentPage(), _from, _to, Marker::instance()->color()));
}

void CorkPage::rememberMarks(const Marks::Change& _change)
{
    if (_change.isEmpty()) {
        return;
    }
    commit(); // lo del tablero que faltara va antes
    Step step;
    step.marks = _change;
    m_undo.append(step);
    m_redo.clear();
}

void CorkPage::refreshMarker(bool _measure)
{
    // Va en la barra de lo elegido y sirve solo para subrayar hojas: sale con una hoja elegida (el autor, 22-dic: picarle a un
    // hilo y verlo ahí «no tiene sentido»). Sin nada elegido, solo si se trae en la mano, para poder soltarlo.
    const auto notes = selectedNotes();
    const bool other = !selectedThreads().isEmpty() || (m_pinFocus && notes.size() == 1 && notes.first() == m_pinFocus);
    const bool sheet = !other && std::any_of(notes.cbegin(), notes.cend(), [](const CorkNote* _note) { return _note->takesMarker(); });
    if (!sheet && (other || !notes.isEmpty()) && Marker::instance()->isOn() && isVisible()) {
        Marker::instance()->setOn(false); // se eligió algo que no se subraya: se deja en la mesa (y esto vuelve a correr)
        return;
    }
    const bool useful = sheet || (notes.isEmpty() && !other && Marker::instance()->isOn());
    const bool on = Marker::instance()->isOn();
    const bool shown = useful && Widgets::shown("corcho/marcatextos");
    const bool same = m_markerButton->isHidden() == !shown && m_inkButton->isHidden() == !(shown && on);
    m_markerButton->setVisible(shown);
    m_markerButton->setChecked(on);
    m_markerButton->setIconSize(Widgets::px(20, 20));
    m_markerButton->setIcon(Marker::icon(Glass::ink(), on, 20));
    m_inkButton->setVisible(shown && on);
    m_inkButton->setIconSize(Widgets::px(18, 18));
    m_inkButton->setIcon(Marker::swatch(Marker::instance()->color(), 18));
    if (!same && _measure && m_toolbarTimer) {
        m_toolbarTimer->start(); // cambia de ancho
    }
}

void CorkPage::pinPdfsSoon(const QStringList& _paths, const QPointF& _at)
{
    QTimer::singleShot(0, this, [this, _paths, _at] {
        if (!importPdfs || !hasProject()) {
            return;
        }
        QPointF at = _at;
        for (const QString& file : importPdfs(_paths)) {
            if (addPage(file, 0, at) && !std::isnan(at.x())) {
                at += QPointF(CorkBoard::inches(1), CorkBoard::inches(1));
            }
        }
        if (drawerOpen()) {
            m_drawer->reload();
        }
    });
}

QImage CorkPage::sheetInk(const QString& _file, int _page, int _width, bool* _exact)
{
    if (documentEditorOpen() && m_documentEditor->file() == _file && !m_documentEditor->view()->isPdf()) {
        // Ya está compuesto y con lo último escrito: ni se espera al guardado ni se compone otra vez.
        return CorkDocuments::paint(m_documentEditor->view(), _page, _width);
    }
    return m_documents->render(_file, _page, _width, _exact);
}

void CorkPage::freshenSheets(const QString& _file, bool _edited)
{
    const QRectF seen = m_view->mapToScene(m_view->viewport()->rect()).boundingRect();
    QHash<QPair<int, int>, QImage> inks;
    QList<CorkNote*> changed;
    for (auto item : m_scene->items()) { // todas: la que viene volando de regreso va transparente, y `items(seen)` no la da
        auto note = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr;
        if (!note || !note->sceneBoundingRect().intersects(seen) || note->kind() != CorkBoard::Kind::Page || note->item().file != _file || note->documentImageWidth() == 0
            || (note == m_editedPage && !_edited)) {
            continue;
        }
        const QPair<int, int> key(note->documentPage(), note->documentImageWidth());
        if (!inks.contains(key)) {
            bool exact = true;
            const QImage ink = sheetInk(_file, key.first, key.second, &exact);
            inks.insert(key, exact ? ink : QImage());
        }
        if (inks.value(key).isNull() && note->isPdf()) {
            continue; // viene en camino
        }
        if (note->showDocumentImage(inks.value(key), key.first)) {
            changed.append(note);
        }
    }
    if (!documentEditorOpen() || !m_documentBackdrop) {
        return;
    }
    // Detrás de la hoja abierta el corcho es una foto fija: se cambia solo donde están las copias.
    for (auto note : std::as_const(changed)) {
        if (note == m_editedPage) {
            continue; // no se ve: es la que está abierta
        }
        const QPoint origin = m_view->mapTo(this, QPoint());
        const QRect place = noteRectOnPage(note->id()).toAlignedRect().adjusted(-2, -2, 2, 2).translated(-origin)
                                .intersected(m_view->rect());
        if (!place.isEmpty()) {
            static_cast<CorkDim*>(m_documentBackdrop)->patch(place.topLeft() + origin, m_view->grab(place));
        }
    }
}

void CorkPage::sheetTyped()
{
    if (documentEditorOpen() && !m_liveTimer->isActive()) {
        m_liveTimer->start(); // no se reinicia con cada tecla: al escribir seguido también se ve
    }
}

void CorkPage::refreshSheets()
{
    if (!hasProject()) {
        return;
    }
    QHash<QString, QString> now;
    QSet<QString> changed;
    const QString open = documentEditorOpen() ? m_documentEditor->file() : QString();
    for (auto item : m_scene->items()) {
        auto note = item->type() == CorkNote::Type ? static_cast<CorkNote*>(item) : nullptr;
        if (!note || note->kind() != CorkBoard::Kind::Page || note->item().file == open) {
            continue;
        }
        const QString file = note->item().file;
        if (!now.contains(file)) {
            now.insert(file, sheetStamp(file));
            watchSheet(file);
        }
        // Un archivo que no está puede ir a medio reemplazarse: se queda la página que se ve.
        if (!now.value(file).isEmpty() && (note->documentImageWidth() > 0 || note->documentMissing())
            && m_sheetStamps.value(file) != now.value(file)) {
            if (!changed.contains(file)) {
                changed.insert(file);
                m_documents->forget(file);
            }
            note->markDocumentStale();
        }
    }
    for (const auto& file : std::as_const(changed)) {
        rememberSheet(file, now.value(file));
        freshenSheets(file);
    }
}

void CorkPage::documentChanged(const QString& _file)
{
    m_documents->forget(_file);
    rememberSheet(_file, sheetStamp(_file));
    for (auto item : m_scene->items()) {
        if (item->type() == CorkNote::Type) {
            auto note = static_cast<CorkNote*>(item);
            if (note->kind() == CorkBoard::Kind::Page && note->item().file == _file) {
                note->markDocumentStale();
            }
        }
    }
    if (documentEditorOpen() && m_documentEditor->file() == _file) {
        freshenSheets(_file, false);
    }
    if (drawerOpen()) {
        m_drawer->reload();
    }
}

void CorkPage::setCurrentDocument(const QString& _file)
{
    m_currentDocument = _file;
    m_drawer->setCurrent(_file);
    if (drawerOpen() && isVisible()) {
        m_drawer->reload();
    } else {
        prepareDrawer();
    }
}

void CorkPage::prepareDrawer()
{
    if (!m_drawerTimer) {
        m_drawerTimer = new QTimer(this);
        m_drawerTimer->setSingleShot(true);
        connect(m_drawerTimer, &QTimer::timeout, this, [this] {
            if (!hasProject() || (drawerOpen() && isVisible())) {
                return;
            }
            if ((isBusy && isBusy()) || !m_drawer->prepare()) {
                m_drawerTimer->start(isBusy && isBusy() ? 300 : 15);
            }
        });
    }
    m_drawerTimer->start(isVisible() ? 700 : 100); // que el corcho termine de bajar
}

int CorkPage::drawerBlanks() const
{
    return m_drawer->blankAhead();
}

QWidget* CorkPage::drawer() const
{
    return m_drawer;
}

QRect CorkPage::freeArea() const
{
    // Lo que no tapan el panel izquierdo (translúcido, por encima) ni el cajón de la derecha.
    const bool editing = overlayOpen();
    const int right = drawerOpen() && !editing ? width() - drawerWidth() - 2 * kDrawerMargin : width();
    // Si junto a una tarjeta no cabe ni la barra, la tarjeta se abre debajo de ella: todo el ancho.
    const int left = right - m_leftInset >= PaneBar::kLeastWidth ? m_leftInset : 14;
    return QRect(left, 0, right - left, height());
}

void CorkPage::setLeftInset(int _edge)
{
    if (m_leftInset == _edge) {
        return;
    }
    m_leftInset = _edge;
    placeToolbar();
}

int CorkPage::barsBottom(int _left, int _right) const
{
    // La segunda barra solo cuenta si cae encima de lo que se quiere poner.
    const QRect more = m_moreBar->geometry();
    const bool crosses = !m_moreBar->isHidden() && more.left() < _right + kDrawerMargin && more.right() > _left - kDrawerMargin;
    return (crosses ? more : m_toolbar->geometry()).bottom() + 1;
}

int CorkPage::drawerWidth() const
{
    // Nunca más de lo que deja ver algo de corcho.
    return qBound(kDrawerMinWidth, m_drawerWidth, qMax(kDrawerMinWidth, qMin(kDrawerMaxWidth, width() - 220)));
}

void CorkPage::setDrawerWidth(int _width)
{
    const int before = drawerWidth();
    m_drawerWidth = qBound(kDrawerMinWidth, _width, kDrawerMaxWidth);
    m_drawerWidth = drawerWidth(); // al volver, responde enseguida aunque el ratón se haya pasado
    if (drawerWidth() != before) {
        placeToolbar();
        m_drawer->relayout();
    }
}

void CorkPage::drawerWidthChosen()
{
    QSettings().setValue(kDrawerWidthKey, drawerWidth());
}

QString CorkPage::drawerDocument() const
{
    if (drawerOpen()) {
        return m_drawer->shown();
    }
    return {};
}

void CorkPage::chooseDrawerDocument(const QString& _file)
{
    m_drawer->choose(_file);
}

QPair<QPixmap, QPoint> CorkPage::dragSheet(const QString& _file, int _page) const
{
    return m_drawer->sheetForDrag(_file, _page);
}

bool CorkPage::drawerOpen() const
{
    return m_drawer && m_drawer->property("abierto").toBool();
}

void CorkPage::setDrawerOpen(bool _open)
{
    if (drawerOpen() == _open) {
        return;
    }
    m_drawer->setProperty("abierto", _open);
    QSettings().setValue(kDrawerOpenKey, _open);
    if (_open) {
        m_drawer->freshen();
    }
    slideDrawer(_open);
}

QRect CorkPage::drawerRect() const
{
    // Centrado a lo alto, entre la barra de arriba y el círculo que lo abre y lo recoge, que se queda
    // siempre a la vista (el autor, 21-dic).
    const int left = width() - kDrawerMargin - drawerWidth();
    const int top = barsBottom(left, width()) + kDrawerMargin;
    const int bottom = height() - 2 * kDrawerMargin - drawerButtonSide();
    const int edge = std::max(top, height() - bottom);
    // En una ventana muy baja, todo lo que haya entre los dos aunque no quede al centro.
    const int room = height() - 2 * edge >= 320 ? height() - 2 * edge : bottom - top;
    const int h = std::min(room, std::max(320, int(height() * 0.82)));
    return QRect(left, std::clamp((height() - h) / 2, top, bottom - h), drawerWidth(), h);
}

void CorkPage::slideDrawer(bool _in)
{
    // Crece desde el círculo de la esquina y vuelve a él. El vidrio es translúcido: al moverse, el
    // corcho de abajo se volvería a pintar en cada cuadro. Mientras, debajo va una foto fija de lo que
    // recorre (60 fps).
    const QRect button(width() - kDrawerMargin - drawerButtonSide(), height() - kDrawerMargin - drawerButtonSide(),
                       drawerButtonSide(), drawerButtonSide());
    const bool editing = overlayOpen();
    if (!editing && !m_view->isHidden() && isVisible()) {
        if (!m_slideCover) {
            m_slideCover = new CorkDim(this);
            m_slideCover->setAttribute(Qt::WA_TransparentForMouseEvents);
        }
        constexpr int kRoom = 60; // el rebote y la sombra
        const QRect strip = (drawerRect() | button).adjusted(-kRoom, -kRoom, kRoom, kRoom) & rect();
        m_slideCover->setGeometry(strip);
        static_cast<CorkDim*>(m_slideCover)->setSnapshot(m_view->grab(QRect(m_view->mapFrom(this, strip.topLeft()), strip.size())));
        m_slideCover->show();
        m_slideCover->raise();
    }
    m_toolbar->raise();
    if (_in) {
        m_drawer->openFrom(button, drawerRect());
    } else {
        m_drawer->closeTo(button);
    }
    m_drawer->raise();
    m_drawerButton->raise(); // el mismo botón lo abre y lo recoge: nunca se va
    if (m_flight) {
        m_flight->raise();
    }
}

void CorkPage::drawerSettled()
{
    if (m_slideCover) {
        m_slideCover->hide();
        static_cast<CorkDim*>(m_slideCover)->setSnapshot({});
    }
    placeToolbar();
}

bool CorkPage::documentEditorOpen() const
{
    // Mientras se va con su fundido ya no cuenta como abierto.
    return m_documentEditor && m_editingSheet;
}

PageView* CorkPage::documentView() const
{
    return documentEditorOpen() ? m_documentEditor->view() : nullptr;
}

ComparePane* CorkPage::documentEditor() const
{
    return documentEditorOpen() ? m_documentEditor : nullptr;
}

void CorkPage::editDocument(CorkNote* _note)
{
    if (!_note || _note->kind() != CorkBoard::Kind::Page || !hasProject()) {
        return;
    }
    finishEditing();
    if (m_cropping) {
        setCropping(m_cropping, false);
    }
    if (m_deckOpen) {
        closeDeck();
    }
    ensureBackdrop();
    if (!m_documentEditor) {
        // El corcho se oscurece detrás y la hoja se abre encima, editable como en el editor, con
        // su widget (tipo de bloque, búsqueda, disquete) arriba.
        // Sin fondo (el autor, 21-dic: «elimina la ventana gris a los costados»): alrededor de las
        // hojas se ve el corcho. El fondo, transparente, solo recibe el clic que cierra.
        m_documentEditor = new ComparePane(this);
        m_documentEditor->view()->setSeeThrough(true);
        // El documento ocupa todo el ancho (su barra de desplazamiento va a la orilla de la
        // ventana); un clic fuera de las hojas, en el corcho, cierra.
        m_documentEditor->view()->viewport()->installEventFilter(this);
        connect(m_documentEditor->view(), &PageView::zoomChanged, this, [this] { placeDocumentEditor(); });
        connect(m_documentEditor, &ComparePane::closeRequested, this, [this] {
            QTimer::singleShot(0, this, [this] { closeDocument(); });
        });
        connect(m_documentEditor, &ComparePane::saved, this, [this](const QString& _file) {
            documentChanged(_file);
            emit documentSaved(_file);
        });
    }
    QString error;
    const QString file = _note->item().file;
    if (!m_documentEditor->open(m_project, file, m_documents->fontFor(m_documents->kind(file)), &error)) {
        emit errorOccurred(tr("No se pudo abrir el documento"), error);
        return;
    }
    connect(m_documentEditor->view()->writer()->document(), &QTextDocument::contentsChanged, this, &CorkPage::sheetTyped,
            Qt::UniqueConnection);
    m_editedPage = _note;
    m_editingSheet = true;
    // La hoja sale con la cara exacta que tiene en el corcho (chincheta, textura) y se vuelve la
    // página poco a poco: sin cambio de golpe al despegar (el autor, 21-dic: «le falta un merge»).
    const QPixmap pinned = pinnedLook(_note->id());
    m_toolbar->hide();
    m_moreBar->hide();
    if (drawerOpen()) {
        slideDrawer(false); // se recoge hacia la esquina
    }
    m_drawerButton->fade(false, 240); // nada se va de golpe (el autor, 21-dic)
    _note->setOpacity(0); // la foto del corcho, ya sin el papel que va a volar
    dimCork(true);
    m_documentEditor->setProperty("revelado", false);
    m_documentEditor->show();
    placeDocumentEditor();
    // Capas mientras vuela: el corcho, el documento (tapado del todo por el corcho oscurecido, que
    // es una foto fija opaca: así Qt no lo vuelve a pintar en cada cuadro del vuelo), el cajón que
    // se va y la hoja. Al llegar, el documento sube encima del oscurecido.
    m_documentEditor->raise();
    m_documentBackdrop->raise();
    m_drawer->raise();
    m_drawerButton->raise();
    m_documentEditor->bar()->show();
    m_documentEditor->bar()->place();
    // A la página que estaba clavada.
    auto view = m_documentEditor->view();
    const int page = _note->documentPage();
    view->showPage(page);
    QTimer::singleShot(0, view, [view, page] { view->showPage(page); });
    view->focusWriter();
    const QString id = _note->id();
    const QRectF start = noteRectOnPage(id);
    const QRectF end = view->pageRectOnScreen(page).translated(view->viewport()->mapTo(this, QPoint()));
    QPointer<ComparePane> editor = m_documentEditor;
    // Llega con la cara exacta de su página en el documento, pintada por el propio editor: así al
    // fundirse no se ven dos textos desfasados (la hoja plana del cajón se compone aparte).
    QImage pageLook = editorPageLook(page);
    if (pageLook.isNull()) {
        pageLook = sheetImage(file, page, qRound(qMax(start.width(), end.width()) * devicePixelRatioF()));
    }
    flySheet(id, pinned, pageLook,
             [start] { return start; },
             [this, editor, page] {
                 auto v = editor->view();
                 return v->pageRectOnScreen(page).translated(v->viewport()->mapTo(this, QPoint()));
             },
             [this, editor](qreal) {
                 // Ya en su lugar, el documento sube encima del oscurecido, debajo de la hoja (que
                 // aún lo tapa); su widget y su barra de desplazamiento llegan con un fundido. Al
                 // documento entero no se le pone fundido: Qt no puede pintar un área de
                 // desplazamiento dentro de un efecto y deja partes en blanco.
                 if (!editor || !m_editingSheet || editor->property("revelado").toBool()) {
                     return;
                 }
                 editor->setProperty("revelado", true);
                 editor->raise();
                 if (m_flight) {
                     m_flight->raise();
                 }
                 Motion::fadeIn(editor->bar(), 200);
                 Motion::fadeIn(editor->view()->verticalScrollBar(), 200);
             });
    emit documentEditorToggled();
}

void CorkPage::dimCork(bool _on)
{
    auto dim = static_cast<CorkDim*>(m_documentBackdrop);
    if (_on) {
        dim->setGeometry(rect());
        dim->setSnapshot(m_view->grab());
        dim->show();
    }
    auto animation = new SteadyAnimation(dim);
    animation->setDuration(_on ? 420 : 300);
    animation->setStartValue(dim->level());
    animation->setEndValue(_on ? 1.0 : 0.0);
    animation->setEasingCurve(QEasingCurve::InOutCubic);
    connect(animation, &QVariantAnimation::valueChanged, dim, [dim](const QVariant& _v) { dim->setLevel(_v.toReal()); });
    if (!_on) {
        connect(animation, &QVariantAnimation::finished, dim, [this, dim] {
            if (!overlayOpen()) {
                dim->hide();
            }
        });
    }
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

QRectF CorkPage::noteRectOnPage(const QString& _noteId) const
{
    auto found = const_cast<CorkPage*>(this)->note(_noteId);
    if (!found) {
        return {};
    }
    const QRectF scene = found->mapRectToScene(found->paper());
    return QRectF(m_view->mapFromScene(scene).boundingRect()).translated(m_view->viewport()->mapTo(this, QPoint()));
}

QImage CorkPage::sheetImage(const QString& _file, int _page, int _width) const
{
    const int width = qBound(64, _width, 1800);
    const QImage ink = m_documents->render(_file, _page, width);
    const QSizeF size = m_documents->pageSize(_file, _page);
    QImage sheet(QSize(width, qRound(width * size.height() / size.width())), QImage::Format_ARGB32_Premultiplied);
    sheet.fill(CorkDocuments::paper(_file));
    QPainter painter(&sheet);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (!ink.isNull()) {
        painter.drawImage(QRectF(QPointF(), QSizeF(sheet.size())), ink);
    }
    return sheet;
}

QImage CorkPage::editorPageLook(int _page) const
{
    if (!m_documentEditor) {
        return {};
    }
    auto view = m_documentEditor->view();
    const QRectF source = view->pageRectOnScreen(_page);
    if (source.isEmpty()) {
        return {};
    }
    const qreal ratio = devicePixelRatioF();
    QImage look((source.size() * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
    look.fill(CorkDocuments::paper(m_documentEditor->file()));
    QPainter painter(&look);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    // Lo pinta el propio editor (también lo que queda fuera de la ventana).
    view->render(&painter, QRectF(QPointF(), QSizeF(look.size())), source.toAlignedRect(), Qt::IgnoreAspectRatio);
    return look;
}

QPixmap CorkPage::pinnedLook(const QString& _noteId) const
{
    const QRectF place = noteRectOnPage(_noteId);
    if (place.isEmpty()) {
        return {};
    }
    // La hoja entera, también lo que queda fuera de la ventana: copiar solo lo visible y estirarlo a la
    // hoja completa la distorsionaba si estaba en la orilla (el autor, 21-dic).
    const QRect source = place.translated(-m_view->viewport()->mapTo(this, QPoint())).toAlignedRect();
    const qreal ratio = devicePixelRatioF();
    // Con la hoja muy cerca, más píxeles que la pantalla no se ven y cuestan.
    const qreal most = 2600.0 / std::max(source.width(), source.height());
    const qreal scale = std::min(ratio, most);
    QPixmap look((QSizeF(source.size()) * scale).toSize());
    look.fill(Qt::transparent);
    QPainter painter(&look);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    m_view->render(&painter, QRectF(QPointF(), QSizeF(look.size())), source, Qt::IgnoreAspectRatio);
    return look;
}

void CorkPage::flySheet(const QString& _noteId, const QPixmap& _start, const QImage& _end, const std::function<QRectF()>& _from,
                        const std::function<QRectF()>& _to, const std::function<void(qreal)>& _reveal)
{
    if (m_flight) {
        m_flight->deleteLater();
    }
    auto flight = new CorkFlight(this);
    m_flight = flight;
    QPixmap sheet = QPixmap::fromImage(_end);
    sheet.setDevicePixelRatio(1);
    QPixmap start = _start;
    start.setDevicePixelRatio(1);
    flight->setLooks(start, sheet);
    flight->setMix(start.isNull() ? 1.0 : 0.0);
    flight->setGeometry(rect());
    flight->setSheetRect(_from());
    flight->show();
    flight->raise();
    // El papel clavado no se ve mientras su copia vuela (si no, parecería que se duplica).
    if (auto pinned = note(_noteId)) {
        pinned->setOpacity(0);
    }
    // Dos tramos: el viaje (suave al salir y al llegar) y, ya en su lugar, el fundido con lo que
    // queda debajo (el documento abierto o el papel del corcho).
    auto travel = new SteadyAnimation(flight);
    travel->setDuration(460);
    travel->setStartValue(0.0);
    travel->setEndValue(1.0);
    travel->setEasingCurve(QEasingCurve::InOutCubic);
    QPointer<CorkFlight> guard = flight;
    connect(travel, &QVariantAnimation::valueChanged, flight, [guard, _from, _to](const QVariant& _t) {
        const qreal t = _t.toReal();
        const QRectF a = _from();
        const QRectF b = _to();
        if (!guard || a.isEmpty() || b.isEmpty()) {
            return;
        }
        // De una cara a la otra en el tramo de en medio del viaje, cuando ya va despegada.
        const qreal m = qBound(0.0, (t - 0.12) / 0.6, 1.0);
        guard->setMix(m * m * (3 - 2 * m));
        guard->setSheetRect(QRectF(a.topLeft() + (b.topLeft() - a.topLeft()) * t, a.size() + (b.size() - a.size()) * t));
    });
    connect(travel, &QVariantAnimation::finished, this, [this, guard, _noteId, _to, _reveal] {
        if (auto pinned = note(_noteId)) {
            pinned->setOpacity(1);
        }
        if (!guard) {
            if (_reveal) {
                _reveal(1.0);
            }
            return;
        }
        guard->setMix(1.0);
        guard->setSheetRect(_to());
        // Al final la hoja se desvanece sobre lo que queda debajo, ya entero y opaco: el papel del
        // corcho o el documento. Nunca las dos a medias (se transparentaría el corcho oscuro).
        const auto fadeOut = [this, guard, _to] {
            if (!guard) {
                return;
            }
            auto blend = new SteadyAnimation(guard);
            blend->setDuration(170);
            blend->setStartValue(0.0);
            blend->setEndValue(1.0);
            blend->setEasingCurve(QEasingCurve::InOutSine);
            connect(blend, &QVariantAnimation::valueChanged, guard, [guard, _to](const QVariant& _t) {
                const qreal t = _t.toReal();
                // AULA_PARPADEO_FORZAR: un cuadro en blanco a la mitad, para comprobar que las
                // pruebas de parpadeo sí lo ven.
                static const bool force = qEnvironmentVariableIsSet("AULA_PARPADEO_FORZAR");
                if (guard) {
                    const bool blank = force && t > 0.3 && t < 0.7;
                    guard->setBlank(blank);
                    guard->setSheetRect(_to(), blank ? 1.0 : 1.0 - t);
                }
            });
            connect(blend, &QVariantAnimation::finished, this, [this, guard] {
                if (guard) {
                    guard->deleteLater();
                }
                if (m_flight == guard) {
                    m_flight = nullptr;
                }
            });
            blend->start(QAbstractAnimation::DeleteWhenStopped);
        };
        if (!_reveal) {
            fadeOut();
            return;
        }
        // Primero aparece debajo lo que recibe la hoja (el documento, con su barra y su widget).
        auto reveal = new SteadyAnimation(guard);
        reveal->setDuration(150);
        reveal->setStartValue(0.0);
        reveal->setEndValue(1.0);
        reveal->setEasingCurve(QEasingCurve::OutCubic);
        connect(reveal, &QVariantAnimation::valueChanged, guard, [_reveal](const QVariant& _t) { _reveal(_t.toReal()); });
        connect(reveal, &QVariantAnimation::finished, guard, [_reveal, fadeOut] {
            _reveal(1.0);
            fadeOut();
        });
        reveal->start(QAbstractAnimation::DeleteWhenStopped);
    });
    travel->start(QAbstractAnimation::DeleteWhenStopped);
}

void CorkPage::placeDocumentEditor()
{
    if (m_deckOpen) {
        m_documentBackdrop->setGeometry(rect());
        m_deck->setGeometry(rect());
    }
    if (!documentEditorOpen()) {
        return;
    }
    m_documentBackdrop->setGeometry(rect());
    // Todo lo libre: la hoja al centro y su barra de desplazamiento pegada a la orilla derecha
    // (el autor, 21-dic). A los lados se ve el corcho; un clic ahí cierra (eventFilter).
    m_documentEditor->setGeometry(freeArea());
    m_documentEditor->bar()->place();
}

bool CorkPage::closeDocument()
{
    if (!documentEditorOpen()) {
        return true; // (o ya se está yendo con su fundido)
    }
    const QString file = m_documentEditor->file();
    // Todas sus hojas ya con lo último, antes de irse: la que regresa y sus copias quedan iguales a la vez.
    m_liveTimer->stop();
    freshenSheets(file);
    // De dónde sale la hoja de regreso: su página, si se ve; si no, la del centro.
    auto view = m_documentEditor->view();
    const QString id = m_editedPage ? m_editedPage->id() : QString();
    const int pinned = m_editedPage ? m_editedPage->documentPage() : view->pageAtCenter();
    const QRectF screen(view->viewport()->rect());
    const int page = view->pageRectOnScreen(pinned).intersects(screen) ? pinned : view->pageAtCenter();
    const QRectF from = view->pageRectOnScreen(page).translated(view->viewport()->mapTo(this, QPoint()));
    // Sale con la cara exacta de la página abierta (entera, aunque siga más abajo de la ventana).
    const QPixmap openLook = QPixmap::fromImage(editorPageLook(page));
    if (!m_documentEditor->close()) {
        emit errorOccurred(tr("No se pudo guardar el documento"),
                           tr("Sigue abierto para no perder lo escrito; se vuelve a intentar solo."));
        return false;
    }
    m_editingSheet = false;
    // El documento se va (la hoja que regresa lleva su página); su widget y su barra de
    // desplazamiento se desvanecen en su lugar, no desaparecen de golpe.
    Motion::fadeOutCopy(m_documentEditor->bar(), this, 180);
    Motion::fadeOutCopy(m_documentEditor->view()->verticalScrollBar(), this, 180);
    m_documentEditor->hide();
    dimCork(false);
    m_toolbar->show();
    if (drawerOpen()) {
        slideDrawer(true); // vuelve a crecer desde la esquina
    }
    m_drawerButton->fade(true, 240);
    m_editedPage = nullptr;
    documentChanged(file);
    if (!id.isEmpty() && !from.isEmpty()) {
        // De vuelta a su papel en el corcho.
        // Llega con la cara exacta del papel en el corcho (con chincheta), así al posarse no cambia.
        QImage landing;
        if (auto pinnedNote = note(id)) {
            pinnedNote->setOpacity(1);
            landing = pinnedLook(id).toImage();
            pinnedNote->setOpacity(0);
        }
        if (landing.isNull()) {
            landing = sheetImage(file, pinned, qRound(from.width() * devicePixelRatioF()));
        }
        flySheet(id, openLook, landing, [from] { return from; }, [this, id] { return noteRectOnPage(id); }, {});
    }
    refreshToolbar();
    m_view->setFocus();
    emit documentEditorToggled();
    return true;
}

bool CorkPage::eventFilter(QObject* _watched, QEvent* _event)
{
    if (m_barPapers.contains(_watched)) {
        const auto mouse = static_cast<QMouseEvent*>(_event);
        if (_event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) {
            m_pressedButton = static_cast<QToolButton*>(_watched);
            m_pressedAt = mouse->globalPosition();
            m_pickTimer->start();
        } else if (_event->type() == QEvent::MouseMove && m_pressedButton == _watched) {
            const qreal far = (mouse->globalPosition() - m_pressedAt).manhattanLength();
            if (far >= QApplication::startDragDistance()) {
                m_pressedAt = mouse->globalPosition();
                pickFromBar();
                return true;
            }
        } else if (_event->type() == QEvent::MouseButtonRelease) {
            m_pickTimer->stop();
            m_pressedButton = nullptr;
        }
        return QWidget::eventFilter(_watched, _event);
    }
    // Un clic en el corcho oscurecido termina de editar el documento.
    if (_watched == m_documentBackdrop && _event->type() == QEvent::MouseButtonPress) {
        QTimer::singleShot(0, this, [this] {
            closeDeck();
            closeDocument();
        });
        return true;
    }
    if (m_documentEditor && _watched == m_documentEditor->view()->viewport()
        && _event->type() == QEvent::MouseButtonPress) {
        auto view = m_documentEditor->view();
        const auto press = static_cast<QMouseEvent*>(_event);
        const QRectF sheets = view->isPdf()
            ? view->pageRectOnScreen(view->sheetAt(view->mapToScene(press->position().toPoint()).y()))
            : QRectF(view->mapFromScene(view->writer()->sceneBoundingRect()).boundingRect());
        if (!sheets.contains(press->position())) {
            QTimer::singleShot(0, this, [this] { closeDocument(); });
            return true;
        }
    }
    return QWidget::eventFilter(_watched, _event);
}
