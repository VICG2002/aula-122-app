#include "glass_panel.h"
#include "menus.h"

#include "steady_animation.h"

#include "theme/desk.h"
#include "theme/glass.h"
#include "theme/motion.h"
#include "theme/theme.h"
#include "theme/widgets.h"

#include <QAbstractScrollArea>
#include <QApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QVariantAnimation>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

using namespace Menus; // tiempos y márgenes

/** Aire alrededor mientras se mueve: el resorte se pasa un poco y no debe cortarse. */
constexpr int kRoom = 10;
constexpr int kSheetWidth = 1360;
/** Lo que se oscurece lo de atrás de una pantalla completa (0 a 255). */
constexpr int kDim = 64;
constexpr auto kIconClose = u8"\U000f0156";

/** Un resorte: llega con un rebote apenas visible (rigidez 330, freno 29, en 0,42 s). */
qreal spring(qreal _t)
{
    const qreal w = 18.17, z = 0.798, s = _t * 0.42;
    const qreal wd = w * std::sqrt(1 - z * z);
    return _t >= 1 ? 1 : 1 - std::exp(-z * w * s) * (std::cos(wd * s) + z * w / wd * std::sin(wd * s));
}

qreal ramp(qreal _a, qreal _b, qreal _x)
{
    const qreal t = std::clamp((_x - _a) / (_b - _a), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

} // namespace

// ---------------------------------------------------------------- GlassPanel

GlassPanel::GlassPanel(QWidget* _parent, qreal _radius)
    : QWidget(_parent)
    , m_content(new QWidget(this))
    , m_animation(new SteadyAnimation(this))
    , m_radius(_radius)
{
    hide();
    m_skin = GlassSkin::install(this, _radius);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    connect(m_animation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& _value) { step(_value.toReal()); });
    connect(m_animation, &QVariantAnimation::finished, this, &GlassPanel::arrive);
}

void GlassPanel::setRole(Menus::Role _role, const std::function<void()>& _leave)
{
    m_role = _role;
    m_leave = _leave;
}

void GlassPanel::leave()
{
    if (m_leave) {
        m_leave();
    }
}

bool GlassPanel::isMoving() const
{
    return m_move != Move::None;
}

void GlassPanel::settleLayouts()
{
    // Un acomodo puede pedir otro (los textos miden su alto según el ancho que les toca).
    for (int i = 0; i < 6; ++i) {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    }
}

void GlassPanel::settleLayouts(QWidget* _root)
{
    settleLayouts();
    // Lo que una pantalla deja para «cuando ya esté acomodada» (el título del proyecto, que se achica hasta caber): la foto lo
    // llevaba de otro tamaño y al llegar brincaba.
    for (auto page : _root->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        if (page->isVisibleTo(_root)) {
            QCoreApplication::sendPostedEvents(page, QEvent::MetaCall);
        }
    }
    // Una barra que ya no hace falta salía en la foto, encima de la orilla, y al llegar se iba de golpe.
    const auto areas = _root->findChildren<QAbstractScrollArea*>();
    for (int i = 0; i < 2; ++i) { // quitarla cambia el ancho, y el ancho puede pedir otra
        for (auto area : areas) {
            if (area->isVisibleTo(_root)) {
                QCoreApplication::sendPostedEvents(area, QEvent::MetaCall);
            }
        }
        settleLayouts();
    }
}

QPixmap GlassPanel::photo()
{
    if (m_content->size().isEmpty()) {
        return {};
    }
    // Con todo ya acomodado: los cuadros de texto se miden al mostrarse.
    const bool hidden = m_content->isHidden();
    if (hidden && isVisible()) {
        m_content->show();
    }
    settleLayouts(m_content);
    // Solo lo que va escrito, sobre nada: `grab()` lo ponía sobre el fondo liso de la paleta, y durante
    // toda la animación se veía un cuadrado opaco en vez del vidrio (el autor, 21-dic).
    const qreal ratio = devicePixelRatioF();
    QPixmap picture(m_content->size() * ratio);
    picture.setDevicePixelRatio(ratio);
    picture.fill(Qt::transparent);
    {
        QPainter p(&picture);
        m_content->render(&p, QPoint(), QRegion(), QWidget::DrawChildren);
    }
    if (hidden) {
        m_content->hide();
    }
    return picture;
}

void GlassPanel::occupy(const QRect& _area)
{
    if (geometry() != _area) {
        setGeometry(_area);
        if (backdrop) {
            m_skin->setBackdrop(backdrop(_area));
        }
    } else if (backdrop && m_skin->isEmpty()) {
        m_skin->setBackdrop(backdrop(_area));
    }
    m_content->setGeometry(QRect(m_final.topLeft() - _area.topLeft(), m_final.size()));
}

void GlassPanel::refreshBackdrop()
{
    if (backdrop && !size().isEmpty()) {
        m_skin->setBackdrop(backdrop(geometry()));
    }
}

void GlassPanel::openFrom(const QRect& _origin, const QRect& _final)
{
    const QRectF from = m_move == Move::Closing ? m_now : QRectF(_origin);
    m_animation->stop();
    m_open = true;
    m_final = _final;
    m_before = {};
    Keeper::instance()->entering(this);
    if (!parentWidget() || !parentWidget()->isVisible()) {
        place(_final);
        show();
        m_content->show();
        return;
    }
    m_now = from;
    occupy((from.toAlignedRect() | _final).adjusted(-kRoom, -kRoom, kRoom, kRoom));
    m_skin->setShape(from.translated(-pos()), std::min({ m_radius, from.width() / 2, from.height() / 2 }));
    show();
    raise();
    m_after = photo();
    m_content->hide();
    m_move = Move::Opening;
    run(from, _final, kOpenMs);
}

void GlassPanel::closeTo(const QRect& _origin)
{
    if (!m_open) {
        return;
    }
    if (m_move == Move::None) {
        m_after = photo();
    }
    m_animation->stop();
    m_open = false;
    m_before = {};
    Keeper::instance()->leaving(this);
    emit closing();
    if (!isVisible()) {
        hideNow();
        return;
    }
    const QRectF from = m_move == Move::None ? QRectF(m_final) : m_now;
    m_content->hide();
    m_move = Move::Closing;
    m_now = from;
    occupy((from.toAlignedRect() | _origin | m_final).adjusted(-kRoom, -kRoom, kRoom, kRoom));
    m_skin->setShape(from.translated(-pos()));
    run(from, _origin, kCloseMs);
}

void GlassPanel::changeTo(const QRect& _final, const QPixmap& _before)
{
    if (!m_open || !isVisible()) {
        place(_final);
        return;
    }
    const QRectF from = m_move == Move::None ? QRectF(m_final) : m_now;
    m_animation->stop();
    m_beforeRect = m_final;
    m_before = _before;
    m_final = _final;
    m_now = from;
    occupy((from.toAlignedRect() | _final | m_beforeRect).adjusted(-kRoom, -kRoom, kRoom, kRoom));
    m_skin->setShape(from.translated(-pos()));
    m_after = photo();
    m_content->hide();
    m_move = Move::Changing;
    run(from, _final, kChangeMs);
}

void GlassPanel::place(const QRect& _final)
{
    m_final = _final;
    if (m_move != Move::None && m_move != Move::Closing) {
        m_animation->stop();
        m_move = Move::None;
        m_before = m_after = {};
        m_content->show();
    } else if (m_move == Move::Closing) {
        return;
    }
    m_now = _final;
    m_skin->setShape({});
    occupy(_final);
}

void GlassPanel::hideNow()
{
    m_animation->stop();
    const bool was = isVisible() || m_open;
    m_move = Move::None;
    if (std::exchange(m_open, false)) {
        Keeper::instance()->leaving(this);
    }
    m_before = m_after = {};
    hide();
    if (was) {
        emit closed();
    }
}

void GlassPanel::run(const QRectF& _from, const QRectF& _to, int _ms)
{
    m_from = _from;
    m_to = _to;
    m_t = 0;
    m_animation->setDuration(_ms);
    m_animation->start();
}

void GlassPanel::step(qreal _t)
{
    if (m_move == Move::None) {
        return;
    }
    m_t = _t;
    const qreal p = m_move == Move::Closing ? 1 - std::pow(1 - std::pow(_t, 1.35), 3) : spring(_t);
    const auto mix = [p](qreal _a, qreal _b) { return _a + (_b - _a) * p; };
    m_now = QRectF(QPointF(mix(m_from.left(), m_to.left()), mix(m_from.top(), m_to.top())),
                   QPointF(mix(m_from.right(), m_to.right()), mix(m_from.bottom(), m_to.bottom())));
    // Lo que no cabe en el aire de alrededor no se pinta: que no se pase.
    m_now &= QRectF(geometry());
    m_skin->setShape(m_now.translated(-pos()), std::min({ m_radius, m_now.width() / 2, m_now.height() / 2 }));
    m_skin->setOpacity(m_move == Move::Opening ? ramp(0, 0.12, _t) : m_move == Move::Closing ? 1 - ramp(0.55, 1, _t) : 1);
    update();
    emit progressed(m_move == Move::Opening ? std::clamp(p, 0.0, 1.0) : m_move == Move::Closing ? 1 - p : 1.0);
}

void GlassPanel::arrive()
{
    const Move move = m_move;
    if (move == Move::None) {
        return;
    }
    m_skin->setOpacity(1);
    if (move == Move::Closing) {
        hideNow();
        return;
    }
    m_move = Move::None;
    m_now = m_final;
    m_skin->setShape({});
    occupy(m_final);
    m_content->show();
    m_before = m_after = {};
    update();
    if (move == Move::Opening) {
        emit progressed(1.0);
        emit opened();
    }
}

void GlassPanel::paintEvent(QPaintEvent*)
{
    if (m_move == Move::None) {
        return;
    }
    QPainter p(this);
    p.setRenderHint(Motion::kExactCopy);
    p.setClipRect(m_now.translated(-pos()).adjusted(1, 1, -1, -1));
    const auto draw = [&](const QPixmap& _picture, const QPoint& _at, qreal _opacity) {
        if (!_picture.isNull() && _opacity > 0.01) {
            p.setOpacity(_opacity);
            p.drawPixmap(_at - pos(), _picture);
        }
    };
    switch (m_move) {
    case Move::Opening:
        draw(m_after, m_final.topLeft(), ramp(0.22, 0.7, m_t));
        break;
    case Move::Closing:
        draw(m_after, m_final.topLeft(), 1 - ramp(0, 0.42, m_t));
        break;
    default:
        draw(m_before, m_beforeRect.topLeft(), 1 - ramp(0, 0.4, m_t));
        draw(m_after, m_final.topLeft(), ramp(0.2, 0.75, m_t));
        break;
    }
}

void GlassPanel::resizeEvent(QResizeEvent* _event)
{
    QWidget::resizeEvent(_event);
    if (m_move == Move::None) {
        // Al mostrarse llega el tamaño de toda la zona del vuelo, más grande que el vidrio: con ese ancho se
        // retrataba lo de adentro y al llegar se encogía (el autor, 22-dic: «se reacomodan un poco»).
        m_content->setGeometry(m_final.isEmpty() ? rect() : QRect(m_final.topLeft() - pos(), m_final.size()));
    }
}

// ---------------------------------------------------------------- GlassCard

GlassCard::GlassCard(QWidget* _parent)
    : GlassPanel(_parent, Widgets::kPanelRadius)
{
    setRole(Role::Card, [this] { dismiss(); });
}

QRect GlassCard::anchorRect() const
{
    if (m_anchor && m_anchor->isVisible()) {
        // Crece a la altura de su botón, pero ya fuera de la cápsula: nunca le pasa por encima.
        const QRect button(m_anchor->mapTo(parentWidget(), QPoint()), m_anchor->size());
        return QRect(std::max(button.left(), finalRect().left()), button.top(), button.width(), button.height());
    }
    const QPoint center = finalRect().center();
    return QRect(center - QPoint(20, 20), QSize(40, 40));
}

int GlassCard::wantedHeight(int _width)
{
    auto layout = content()->layout();
    if (!layout) {
        return 0;
    }
    layout->invalidate();
    layout->activate();
    return layout->hasHeightForWidth() ? layout->totalHeightForWidth(_width) : layout->totalSizeHint().height();
}

void GlassCard::open(const QRect& _final)
{
    openFrom(anchorRect(), _final);
}

void GlassCard::dismiss()
{
    closeTo(anchorRect());
}

// ---------------------------------------------------------------- PageSheet

PageSheet::PageSheet(QWidget* _parent)
    : QWidget(_parent)
{
    hide();
    setObjectName("hojaCompleta");
    setAttribute(Qt::WA_OpaquePaintEvent);
    m_panel = new GlassPanel(this, Widgets::kPanelRadius);
    m_panel->setObjectName("vidrioCompleto");
    GlassSkin::of(m_panel)->setDense(true);
    m_panel->setRole(Role::Screen, [this] { emit closeRequested(); });
    m_panel->backdrop = [this](const QRect& _area) {
        const qreal ratio = devicePixelRatioF();
        QImage image((QSizeF(_area.size()) * ratio).toSize(), QImage::Format_RGB32);
        image.setDevicePixelRatio(ratio);
        QPainter p(&image);
        p.translate(-_area.topLeft());
        paintBehind(&p, _area, 1);
        return image;
    };
    m_title = new QLabel;
    m_title->setObjectName("tituloCompleto");
    m_close = new QToolButton;
    m_close->setObjectName("cerrarCompleto");
    m_close->setText(QString::fromUtf8(kIconClose));
    m_close->setToolTip(tr("Cerrar (Esc)"));
    m_close->setCursor(Qt::PointingHandCursor);
    m_close->setFocusPolicy(Qt::NoFocus);
    m_header = new QHBoxLayout;
    m_header->setContentsMargins(42, 26, 26, 14);
    m_header->addWidget(m_title, 1);
    m_header->addWidget(m_close);
    m_body = new QVBoxLayout(m_panel->content());
    m_body->setContentsMargins({});
    m_body->setSpacing(0);
    m_body->addLayout(m_header);
    connect(m_close, &QToolButton::clicked, this, &PageSheet::closeRequested);
    connect(m_panel, &GlassPanel::progressed, this, [this](qreal _progress) {
        m_progress = _progress;
        update();
    });
    connect(m_panel, &GlassPanel::closed, this, [this] {
        if (!m_open) {
            hide();
            m_blend->stop();
            m_behind = m_before = {};
        }
    });
    m_blend = new SteadyAnimation(this);
    m_blend->setDuration(kBlendMs);
    m_blend->setStartValue(1.0);
    m_blend->setEndValue(0.0);
    connect(m_blend, &QVariantAnimation::valueChanged, this, [this](const QVariant& _v) {
        m_beforeOpacity = _v.toReal();
        update();
    });
    connect(m_blend, &QVariantAnimation::finished, this, [this] { m_before = {}; });
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &PageSheet::style);
    connect(Theme::instance(), &Theme::changed, this, &PageSheet::style);
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, &PageSheet::style);
    style();
}

void PageSheet::style()
{
    m_panel->content()->setStyleSheet(Glass::styleSheet());
    m_title->setFont(Theme::formTitleFont());
    m_title->setStyleSheet(QStringLiteral("color: %1;").arg(Glass::css(Glass::ink())));
    // Del tamaño de los demás botones, el que se eligió en Ajustes.
    const int side = Widgets::px(42);
    m_close->setFixedSize(side, side);
    m_close->setFont(Theme::iconFont(Widgets::px(22)));
    m_close->setStyleSheet(QStringLiteral("QToolButton { border: none; background: transparent; color: %1; border-radius: %3px; }"
                                          "QToolButton:hover { background: %2; }")
                               .arg(Glass::css(Glass::ink()), Glass::css(Glass::hover()))
                               .arg(side / 2));
}

void PageSheet::setLeftInset(int _inset)
{
    m_inset = _inset;
    if (m_open) {
        arrange();
        m_panel->place(panelRect());
    }
}

bool PageSheet::adopt(QWidget* _page)
{
    if (m_open || isVisible() || _page == m_page) {
        return false;
    }
    add(_page);
    setGeometry(parentWidget()->rect());
    const QPointer<QWidget> before = std::exchange(m_page, _page); // el ancho depende de la página
    const QSize size = panelRect().size();
    m_page = before;
    const int side = sideMargin(size.width());
    _page->resize(std::max(100, size.width() - 2 * side), std::max(100, size.height() - 80));
    return true;
}

void PageSheet::warmUp(QWidget* _page)
{
    if (!adopt(_page)) {
        return;
    }
    const qreal ratio = devicePixelRatioF();
    QPixmap nowhere(_page->size() * ratio);
    nowhere.setDevicePixelRatio(ratio);
    nowhere.fill(Qt::transparent);
    QPainter p(&nowhere);
    _page->render(&p, QPoint(), QRegion(), QWidget::DrawChildren);
}

QRect PageSheet::panelRect() const
{
    const int room = std::max(200, width() - m_inset - kMargin);
    const int wanted = m_page ? m_page->property("anchoIdeal").toInt() : 0;
    const int w = std::min(room, wanted > 0 ? wanted : kSheetWidth);
    const int x = m_inset + (room - w) / 2;
    // Los tres botones de la ventana van arriba a la izquierda, sobre lo que haya: el vidrio empieza debajo.
    const int top = x < kWindowButtons ? 36 : kMargin;
    const int tall = std::max(200, height() - top - kMargin);
    const int most = m_page ? m_page->property("altoIdeal").toInt() : 0;
    if (most > 0 && tall > most) {
        return QRect(x, (height() - most) / 2, w, most);
    }
    return QRect(x, top, w, tall);
}

void PageSheet::setIdealSize(QWidget* _page, int _width, int _height)
{
    _page->setProperty("anchoIdeal", _width);
    _page->setProperty("altoIdeal", _height);
}

void PageSheet::arrange()
{
    const int side = sideMargin(panelRect().width());
    m_header->setContentsMargins(side, side == 42 ? 26 : 18, side - 16, 14);
}

void PageSheet::add(QWidget* _page)
{
    if (_page->parentWidget() != m_panel->content()) {
        _page->hide();
        m_body->addWidget(_page, 1);
    }
}

void PageSheet::present(QWidget* _page, const QString& _title, const QRect& _origin, const QPixmap& _behind)
{
    add(_page);
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    if (m_open) {
        // De una página a otra: el vidrio se queda y lo de adentro se funde.
        if (_page != m_page) {
            const QPixmap before = m_panel->photo();
            if (m_page) {
                m_page->hide();
            }
            m_page = _page;
            m_page->show();
            arrange();
            m_title->setText(_title);
            m_panel->changeTo(panelRect(), before);
        }
        m_title->setText(_title);
        return;
    }
    if (m_page && m_page != _page) {
        m_page->hide();
    }
    m_open = true;
    m_page = _page;
    arrange();
    m_page->show();
    m_title->setText(_title);
    setBehind(_behind, false);
    m_progress = 0;
    setGeometry(parentWidget()->rect());
    show();
    raise();
    m_panel->openFrom(_origin, panelRect());
}

void PageSheet::dismiss(const QRect& _origin, const QPixmap& _behind)
{
    if (!m_open) {
        return;
    }
    m_open = false;
    setBehind(_behind, true); // si cambió mientras tanto, se funde
    setAttribute(Qt::WA_TransparentForMouseEvents);
    if (!isVisible() || _behind.isNull()) {
        hideNow();
        return;
    }
    m_panel->closeTo(_origin);
}

void PageSheet::hideNow()
{
    m_open = false;
    m_blend->stop();
    m_behind = m_before = {};
    m_panel->hideNow();
    hide();
}

void PageSheet::setBehind(const QPixmap& _behind, bool _fade)
{
    m_blend->stop();
    m_before = _fade && isVisible() && m_behind.size() == _behind.size() ? m_behind : QPixmap();
    m_behind = _behind;
    m_beforeOpacity = 1;
    if (!m_before.isNull()) {
        m_blend->start();
    }
    update();
}

void PageSheet::refreshBehind()
{
    if (!m_open || !lookBehind) {
        return;
    }
    if (const QPixmap now = lookBehind(); !now.isNull()) {
        setBehind(now, true);
        m_panel->refreshBackdrop();
    }
}

void PageSheet::paintBehind(QPainter* _painter, const QRect& _area, qreal _dim) const
{
    if (m_behind.isNull()) {
        Desk::instance()->paint(_painter, this, _area);
    } else {
        const qreal ratio = m_behind.devicePixelRatio();
        const QSizeF size = m_behind.deviceIndependentSize();
        // Si la ventana cambió de tamaño y no se pudo volver a retratar: centrada, como las hojas.
        const QPoint at(qRound((width() - size.width()) / 2), 0);
        const QRect there = QRect(at, size.toSize());
        if (!there.contains(_area)) {
            Desk::instance()->paint(_painter, this, _area);
        }
        const QRect part = _area & there;
        _painter->setRenderHint(Motion::kExactCopy);
        const auto put = [&](const QPixmap& _picture) {
            _painter->drawPixmap(QRectF(part), _picture, QRectF(QPointF(part.topLeft() - at) * ratio, QSizeF(part.size()) * ratio));
        };
        if (!part.isEmpty()) {
            put(m_behind);
            if (!m_before.isNull() && m_beforeOpacity > 0.004) {
                _painter->setOpacity(m_beforeOpacity);
                put(m_before);
                _painter->setOpacity(1);
            }
        }
    }
    if (_dim > 0.004) {
        _painter->fillRect(_area, QColor(8, 9, 14, qRound(kDim * _dim)));
    }
}

void PageSheet::paintEvent(QPaintEvent* _event)
{
    QPainter p(this);
    for (const QRect& part : _event->region()) {
        paintBehind(&p, part, m_progress);
    }
}

void PageSheet::resizeEvent(QResizeEvent* _event)
{
    QWidget::resizeEvent(_event);
    if (m_open) {
        if (_event->oldSize().isValid() && isVisible() && lookBehind) {
            if (const QPixmap now = lookBehind(); !now.isNull()) {
                setBehind(now, false);
            }
        }
        arrange();
        m_panel->place(panelRect());
        m_panel->refreshBackdrop();
    }
}

void PageSheet::mousePressEvent(QMouseEvent* _event)
{
    if (m_open && _event->button() == Qt::LeftButton && !m_panel->geometry().contains(_event->pos())) {
        emit closeRequested();
    }
}

// ---------------------------------------------------------------- GlassButton

GlassButton::GlassButton(QWidget* _parent, int _side)
    : QToolButton(_parent)
{
    setFixedSize(_side, _side);
    setIconSize(QSize(_side - 12, _side - 12));
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    GlassSkin::install(this, _side / 2.0)->setVivid(true);
}

void GlassButton::setGlyph(const char* _glyph, int _size)
{
    m_glyph = _glyph;
    m_glyphSize = _size;
    update();
}

void GlassButton::setSide(int _side)
{
    if (width() == _side) {
        return;
    }
    setFixedSize(_side, _side);
    setIconSize(QSize(_side - 12, _side - 12));
    GlassSkin::of(this)->setRadius(_side / 2.0);
}

void GlassButton::fade(bool _shown, int _ms)
{
    if (m_shown == _shown && (_ms > 0 || !m_fade || m_fade->state() != QAbstractAnimation::Running)) {
        if (isHidden() == _shown && !(m_fade && m_fade->state() == QAbstractAnimation::Running)) {
            setVisible(_shown);
        }
        return;
    }
    m_shown = _shown;
    const auto put = [this](qreal _opacity) {
        m_opacity = _opacity;
        GlassSkin::of(this)->setOpacity(_opacity);
        update();
    };
    if (!m_fade) {
        m_fade = new SteadyAnimation(this);
        connect(m_fade, &QVariantAnimation::valueChanged, this, [put](const QVariant& _v) { put(_v.toReal()); });
        connect(m_fade, &QVariantAnimation::finished, this, [this] { setVisible(m_shown); });
    }
    m_fade->stop();
    if (_ms <= 0 || !parentWidget()->isVisible()) {
        put(_shown ? 1 : 0);
        setVisible(_shown);
        return;
    }
    if (isHidden()) {
        put(0);
        show();
    }
    m_fade->setDuration(_ms);
    m_fade->setStartValue(m_opacity);
    m_fade->setEndValue(_shown ? 1.0 : 0.0);
    m_fade->start();
}

void GlassButton::enterEvent(QEnterEvent* _event)
{
    QToolButton::enterEvent(_event);
    update();
}

void GlassButton::leaveEvent(QEvent* _event)
{
    QToolButton::leaveEvent(_event);
    update();
}

void GlassButton::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    p.setOpacity(m_opacity);
    if (isDown() || isChecked() || underMouse()) {
        p.setPen(Qt::NoPen);
        p.setBrush(isDown() || isChecked() ? Glass::on() : Glass::hover());
        p.drawEllipse(QRectF(rect()).adjusted(4, 4, -4, -4));
    }
    if (m_glyph) {
        p.setFont(Theme::iconFont(m_glyphSize));
        p.setPen(Glass::ink());
        p.drawText(rect(), Qt::AlignCenter, QString::fromUtf8(m_glyph));
    } else {
        const QRect at((width() - iconSize().width()) / 2, (height() - iconSize().height()) / 2,
                       iconSize().width(), iconSize().height());
        icon().paint(&p, at);
    }
}
