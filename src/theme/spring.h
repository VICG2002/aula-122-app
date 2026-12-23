#pragma once

#include "theme/frame_clock.h"
#include "turns.h"

#include <QAbstractAnimation>

#include <cmath>
#include <functional>

/**
 * Un resorte: en vez de durar un tiempo fijo, va hacia donde le digan desde donde esté y con la velocidad que
 * lleve. Si a medio camino cambia el destino no se detiene ni arranca de cero, que es lo que se siente tieso.
 */
struct Spring
{
    double value = 0;
    double target = 0;
    double velocity = 0;
    double response = 0.45; //!< segundos: más chico, más rápido
    double damping = 1; //!< 1 no rebota; 0,8 se pasa apenas

    void step(double _dt)
    {
        const double w = 2 * M_PI / response;
        for (double left = _dt; left > 0; left -= 0.002) { // pasos chicos: estable a cualquier ritmo de pantalla
            const double dt = std::min(left, 0.002);
            velocity += (w * w * (target - value) - 2 * damping * w * velocity) * dt;
            value += velocity * dt;
        }
    }
    bool resting(double _near) const { return std::abs(target - value) < _near && std::abs(velocity) < _near * 12; }
    void jump(double _to)
    {
        value = target = _to;
        velocity = 0;
    }
};

/** Avisa en cada cuadro cuánto pasó desde el anterior. Un tropiezo no cuenta: se sigue donde se iba. */
class Ticker : public QAbstractAnimation
{
public:
    Ticker(QObject* _parent, std::function<void(double)> _step)
        : QAbstractAnimation(_parent)
        , m_step(std::move(_step))
    {
    }
    int duration() const override { return -1; }

protected:
    void updateCurrentTime(int) override
    {
        const double now = FrameClock::now();
        const double dt = m_last > 0 ? std::clamp(now - m_last, 0.0, 0.025) : 0;
        m_last = now;
        if (dt > 0) {
            Turns::moving(); // lo de segundo plano cede
            m_step(dt);
        }
    }
    void updateState(State _new, State) override
    {
        if (_new == Running) {
            m_last = 0;
        }
    }

private:
    std::function<void(double)> m_step;
    double m_last = 0;
};
