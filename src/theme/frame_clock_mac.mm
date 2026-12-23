#include "frame_clock.h"

#include <QAnimationDriver>
#include <QCoreApplication>
#include <QGuiApplication>

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <functional>

@interface AulaFrameTarget : NSObject {
@public
    std::function<void(CADisplayLink*)> tick;
}
- (void)onFrame:(CADisplayLink*)link;
@end

@implementation AulaFrameTarget
- (void)onFrame:(CADisplayLink*)link
{
    tick(link);
}
@end

namespace {

class ScreenDriver : public QAnimationDriver
{
public:
    explicit ScreenDriver(QObject* _parent)
        : QAnimationDriver(_parent)
        , m_target([AulaFrameTarget new])
    {
        m_target->tick = [this](CADisplayLink* _link) { onFrame(_link); };
    }
    ~ScreenDriver() override
    {
        release();
        [m_target release];
    }

    qint64 elapsed() const override
    {
        // Nunca hacia atrás: un cuadro que llega tarde trae la hora en que debió salir.
        m_elapsed = std::max(m_elapsed, qint64((FrameClock::now() - m_started) * 1000));
        return m_elapsed;
    }

protected:
    void start() override
    {
        m_started = FrameClock::now();
        m_elapsed = 0;
        m_last = 0;
        m_missed = 0;
        NSScreen* screen = NSApp.keyWindow.screen ?: NSScreen.mainScreen;
        if (screen != m_screen || !m_link) {
            release();
            m_screen = screen;
            m_link = [[screen displayLinkWithTarget:m_target selector:@selector(onFrame:)] retain];
            [m_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        }
        m_link.preferredFrameRateRange = CAFrameRateRangeDefault;
        const float fastest = screen ? float(screen.maximumFramesPerSecond) : 60.f;
        if (fastest > 60) {
            m_link.preferredFrameRateRange = CAFrameRateRangeMake(60, fastest, fastest);
        }
        m_link.paused = NO;
        // La pantalla no avisa si está dormida: que nada se quede a medias.
        m_watch = startTimer(100);
        QAnimationDriver::start();
    }
    void stop() override
    {
        m_link.paused = YES;
        killTimer(m_watch);
        m_watch = 0;
        QAnimationDriver::stop();
    }
    void timerEvent(QTimerEvent*) override
    {
        if (FrameClock::now() - std::max(m_last, m_started) > 0.09) {
            advance();
        }
    }

private:
    void onFrame(CADisplayLink* _link)
    {
        if (!isRunning()) {
            return;
        }
        // Si pintar no alcanza a 120, mejor 60 parejos que 120 con hoyos.
        const double gap = m_last > 0 ? _link.timestamp - m_last : 0;
        m_missed = std::max(0.0, m_missed + (gap > _link.duration * 1.6 ? 1.0 : -0.2));
        if (m_missed >= 3 && _link.duration < 0.012) {
            _link.preferredFrameRateRange = CAFrameRateRangeMake(60, 60, 60);
            m_missed = 0;
        }
        m_last = _link.timestamp;
        FrameClock::frame = _link.timestamp;
        advance();
        FrameClock::frame = 0;
    }
    void release()
    {
        [m_link invalidate];
        [m_link release];
        m_link = nil;
        m_screen = nil;
    }

    AulaFrameTarget* m_target;
    CADisplayLink* m_link = nil;
    NSScreen* m_screen = nil; // solo para comparar
    double m_started = 0, m_last = 0, m_missed = 0;
    mutable qint64 m_elapsed = 0;
    int m_watch = 0;
};

} // namespace

void FrameClock::install()
{
    if (QGuiApplication::platformName() != QLatin1String("cocoa")) {
        return;
    }
    if (@available(macOS 14.0, *)) {
        static bool installed = false;
        if (!std::exchange(installed, true)) {
            (new ScreenDriver(qApp))->install();
        }
    }
}
