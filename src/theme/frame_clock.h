#pragma once

#include <algorithm>
#include <ctime>

/**
 * El reloj de las animaciones, pegado a la pantalla. El de Qt da un paso cada 16 ms sin mirar a la pantalla: en
 * una de 120 Hz (la del autor) unos cuadros salen dos veces y otros ninguna, y por eso todo se sentía tieso
 * aunque pintar costara 5 ms. Con esto cada paso cae justo en un cuadro de la pantalla.
 */
namespace FrameClock {

/** Una vez, al arrancar. Sin ventana de verdad (las pruebas) no hace nada: queda el reloj de Qt. */
void install();

/** Cuándo salió el cuadro que se está preparando, en segundos; fuera de un cuadro, la hora de ahora. */
inline double frame = 0;
inline double now()
{
    return frame > 0 ? frame : double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1e9;
}

} // namespace FrameClock
