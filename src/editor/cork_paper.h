#pragma once

#include <QImage>

/**
 * La textura de cada papel del corcho, hecha a mano una sola vez (mosaicos de 512 píxeles que se
 * repiten sin costura) y pintada encima del color con «multiplicar», así que solo oscurece:
 *
 *  - Post-it: papel liso y mate; manchas suaves (nubes) y un grano muy fino.
 *  - Ficha: cartulina; fibras cortas en todas direcciones, diente y alguna mota.
 *  - Foto: el marco, papel fotográfico mate (grano fino y parejo); la imagen lleva brillo aparte.
 *
 * El mosaico abarca siempre `kTileUnits` unidades del corcho, a cualquier zoom.
 */
namespace CorkPaper {

enum class Grain { PostIt, Card, PhotoBorder };

/**
 * Lo que mide el mosaico, en unidades del corcho. Quien lo pinta escala con `kTileUnits / ancho`, nunca con
 * devicePixelRatio: Qt ya lo descuenta en un pincel, descontarlo otra vez hacía que el mismo papel mostrara su grano al
 * doble o a la mitad según el zoom (el autor, 23-dic: «como que giró la textura del papel» al salir y volver).
 */
constexpr double kTileUnits = 128;

/**
 * El mosaico. Al alejarse
 * (_deviceScale = píxeles por unidad) da una versión reducida: 512, 256, 128 o 64 píxeles. Se puede pedir desde cualquier hilo.
 */
QImage image(Grain _grain, qreal _deviceScale = 2.0);

/** Hace los tres papeles ya (para llamarla desde otro hilo, antes de que hagan falta). */
void warmUp();

} // namespace CorkPaper
