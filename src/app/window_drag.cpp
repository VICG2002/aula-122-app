#include "window_drag.h"

#include "theme/glass.h"

#include <QAbstractButton>
#include <QApplication>
#include <QMouseEvent>
#include <QWidget>
#include <QWindow>

void WindowDrag::install(QWidget* _window)
{
    qApp->installEventFilter(new WindowDrag(_window));
}

bool WindowDrag::eventFilter(QObject* _watched, QEvent* _event)
{
    if (_event->type() != QEvent::MouseButtonPress && _event->type() != QEvent::MouseButtonDblClick) {
        return false;
    }
    auto widget = qobject_cast<QWidget*>(_watched);
    auto window = static_cast<QWidget*>(parent());
    auto mouse = static_cast<QMouseEvent*>(_event);
    if (!widget || widget->window() != window || mouse->button() != Qt::LeftButton || !window->windowHandle()
        || window->isFullScreen() || widget->mapTo(window, mouse->position().toPoint()).y() >= kStrip) {
        return false;
    }
    for (QWidget* w = widget; w && w != window; w = w->parentWidget()) {
        if (qobject_cast<QAbstractButton*>(w) || GlassSkin::of(w)) {
            return false;
        }
    }
    if (_event->type() == QEvent::MouseButtonDblClick) {
        window->isMaximized() ? window->showNormal() : window->showMaximized();
    } else {
        window->windowHandle()->startSystemMove();
    }
    return true;
}
