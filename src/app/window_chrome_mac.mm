#include "window_chrome.h"

#include <QGuiApplication>
#include <QWidget>

#import <AppKit/AppKit.h>

namespace {
NSWindow* nativeOf(QWidget* _window)
{
    if (QGuiApplication::platformName() != QLatin1String("cocoa") || !_window->internalWinId()) {
        return nil;
    }
    return reinterpret_cast<NSView*>(_window->internalWinId()).window;
}
} // namespace

void WindowChrome::prepare(QWidget* _window)
{
    if (QGuiApplication::platformName() != QLatin1String("cocoa")) {
        return;
    }
    _window->setWindowFlag(Qt::ExpandedClientAreaHint);
    _window->setWindowFlag(Qt::NoTitleBarBackgroundHint);
}

void WindowChrome::hideTitle(QWidget* _window)
{
    if (NSWindow* window = nativeOf(_window)) {
        window.titleVisibility = NSWindowTitleHidden;
        window.titlebarAppearsTransparent = YES;
        window.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
    }
}

bool WindowChrome::contentGetsClickAt(QWidget* _window, int _x, int _y)
{
    NSWindow* window = nativeOf(_window);
    if (!window) {
        return true;
    }
    NSView* frame = window.contentView.superview;
    NSView* hit = [frame hitTest:NSMakePoint(_x, frame.bounds.size.height - _y)];
    return hit && [hit isDescendantOf:window.contentView];
}
