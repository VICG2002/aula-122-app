#pragma once

#include <QObject>

/**
 * Sin barra de título, la ventana se agarra de la franja de hasta arriba (lo que medía la barra), salvo
 * donde haya un botón o una pieza de vidrio. Doble clic ahí la agranda, como en cualquier Mac.
 */
class WindowDrag : public QObject
{
public:
    static void install(class QWidget* _window);
    static constexpr int kStrip = 28;

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override;

private:
    using QObject::QObject;
};
