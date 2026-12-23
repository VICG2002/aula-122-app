#include "cork_paper.h"

#include "theme/textures.h"

#include <array>
#include <mutex>
#include <QMutex>

#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>

#include <cmath>

namespace CorkPaper {
namespace {

constexpr int kSize = 512;

/** Ruido suave que se repite sin costura: celdas al azar, agrandadas con suavizado. */
QImage tileableNoise(int _cells, quint32 _seed)
{
    QRandomGenerator random(_seed);
    QImage cells(_cells, _cells, QImage::Format_Grayscale8);
    for (int y = 0; y < _cells; ++y) {
        for (int x = 0; x < _cells; ++x) {
            cells.scanLine(y)[x] = uchar(random.bounded(256));
        }
    }
    // Tres por tres, agrandado, y se toma el centro: las orillas casan con las de al lado.
    QImage big(_cells * 3, _cells * 3, QImage::Format_Grayscale8);
    for (int y = 0; y < big.height(); ++y) {
        for (int x = 0; x < big.width(); ++x) {
            big.scanLine(y)[x] = cells.constScanLine(y % _cells)[x % _cells];
        }
    }
    const QImage smooth = big.scaled(kSize * 3, kSize * 3, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return smooth.copy(kSize, kSize, kSize, kSize);
}

/** Ruido de grano: cada píxel al azar. */
QImage whiteNoise(quint32 _seed)
{
    QRandomGenerator random(_seed);
    QImage image(kSize, kSize, QImage::Format_Grayscale8);
    for (int y = 0; y < kSize; ++y) {
        uchar* line = image.scanLine(y);
        for (int x = 0; x < kSize; ++x) {
            line[x] = uchar(random.bounded(256));
        }
    }
    return image;
}

/** Fibras: trazos cortos y finos, repetidos en las orillas para que el mosaico no se corte. */
void drawFibers(QImage* _image, int _count, qreal _minLength, qreal _maxLength, int _darkness,
                quint32 _seed, qreal _bias)
{
    QRandomGenerator random(_seed);
    QPainter painter(_image);
    painter.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < _count; ++i) {
        const QPointF a(random.bounded(double(kSize)), random.bounded(double(kSize)));
        // _bias: cuánto tienden a ir de lado (la cartulina tiene veta).
        double angle = random.bounded(M_PI);
        angle = angle * (1 - _bias) + (random.bounded(0.5) - 0.25) * _bias;
        const qreal length = _minLength + random.bounded(_maxLength - _minLength);
        const QPointF b = a + QPointF(std::cos(angle), std::sin(angle)) * length;
        const QPointF bend = (a + b) / 2 + QPointF(random.bounded(4.0) - 2, random.bounded(4.0) - 2);
        QPainterPath path(a);
        path.quadTo(bend, b);
        const int alpha = 6 + random.bounded(_darkness);
        painter.setPen(QPen(QColor(0, 0, 0, alpha), 0.4 + random.bounded(0.45), Qt::SolidLine, Qt::RoundCap));
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                painter.drawPath(path.translated(dx * kSize, dy * kSize));
            }
        }
    }
}

/** Motas: puntitos más oscuros (restos de fibra), también envueltos. */
void drawSpecks(QImage* _image, int _count, int _darkness, quint32 _seed)
{
    QRandomGenerator random(_seed);
    QPainter painter(_image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    for (int i = 0; i < _count; ++i) {
        const QPointF p(random.bounded(double(kSize)), random.bounded(double(kSize)));
        const qreal r = 0.4 + random.bounded(0.9);
        painter.setBrush(QColor(60, 45, 30, 30 + random.bounded(_darkness)));
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                painter.drawEllipse(p + QPointF(dx * kSize, dy * kSize), r, r * 0.8);
            }
        }
    }
}

QImage build(Grain _grain)
{
    // Con las fotos de Adobe Stock del autor (`Textures`): el papel de un post-it, la cartulina de
    // una ficha (sin sus renglones) y el marco de una foto instantánea, ya listos para multiplicar.
    const QImage photo = Textures::image(_grain == Grain::PostIt ? "corcho-postit"
                                         : _grain == Grain::Card ? "corcho-ficha"
                                                                 : "corcho-foto");
    if (!photo.isNull()) {
        return photo.convertToFormat(QImage::Format_RGB32)
            .scaled(kSize, kSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    // Se arma en «cuánto oscurece» (0 = nada) y al final se vuelve blanco menos eso.
    struct Recipe {
        int cloudCells;
        qreal cloud;   //!< fuerza de las manchas suaves
        qreal grain;   //!< fuerza del grano fino
        int fibers, specks;
    };
    const Recipe recipe = _grain == Grain::PostIt ? Recipe{ 9, 16, 10, 0, 0 }
        : _grain == Grain::Card                   ? Recipe{ 14, 10, 14, 2200, 80 }
                                                  : Recipe{ 20, 5, 9, 0, 0 };
    const QImage cloud = tileableNoise(recipe.cloudCells, 11 + int(_grain));
    const QImage detail = tileableNoise(96, 23 + int(_grain));
    const QImage grain = whiteNoise(37 + int(_grain));
    QImage image(kSize, kSize, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < kSize; ++y) {
        const uchar* c = cloud.constScanLine(y);
        const uchar* d = detail.constScanLine(y);
        const uchar* g = grain.constScanLine(y);
        auto out = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < kSize; ++x) {
            const qreal dark = recipe.cloud * (c[x] / 255.0)
                + recipe.grain * 0.6 * (d[x] / 255.0) + recipe.grain * 0.4 * (g[x] / 255.0);
            const int v = qBound(0, 255 - int(dark), 255);
            out[x] = qRgb(v, v, v);
        }
    }
    if (recipe.fibers > 0) {
        drawFibers(&image, recipe.fibers, 3, 10, 12, 51, 0.35);
    }
    if (recipe.specks > 0) {
        drawSpecks(&image, recipe.specks, 60, 67);
    }
    return image;
}

/** Cada papel se hace una vez; si otro hilo lo está haciendo, se le espera. */
const QImage& made(Grain _grain)
{
    static std::array<std::once_flag, 3> flags;
    static std::array<QImage, 3> images;
    const auto i = size_t(_grain);
    std::call_once(flags[i], [&] { images[i] = build(_grain); });
    return images[i];
}

} // namespace

void warmUp()
{
    for (Grain grain : { Grain::PostIt, Grain::Card, Grain::PhotoBorder }) {
        made(grain);
    }
}

QImage image(Grain _grain, qreal _deviceScale)
{
    // Niveles: 512, 256, 128 y 64 píxeles (cada uno la mitad del anterior, promediado). Se usa el
    // que cae más cerca de un píxel por píxel de pantalla, así no se reduce al pintar.
    static QMutex mutex;
    static QImage tiles[3][4];
    const auto density = [](int _level) { return kSize / kTileUnits / (1 << _level); }; // píxeles por unidad
    int level = 0;
    while (level < 3 && density(level + 1) >= _deviceScale * 0.9) {
        ++level;
    }
    const QImage& whole = made(_grain); // puede esperar a otro hilo: fuera del candado
    QMutexLocker lock(&mutex);
    auto& levels = tiles[int(_grain)];
    for (int i = 0; i <= level; ++i) {
        if (levels[i].isNull()) {
            levels[i] = i == 0 ? whole : levels[i - 1].scaled(levels[i - 1].size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
    }
    return levels[level];
}

} // namespace CorkPaper
