#pragma once

#include <functional>

/**
 * Reparte entre núcleos un cálculo de imagen que hace falta en este mismo cuadro. Quien llama también
 * trabaja, así que nunca espera a que un hilo se desocupe: si todos están ocupados, lo hace completo él.
 */
namespace Parallel {

/** Llama _work(desde, hasta) hasta cubrir de 0 a _count, en tramos de _least o más. Regresa con todo hecho. */
void rows(int _count, int _least, const std::function<void(int, int)>& _work);
/** Todo en el hilo de quien llama: para comprobar que repartir no cambia ni un píxel. */
void setAlone(bool _alone);

} // namespace Parallel
