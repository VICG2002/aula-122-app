#include "cork_texture.h"

#include <QImageReader>

namespace {

/**
 * Píxeles de la foto por unidad del corcho. Con 4, un post-it (200 unidades, 7.6 cm) ocupa 800
 * píxeles del clip, que es lo que mide junto a los granos del corcho de verdad.
 */
constexpr qreal kTexelsPerUnit = 4.0;

} // namespace

CorkTexture& CorkTexture::instance()
{
    static CorkTexture texture;
    return texture;
}

CorkTexture::CorkTexture()
    : BoardTexture(
        [](int _halvings) {
            // Un JPG se abre ya reducido: a la mitad, en un tercio del tiempo y con un cuarto de la memoria.
            QImageReader reader(":/images/corcho.jpg");
            if (_halvings > 0) {
                const QSize full = reader.size();
                reader.setScaledSize(QSize(full.width() >> _halvings, full.height() >> _halvings));
            }
            QImage image = reader.read();
            if (image.isNull()) {
                image = QImage(64, 64, QImage::Format_RGB32);
                image.fill(QColor("#B38B5D"));
            }
            return image;
        },
        kTexelsPerUnit, QColor("#B38B5D"))
{
    // Solo la cabecera: el corcho escondido la leía entera (33 ms) para saber su zoom máximo.
    setImageSize(QImageReader(":/images/corcho.jpg").size());
    setSketch(QStringLiteral("corcho-1"));
}
