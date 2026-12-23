#pragma once

#include <functional>
#include <memory>

/**
 * La fila única del trabajo en segundo plano: papeles, fotos, carpetas, texturas y PDF (el autor, 23-dic). Antes cada quien traía
 * sus hilos (once grupos, más de cincuenta entre todos) y con 300 fotos llegando el zoom perdía 18 cuadros de 60.
 *
 *  - Lo que se está viendo, primero; luego lo que se va a ver; guardar y preparar por si acaso, al final y de poco en poco.
 *  - Mientras algo se mueve en pantalla, la fila cede: pocos hilos, y uno siempre libre para lo que se ve (leer una foto 4K
 *    cuesta 70 ms: con todos leyendo, el papel de la pantalla esperaba y se veía cambiar). En cuanto se queda quieto, toda la Mac menos dos núcleos.
 *
 * Aparte siguen `Parallel` (es parte de pintar este mismo cuadro) y `Cloud::pool` (espera al disco o a iCloud, no al procesador).
 */
namespace Turns {

enum class Turn {
    Seen, //!< pintar lo que está a la vista
    Soon, //!< leer lo que falta para pintarlo, o lo que se va a ver pronto
    Quiet, //!< guardar, reducir, dejar listo: solo con la pantalla quieta
};

/** Los trabajos de alguien: comparten la fila con los demás, pero se pueden soltar o esperar por separado. */
class Line
{
public:
    /** _most: cuántos a la vez (0 = los que toquen). */
    explicit Line(Turn _turn, int _most = 0);
    /** Suelta lo que no ha empezado y espera a lo que sí. */
    ~Line();
    Line(const Line&) = delete;
    Line& operator=(const Line&) = delete;

    /** De mayor a menor _priority; a igual prioridad, en orden de llegada. */
    void start(std::function<void()> _work, int _priority = 0);
    /** Suelta lo que todavía no empieza. */
    void clear();
    /** Mientras se espera, la fila no cede. false si se acabó el tiempo. */
    bool waitForDone(int _ms = -1);

    struct Data;

private:
    std::shared_ptr<Data> m_data;
};

/** Para quien no necesita soltar ni esperar lo suyo por separado. */
Line& line(Turn _turn);

/** Lo que un hilo entrega a la pantalla: _work corre en el hilo de la interfaz, en la siguiente vuelta. */
void toScreen(std::function<void()> _work);
/** Entrega ya lo que haya llegado, sin esperar la vuelta: quien acaba de esperar a una fila lo quiere en este cuadro. */
void deliver();

/** Algo se mueve en este cuadro (un zoom, una animación). Uno suelto no cuenta: tienen que venir seguidos. */
void moving();
bool yielding();

} // namespace Turns
