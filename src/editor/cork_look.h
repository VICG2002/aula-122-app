#pragma once

#include "cork_documents.h"
#include "cork_paper.h"
#include "credential.h"

#include "board/tape.h"
#include "theme/ink_wear.h"
#include "theme/parallel.h"
#include "theme/theme.h"
#include "theme/widgets.h"

#include <QSet>
#include <QFileInfo>
#include <QHash>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

#include <cmath>

// Cómo se ve cada cosa del corcho: chinchetas, sombras, grano del papel y el papel entero (`cork::NoteLook`).

namespace cork {

constexpr qreal kMinZoom = 0.08;
/** El radio con que se dibujan las chinchetas antes de llevarlas a su medida (pinScale). */
constexpr qreal kPinRadius = 7.5;
/** Un milímetro, en unidades del corcho (una pulgada son 200/3: el post-it de 3" mide 200). */
constexpr qreal kMm = CorkBoard::kUnitsPerInch / 25.4;
/**
 * Las medidas de verdad (el autor, 20-dic): la cabeza de una chincheta de bola mide unos 9 mm y la
 * de una tachuela 9,5 mm (3/8"); la bola de un alfiler de mapa, unos 6 mm; la cinta adhesiva es
 * de 1/2" de ancho, en un trozo de 1¼".
 */
inline qreal pinRadius(CorkBoard::PinStyle _style)
{
    switch (_style) {
    case CorkBoard::PinStyle::Tack:
        return 9.5 * kMm / 2;
    case CorkBoard::PinStyle::MapPin:
        return 6 * kMm / 2;
    case CorkBoard::PinStyle::Tape:
        return CorkBoard::inches(0.5) / 2;
    case CorkBoard::PinStyle::Ball:
        break;
    }
    return 9 * kMm / 2;
}
/** Cuánto se agranda el dibujo de cada sujeción para llegar a su medida. */
inline qreal pinScale(CorkBoard::PinStyle _style)
{
    switch (_style) {
    case CorkBoard::PinStyle::Tack:
        return pinRadius(_style) / (kPinRadius * 1.12);
    case CorkBoard::PinStyle::MapPin:
        return pinRadius(_style) / (kPinRadius * 0.95);
    case CorkBoard::PinStyle::Tape:
        return 1.0;
    case CorkBoard::PinStyle::Ball:
        break;
    }
    return pinRadius(_style) / kPinRadius;
}
/** Hasta dónde baja la sujeción desde su punto (para que el texto empiece debajo). */
inline qreal pinBottom(CorkBoard::PinStyle _style)
{
    switch (_style) {
    case CorkBoard::PinStyle::MapPin:
        return 2; // la bola va arriba a la izquierda; abajo solo asoma el mango
    case CorkBoard::PinStyle::Tape:
        return kTapeHeight / 2 - kTapeLift;
    default:
        return pinRadius(_style);
    }
}
/** El área donde un clic toma la chincheta. */
inline qreal pinGrab(CorkBoard::PinStyle _style)
{
    return _style == CorkBoard::PinStyle::Tape ? 28 : qMax<qreal>(18, pinRadius(_style) + 7);
}
/** Dónde va el punto de la chincheta, desde la orilla de arriba del papel. */
constexpr qreal kPinTop = 20;
constexpr qreal kGrip = 18;
constexpr qreal kPhotoBorder = 8;
/** Los hilos van detrás de todos los papeles (la chincheta, que la pinta cada papel, encima). */
constexpr qreal kThreadZ = -1e7;
/** El hilo que se está tendiendo, encima de todo mientras se arrastra. */
constexpr qreal kDraggedThreadZ = 1e9;
constexpr auto kIconDelete = u8"\U000F01B4";
inline const QColor kInk("#26231F");
inline const QColor kPinColor("#C23B2E");
/** El resaltado de lo elegido: el azul de la interfaz, claro para que se lea sobre el corcho. */
inline const QColor kSelection("#4F95FF");
constexpr auto kViewKey = "corcho/vista/";
/** Con qué se guarda el boceto de un papel (`Sketches`). */
inline QString sketchKeyFor(const QString& _project, const QString& _noteId)
{
    return QStringLiteral("corcho|%1|%2").arg(_project, _noteId);
}
constexpr auto kPostItColorKey = "corcho/color-postit";
constexpr auto kThreadColorKey = "corcho/color-hilo";
constexpr auto kPinColorKey = "corcho/color-chincheta";
constexpr auto kPinStyleKey = "corcho/estilo-chincheta";
/** El texto del post-it empieza debajo de donde va la chincheta. */
constexpr qreal kPostItTextTop = 32;

/** Medidas del texto: el post-it, letra grande; la ficha, renglones de 22 unidades. */
constexpr qreal kPostItFont = 19;
constexpr qreal kCardFont = 15;
constexpr qreal kCardLine = 22;
constexpr qreal kCardHeader = 40; //!< la raya roja de las fichas con renglones
/** Las letras quedan apenas encima de la raya, como escritas a mano sobre ella. */
constexpr qreal kBaselineLift = 1.5;

inline bool isImageFile(const QString& _path)
{
    const QString suffix = QFileInfo(_path).suffix().toLower();
    return QImageReader::supportedImageFormats().contains(suffix.toLatin1())
        || suffix == QLatin1String("jpg") || suffix == QLatin1String("heic");
}

inline QIcon swatch(const QColor& _color, int _size = 16, bool _ring = true)
{
    QPixmap pixmap((QSizeF(_size, _size) * Widgets::iconRatio()).toSize());
    pixmap.setDevicePixelRatio(Widgets::iconRatio());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(_ring ? QPen(QColor(0, 0, 0, 60), 1) : Qt::NoPen);
    painter.setBrush(_color);
    painter.drawEllipse(QRectF(1, 1, _size - 2, _size - 2));
    return QIcon(pixmap);
}

/** El dibujo de una ficha pequeña (para el botón y el menú). */
inline QIcon cardIcon(CorkBoard::Ruling _ruling, const QColor& _line)
{
    const int w = 22, h = 15;
    QPixmap pixmap((QSizeF(w, h) * Widgets::iconRatio()).toSize());
    pixmap.setDevicePixelRatio(Widgets::iconRatio());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF r(0.5, 0.5, w - 1, h - 1);
    painter.setPen(QPen(QColor(0, 0, 0, 70), 0.8));
    painter.setBrush(QColor("#FBFAF5"));
    painter.drawRoundedRect(r, 1.5, 1.5);
    painter.setPen(QPen(_line, 0.8));
    if (_ruling == CorkBoard::Ruling::Lines) {
        painter.setPen(QPen(QColor("#D9544D"), 0.9));
        painter.drawLine(QPointF(2, 4.5), QPointF(w - 2, 4.5));
        painter.setPen(QPen(_line, 0.8));
        for (qreal y = 7.5; y < h - 1; y += 3) {
            painter.drawLine(QPointF(2, y), QPointF(w - 2, y));
        }
    } else if (_ruling == CorkBoard::Ruling::Grid) {
        for (qreal y = 3.5; y < h - 1; y += 3) {
            painter.drawLine(QPointF(1, y), QPointF(w - 1, y));
        }
        for (qreal x = 3.5; x < w - 1; x += 3) {
            painter.drawLine(QPointF(x, 1), QPointF(x, h - 1));
        }
    }
    return QIcon(pixmap);
}

/** Un post-it chico para la barra: un cuadro del color con su sombra. */
inline QIcon postItIcon(const QColor& _color)
{
    const int w = 18, h = 18;
    QPixmap pixmap((QSizeF(w, h) * Widgets::iconRatio()).toSize());
    pixmap.setDevicePixelRatio(Widgets::iconRatio());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 60));
    painter.drawRect(QRectF(2.5, 3, 14, 14));
    painter.setBrush(_color);
    painter.drawRect(QRectF(1.5, 1.5, 14, 14));
    painter.setBrush(QColor(255, 255, 255, 50));
    painter.drawRect(QRectF(1.5, 1.5, 14, 3));
    return QIcon(pixmap);
}

/** Iconos de trazo para la barra (recortar, documentos, disposición del texto). */
enum class Glyph { More, Deck, Plus, Crop, Documents, AlignLeft, AlignCenter, AlignRight, AlignTop, AlignMiddle, AlignBottom, Edit, Previous, Next };
inline QIcon glyph(Glyph _glyph, const QColor& _color, int _size = 18)
{
    QPixmap pixmap((QSizeF(_size, _size) * Widgets::iconRatio()).toSize());
    pixmap.setDevicePixelRatio(Widgets::iconRatio());
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(_size / 18.0, _size / 18.0);
    QPen pen(_color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    switch (_glyph) {
    case Glyph::More:
        p.setPen(Qt::NoPen);
        p.setBrush(_color);
        for (int i = 0; i < 3; ++i) {
            p.drawEllipse(QPointF(4 + i * 5, 9), 1.6, 1.6);
        }
        break;
    case Glyph::Deck: // fichas encimadas
        p.drawRoundedRect(QRectF(2, 7.5, 11, 8), 1.2, 1.2);
        p.drawPolyline(QPolygonF({ QPointF(4.6, 5), QPointF(15.6, 5), QPointF(15.6, 12.4) }));
        p.drawPolyline(QPolygonF({ QPointF(7.2, 2.4), QPointF(17, 2.4), QPointF(17, 9.4) }));
        break;
    case Glyph::Plus:
        p.drawLine(QPointF(9, 3.5), QPointF(9, 14.5));
        p.drawLine(QPointF(3.5, 9), QPointF(14.5, 9));
        break;
    case Glyph::Crop:
        p.drawPolyline(QPolygonF({ QPointF(5, 1.5), QPointF(5, 13), QPointF(16.5, 13) }));
        p.drawPolyline(QPolygonF({ QPointF(1.5, 5), QPointF(13, 5), QPointF(13, 16.5) }));
        break;
    case Glyph::Documents:
        p.drawRoundedRect(QRectF(5.5, 2, 10, 13), 1.2, 1.2);
        p.drawPolyline(QPolygonF({ QPointF(3, 5), QPointF(3, 16.5), QPointF(12, 16.5) }));
        p.setPen(QPen(_color, 1.1, Qt::SolidLine, Qt::RoundCap));
        for (qreal y = 5.5; y < 13; y += 2.5) {
            p.drawLine(QPointF(7.8, y), QPointF(13.2, y));
        }
        break;
    case Glyph::Previous:
    case Glyph::Next: {
        p.setPen(QPen(_color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const qreal x = _glyph == Glyph::Previous ? 11.5 : 6.5;
        const qreal tip = _glyph == Glyph::Previous ? 5.5 : 12.5;
        p.drawPolyline(QPolygonF({ QPointF(x, 3), QPointF(tip, 9), QPointF(x, 15) }));
        break;
    }
    case Glyph::Edit:
        // Un lápiz: el cuerpo, la punta y la raya de la goma.
        p.drawPolygon(QPolygonF({ QPointF(2.6, 15.4), QPointF(3.6, 11.4), QPointF(12.2, 2.8), QPointF(15.2, 5.8), QPointF(6.6, 14.4) }));
        p.drawLine(QPointF(10.1, 4.9), QPointF(13.1, 7.9));
        break;
    case Glyph::AlignLeft:
    case Glyph::AlignCenter:
    case Glyph::AlignRight: {
        const qreal widths[] = { 13, 9, 13, 7 };
        for (int i = 0; i < 4; ++i) {
            const qreal w = widths[i];
            const qreal x = _glyph == Glyph::AlignLeft ? 2.5 : _glyph == Glyph::AlignRight ? 15.5 - w : 9 - w / 2;
            p.drawLine(QPointF(x, 3.5 + i * 3.7), QPointF(x + w, 3.5 + i * 3.7));
        }
        break;
    }
    case Glyph::AlignTop:
    case Glyph::AlignMiddle:
    case Glyph::AlignBottom: {
        p.setPen(QPen(_color, 1.1));
        p.drawRoundedRect(QRectF(2, 2, 14, 14), 2, 2);
        p.setPen(pen);
        const qreal top = _glyph == Glyph::AlignTop ? 5 : _glyph == Glyph::AlignMiddle ? 7.6 : 10.2;
        p.drawLine(QPointF(5, top), QPointF(13, top));
        p.drawLine(QPointF(5, top + 2.8), QPointF(11, top + 2.8));
        break;
    }
    }
    return QIcon(pixmap);
}

/**
 * La polaroid del botón de fotos, a color y con papel de foto (el autor, 22-dic): un atardecer en los cerros,
 * tonos un poco apagados, grano, orillas más oscuras y el brillo del papel en diagonal.
 */
inline QIcon polaroidIcon(int _size)
{
    constexpr int kFine = 8; // se pinta grande y se reduce: a este tamaño la textura sale de promediar
    QImage big(26 * kFine, 26 * kFine, QImage::Format_ARGB32_Premultiplied);
    big.fill(Qt::transparent);
    {
        QPainter p(&big);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(kFine, kFine);
        p.translate(13, 13);
        p.rotate(-5);
        p.setPen(Qt::NoPen);
        const QRectF card(-9.6, -11.4, 19.2, 22.8);
        for (int i = 3; i >= 1; --i) {
            p.setBrush(QColor(0, 0, 0, 26));
            p.drawRoundedRect(card.translated(0.3, 0.5).adjusted(-i * 0.3, -i * 0.2, i * 0.3, i * 0.35), 1.2, 1.2);
        }
        QLinearGradient paper(card.topLeft(), card.bottomRight());
        paper.setColorAt(0, QColor("#FFFDF6"));
        paper.setColorAt(1, QColor("#E6DFCF"));
        p.setBrush(paper);
        p.drawRoundedRect(card, 0.9, 0.9);

        const QRectF photo(-7.9, -9.7, 15.8, 15.2);
        p.setClipRect(photo);
        QLinearGradient sky(photo.topLeft(), photo.bottomLeft());
        sky.setColorAt(0, QColor("#3F7F9E"));
        sky.setColorAt(0.42, QColor("#8FB7AE"));
        sky.setColorAt(0.68, QColor("#F0B46C"));
        p.fillRect(photo, sky);
        QRadialGradient glow(QPointF(3, -1.6), 6);
        glow.setColorAt(0, QColor(255, 226, 150, 210));
        glow.setColorAt(1, QColor(255, 200, 120, 0));
        p.fillRect(photo, glow);
        p.setBrush(QColor("#FFF0BE"));
        p.drawEllipse(QPointF(3, -1.6), 2, 2);
        const auto hill = [&p](const QColor& _color, std::initializer_list<QPointF> _tops) {
            QPainterPath path(QPointF(-9, 7));
            QPointF last(-9, 1.5);
            path.lineTo(last);
            for (const QPointF& top : _tops) {
                path.cubicTo(last + QPointF((top.x() - last.x()) / 2, 0), top - QPointF((top.x() - last.x()) / 2, 0), top);
                last = top;
            }
            path.lineTo(9, 7);
            path.closeSubpath();
            p.setBrush(_color);
            p.drawPath(path);
        };
        hill(QColor("#A4705F"), { { -3.6, -1.4 }, { 1, 1.8 }, { 5.6, 0.2 }, { 9, 2 } });
        hill(QColor("#4F6B4E"), { { -5, 3.2 }, { 0, 1.9 }, { 5, 3.8 }, { 9, 2.6 } });
        hill(QColor("#2C4338"), { { -5, 3.4 }, { 1, 4.8 }, { 9, 3.7 } });
        QRadialGradient dark(photo.center(), 12);
        dark.setColorAt(0.5, QColor(30, 16, 10, 0));
        dark.setColorAt(1, QColor(30, 16, 10, 120));
        p.fillRect(photo, dark);
        // El grano de la copia: puntos claros y oscuros, siempre los mismos.
        quint32 dice = 122;
        const auto next = [&dice] { return (dice = dice * 1664525 + 1013904223) >> 8; };
        for (int i = 0; i < 700; ++i) {
            const QPointF at(photo.x() + (next() % 1000) / 1000.0 * photo.width(), photo.y() + (next() % 1000) / 1000.0 * photo.height());
            p.setBrush(next() % 2 ? QColor(255, 244, 220, 46) : QColor(20, 10, 10, 46));
            p.drawRect(QRectF(at, QSizeF(0.5, 0.5)));
        }
        // El brillo del papel.
        QLinearGradient shine(photo.topLeft(), photo.topLeft() + QPointF(13, 11));
        shine.setColorAt(0, QColor(255, 255, 255, 105));
        shine.setColorAt(0.36, QColor(255, 255, 255, 42));
        shine.setColorAt(0.37, QColor(255, 255, 255, 0));
        p.fillRect(photo, shine);
        p.setClipping(false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(60, 44, 30, 70), 0.3));
        p.drawRect(photo);
    }
    QIcon icon;
    for (int ratio : { 1, 2, 3 }) {
        QPixmap one = QPixmap::fromImage(big.scaled(_size * ratio, _size * ratio, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        one.setDevicePixelRatio(ratio);
        icon.addPixmap(one);
    }
    return icon;
}

/** La tachuela de la foto de Adobe Stock, teñida: 128 es su color, arriba el brillo y abajo la sombra. Vacía si no está. */
inline QImage tackPhoto(const QColor& _color)
{
    static QMutex mutex;
    static QHash<QRgb, QImage> made;
    QMutexLocker lock(&mutex);
    if (const auto found = made.constFind(_color.rgba()); found != made.constEnd()) {
        return found.value();
    }
    QImage photo = Textures::image("corcho-tachuela").convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < photo.height(); ++y) {
        auto line = reinterpret_cast<QRgb*>(photo.scanLine(y));
        for (int x = 0; x < photo.width(); ++x) {
            const qreal light = qRed(line[x]) / 128.0;
            const auto channel = [light](int _c) { return qBound(0, int(light <= 1 ? _c * light : _c + (255 - _c) * (light - 1)), 255); };
            line[x] = qRgba(channel(_color.red()), channel(_color.green()), channel(_color.blue()), qAlpha(line[x]));
        }
    }
    photo = photo.convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    made.insert(_color.rgba(), photo);
    return photo;
}

/** Una tachuela vista desde arriba: disco plano con borde, un aro de luz y el hoyito del clavo. */
inline void drawTack(QPainter* _painter, const QPointF& _center, const QColor& _color)
{
    const qreal r = kPinRadius * 1.12;
    _painter->setPen(Qt::NoPen);
    _painter->setBrush(shadowTint(60));
    _painter->drawEllipse(_center + QPointF(1.2, 1.8), r, r);
    if (const QImage photo = tackPhoto(_color); !photo.isNull()) {
        _painter->setRenderHint(QPainter::SmoothPixmapTransform);
        _painter->drawImage(QRectF(_center - QPointF(r, r), QSizeF(2 * r, 2 * r)), photo);
        return;
    }
    QLinearGradient rim(_center - QPointF(r, r), _center + QPointF(r, r));
    rim.setColorAt(0, _color.lighter(135));
    rim.setColorAt(1, _color.darker(170));
    _painter->setBrush(rim);
    _painter->drawEllipse(_center, r, r);
    QLinearGradient face(_center + QPointF(r, r), _center - QPointF(r, r));
    face.setColorAt(0, _color.lighter(112));
    face.setColorAt(1, _color.darker(118));
    _painter->setBrush(face);
    _painter->drawEllipse(_center, r * 0.8, r * 0.8);
    _painter->setPen(QPen(QColor(255, 255, 255, 95), 0.7));
    _painter->setBrush(Qt::NoBrush);
    _painter->drawArc(QRectF(_center - QPointF(r * 0.62, r * 0.62), QSizeF(r * 1.24, r * 1.24)), 70 * 16, 110 * 16);
    _painter->setPen(Qt::NoPen);
    _painter->setBrush(_color.darker(190));
    _painter->drawEllipse(_center, 1.1, 1.1);
}

/** Un alfiler de mapa: cabeza redonda grande sobre un mango corto, visto en diagonal. */
inline void drawMapPin(QPainter* _painter, const QPointF& _center, const QColor& _color)
{
    const QPointF top = _center + QPointF(-2.5, -7.5);
    _painter->setPen(Qt::NoPen);
    // Sombra de la cabeza, caída a la derecha y abajo (luz de arriba a la izquierda).
    QRadialGradient shade(_center + QPointF(6, 6), 8);
    shade.setColorAt(0, shadowTint(70));
    shade.setColorAt(1, shadowTint(0));
    _painter->setBrush(shade);
    _painter->drawEllipse(_center + QPointF(6, 6), 8, 7);
    // El mango, de metal, saliendo del papel.
    _painter->setPen(QPen(QColor(150, 150, 150), 1.6, Qt::SolidLine, Qt::RoundCap));
    _painter->drawLine(_center, top + QPointF(1, 2));
    _painter->setPen(QPen(QColor(235, 235, 235, 200), 0.5, Qt::SolidLine, Qt::RoundCap));
    _painter->drawLine(_center + QPointF(-0.4, -0.2), top + QPointF(0.6, 2));
    _painter->setPen(Qt::NoPen);
    // La cabeza: una esfera.
    const qreal r = kPinRadius * 0.95;
    QRadialGradient head(top - QPointF(r * 0.35, r * 0.4), r * 1.5);
    head.setColorAt(0, _color.lighter(165));
    head.setColorAt(0.45, _color);
    head.setColorAt(1, _color.darker(165));
    _painter->setBrush(head);
    _painter->drawEllipse(top, r, r);
    _painter->setBrush(QColor(255, 255, 255, 170));
    _painter->drawEllipse(top - QPointF(r * 0.38, r * 0.42), r * 0.26, r * 0.2);
}

/** Una chincheta: cabeza redonda con brillo y su sombra en el corcho. */
inline void drawPin(QPainter* _painter, const QPointF& _center, const QColor& _color,
                    CorkBoard::PinStyle _style = CorkBoard::PinStyle::Ball, uint _seed = 0)
{
    _painter->save();
    if (_style != CorkBoard::PinStyle::Tape) {
        _painter->translate(_center);
        _painter->scale(pinScale(_style), pinScale(_style));
        _painter->translate(-_center);
    }
    if (_style != CorkBoard::PinStyle::Ball) {
        switch (_style) {
        case CorkBoard::PinStyle::Tack:
            drawTack(_painter, _center, _color);
            break;
        case CorkBoard::PinStyle::MapPin:
            drawMapPin(_painter, _center, _color);
            break;
        default:
            drawTape(_painter, _center, _color, _seed);
            break;
        }
        _painter->restore();
        return;
    }
    _painter->setPen(Qt::NoPen);
    _painter->setBrush(shadowTint(60));
    _painter->drawEllipse(_center + QPointF(2.2, 3.2), kPinRadius, kPinRadius * 0.92);
    QRadialGradient gradient(_center - QPointF(kPinRadius * 0.35, kPinRadius * 0.4),
                             kPinRadius * 1.5);
    gradient.setColorAt(0, _color.lighter(165));
    gradient.setColorAt(0.45, _color);
    gradient.setColorAt(1, _color.darker(160));
    _painter->setBrush(gradient);
    _painter->drawEllipse(_center, kPinRadius, kPinRadius);
    _painter->setBrush(QColor(255, 255, 255, 170));
    _painter->drawEllipse(_center - QPointF(kPinRadius * 0.38, kPinRadius * 0.42),
                          kPinRadius * 0.26, kPinRadius * 0.22);
    _painter->restore();
}

/**
 * Una chincheta chica para la barra y los menús. Se dibuja grande, se recorta a lo pintado y se
 * acomoda centrada: así ninguna sujeción se sale del botón (el alfiler se cortaba arriba).
 */
inline QIcon pinSwatch(const QColor& _color, CorkBoard::PinStyle _style = CorkBoard::PinStyle::Ball,
                       int _size = 18)
{
    QImage big(160, 160, QImage::Format_ARGB32_Premultiplied);
    big.fill(Qt::transparent);
    {
        QPainter painter(&big);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(80, 80);
        painter.scale(1.6, 1.6);
        painter.translate(-20, -20);
        drawPin(&painter, QPointF(20, 20), _color, _style, 3);
    }
    QRect used;
    for (int y = 0; y < big.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(big.constScanLine(y));
        for (int x = 0; x < big.width(); ++x) {
            if (qAlpha(line[x]) > 24) {
                used |= QRect(x, y, 1, 1);
            }
        }
    }
    QPixmap pixmap((QSizeF(_size, _size) * Widgets::iconRatio()).toSize());
    pixmap.setDevicePixelRatio(Widgets::iconRatio());
    pixmap.fill(Qt::transparent);
    if (used.isValid()) {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const QSizeF fitted = QSizeF(used.size()).scaled(QSizeF(_size - 1, _size - 1), Qt::KeepAspectRatio);
        const QRectF target(QPointF((_size - fitted.width()) / 2, (_size - fitted.height()) / 2), fitted);
        painter.drawImage(target, big, used);
    }
    return QIcon(pixmap);
}

/** Un tramo de hilo para los menús. */
inline QIcon threadSwatch(const QColor& _color)
{
    QPixmap pixmap(44, 32);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath path(QPointF(2, 5));
    path.quadTo(QPointF(11, 16), QPointF(20, 5));
    painter.setPen(QPen(shadowTint(80), 3.25, Qt::SolidLine, Qt::RoundCap));
    painter.drawPath(path.translated(0.6, 1.2));
    painter.setPen(QPen(_color.darker(115), 3.0, Qt::SolidLine, Qt::RoundCap));
    painter.drawPath(path);
    QColor ridge = _color.lightness() > 200 ? QColor(255, 255, 255) : _color.lighter(150);
    painter.setPen(QPen(ridge, 0.6, Qt::SolidLine, Qt::FlatCap));
    for (int i = 1; i < 12; ++i) {
        const qreal t = i / 12.0;
        const QPointF at = path.pointAtPercent(t);
        const qreal angle = qDegreesToRadians(-path.angleAtPercent(t));
        const QPointF along(std::cos(angle), std::sin(angle));
        const QPointF across(-along.y(), along.x());
        painter.drawLine(at - across * 1.0 - along * 0.6, at + across * 1.0 + along * 0.6);
    }
    return QIcon(pixmap);
}

/**
 * La textura del papel encima de su color (multiplicar: solo oscurece). Se desvanece al alejarse,
 * cuando ya no se distinguiría y solo haría moiré. _seed corre el mosaico para que dos papeles
 * iguales no tengan las mismas fibras en el mismo lugar.
 */
inline void drawPaperGrain(QPainter* _painter, const QRectF& _rect, CorkPaper::Grain _grain,
                           qreal _deviceScale, uint _seed, qreal _strength = 1.0)
{
    const qreal fade = qBound(0.0, (_deviceScale - 0.35) / 0.5, 1.0);
    if (fade <= 0) {
        return;
    }
    _painter->save();
    _painter->setClipRect(_rect, Qt::IntersectClip);
    _painter->setCompositionMode(QPainter::CompositionMode_Multiply);
    _painter->setOpacity(_painter->opacity() * fade * _strength);
    const QPointF offset((_seed % 251) * 1.0, ((_seed / 251) % 241) * 1.0);
    // Con un pincel de imagen (y no de QPixmap): esto se pinta también en otros hilos.
    const QImage tile = CorkPaper::image(_grain, _deviceScale);
    QBrush brush(tile);
    const qreal k = CorkPaper::kTileUnits / tile.width(); // mida lo que mida la imagen, el mosaico abarca lo mismo
    brush.setTransform(QTransform(k, 0, 0, k, _rect.left() - offset.x(), _rect.top() - offset.y()));
    _painter->fillRect(_rect, brush);
    _painter->restore();
}

/**
 * Un píxel de pantalla en unidades del corcho, para que contornos y halos midan lo mismo a
 * cualquier zoom; con tope, porque todo lo pintado tiene que caber en boundingRect.
 */
inline qreal screenUnit(qreal _lod) { return qMin<qreal>(4.0, 1.0 / qMax<qreal>(0.01, _lod)); }

/** Las capas de la sombra, como estaban: cuatro rectángulos redondeados translúcidos. */
inline void drawPaperShadowLayers(QPainter* _painter, const QRectF& _rect, bool _lifted)
{
    _painter->save();
    _painter->setPen(Qt::NoPen);
    const qreal lift = _lifted ? 2.0 : 1.0;
    for (int i = 0; i < 4; ++i) {
        const qreal grow = (i + 1) * 1.6 * lift;
        _painter->setBrush(shadowTint(_lifted ? 19 : 24));
        _painter->drawRoundedRect(
            _rect.translated(1.5 * lift, 3.0 * lift).adjusted(-grow + 2, -grow + 3, grow - 2, grow),
            3 + grow, 3 + grow);
    }
    _painter->restore();
}

/**
 * Sombra suave bajo un papel. Las capas se pintan una vez por tamaño de pantalla sobre un papel
 * chico y se estiran por sus orillas (nueve pedazos, sin el centro, que tapa el papel): llenar
 * las capas con suavizado era la mitad de lo que costaba rehacer la imagen de un papel
 * (21-dic, noche, perfil con 2000 fotos). Se ve igual.
 */
inline void drawPaperShadow(QPainter* _painter, const QRectF& _rect, bool _lifted)
{
    constexpr qreal kSide = 80; // el papel chico, en unidades
    constexpr qreal kOut = 20, kOutBottom = 30, kIn = 20; // lo que sale y lo que entra de cada orilla
    const QTransform world = _painter->worldTransform();
    const qreal scale = std::sqrt(std::abs(world.determinant()));
    if (qEnvironmentVariableIsSet("AULA_SOMBRA_CAPAS") || world.type() > QTransform::TxScale || _rect.width() < 2 * kIn + 1 || _rect.height() < 2 * kIn + 1
        || scale <= 0.5) { // de lejos las capas miden menos de un píxel: estiradas salían más claras o más oscuras
        drawPaperShadowLayers(_painter, _rect, _lifted);
        return;
    }
    const int bucket = qMax(1, qRound(scale * 16));
    static QMutex mutex; // la piden varios hilos
    static QHash<int, QImage> cache;
    QMutexLocker lock(&mutex);
    const int key = bucket * 2 + (_lifted ? 1 : 0);
    auto found = cache.find(key);
    if (found == cache.end()) {
        if (cache.size() > 64) {
            cache.clear();
        }
        const qreal s = bucket / 16.0;
        const QRectF outer(-kOut, -kOut, kSide + 2 * kOut, kSide + kOut + kOutBottom);
        QImage image(QSize(qCeil(outer.width() * s), qCeil(outer.height() * s)), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(image.width() / outer.width(), image.height() / outer.height());
        painter.translate(-outer.topLeft());
        drawPaperShadowLayers(&painter, QRectF(0, 0, kSide, kSide), _lifted);
        painter.end();
        found = cache.insert(key, image);
    }
    const QImage image = *found;
    lock.unlock();
    // Unidades del papel chico → píxeles de su imagen.
    const qreal kx = image.width() / (kSide + 2 * kOut);
    const qreal ky = image.height() / (kSide + kOut + kOutBottom);
    // Las columnas y filas de los nueve pedazos: en el papel chico y en el de verdad.
    const qreal sx[4] = {-kOut, kIn, kSide - kIn, kSide + kOut};
    const qreal sy[4] = {-kOut, kIn, kSide - kIn, kSide + kOutBottom};
    const qreal tx[4] = {_rect.left() - kOut, _rect.left() + kIn, _rect.right() - kIn, _rect.right() + kOut};
    const qreal ty[4] = {_rect.top() - kOut, _rect.top() + kIn, _rect.bottom() - kIn, _rect.bottom() + kOutBottom};
    _painter->save();
    _painter->setRenderHint(QPainter::SmoothPixmapTransform);
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            if (row == 1 && column == 1) {
                continue; // el centro lo tapa el papel
            }
            const QRectF target(QPointF(tx[column], ty[row]), QPointF(tx[column + 1], ty[row + 1]));
            const QRectF source(QPointF((sx[column] + kOut) * kx, (sy[row] + kOut) * ky),
                                QPointF((sx[column + 1] + kOut) * kx, (sy[row + 1] + kOut) * ky));
            _painter->drawImage(target, image, source);
        }
    }
    _painter->restore();
}


/**
 * Un papel del corcho como se ve, en puros valores (el autor, 22-dic: «un sistema para manejar los gráficos y una lógica muy
 * sólida»): se arma en el hilo de la interfaz (`CorkNote::lookAt`) y se pinta en cualquiera. Aquí no se pide ni se busca nada;
 * lo que falte (la foto, la página) llega después y el papel se vuelve a dibujar.
 *
 * Para un elemento nuevo basta su `case` en `paint`: el hilo aparte, el boceto borroso del primer cuadro, el fundido y las
 * medidas según el zoom ya los tiene.
 */
struct NoteLook {
    CorkBoard::Item item;
    QSizeF size;
    bool lifted = false;
    bool pinned = false;
    QPointF pinAt;
    QColor pinColor;
    int deckTotal = 0;
    QImage photo;
    bool photoMissing = false;
    QRectF photoArea;
    QRectF photoCrop;
    QImage document;
    bool documentMissing = false;
    QString family; //!< la letra, para la textura de su tinta
    // Lo escrito, ya puesto en renglones y a la medida de la imagen: componer texto se queda en el hilo de la interfaz (los
    // documentos de Qt no se pueden pintar en dos hilos a la vez).
    QImage ink;
    QImage waves;

    /** Lo que mide la imagen del papel: el papel con su sombra (la levantada es la mayor). */
    static QRectF areaOf(const QSizeF& _size) { return QRectF(QPointF(), _size).adjusted(-10, -6, 16, 22); }
    static QSize pixelsOf(const QSizeF& _size, qreal _scale)
    {
        const QRectF area = areaOf(_size);
        return QSize(qMax(1, int(std::ceil(area.width() * _scale))), qMax(1, int(std::ceil(area.height() * _scale))));
    }
    /** La imagen del papel a _scale píxeles por unidad. */
    QImage drawn(qreal _scale) const
    {
        QImage image(pixelsOf(size, _scale), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.scale(_scale, _scale);
        painter.translate(-areaOf(size).topLeft());
        if (item.kind == CorkBoard::Kind::Card && qint64(image.width()) * image.height() > 600000) {
            // Una ficha ampliada mide como la ventana y se pinta aquí, al picarle: por franjas, entre núcleos (el autor,
            // 22-dic: «debe correr a 60 fps»). La tinta, después y de una pieza: su textura sigue al papel entero.
            uchar* const bits = image.bits();
            const auto step = image.bytesPerLine();
            const QTransform world = painter.worldTransform();
            Parallel::rows(image.height(), 64, [&](int _from, int _to) {
                QImage band(bits + _from * step, image.width(), _to - _from, step, image.format());
                QPainter p(&band);
                p.setTransform(world * QTransform::fromTranslate(0, -_from));
                paintPaper(&p, _scale);
            });
            paintInk(&painter, _scale);
        } else {
            paint(&painter, _scale);
        }
        return image;
    }

    void paint(QPainter* _painter, qreal _deviceScale) const
    {
        paintPaper(_painter, _deviceScale);
        paintInk(_painter, _deviceScale);
    }

private:
    void paintPaper(QPainter* _painter, qreal _deviceScale) const
    {
        _painter->setRenderHint(QPainter::Antialiasing);
        _painter->setRenderHint(QPainter::SmoothPixmapTransform);
        _painter->setRenderHint(QPainter::TextAntialiasing);
        const QRectF r = QRectF(QPointF(), size);
        const qreal onePixel = 1.0 / qMax<qreal>(0.05, _deviceScale); // un píxel de pantalla, en unidades
        const qreal lod = _deviceScale; // para las rayas: se omiten si no se distinguirían
        const qreal ratio = 1.0;
        const uint seed = qHash(item.id);
        if (item.kind == CorkBoard::Kind::Pin) {
            drawPin(_painter, pinAt, pinColor, item.pinStyle, seed); // suelta en el corcho: no hay papel
            return;
        }
        drawPaperShadow(_painter, r, lifted);
        if (item.kind == CorkBoard::Kind::PostIt) {
            // Un post-it solo está pegado arriba: abajo se despega un poco y su sombra crece.
            _painter->save();
            _painter->setPen(Qt::NoPen);
            QLinearGradient curl(r.bottomLeft() + QPointF(0, -r.height() * 0.35), r.bottomLeft() + QPointF(0, 6));
            curl.setColorAt(0, shadowTint(0));
            curl.setColorAt(1, shadowTint(lifted ? 48 : 64));
            _painter->setBrush(curl);
            QPainterPath lift;
            lift.moveTo(r.left() + 3, r.bottom() - r.height() * 0.35);
            lift.lineTo(r.right() - 3, r.bottom() - r.height() * 0.35);
            lift.lineTo(r.right() + 1.5, r.bottom() + 5);
            lift.quadTo(QPointF(r.center().x(), r.bottom() + 2.5), QPointF(r.left() - 1.5, r.bottom() + 5));
            lift.closeSubpath();
            _painter->drawPath(lift);
            _painter->restore();
        }

        switch (item.kind) {
        case CorkBoard::Kind::PostIt: {
            const QColor color = item.color.isValid() ? item.color
                                                        : CorkBoard::postItColors().first().first;
            _painter->setPen(Qt::NoPen);
            QLinearGradient gradient(r.topLeft(), r.bottomLeft());
            gradient.setColorAt(0, color.darker(104));
            gradient.setColorAt(0.18, color);
            gradient.setColorAt(0.85, color);
            gradient.setColorAt(1, color.darker(107));
            _painter->setBrush(gradient);
            _painter->drawRect(r);
            drawPaperGrain(_painter, r, CorkPaper::Grain::PostIt, lod * ratio, seed);
            // La franja de pegamento: arriba, un poco más satinada.
            QLinearGradient glue(r.topLeft(), r.topLeft() + QPointF(0, qMin<qreal>(36, r.height() * 0.2)));
            glue.setColorAt(0, QColor(255, 255, 255, 34));
            glue.setColorAt(0.85, QColor(255, 255, 255, 18));
            glue.setColorAt(1, QColor(255, 255, 255, 0));
            _painter->setBrush(glue);
            _painter->drawRect(QRectF(r.topLeft(), QSizeF(r.width(), qMin<qreal>(36, r.height() * 0.2))));
            // Abajo, donde se despega, le pega más la luz.
            QLinearGradient curlLight(r.bottomLeft() + QPointF(0, -r.height() * 0.3), r.bottomLeft());
            curlLight.setColorAt(0, QColor(255, 255, 255, 0));
            curlLight.setColorAt(1, QColor(255, 255, 255, 30));
            _painter->setBrush(curlLight);
            _painter->drawRect(QRectF(r.left(), r.bottom() - r.height() * 0.3, r.width(), r.height() * 0.3));
            break;
        }
        case CorkBoard::Kind::Card: {
            const QColor color = item.color.isValid() ? item.color
                                                        : CorkBoard::cardColors().first().first;
            _painter->setPen(QPen(QColor(0, 0, 0, 28), 0));
            _painter->setBrush(color);
            _painter->drawRoundedRect(r, 2, 2);
            drawPaperGrain(_painter, r, CorkPaper::Grain::Card, lod * ratio, seed);
            // El uso de una ficha de verdad: las orillas un poco más cargadas. Tres fotos, volteadas: doce distintas.
            if (QImage aged = Textures::image(QStringLiteral("corcho-vejez-%1").arg(seed / 4 % 3)); !aged.isNull()) {
                Qt::Orientations flips;
                flips.setFlag(Qt::Horizontal, seed & 1).setFlag(Qt::Vertical, seed & 2);
                if (flips) {
                    aged.flip(flips);
                }
                _painter->save();
                _painter->setRenderHint(QPainter::SmoothPixmapTransform);
                _painter->setCompositionMode(QPainter::CompositionMode_Multiply);
                _painter->setOpacity(_painter->opacity() * 0.45);
                _painter->drawImage(r.adjusted(onePixel / 2, onePixel / 2, -onePixel / 2, -onePixel / 2), aged);
                _painter->restore();
            }
            // La cartulina tiene grueso: una orilla clara arriba y una sombra fina abajo.
            _painter->setPen(QPen(QColor(255, 255, 255, 150), onePixel));
            _painter->drawLine(QPointF(r.left() + 2, r.top() + onePixel), QPointF(r.right() - 2, r.top() + onePixel));
            _painter->setPen(QPen(QColor(0, 0, 0, 40), onePixel));
            _painter->drawLine(QPointF(r.left() + 2, r.bottom() - onePixel / 2), QPointF(r.right() - 2, r.bottom() - onePixel / 2));
            const QColor blue(120, 165, 205, 120);
            if (lod > 0.36 && item.ruling == CorkBoard::Ruling::Lines) {
                _painter->setPen(QPen(QColor(214, 84, 77, 170), 1.1));
                _painter->drawLine(QPointF(r.left() + 1, kCardHeader), QPointF(r.right() - 1, kCardHeader));
                _painter->setPen(QPen(blue, 0.9));
                for (qreal y = kCardHeader + kCardLine; y < r.bottom() - 6; y += kCardLine) {
                    _painter->drawLine(QPointF(r.left() + 1, y), QPointF(r.right() - 1, y));
                }
            } else if (lod > 0.36 && item.ruling == CorkBoard::Ruling::Grid) {
                QColor grid = blue;
                grid.setAlpha(80);
                _painter->setPen(QPen(grid, 0.8));
                const qreal step = kCardLine / 2 + 0.0;
                for (qreal y = step; y < r.bottom(); y += step) {
                    _painter->drawLine(QPointF(r.left() + 1, y), QPointF(r.right() - 1, y));
                }
                for (qreal x = step; x < r.right(); x += step) {
                    _painter->drawLine(QPointF(x, r.top() + 1), QPointF(x, r.bottom() - 1));
                }
            }
            break;
        }
        case CorkBoard::Kind::Photo: {
            _painter->setPen(QPen(QColor(0, 0, 0, 30), 0));
            _painter->setBrush(QColor("#F6F4EE"));
            _painter->drawRect(r);
            drawPaperGrain(_painter, r, CorkPaper::Grain::PhotoBorder, lod * ratio, seed);
            const QRectF inner = photoArea;
            if (!photo.isNull()) {
                // La parte elegida (o el centro, si no se ha recortado), sin deformar.
                const QRectF crop = photoCrop;
                const QSizeF image = photo.size();
                const QRectF source(crop.left() * image.width(), crop.top() * image.height(),
                                    crop.width() * image.width(), crop.height() * image.height());
                _painter->drawImage(inner, photo, source);
                // Papel fotográfico brillante: un reflejo diagonal muy suave y el borde de la
                // imagen apenas hundido en el marco.
                QLinearGradient gloss(inner.topLeft(), inner.bottomRight());
                gloss.setColorAt(0, QColor(255, 255, 255, 44));
                gloss.setColorAt(0.38, QColor(255, 255, 255, 10));
                gloss.setColorAt(0.5, QColor(255, 255, 255, 0));
                gloss.setColorAt(0.8, QColor(255, 255, 255, 0));
                gloss.setColorAt(1, QColor(255, 255, 255, 18));
                _painter->setPen(Qt::NoPen);
                _painter->setBrush(gloss);
                _painter->drawRect(inner);
                _painter->setPen(QPen(QColor(0, 0, 0, 45), onePixel));
                _painter->setBrush(Qt::NoBrush);
                _painter->drawRect(inner.adjusted(onePixel / 2, onePixel / 2, -onePixel / 2, -onePixel / 2));
            } else {
                _painter->setPen(Qt::NoPen);
                _painter->setBrush(QColor("#D8D2C4"));
                _painter->drawRect(inner);
                if (photoMissing) {
                    _painter->setPen(kInk);
                    QFont font("Helvetica Neue");
                    font.setPixelSize(13);
                    _painter->setFont(font);
                    _painter->drawText(inner.adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap,
                                       QObject::tr("No se encuentra\n%1").arg(item.file));
                }
            }
            break;
        }
        case CorkBoard::Kind::Page: {
            // Una hoja carta del documento, en el crema de las hojas del editor.
            _painter->setPen(QPen(QColor(0, 0, 0, 30), 0));
            _painter->setBrush(CorkDocuments::paper(item.file));
            _painter->drawRect(r);
            if (ProjectFolder::isPdf(item.file) && !document.isNull()) {
                _painter->drawImage(r, document); // un PDF trae su papel: el grano va encima
            }
            drawPaperGrain(_painter, r, CorkPaper::Grain::Card, lod * ratio, seed, 0.6);
            if (ProjectFolder::isPdf(item.file) && !document.isNull()) {
                break;
            }
            if (!document.isNull()) {
                // La página viene pintada sobre transparente: solo la tinta.
                _painter->drawImage(r, document);
            } else if (documentMissing) {
                _painter->setPen(kInk);
                QFont font("Helvetica Neue");
                font.setPixelSize(16);
                _painter->setFont(font);
                _painter->drawText(r.adjusted(30, 30, -30, -30), Qt::AlignCenter | Qt::TextWordWrap,
                                   QObject::tr("No se encuentra el documento\n%1").arg(item.file));
            }
            break;
        }
        case CorkBoard::Kind::Credential: {
            // Plástico: la pinta `Credential` a la medida en que se ve.
            const qreal round = r.width() * Credential::kCorner;
            _painter->setPen(Qt::NoPen);
            _painter->setBrush(Credential::paper(item.layout));
            _painter->drawRoundedRect(r, round, round);
            if (!document.isNull()) {
                _painter->drawImage(r, document);
            } else if (documentMissing) {
                _painter->setPen(kInk);
                QFont font("Helvetica Neue");
                font.setPixelSize(12);
                _painter->setFont(font);
                _painter->drawText(r.adjusted(12, 24, -12, -8), Qt::AlignCenter | Qt::TextWordWrap,
                                   QObject::tr("No se encuentra la ficha\n%1").arg(item.file));
            }
            break;
        }
        case CorkBoard::Kind::Pin:
            break;
        }

        if (pinned) {
            drawPin(_painter, pinAt, pinColor, item.pinStyle, qHash(item.id));
        }
        if (deckTotal > 1 && lod > 0.3) {
            // El número de la ficha en su conjunto, chico y arriba a la derecha: ahí nunca llega el texto.
            QFont font("Helvetica Neue");
            font.setPixelSize(11);
            font.setWeight(QFont::Medium);
            _painter->setFont(font);
            QColor ink = kInk;
            ink.setAlpha(150);
            _painter->setPen(ink);
            _painter->drawText(QRectF(r.right() - 70, r.top() + 6, 60, 14), Qt::AlignRight | Qt::AlignVCenter,
                               QStringLiteral("%1 / %2").arg(item.order).arg(deckTotal));
        }
    }
    /** Lo escrito, encima de todo. */
    void paintInk(QPainter* _painter, qreal _deviceScale) const
    {
        const QRectF r = QRectF(QPointF(), size);
        const uint seed = qHash(item.id);
        // De lejos la textura de la tinta no se distingue (el autor: «de lejos podrían desaparecer»),
        // y no se corta de golpe (parpadearía al hacer zoom): de 1 a 0,35 píxeles por unidad se
        // va fundiendo con la tinta lisa (cada escalón de √2 de la imagen cambia a lo más un tercio);
        // más lejos, liso.
        if (!ink.isNull()) {
            // Con textura de tinta (el autor, 21-dic): `InkWear` le quita tinta a la capa. Las letras de máquina llevan poro de
            // imprenta; las demás, el de una pluma o un plumón. La capa mide lo mismo que la imagen del papel y usa su misma
            // transformación: la tinta cae píxel por píxel donde caería la lisa, así que el fundido no la mueve.
            const qreal inkTexture = std::clamp((_deviceScale - 0.35) / 0.65, 0.0, 1.0);
            QImage layer = ink;
            if (inkTexture > 0) {
                const bool typed = family.contains("Typewriter") || family.contains("Courier");
                // En una foto, el plumón queda sobre plástico: se corre y brilla.
                // Va con el papel y no con una letra en particular: en una foto, toda letra de mano está escrita con plumón.
                static const QSet<QString> byHand { "Marker Felt", "SignPainter", "Noteworthy", "Chalkboard SE", "Bradley Hand", "Snell Roundhand" };
                const bool marker = family == QLatin1String("Marker Felt")
                    || (item.kind == CorkBoard::Kind::Photo && byHand.contains(family));
                const qreal perCm = CorkBoard::kUnitsPerInch / 2.54 * _deviceScale;
                if (marker && item.kind == CorkBoard::Kind::Photo) {
                    InkWear::bleed(&layer, perCm * inkTexture);
                }
                InkWear::apply(&layer, _painter->worldTransform().mapRect(r), perCm,
                               typed ? InkWear::Kind::Print : marker ? InkWear::Kind::Marker : InkWear::Kind::Pen, seed, inkTexture);
            }
            _painter->save();
            _painter->resetTransform();
            _painter->drawImage(QPointF(0, 0), layer);
            _painter->restore();
            if (!waves.isNull()) { // los avisos de ortografía no son tinta: encima, sin textura
                _painter->save();
                _painter->resetTransform();
                _painter->drawImage(QPointF(0, 0), waves);
                _painter->restore();
            }
        }
    }
};

} // namespace cork
