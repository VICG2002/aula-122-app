#pragma once

#include <QImage>

class QPainter;
class QRectF;

/**
 * La textura de la tinta de las letras (el autor, 21-dic: «falta darle textura a las letras»). Lo
 * escrito se pinta en una capa aparte y esta máscara le quita tinta, como al tapete: poros donde no
 * agarró y tramos más pálidos. Sale del grano de tinta gastada de Adobe Stock (`Textures`,
 * «tapete-tinta») o, si no está, de un ruido hecho aquí.
 *
 *  - `Print`: imprenta, sello, máquina de escribir: poro marcado.
 *  - `Pen`: pluma: apenas varía, como la presión de la mano.
 *  - `Marker`: plumón permanente sobre plástico: vetas a lo largo del trazo, casi sin poro. `bleed` lo engorda antes.
 */
namespace InkWear {

enum class Kind { Print, Pen, Marker };

/**
 * Le quita tinta a `_layer` (ARGB premultiplicado, con su devicePixelRatio) en `_area` (sus
 * coordenadas lógicas). `_pixelsPerCm` fija el tamaño del grano: un mosaico mide 3 cm. `_seed`
 * corre la máscara para que dos papeles no tengan los mismos poros. `_amount` (0 a 1) funde lo
 * gastado con lo liso: de lejos la textura se va desvaneciendo, sin cortarse de golpe.
 */
void apply(QImage* _layer, const QRectF& _area, qreal _pixelsPerCm, Kind _kind, uint _seed,
           qreal _amount = 1.0);

/**
 * El trazo de un plumón permanente (el autor, 22-dic: «letra tipo sharpie en el plástico de las fotos»): la tinta se corre
 * un poco y redondea la letra, queda más cargada en la orilla y brilla apenas, porque el plástico no la absorbe.
 */
void bleed(QImage* _layer, qreal _pixelsPerCm);

/** Hace el grano ya (para llamarla desde otro hilo, antes de que haga falta). */
void warmUp();

} // namespace InkWear
