#include "ink_wear.h"

#include "theme/textures.h"

#include <QCoreApplication>
#include <QHash>
#include <QThread>
#include <QMutex>
#include <QPainter>
#include <QRandomGenerator>

#include <algorithm>
#include <cmath>

namespace InkWear {
namespace {

constexpr qreal kTileCm = 3.0;

/** El grano en gris (255 = la tinta queda), 512 px, que se repite sin costura. */
QImage grain()
{
    static const QImage made = [] {
        const QImage photo = Textures::image("tapete-tinta");
        if (!photo.isNull()) {
            // La foto es casi toda blanca (poros sueltos): para letras de 2 mm hace falta más poro.
            QImage gray = photo.convertToFormat(QImage::Format_Grayscale8)
                              .scaled(512, 512, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            for (int y = 0; y < gray.height(); ++y) {
                uchar* line = gray.scanLine(y);
                for (int x = 0; x < gray.width(); ++x) {
                    line[x] = uchar(std::clamp(255 - (255 - line[x]) * 3, 40, 255));
                }
            }
            return gray;
        }
        // Sin la foto: poros de un ruido suave (celdas al azar agrandadas) y puntitos sueltos.
        QRandomGenerator random(0x1a7a);
        constexpr int kCells = 96;
        QImage cells(kCells * 3, kCells * 3, QImage::Format_Grayscale8);
        QImage base(kCells, kCells, QImage::Format_Grayscale8);
        for (int y = 0; y < kCells; ++y) {
            for (int x = 0; x < kCells; ++x) {
                base.scanLine(y)[x] = uchar(random.bounded(256));
            }
        }
        for (int y = 0; y < cells.height(); ++y) {
            for (int x = 0; x < cells.width(); ++x) {
                cells.scanLine(y)[x] = base.constScanLine(y % kCells)[x % kCells];
            }
        }
        const QImage smooth = cells.scaled(1536, 1536, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                  .copy(512, 512, 512, 512);
        QImage out(512, 512, QImage::Format_Grayscale8);
        for (int y = 0; y < 512; ++y) {
            const uchar* in = smooth.constScanLine(y);
            uchar* line = out.scanLine(y);
            for (int x = 0; x < 512; ++x) {
                int v = in[x] < 70 ? 90 : 255 - std::max(0, 150 - in[x]) / 2;
                if (random.bounded(100) < 3) {
                    v = 120;
                }
                line[x] = uchar(v);
            }
        }
        return out;
    }();
    return made;
}

/** La máscara (alfa = cuánto queda) para una escala y un tipo de tinta. */
QImage mask(int _side, Kind _kind)
{
    static QMutex mutex;
    static QHash<qint64, QImage> made;
    const qint64 key = (qint64(_side) << 2) | int(_kind);
    QMutexLocker lock(&mutex);
    if (auto found = made.constFind(key); found != made.constEnd()) {
        return found.value();
    }
    if (made.size() > 24) {
        made.clear();
    }
    const QImage gray = grain().scaled(_side, _side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    // Imprenta: el poro de la foto casi entero. Pluma: la mitad (tinta que varía, casi sin huecos).
    const qreal strength = _kind == Kind::Print ? 0.8 : 0.55;
    QImage image(_side, _side, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < _side; ++y) {
        const uchar* in = gray.constScanLine(y);
        auto out = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < _side; ++x) {
            int a = std::clamp(int(255 - (255 - in[x]) * strength), 0, 255);
            if (_kind == Kind::Marker) {
                // Vetas: el mismo renglón del grano, estirado a lo largo (va y vuelve: sin costura).
                const int along = int((1 - std::cos(2 * M_PI * x / _side)) * _side / 16);
                a = std::clamp(int(255 - (255 - in[along]) * 0.22 - (255 - in[x]) * 0.05), 0, 255);
            }
            out[x] = qRgba(a, a, a, a);
        }
    }
    made.insert(key, image);
    return image;
}

} // namespace

void warmUp()
{
    grain();
}

void bleed(QImage* _layer, qreal _pixelsPerCm)
{
    const QImage sharp = _layer->copy();
    const qreal grow = 0.005 * _pixelsPerCm; // 0,05 mm por lado
    QPainter painter(_layer);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (int i = 0; i < 8; ++i) {
        const qreal angle = i * M_PI / 4;
        painter.drawImage(QPointF(std::cos(angle) * grow, std::sin(angle) * grow), sharp);
    }
    // Por dentro, un poco menos cargado y con el brillo del plástico en diagonal; la orilla se queda oscura.
    QImage inside = sharp;
    {
        QPainter tint(&inside);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        QLinearGradient sheen(0, 0, 1.1 * _pixelsPerCm, 0.7 * _pixelsPerCm);
        sheen.setSpread(QGradient::ReflectSpread);
        sheen.setColorAt(0, QColor(70, 66, 92, 14));
        sheen.setColorAt(0.75, QColor(70, 66, 92, 34));
        sheen.setColorAt(1, QColor(150, 146, 180, 78));
        tint.fillRect(inside.rect(), sheen);
    }
    painter.drawImage(QPointF(0, 0), inside);
}

void apply(QImage* _layer, const QRectF& _area, qreal _pixelsPerCm, Kind _kind, uint _seed,
           qreal _amount)
{
    if (_amount <= 0) {
        return;
    }
    const qreal dpr = _layer->devicePixelRatio();
    // El tamaño del mosaico va en escalones de 6 % (2^(1/12)): con el zoom del corcho saldría de
    // todos los tamaños, y cada uno es una máscara más que hacer y guardar.
    const qreal exact = std::max(32.0, kTileCm * _pixelsPerCm * dpr);
    const int side = int(std::round(std::pow(2.0, std::round(std::log2(exact) * 12) / 12)));
    const qreal logical = side / dpr;
    const QPointF shift((_seed % 997) / 997.0 * logical, (_seed / 997 % 991) / 991.0 * logical);
    QPainter painter(_layer);
    painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    painter.setOpacity(std::min<qreal>(1.0, _amount)); // la mezcla: lo liso por (1 − x), lo gastado por x
    if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
        // Fuera del hilo de la interfaz (las carpetas de Proyectos): sin QPixmap.
        QBrush brush(mask(side, _kind));
        brush.setTransform(QTransform(1 / dpr, 0, 0, 1 / dpr, _area.left() - shift.x(), _area.top() - shift.y()));
        painter.setPen(Qt::NoPen);
        painter.fillRect(_area, brush);
        return;
    }
    // La imagen de pantalla de la máscara se hace una vez por escala.
    static QHash<qint64, QPixmap> pixmaps;
    const qint64 key = (qint64(side) << 2) | int(_kind);
    auto found = pixmaps.find(key);
    if (found == pixmaps.end()) {
        if (pixmaps.size() > 24) {
            pixmaps.clear();
        }
        found = pixmaps.insert(key, QPixmap::fromImage(mask(side, _kind)));
    }
    QPixmap tile = found.value();
    tile.setDevicePixelRatio(dpr);
    painter.drawTiledPixmap(_area, tile, shift);
}

} // namespace InkWear
