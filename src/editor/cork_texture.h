#pragma once

#include "board/board_texture.h"

/**
 * La textura del corcho del autor (resources/corcho.jpg: 3840×2160, cosida de los clips 4K del disco de rodaje,
 * pasados de S-Log3 a Rec.709, hecha mosaico sin costuras por scripts/corcho-mosaico.py y
 * repetida sin fin). Un píxel de la foto es un cuarto de unidad. El zoom máximo
 * (CorkView::maxZoom) es el que pone la foto 4K entera de orilla a orilla de la vista: ahí cada
 * píxel de la foto cae en menos de un píxel de pantalla, así que el corcho nunca se pixelea.
 * Los niveles de detalle y la versión exacta, en `BoardTexture`.
 */
class CorkTexture : public BoardTexture
{
public:
    static CorkTexture& instance();

private:
    CorkTexture();
};
