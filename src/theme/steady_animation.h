#pragma once

#include "turns.h"

#include <QVariantAnimation>

/**
 * Una animación que no brinca cuadros. El reloj de Qt corre aunque la ventana esté ocupada: si preparar el
 * primer cuadro cuesta 60 ms, el segundo ya va a la mitad del camino y se ve un salto. Aquí, tras un
 * tropiezo, se sigue donde se iba: dura un poco más, pero siempre se ve entera.
 */
class SteadyAnimation : public QVariantAnimation
{
public:
    using QVariantAnimation::QVariantAnimation;

protected:
    void updateCurrentTime(int _ms) override
    {
        constexpr int kLongest = 26; // un cuadro y medio
        if (state() == Running && direction() == Forward && _ms - m_last > kLongest) {
            setCurrentTime(m_last + 17);
            return;
        }
        if (state() == Running) {
            Turns::moving(); // lo de segundo plano cede
        }
        m_last = _ms;
        QVariantAnimation::updateCurrentTime(_ms);
    }

private:
    int m_last = 0;
};
