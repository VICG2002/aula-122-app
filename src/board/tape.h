#pragma once

#include "storage/cork_board.h"
#include "theme/textures.h"

#include <QHash>
#include <QImage>
#include <QLinearGradient>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>

// La cinta adhesiva: la usan los papeles del corcho y las carpetas de la pantalla de proyectos.

namespace cork {

/** La cinta, de 1¼" × ½", va un poco arriba del punto de la chincheta (se sale del papel). */
constexpr qreal kTapeWidth = CorkBoard::inches(1.25);
constexpr qreal kTapeHeight = CorkBoard::inches(0.5);
constexpr qreal kTapeLift = 12;
/**
 * Las sombras sobre el corcho son café oscuro, no negras: una sombra toma el color de la
 * superficie donde cae (negro encima del café se ve gris y sucio).
 */
inline QColor shadowTint(int _alpha) { return QColor(52, 28, 8, _alpha); }

/**
 * Una tira de cinta de la foto de Adobe Stock (`Textures`, `corcho-cinta-N`), teñida del color de
 * la chincheta: sus arrugas y sus puntas rasgadas de verdad. Se hace una vez por tira y color.
 * Vacía si no están las fotos.
 */
inline QImage tapeStrip(uint _seed, const QColor& _color)
{
    static const int strips = Textures::count("corcho-cinta-");
    if (strips == 0) {
        return {};
    }
    static QMutex mutex;
    static QHash<quint64, QImage> made;
    const int index = int(_seed / 13 % uint(strips));
    const quint64 key = (quint64(index) << 32) | _color.rgba();
    QMutexLocker lock(&mutex);
    auto found = made.constFind(key);
    if (found != made.constEnd()) {
        return found.value();
    }
    QImage strip = Textures::image("corcho-cinta-" + QString::number(index))
                       .convertToFormat(QImage::Format_ARGB32);
    // El gris de la foto (225 = el tono de la cinta) da la luz y la sombra; el color, la chincheta.
    for (int y = 0; y < strip.height(); ++y) {
        auto line = reinterpret_cast<QRgb*>(strip.scanLine(y));
        for (int x = 0; x < strip.width(); ++x) {
            const qreal light = qRed(line[x]) / 225.0;
            // Pálida (la mitad de blanco: es papel teñido, no plástico de color) y traslúcida:
            // las arrugas, más opacas que lo liso.
            const auto channel = [light](int _c) {
                return qBound(0, int((_c * 0.55 + 255 * 0.45) * light), 255);
            };
            const qreal crease = qBound(0.0, std::abs(light - 1.0) * 2.5, 0.3);
            line[x] = qRgba(channel(_color.red()), channel(_color.green()), channel(_color.blue()),
                            int(qAlpha(line[x]) * (0.5 + crease)));
        }
    }
    strip = strip.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    made.insert(key, strip);
    return strip;
}

/** Un trozo de cinta adhesiva traslúcida, un poco chueco, con las puntas rasgadas. */
inline void drawTape(QPainter* _painter, const QPointF& _center, const QColor& _color, uint _seed)
{
    const qreal angle = int(_seed % 13) - 6; // de −6 a 6 grados
    const qreal w = kTapeWidth, h = kTapeHeight;
    _painter->save();
    _painter->translate(_center + QPointF(0, -kTapeLift));
    _painter->rotate(angle);
    if (const QImage strip = tapeStrip(_seed, _color); !strip.isNull()) {
        // Del ancho de la cinta; el alto, el de la tira (como sale de la foto).
        const qreal stripHeight = w * strip.height() / strip.width();
        const QRectF box(-w / 2, -stripHeight / 2, w, stripHeight);
        _painter->setRenderHint(QPainter::SmoothPixmapTransform);
        // Su sombra: la misma tira, oscura y corrida.
        QImage shadow = strip;
        {
            QPainter tint(&shadow);
            tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
            tint.fillRect(shadow.rect(), shadowTint(40));
        }
        _painter->drawImage(box.translated(0.6, 1.2), shadow);
        _painter->drawImage(box, strip);
        _painter->restore();
        return;
    }
    QPainterPath tape;
    // Orillas largas rectas; las cortas, en zigzag (cinta cortada a mano).
    tape.moveTo(-w / 2, -h / 2);
    tape.lineTo(w / 2, -h / 2);
    for (int i = 1; i <= 9; ++i) {
        tape.lineTo(w / 2 + ((i % 2) ? -2.2 : 0.5), -h / 2 + h * i / 9.0);
    }
    tape.lineTo(-w / 2, h / 2);
    for (int i = 8; i >= 0; --i) {
        tape.lineTo(-w / 2 + ((i % 2) ? 2.2 : -0.5), -h / 2 + h * i / 9.0);
    }
    tape.closeSubpath();
    _painter->setPen(Qt::NoPen);
    _painter->setBrush(shadowTint(30));
    _painter->drawPath(tape.translated(0.6, 1.2));
    QColor tint = _color;
    tint.setAlpha(110);
    _painter->setBrush(tint);
    _painter->drawPath(tape);
    // Brillo satinado y una orilla apenas más clara.
    QLinearGradient sheen(QPointF(0, -h / 2), QPointF(0, h / 2));
    sheen.setColorAt(0, QColor(255, 255, 255, 70));
    sheen.setColorAt(0.45, QColor(255, 255, 255, 18));
    sheen.setColorAt(1, QColor(255, 255, 255, 40));
    _painter->setBrush(sheen);
    _painter->drawPath(tape);
    _painter->setPen(QPen(QColor(255, 255, 255, 60), 0.6));
    _painter->drawLine(QPointF(-w / 2 + 1, -h / 2 + 0.4), QPointF(w / 2 - 1, -h / 2 + 0.4));
    _painter->restore();
}

} // namespace cork
