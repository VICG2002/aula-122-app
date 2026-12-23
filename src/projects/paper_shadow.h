#pragma once

#include <QColor>
#include <QImage>

/**
 * La sombra de un papel del tapete: su silueta difuminada. Se hace a 24 píxeles por cm (difusa no
 * necesita más) y se estira al pintarla. Sirve desde cualquier hilo.
 */
namespace PaperShadow {

/** _scale: píxeles por cm de _look; _blur: qué tan difusa, en cm; _strength: de 0 a 1. */
QImage of(const QImage& _look, qreal _scale, qreal _blur, const QColor& _color, qreal _strength);

} // namespace PaperShadow
