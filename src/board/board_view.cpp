#include "board_view.h"
#include "theme/steady_animation.h"
#include "theme/turns.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

static constexpr int kSettleMs = 140;

BoardView::BoardView(QGraphicsScene* _scene, QWidget* _parent)
    : QGraphicsView(_scene, _parent)
    , m_edge(new QTimer(this))
    , m_settle(new QTimer(this))
{
    setFrameShape(QFrame::NoFrame);
    setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
    setTransformationAnchor(QGraphicsView::NoAnchor);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setDragMode(QGraphicsView::NoDrag);
    setMouseTracking(true);
    // La mesa cubre todo: sin esto Qt llenaba antes la vista entera de un color liso en cada
    // cuadro (15 % de lo que costaba pintar con muchas fotos).
    viewport()->setAutoFillBackground(false);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    setOptimizationFlags(QGraphicsView::DontSavePainterState | QGraphicsView::DontAdjustForAntialiasing);
    m_edge->setInterval(8);
    m_edge->setTimerType(Qt::PreciseTimer);
    connect(m_edge, &QTimer::timeout, this, [this] {
        // Cuanto más cerca de la orilla (o más afuera), más rápido.
        const auto push = [](int _at, int _size) {
            constexpr int kEdge = 26;
            const int over = _at < kEdge ? _at - kEdge : _at > _size - kEdge ? _at - (_size - kEdge) : 0;
            return std::clamp(over / 5, -10, 10);
        };
        const QPoint by(push(m_marquee.at.x(), viewport()->width()), push(m_marquee.at.y(), viewport()->height()));
        if (!by.isNull() && m_marquee.moved) {
            panBy(-by);
        }
    });
    m_settle->setSingleShot(true);
    connect(m_settle, &QTimer::timeout, this, [this] {
        m_settled = true;
        viewport()->update();
        settledDown();
    });
}

void BoardView::applyTransform()
{
    setTransform(QTransform::fromScale(m_zoom * m_base, m_zoom * m_base));
}

void BoardView::setBaseScale(qreal _base)
{
    if (_base > 0 && !qFuzzyCompare(_base, m_base)) {
        m_base = _base;
        applyTransform();
        zoomChanged();
        unsettle();
    }
}

void BoardView::setZoom(qreal _zoom, const QPoint& _anchor)
{
    _zoom = std::clamp(_zoom, minZoom(), maxZoom());
    if (qFuzzyCompare(_zoom, m_zoom)) {
        return;
    }
    const QPointF anchored = mapToScene(_anchor);
    ++m_generation;
    m_zoom = _zoom;
    applyTransform();
    zoomChanged();
    const QPoint moved = mapFromScene(anchored) - _anchor;
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + moved.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() + moved.y());
    unsettle();
}

void BoardView::setView(const QPointF& _center, qreal _zoom)
{
    ++m_generation;
    m_zoom = std::clamp(_zoom, minZoom(), maxZoom());
    applyTransform();
    zoomChanged();
    centerOn(_center);
    unsettle();
}

void BoardView::travelTo(const QPointF& _center, qreal _zoom)
{
    if (m_travel) {
        m_travel->stop();
    }
    const QPointF from = center();
    const qreal fromZoom = m_zoom;
    const qreal to = std::clamp(_zoom, minZoom(), maxZoom());
    if (!isVisible()) {
        setView(_center, to);
        return;
    }
    const qreal far = std::min({ fromZoom, to, 1.0 }) * 0.6;
    const bool longTrip = QLineF(from, _center).length() * std::min(fromZoom, to) * m_base > viewport()->width();
    auto travel = new SteadyAnimation(this);
    travel->setDuration(longTrip ? 520 : 320);
    travel->setStartValue(0.0);
    travel->setEndValue(1.0);
    travel->setEasingCurve(QEasingCurve::InOutCubic);
    connect(travel, &QVariantAnimation::valueChanged, this, [=, this](const QVariant& _value) {
        const qreal t = _value.toReal();
        qreal zoom = std::exp(std::log(fromZoom) * (1 - t) + std::log(to) * t);
        if (longTrip) {
            // Una curva que baja al zoom lejano a la mitad del camino.
            const qreal dip = 4 * t * (1 - t);
            zoom = std::exp(std::log(zoom) * (1 - dip) + std::log(far) * dip);
        }
        setView(from + (_center - from) * t, zoom);
    });
    m_travel = travel;
    travel->start(QAbstractAnimation::DeleteWhenStopped);
}

void BoardView::panBy(const QPoint& _delta)
{
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - _delta.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() - _delta.y());
}

void BoardView::unsettle()
{
    m_settled = false;
    m_settle->start(kSettleMs);
    Turns::moving(); // lo de segundo plano cede
}

void BoardView::settleNow()
{
    if (!m_settled) {
        m_settle->start(0);
    }
}

qreal BoardView::renderScale(qreal _deviceScale) const
{
    if (m_settled) {
        return _deviceScale;
    }
    // Escalones de √2: la imagen nunca se encoge más de 1.41 veces (se sigue leyendo nítida) y
    // se rehace solo al cruzar uno.
    const int step = int(std::ceil(std::log2(qMax(0.01, _deviceScale)) * 2 - 1e-6));
    return std::exp2(step / 2.0);
}

namespace {
/**
 * Al píxel entero, siempre hacia el mismo lado: un papel se pinta por franjas y en cada una su lugar se cuenta desde otro renglón.
 * std::round, a medio píxel justo, sube los positivos y baja los negativos: la misma hoja quedaba corrida un punto entre franjas.
 */
qreal whole(qreal _v)
{
    return std::floor(_v + 0.5 + 1.0 / 1024);
}
} // namespace

void BoardView::drawLook(QPainter* _painter, const QRectF& _area, const QPixmap& _look,
                         qreal _lookScale, qreal _deviceScale, qreal _ratio, bool _smooth, const QRectF& _body)
{
    drawLook(_painter, _area, _look.toImage(), _lookScale, _deviceScale, _ratio, _smooth, _body); // la misma imagen, sin copiarla
}

void BoardView::drawLook(QPainter* _painter, const QRectF& _area, const QImage& _look, qreal _lookScale, qreal _deviceScale,
                         qreal _ratio, bool _smooth, const QRectF& _body, qreal _edge)
{
    const QTransform world = _painter->worldTransform();
    const QRectF source(QPointF(), QSizeF(_look.size()));
    if (std::abs(_lookScale / _deviceScale - 1.0) < 0.002 && world.type() <= QTransform::TxScale) {
        // A la medida exacta: píxel a píxel, alineada a la pantalla (nítida).
        _painter->save();
        _painter->resetTransform();
        _painter->setRenderHint(QPainter::SmoothPixmapTransform); // copia tres veces más rápido: Motion::kExactCopy
        const QPointF at = world.map(_area.topLeft());
        // Sin copiar la imagen (copiarla en cada cuadro costaba): el destino mide sus píxeles
        // entre la densidad de la pantalla.
        const QPointF snapped(whole(at.x() * _ratio) / _ratio, whole(at.y() * _ratio) / _ratio);
        _painter->drawImage(QRectF(snapped, QSizeF(_look.size()) / _ratio), _look, source);
        _painter->restore();
        return;
    }
    // De cerca la sombra mide muchos píxeles y sin suavizar no se le nota nada: solo de lejos.
    const bool close = !_body.isEmpty() && world.mapRect(_body).width() * _ratio > 420;
    if (_smooth || close || _body.isEmpty() || world.type() > QTransform::TxScale) {
        _painter->setRenderHint(QPainter::SmoothPixmapTransform, _smooth);
        _painter->drawImage(_area, _look, source);
        return;
    }
    // Cinco pedazos en píxeles enteros (así no se notan las uniones): el papel, rápido; su sombra y su orilla (dos
    // píxeles hacia adentro), suavizadas. La orilla en píxeles enteros tapaba y destapaba la sombra al hacer zoom.
    const auto snap = [_ratio](qreal _v) { return whole(_v * _ratio) / _ratio; };
    const QRectF all = world.mapRect(_area), in = world.mapRect(_body).adjusted(_edge, _edge, -_edge, -_edge);
    if (in.width() < 1 || in.height() < 1) {
        _painter->setRenderHint(QPainter::SmoothPixmapTransform);
        _painter->drawImage(_area, _look, source);
        return;
    }
    const QRectF out(QPointF(snap(all.left()), snap(all.top())), QPointF(snap(all.right()), snap(all.bottom())));
    const QRectF body(QPointF(snap(in.left()), snap(in.top())), QPointF(snap(in.right()), snap(in.bottom())));
    const qreal kx = source.width() / all.width(), ky = source.height() / all.height();
    const auto put = [&](qreal _left, qreal _top, qreal _right, qreal _bottom, bool _soft) {
        const QRectF to(QPointF(_left, _top), QPointF(_right, _bottom));
        if (to.width() > 0 && to.height() > 0) {
            _painter->setRenderHint(QPainter::SmoothPixmapTransform, _soft);
            _painter->drawImage(to, _look, QRectF((_left - all.left()) * kx, (_top - all.top()) * ky, to.width() * kx, to.height() * ky) & source);
        }
    };
    _painter->save();
    _painter->resetTransform();
    put(body.left(), body.top(), body.right(), body.bottom(), false);
    put(out.left(), out.top(), out.right(), body.top(), true);
    put(out.left(), body.bottom(), out.right(), out.bottom(), true);
    put(out.left(), body.top(), body.left(), body.bottom(), true);
    put(body.right(), body.top(), out.right(), body.bottom(), true);
    _painter->restore();
}

bool BoardView::viewportEvent(QEvent* _event)
{
    if (m_travel
        && (_event->type() == QEvent::Wheel || _event->type() == QEvent::NativeGesture || _event->type() == QEvent::MouseButtonPress)) {
        m_travel->stop();
    }
    if (_event->type() == QEvent::NativeGesture) {
        auto gesture = static_cast<QNativeGestureEvent*>(_event);
        const QPoint at = viewport()->mapFromGlobal(gesture->globalPosition().toPoint());
        switch (gesture->gestureType()) {
        case Qt::BeginNativeGesture:
        case Qt::EndNativeGesture:
            _event->accept();
            return true;
        case Qt::ZoomNativeGesture:
            setZoom(m_zoom * (1.0 + gesture->value()), at);
            _event->accept();
            return true;
        case Qt::SmartZoomNativeGesture:
            setZoom(smartZoom(), at);
            _event->accept();
            return true;
        default:
            break;
        }
    }
    return QGraphicsView::viewportEvent(_event);
}

void BoardView::wheelEvent(QWheelEvent* _event)
{
    if (_event->modifiers() & Qt::ControlModifier) {
        const qreal steps = _event->angleDelta().y() / 120.0;
        setZoom(m_zoom * std::pow(1.15, steps), _event->position().toPoint());
        _event->accept();
        return;
    }
    // Dos dedos en el trackpad o la rueda: se pasea por la mesa.
    QPoint delta = _event->pixelDelta();
    if (delta.isNull()) {
        delta = _event->angleDelta() / 2;
    }
    panBy(delta);
    _event->accept();
}

// --- El área de elegir y el paseo con el ratón

QRect BoardView::marqueeRect() const
{
    return QRect(mapFromScene(m_marquee.from), m_marquee.at).normalized();
}

QRect BoardView::outlineOf(int _index) const
{
    return mapFromScene(m_marquee.targets.at(_index).rect).boundingRect().adjusted(-3, -3, 3, 3);
}

void BoardView::startMarquee(const QPoint& _at, bool _add)
{
    m_marquee.on = true;
    m_marquee.moved = false;
    m_marquee.press = m_marquee.at = _at;
    m_marquee.from = mapToScene(_at);
    m_marquee.shown = {};
    m_marquee.targets = marqueeTargets();
    m_marquee.now.resize(m_marquee.targets.size());
    for (int i = 0; i < m_marquee.targets.size(); ++i) {
        auto& target = m_marquee.targets[i];
        target.chosen = _add && target.chosen;
        m_marquee.now[i] = target.chosen;
    }
    m_edge->start();
}

void BoardView::moveMarquee(const QPoint& _at)
{
    m_marquee.at = _at;
    if (!m_marquee.moved && (_at - m_marquee.press).manhattanLength() < 4) {
        return;
    }
    m_marquee.moved = true;
    const QRect before = m_marquee.shown;
    const QRect after = marqueeRect();
    m_marquee.shown = after;
    // Solo se repinta lo que cambia: la franja que ganó o perdió el área, su orilla y las líneas de los papeles.
    const auto frame = [](const QRect& _r) { return QRegion(_r.adjusted(-2, -2, 2, 2)) - QRegion(_r.adjusted(5, 5, -5, -5)); };
    QRegion dirty = QRegion(before) ^ QRegion(after);
    dirty += frame(after);
    if (!before.isNull()) {
        dirty += frame(before);
    }
    const QRectF area = mapToScene(after).boundingRect();
    for (int i = 0; i < m_marquee.targets.size(); ++i) {
        const auto& target = m_marquee.targets.at(i);
        const bool in = target.chosen || area.intersects(target.rect);
        if (in != m_marquee.now.at(i)) {
            m_marquee.now[i] = in;
            dirty += frame(outlineOf(i));
        }
    }
    viewport()->update(dirty & viewport()->rect());
}

void BoardView::cancelMarquee()
{
    if (m_marquee.on) {
        m_marquee.on = false;
        m_marquee.targets.clear();
        m_edge->stop();
        viewport()->update();
    }
}

void BoardView::drawForeground(QPainter* _painter, const QRectF& _rect)
{
    if (!m_marquee.on || !m_marquee.moved) {
        return;
    }
    const QRect exposed = mapFromScene(_rect).boundingRect().adjusted(-2, -2, 2, 2);
    _painter->save();
    _painter->resetTransform();
    _painter->setRenderHint(QPainter::Antialiasing, false);
    // Blanco con azul: el azul solo se perdía en el tapete azul, y el blanco solo, en las fichas del corcho.
    const auto frame = [_painter](const QRect& _r, int _width, const QColor& _color) {
        _painter->fillRect(_r.x(), _r.y(), _r.width(), _width, _color);
        _painter->fillRect(_r.x(), _r.bottom() + 1 - _width, _r.width(), _width, _color);
        _painter->fillRect(_r.x(), _r.y() + _width, _width, _r.height() - 2 * _width, _color);
        _painter->fillRect(_r.right() + 1 - _width, _r.y() + _width, _width, _r.height() - 2 * _width, _color);
    };
    for (int i = 0; i < m_marquee.targets.size(); ++i) {
        if (m_marquee.now.at(i)) {
            const QRect outline = outlineOf(i);
            if (outline.intersects(exposed)) {
                frame(outline, 1, QColor(255, 255, 255, 230));
                frame(outline.adjusted(1, 1, -1, -1), 2, QColor(20, 100, 245));
            }
        }
    }
    _painter->fillRect(m_marquee.shown, QColor(255, 255, 255, 52));
    frame(m_marquee.shown, 1, QColor(255, 255, 255, 235));
    _painter->restore();
}

void BoardView::scrollContentsBy(int _dx, int _dy)
{
    QGraphicsView::scrollContentsBy(_dx, _dy);
    if (m_marquee.on && m_marquee.moved) {
        moveMarquee(m_marquee.at); // el papel se corrió debajo del ratón
        viewport()->update();
    }
}

bool BoardView::startsPan(const QMouseEvent* _event) const
{
    return _event->button() == Qt::MiddleButton || (_event->button() == Qt::LeftButton && m_space);
}

void BoardView::mousePressEvent(QMouseEvent* _event)
{
    if (startsPan(_event)) {
        m_panning = true;
        m_panFrom = _event->position().toPoint();
        viewport()->setCursor(Qt::ClosedHandCursor);
        _event->accept();
        return;
    }
    QGraphicsView::mousePressEvent(_event);
}

void BoardView::mouseMoveEvent(QMouseEvent* _event)
{
    const QPoint at = _event->position().toPoint();
    if (m_panning) {
        panBy(at - m_panFrom);
        m_panFrom = at;
        _event->accept();
        return;
    }
    if (m_marquee.on) {
        moveMarquee(at);
        _event->accept();
        return;
    }
    QGraphicsView::mouseMoveEvent(_event);
}

void BoardView::mouseReleaseEvent(QMouseEvent* _event)
{
    if (m_panning) {
        m_panning = false;
        viewport()->setCursor(m_space ? Qt::OpenHandCursor : Qt::ArrowCursor);
        _event->accept();
        return;
    }
    if (m_marquee.on) {
        const bool moved = m_marquee.moved;
        const QVector<bool> chosen = m_marquee.now;
        cancelMarquee();
        if (moved) {
            marqueeDone(chosen);
        }
        _event->accept();
        return;
    }
    QGraphicsView::mouseReleaseEvent(_event);
}

void BoardView::keyPressEvent(QKeyEvent* _event)
{
    if (_event->key() == Qt::Key_Escape && m_marquee.on) {
        cancelMarquee();
        return;
    }
    if (_event->key() == Qt::Key_Space) {
        if (!_event->isAutoRepeat() && !m_marquee.on) {
            m_space = true;
            viewport()->setCursor(Qt::OpenHandCursor);
        }
        _event->accept();
        return;
    }
    QGraphicsView::keyPressEvent(_event);
}

void BoardView::keyReleaseEvent(QKeyEvent* _event)
{
    if (_event->key() == Qt::Key_Space && m_space) {
        if (!_event->isAutoRepeat()) {
            m_space = false;
            if (!m_panning) {
                viewport()->setCursor(Qt::ArrowCursor);
            }
        }
        _event->accept();
        return;
    }
    QGraphicsView::keyReleaseEvent(_event);
}

void BoardView::focusOutEvent(QFocusEvent* _event)
{
    m_space = false;
    QGraphicsView::focusOutEvent(_event);
}
