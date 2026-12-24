#include "cutting_mat.h"

#include "app/preferences.h"
#include "theme/parallel.h"
#include "theme/scratch.h"
#include "theme/textures.h"
#include "theme/turns.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QHash>
#include <QImage>
#include <QImageReader>
#include <QLinearGradient>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRadialGradient>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QScreen>
#include <QStandardPaths>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace {

/** El tapete es verde (Ajustes › General). Se lee una vez y al cambiarlo (`CuttingMat::reloadColor`). */
int s_green = -1;

bool green()
{
    if (s_green < 0) {
        s_green = Preferences::matColor() == "verde" ? 1 : 0;
    }
    return s_green == 1;
}

QColor vinyl(bool _green)
{
    // Azul: el del tapete de referencia (77, 162, 212), un poco más oscuro. Verde: el esmeralda.
    return _green ? QColor(0x1f, 0x6a, 0x47) : QColor(66, 148, 204);
}

/** Las líneas impresas: blanco azulado en el azul (el tapete de Adobe Stock que eligió el autor),
 *  blanco grisáceo en el verde (el tapete típico de papelería). */
QColor inkColor(bool _green)
{
    return _green ? QColor(214, 228, 220) : QColor(222, 240, 252);
}

/** Lo fino (cortes, mugre) se diseñó en una Retina al 100 %: 75 píxeles por centímetro. */
constexpr qreal kDesignPixelsPerCm = 75;

/**
 * El pedazo de tapete que se repite sin costura. Las líneas y los números no van en él (se pintan
 * nítidos a cualquier zoom), así que no tiene que cuadrar con la cuadrícula.
 */
constexpr int kTileWidthCm = 48;
constexpr int kTileHeightCm = 36;
/** Súbelo si cambia lo que pinta `bake`: las imágenes guardadas en la caché se rehacen. */
constexpr int kBakeVersion = 3;

/**
 * Ruido suave que se repite sin costura: valores al azar en una rejilla de `_cells` por lado,
 * interpolados con una curva suave. Da granitos redondos, no fibras.
 */
QVector<float> smoothNoise(int _side, int _cells, quint32 _seed)
{
    QRandomGenerator random(_seed);
    QVector<float> lattice(_cells * _cells);
    for (auto& v : lattice) {
        v = float(random.generateDouble() * 2 - 1);
    }
    auto at = [&](int _x, int _y) {
        return lattice[((_y % _cells + _cells) % _cells) * _cells + (_x % _cells + _cells) % _cells];
    };
    QVector<float> result(_side * _side);
    const float scale = float(_cells) / _side;
    for (int y = 0; y < _side; ++y) {
        const float fy = y * scale;
        const int y0 = int(fy);
        float ty = fy - y0;
        ty = ty * ty * (3 - 2 * ty);
        for (int x = 0; x < _side; ++x) {
            const float fx = x * scale;
            const int x0 = int(fx);
            float tx = fx - x0;
            tx = tx * tx * (3 - 2 * tx);
            const float top = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * tx;
            const float bottom = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * tx;
            result[y * _side + x] = top + (bottom - top) * ty;
        }
    }
    return result;
}

/** Un corte de cúter: un surco oscuro con la orilla clara al lado, que se pierde en las puntas. */
void drawCut(QPainter& _painter, const QPointF& _from, const QPointF& _to, qreal _strength, qreal _cm)
{
    const qreal width = std::max(1.0, _cm / kDesignPixelsPerCm);
    const QPointF along = _to - _from;
    const qreal length = std::hypot(along.x(), along.y());
    if (length <= 0) {
        return;
    }
    const QPointF normal(-along.y() / length, along.x() / length);
    auto taper = [&](const QColor& _color) {
        QLinearGradient gradient(_from, _to);
        QColor clear = _color;
        clear.setAlpha(0);
        gradient.setColorAt(0.0, clear);
        gradient.setColorAt(0.12, _color);
        gradient.setColorAt(0.85, _color);
        gradient.setColorAt(1.0, clear);
        QPen pen(QBrush(gradient), width);
        pen.setCapStyle(Qt::FlatCap);
        return pen;
    };
    const QPointF shift = normal * width;
    _painter.setPen(taper(QColor(8, 36, 22, int(85 * _strength))));
    _painter.drawLine(_from, _to);
    _painter.setPen(taper(QColor(230, 255, 240, int(62 * _strength))));
    _painter.drawLine(_from + shift, _to + shift);
}

enum class Use {
    Relief, //!< gris medio = nada; más claro, brillo; más oscuro, sombra
    Light, //!< solo lo claro (polvo, rayones), blanco
    Mask, //!< cuánta tinta queda (blanco = toda)
};

/** Una foto en gris a _size píxeles, hecha capa. */
QImage makeLayer(const QImage& _photo, Use _use, qreal _strength, const QSize& _size)
{
    const QImage gray = _photo.convertToFormat(QImage::Format_Grayscale8)
                            .scaled(_size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage image(_size, QImage::Format_ARGB32_Premultiplied);
    uchar* const bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    Parallel::rows(_size.height(), 64, [&](int _first, int _last) {
        for (int y = _first; y < _last; ++y) {
            const uchar* in = gray.constScanLine(y);
            auto out = reinterpret_cast<QRgb*>(bits + y * stride);
            for (int x = 0; x < _size.width(); ++x) {
                const int v = in[x];
                switch (_use) {
                case Use::Relief: {
                    const int alpha = std::min(255, int(std::abs(v - 128) * 2 * _strength));
                    const int c = v > 128 ? 255 : 0;
                    out[x] = qPremultiply(qRgba(c, c, c, alpha));
                    break;
                }
                case Use::Light:
                    out[x] = qPremultiply(qRgba(255, 255, 255, std::min(255, int(v * _strength))));
                    break;
                case Use::Mask: {
                    const int alpha = std::clamp(int(255 - (255 - v) * _strength), 0, 255);
                    out[x] = qRgba(alpha, alpha, alpha, alpha);
                    break;
                }
                }
            }
        }
    });
    return image;
}

/** La piel de naranja del vinil, de código: granitos en relieve y de muy poco contraste. */
QImage codeSkin(const QSize& _size)
{
    constexpr int kSide = 512;
    const auto fine = smoothNoise(kSide, 160, 1050);
    const auto broad = smoothNoise(kSide, 64, 122);
    QImage image(kSide, kSide, QImage::Format_ARGB32_Premultiplied);
    auto height = [&](int _x, int _y) {
        const int i = ((_y + kSide) % kSide) * kSide + (_x + kSide) % kSide;
        return fine[i] * 0.7f + broad[i] * 0.5f;
    };
    for (int y = 0; y < kSide; ++y) {
        auto line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < kSide; ++x) {
            const float slope = height(x, y) - height(x - 1, y - 1);
            const float v = slope * 1.4f + broad[y * kSide + x] * 0.22f;
            const int alpha = std::min(255, int(std::abs(v) * 11));
            const int c = v > 0 ? 255 : 0;
            line[x] = qPremultiply(qRgba(c, c, c, alpha));
        }
    }
    return image.scaled(_size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

/** Cuánto de la tinta queda en cada punto: poros, tramos pálidos y zonas gastadas, de código. */
QImage codeInkWear(const QSize& _size)
{
    constexpr int kSide = 512;
    const auto fine = smoothNoise(kSide, 220, 7);
    const auto middle = smoothNoise(kSide, 60, 8);
    const auto broad = smoothNoise(kSide, 10, 9);
    QImage image(kSide, kSide, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < kSide; ++y) {
        auto line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < kSide; ++x) {
            const int i = y * kSide + x;
            float keep = 0.86f + fine[i] * 0.20f + middle[i] * 0.10f;
            if (fine[i] < -0.62f) {
                keep *= 0.35f; // un poro sin tinta
            }
            if (broad[i] < -0.35f) {
                keep *= 1.0f + (broad[i] + 0.35f) * 1.2f; // gastado por el uso
            }
            const int alpha = std::clamp(int(keep * 255), 40, 255);
            line[x] = qRgba(alpha, alpha, alpha, alpha);
        }
    }
    return image.scaled(_size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

/** Repite _layer (que cabe un número entero de veces) por todo el pedazo. */
void tileOver(QPainter& _painter, const QImage& _layer, const QSize& _canvas, const QPoint& _shift = {})
{
    for (int y = -_shift.y(); y < _canvas.height(); y += _layer.height()) {
        for (int x = -_shift.x(); x < _canvas.width(); x += _layer.width()) {
            _painter.drawImage(x, y, _layer);
        }
    }
}

/**
 * Llena todo el pedazo con _layer sin que se note que se repite (el autor, 21-dic: «se nota cómo las vas
 * repitiendo»): parches de orilla difusa, cada uno de otro lugar de la foto, volteado o girado al azar,
 * que dan la vuelta al pedazo para que tampoco haya costura. El azar es fijo y va en proporciones, así
 * que cada mancha cae en el mismo centímetro a cualquier escala.
 */
QImage scattered(const QImage& _layer, const QSize& _canvas, quint32 _seed)
{
    QImage out(_canvas, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    {
        QPainter painter(&out);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        tileOver(painter, _layer, _canvas);
    }
    const QImage flipped = _layer.transformed(QTransform(0, 1, 1, 0, 0, 0)).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int side = std::min(_layer.width(), _layer.height()) * 9 / 10;
    if (side < 8) {
        return out;
    }
    // Cuánto cubre el parche en cada punto (0 a 256): lleno al centro, y se pierde hacia la orilla.
    QVector<int> mask(side * side);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const qreal dx = (x + 0.5) / side * 2 - 1, dy = (y + 0.5) / side * 2 - 1;
            const qreal wobble = 0.07 * std::sin(5 * std::atan2(dy, dx) + 1.3);
            const qreal t = std::clamp((1 - std::hypot(dx, dy) + wobble * std::hypot(dx, dy)) / 0.45, 0.0, 1.0);
            mask[y * side + x] = int(256 * t * t * (3 - 2 * t));
        }
    }
    QRandomGenerator random(_seed);
    const int columns = std::max(2, int(std::ceil(_canvas.width() / (side * 0.5))));
    const int rows = std::max(2, int(std::ceil(_canvas.height() / (side * 0.5))));
    QVector<int> order(columns * rows);
    std::iota(order.begin(), order.end(), 0);
    std::shuffle(order.begin(), order.end(), random);
    const int w = _canvas.width(), h = _canvas.height();
    // Primero dónde va cada parche (el azar, en su orden de siempre) y luego se pintan por franjas, entre los núcleos: en cada renglón
    // caen los mismos parches y en el mismo orden, así que no cambia ni un punto.
    struct Patch {
        int left, top, ox, oy;
        bool turned, mirrorX, mirrorY;
    };
    QVector<Patch> patches;
    patches.reserve(order.size());
    for (const int cell : std::as_const(order)) {
        const qreal jx = random.generateDouble() - 0.5, jy = random.generateDouble() - 0.5;
        Patch one;
        one.left = int(((cell % columns) + 0.6 * jx) * w / columns) + w;
        one.top = int(((cell / columns) + 0.6 * jy) * h / rows) + h;
        one.turned = random.bounded(2);
        const QImage& from = one.turned ? flipped : _layer;
        one.ox = int(random.generateDouble() * from.width());
        one.oy = int(random.generateDouble() * from.height());
        one.mirrorX = random.bounded(2);
        one.mirrorY = random.bounded(2);
        patches.append(one);
    }
    uchar* const bits = out.bits();
    const qsizetype stride = out.bytesPerLine();
    Parallel::rows(h, 48, [&](int _first, int _last) {
        for (const Patch& one : std::as_const(patches)) {
            const QImage& from = one.turned ? flipped : _layer;
            const int fw = from.width(), fh = from.height();
            for (int y = 0; y < side; ++y) {
                const int row = (one.top + y) % h;
                if (row < _first || row >= _last) {
                    continue;
                }
                const int sy = (one.oy + (one.mirrorY ? side - 1 - y : y)) % fh;
                const auto in = reinterpret_cast<const QRgb*>(from.constScanLine(sy));
                auto line = reinterpret_cast<QRgb*>(bits + row * stride);
                for (int x = 0; x < side; ++x) {
                    const uint k = uint(mask[y * side + x]);
                    if (k == 0) {
                        continue;
                    }
                    const QRgb a = in[(one.ox + (one.mirrorX ? side - 1 - x : x)) % fw];
                    QRgb& b = line[(one.left + x) % w];
                    const uint low = (((a & 0xff00ff) * k + (b & 0xff00ff) * (256 - k)) >> 8) & 0xff00ff;
                    const uint high = (((a >> 8) & 0xff00ff) * k + ((b >> 8) & 0xff00ff) * (256 - k)) & 0xff00ff00;
                    b = low | high;
                }
            }
        }
    });
    return out;
}

/**
 * El pedazo de tapete, a _px píxeles por cm. Con _inked, como si estuviera impreso entero: es lo que
 * asoma por las líneas y los números, así que la tinta trae su poro, y los cortes y el polvo le
 * pasan por encima, sin pintar nada de eso en cada cuadro.
 */
QImage bake(bool _green, bool _inked, int _px)
{
    const QSize size(kTileWidthCm * _px, kTileHeightCm * _px);
    QImage image(size, QImage::Format_RGB32);
    image.fill(vinyl(_green));
    QPainter painter(&image);
    const auto part = [_px](qreal _w, qreal _h) { return QSize(int(_w * _px), int(_h * _px)); };

    // La piel del plástico. Con las fotos de Adobe Stock (`Textures`), el plástico mate rayado y el
    // desgaste del tapete usado; las medidas, para que quepan enteras en el pedazo.
    const QImage skin = Textures::image("tapete-piel");
    const bool photos = !skin.isNull();
    if (photos) {
        painter.drawImage(0, 0, scattered(makeLayer(skin, Use::Relief, 0.30, part(12, 12)), size, 11));
        painter.drawImage(0, 0, scattered(makeLayer(Textures::image("tapete-manchas"), Use::Relief, 0.12, part(24, 18)), size, 12));
    } else {
        painter.drawImage(0, 0, scattered(codeSkin(part(6, 6)), size, 13));
    }

    if (_inked) {
        // Serigrafía sobre vinil: no agarra parejo y se gasta con el uso.
        QImage ink(size, QImage::Format_ARGB32_Premultiplied);
        QColor color = inkColor(_green);
        color.setAlpha(205);
        ink.fill(color);
        QPainter wear(&ink);
        wear.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        wear.drawImage(0, 0, scattered(codeInkWear(part(6, 6)), size, 14));
        const QImage pores = Textures::image("tapete-tinta");
        if (!pores.isNull()) {
            wear.drawImage(0, 0, scattered(makeLayer(pores, Use::Mask, 0.75, part(12, 9)), size, 15));
        }
        wear.end();
        painter.drawImage(0, 0, ink);
    }
    if (photos) {
        painter.drawImage(0, 0, scattered(makeLayer(Textures::image("tapete-polvo"), Use::Light, 0.16, part(24, 18)), size, 16));
        painter.drawImage(0, 0, scattered(makeLayer(Textures::image("tapete-rayones"), Use::Light, 0.20, part(16, 18)), size, 17));
    }

    // Cortes, manchas y mugre: un azar fijo por bloque de 6 cm. Los bloques se numeran dando la
    // vuelta al pedazo, y se pintan también los de fuera que entran: así no hay costura.
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal cm = _px;
    const qreal block = 6 * cm;
    const int columns = kTileWidthCm / 6;
    const int rows = kTileHeightCm / 6;
    for (int by = -3; by < rows + 3; ++by) {
        for (int bx = -3; bx < columns + 3; ++bx) {
            const int wx = (bx + columns) % columns;
            const int wy = (by + rows) % rows;
            QRandomGenerator random(quint32(wx * 73856093) ^ quint32(wy * 19349663) ^ 0x1050u);
            const QPointF corner(bx * block, by * block);
            const auto spot = [&] {
                const qreal x = random.generateDouble() * block;
                const qreal y = random.generateDouble() * block;
                return corner + QPointF(x, y);
            };

            // Cortes de cúter: casi siempre siguiendo la regla, algunos a 45°, pocos sueltos.
            const int cuts = random.bounded(10) < 6 ? 1 : (random.bounded(10) < 3 ? 2 : 0);
            for (int c = 0; c < cuts; ++c) {
                const QPointF start = spot();
                const qreal length = (random.bounded(10) < 6) ? (1.5 + random.generateDouble() * 3.5) * cm
                                                              : (5 + random.generateDouble() * 9) * cm;
                const int kind = random.bounded(10);
                qreal angle = kind < 7 ? (random.bounded(2) * 90.0) : (kind < 9 ? 45.0 : random.bounded(180));
                angle += (random.generateDouble() - 0.5) * 1.4;
                const qreal rad = qDegreesToRadians(angle);
                const qreal strength = random.bounded(10) < 4 ? 0.45 : 0.9; // unos ya cicatrizados
                drawCut(painter, start, start + QPointF(std::cos(rad), std::sin(rad)) * length, strength, cm);
            }
            // Polvo de código, si no hay fotos: nubes blanquecinas de varios manchones encimados.
            if (random.bounded(100) < 30 && !photos) {
                const QPointF center = spot();
                const int puffs = 3 + random.bounded(5);
                for (int k = 0; k < puffs; ++k) {
                    const qreal dx = (random.generateDouble() - 0.5) * 4 * cm;
                    const qreal dy = (random.generateDouble() - 0.5) * 3 * cm;
                    const QPointF at = center + QPointF(dx, dy);
                    const qreal radius = (0.8 + random.generateDouble() * 2.6) * cm;
                    const int alpha = 6 + random.bounded(12);
                    QRadialGradient dust(at, radius);
                    dust.setColorAt(0.0, QColor(225, 235, 230, alpha));
                    dust.setColorAt(0.5, QColor(225, 235, 230, alpha / 2));
                    dust.setColorAt(1.0, QColor(225, 235, 230, 0));
                    painter.fillRect(QRectF(at - QPointF(radius, radius), QSizeF(2 * radius, 2 * radius)), dust);
                }
            }
            // Manchas oscuras alargadas, de tinta o grafito.
            if (random.bounded(100) < 16) {
                const QPointF center = spot();
                const qreal length = (0.6 + random.generateDouble() * 2.2) * cm;
                const qreal width = (0.08 + random.generateDouble() * 0.25) * cm;
                const qreal angle = random.bounded(180);
                const int alpha = 55 + random.bounded(60);
                painter.save();
                painter.translate(center);
                painter.rotate(angle);
                painter.scale(1.0, width / length);
                QRadialGradient smudge(QPointF(0, 0), length / 2);
                smudge.setColorAt(0.0, QColor(28, 40, 58, alpha));
                smudge.setColorAt(0.6, QColor(28, 40, 58, alpha / 2));
                smudge.setColorAt(1.0, QColor(28, 40, 58, 0));
                painter.setPen(Qt::NoPen);
                painter.setBrush(smudge);
                painter.drawEllipse(QPointF(0, 0), length / 2, length / 2);
                painter.restore();
            }
            // Puntitos de mugre.
            const int specks = 2 + random.bounded(6);
            painter.setPen(Qt::NoPen);
            for (int k = 0; k < specks; ++k) {
                const QPointF at = spot();
                const qreal r = std::max(0.5, (0.6 + random.generateDouble() * 1.4) * cm / kDesignPixelsPerCm / 2);
                const int tone = random.bounded(10);
                painter.setBrush(tone < 6       ? QColor(15, 30, 25, 90)
                                     : tone < 9 ? QColor(210, 235, 225, 60)
                                                : QColor(220, 200, 90, 90));
                painter.drawEllipse(at, r, r);
            }
        }
    }
    return image;
}

/** La imagen de la caché de la Mac; si no está (o cambiaron las fotos), se hace y se guarda. */
QImage bakedImage(bool _green, bool _inked, int _px, int _halvings = 0)
{
    const QSize full(kTileWidthCm * _px, kTileHeightCm * _px);
    const QSize wanted(full.width() >> _halvings, full.height() >> _halvings);
    QCryptographicHash stamp(QCryptographicHash::Md5);
    stamp.addData(QByteArray::number(kBakeVersion));
    for (const char* name : { "tapete-piel", "tapete-manchas", "tapete-tinta", "tapete-polvo", "tapete-rayones" }) {
        const QFileInfo info(Textures::folder() + "/" + name + ".png");
        stamp.addData(info.exists() ? QByteArray::number(info.size())
                              + QByteArray::number(info.lastModified().toMSecsSinceEpoch())
                                    : QByteArray("-"));
    }
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/tapete";
    const QString file = QString("%1/%2-%3-%4-%5.jpg")
                             .arg(folder, _green ? "verde" : "azul", _inked ? "tinta" : "vinil")
                             .arg(_px)
                             .arg(QString::fromLatin1(stamp.result().toHex().left(10)));
    // Reducida, de su propio archivo: abrir la grande y pedirla chica cuesta casi lo mismo que entera (hay que descomprimirla toda).
    const QString small = file.chopped(4) + QStringLiteral("-r%1.jpg").arg(_halvings);
    const auto keep = [folder](const QImage& _image, const QString& _file, int _quality) {
        if (QDir().mkpath(folder)) {
            QSaveFile out(_file);
            if (out.open(QIODevice::WriteOnly) && _image.save(&out, "JPG", _quality)) {
                out.commit();
            }
        }
    };
    // Guardar va aparte y sin prisa: la mesa no espera a que se comprima.
    const auto keepLater = [keep](const QImage& _image, const QString& _file, int _quality) {
        Turns::line(Turns::Turn::Quiet).start([=] { keep(_image, _file, _quality); });
    };
    if (_halvings > 0) {
        if (const QImage image(small); image.size() == wanted) {
            return image;
        }
    }
    if (QImageReader reader(file); reader.size() == full) {
        if (_halvings > 0) {
            reader.setScaledSize(wanted);
        }
        if (const QImage image = reader.read(); image.size() == wanted) {
            if (_halvings > 0) {
                keepLater(image, small, 95);
            }
            return image;
        }
    }
    const QImage image = bake(_green, _inked, _px);
    keepLater(image, file, 93);
    if (_halvings == 0) {
        return image;
    }
    const QImage reduced = image.scaled(wanted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    keepLater(reduced, small, 95);
    return reduced;
}

/** El contorno de un número de la regla, en cm, con la línea de base en 0 (y su ancho). */
QPainterPath numberPath(int _number)
{
    static QMutex mutex; // la cuadrícula se pinta entre varios núcleos
    static QHash<int, QPainterPath> made;
    QMutexLocker lock(&mutex);
    auto found = made.find(_number);
    if (found == made.end()) {
        QFont font(QStringLiteral("Helvetica"));
        font.setPixelSize(100);
        QPainterPath path;
        path.addText(0, 0, font, QString::number(_number));
        found = made.insert(_number, QTransform::fromScale(0.0034, 0.0034).map(path));
    }
    return *found;
}

} // namespace

CuttingMat& CuttingMat::instance()
{
    static CuttingMat mat;
    return mat;
}

QColor CuttingMat::baseColor()
{
    return vinyl(green());
}

void CuttingMat::reloadColor()
{
    s_green = -1;
}

QPointF CuttingMat::gridOrigin(qreal _pixelsPerCm)
{
    return { 1.2 * _pixelsPerCm, 1.2 * _pixelsPerCm };
}

qreal CuttingMat::pixelsPerCm(const QWidget* _widget)
{
    // Para capturas sin ventana: la pantalla virtual no tiene medida física.
    // La pantalla de proyectos se ve al 75 % del tamaño real (el autor, 21-dic: «alejar la ventana de
    // proyectos un 25 % para dejar ver más tarjetas»): todo se mide con este centímetro, así que
    // tapete, cuadrícula, tarjetas, post-it y logo se alejan juntos y siguen en la cuadrícula.
    constexpr qreal kViewScale = 0.75;
    static const qreal forced = qEnvironmentVariable("AULA_PIXELES_POR_CM").toDouble();
    if (forced > 0) {
        return forced * kViewScale;
    }
    qreal dpi = 0;
    if (const QScreen* screen = _widget ? _widget->screen() : QGuiApplication::primaryScreen()) {
        dpi = screen->physicalDotsPerInch();
    }
    if (!(dpi > 0)) {
        dpi = 96;
    }
    return std::clamp(dpi / 2.54, 24.0, 80.0) * kViewScale;
}

void CuttingMat::warmUp()
{
    if (const QScreen* screen = QGuiApplication::primaryScreen()) {
        instance().preload(texelsPerCm(pixelsPerCm(nullptr), screen->devicePixelRatio()), {});
    }
}

int CuttingMat::texelsPerCm(qreal _pixelsPerCm, qreal _ratio)
{
    // Al 100 % cada píxel de la imagen es uno de pantalla: ahí no hay nada que escalar.
    return std::clamp(int(std::round(_pixelsPerCm * _ratio)), 32, 96);
}

void CuttingMat::preload(int _texelsPerCm, const std::function<void()>& _done)
{
    const bool isGreen = green();
    if (!m_vinyl || m_texels != _texelsPerCm || m_isGreen != isGreen) {
        m_texels = _texelsPerCm;
        m_isGreen = isGreen;
        m_vinyl = std::make_unique<BoardTexture>([isGreen, _texelsPerCm](int _halvings) { return bakedImage(isGreen, false, _texelsPerCm, _halvings); },
                                                 _texelsPerCm, vinyl(isGreen));
        m_ink = std::make_unique<BoardTexture>([isGreen, _texelsPerCm](int _halvings) { return bakedImage(isGreen, true, _texelsPerCm, _halvings); },
                                               _texelsPerCm, inkColor(isGreen));
        const QSize size(kTileWidthCm * _texelsPerCm, kTileHeightCm * _texelsPerCm);
        m_vinyl->setImageSize(size);
        m_ink->setImageSize(size);
        m_vinyl->setSketch(QStringLiteral("tapete-%1-%2-%3-%4").arg(isGreen ? "verde" : "azul").arg(_texelsPerCm).arg(kBakeVersion)
                               .arg(QFileInfo(Textures::folder()).lastModified().toMSecsSinceEpoch()));
    }
    m_vinyl->preload(_done);
    m_ink->preload(_done);
}

QImage CuttingMat::still(bool _green, const QSize& _size)
{
    // El centímetro que hace falta para que el pedazo cubra todo sin repetirse.
    const int px = std::max({ 54, int(std::ceil(_size.width() / qreal(kTileWidthCm))),
                              int(std::ceil(_size.height() / qreal(kTileHeightCm))) });
    QImage image = bakedImage(_green, false, px).copy(QRect(QPoint(), _size)).convertToFormat(QImage::Format_RGB32);
    const QImage ink = bakedImage(_green, true, px);
    QPainter painter(&image);
    const qreal scale = px / kDesignPixelsPerCm;
    for (const bool fifth : { false, true }) {
        const int width = std::max(fifth ? 2 : 1, qRound((fifth ? 3 : 2) * scale));
        painter.setOpacity(fifth ? 1.0 : 0.66);
        for (int cm = 0; cm * px < std::max(_size.width(), _size.height()); ++cm) {
            if ((cm % 5 == 2) != fifth) { // la gruesa no cae justo en la orilla de la ventana
                continue;
            }
            const int at = cm * px - width / 2;
            painter.drawImage(QPoint(at, 0), ink, QRect(at, 0, width, _size.height()));
            painter.drawImage(QPoint(0, at), ink, QRect(0, at, _size.width(), width));
        }
    }
    return image;
}

void CuttingMat::wake()
{
    if (m_vinyl) {
        m_vinyl->wake();
        m_ink->wake();
    }
}

bool CuttingMat::ready() const
{
    return m_vinyl && m_vinyl->ready() && m_ink->ready();
}

bool CuttingMat::pending() const
{
    return !ready() || m_vinyl->exactPending();
}

void CuttingMat::paint(QPainter* _painter, const QRectF& _area, qreal _pixelsPerCm, qreal _ratio,
                       bool _settled, QWidget* _viewport)
{
    if (!m_vinyl) {
        preload(texelsPerCm(_pixelsPerCm, _ratio));
    }
    // Todo se pinta en un lienzo propio: el tapete y, encima, la cuadrícula por franjas entre los núcleos; al final se
    // copia tal cual. En un solo núcleo la cuadrícula se llevaba hasta 11 ms de un cuadro (el autor, 22-dic: «debe correr a
    // 60 fps»).
    const QTransform base = _painter->transform();
    const QRect there = base.mapRect(_area).toAlignedRect();
    if (there.isEmpty()) {
        return;
    }
    static Scratch canvas; // se reusa; solo el hilo de la interfaz
    const QSize pixels = (QSizeF(there.size()) * _ratio).toSize();
    QImage& big = canvas.at(pixels, QImage::Format_RGB32);
    uchar* const bits = big.bits();
    const auto stride = big.bytesPerLine();
    QImage sheet(bits, pixels.width(), pixels.height(), stride, QImage::Format_RGB32);
    sheet.setDevicePixelRatio(_ratio);
    const QTransform inside = base * QTransform::fromTranslate(-there.x(), -there.y());
    {
        QPainter painter(&sheet);
        painter.setTransform(inside);
        m_vinyl->paint(&painter, inside.inverted().mapRect(QRectF(QPointF(), QSizeF(there.size()))), _pixelsPerCm, _ratio, _settled, _viewport);
    }
    const QPixmap level = m_ink->ready() ? m_ink->levelPixmap(_pixelsPerCm * _ratio, _settled, _viewport) : QPixmap();
    Parallel::rows(pixels.height(), 96, [&](int _from, int _to) {
        QImage band(bits + _from * stride, pixels.width(), _to - _from, stride, QImage::Format_RGB32);
        band.setDevicePixelRatio(_ratio);
        QPainter painter(&band);
        painter.setTransform(inside * QTransform::fromTranslate(0, -_from / _ratio));
        // Un centímetro de más: una raya que empieza en la franja de junto también se ve en esta.
        const QRectF seen = painter.transform().inverted().mapRect(QRectF(0, 0, there.width(), (_to - _from) / _ratio));
        printGrid(&painter, seen.adjusted(-1, -1, 1, 1), _pixelsPerCm, _ratio, level, Part::Lines);
    });
    // Los números de la regla de arriba, por columnas: por franjas le tocaban todos a un solo núcleo.
    if (const int high = std::min(pixels.height(), int(std::ceil(inside.map(gridOrigin(1.0)).y() * _ratio))); high > 0) {
        Parallel::rows(pixels.width(), 256, [&](int _from, int _to) {
            QImage band(bits + _from * 4, _to - _from, high, stride, QImage::Format_RGB32);
            band.setDevicePixelRatio(_ratio);
            QPainter painter(&band);
            painter.setTransform(inside * QTransform::fromTranslate(-_from / _ratio, 0));
            const QRectF seen = painter.transform().inverted().mapRect(QRectF(0, 0, (_to - _from) / _ratio, high / _ratio));
            printGrid(&painter, seen.adjusted(-1, -1, 1, 1), _pixelsPerCm, _ratio, level, Part::TopNumbers);
        });
    }
    _painter->save();
    _painter->resetTransform();
    _painter->setRenderHint(QPainter::SmoothPixmapTransform); // Motion::kExactCopy
    _painter->drawImage(QPointF(there.topLeft()), sheet);
    _painter->restore();
}

void CuttingMat::printGrid(QPainter* _painter, const QRectF& _area, qreal _pixelsPerCm, qreal _ratio, const QPixmap& level, Part _part) const
{
    // Lo impreso: cuadrícula, reglas y números. Cada línea es un rectángulo por el que asoma el
    // tapete «impreso entero» (`bake`), así que la tinta lleva su textura y sale nítida a cualquier
    // zoom. Se alinea a los píxeles de pantalla, con su grosor en centímetros (nunca menos de uno).
    const qreal scale = _pixelsPerCm * _ratio;
    const QTransform world = _painter->transform();
    const QPointF zero = gridOrigin(1.0);
    QBrush brush;
    if (!level.isNull()) {
        brush = QBrush(level);
        // De píxeles de la imagen a píxeles de la pantalla.
        const qreal k = kTileWidthCm * _pixelsPerCm / level.width() * level.devicePixelRatio();
        QTransform toScreen;
        toScreen.translate(world.dx(), world.dy());
        toScreen.scale(k, k);
        brush.setTransform(toScreen);
    } else {
        QColor flat = inkColor(m_isGreen);
        flat.setAlpha(170);
        brush = QBrush(flat);
    }
    _painter->save();
    _painter->resetTransform();
    _painter->setRenderHint(QPainter::Antialiasing, false);
    _painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
    _painter->setPen(Qt::NoPen);
    const auto snapped = [_ratio](qreal _v) { return std::round(_v * _ratio) / _ratio; };
    const auto thickness = [&](qreal _designPixels, qreal _least) {
        return std::max(_least, std::round(_designPixels * scale / kDesignPixelsPerCm)) / _ratio;
    };
    const auto sx = [&](qreal _cm) { return world.dx() + _cm * _pixelsPerCm; };
    const auto sy = [&](qreal _cm) { return world.dy() + _cm * _pixelsPerCm; };
    const QRectF seen(QPointF(sx(_area.left()), sy(_area.top())), QPointF(sx(_area.right()), sy(_area.bottom())));
    const qreal thin = thickness(2, 1), thick = thickness(3, 2), mark = thickness(1.6, 1);
    // De lejos, un píxel es más que su grosor de verdad: se aclara para que no se vea más marcada.
    const auto strength = [&](qreal _designPixels, qreal _width) {
        return std::clamp(_designPixels * scale / kDesignPixelsPerCm / (_width * _ratio), 0.55, 1.0);
    };
    const qreal top = std::max(seen.top(), sy(zero.y()));
    const qreal left = std::max(seen.left(), sx(zero.x()));
    // Cada línea se copia de la imagen entintada, pedazo por pedazo: rellenarla con la brocha costaba
    // diez veces más en las verticales, y de lejos hay cientos.
    const qreal tileW = kTileWidthCm * _pixelsPerCm;
    const qreal tileH = level.isNull() ? 1 : tileW * level.height() / level.width();
    const auto line = [&](const QRectF& _rect) {
        if (level.isNull()) {
            _painter->fillRect(_rect, brush);
            return;
        }
        const qreal k = level.width() / tileW;
        for (qreal j = std::floor((_rect.top() - world.dy()) / tileH); world.dy() + j * tileH < _rect.bottom(); ++j) {
            for (qreal i = std::floor((_rect.left() - world.dx()) / tileW); world.dx() + i * tileW < _rect.right(); ++i) {
                const QRectF tile(world.dx() + i * tileW, world.dy() + j * tileH, tileW, tileH);
                // El corte entre dos pedazos cae en un píxel entero: ni hueco ni encimado.
                const QRectF part(QPointF(std::max(_rect.left(), snapped(tile.left())),
                                          std::max(_rect.top(), snapped(tile.top()))),
                                  QPointF(std::min(_rect.right(), snapped(tile.right())),
                                          std::min(_rect.bottom(), snapped(tile.bottom()))));
                if (part.width() <= 0 || part.height() <= 0) {
                    continue;
                }
                QRectF source((part.topLeft() - tile.topLeft()) * k, part.size() * k);
                source.moveLeft(std::clamp(source.left(), 0.0, std::max(0.0, level.width() - source.width())));
                source.moveTop(std::clamp(source.top(), 0.0, std::max(0.0, level.height() - source.height())));
                _painter->drawPixmap(part, level, source);
            }
        }
    };
    const auto vertical = [&](qreal _cm, qreal _from, qreal _to, qreal _width) {
        const qreal x = snapped(sx(_cm) - _width / 2);
        line(QRectF(x, snapped(_from), _width, snapped(_to) - snapped(_from)));
    };
    const auto horizontal = [&](qreal _cm, qreal _from, qreal _to, qreal _width) {
        const qreal y = snapped(sy(_cm) - _width / 2);
        line(QRectF(snapped(_from), y, snapped(_to) - snapped(_from), _width));
    };
    const int i0 = std::max(0, int(std::floor(_area.left() - zero.x())));
    const int i1 = int(std::ceil(_area.right() - zero.x()));
    const int j0 = std::max(0, int(std::floor(_area.top() - zero.y())));
    const int j1 = int(std::ceil(_area.bottom() - zero.y()));
    // Todas de la misma tinta; la de cada 5 cm (y el marco, la línea 0) más gruesa y más cargada.
    // De lejos las de cada centímetro se van desvaneciendo y quedan las de cada 5.
    const qreal fine = std::clamp((_pixelsPerCm - 5.0) / 6.0, 0.0, 1.0);
    const int each = _pixelsPerCm < 16 ? 5 : 1; // los números, solo los que caben
    for (const bool fifth : { false, true }) {
        if (_part == Part::TopNumbers || (!fifth && fine <= 0)) {
            continue;
        }
        const qreal width = fifth ? thick : thin;
        _painter->setOpacity(fifth ? strength(3, thick) : 0.66 * fine * strength(2, thin));
        for (int i = i0; i <= i1; ++i) {
            if ((i % 5 == 0) == fifth) {
                vertical(zero.x() + i, top, seen.bottom(), width);
            }
        }
        for (int j = j0; j <= j1; ++j) {
            if ((j % 5 == 0) == fifth) {
                horizontal(zero.y() + j, left, seen.right(), width);
            }
        }
    }
    // Las reglas, en las orillas de arriba y de la izquierda: marcas de medio y de un centímetro,
    // y los números desde el 0.
    _painter->setOpacity(0.85 * fine);
    if (_part == Part::Lines && _area.top() < zero.y()) {
        for (int i = i0 * 2; i <= i1 * 2 && fine > 0; ++i) {
            vertical(zero.x() + i / 2.0, sy(zero.y() - (i % 2 ? 0.16 : 0.28)), sy(zero.y()), mark);
        }
    }
    if (_part == Part::Lines && _area.left() < zero.x()) {
        for (int j = j0 * 2; j <= j1 * 2 && fine > 0; ++j) {
            horizontal(zero.y() + j / 2.0, sx(zero.x() - (j % 2 ? 0.16 : 0.28)), sx(zero.x()), mark);
        }
    }
    _painter->setOpacity(1);
    _painter->setRenderHint(QPainter::Antialiasing, true);
    const auto number = [&](int _n, const QPointF& _at) {
        const QTransform place(_pixelsPerCm, 0, 0, _pixelsPerCm, sx(_at.x()), sy(_at.y()));
        _painter->fillPath(place.map(numberPath(_n)), brush);
    };
    if (_part == Part::TopNumbers && _area.top() < zero.y() - 0.28) {
        for (int i = i0 - i0 % each; i <= i1; i += each) {
            const QRectF box = numberPath(i).boundingRect();
            number(i, QPointF(zero.x() + i - box.center().x(), zero.y() - 0.38));
        }
    }
    if (_part == Part::Lines && _area.left() < zero.x() - 0.28) {
        for (int j = j0 - j0 % each; j <= j1; j += each) {
            const QRectF box = numberPath(j).boundingRect();
            number(j, QPointF(zero.x() - 0.36 - box.right(), zero.y() + j - box.center().y()));
        }
    }
    _painter->restore();
}
