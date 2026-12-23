#pragma once

#include "glass_panel.h"
#include "menu_rules.h"

#include <QList>
#include <QObject>
#include <QPointer>

#include <functional>

namespace Menus {

/**
 * Quién está abierto y quién cede. Las reglas:
 *  1. Nunca se enciman ni quedan a menos de `kMargin`: si no caben dos, queda el último que se pidió.
 *  2. Una tarjeta a la vez, y nunca junto a una pantalla completa.
 *  3. Esc cierra solo lo último que se abrió; con un menú de clic derecho o un diálogo a la vista, es de ellos.
 */
class Keeper : public QObject
{
public:
    static Keeper* instance();

    /** Los avisa `GlassPanel`; nadie más tiene que llamarlos. */
    void entering(GlassPanel* _panel);
    void leaving(GlassPanel* _panel);

    /** El que está abierto con ese papel en la ventana de _near (o null). */
    GlassPanel* open(Role _role, const QWidget* _near) const;

    /** Abre _next en cuanto _before casi se haya recogido. Si se pide otra cosa entre tanto, manda la última. */
    void openAfter(GlassPanel* _before, GlassPanel* _next, const std::function<void()>& _open);
    /** Lo que está esperando su turno (o null). */
    GlassPanel* waiting() const { return m_next; }
    void forgetWaiting();

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override;

private:
    Keeper() = default;
    void listen();
    void openWaiting();

    QList<QPointer<GlassPanel>> m_open; //!< del primero al último que se abrió
    QPointer<GlassPanel> m_next;
    std::function<void()> m_openNext;
    QMetaObject::Connection m_progress, m_closed;
    bool m_listening = false;
};

} // namespace Menus
