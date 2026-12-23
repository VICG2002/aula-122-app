#include "mat_paper.h"
#include "theme/turns.h"

#include "board/board_view.h"
#include "paper_shadow.h"

#include "theme/parallel.h"
#include "theme/scratch.h"

#include <QCoreApplication>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QThread>
#include <QTimer>

#include <cmath>

namespace {

constexpr int kFadeMs = 140;
constexpr int kLiftMs = 120;

/** Los papeles del tapete, en la fila de todos. */
Turns::Line& turns()
{
    static auto line = new Turns::Line(Turns::Turn::Seen); // vive lo que la app
    return *line;
}

bool same(qreal _a, qreal _b)
{
    return _b > 0 && std::abs(_a / _b - 1.0) < 0.002;
}

} // namespace

MatPaper::MatPaper(const QString& _key)
    : m_key(_key)
{
    setAcceptHoverEvents(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
}

QRectF MatPaper::boundingRect() const
{
    return lookRect().adjusted(-0.1, -0.1, 0.1, 0.25);
}

void MatPaper::setSelected(bool _selected)
{
    if (m_selected != _selected) {
        m_selected = _selected;
        update();
    }
}

void MatPaper::invalidate()
{
    ++m_version;
    update();
}

qint64 MatPaper::bytes() const
{
    const auto of = [](const QPixmap& _p) { return qint64(_p.width()) * _p.height() * 4; };
    return of(m_look) + of(m_half) + of(m_before) + m_lift.sizeInBytes();
}

bool MatPaper::rest()
{
    if (m_busy || m_half.isNull() || m_isSketch || m_lookVersion != m_version) {
        return false;
    }
    m_look = std::exchange(m_half, m_half.scaled(m_half.size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    m_lookScale /= 2;
    m_lookVersion = 0;
    m_isSketch = true;
    m_lift = {};
    m_before = {};
    m_fade.invalidate();
    return true;
}

bool MatPaper::ready(qreal _scale) const
{
    return m_lookVersion == m_version && same(m_lookScale, _scale);
}

void MatPaper::prepare(qreal _scale, int _priority)
{
    if (waiting()) {
        return;
    }
    if (ready(_scale)) {
        m_wanted = 0;
        return;
    }
    if (m_busy) {
        if (m_flyingVersion == m_version && same(m_flyingScale, _scale)) {
            return; // ya viene
        }
        auto view = scene() && !scene()->views().isEmpty() ? dynamic_cast<BoardView*>(scene()->views().first()) : nullptr;
        if (m_busy > 1 || (view && !view->settled())) {
            m_wanted = _scale; // al llegar la que está en camino se ve si todavía hace falta
            m_wantedPriority = _priority;
            return;
        }
        // Quieta la vista, esta es la definitiva: no espera a que termine la de paso (era la mitad de lo que tardaba en
        // verse nítida al acercarse; el autor, 22-dic).
    }
    start(_scale, _priority);
}

void MatPaper::setSketch(const QImage& _look, qreal _scale)
{
    m_look = QPixmap::fromImage(_look);
    m_half = QPixmap::fromImage(_look.scaled(_look.size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    m_lookScale = _scale;
    m_lookVersion = 0;
    m_isSketch = true;
}

void MatPaper::standIn(StandIn _work)
{
    QPointer<MatPaper> self(this);
    turns().start([self, work = std::move(_work)] {
        qreal scale = 0;
        QImage look = work(&scale);
        if (look.isNull() || scale <= 0) {
            return;
        }
        QImage half = look.scaled(look.size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QMetaObject::invokeMethod(
            qApp,
            [self, scale, look = std::move(look), half = std::move(half)]() mutable {
                if (!self || (!self->m_look.isNull() && !self->m_isSketch)) {
                    return; // la buena llegó antes
                }
                if (self->m_isSketch) {
                    self->m_before = self->m_look;
                    self->m_beforeScale = self->m_lookScale;
                    self->m_fade.start();
                    self->m_isSketch = false;
                }
                self->m_look = QPixmap::fromImage(std::move(look));
                self->m_half = QPixmap::fromImage(std::move(half));
                self->m_lookScale = scale;
                self->m_lookVersion = 0; // nunca cuenta como al día: la exacta la releva
                self->update();
            },
            Qt::QueuedConnection);
    }, 20);
}

struct MatPaper::Arrival {
    QImage look, half, lift;
    qreal scale = 0;
    int version = 0, turn = 0;
    bool last = true;
};

void MatPaper::start(qreal _scale, int _priority)
{
    ++m_busy;
    m_wanted = 0;
    m_flyingScale = _scale;
    m_flyingVersion = m_version;
    const int version = m_version;
    const int turn = ++*m_turns;
    QPointer<MatPaper> self(this);
    // Si lo que se ve quedaría borroso, primero la parecida que ya esté dibujada (un par de cuadros) y luego la exacta.
    const StandIn close = m_lookVersion != m_version || m_lookScale < _scale * 0.98 ? nearby(_scale) : StandIn();
    turns().start([self, version, turn, turns = m_turns, _scale, close, work = renderer(_scale)] {
        const auto send = [&](QImage _look, qreal _at, bool _last) {
            Arrival one { std::move(_look), {}, {}, _at, version, turn, _last };
            if (!one.look.isNull()) {
                one.half = one.look.scaled(one.look.size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                if (_last) { // la de paso usa la que haya
                    one.lift = PaperShadow::of(one.half, _at / 2, 0.5, QColor(0, 6, 18), 0.5);
                }
            }
            QMetaObject::invokeMethod(qApp, [self, one = std::move(one)]() mutable {
                if (self) {
                    self->arrive(one);
                }
            }, Qt::QueuedConnection);
        };
        // Si mientras hacía cola se pidió otra, esta ya no hace falta.
        const auto wanted = [&] { return turn == turns->load(); };
        if (close && wanted()) {
            qreal at = 0;
            if (QImage look = close(&at); !look.isNull() && at > 0) {
                send(std::move(look), at, false);
            }
        }
        send(wanted() ? work() : QImage(), _scale, true);
    }, _priority);
}

void MatPaper::arrive(Arrival& _new)
{
    if (_new.last) {
        --m_busy;
    }
    if (!_new.look.isNull() && _new.turn >= m_taken) { // si no, la definitiva llegó antes que la de paso
        m_taken = _new.turn;
        const bool blurry = m_look.isNull() || std::abs(std::log2(m_lookScale / _new.scale)) > 0.3;
        if ((blurry || m_lookVersion != _new.version) && isVisible()) { // otra medida, otro color: se funde
            m_before = m_look;
            m_beforeScale = m_lookScale;
            m_fade.start();
        }
        m_look = QPixmap::fromImage(std::move(_new.look));
        m_half = QPixmap::fromImage(std::move(_new.half));
        if (!_new.lift.isNull()) {
            m_lift = std::move(_new.lift);
        }
        m_lookScale = _new.scale;
        m_lookVersion = _new.version;
        m_isSketch = false;
        ++m_renders;
        update();
        if (_new.last) {
            emit rendered();
        }
    }
    if (_new.last && m_busy == 0 && (m_wanted > 0 || (m_lookVersion != m_version && !m_look.isNull()))) {
        prepare(m_wanted > 0 ? m_wanted : _new.scale, m_wantedPriority);
    }
}

void MatPaper::paint(QPainter* _painter, const QStyleOptionGraphicsItem*, QWidget* _widget)
{
    const qreal ratio = _painter->device()->devicePixelRatioF();
    const qreal device = _painter->worldTransform().m11() * ratio;
    // Aquí se sabe que está a la vista: si su imagen no sirve ya, se pide. En movimiento solo si se
    // queda corta (y a un escalón de √2: una vez cada tanto, no en cada cuadro).
    auto view = _widget ? dynamic_cast<BoardView*>(_widget->parentWidget()) : nullptr;
    const bool settled = !view || view->settled();
    const qreal wanted = view ? view->renderScale(device) : device;
    if (settled || m_look.isNull() || m_lookVersion != m_version || m_lookScale < device * 0.85) {
        prepare(wanted, 10);
    }

    const auto draw = [&](QPainter* _on, const QPixmap& _look, qreal _scale, bool _smooth = true) {
        BoardView::drawLook(_on, QRectF(lookRect().topLeft(), QSizeF(_look.size()) / _scale), _look, _scale,
                            device, ratio, _smooth);
    };
    const auto placeholder = [&](QPainter* _on) {
        _on->setPen(Qt::NoPen);
        _on->setBrush(QColor(0, 6, 18, 60));
        _on->drawPath(outline().translated(0, 0.06));
        _on->setBrush(baseColor());
        _on->drawPath(outline());
    };
    if (m_look.isNull()) {
        placeholder(_painter);
    } else {
        // Levantado: la sombra se separa, con un fundido. Al hacer zoom las carpetas pasan por debajo del ratón quieto:
        // mientras la vista se mueve no se levanta ni se baja ninguna (la sombra se prendía y apagaba).
        const auto lifted = [this] {
            const qreal t = m_liftClock.isValid() ? std::min(1.0, m_liftClock.elapsed() / qreal(kLiftMs)) : 1.0;
            return m_liftFrom + ((m_lifted ? 1.0 : 0.0) - m_liftFrom) * t;
        };
        if ((settled || m_dragging) && m_lifted != (m_hovered || m_dragging)) {
            m_liftFrom = lifted();
            m_lifted = !m_lifted;
            m_liftClock.start();
        }
        const qreal lift = lifted();
        if (lift != (m_lifted ? 1.0 : 0.0)) {
            QTimer::singleShot(12, this, [this] { update(); });
        }
        if (lift > 0 && !m_lift.isNull()) {
            _painter->setRenderHint(QPainter::SmoothPixmapTransform);
            _painter->setOpacity(lift);
            _painter->drawImage(lookRect().translated(0, m_dragging ? 0.6 : 0.28), m_lift);
            _painter->setOpacity(1);
        }
        const bool fading = m_fade.isValid() && m_fade.elapsed() < kFadeMs;
        if (!fading && m_fade.isValid()) {
            m_fade.invalidate();
            m_before = {};
        }
        const bool far = device < m_lookScale * 0.55;
        const auto now = [&](QPainter* _on) { draw(_on, far ? m_half : m_look, far ? m_lookScale / 2 : m_lookScale); };
        const QRect window = _widget ? _widget->rect()
                                     : QRect(QPoint(), (QSizeF(_painter->device()->width(), _painter->device()->height())).toSize());
        const QRect there = _painter->worldTransform().mapRect(lookRect()).toAlignedRect().adjusted(-2, -2, 2, 2) & window;
        // De cerca una carpeta mide lo que la ventana, y estirarla con suavizado en un solo núcleo se llevaba el cuadro
        // entero (el autor, 22-dic: «debe correr a 60 fps»): lo grande se reparte entre núcleos. A su medida exacta, se copia.
        const bool exact = same(m_lookScale, device) && !far;
        const bool large = !exact && qreal(there.width()) * there.height() * ratio * ratio > 300000;
        if (!there.isEmpty() && (fading || large)) {
            // La mezcla exacta de las dos, aparte. Una encima de la otra sumaba sus sombras: se oscurecían durante el
            // fundido y al terminar se aclaraban de golpe, en cada cambio de medida al hacer zoom (el autor, 22-dic).
            static Scratch scratch; // se reusa: pedir 15 MB en cada cuadro también cuesta. Solo el hilo de la interfaz.
            const QSize size = (QSizeF(there.size()) * ratio).toSize();
            QImage& board = scratch.at(size, QImage::Format_ARGB32_Premultiplied);
            uchar* const bits = board.bits();
            const auto step = board.bytesPerLine();
            const qreal in = fading ? std::min(1.0, m_fade.elapsed() / qreal(kFadeMs)) : 1.0;
            const auto hints = _painter->renderHints();
            const QTransform world = _painter->worldTransform();
            Parallel::rows(size.height(), 64, [&](int _from, int _to) {
                QImage band(bits + _from * step, size.width(), _to - _from, step, QImage::Format_ARGB32_Premultiplied);
                band.fill(Qt::transparent);
                band.setDevicePixelRatio(ratio);
                QPainter p(&band);
                p.setRenderHints(hints);
                p.setTransform(world * QTransform::fromTranslate(-there.x(), -there.y() - _from / ratio));
                if (fading) {
                    // La que se va, a media transparencia y con la vista en movimiento: suavizarla costaba un tercio del
                    // cuadro y no se distingue.
                    m_before.isNull() ? placeholder(&p) : draw(&p, m_before, m_beforeScale, settled || !large);
                    p.setCompositionMode(QPainter::CompositionMode_Source); // con opacidad, promedia
                    p.setOpacity(in);
                }
                now(&p);
            });
            QImage mix(bits, size.width(), size.height(), step, QImage::Format_ARGB32_Premultiplied);
            mix.setDevicePixelRatio(ratio);
            _painter->save();
            _painter->resetTransform();
            _painter->setRenderHint(QPainter::SmoothPixmapTransform); // Motion::kExactCopy
            _painter->drawImage(QPointF(there.topLeft()), mix);
            _painter->restore();
        } else {
            now(_painter);
        }
        if (fading) {
            QTimer::singleShot(12, this, [this] { update(); });
        }
    }
    paintOver(_painter);
    if (m_selected) { // una línea azul fina, de un píxel de pantalla, como en el corcho
        _painter->setRenderHint(QPainter::Antialiasing);
        _painter->setPen(QPen(QColor(64, 140, 255), 2.0 / device * 1.2));
        _painter->setBrush(Qt::NoBrush);
        _painter->drawPath(outline());
    }
}

void MatPaper::hoverEnterEvent(QGraphicsSceneHoverEvent*)
{
    m_hovered = true;
    update();
}

void MatPaper::hoverLeaveEvent(QGraphicsSceneHoverEvent*)
{
    m_hovered = false;
    update();
}

void MatPaper::mousePressEvent(QGraphicsSceneMouseEvent* _event)
{
    m_grab = _event->pos();
    m_dragging = false;
    setCursor(Qt::ClosedHandCursor); // tomada, desde que se aprieta
    _event->accept();
    emit pressed(_event->button() == Qt::LeftButton && (_event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)));
}

void MatPaper::mouseMoveEvent(QGraphicsSceneMouseEvent* _event)
{
    if (!(_event->buttons() & Qt::LeftButton)) {
        return;
    }
    const QPointF screen = _event->screenPos() - _event->buttonDownScreenPos(Qt::LeftButton);
    if (!m_dragging) {
        if (std::hypot(screen.x(), screen.y()) < 4) {
            return;
        }
        m_dragging = true;
    }
    setPos(_event->scenePos() - m_grab);
    emit moved();
}

void MatPaper::mouseReleaseEvent(QGraphicsSceneMouseEvent* _event)
{
    setCursor(Qt::OpenHandCursor);
    if (m_dragging) {
        m_dragging = false;
        update();
        emit dropped();
    } else if (_event->button() == Qt::LeftButton && !(_event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier))) {
        emit clicked();
    }
}

void MatPaper::mouseDoubleClickEvent(QGraphicsSceneMouseEvent* _event)
{
    if (_event->button() == Qt::LeftButton) {
        emit doubleClicked();
    }
}
