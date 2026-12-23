#include "menus.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>

#include <utility>

namespace Menus {

namespace {

/** Dónde queda, en su ventana. */
QRect placeOf(const GlassPanel* _panel)
{
    return QRect(_panel->parentWidget()->mapTo(_panel->window(), _panel->finalRect().topLeft()), _panel->finalRect().size());
}

bool tooClose(const GlassPanel* _a, const GlassPanel* _b)
{
    return placeOf(_a).adjusted(-kMargin + 1, -kMargin + 1, kMargin - 1, kMargin - 1).intersects(placeOf(_b));
}

/** Si, al abrirse _in, _other tiene que irse. */
bool yields(const GlassPanel* _other, const GlassPanel* _in)
{
    const Role mine = _in->role(), theirs = _other->role();
    if (theirs == Role::Card) {
        return mine == Role::Card || mine == Role::Screen || (mine == Role::Drawer && tooClose(_other, _in));
    }
    return theirs == Role::Drawer && mine == Role::Card && _other->isVisible() && tooClose(_other, _in);
}

} // namespace

Keeper* Keeper::instance()
{
    static QPointer<Keeper> keeper;
    if (!keeper) {
        keeper = new Keeper;
        keeper->setParent(qApp);
    }
    return keeper;
}

void Keeper::entering(GlassPanel* _panel)
{
    if (_panel->role() == Role::None) {
        return;
    }
    m_open.removeAll(_panel);
    const auto others = m_open;
    m_open.append(_panel);
    listen();
    if (m_next && _panel->role() != Role::Rail) {
        forgetWaiting(); // la última que se pidió es esta
    }
    for (const auto& other : others) {
        if (other && other->isOpen() && other->window() == _panel->window() && yields(other, _panel)) {
            other->leave();
        }
    }
}

void Keeper::leaving(GlassPanel* _panel)
{
    if (_panel->role() == Role::None) {
        return;
    }
    m_open.removeAll(_panel);
    m_open.removeAll(nullptr);
    if (_panel->role() == Role::Rail) {
        const auto others = m_open;
        for (const auto& other : others) {
            if (other && other->role() == Role::Card && other->isOpen() && other->window() == _panel->window()) {
                other->leave();
            }
        }
    }
    listen();
}

GlassPanel* Keeper::open(Role _role, const QWidget* _near) const
{
    for (auto it = m_open.crbegin(); it != m_open.crend(); ++it) {
        if (*it && (*it)->role() == _role && (*it)->isOpen() && (*it)->window() == _near->window()) {
            return *it;
        }
    }
    return nullptr;
}

void Keeper::openAfter(GlassPanel* _before, GlassPanel* _next, const std::function<void()>& _open)
{
    forgetWaiting();
    m_next = _next;
    m_openNext = _open;
    if (!_before->isMoving()) {
        openWaiting();
        return;
    }
    m_progress = connect(_before, &GlassPanel::progressed, this, [this, _before](qreal _progress) {
        if (!_before->isOpen() && _progress < 0.3) {
            openWaiting();
        }
    });
    m_closed = connect(_before, &GlassPanel::closed, this, &Keeper::openWaiting);
}

void Keeper::openWaiting()
{
    const auto open = std::exchange(m_openNext, {});
    const bool still = m_next;
    forgetWaiting();
    if (still && open) {
        open();
    }
}

void Keeper::forgetWaiting()
{
    disconnect(m_progress);
    disconnect(m_closed);
    m_next = nullptr;
    m_openNext = {};
}

void Keeper::listen()
{
    // Solo se escucha a la aplicación mientras haya algo que cerrar.
    bool needed = false;
    for (const auto& panel : std::as_const(m_open)) {
        needed = needed || (panel && (panel->role() == Role::Card || panel->role() == Role::Screen));
    }
    if (needed == m_listening) {
        return;
    }
    m_listening = needed;
    if (needed) {
        qApp->installEventFilter(this);
    } else {
        qApp->removeEventFilter(this);
    }
}

bool Keeper::eventFilter(QObject* _watched, QEvent* _event)
{
    const bool key = _event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(_event)->key() == Qt::Key_Escape;
    if ((!key && _event->type() != QEvent::MouseButtonPress) || !_watched->isWidgetType() || QApplication::activePopupWidget()
        || QApplication::activeModalWidget()) {
        return false;
    }
    auto widget = static_cast<QWidget*>(_watched);
    if (key) {
        const auto open = m_open;
        for (auto it = open.crbegin(); it != open.crend(); ++it) {
            GlassPanel* panel = *it;
            if (panel && panel->isOpen() && panel->window() == widget->window()
                && (panel->role() == Role::Card || panel->role() == Role::Screen)) {
                panel->leave();
                return true;
            }
        }
        return false;
    }
    // Un clic afuera cierra la tarjeta y sigue su camino. Afuera de una pantalla completa es ella misma quien lo recibe.
    if (auto card = static_cast<GlassCard*>(open(Role::Card, widget))) {
        QWidget* anchor = card->anchor();
        const bool inside = widget == card || card->isAncestorOf(widget)
            || (anchor && (widget == anchor || anchor->isAncestorOf(widget)));
        if (!inside) {
            card->leave();
        }
    }
    return false;
}

} // namespace Menus
