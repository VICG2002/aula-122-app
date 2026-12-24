#include "folder_art.h"

#include "board/tape.h"
#include "paper_shadow.h"
#include "theme/ink_wear.h"
#include "theme/textures.h"

#include <QConicalGradient>
#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QImageReader>
#include <QLinearGradient>
#include <QLocale>
#include <QPainter>
#include <QRadialGradient>
#include <QRandomGenerator>

#include <algorithm>
#include <array>
#include <cmath>

namespace FolderArt {
namespace {

QString tr(const char* _text)
{
    return QCoreApplication::translate("FolderArt", _text);
}

/** La tinta de imprenta (casi negra) y la de pluma (azul muy oscuro). */
const QColor kPrint(30, 28, 32);
const QColor kPen(36, 38, 70);

/**
 * El dibujo se compone en novenos del ancho de la carpeta (`kUnit` cm cada uno); lo que tiene una
 * medida de verdad se da en centímetros con `cm()`.
 */
constexpr qreal kUnit = kWidthCm / 9.0;
constexpr qreal cm(qreal _cm) { return _cm / kUnit; }
/** El binder cerrado: 26,7 × 29,2 cm la tapa, y el lomo, que da vuelta hacia abajo, a la izquierda. */
const QRectF kCover(0.45, 0.35, cm(26.7), cm(29.2));
const QRectF kSpine(0.03, 0.39, 0.60, cm(29.2) - 0.08);
/** El libro antiguo: un folio cosido a mano, tapa de 24,6 × 30,2 cm, y su lomo descubierto a la izquierda. */
const QRectF kBook(0.62, 0.42, cm(24.6), cm(30.2));
const QRectF kBookSpine(0.04, 0.52, 0.70, cm(30.2) - 0.2);
/** Lo que abarca la imagen, en esas unidades: con lugar para las hojas que se salen. */
const QRectF kArea(-0.8, -0.6, 12.4, kHeightCm / kUnit + 1.3);

/** Las letras se componen siempre a 100 píxeles por unidad y se escalan: cortan igual a cualquier zoom. */
constexpr qreal kLayoutCm = 100;

/** La tapa de adelante y la de atrás (sin la pestaña): cerrada, 24,1 × 30,6 cm de orilla a orilla. */
const QRectF kFront(0.02, 0.72, 8.82, 10.76);
const QRectF kBack(0.14, 0.58, 8.86, 10.92);

QPainterPath frontShape()
{
    // El lomo va a la izquierda (esquinas casi rectas); las otras, redondeadas.
    const QRectF r = kFront;
    const qreal round = 0.32;
    QPainterPath path(r.topLeft() + QPointF(0.06, 0));
    path.lineTo(r.right() - round, r.top());
    path.quadTo(r.topRight(), r.topRight() + QPointF(0, round));
    path.lineTo(r.right(), r.bottom() - round);
    path.quadTo(r.bottomRight(), r.bottomRight() - QPointF(round, 0));
    path.lineTo(r.left() + 0.06, r.bottom());
    path.quadTo(r.bottomLeft(), r.bottomLeft() - QPointF(0, 0.06));
    path.lineTo(r.left(), r.top() + 0.06);
    path.quadTo(r.topLeft(), r.topLeft() + QPointF(0.06, 0));
    path.closeSubpath();
    return path;
}

QPainterPath coverShape()
{
    QPainterPath path;
    path.addRoundedRect(kCover, 0.16, 0.16);
    return path;
}

QPainterPath backShape()
{
    // Con la pestaña arriba a la izquierda, de orillas inclinadas.
    const QRectF r = kBack;
    const qreal round = 0.3;
    const qreal top = 0.08;
    QPainterPath path(QPointF(r.left(), r.top() + 0.2));
    path.lineTo(r.left(), top + 0.25);
    path.quadTo(QPointF(r.left(), top), QPointF(r.left() + 0.25, top));
    path.lineTo(3.55, top);
    path.quadTo(QPointF(3.75, top), QPointF(3.84, top + 0.18));
    path.lineTo(4.06, r.top() - 0.14);
    path.quadTo(QPointF(4.14, r.top()), QPointF(4.34, r.top()));
    path.lineTo(r.right() - round, r.top());
    path.quadTo(r.topRight(), r.topRight() + QPointF(0, round));
    path.lineTo(r.right(), r.bottom() - round);
    path.quadTo(r.bottomRight(), r.bottomRight() - QPointF(round, 0));
    path.lineTo(r.left(), r.bottom());
    path.closeSubpath();
    return path;
}

QFont font(const char* _family, qreal _cm, bool _bold = false, bool _italic = false)
{
    QFont made(QString::fromLatin1(_family));
    made.setPixelSize(std::max(1, int(std::round(_cm * kLayoutCm))));
    made.setBold(_bold);
    made.setItalic(_italic);
    return made;
}

QFont printFont(qreal _cm, bool _bold = false, bool _italic = false)
{
    return font("Courier New", _cm, _bold, _italic);
}

QFont handFont(qreal _cm)
{
    return font("Bradley Hand", _cm, true);
}

/** La letra gorda y angosta de los sellos de goma. */
QFont stampFont()
{
    QFont made(QStringLiteral("Helvetica Neue"));
    made.setStyleName(QStringLiteral("Condensed Black"));
    made.setPixelSize(100);
    return made;
}

qreal widthCm(const QFont& _font, const QString& _text)
{
    return QFontMetricsF(_font).horizontalAdvance(_text) / kLayoutCm;
}

/** Escribe en una caja en cm. */
void write(QPainter& _painter, const QRectF& _box, int _flags, const QFont& _font, const QString& _text)
{
    _painter.save();
    _painter.scale(1 / kLayoutCm, 1 / kLayoutCm);
    _painter.setFont(_font);
    _painter.drawText(QRectF(_box.topLeft() * kLayoutCm, _box.size() * kLayoutCm), _flags, _text);
    _painter.restore();
}

/** La fibra del papel: Paper001 de ambientCG (CC0). Blanco = sin cambio; se multiplica. */
const QImage& fiber()
{
    static const QImage image(QStringLiteral(":/images/papel.jpg"));
    return image;
}

/** La fibra más chica (la mitad, un cuarto, un octavo): reducir la grande al vuelo sería lento y centellearía. */
QImage fiberFor(qreal _scale)
{
    static const QImage half = fiber().scaled(fiber().size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    static const QImage quarter = half.scaled(half.size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    static const QImage eighth = quarter.scaled(quarter.size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const qreal wanted = cm(14.0) * _scale;
    return wanted > fiber().width() * 0.75 ? fiber() : (wanted > half.width() * 0.75 ? half
                                                 : wanted > quarter.width() * 0.75 ? quarter : eighth);
}

/** Un pintor en cm de la carpeta sobre una imagen del tamaño del dibujo entero. */
struct Layer {
    explicit Layer(qreal _scale)
        : image((kArea.size() * _scale).toSize(), QImage::Format_ARGB32_Premultiplied)
    {
        image.fill(Qt::transparent);
        painter.begin(&image);
        prepare(painter, _scale);
    }
    static void prepare(QPainter& _painter, qreal _scale)
    {
        _painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing
                                | QPainter::SmoothPixmapTransform);
        _painter.scale(_scale, _scale);
        _painter.translate(-kArea.topLeft());
    }
    QImage image;
    QPainter painter;
};

/** Multiplica la fibra en _shape. Una hoja de fibra mide 14 cm; cada papel toma otro pedazo. */
void multiplyFiber(QPainter& _painter, const QPainterPath& _shape, qreal _scale, uint _seed, qreal _strength)
{
    const QImage image = fiberFor(_scale);
    if (image.isNull()) {
        return;
    }
    QBrush brush(image);
    const qreal k = cm(14.0) / image.width();
    QTransform place;
    place.translate(-qreal(_seed % 997) / 997 * cm(14), -qreal(_seed / 997 % 991) / 991 * cm(14));
    place.scale(k, k);
    brush.setTransform(place);
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_Multiply);
    _painter.setOpacity(_strength);
    _painter.fillPath(_shape, brush);
    _painter.restore();
}

/**
 * Una foto de `Textures` reducida a la medida en que se va a ver: si no, sus puntos finos centellean. Vacía si no está.
 * Antes se baja a la mitad de golpe las veces que quepan: suavizar la foto entera tardaba.
 */
QImage photoFor(const QString& _name, qreal _pixelsWide)
{
    QImage photo = Textures::image(_name);
    if (photo.isNull()) {
        return photo;
    }
    const int wide = std::clamp(int(_pixelsWide), 16, photo.width());
    while (photo.width() >= wide * 4) {
        photo = photo.scaled(photo.size() / 2, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    }
    return photo.width() > wide ? photo.scaledToWidth(wide, Qt::SmoothTransformation) : photo;
}

/** Una foto que se repite, de _wide unidades de ancho y corrida según _seed, fundida en _shape. Dice si estaba. */
bool layTile(QPainter& _painter, const QPainterPath& _shape, const QString& _name, qreal _wide, qreal _scale, uint _seed,
             qreal _strength, QPainter::CompositionMode _mode)
{
    const QImage tile = photoFor(_name, _wide * _scale);
    if (tile.isNull()) {
        return false;
    }
    QBrush brush(tile);
    const qreal k = _wide / tile.width();
    brush.setTransform(QTransform(k, 0, 0, k, -qreal(_seed % 997) / 997 * _wide, -qreal(_seed / 997 % 991) / 991 * _wide));
    _painter.save();
    _painter.setCompositionMode(_mode);
    _painter.setOpacity(_strength);
    _painter.fillPath(_shape, brush);
    _painter.restore();
    return true;
}

/** Una foto que cubre _rect entero, volteada según _seed: una sola da cuatro. */
bool layWhole(QPainter& _painter, const QRectF& _rect, const QString& _name, qreal _scale, uint _seed, qreal _strength,
              QPainter::CompositionMode _mode)
{
    QImage photo = photoFor(_name, _rect.width() * _scale);
    if (photo.isNull()) {
        return false;
    }
    Qt::Orientations flips;
    flips.setFlag(Qt::Horizontal, _seed & 1).setFlag(Qt::Vertical, _seed & 2);
    if (flips) {
        photo.flip(flips);
    }
    _painter.save();
    _painter.setCompositionMode(_mode);
    _painter.setOpacity(_strength);
    _painter.setClipRect(_rect, Qt::IntersectClip);
    _painter.drawImage(_rect, photo);
    _painter.restore();
    return true;
}

/**
 * El mismo contorno con menos puntos, para pasarle una pluma ancha y tenue. La pluma de Qt regresa al centro del trazo en
 * cada punto: con cientos de puntos y un trazo ancho, un libro tardaba tres cuartos de segundo en dibujarse y casi todo era
 * eso. Con un punto por cada tercio de su ancho el trazo se ve igual.
 */
QPainterPath coarse(const QPainterPath& _path, qreal _width)
{
    constexpr qreal kFine = 200; // las curvas se parten como si se vieran de muy cerca
    const qreal step = _width * 0.3;
    QPainterPath result;
    for (const QPolygonF& fine : _path.toSubpathPolygons(QTransform::fromScale(kFine, kFine))) {
        QPolygonF kept;
        for (int i = 0; i < fine.size(); ++i) {
            const QPointF at = fine.at(i) / kFine;
            const QPointF away = kept.isEmpty() ? QPointF() : at - kept.last();
            if (kept.isEmpty() || std::hypot(away.x(), away.y()) >= step) {
                kept << at;
            }
        }
        if (kept.size() < 4) { // un contorno chico, entero
            kept = QTransform::fromScale(1 / kFine, 1 / kFine).map(fine);
        }
        result.addPolygon(kept);
        if (fine.isClosed()) {
            result.closeSubpath();
        }
    }
    return result;
}

/** Un papel suelto (hoja, ficha, post-it) con su sombrita sobre lo de abajo. */
void looseSheet(QPainter& _painter, const QRectF& _rect, qreal _angle, const QColor& _color)
{
    _painter.save();
    _painter.translate(_rect.center());
    _painter.rotate(_angle);
    const QRectF r(-_rect.width() / 2, -_rect.height() / 2, _rect.width(), _rect.height());
    _painter.setPen(Qt::NoPen);
    // La sombra, solo en la orilla (lo de adentro lo tapa la hoja) y en franjas rellenas: con la
    // pluma, 54 hojas tardaban 223 ms; así, 53.
    const QRectF s = r.translated(0.012, 0.02);
    const QColor shade(40, 28, 12, 20);
    for (int i = 3; i >= 1; --i) {
        const qreal grow = i * 0.022;
        const qreal band = grow + 0.03;
        _painter.fillRect(QRectF(s.left() - grow, s.top() - grow, s.width() + 2 * grow, band), shade);
        _painter.fillRect(QRectF(s.left() - grow, s.bottom() - 0.03, s.width() + 2 * grow, band), shade);
        _painter.fillRect(QRectF(s.left() - grow, s.top() + 0.03, band, s.height() - 0.06), shade);
        _painter.fillRect(QRectF(s.right() - 0.03, s.top() + 0.03, band, s.height() - 0.06), shade);
    }
    _painter.setPen(Qt::NoPen);
    _painter.setBrush(_color);
    _painter.drawRect(r);
    // El contorno, también en franjas: con la pluma era la mitad de lo que costaba dibujar un binder lleno.
    constexpr qreal kLine = 0.012;
    const QColor line(60, 45, 25, 60);
    const QRectF o = r.adjusted(-kLine / 2, -kLine / 2, kLine / 2, kLine / 2);
    _painter.fillRect(QRectF(o.left(), o.top(), o.width(), kLine), line);
    _painter.fillRect(QRectF(o.left(), o.bottom() - kLine, o.width(), kLine), line);
    _painter.fillRect(QRectF(o.left(), o.top() + kLine, kLine, o.height() - 2 * kLine), line);
    _painter.fillRect(QRectF(o.right() - kLine, o.top() + kLine, kLine, o.height() - 2 * kLine), line);
    _painter.restore();
}

/** Alambre: contorno oscuro, cuerpo metálico y un brillo corrido hacia la luz. */
void wire(QPainter& _painter, const QPainterPath& _path, qreal _thick, qreal _lift = 1)
{
    _painter.setBrush(Qt::NoBrush);
    const auto stroke = [&](const QColor& _color, qreal _width, const QPointF& _shift) {
        _painter.setPen(QPen(_color, _width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        _painter.drawPath(_path.translated(_shift));
    };
    // _lift: qué tan despegado va de lo que tiene debajo (1, suelto; menos, apretado contra el papel).
    stroke(QColor(35, 25, 12, 34), _thick * 2.0, QPointF(0.8, 1.2) * _thick * _lift);
    stroke(QColor(35, 25, 12, 60 + int(40 * (1 - _lift))), _thick * 1.3, QPointF(0.5, 0.8) * _thick * _lift);
    stroke(QColor(82, 84, 90), _thick, {});
    stroke(QColor(158, 161, 168), _thick * 0.66, { -_thick * 0.06, -_thick * 0.06 });
    stroke(QColor(240, 242, 246), _thick * 0.24, { -_thick * 0.16, -_thick * 0.14 });
}

/**
 * El clip de oficina, como sujeta de verdad (el clip Gem): el papel entra entre sus dos vueltas. La
 * grande queda por delante, la chica por detrás, y la curva que las une abraza la orilla. (0,0) es el
 * centro de esa curva, arriba; el dibujo mide 1,58 de alto por 0,37 de ancho: 5 × 1,2 cm, con alambre
 * de 1,3 mm, como uno jumbo de verdad.
 */
QPainterPath clipInFront()
{
    QPainterPath path(QPointF(0.085, 0.125));
    path.arcTo(QRectF(-0.165, 0.0, 0.25, 0.25), 0, 180);
    path.lineTo(-0.165, 1.415);
    path.arcTo(QRectF(-0.165, 1.25, 0.33, 0.33), 180, 180);
    path.lineTo(0.165, 0.52);
    return path;
}

QPainterPath clipBehind()
{
    QPainterPath path(QPointF(0.085, 0.125));
    path.lineTo(0.085, 1.16);
    path.arcTo(QRectF(-0.075, 1.08, 0.16, 0.16), 0, -180);
    path.lineTo(-0.075, 0.46);
    return path;
}

/**
 * El clip puesto en una orilla horizontal que pasa por _edge (en el papel, y = 0 es la orilla): lo de
 * atrás solo asoma arriba de ella; en el papel deja su bulto, y lo de adelante lo aprieta.
 */
void clipOn(QPainter& _painter, const QPointF& _edge, qreal _angle)
{
    constexpr qreal kDraw = cm(5.0) / 1.58; // un clip grande: 5 cm
    constexpr qreal kOver = 0.16; // lo que la curva sobresale de la orilla
    _painter.save();
    _painter.translate(_edge);
    QTransform put;
    put.rotate(_angle);
    put.scale(kDraw, kDraw);
    put.translate(0.04, -kOver);
    const QPainterPath behind = put.map(clipBehind());
    const QPainterPath front = put.map(clipInFront());
    const qreal thick = cm(0.13);
    // El alambre, de un clip de verdad si está su foto; el bulto y la sombra se dibujan igual.
    const qreal scale = std::hypot(_painter.worldTransform().m11(), _painter.worldTransform().m12());
    const qreal tall = 1.58 * kDraw + thick;
    const auto real = [&](const char* _name) {
        const QImage whole = Textures::image(_name);
        if (whole.isNull()) {
            return false;
        }
        const qreal wide = tall * whole.width() / whole.height();
        const QImage photo = photoFor(_name, wide * scale);
        _painter.save();
        _painter.setTransform(put, true);
        _painter.scale(1 / kDraw, 1 / kDraw);
        QImage shade = photo.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        {
            QPainter dark(&shade);
            dark.setCompositionMode(QPainter::CompositionMode_SourceIn);
            dark.fillRect(shade.rect(), QColor(35, 25, 12, 60));
        }
        const QRectF box(-wide / 2, -thick / 2, wide, tall);
        _painter.drawImage(box.translated(thick * 0.5, thick * 0.7), shade);
        _painter.drawImage(box.translated(thick * 0.25, thick * 0.35), shade);
        _painter.drawImage(box, photo);
        _painter.restore();
        return true;
    };
    // Lo de atrás, arriba de la orilla: el papel lo tapa de ahí para abajo.
    _painter.save();
    _painter.setClipRect(QRectF(-2, -2, 4, 2), Qt::IntersectClip);
    if (!real("clip-detras")) {
        wire(_painter, behind, thick, 0.4);
    }
    _painter.restore();
    // De la orilla para abajo, el bulto que hace en el papel.
    _painter.save();
    _painter.setClipRect(QRectF(-2, 0, 4, 4), Qt::IntersectClip);
    _painter.setBrush(Qt::NoBrush);
    for (int i = 3; i >= 1; --i) {
        _painter.setPen(QPen(QColor(20, 14, 6, 15), thick * (1 + i * 0.55), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        _painter.drawPath(behind.translated(thick * 0.45, thick * 0.6));
        _painter.setPen(QPen(QColor(255, 255, 255, 17), thick * (0.4 + i * 0.35), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        _painter.drawPath(behind.translated(-thick * 0.25, -thick * 0.3));
    }
    // El papel se hunde donde lo aprieta la vuelta de adelante.
    for (int i = 4; i >= 1; --i) {
        _painter.setPen(QPen(QColor(20, 14, 6, 13), thick * (1 + i * 0.9), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        _painter.drawPath(front);
    }
    _painter.restore();
    if (!real("clip-delante")) {
        wire(_painter, front, thick, 0.35);
    }
    _painter.restore();
}

/**
 * El pasador negro que cierra las carpetas llenas: el lomo queda arriba de todo el fajo y la quijada
 * baja sobre la tapa y la aprieta. (0,0) es el centro del lomo, arriba.
 */
void binderClip(QPainter& _painter, const QPointF& _at, qreal _angle)
{
    _painter.save();
    _painter.translate(_at);
    _painter.rotate(_angle);
    // Un pasador grande: 5,1 cm de ancho (el dibujo mide 1,33).
    _painter.scale(cm(5.1) / 1.33, cm(5.1) / 1.33);
    QPainterPath body;
    body.moveTo(-0.52, -0.16);
    body.lineTo(0.52, -0.16);
    body.lineTo(0.66, 0.5);
    body.quadTo(QPointF(0.67, 0.58), QPointF(0.58, 0.58));
    body.lineTo(-0.58, 0.58);
    body.quadTo(QPointF(-0.67, 0.58), QPointF(-0.66, 0.5));
    body.closeSubpath();
    _painter.translate(0, 0.16);
    _painter.setPen(Qt::NoPen);
    // La tapa se hunde bajo la quijada: sombra pegada a su orilla de abajo.
    for (int i = 5; i >= 1; --i) {
        _painter.setBrush(QColor(30, 18, 6, 24));
        _painter.drawRoundedRect(QRectF(-0.64 - i * 0.012, 0.40, 1.28 + i * 0.024, 0.18 + i * 0.045), 0.08, 0.08);
    }
    for (int i = 2; i >= 1; --i) {
        _painter.setBrush(QColor(30, 20, 8, 26));
        _painter.save();
        _painter.translate(0.03, 0.05);
        _painter.scale(1 + i * 0.03, 1 + i * 0.05);
        _painter.drawPath(body);
        _painter.restore();
    }
    QLinearGradient steel(0, -0.16, 0, 0.58);
    steel.setColorAt(0.0, QColor(74, 74, 78));
    steel.setColorAt(0.12, QColor(38, 38, 42));
    steel.setColorAt(0.55, QColor(24, 24, 27));
    steel.setColorAt(0.86, QColor(46, 46, 50));
    steel.setColorAt(1.0, QColor(16, 16, 18));
    _painter.setBrush(steel);
    _painter.drawPath(body);
    QLinearGradient glint(-0.6, 0, 0.6, 0);
    glint.setColorAt(0.0, QColor(255, 255, 255, 0));
    glint.setColorAt(0.28, QColor(255, 255, 255, 62));
    glint.setColorAt(0.42, QColor(255, 255, 255, 0));
    _painter.setBrush(glint);
    _painter.drawPath(body);
    // El lomo de lámina, que da la vuelta hacia atrás.
    QLinearGradient spine(0, -0.16, 0, -0.02);
    spine.setColorAt(0.0, QColor(18, 18, 20));
    spine.setColorAt(0.45, QColor(128, 128, 134));
    spine.setColorAt(1.0, QColor(30, 30, 33));
    _painter.setBrush(spine);
    _painter.drawRoundedRect(QRectF(-0.53, -0.17, 1.06, 0.14), 0.05, 0.05);
    // El asa de adelante, acostada sobre la tapa.
    QPainterPath handle(QPointF(-0.36, 0.5));
    handle.cubicTo(QPointF(-0.30, 0.85), QPointF(-0.13, 0.95), QPointF(-0.13, 1.28));
    handle.arcTo(QRectF(-0.15, 1.15, 0.30, 0.30), 180, 180);
    handle.cubicTo(QPointF(0.13, 0.95), QPointF(0.30, 0.85), QPointF(0.36, 0.5));
    wire(_painter, handle, 0.075, 0.5);
    _painter.setPen(QPen(QColor(12, 12, 14), 0.1, Qt::SolidLine, Qt::RoundCap));
    _painter.drawLine(QPointF(-0.45, 0.52), QPointF(-0.28, 0.52));
    _painter.drawLine(QPointF(0.28, 0.52), QPointF(0.45, 0.52));
    _painter.restore();
}

/** Una estrella de cinco picos. */
QPainterPath star(const QPointF& _c, qreal _r)
{
    QPainterPath path;
    for (int i = 0; i < 10; ++i) {
        const qreal radius = (i % 2 == 0) ? _r : _r * 0.42;
        const qreal angle = qDegreesToRadians(-90.0 + i * 36.0);
        const QPointF p = _c + QPointF(std::cos(angle), std::sin(angle)) * radius;
        i == 0 ? path.moveTo(p) : path.lineTo(p);
    }
    path.closeSubpath();
    return path;
}

/** Parte el nombre en _lines renglones lo más parejos que se pueda (en el ancho del más largo). */
QStringList balanced(const QStringList& _words, int _lines, const QFontMetricsF& _metrics)
{
    if (_lines <= 1 || _words.size() < 2) {
        return { _words.join(' ') };
    }
    QStringList best;
    qreal bestWidth = 1e9;
    for (int cut = 1; cut <= _words.size() - (_lines - 1); ++cut) {
        QStringList rows { _words.mid(0, cut).join(' ') };
        rows += balanced(_words.mid(cut), _lines - 1, _metrics);
        qreal widest = 0;
        for (const auto& row : std::as_const(rows)) {
            widest = std::max(widest, _metrics.horizontalAdvance(row));
        }
        if (widest < bestWidth) {
            bestWidth = widest;
            best = rows;
        }
    }
    return best;
}

/** El sello con el nombre del proyecto: letras y recuadro, centrado en (0,0), en cm. */
QPainterPath stampPath(const QString& _title, const QSizeF& _room, QSizeF* _size)
{
    const QFont face = stampFont();
    const QFontMetricsF metrics(face);
    const QStringList words = _title.toUpper().split(' ', Qt::SkipEmptyParts);
    const qreal cap = metrics.capHeight();
    const qreal pad = 0.2; // entre las letras y el recuadro
    const qreal gap = 0.34; // entre renglones, en alturas de mayúscula
    qreal bestScale = 0;
    QStringList rows;
    for (int count = 1; count <= std::min<int>(3, int(words.size())); ++count) {
        const QStringList made = balanced(words, count, metrics);
        qreal widest = 1;
        for (const auto& row : made) {
            widest = std::max(widest, metrics.horizontalAdvance(row));
        }
        const qreal high = cap * (made.size() + gap * (made.size() - 1));
        const qreal scale = std::min((_room.width() - 2 * pad) / widest, (_room.height() - 2 * pad) / high);
        if (scale > bestScale * 1.08) { // más renglones, solo si de veras crece
            bestScale = scale;
            rows = made;
        }
    }
    bestScale = std::min(bestScale, 0.95 / cap); // un nombre corto no llena la carpeta
    QPainterPath letters;
    letters.setFillRule(Qt::WindingFill);
    qreal widest = 0;
    for (int i = 0; i < rows.size(); ++i) {
        const qreal w = metrics.horizontalAdvance(rows.at(i));
        letters.addText(-w / 2, cap + i * cap * (1 + gap), face, rows.at(i));
        widest = std::max(widest, w);
    }
    const qreal high = cap * (rows.size() + gap * std::max<int>(0, int(rows.size()) - 1));
    const QSizeF box(widest * bestScale + 2 * pad + 0.1, high * bestScale + 2 * pad);
    QTransform place;
    place.scale(bestScale, bestScale);
    place.translate(0, -high / 2);
    QPainterPath path = place.map(letters);
    const QRectF frame(-box.width() / 2, -box.height() / 2, box.width(), box.height());
    const auto ring = [&path](const QRectF& _r, qreal _thick, qreal _round) {
        QPainterPath outer, inner;
        outer.addRoundedRect(_r, _round, _round);
        inner.addRoundedRect(_r.adjusted(_thick, _thick, -_thick, -_thick), _round * 0.7, _round * 0.7);
        path.addPath(outer);
        path.addPath(inner.toReversed()); // el hueco, con la regla de las letras (WindingFill)
    };
    ring(frame.adjusted(-0.1, -0.1, 0.1, 0.1), 0.055, 0.12);
    ring(frame, 0.022, 0.07);
    *_size = box + QSizeF(0.2, 0.2);
    return path;
}

/** La acuarela de la tarjeta: manchones más oscuros y más claros, al azar pero fijos. */
void watercolor(QPainter& _painter, const QRectF& _rect, const QColor& _base, uint _seed)
{
    QRandomGenerator random(_seed);
    for (int i = 0; i < 12; ++i) {
        const qreal x = _rect.left() + random.generateDouble() * _rect.width();
        const qreal y = _rect.top() + random.generateDouble() * _rect.height();
        const qreal radius = 0.6 + random.generateDouble() * 1.7;
        QColor tint = random.bounded(3) == 0 ? QColor(255, 255, 250) : _base.darker(112 + random.bounded(16));
        const int alpha = 30 + random.bounded(45);
        QRadialGradient blot(QPointF(x, y), radius);
        tint.setAlpha(alpha);
        blot.setColorAt(0.0, tint);
        tint.setAlpha(alpha * 2 / 3);
        blot.setColorAt(0.7, tint);
        tint.setAlpha(0);
        blot.setColorAt(1.0, tint);
        _painter.fillRect(_rect, blot);
    }
}

/** La descripción del proyecto en una ficha de 15,2 × 10,2 cm: los datos, la logline y la firma. */
void drawCard(QPainter& _painter, const ProjectContents& _contents, const QColor& _color, qreal _scale, uint _seed)
{
    const QRectF card(0.78, 7.12, cm(15.24), cm(10.16));
    const QTransform tilt = QTransform().translate(card.center().x(), card.center().y()).rotate(0.9)
                                .translate(-card.center().x(), -card.center().y());
    QPainterPath shape;
    shape.addRoundedRect(card, 0.14, 0.14);
    _painter.save();
    _painter.setTransform(tilt, true);
    _painter.setPen(Qt::NoPen);
    for (int i = 5; i >= 1; --i) {
        const qreal grow = i * 0.03;
        _painter.setBrush(QColor(50, 32, 10, 17));
        _painter.drawRoundedRect(card.adjusted(-grow, -grow, grow, grow).translated(0.015, 0.045), 0.14 + grow, 0.14 + grow);
    }
    _painter.fillPath(shape, _color);
    _painter.save();
    _painter.setClipPath(shape);
    watercolor(_painter, card, _color, _seed);
    _painter.restore();
    multiplyFiber(_painter, shape, _scale, _seed * 3 + 11, 1.0);
    _painter.setPen(QPen(QColor(60, 40, 30, 50), 0.014));
    _painter.setBrush(Qt::NoBrush);
    _painter.drawPath(shape);
    _painter.restore();

    // Lo impreso y lo escrito a mano, cada uno en su capa, con su textura de tinta.
    Layer print(_scale);
    Layer pen(_scale);
    print.painter.setTransform(tilt, true);
    pen.painter.setTransform(tilt, true);
    QPainter& p = print.painter;
    p.setPen(Qt::NoPen);
    p.setBrush(kPrint);
    for (const qreal y : { card.top() + 0.18, card.bottom() - 0.18 }) {
        for (int i = 0; i < 13; ++i) {
            p.drawPath(star(QPointF(card.left() + 0.24 + i * (card.width() - 0.48) / 12, y), 0.075));
        }
    }
    const qreal left = card.left() + 0.28;
    const qreal right = card.right() - 0.28;
    const auto field = [&](qreal _x, qreal _wide, const QString& _label, const QString& _value) {
        const qreal y = card.top() + 0.40;
        p.setPen(kPrint);
        write(p, QRectF(_x, y, _wide, 0.24), Qt::AlignLeft | Qt::AlignTop, printFont(0.15), _label);
        QPen dots(kPrint, 0.018);
        dots.setStyle(Qt::DotLine);
        p.setPen(dots);
        p.drawLine(QPointF(_x, y + 0.60), QPointF(_x + _wide, y + 0.60));
        const QFont hand = handFont(0.29);
        pen.painter.save();
        pen.painter.setPen(kPen);
        pen.painter.translate(_x + 0.04, y + 0.2);
        pen.painter.rotate(-1.2);
        write(pen.painter, QRectF(0, 0, _wide + 0.1, 0.42), Qt::AlignLeft | Qt::AlignVCenter, hand,
              QFontMetricsF(hand).elidedText(_value, Qt::ElideRight, _wide * kLayoutCm));
        pen.painter.restore();
    };
    const QString date = _contents.modified.isValid()
        ? QLocale(QLocale::Spanish, QLocale::Mexico).toString(_contents.modified, "dd/MM/yyyy, HH:mm")
        : QString();
    const qreal middle = left + 2.35;
    field(left, 2.15, tr("Tipo"), _contents.kind);
    field(middle, right - middle, tr("Editado"), date);
    // La firma, abajo a la derecha: la raya, el renglón impreso y el nombre a mano, encima.
    {
        const qreal y = card.bottom() - 0.52;
        const qreal from = right - 2.6;
        p.setPen(QPen(kPrint, 0.018));
        p.drawLine(QPointF(from, y), QPointF(right, y));
        write(p, QRectF(from, y + 0.02, right - from, 0.17), Qt::AlignHCenter | Qt::AlignTop,
              printFont(0.105, false, true), tr("Firma del autor"));
        const qreal room = right - from;
        QFont hand = handFont(0.34);
        while (hand.pixelSize() > 20 && widthCm(hand, _contents.author) > room) {
            hand.setPixelSize(hand.pixelSize() - 1);
        }
        pen.painter.save();
        pen.painter.setPen(kPen);
        pen.painter.translate(from + 0.06, y - 0.38);
        pen.painter.rotate(-3);
        write(pen.painter, QRectF(0, 0.02, room + 0.3, 0.42), Qt::AlignLeft | Qt::AlignVCenter, hand, _contents.author);
        pen.painter.restore();
    }
    // La logline, a máquina; si no cabe se achica un poco y luego se corta con «…».
    const QRectF body(left, card.top() + 1.40, right - left, card.height() - 1.40 - 0.94);
    p.setPen(kPrint);
    write(p, QRectF(left, card.top() + 1.12, body.width(), 0.26), Qt::AlignLeft | Qt::AlignVCenter,
          printFont(0.17, true), tr("LOGLINE"));
    QString text = _contents.summary;
    if (!_contents.exists) {
        p.setPen(QColor(170, 30, 40));
        text = tr("No se encuentra la carpeta del proyecto.");
    } else if (text.isEmpty()) {
        p.setPen(QColor(30, 28, 32, 150));
        text = tr("Todavía sin texto.");
    }
    QFont face = printFont(0.22);
    const auto fits = [&](const QString& _text) {
        return QFontMetricsF(face).boundingRect(QRectF(0, 0, body.width() * kLayoutCm, 1e5), Qt::TextWordWrap, _text)
                   .height() <= body.height() * kLayoutCm;
    };
    while (face.pixelSize() > 16 && !fits(text)) {
        face.setPixelSize(face.pixelSize() - 1);
    }
    if (!fits(text)) {
        // La palabra donde cabe, por mitades.
        int low = 0, high = int(text.size());
        while (low < high) {
            const int middle = (low + high + 1) / 2;
            fits(text.left(middle).trimmed() + "…") ? low = middle : high = middle - 1;
        }
        const int space = int(text.lastIndexOf(' ', low));
        text = text.left(space > 0 ? space : low).trimmed() + "…";
    }
    write(p, body, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, face, text);
    print.painter.end();
    pen.painter.end();
    const QRectF all(print.image.rect());
    InkWear::apply(&print.image, all, _scale / kUnit, InkWear::Kind::Print, _seed, 0.5); // letra chica: menos poro, que se lea
    InkWear::apply(&pen.image, all, _scale / kUnit, InkWear::Kind::Pen, _seed * 7 + 3);
    _painter.drawImage(kArea, print.image);
    _painter.drawImage(kArea, pen.image);
}

/** El póster, revelado como foto (marco blanco), sujeto a la orilla de la tapa con un clip. */
/** _corners: pegada con esquineros de álbum (en el libro) en vez de sujeta con el clip. */
void drawPoster(QPainter& _painter, const ProjectContents& _contents, qreal _scale, bool _corners = false)
{
    // Una foto de 8,9 cm de ancho con su marco; adentro, el póster a escala de cine: 27 × 40.
    const qreal border = cm(0.32);
    const qreal wide = cm(8.9) - 2 * border;
    const QSizeF size(wide, wide * 40.0 / 27.0);
    const QRectF print(-size.width() / 2 - border, 0, size.width() + 2 * border, size.height() + 2 * border);
    const QRectF photo = print.adjusted(border, border, -border, -border);
    _painter.save();
    _painter.translate(6.42, 0.36);
    _painter.rotate(2.4);
    _painter.setPen(Qt::NoPen);
    for (int i = 6; i >= 1; --i) {
        const qreal grow = i * 0.034;
        _painter.setBrush(QColor(50, 32, 10, 16));
        // La de abajo se despega un poco de la tapa: más sombra ahí.
        _painter.drawRoundedRect(print.adjusted(-grow, 0, grow, grow * 1.5).translated(0.03, 0.05), grow, grow);
    }
    _painter.fillRect(print, QColor(248, 246, 240));
    QImage cover;
    if (!_contents.cover.isEmpty()) {
        QImageReader reader(_contents.cover);
        reader.setAutoTransform(true);
        const QSize wanted = (size * _scale * 1.3).toSize();
        const QSize full = reader.size();
        if (full.isValid() && full.width() > wanted.width()) {
            reader.setScaledSize(full.scaled(wanted, Qt::KeepAspectRatioByExpanding));
        }
        cover = reader.read();
    }
    if (!cover.isNull()) {
        QSizeF part = QSizeF(photo.size()).scaled(cover.size(), Qt::KeepAspectRatio);
        const QRectF source(QPointF((cover.width() - part.width()) / 2, (cover.height() - part.height()) / 2), part);
        _painter.drawImage(photo, cover, source);
    } else {
        _painter.fillRect(photo, QColor(214, 211, 203));
        _painter.setPen(QColor(150, 146, 138));
        write(_painter, photo, Qt::AlignCenter, printFont(1.6, true), _contents.title.left(1).toUpper());
    }
    // El brillo del papel fotográfico y la orilla.
    QLinearGradient gloss(photo.topLeft(), photo.bottomRight());
    gloss.setColorAt(0.0, QColor(255, 255, 255, 44));
    gloss.setColorAt(0.30, QColor(255, 255, 255, 10));
    gloss.setColorAt(0.42, QColor(255, 255, 255, 30));
    gloss.setColorAt(0.5, QColor(255, 255, 255, 0));
    _painter.fillRect(photo, gloss);
    _painter.setPen(QPen(QColor(70, 55, 35, 70), 0.014));
    _painter.setBrush(Qt::NoBrush);
    _painter.drawRect(print);
    if (_corners) {
        const qreal side = cm(1.6);
        for (int i = 0; i < 4; ++i) {
            const QPointF at(i % 2 ? print.right() + 0.03 : print.left() - 0.03, i / 2 ? print.bottom() + 0.03 : print.top() - 0.03);
            const QPointF x((i % 2 ? -1 : 1) * side, 0), y(0, (i / 2 ? -1 : 1) * side);
            _painter.setPen(Qt::NoPen);
            _painter.setBrush(QColor(20, 10, 4, 70));
            _painter.drawPolygon(QPolygonF { at, at + x, at + y }.translated(0.02, 0.035));
            _painter.setBrush(QColor(40, 34, 32));
            _painter.drawPolygon(QPolygonF { at, at + x, at + y });
            _painter.setPen(QPen(QColor(255, 240, 214, 80), 0.014));
            _painter.drawLine(at + x, at + y);
        }
    } else {
        clipOn(_painter, QPointF(-0.62, 0), -3);
    }
    _painter.restore();
}

/** Un manchón suave (café, grasa, dedos). */
void blot(QPainter& _painter, const QPointF& _at, qreal _radius, const QColor& _color, int _alpha)
{
    QRadialGradient gradient(_at, _radius);
    QColor c = _color;
    c.setAlpha(_alpha);
    gradient.setColorAt(0.0, c);
    c.setAlpha(_alpha / 2);
    gradient.setColorAt(0.55, c);
    c.setAlpha(0);
    gradient.setColorAt(1.0, c);
    _painter.fillRect(QRectF(_at - QPointF(_radius, _radius), QSizeF(2 * _radius, 2 * _radius)), gradient);
}

/** Un aro de café: la orilla más cargada, dispareja, y una segunda vuelta donde se movió la taza. */
void coffeeRing(QPainter& _painter, const QPointF& _at, qreal _radius, qreal _strength, uint _seed, qreal _scale)
{
    QRandomGenerator random(_seed);
    // De verdad, si están las fotos: ocho aros, girados cada uno a su modo. Se multiplican: el café oscurece el cartón.
    const qreal half = _radius * 1.36;
    if (const QImage ring = photoFor(QStringLiteral("cafe-%1").arg(_seed / 7 % 8), 2 * half * _scale); !ring.isNull()) {
        _painter.save();
        _painter.setClipRect(kFront, Qt::IntersectClip);
        _painter.setCompositionMode(QPainter::CompositionMode_Multiply);
        _painter.setOpacity(std::min(1.0, 0.52 * _strength));
        _painter.translate(_at);
        _painter.rotate(random.generateDouble() * 360);
        _painter.drawImage(QRectF(-half, -half, 2 * half, 2 * half), ring);
        _painter.restore();
        return;
    }
    _painter.setBrush(Qt::NoBrush);
    const qreal first = random.generateDouble() * 2 * M_PI;
    const qreal second = random.generateDouble() * 2 * M_PI;
    const auto ring = [&](const QPointF& _center, qreal _r, qreal _width, const QColor& _color, qreal _alpha, qreal _least) {
        QConicalGradient load(_center, 0);
        for (int i = 0; i <= 24; ++i) {
            const qreal a = i / 24.0 * 2 * M_PI;
            const qreal wet = std::max(_least, 0.55 + 0.45 * std::sin(a + first) * std::sin(2 * a + second));
            QColor c = _color;
            c.setAlpha(int(_alpha * _strength * wet));
            load.setColorAt(i / 24.0, c);
        }
        _painter.setPen(QPen(QBrush(load), _width));
        _painter.drawEllipse(_center, _r, _r * 1.012);
    };
    const QColor coffee(112, 68, 28);
    ring(_at, _radius, 0.26, coffee, 26, 0.3);
    ring(_at, _radius, 0.11, coffee, 70, 0.2);
    ring(_at, _radius * 1.025, 0.035, coffee, 120, 0.25);
    ring(_at + QPointF(0.09, -0.06), _radius, 0.05, coffee, 44, 0.0);
    QRadialGradient inside(_at, _radius);
    inside.setColorAt(0.0, QColor(130, 84, 36, int(8 * _strength)));
    inside.setColorAt(1.0, QColor(130, 84, 36, int(24 * _strength)));
    _painter.setPen(Qt::NoPen);
    _painter.setBrush(inside);
    _painter.drawEllipse(_at, _radius, _radius);
}

/** Lo que tarda algo en aparecer: 0 antes de _from, 1 desde _to. */
qreal ramp(qreal _value, qreal _from, qreal _to)
{
    return std::clamp((_value - _from) / (_to - _from), 0.0, 1.0);
}

/** El cartón: color, volumen, fibra. */
void cardboard(QPainter& _painter, const QPainterPath& _shape, const QColor& _color, qreal _scale, uint _seed)
{
    _painter.setPen(Qt::NoPen);
    const QRectF r = _shape.boundingRect();
    QLinearGradient light(r.topLeft(), r.bottomRight());
    light.setColorAt(0.0, _color.lighter(104));
    light.setColorAt(0.55, _color);
    light.setColorAt(1.0, _color.darker(107));
    _painter.fillPath(_shape, light);
    const bool real = layTile(_painter, _shape, "carpeta-carton", cm(11.7), _scale, _seed, 0.9, QPainter::CompositionMode_SoftLight);
    multiplyFiber(_painter, _shape, _scale, _seed, real ? 0.6 : 1.0);
}

/** El cartón de adentro, más claro: lo que se ve donde se raspó o se rompió. */
QColor coreOf(const QColor& _color)
{
    return QColor::fromHslF(_color.hslHueF() < 0 ? 0.1 : _color.hslHueF(), _color.hslSaturationF() * 0.35,
                            std::min(1.0, _color.lightnessF() * 1.12));
}

/**
 * Rayones y manchas de verdad (las fotos de Adobe Stock del tapete, si están en esta Mac; sin
 * ellas, solo lo dibujado): se funden con el cartón, más mientras más gastado.
 */
void photoWear(QPainter& _painter, const QPainterPath& _shape, qreal _wear, qreal _scale, uint _seed, bool _cardboard = false)
{
    const qreal strength = ramp(_wear, 0.35, 1.0);
    if (strength <= 0) {
        return;
    }
    _painter.save();
    _painter.setClipPath(_shape);
    _painter.setPen(Qt::NoPen);
    const auto lay = [&](const char* _name, qreal _wideCm, qreal _opacity, QPainter::CompositionMode _mode, uint _shift) {
        const QImage photo = Textures::image(_name);
        if (photo.isNull()) {
            return;
        }
        // Reducida antes a la medida en que se va a ver: si no, sus puntos finos centellean.
        const int wide = std::clamp(int(cm(_wideCm) * _scale), 32, photo.width());
        // Antes se baja a la mitad de golpe las veces que quepan: suavizar la foto entera tardaba.
        QImage grain = photo;
        while (grain.width() >= wide * 4) {
            grain = grain.scaled(grain.size() / 2, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        }
        if (grain.width() > wide) {
            grain = grain.scaledToWidth(wide, Qt::SmoothTransformation);
        }
        QBrush brush(grain);
        const qreal k = cm(_wideCm) / grain.width();
        brush.setTransform(QTransform(k, 0, 0, k, -qreal(_shift % 89) / 11, -qreal(_shift / 89 % 97) / 11));
        _painter.setCompositionMode(_mode);
        _painter.setOpacity(_opacity * strength);
        _painter.fillRect(_shape.boundingRect(), brush);
    };
    // El cartón se mancha de agua y mugre, y casi no se raya; las manchas son las de una carpeta vieja.
    const bool stained = _cardboard
        && layWhole(_painter, _shape.boundingRect(), "carpeta-manchas", _scale, _seed / 5, 0.95 * strength, QPainter::CompositionMode_SoftLight);
    if (!stained) {
        lay("tapete-manchas", 22, 0.55, QPainter::CompositionMode_SoftLight, _seed);
    }
    lay("tapete-rayones", 18, stained ? 0.16 : 0.38, QPainter::CompositionMode_Screen, _seed * 7 + 3);
    _painter.restore();
}

/** El uso, sobre la tapa de adelante (que va en su propia capa: aquí también se le quita cartón). */
void wearFront(QPainter& _painter, const QPainterPath& _shape, const QColor& _core, qreal _wear, uint _seed)
{
    const QPainterPath& shape = _shape;
    const QRectF r = _shape.boundingRect();
    QRandomGenerator random(_seed);
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop); // solo sobre el cartón

    // Mugre de manos en las orillas, y manchas.
    for (int i = 0; i < 26; ++i) {
        const qreal along = random.generateDouble();
        const int side = random.bounded(4);
        const qreal deep = random.generateDouble() * 0.5;
        const qreal radius = 0.35 + random.generateDouble() * 1.0;
        const int alpha = 10 + random.bounded(20);
        if (i >= 26 * _wear) {
            continue;
        }
        const QPointF at = side == 0 ? QPointF(r.right() - deep, r.top() + along * r.height())
            : side == 1              ? QPointF(r.left() + along * r.width(), r.bottom() - deep)
            : side == 2              ? QPointF(r.left() + deep, r.top() + along * r.height())
                                     : QPointF(r.left() + along * r.width(), r.top() + deep);
        blot(_painter, at, radius, QColor(92, 66, 34), alpha);
    }
    for (int i = 0; i < 9; ++i) {
        const qreal x = r.left() + random.generateDouble() * r.width();
        const qreal y = r.top() + random.generateDouble() * r.height();
        const qreal radius = 0.12 + random.generateDouble() * 0.5;
        const int alpha = 26 + random.bounded(34);
        if (i < 9 * ramp(_wear, 0.15, 1.0)) {
            blot(_painter, QPointF(x, y), radius, QColor(120, 82, 36), alpha);
        }
    }
    // Rayones finos.
    for (int i = 0; i < 34; ++i) {
        const qreal x = r.left() + random.generateDouble() * r.width();
        const qreal y = r.top() + random.generateDouble() * r.height();
        const qreal angle = random.generateDouble() * 2 * M_PI;
        const qreal length = 0.3 + random.generateDouble() * 1.8;
        const bool light = random.bounded(3) > 0;
        if (i < 34 * _wear) {
            _painter.setPen(QPen(light ? QColor(255, 252, 240, 60) : QColor(70, 48, 22, 42), 0.014));
            _painter.drawLine(QPointF(x, y), QPointF(x + std::cos(angle) * length, y + std::sin(angle) * length));
        }
    }
    // Dobleces: una arista clara con su sombra, de orilla a orilla en las esquinas.
    const auto crease = [&](const QPointF& _a, const QPointF& _b, qreal _strength) {
        const QPointF d = _b - _a;
        const QPointF n = QPointF(-d.y(), d.x()) / std::hypot(d.x(), d.y());
        QPainterPath path(_a);
        path.quadTo((_a + _b) / 2 + n * 0.06, _b);
        _painter.setBrush(Qt::NoBrush);
        _painter.setPen(QPen(QColor(60, 40, 16, int(38 * _strength)), 0.12));
        _painter.drawPath(path.translated(n * 0.06));
        _painter.setPen(QPen(QColor(60, 40, 16, int(90 * _strength)), 0.02));
        _painter.drawPath(path.translated(n * 0.018));
        _painter.setPen(QPen(QColor(255, 252, 238, int(150 * _strength)), 0.026));
        _painter.drawPath(path);
    };
    crease({ r.right() - 1.5, r.top() }, { r.right(), r.top() + 1.15 }, ramp(_wear, 0.12, 0.4));
    crease({ r.left(), r.bottom() - 1.7 }, { r.left() + 1.35, r.bottom() }, ramp(_wear, 0.25, 0.55));
    crease({ r.right(), r.top() + 4.6 }, { r.right() - 1.9, r.top() + 5.5 }, ramp(_wear, 0.45, 0.8));
    crease({ r.left() + 2.6, r.top() }, { r.left() + 1.7, r.top() + 1.7 }, ramp(_wear, 0.6, 0.95));

    // Orillas raspadas: se ve el cartón claro de adentro, a pedazos.
    const QColor core = _core;
    _painter.setPen(Qt::NoPen);
    qreal worn[18]; // los tramos donde se ha rozado
    for (auto& w : worn) {
        w = random.generateDouble();
    }
    for (int i = 0; i < 1500; ++i) {
        const int zone = random.bounded(18);
        const qreal off = (random.generateDouble() + random.generateDouble() + random.generateDouble() - 1.5) * 0.045;
        const qreal t = worn[zone] + off - std::floor(worn[zone] + off);
        const qreal in = random.generateDouble() * random.generateDouble() * 0.11;
        const qreal size = 0.006 + random.generateDouble() * 0.018;
        const int alpha = 50 + random.bounded(120);
        if (i >= 1500 * _wear) {
            continue;
        }
        const QPointF p = shape.pointAtPercent(t);
        const QPointF ahead = shape.pointAtPercent(t < 0.999 ? t + 0.001 : t - 0.001) - p;
        const QPointF along = ahead / std::max(1e-6, std::hypot(ahead.x(), ahead.y()));
        const QPointF inward = r.center() - p;
        const QPointF at = p + inward / std::hypot(inward.x(), inward.y()) * in * _wear;
        QColor c = core;
        c.setAlpha(alpha);
        _painter.setPen(QPen(c, size * 2, Qt::SolidLine, Qt::RoundCap));
        _painter.drawLine(at - along * size * 2.5, at + along * size * 2.5);
    }
    _painter.restore();

}

// ---------------------------------------------------------------------------------------------------
// Cómo se rompe cada material (el autor, 21-dic: «deberían de estar hechos de materiales diferentes y se
// rompen igual»). El cartón se rasga en zigzag, se abre en bisel (se despega en capas y enseña el
// centro claro y peludo) y se arruga en caras planas. El vinil no: se estira, se pone blanco, se abre
// liso y se despega del cartón gris que lleva adentro; falla primero en la bisagra y en las orillas.

/** De _a a _b en zigzag, como se va una rasgadura: cada tramo se quiebra a la mitad, cada vez menos. */
QPolygonF wander(const QPointF& _a, const QPointF& _b, qreal _rough, QRandomGenerator& _random)
{
    QPolygonF line { _a, _b };
    while (line.size() < 300 && std::hypot(line.at(1).x() - line.at(0).x(), line.at(1).y() - line.at(0).y()) > 0.035) {
        QPolygonF finer;
        for (int i = 0; i + 1 < line.size(); ++i) {
            const QPointF d = line.at(i + 1) - line.at(i);
            finer << line.at(i) << line.at(i) + d / 2 + QPointF(-d.y(), d.x()) * (_random.generateDouble() - 0.5) * _rough;
        }
        finer << line.last();
        line = finer;
    }
    return line;
}

/** Una curva suave por esos puntos: así corre un corte en el vinil. */
QPolygonF smooth(const QPolygonF& _points)
{
    QPolygonF line;
    for (int i = 0; i + 1 < _points.size(); ++i) {
        const QPointF p0 = _points.at(std::max(0, i - 1)), p1 = _points.at(i), p2 = _points.at(i + 1);
        const QPointF p3 = _points.at(std::min(int(_points.size()) - 1, i + 2));
        for (int k = 0; k < 14; ++k) {
            const qreal t = k / 14.0;
            line << 0.5 * ((2 * p1) + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t
                           + (3 * p1 - p0 - 3 * p2 + p3) * t * t * t);
        }
    }
    line << _points.last();
    return line;
}

/** Lo mismo, cerrada y sin pico donde se junta. */
QPainterPath smoothClosed(const QPolygonF& _points)
{
    QPolygonF around { _points.last() };
    around << _points << _points.first() << _points.at(1);
    const QPolygonF line = smooth(around);
    QPainterPath path;
    path.addPolygon(line.mid(14, 14 * _points.size()));
    path.closeSubpath();
    return path;
}

/** Una rasgadura: por dónde va, cuánto se abre y en qué partes se remendó (0 a 1 a lo largo). */
struct Rip {
    QPolygonF line;
    qreal open = 0.2;
    bool across = false; //!< de orilla a orilla (si no, se cierra al final)
    QVector<qreal> mends;

    QPointF at(qreal _t) const { return line.at(std::clamp(int(_t * (line.size() - 1)), 0, int(line.size()) - 1)); }
    /** Hacia dónde corre ahí, en grados, sin el zigzag. */
    qreal angle(qreal _t) const
    {
        const QPointF d = at(std::min(1.0, _t + 0.14)) - at(std::max(0.0, _t - 0.14));
        return qRadiansToDegrees(std::atan2(d.y(), d.x()));
    }
    /** Las dos orillas del hueco. */
    std::pair<QPolygonF, QPolygonF> sides(qreal _jitter, QRandomGenerator& _random) const
    {
        const QPointF d = line.last() - line.first();
        const QPointF n = QPointF(-d.y(), d.x()) / std::max(1e-6, std::hypot(d.x(), d.y()));
        QPolygonF one, two;
        for (int i = 0; i < line.size(); ++i) {
            const qreal t = qreal(i) / (line.size() - 1);
            const qreal half = open / 2 * (across ? 0.75 + 0.25 * std::sin(t * 9 + line.first().y()) : std::pow(1 - t, 0.75));
            one << line.at(i) + n * (half + (_random.generateDouble() - 0.5) * _jitter);
            two << line.at(i) - n * (half + (_random.generateDouble() - 0.5) * _jitter);
        }
        return { one, two };
    }
};

QPainterPath gapOf(const QPolygonF& _one, const QPolygonF& _two)
{
    QPainterPath path;
    QPolygonF shape = _one;
    for (int i = int(_two.size()) - 1; i >= 0; --i) {
        shape << _two.at(i);
    }
    path.addPolygon(shape);
    path.closeSubpath();
    path.setFillRule(Qt::WindingFill);
    return path;
}

/** Las rasgaduras de la carpeta. Cada una sale de su propio azar: al subir de nivel no se mueve. */
QVector<Rip> folderRips(qreal _wear, qreal _damage, uint _seed)
{
    const QRectF r = kFront;
    QVector<Rip> rips;
    const auto add = [&](qreal _since, const QPointF& _from, const QPointF& _to, qreal _open, const QVector<qreal>& _mends, bool _across = false) {
        QRandomGenerator random(_seed + 31 * uint(rips.size()) + 5);
        const QPolygonF line = wander(_from, _to, 0.34, random);
        if (_damage >= _since) {
            rips.append({ line, _open * (0.7 + 0.3 * _damage), _across, _mends });
        } else {
            rips.append(Rip());
        }
    };
    add(0.2, { r.left() + 2.45, r.top() - 0.02 }, { r.left() + 2.1, r.top() + 1.75 }, 0.24, { 0.34 });
    add(0.2, { r.right() + 0.02, 8.25 }, { r.right() - 1.55, 8.62 }, 0.24, { 0.42 });
    add(1.0, { r.left() - 0.02, 4.25 }, { r.right() + 0.02, 4.72 }, 0.17, { 0.10, 0.27, 0.45, 0.955 }, true);
    add(1.0, { r.left() + 3.3, r.bottom() + 0.02 }, { r.left() + 3.55, r.bottom() - 0.72 }, 0.22, {});
    add(1.0, { r.left() - 0.02, 7.7 }, { r.left() + 0.55, 7.5 }, 0.2, {});
    if (_wear > 0.6) {
        QRandomGenerator random(_seed ^ 0x7eau);
        rips.append({ wander({ r.right() + 0.02, 6.8 }, { r.right() - 0.3 - 0.25 * _damage, 6.86 }, 0.34, random), 0.12 + 0.1 * _damage, false, {} });
    }
    rips.removeIf([](const Rip& _rip) { return _rip.line.isEmpty(); });
    return rips;
}

/**
 * Rasga el cartón: por cada orilla rota se despega la capa de arriba en un bisel de ancho disparejo, más
 * de un lado que del otro, y se ve el centro claro con su fibra; de ahí salen pelitos hacia el hueco.
 */
void tearCardboard(QPainter& _painter, const QVector<Rip>& _rips, const QVector<QPolygonF>& _chunks,
                   const QColor& _core, qreal _scale, uint _seed, const QRectF& _cover = kFront)
{
    if (_rips.isEmpty() && _chunks.isEmpty()) {
        return;
    }
    QRandomGenerator random(_seed);
    struct Edge {
        QPolygonF line;
        qreal wide;
        bool taper = false; //!< se afina hacia donde se cierra
    };
    QVector<Edge> edges; // la orilla y qué tan ancho su bisel
    QPainterPath gone;
    gone.setFillRule(Qt::WindingFill);
    for (const auto& rip : _rips) {
        const auto [one, two] = rip.sides(0.016, random);
        const bool swap = random.bounded(2);
        edges.append({ one, swap ? 1.0 : 0.3, !rip.across });
        edges.append({ two, swap ? 0.3 : 1.0, !rip.across });
        gone.addPath(gapOf(one, two));
    }
    for (const auto& chunk : _chunks) {
        QPolygonF bite;
        for (int i = 0; i < chunk.size(); ++i) {
            bite << wander(chunk.at(i), chunk.at((i + 1) % chunk.size()), 0.26, random);
        }
        edges.append({ bite, 1.25 });
        QPainterPath path;
        path.addPolygon(bite);
        path.closeSubpath();
        gone.addPath(path);
    }
    Layer bevel(_scale);
    QVector<QLineF> hairs;
    for (const auto& [line, wide, taper] : std::as_const(edges)) {
        const qreal a = random.generateDouble() * 7, b = random.generateDouble() * 7;
        for (int i = 0; i + 1 < line.size(); ++i) {
            const QPointF p = line.at(i);
            const qreal along = p.x() + p.y();
            // Ancho a tramos: en unos casi nada, en otros hasta 5 mm.
            const qreal wave = 0.5 + 0.32 * std::sin(along * 3.1 + a) + 0.18 * std::sin(along * 11 + b);
            const qreal close = taper ? std::sqrt(1 - qreal(i) / line.size()) : 1;
            const qreal w = 0.010 + 0.125 * wide * close * wave * wave + 0.012 * random.generateDouble();
            bevel.painter.setPen(QPen(Qt::black, 2 * w, Qt::SolidLine, Qt::RoundCap));
            bevel.painter.drawLine(p, line.at(i + 1));
            for (int k = 0; k < 2; ++k) {
                const qreal turn = random.generateDouble() * 2 * M_PI;
                const qreal reach = w + 0.02 + 0.05 * random.generateDouble() * random.generateDouble();
                const QPointF tip = p + QPointF(std::cos(turn), std::sin(turn)) * reach;
                bevel.painter.setPen(QPen(QColor(0, 0, 0, 150), 0.008, Qt::SolidLine, Qt::RoundCap));
                bevel.painter.drawLine(p, tip);
                if (k == 0 && random.bounded(3) == 0) {
                    hairs.append({ p, p + (tip - p) * 0.7 });
                }
            }
        }
    }
    bevel.painter.end();
    // El centro del cartón: claro, con su fibra y motitas.
    Layer inside(_scale);
    inside.painter.fillRect(kArea, _core.lighter(107));
    QPainterPath everywhere;
    everywhere.addRect(kArea);
    multiplyFiber(inside.painter, everywhere, _scale, _seed + 3, 1.0);
    if (!layTile(inside.painter, everywhere, "carpeta-nucleo", cm(6), _scale, _seed + 71, 0.9, QPainter::CompositionMode_Multiply)) {
        multiplyFiber(inside.painter, everywhere, _scale, _seed + 71, 0.7);
    }
    inside.painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    inside.painter.drawImage(kArea, bevel.image);
    inside.painter.end();
    QImage step = bevel.image; // el escalón de la capa de arriba
    {
        QPainter dark(&step);
        dark.setCompositionMode(QPainter::CompositionMode_SourceIn);
        dark.fillRect(step.rect(), QColor(70, 42, 12, 120));
    }
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    _painter.drawImage(kArea.translated(-0.012, -0.016), step);
    _painter.drawImage(kArea, inside.image);
    _painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    _painter.fillPath(gone, Qt::black);
    _painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    _painter.setClipRect(_cover); // los pelitos, solo donde hubo cartón
    _painter.setPen(QPen(_core.lighter(108), 0.009, Qt::SolidLine, Qt::RoundCap));
    _painter.drawLines(hairs);
    _painter.restore();
}

/**
 * Cartón arrugado de verdad: caras planas de orillas rectas, cada una inclinada a su modo, con su
 * arista. En grises, para fundirse con luz suave (el gris medio no cambia nada).
 */
QImage crumple(const QSizeF& _size, uint _seed)
{
    const int wide = 560;
    const int high = int(wide * _size.height() / _size.width());
    QImage image(wide, high, QImage::Format_RGB32);
    const auto chance = [_seed](int _x, int _y, uint _n) {
        uint h = _seed * 374761393u + uint(_x) * 668265263u + uint(_y) * 2246822519u + _n * 3266489917u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return qreal((h ^ (h >> 16)) & 0xffff) / 65535.0;
    };
    const qreal unit = _size.width() / wide;
    for (int y = 0; y < high; ++y) {
        auto line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < wide; ++x) {
            qreal tone = 0;
            for (const auto& [cell, weight, salt] : { std::tuple(2.1, 1.0, 0), std::tuple(0.95, 0.5, 40) }) {
                const qreal u = x * unit / cell, v = y * unit / cell;
                const int cx = int(std::floor(u)), cy = int(std::floor(v));
                qreal near = 99, next = 99;
                int bx = 0, by = 0;
                QPointF heart;
                for (int j = cy - 1; j <= cy + 1; ++j) {
                    for (int i = cx - 1; i <= cx + 1; ++i) {
                        const QPointF c(i + chance(i, j, salt + 1), j + chance(i, j, salt + 2));
                        const qreal d = std::hypot(c.x() - u, c.y() - v);
                        if (d < near) {
                            next = near;
                            near = d;
                            bx = i;
                            by = j;
                            heart = c;
                        } else if (d < next) {
                            next = d;
                        }
                    }
                }
                const qreal tiltX = chance(bx, by, salt + 3) - 0.5, tiltY = chance(bx, by, salt + 4) - 0.5;
                tone += weight * (58 * (chance(bx, by, salt + 5) - 0.5) + 165 * (tiltX * (u - heart.x()) + tiltY * (v - heart.y())));
                const qreal ridge = 1 - std::min(1.0, (next - near) / 0.10);
                tone += weight * ridge * (chance(bx, by, salt + 6) > 0.42 ? 74 : -66);
            }
            const int g = std::clamp(int(128 + tone), 0, 255);
            line[x] = qRgb(g, g, g);
        }
    }
    return image;
}

/** Lo demás que le pasa al cartón: arrugas, agua, tinta, el lomo despellejado, quemaduras. */
void ruinCardboard(QPainter& _painter, const QColor& _core, qreal _damage, qreal _scale, uint _seed)
{
    const QRectF r = kFront;
    const bool gone = _damage >= 1;
    QRandomGenerator random(_seed + 1);
    _painter.save();
    _painter.setClipRect(r);
    _painter.setCompositionMode(QPainter::CompositionMode_SoftLight);
    _painter.setOpacity(0.35 + 0.6 * _damage);
    if (!layWhole(_painter, r, QStringLiteral("carpeta-arrugas-%1").arg(_seed / 11 % 3), _scale, _seed / 3, 0.35 + 0.6 * _damage,
                  QPainter::CompositionMode_SoftLight)) {
        _painter.drawImage(r, crumple(r.size(), _seed));
    }
    _painter.restore();
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    // La mancha de agua: el centro apenas más oscuro y la orilla donde se secó, bien marcada.
    const auto water = [&](const QPointF& _at, qreal _radius, qreal _strength) {
        qreal waves[5];
        for (auto& w : waves) {
            w = random.generateDouble() * 2 * M_PI;
        }
        QPainterPath tide;
        for (int i = 0; i <= 300; ++i) {
            const qreal a = i / 300.0 * 2 * M_PI;
            qreal k = 1;
            for (int n = 0; n < 5; ++n) {
                k += 0.11 / (n + 1) * std::sin((n + 2) * a + waves[n]);
            }
            k += 0.022 * std::sin(17 * a + waves[1]) * std::sin(29 * a + waves[2]) + 0.012 * std::sin(47 * a + waves[3]);
            const QPointF p = _at + QPointF(std::cos(a) * 1.25, std::sin(a)) * _radius * k;
            i == 0 ? tide.moveTo(p) : tide.lineTo(p);
        }
        tide.closeSubpath();
        _painter.fillPath(tide, QColor(118, 80, 34, int(34 * _strength)));
        _painter.setBrush(Qt::NoBrush);
        for (const auto& [width, alpha] : { std::pair(0.5, 12), std::pair(0.24, 15), std::pair(0.09, 20), std::pair(0.022, 70) }) {
            _painter.setPen(QPen(QColor(104, 66, 24, int(alpha * _strength)), width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            _painter.drawPath(width > 0.05 ? coarse(tide, width) : tide);
        }
    };
    water({ r.right() - 0.9, r.bottom() - 1.7 }, 2.2, 1.0);
    if (gone) {
        water({ r.left() + 1.2, r.top() + 0.5 }, 1.25, 0.8);
        water({ r.left() + 3.0, r.top() + 4.2 }, 1.9, 1.0);
        // Tinta: una gota grande y sus salpicaduras.
        _painter.setPen(Qt::NoPen);
        const QPointF ink(r.left() + 0.62, 6.3);
        for (int i = 0; i < 70; ++i) {
            const qreal angle = random.generateDouble() * 2 * M_PI;
            const qreal away = i == 0 ? 0 : 0.12 + 1.3 * std::pow(random.generateDouble(), 2.0);
            const qreal size = i == 0 ? 0.13 : 0.012 + 0.05 * random.generateDouble() / (1 + away * 2);
            _painter.setBrush(QColor(24, 28, 48, 190));
            _painter.drawEllipse(ink + QPointF(std::cos(angle), std::sin(angle)) * away, size, size * 0.9);
        }
    }
    _painter.restore();
    // El lomo, gastado en los dobleces: se despellejó la capa de arriba, a lo largo.
    random.seed(_seed + 3);
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    for (int i = 0; i < int(150 * _damage); ++i) {
        const QPointF at(r.left() + (random.bounded(2) ? 0.37 : 0.57) + (random.generateDouble() - 0.5) * 0.05,
                         r.top() + 0.3 + random.generateDouble() * (r.height() - 0.6));
        QColor pale = _core.lighter(105);
        pale.setAlpha(90 + random.bounded(130));
        _painter.setPen(QPen(pale, 0.012 + 0.03 * random.generateDouble(), Qt::SolidLine, Qt::RoundCap));
        _painter.drawLine(at, at + QPointF((random.generateDouble() - 0.5) * 0.03, 0.05 + 0.32 * random.generateDouble()));
    }
    _painter.restore();
    // Quemadura de cigarro: hoyo, orilla carbonizada y halo tostado.
    if (gone) {
        const QPointF at(r.right() - 1.35, 7.45);
        const qreal ember = cm(0.42); // un cigarro mide 8 mm
        _painter.save();
        _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        blot(_painter, at, ember * 3.4, QColor(96, 52, 14), 130);
        _painter.setBrush(QColor(34, 20, 10, 235));
        _painter.setPen(Qt::NoPen);
        _painter.drawEllipse(at, ember * 1.3, ember * 1.2);
        _painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        _painter.setBrush(Qt::black);
        _painter.drawEllipse(at + QPointF(0.01, 0.01), ember, ember * 0.92);
        _painter.restore();
    }
}

// --- El vinil ---------------------------------------------------------------------------------------

/** El grano del vinil, repujado de fábrica: un mosaico de 5 cm en grises, para luz suave. */
const QImage& vinylGrain()
{
    static const QImage image = [] {
        constexpr int n = 256;
        QVector<qreal> height(n * n);
        QRandomGenerator random(122);
        for (const auto& [cells, weight] : { std::pair(64, 1.0), std::pair(32, 0.6) }) {
            QVector<qreal> knots(cells * cells);
            for (auto& k : knots) {
                k = random.generateDouble();
            }
            const qreal step = qreal(cells) / n;
            for (int y = 0; y < n; ++y) {
                for (int x = 0; x < n; ++x) {
                    const int i = int(x * step), j = int(y * step);
                    const qreal u = x * step - i, v = y * step - j;
                    const qreal su = u * u * (3 - 2 * u), sv = v * v * (3 - 2 * v);
                    const auto at = [&](int _i, int _j) { return knots.at((_j % cells) * cells + _i % cells); };
                    height[y * n + x] += weight * ((at(i, j) * (1 - su) + at(i + 1, j) * su) * (1 - sv)
                                                   + (at(i, j + 1) * (1 - su) + at(i + 1, j + 1) * su) * sv);
                }
            }
        }
        QImage made(n, n, QImage::Format_RGB32);
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                const qreal slope = height.at(y * n + x) - height.at((y + 2) % n * n + (x + 2) % n);
                const int g = std::clamp(int(128 + 78 * slope), 0, 255);
                made.setPixel(x, y, qRgb(g, g, g));
            }
        }
        return made;
    }();
    return image;
}

void drawVinylGrain(QPainter& _painter, const QPainterPath& _shape, qreal _scale, qreal _strength)
{
    if (layTile(_painter, _shape, "binder-vinil", cm(8), _scale, 0, 0.8 * _strength, QPainter::CompositionMode_SoftLight)) {
        return;
    }
    const int wide = std::clamp(int(cm(5) * _scale), 24, 256);
    const QImage tile = wide >= 256 ? vinylGrain() : vinylGrain().scaledToWidth(wide, Qt::SmoothTransformation);
    QBrush brush(tile);
    const qreal k = cm(5) / tile.width();
    brush.setTransform(QTransform::fromScale(k, k));
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_SoftLight);
    _painter.setOpacity(_strength);
    _painter.fillPath(_shape, brush);
    _painter.restore();
}

/** El cartón gris que va dentro del vinil, visto por un hueco: la orilla del vinil le hace sombra. */
void bareBoard(QPainter& _painter, const QPainterPath& _hole, const QColor& _vinyl, qreal _scale, uint _seed)
{
    _painter.save();
    _painter.setClipPath(coverShape(), Qt::IntersectClip); // nada fuera de la tapa
    _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    // El vinil se estiró alrededor: se pone blanco.
    _painter.setBrush(Qt::NoBrush);
    for (int i = 5; i >= 1; --i) {
        _painter.setPen(QPen(QColor(255, 255, 255, 13), 0.035 * i, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        _painter.drawPath(coarse(_hole, 0.035 * i));
    }
    _painter.setPen(Qt::NoPen);
    _painter.fillPath(_hole, QColor(178, 167, 146));
    _painter.setClipPath(_hole, Qt::IntersectClip);
    // Papel reciclado: a manchas, con su fibra, motas finas y capas que se fueron con el vinil.
    QRandomGenerator random(_seed);
    const QRectF b = _hole.boundingRect();
    const auto any = [&] { return QPointF(b.left() + random.generateDouble() * b.width(), b.top() + random.generateDouble() * b.height()); };
    const qreal area = b.width() * b.height();
    for (int i = 0; i < std::min(60, 8 + int(area * 14)); ++i) {
        blot(_painter, any(), 0.12 + 0.4 * random.generateDouble(), random.bounded(2) ? QColor(120, 104, 80) : QColor(226, 216, 194), 60);
    }
    for (int i = 0; i < std::min(26, 3 + int(area * 5)); ++i) {
        const QPointF at = any();
        const qreal size = 0.06 + 0.26 * random.generateDouble();
        QPolygonF ring;
        QPolygonF knots;
        for (int k = 0; k < 7; ++k) {
            const qreal turn = k / 7.0 * 2 * M_PI;
            knots << at + QPointF(std::cos(turn) * 1.4, std::sin(turn)) * size * (0.5 + 0.7 * random.generateDouble());
        }
        for (int k = 0; k < 7; ++k) {
            ring << wander(knots.at(k), knots.at((k + 1) % 7), 0.4, random);
        }
        QPainterPath layer;
        layer.addPolygon(ring);
        layer.closeSubpath();
        _painter.fillPath(layer.translated(0.010, 0.014), QColor(70, 56, 38, 90));
        _painter.fillPath(layer, i % 2 ? QColor(188, 177, 156) : QColor(168, 156, 134));
    }
    const int specks = std::min(700, int(area * 300));
    for (int i = 0; i < specks; ++i) {
        const QPointF at = any();
        const qreal turn = random.generateDouble() * M_PI;
        const QColor tones[] = { QColor(96, 82, 64, 70), QColor(238, 230, 212, 80), QColor(134, 122, 104, 70), QColor(90, 104, 128, 40) };
        _painter.setPen(QPen(tones[random.bounded(4)], 0.007, Qt::SolidLine, Qt::RoundCap));
        _painter.drawLine(at, at + QPointF(std::cos(turn), std::sin(turn)) * 0.03 * random.generateDouble());
    }
    multiplyFiber(_painter, _hole, _scale, _seed + 5, 1.0);
    // El grueso del vinil: sombra adentro, arriba y a la izquierda.
    _painter.setBrush(Qt::NoBrush);
    for (int i = 4; i >= 1; --i) {
        _painter.setPen(QPen(QColor(24, 20, 30, 34), 0.035 * i));
        _painter.drawPath(_hole.translated(0.022, 0.03));
    }
    _painter.restore();
    // Y el canto del vinil, que brilla.
    _painter.save();
    _painter.setClipPath(coverShape(), Qt::IntersectClip);
    _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    _painter.setBrush(Qt::NoBrush);
    _painter.setPen(QPen(_vinyl.lighter(122), 0.026, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    _painter.drawPath(_hole);
    _painter.setPen(QPen(_vinyl.darker(165), 0.009));
    _painter.drawPath(_hole.translated(0.012, 0.014));
    _painter.restore();
}

/**
 * Una rajada en el vinil: no llega a abrirse, enseña un hilo de cartón. Las orillas corren lisas, con
 * tironcitos, y cierran en punta. _open, lo más que se abre.
 */
QPainterPath vinylSlit(const QPolygonF& _points, qreal _open, QRandomGenerator& _random)
{
    const QPolygonF line = smooth(_points);
    QPolygonF one, two;
    qreal a = 0, b = 0;
    for (int i = 0; i < line.size(); ++i) {
        const qreal t = qreal(i) / (line.size() - 1);
        const QPointF d = line.at(std::min(i + 1, int(line.size()) - 1)) - line.at(std::max(i - 1, 0));
        const QPointF n = QPointF(-d.y(), d.x()) / std::max(1e-6, std::hypot(d.x(), d.y()));
        a = a * 0.72 + (_random.generateDouble() - 0.5) * 0.5; // dispareja, pero sin picos
        b = b * 0.72 + (_random.generateDouble() - 0.5) * 0.5;
        const qreal half = _open / 2 * std::pow(std::sin(M_PI * std::clamp(t, 0.0, 1.0)), 0.6);
        one << line.at(i) + n * half * (1 + 0.55 * a);
        two << line.at(i) - n * half * (0.55 + 0.45 * b);
    }
    return gapOf(one, two);
}

/** Las roturas del binder: la bisagra abierta y, al final, la tapa quebrada. */
QVector<Rip> binderRips(qreal _damage, uint _seed)
{
    const QRectF r = kCover;
    const qreal hinge = r.left() + 0.38;
    QVector<Rip> rips;
    Q_UNUSED(_seed)
    if (_damage > 0) { // la bisagra se abre desde arriba, cada vez más
        const qreal deep = _damage >= 1 ? 4.6 : 1.7 + 2.0 * _damage;
        rips.append({ smooth({ { hinge, r.top() - 0.03 }, { hinge + 0.03, r.top() + deep * 0.35 }, { hinge - 0.02, r.top() + deep * 0.7 }, { hinge, r.top() + deep } }),
                      0.10 + 0.14 * _damage, false, _damage >= 1 ? QVector<qreal> { 0.2, 0.72 } : QVector<qreal> { 0.4 } });
    }
    if (_damage > 0.7) { // y desde abajo
        const qreal deep = _damage >= 1 ? 3.4 : 2.3;
        rips.append({ smooth({ { hinge, r.bottom() + 0.03 }, { hinge - 0.03, r.bottom() - deep * 0.4 }, { hinge + 0.01, r.bottom() - deep } }),
                      0.12 + 0.12 * _damage, false, { 0.38 } });
    }
    return rips;
}

/** La tapa quebrada del 10: el cartón se partió y el vinil se rajó encima. */
Rip binderBreak()
{
    const QRectF r = kCover;
    return { smooth({ { r.left() + 0.95, 4.47 }, { r.left() + 2.3, 4.23 }, { r.left() + 3.9, 4.37 }, { r.left() + 6.2, 4.05 }, { r.left() + 8.6, 4.2 }, { r.right() + 0.05, 3.95 } }),
             0.15, true, { 0.27, 0.955 } };
}

/** El uso del vinil: no se mancha ni se despeluca; se raya, se opaca, se arruga y se cuartea. */
void wearVinyl(QPainter& _painter, const QPainterPath& _shape, const QColor& _vinyl, qreal _damage, uint _seed)
{
    const QRectF r = _shape.boundingRect();
    QRandomGenerator random(_seed);
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    _painter.setBrush(Qt::NoBrush);
    // Roces: rayitas blancas en manojos, todas para el mismo lado.
    for (int i = 0; i < int(5 + 20 * _damage); ++i) {
        const QPointF at(r.left() + 0.8 + random.generateDouble() * (r.width() - 1), r.top() + random.generateDouble() * r.height());
        const qreal turn = random.generateDouble() * M_PI;
        const QPointF d(std::cos(turn), std::sin(turn)), n(-d.y(), d.x());
        const int many = 3 + random.bounded(7);
        for (int k = 0; k < many; ++k) {
            const QPointF from = at + n * (0.03 * k) + d * (random.generateDouble() * 0.3);
            _painter.setPen(QPen(QColor(255, 255, 255, 34 + random.bounded(56)), 0.007 + 0.01 * random.generateDouble(), Qt::SolidLine, Qt::RoundCap));
            _painter.drawLine(from, from + d * (0.2 + 0.7 * random.generateDouble()));
        }
    }
    // Mugre gris pegada junto a los sellados.
    for (int i = 0; i < int(10 + 26 * _damage); ++i) {
        const bool tall = random.bounded(2);
        const QPointF at = tall ? QPointF(random.bounded(2) ? r.right() - 0.14 : r.left() + 0.66, r.top() + random.generateDouble() * r.height())
                                : QPointF(r.left() + random.generateDouble() * r.width(), random.bounded(2) ? r.top() + 0.14 : r.bottom() - 0.14);
        blot(_painter, at, 0.2 + 0.5 * random.generateDouble(), QColor(44, 46, 62), 14 + random.bounded(18));
    }
    // Arrugas largas y suaves, que salen de la bisagra y de las esquinas: el vinil se aflojó del cartón.
    random.seed(_seed + 9);
    for (int i = 0; i < int(16 * _damage); ++i) {
        const bool hinge = i % 3 != 2;
        const QPointF from = hinge ? QPointF(r.left() + 0.68, r.top() + 0.5 + random.generateDouble() * (r.height() - 1))
                                   : QPointF(r.right() - 0.2, r.top() + 0.6 + random.generateDouble() * (r.height() - 1.2));
        const qreal way = hinge ? 1 : -1;
        const qreal length = 0.8 + 2.0 * random.generateDouble();
        const qreal lean = (random.generateDouble() - 0.5) * 1.1;
        QPainterPath fold(from);
        fold.cubicTo(from + QPointF(way * length * 0.35, lean * 0.1), from + QPointF(way * length * 0.7, lean * 0.8), from + QPointF(way * length, lean));
        const QPainterPath body = [&] { // más ancha al nacer
            QPainterPathStroker pen;
            pen.setWidth(0.10);
            pen.setCapStyle(Qt::RoundCap);
            return pen.createStroke(fold);
        }();
        QLinearGradient dark(from, from + QPointF(way * length, lean));
        dark.setColorAt(0, QColor(18, 24, 60, 62));
        dark.setColorAt(1, QColor(18, 24, 60, 0));
        _painter.fillPath(body.translated(0.03, 0.055), dark);
        QLinearGradient bright(from, from + QPointF(way * length, lean));
        bright.setColorAt(0, QColor(255, 255, 255, 120));
        bright.setColorAt(1, QColor(255, 255, 255, 0));
        _painter.setPen(QPen(QBrush(bright), 0.035, Qt::SolidLine, Qt::RoundCap));
        _painter.drawPath(fold);
    }
    // La bisagra cuarteada: grietas cortas atravesadas, blancas de tanto doblarse.
    random.seed(_seed + 17);
    for (const qreal x : { 0.15, 0.38, 0.64 }) {
        for (int i = 0; i < int(130 * _damage); ++i) {
            const qreal y = r.top() + random.generateDouble() * r.height();
            const qreal wide = 0.03 + 0.11 * random.generateDouble();
            const QPointF at(r.left() + x + (random.generateDouble() - 0.5) * 0.08, y);
            const QPointF d(wide / 2, (random.generateDouble() - 0.5) * 0.07);
            _painter.setPen(QPen(QColor(255, 255, 255, 60 + random.bounded(100)), 0.012, Qt::SolidLine, Qt::RoundCap));
            _painter.drawLine(at - d, at + d);
            if (i % 3 == 0) {
                _painter.setPen(QPen(_vinyl.darker(190), 0.007));
                _painter.drawLine(at - d + QPointF(0, 0.012), at + d + QPointF(0, 0.012));
            }
        }
    }
    _painter.restore();
}

/** El vinil roto. Se despega del cartón gris; solo la bisagra y lo quebrado atraviesan la tapa. */
void ruinVinyl(QPainter& _painter, const QColor& _vinyl, qreal _damage, qreal _scale, uint _seed)
{
    const QRectF r = kCover;
    uint holes = 0;
    const auto shape = [&holes, _seed](const QPolygonF& _points) { // gastado de tanto rozar: orilla suave y dispareja
        QRandomGenerator random(_seed + 300 + ++holes);
        QPolygonF edge;
        for (int i = 0; i < _points.size(); ++i) {
            const QPointF a = _points.at(i), d = _points.at((i + 1) % _points.size()) - a;
            for (const qreal t : { 0.0, 0.25, 0.5, 0.75 }) {
                edge << a + d * t + QPointF(-d.y(), d.x()) * (t > 0 ? 0.22 * (random.generateDouble() - 0.5) : 0);
            }
        }
        return smoothClosed(edge);
    };
    // Las esquinas de la derecha, gastadas hasta el cartón: primero la de abajo.
    const qreal rub = 0.30 + 0.45 * _damage;
    const QPointF low = r.bottomRight(), top = r.topRight();
    if (_damage < 1) {
        bareBoard(_painter, shape({ low + QPointF(0.2, 0.2), low + QPointF(-rub * 1.2, 0.12), low + QPointF(-rub * 0.75, -rub * 0.3), low + QPointF(-rub * 0.3, -rub * 0.65), low + QPointF(0.12, -rub * 1.35) }),
                  _vinyl, _scale, _seed + 1);
    }
    if (_damage > 0.4) {
        const qreal k = rub * 0.8;
        bareBoard(_painter, shape({ top + QPointF(0.2, -0.2), top + QPointF(-k * 1.3, -0.12), top + QPointF(-k * 0.7, k * 0.35), top + QPointF(-k * 0.25, k * 0.6), top + QPointF(0.12, k * 1.2) }),
                  _vinyl, _scale, _seed + 2);
        // El sellado de la orilla derecha se abrió: se ve una tira del cartón, y de ahí salen rajadas.
        QRandomGenerator random(_seed + 60);
        const qreal from = 5.9, to = 9.0 + 0.9 * _damage;
        QPolygonF seam { { r.right() + 0.2, from }, { r.right() - 0.03, from + 0.08 } };
        qreal drift = 0;
        for (qreal y = from + 0.3; y < to; y += 0.27) {
            drift = 0.6 * drift + 0.16 * (random.generateDouble() - 0.5);
            const qreal t = (y - from) / (to - from);
            seam << QPointF(r.right() - (0.10 + 0.24 * _damage * std::pow(std::sin(M_PI * t), 0.6)) - drift, y);
        }
        seam << QPointF(r.right() - 0.03, to) << QPointF(r.right() + 0.2, to + 0.1);
        QPainterPath open = smoothClosed(seam);
        open.setFillRule(Qt::WindingFill);
        open = open.united(vinylSlit({ { r.right() + 0.05, 6.9 }, { r.right() - 0.5, 7.02 }, { r.right() - 0.95, 6.86 }, { r.right() - 1.35, 6.98 } }, 0.13, random));
        open = open.united(vinylSlit({ { r.right() + 0.05, 8.7 }, { r.right() - 0.4, 8.62 }, { r.right() - 0.85, 8.78 } }, 0.10, random));
        bareBoard(_painter, open, _vinyl, _scale, _seed + 3);
    }
    if (_damage > 0.7) {
        // Una rajada larga, arriba a la izquierda, con sus ramas, y otras chicas.
        QRandomGenerator random(_seed + 61);
        QPainterPath slash = vinylSlit({ { 1.75, 2.0 }, { 2.35, 2.28 }, { 2.95, 2.34 }, { 3.6, 2.72 }, { 4.35, 2.86 } }, 0.20 + 0.05 * _damage, random);
        slash = slash.united(vinylSlit({ { 2.9, 2.33 }, { 3.02, 2.62 }, { 2.95, 2.95 }, { 3.1, 3.3 } }, 0.10, random));
        slash = slash.united(vinylSlit({ { 3.55, 2.7 }, { 3.85, 2.5 }, { 4.2, 2.44 } }, 0.07, random));
        bareBoard(_painter, slash, _vinyl, _scale, _seed + 4);
        bareBoard(_painter, vinylSlit({ { r.right() - 2.1, r.bottom() + 0.05 }, { r.right() - 2.2, r.bottom() - 0.35 }, { r.right() - 2.05, r.bottom() - 0.75 } }, 0.10, random), _vinyl, _scale, _seed + 8);
        // Quemadura de cigarro: el vinil no se agujera, se derrite; queda un cráter con su borde.
        const QPointF at(r.right() - 1.75, r.bottom() - 0.62);
        const qreal ember = cm(0.42);
        _painter.save();
        _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        blot(_painter, at, ember * 2.4, QColor(66, 46, 32), 120);
        _painter.setPen(QPen(_vinyl.darker(150), 0.075));
        _painter.setBrush(QColor(38, 28, 24));
        _painter.drawEllipse(at, ember * 1.1, ember);
        _painter.setBrush(Qt::NoBrush);
        _painter.setPen(QPen(QColor(255, 255, 255, 150), 0.018, Qt::SolidLine, Qt::RoundCap));
        _painter.drawArc(QRectF(at.x() - ember * 1.25, at.y() - ember * 1.15, ember * 2.5, ember * 2.3), 100 * 16, 95 * 16);
        _painter.restore();
    }
    QVector<Rip> rips = binderRips(_damage, _seed);
    QRandomGenerator random(_seed + 5);
    QPainterPath gone;
    gone.setFillRule(Qt::WindingFill);
    if (_damage >= 1) {
        // Partida: el cartón se quebró en zigzag debajo; encima, el vinil rajado y blanco.
        const Rip broken = binderBreak();
        const auto [one, two] = broken.sides(0, random);
        QPainterPathStroker wide;
        wide.setWidth(0.13);
        wide.setJoinStyle(Qt::RoundJoin);
        const QPainterPath slit = gapOf(one, two);
        bareBoard(_painter, slit.united(wide.createStroke(slit)), _vinyl, _scale, _seed + 6);
        const QPolygonF crack = wander(broken.line.first(), broken.line.last(), 0.0, random);
        QPolygonF up, down;
        for (int i = 0; i < broken.line.size(); ++i) {
            const qreal half = 0.05 + 0.03 * random.generateDouble();
            up << broken.line.at(i) + QPointF(0, -half);
            down << broken.line.at(i) + QPointF(0, half);
        }
        gone.addPath(gapOf(up, down));
        // La esquina de abajo a la derecha se quebró completa: se ven las capas del cartón.
        const QPolygonF corner = wander(low + QPointF(-1.55, 0.05), low + QPointF(0.05, -1.75), 0.16, random);
        QPainterPath lost;
        lost.addPolygon(corner + QPolygonF { low + QPointF(0.4, -1.75), low + QPointF(0.4, 0.4), low + QPointF(-1.55, 0.4) });
        lost.closeSubpath();
        bareBoard(_painter, lost.united(wide.createStroke(lost)), _vinyl, _scale, _seed + 7);
        gone.addPath(lost);
    }
    for (const auto& rip : std::as_const(rips)) {
        const auto [one, two] = rip.sides(0, random);
        const QPainterPath slit = gapOf(one, two);
        _painter.save();
        _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        _painter.setBrush(Qt::NoBrush);
        for (int i = 5; i >= 1; --i) {
            _painter.setPen(QPen(QColor(255, 255, 255, 30), 0.055 * i, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            _painter.drawPath(slit);
        }
        _painter.setPen(QPen(_vinyl.lighter(120), 0.04, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        _painter.drawPath(slit);
        _painter.restore();
        gone.addPath(slit);
    }
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    _painter.fillPath(gone, Qt::black);
    _painter.restore();
}

/** La esquina de abajo a la derecha, doblada hacia el frente: se corta y se pinta el revés. */
void dogEar(QPainter& _painter, const QColor& _color, qreal _amount)
{
    if (_amount <= 0) {
        return;
    }
    const qreal side = 0.35 + 0.75 * _amount;
    const QPointF corner = kFront.bottomRight();
    const QPointF a(corner.x(), corner.y() - side * 1.15);
    const QPointF b(corner.x() - side, corner.y());
    QPainterPath cut(a);
    cut.lineTo(corner + QPointF(0.2, -side * 1.15));
    cut.lineTo(corner + QPointF(0.2, 0.2));
    cut.lineTo(corner + QPointF(-side, 0.2));
    cut.lineTo(b);
    cut.closeSubpath();
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    _painter.fillPath(cut, Qt::black);
    _painter.restore();
    // El reflejo de la esquina sobre la línea del doblez.
    const QPointF d = (b - a) / std::hypot(b.x() - a.x(), b.y() - a.y());
    const QPointF v = corner - a;
    const QPointF foot = a + d * (v.x() * d.x() + v.y() * d.y());
    const QPointF tip = foot + (foot - corner) * 0.92;
    QPainterPath flap(a);
    flap.quadTo((a + tip) / 2 + QPointF(-0.03, 0.02), tip);
    flap.quadTo((b + tip) / 2 + QPointF(0.02, 0.03), b);
    flap.closeSubpath();
    _painter.setPen(Qt::NoPen);
    for (int i = 4; i >= 1; --i) {
        _painter.setBrush(QColor(50, 32, 10, 20));
        _painter.drawPath(flap.translated(-0.028 * i, -0.022 * i));
    }
    QLinearGradient fold(foot, tip);
    fold.setColorAt(0.0, _color.darker(118));
    fold.setColorAt(0.25, _color.lighter(105));
    fold.setColorAt(1.0, _color.darker(104));
    _painter.setBrush(fold);
    _painter.drawPath(flap);
    _painter.setPen(QPen(QColor(70, 48, 22, 80), 0.014));
    _painter.setBrush(Qt::NoBrush);
    _painter.drawPath(flap);
}

/** Las hojas, y lo del corcho entre ellas: fichas, fotos y post-its. */
void drawSheets(QPainter& painter, const ProjectContents& _contents, int _count, qreal _spread, qreal _damage, uint _seed)
{
    // Las hojas, asomadas arriba, a la derecha y abajo. Cada una sale de su propio azar: al sumar
    // más, las de antes no se mueven. Entre ellas, lo del corcho: fichas, fotos y post-its.
    const QColor papers[] = { QColor(252, 250, 244), QColor(246, 242, 230), QColor(255, 254, 250),
                              QColor(240, 235, 220), QColor(250, 243, 206) };
    for (int i = 0; i < _count; ++i) {
        QRandomGenerator random(_seed + 101 * uint(i) + 7);
        const qreal x = 0.72 + (random.generateDouble() * 0.54 + 0.04) * _spread;
        const qreal y = 0.76 - (random.generateDouble() * 0.30 - 0.02) * _spread;
        const qreal angle = (random.generateDouble() - 0.5) * (2.6 + 1.6 * _damage) * _spread;
        looseSheet(painter, QRectF(x, y, cm(21.59), cm(27.94)), angle, papers[random.bounded(100) < 12 ? 4 : random.bounded(4)]);
        if (i == 1 && _contents.corkCards > 0) { // una ficha, con su raya roja
            const QRectF card(4.3, 0.26, cm(12.7), cm(7.62)); // 12,7 × 7,6 cm
            looseSheet(painter, card, -2.5, QColor(253, 252, 246));
            painter.save();
            painter.translate(card.center());
            painter.rotate(-2.5);
            painter.fillRect(QRectF(-card.width() / 2, -card.height() / 2 + 0.3, card.width(), 0.02), QColor(200, 70, 70, 170));
            painter.restore();
        }
        if (i == 2 && _contents.corkPhotos > 0) { // una foto, con su marco blanco
            const QRectF photo(9.2 - cm(12.7), 7.7, cm(12.7), cm(8.9)); // 12,7 × 8,9 cm
            looseSheet(painter, photo, 4, QColor(250, 249, 245));
            painter.save();
            painter.translate(photo.center());
            painter.rotate(4);
            const QRectF inner = photo.translated(-photo.center()).adjusted(0.12, 0.12, -0.12, -0.12);
            QLinearGradient image(inner.topLeft(), inner.bottomRight());
            image.setColorAt(0, QColor(70, 82, 96));
            image.setColorAt(1, QColor(168, 128, 92));
            painter.fillRect(inner, image);
            painter.restore();
        }
    }
    // Post-its de 7,6 cm que asoman por la derecha.
    for (int i = 0; _count > 0 && i < _contents.postIts.size(); ++i) {
        const qreal tops[] = { 4.0, 1.5, 6.6 };
        const qreal angles[] = { 2.5, -3.0, -1.5 };
        looseSheet(painter, QRectF(9.12 - 0.08 * i - cm(7.62), tops[i], cm(7.62), cm(7.62)), angles[i], _contents.postIts.at(i));
    }
}

/** El sello con el nombre, marcado en la tapa. _light: tinta clara sobre un vinil oscuro. */
void drawStamp(QPainter& painter, const QString& _title, const QPointF& _center, const QColor& _ink, bool _light,
               qreal _scale, uint _seed)
{
    QSizeF size;
    const QPainterPath stamp = stampPath(_title, QSizeF(7.1, 1.5), &size);
    Layer ink(_scale);
    const auto place = [&](QPainter& _p) {
        _p.translate(_center);
        _p.rotate(-2.2);
    };
    painter.save();
    place(painter);
    painter.setPen(Qt::NoPen);
    painter.fillPath(stamp.translated(0.022, 0.03), QColor(255, 253, 242, _light ? 40 : 120));
    painter.fillPath(stamp.translated(-0.012, -0.018), QColor(50, 28, 10, _light ? 150 : 70));
    painter.restore();
    place(ink.painter);
    ink.painter.fillPath(stamp, _ink);
    ink.painter.end();
    InkWear::apply(&ink.image, QRectF(ink.image.rect()), _scale / kUnit, InkWear::Kind::Print, _seed * 5 + 1);
    painter.save();
    painter.setCompositionMode(_light ? QPainter::CompositionMode_SourceOver : QPainter::CompositionMode_Multiply);
    painter.drawImage(kArea, ink.image);
    painter.restore();
}

/** Una tira de la cinta del corcho, a su medida (_long: cuántas veces más grande). */
void drawStrip(QPainter& _painter, const QPointF& _at, qreal _angle, uint _strip, qreal _long, const QColor& _color)
{
    const qreal units = cm(2.54 / CorkBoard::kUnitsPerInch);
    _painter.save();
    _painter.translate(_at);
    _painter.rotate(_angle);
    _painter.scale(units * _long, units * _long);
    _painter.translate(0, cork::kTapeLift);
    cork::drawTape(&_painter, QPointF(), _color, _strip);
    _painter.restore();
}

/** Donde la cinta pasa sobre el hueco se hunde un poco: una sombra y un brillo, a lo ancho. */
void tapeDip(QPainter& _painter, qreal _wide, int _alpha)
{
    QLinearGradient dip(-0.14, 0, 0.14, 0);
    dip.setColorAt(0.0, QColor(30, 22, 10, 0));
    dip.setColorAt(0.42, QColor(30, 22, 10, _alpha));
    dip.setColorAt(0.6, QColor(255, 255, 255, _alpha));
    dip.setColorAt(1.0, QColor(255, 255, 255, 0));
    _painter.fillRect(QRectF(-0.14, -_wide / 2, 0.28, _wide), dip);
}

/**
 * El relieve de una tira de cinta de verdad (las fotos de Adobe Stock, si están en esta Mac): sus arrugas y
 * su luz, en grises alrededor del medio, para fundirse con luz dura sobre la plateada.
 */
QImage tapeRelief(uint _which)
{
    static const QVector<QImage> all = [] {
        QVector<QImage> made;
        for (const int index : { 0, 9, 1, 6, 3, 2 }) {
            const QImage photo = Textures::image("corcho-cinta-" + QString::number(index));
            if (photo.isNull()) {
                continue;
            }
            // Solo el centro: las orillas de la foto están rasgadas a otra medida.
            const QImage part = photo.copy(photo.width() * 14 / 100, photo.height() * 18 / 100, photo.width() * 72 / 100, photo.height() * 60 / 100)
                                    .convertToFormat(QImage::Format_ARGB32);
            qreal sum = 0, squares = 0;
            for (int y = 0; y < part.height(); ++y) {
                for (int x = 0; x < part.width(); ++x) {
                    const qreal g = qGray(part.pixel(x, y));
                    sum += g;
                    squares += g * g;
                }
            }
            const qreal mean = sum / (part.width() * part.height());
            // Todas con la misma fuerza: la foto lisa se marca, la muy arrugada no se quema.
            const qreal spread = std::sqrt(std::max(1.0, squares / (part.width() * part.height()) - mean * mean));
            const qreal gain = std::min(5.0, 25 / spread);
            QImage relief(part.size(), QImage::Format_RGB32);
            for (int y = 0; y < part.height(); ++y) {
                for (int x = 0; x < part.width(); ++x) {
                    const QRgb c = part.pixel(x, y);
                    const qreal d = qAlpha(c) < 200 ? 0 : qGray(c) - mean;
                    const int g = std::clamp(int(128 + 58 * std::tanh(d * gain / 58)), 0, 255);
                    relief.setPixel(x, y, qRgb(g, g, g));
                }
            }
            made.append(relief);
        }
        return made;
    }();
    return all.isEmpty() ? QImage() : all.at(int(_which % uint(all.size())));
}

/**
 * Cinta de ducto: 4,8 cm de ancho, opaca, plateada, con su tejido, cortada con los dedos. (0,0) es el
 * centro; corre a lo largo de x. Es otra cosa que la cinta de papel de las carpetas.
 */
void ductTape(QPainter& _painter, const QPointF& _at, qreal _angle, qreal _longCm, qreal _scale, uint _seed)
{
    const qreal high = cm(4.8), wide = cm(_longCm);
    QRandomGenerator random(_seed);
    // Una tira de verdad, con sus puntas rasgadas y sus pliegues, si están las fotos.
    static const int strips = Textures::count("binder-ducto-");
    if (strips > 0) {
        const QString name = QStringLiteral("binder-ducto-%1").arg(_seed % uint(strips)); // una tras otra: dos vecinas nunca son la misma
        const QImage whole = Textures::image(name);
        const qreal span = high * whole.width() / whole.height();
        QImage strip = photoFor(name, span * _scale);
        if (random.bounded(2)) {
            strip.flip(Qt::Horizontal | Qt::Vertical);
        }
        _painter.save();
        _painter.translate(_at);
        _painter.rotate(_angle);
        const QRectF box(-span / 2, -high / 2, span, high);
        QImage shade = strip.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        {
            QPainter dark(&shade);
            dark.setCompositionMode(QPainter::CompositionMode_SourceIn);
            dark.fillRect(shade.rect(), QColor(14, 14, 24, 34));
        }
        for (int i = 4; i >= 1; --i) {
            _painter.drawImage(box.translated(0.012 * i, 0.018 * i), shade);
        }
        _painter.drawImage(box, strip);
        _painter.restore();
        return;
    }
    QPolygonF outline;
    const auto end = [&](qreal _x, bool _down) { // rasgada: casi derecha, con hilitos
        const qreal lean = (random.generateDouble() - 0.5) * 0.18;
        for (int i = 0; i <= 26; ++i) {
            const qreal t = _down ? i / 26.0 : 1 - i / 26.0;
            outline << QPointF(_x + lean * (t - 0.5) + (random.generateDouble() - 0.5) * 0.035, (t - 0.5) * high);
        }
    };
    end(wide / 2, true);
    end(-wide / 2, false);
    QPainterPath tape;
    tape.addPolygon(outline);
    tape.closeSubpath();
    _painter.save();
    _painter.translate(_at);
    _painter.rotate(_angle);
    _painter.setPen(Qt::NoPen);
    for (int i = 4; i >= 1; --i) {
        _painter.setBrush(QColor(14, 14, 24, 30));
        _painter.drawPath(tape.translated(0.012 * i, 0.018 * i));
    }
    // La tira va en su propia imagen: lo de adentro se pinta «solo sobre lo pintado» (un recorte dentro del
    // recorte de la tapa la dejaba lisa).
    const QRectF area = tape.boundingRect().adjusted(-0.05, -0.05, 0.05, 0.05);
    QImage strip((area.size() * _scale).toSize(), QImage::Format_ARGB32_Premultiplied);
    strip.fill(Qt::transparent);
    QPainter p(&strip);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    p.scale(_scale, _scale);
    p.translate(-area.topLeft());
    p.setPen(Qt::NoPen);
    p.fillPath(tape, QColor(168, 171, 176));
    p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    // El plástico plateado es satinado: refleja a manchas anchas, no parejo.
    for (int i = 0; i < 9; ++i) {
        const QPointF at((random.generateDouble() - 0.5) * wide, (random.generateDouble() - 0.5) * high);
        blot(p, at, 0.5 + 0.7 * random.generateDouble(), i % 2 ? QColor(226, 229, 234) : QColor(118, 122, 130), 70);
    }
    // La tela de adentro apenas se adivina: hilos cada 1,3 mm, disparejos.
    const qreal thread = cm(0.13);
    const qreal weave = 15 * ramp(thread * _scale, 1.6, 4.0);
    if (weave > 1) {
        for (qreal x = -wide / 2; x < wide / 2; x += thread) {
            p.fillRect(QRectF(x, -high / 2, thread * 0.35, high), QColor(40, 44, 54, int(weave * (0.4 + random.generateDouble()))));
        }
        for (qreal y = -high / 2; y < high / 2; y += thread) {
            p.fillRect(QRectF(-wide / 2, y, wide, thread * 0.35), QColor(40, 44, 54, int(weave * (0.4 + random.generateDouble()))));
        }
    }
    // Las arrugas, de una tira de verdad.
    if (const QImage relief = tapeRelief(_seed); !relief.isNull()) {
        p.save();
        p.setCompositionMode(QPainter::CompositionMode_HardLight);
        p.setOpacity(0.8);
        p.setClipPath(tape);
        p.scale(random.bounded(2) ? 1 : -1, random.bounded(2) ? 1 : -1);
        p.drawImage(area, relief);
        p.restore();
    }
    // Mugre: poca, y casi toda en la orilla, donde asoma el pegamento.
    for (int i = 0; i < 22; ++i) {
        const QPointF at((random.generateDouble() - 0.5) * wide, (random.bounded(2) ? -0.5 : 0.5) * high);
        blot(p, at, 0.08 + 0.2 * random.generateDouble(), QColor(52, 46, 40), 50);
    }
    p.fillRect(QRectF(-0.09, -high / 2, 0.18, high), [&] { // sobre la rajada se hunde apenas
        QLinearGradient dip(-0.09, 0, 0.09, 0);
        dip.setColorAt(0.0, QColor(30, 32, 40, 0));
        dip.setColorAt(0.45, QColor(30, 32, 40, 44));
        dip.setColorAt(0.65, QColor(255, 255, 255, 40));
        dip.setColorAt(1.0, QColor(255, 255, 255, 0));
        return QBrush(dip);
    }());
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 90), 0.03));
    p.drawPath(tape.translated(0.008, 0.012));
    p.setPen(QPen(QColor(64, 68, 78, 150), 0.012));
    p.drawPath(tape);
    p.end();
    _painter.drawImage(area, strip);
    // Los hilos que cuelgan de lo rasgado.
    for (int i = 0; i < 9; ++i) {
        const bool right = random.bounded(2);
        const QPointF from((right ? 1 : -1) * wide / 2, (random.generateDouble() - 0.5) * high * 0.9);
        _painter.setPen(QPen(QColor(226, 228, 232, 210), 0.009, Qt::SolidLine, Qt::RoundCap));
        _painter.drawLine(from, from + QPointF((right ? 1 : -1) * (0.03 + 0.09 * random.generateDouble()), (random.generateDouble() - 0.5) * 0.06));
    }
    _painter.restore();
}

/**
 * Los remiendos: cada tira va donde está la rasgadura, atravesada y con la rotura a la mitad, que es
 * como se pone para que jale los dos lados. En la orilla da la vuelta hacia atrás: ahí se corta.
 */
void mend(QPainter& _painter, const QVector<Rip>& _rips, const QPainterPath& _body, bool _duct, qreal _scale, uint _seed)
{
    _painter.save();
    _painter.setClipPath(_body, Qt::IntersectClip);
    uint strip = 0;
    for (const auto& rip : _rips) {
        for (const qreal t : rip.mends) {
            QRandomGenerator random(_seed + 13 * ++strip);
            const qreal angle = rip.angle(t) + 90 + (random.generateDouble() - 0.5) * 9;
            if (_duct) {
                ductTape(_painter, rip.at(t), angle, 5.4 + 0.7 * random.generateDouble(), _scale, _seed + strip);
            } else {
                drawStrip(_painter, rip.at(t), angle, _seed + 13 * strip, 1.5 + 0.2 * random.generateDouble(), QColor(236, 214, 150));
                _painter.save();
                _painter.translate(rip.at(t));
                _painter.rotate(angle);
                tapeDip(_painter, cm(1.7), 46);
                _painter.restore();
            }
        }
    }
    _painter.restore();
}

/** El plumón rojo, a mano (un óvalo de dos vueltas en _middle), y gotas de café en la tarjeta. */
void redMarker(QPainter& _painter, const QPointF& _middle, uint _seed)
{
    QPainterPath oval;
    for (int i = 0; i <= 150; ++i) {
        const qreal t = i / 75.0 - 0.06;
        const qreal a = t * 2 * M_PI - 2.3;
        const qreal k = 1 + 0.035 * std::sin(a * 1.5 + _seed % 7) + 0.03 * t;
        const QPointF p = _middle + QPointF(3.72 * std::cos(a) * k, 0.98 * std::sin(a) * k - 0.1 * std::cos(a));
        i == 0 ? oval.moveTo(p) : oval.lineTo(p);
    }
    _painter.save();
    _painter.setBrush(Qt::NoBrush);
    _painter.setPen(QPen(QColor(208, 36, 32, 205), cm(0.2), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    _painter.drawPath(oval);
    _painter.setCompositionMode(QPainter::CompositionMode_Multiply);
    QRandomGenerator drops(_seed ^ 0xd0u);
    for (int i = 0; i < 9; ++i) {
        const QPointF at = _middle + QPointF(-3.3 + drops.generateDouble() * 5.4, 1.3 + drops.generateDouble() * 3.2);
        const qreal size = 0.05 + drops.generateDouble() * 0.16;
        _painter.setPen(QPen(QColor(134, 84, 36, 120), 0.02));
        _painter.setBrush(QColor(170, 120, 66, 64));
        _painter.drawEllipse(at, size, size * 0.94);
    }
    _painter.restore();
}

/** La sombra de todo en el tapete, debajo; más grande mientras más gordo. */
void groundShadow(QImage* _image, qreal _scale, qreal _full)
{
    QPainter under(_image);
    under.setCompositionMode(QPainter::CompositionMode_DestinationOver);
    under.setRenderHint(QPainter::SmoothPixmapTransform);
    const QImage near = PaperShadow::of(*_image, _scale, 0.06, QColor(0, 6, 18), 0.42);
    const QImage wide = PaperShadow::of(*_image, _scale, 0.16 + 0.08 * _full, QColor(0, 6, 18), 0.34);
    const QRectF target(_image->rect());
    under.drawImage(target.translated(0, 0.05 * _scale), near);
    under.drawImage(target.translated(0, (0.10 + 0.06 * _full) * _scale), wide);
}

/** El vinil de la foto que mandó el autor y el cuero de siempre: lo de un proyecto sin color elegido. */
const QColor kBinderBlue(143, 173, 226);
const QColor kBookLeather(66, 38, 26);

/**
 * Del nivel 6 al 9, el proyecto ya no cabe en una carpeta: se muda a un binder (el autor, 21-dic). El
 * modelo es la foto que mandó: un binder de vinil azul claro, **cerrado**, así que las argollas no se ven;
 * se ven el lomo con sus dos remaches, la bisagra y el vinil sellado alrededor del cartón. Nuevo y limpio
 * en el 6; del 7 en adelante asoman separadores y hojas, y se rompe igual que la carpeta.
 */
QImage paintBinder(const ProjectContents& _contents, const QColor& _color, qreal _pixelsPerCm)
{
    const qreal _scale = _pixelsPerCm * kUnit;
    const uint seed = uint(qHash(_contents.path));
    const int step = std::clamp(_contents.level() - kBinderLevel, 0, 3);
    const qreal damage = std::array { 0.0, 0.3, 0.75, 1.0 }[step];
    const int sheets = std::array { 12, 22, 38, 60 }[step];
    // El vinil: el azul de la foto si la carpeta era neutra; si el autor le puso color, ese.
    // Cualquiera que elija, también manila, crema o gris: antes esos tres salían del azul de siempre y
    // parecía que el color no se podía cambiar.
    const QColor vinyl = _color == kBinderBlue ? kBinderBlue
                                               : QColor::fromHslF(std::max(0.f, _color.hslHueF()), _color.hslSaturationF() * 0.8,
                                                              std::clamp(_color.lightnessF() * 0.92, 0.62, 0.84));
    const auto palette = colors();
    const bool plain = _color == kBinderBlue || _color == palette.at(0).first || _color == palette.at(1).first
        || _color == palette.last().first; // tapa sin color: la tarjeta sí lleva
    const QPainterPath shape = coverShape();
    const QRectF r = kCover;
    Layer all(_scale);
    QPainter& painter = all.painter;

    // La tapa de atrás, vencida por lo que carga.
    painter.save();
    painter.translate(r.bottomLeft());
    painter.rotate(0.5 + 1.3 * damage);
    painter.translate(-r.bottomLeft());
    painter.setPen(QPen(vinyl.darker(150), 0.02));
    painter.setBrush(vinyl.darker(116));
    painter.drawPath(shape);
    painter.restore();

    // Separadores con pestaña de color, y las hojas.
    const QColor tabs[] = { QColor(222, 84, 72), QColor(240, 176, 64), QColor(110, 178, 104), QColor(76, 144, 204), QColor(158, 112, 190) };
    QRandomGenerator random(seed + 77);
    for (int i = 0; step > 0 && i < 5; ++i) {
        const qreal slip = (random.generateDouble() - 0.5) * (0.1 + 0.5 * damage);
        painter.save();
        painter.translate(r.center());
        painter.rotate((random.generateDouble() - 0.5) * (0.8 + 3.4 * damage));
        painter.translate(-r.center());
        const QRectF tab(r.right() - 0.5, r.top() + 0.9 + i * 1.85 + slip, 0.86 + 0.12 * damage, cm(3.8));
        QPainterPath flag;
        flag.addRoundedRect(tab, 0.1, 0.1);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(20, 14, 6, 60));
        painter.drawPath(flag.translated(0.03, 0.05));
        painter.setBrush(tabs[i]);
        painter.drawPath(flag);
        painter.fillRect(QRectF(tab.right() - 0.26, tab.top() + 0.22, 0.14, tab.height() - 0.44), QColor(255, 253, 246, 215));
        painter.restore();
    }
    painter.save();
    painter.translate(0.99, -0.30); // las hojas van más a la derecha: las sujetan las argollas, adentro
    drawSheets(painter, _contents, sheets, 0.55 + 1.05 * damage, damage, seed);
    painter.restore();

    // El lomo, que da vuelta hacia abajo: de canto, más oscuro mientras más se aleja, con los dos remaches
    // que sujetan las argollas por dentro.
    {
        QPainterPath spine;
        spine.addRoundedRect(kSpine, 0.13, 0.13);
        QLinearGradient turn(kSpine.topLeft(), kSpine.topRight());
        turn.setColorAt(0.0, vinyl.darker(158));
        turn.setColorAt(0.22, vinyl.darker(124));
        turn.setColorAt(0.5, vinyl.lighter(108));
        turn.setColorAt(0.72, vinyl.darker(112));
        turn.setColorAt(1.0, vinyl.darker(150));
        painter.setPen(QPen(vinyl.darker(170), 0.016));
        painter.setBrush(turn);
        painter.drawPath(spine);
        for (const qreal y : { kSpine.top() + cm(3.1), kSpine.bottom() - cm(3.1) }) {
            const QPointF at(kSpine.left() + 0.20, y); // 9 mm, vistos de lado
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(20, 26, 44, 90));
            painter.drawEllipse(at + QPointF(0.02, 0.035), 0.105, 0.18);
            QLinearGradient steel(at - QPointF(0.08, 0.15), at + QPointF(0.08, 0.15));
            steel.setColorAt(0.0, QColor(250, 251, 253));
            steel.setColorAt(0.5, QColor(168, 172, 180));
            steel.setColorAt(1.0, QColor(92, 96, 106));
            painter.setBrush(steel);
            painter.drawEllipse(at, 0.095, 0.165);
            painter.setBrush(QColor(38, 42, 52));
            painter.drawEllipse(at, 0.042, 0.08);
        }
    }

    // La tapa de adelante.
    Layer front(_scale);
    {
        QPainter& f = front.painter;
        QLinearGradient light(r.topLeft(), r.bottomRight());
        light.setColorAt(0.0, vinyl.lighter(107));
        light.setColorAt(0.5, vinyl);
        light.setColorAt(1.0, vinyl.darker(108));
        f.fillPath(shape, light);
        f.save();
        f.setClipPath(shape);
        // El grano del vinil: el del tapete si está; si no, la fibra del papel.
        const QImage skin = Textures::image("tapete-piel");
        if (skin.isNull()) {
            multiplyFiber(f, shape, _scale, seed, 0.6);
        } else {
            QBrush grain(skin);
            const qreal k = cm(9) / skin.width();
            grain.setTransform(QTransform::fromScale(k, k));
            f.setCompositionMode(QPainter::CompositionMode_SoftLight);
            f.setOpacity(0.4);
            f.fillRect(r, grain);
            f.setOpacity(1);
            f.setCompositionMode(QPainter::CompositionMode_SourceOver);
        }
        drawVinylGrain(f, shape, _scale, 0.85);
        // Un brillo satinado, en diagonal.
        QLinearGradient sheen(r.topLeft(), r.topLeft() + QPointF(8, 9));
        sheen.setColorAt(0.18, QColor(255, 255, 255, 0));
        sheen.setColorAt(0.32, QColor(255, 255, 255, 58));
        sheen.setColorAt(0.46, QColor(255, 255, 255, 0));
        f.fillRect(r, sheen);
        // La bisagra: el canal donde el vinil no lleva cartón y se dobla.
        f.fillRect(QRectF(r.left(), r.top(), 0.10, r.height()), QColor(20, 30, 70, 34));
        for (const qreal x : { 0.13, 0.62 }) {
            f.fillRect(QRectF(r.left() + x, r.top(), 0.035, r.height()), QColor(24, 34, 78, 92));
            f.fillRect(QRectF(r.left() + x + 0.035, r.top(), 0.03, r.height()), QColor(255, 255, 255, 120));
        }
        // El sellado de la bisagra, con la marca de la máquina: rayitas atravesadas.
        for (qreal y = r.top() + 0.05; y < r.bottom(); y += cm(0.16)) {
            f.fillRect(QRectF(r.left() + 0.135, y, 0.05, 0.02), QColor(24, 34, 78, 60));
            f.fillRect(QRectF(r.left() + 0.135, y + 0.02, 0.05, 0.016), QColor(255, 255, 255, 70));
        }
        // El vinil, sellado alrededor del cartón, y la funda transparente de encima.
        f.setBrush(Qt::NoBrush);
        const auto weld = [&](const QRectF& _box, int _alpha) {
            f.setPen(QPen(QColor(24, 34, 78, _alpha), 0.028));
            f.drawRoundedRect(_box, 0.1, 0.1);
            f.setPen(QPen(QColor(255, 255, 255, _alpha), 0.02));
            f.drawRoundedRect(_box.translated(0.026, 0.026), 0.1, 0.1);
        };
        weld(r.adjusted(0.09, 0.09, -0.09, -0.09), 80);
        weld(r.adjusted(0.74, 0.21, -0.21, -0.21), 66);
        f.restore();
        f.setPen(QColor(26, 34, 72, 170));
        write(f, QRectF(1.75, 0.82, 3.2, 0.3), Qt::AlignLeft | Qt::AlignVCenter, printFont(0.21, true), tr("AULA 122 · DIEZ50"));
        write(f, QRectF(1.75, 1.10, 3.2, 0.24), Qt::AlignLeft | Qt::AlignVCenter, printFont(0.15), tr("Archivo de proyectos"));
        photoWear(f, shape, 0.4 + 0.3 * damage, _scale, seed);
        wearVinyl(f, shape, vinyl, damage, seed ^ 0x3a7u);
        if (damage > 0) {
            ruinVinyl(f, vinyl, damage, _scale, seed ^ 0x51u);
        }
        f.end();
    }
    painter.drawImage(kArea.translated(0.03, 0.07), PaperShadow::of(front.image, _scale, 0.12, QColor(20, 14, 6), 0.6));
    painter.drawImage(kArea, front.image);

    // El sello, azul tinta para que se lea sobre el vinil; la tarjeta y la foto, como en la carpeta.
    const qreal shift = 1.42;
    drawStamp(painter, _contents.title, { kFront.center().x() + 0.12 + shift, 5.9 }, QColor(28, 36, 88, 226), false, _scale, seed);
    // Los remiendos, con cinta de ducto: en la bisagra abrazan el lomo.
    QVector<Rip> rips = binderRips(damage, seed ^ 0x51u);
    if (damage >= 1) {
        rips.append(binderBreak());
    }
    QPainterPath body;
    body.addRoundedRect(kSpine, 0.13, 0.13);
    mend(painter, rips, body.united(shape), true, _scale, seed);
    painter.save();
    painter.translate(shift, -0.18);
    drawCard(painter, _contents, plain ? palette.at(2 + seed % 6).first : QColor(247, 240, 222), _scale, seed);
    painter.restore();
    painter.save();
    painter.translate(shift, 0.02);
    drawPoster(painter, _contents, _scale);
    painter.restore();

    if (damage > 0.7) {
        redMarker(painter, { kFront.center().x() + 0.1 + shift, 5.9 }, seed);
    }
    painter.end();
    groundShadow(&all.image, _scale, 1.0 + 0.6 * damage);
    return all.image;
}

// ---------------------------------------------------------------------------------------------------
// El libro antiguo (el autor, 21-dic, con dos fotos de modelo): un cuaderno viejo de pasta oscura, cuarteada
// y comida por las orillas, con su etiqueta pegada, y un libro cosido a mano con el lomo descubierto, donde
// los cordeles rodean los cuadernillos y entran en la tapa. Aquí van juntos.

QPainterPath bookShape()
{
    QPainterPath path;
    path.addRoundedRect(kBook, 0.10, 0.10);
    return path;
}

QPainterPath bookBlock()
{
    QPainterPath path;
    path.addRoundedRect(kBookSpine, 0.08, 0.08);
    return path;
}

/** Un cordel de cáñamo torcido, por _line, de _wide de grueso. */
void cord(QPainter& _painter, const QPolygonF& _line, qreal _wide, const QColor& _color, qreal _twist)
{
    QPainterPath path;
    path.addPolygon(_line);
    _painter.save();
    _painter.setBrush(Qt::NoBrush);
    for (int i = 3; i >= 1; --i) {
        _painter.setPen(QPen(QColor(16, 8, 2, 46), _wide + 0.03 * i, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        _painter.drawPath(path.translated(0.012, 0.03));
    }
    _painter.setPen(QPen(_color.darker(165), _wide, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    _painter.drawPath(path);
    _painter.setPen(QPen(_color, _wide * 0.78, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    _painter.drawPath(path.translated(-_wide * 0.03, -_wide * 0.05));
    // Las vueltas del torcido, inclinadas: surco oscuro y lomo claro.
    qreal walked = 0, next = 0;
    for (int i = 0; i + 1 < _line.size(); ++i) {
        const QPointF d = _line.at(i + 1) - _line.at(i);
        const qreal length = std::hypot(d.x(), d.y());
        if (length < 1e-6) {
            continue;
        }
        const QPointF u = d / length, n(-u.y(), u.x());
        for (; next < walked + length; next += _twist) {
            const QPointF at = _line.at(i) + u * (next - walked);
            const QPointF lean = n * _wide * 0.40 + u * _twist * 0.55;
            _painter.setPen(QPen(_color.darker(190), _twist * 0.26, Qt::SolidLine, Qt::RoundCap));
            _painter.drawLine(at - lean, at + lean);
            _painter.setPen(QPen(_color.lighter(122), _twist * 0.20, Qt::SolidLine, Qt::RoundCap));
            _painter.drawLine(at - lean + u * _twist * 0.42, at + lean + u * _twist * 0.42);
        }
        walked += length;
    }
    _painter.restore();
}

/** Hojas viejas: tostadas en la orilla, de cantos comidos. */
void oldPages(QPainter& _painter, qreal _scale, uint _seed)
{
    for (int i = 0; i < 24; ++i) {
        QRandomGenerator random(_seed + 57 * uint(i));
        const QRectF r(kBook.left() + 0.05, kBook.top() + 0.10 - 0.012 * i + (random.generateDouble() - 0.5) * 0.12,
                       cm(23.9) - 0.006 * i + random.generateDouble() * 0.17, cm(29.6) + (random.generateDouble() - 0.3) * 0.18);
        QPolygonF edge;
        const QPointF corners[] = { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft() };
        const qreal bite = 0.12 + 0.5 * random.generateDouble(); // una esquina roída
        edge << wander(corners[0], corners[1] - QPointF(bite, 0), 0.035, random)
             << wander(corners[1] + QPointF(-bite, 0), corners[1] + QPointF(0, bite * 0.8), 0.25, random)
             << wander(corners[1] + QPointF(0, bite * 0.8), corners[2] - QPointF(0, bite), 0.03, random)
             << wander(corners[2] - QPointF(0, bite), corners[2] - QPointF(bite * 1.1, 0), 0.25, random)
             << wander(corners[2] - QPointF(bite * 1.1, 0), corners[3], 0.035, random);
        QPainterPath sheet;
        sheet.addPolygon(edge);
        sheet.closeSubpath();
        const QColor tone = QColor::fromHslF(0.098 + 0.012 * random.generateDouble(), 0.36 + 0.12 * random.generateDouble(),
                                             0.68 + 0.13 * random.generateDouble());
        _painter.setPen(Qt::NoPen);
        _painter.fillPath(sheet.translated(0.022, 0.035), QColor(44, 24, 6, 74));
        _painter.fillPath(sheet, tone);
        _painter.setBrush(Qt::NoBrush);
        _painter.save();
        _painter.setClipPath(sheet, Qt::IntersectClip);
        for (const auto& [wide, alpha] : { std::pair(0.7, 26), std::pair(0.34, 34), std::pair(0.12, 60) }) { // tostada
            _painter.setPen(QPen(QColor(112, 66, 22, alpha), wide));
            _painter.drawPath(coarse(sheet, wide));
        }
        if (i == 23) {
            multiplyFiber(_painter, sheet, _scale, _seed, 1.0);
            for (int k = 0; k < 46; ++k) { // hongos
                const QPointF at(r.left() + random.generateDouble() * r.width(), r.top() + random.generateDouble() * r.height());
                blot(_painter, at, 0.05 + 0.3 * std::pow(random.generateDouble(), 3), QColor(122, 70, 24), 90);
            }
        }
        _painter.restore();
        _painter.setPen(QPen(QColor(74, 44, 16, 120), 0.012));
        _painter.drawPath(sheet);
    }
}

/** El lomo sin forro: los cuadernillos doblados, de canto, y restos de cola. */
void sewnSpine(QPainter& _painter, uint _seed)
{
    const QRectF s = kBookSpine;
    QRandomGenerator random(_seed);
    _painter.save();
    _painter.fillPath(bookBlock(), QColor(58, 36, 16));
    constexpr int kFolds = 6;
    const qreal wide = s.width() / kFolds;
    for (int i = 0; i < kFolds; ++i) {
        const qreal top = s.top() + 0.02 + 0.12 * random.generateDouble(), bottom = s.bottom() - 0.02 - 0.12 * random.generateDouble();
        const QPointF a(s.left() + wide * (i + 0.5), top), b(a.x() + (random.generateDouble() - 0.5) * 0.03, bottom);
        const QPolygonF line = wander(a, b, 0.006, random);
        QPainterPath fold;
        fold.addPolygon(line);
        const QColor tone = QColor::fromHslF(0.095, 0.34, 0.52 + 0.14 * random.generateDouble());
        _painter.setBrush(Qt::NoBrush);
        for (const auto& [w, c] : { std::pair(0.92, tone.darker(170)), std::pair(0.74, tone.darker(118)), std::pair(0.42, tone), std::pair(0.14, tone.lighter(124)) }) {
            _painter.setPen(QPen(c, wide * w, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
            _painter.drawPath(fold);
        }
    }
    _painter.setClipPath(bookBlock(), Qt::IntersectClip);
    for (int i = 0; i < 70; ++i) { // cola seca y mugre
        const QPointF at(s.left() + random.generateDouble() * s.width(), s.top() + random.generateDouble() * s.height());
        blot(_painter, at, 0.05 + 0.2 * random.generateDouble(), random.bounded(3) ? QColor(48, 26, 8) : QColor(214, 184, 130), 80);
    }
    QLinearGradient turn(s.topLeft(), s.topRight());
    turn.setColorAt(0.0, QColor(20, 10, 2, 150));
    turn.setColorAt(0.4, QColor(20, 10, 2, 0));
    turn.setColorAt(1.0, QColor(20, 10, 2, 90));
    _painter.fillRect(s, turn);
    _painter.restore();
}

/** Cuero viejo: teñido disparejo, con grano, cuarteado hasta el cartón y raspado. */
void oldLeather(QPainter& _painter, const QColor& _leather, const QColor& _core, qreal _scale, uint _seed)
{
    const QRectF r = kBook;
    const QPainterPath shape = bookShape();
    QRandomGenerator random(_seed);
    QLinearGradient light(r.topLeft(), r.bottomRight());
    light.setColorAt(0.0, _leather.lighter(128));
    light.setColorAt(0.45, _leather);
    light.setColorAt(1.0, _leather.darker(128));
    _painter.fillPath(shape, light);
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    for (int i = 0; i < 90; ++i) { // el tinte, disparejo
        const QPointF at(r.left() + random.generateDouble() * r.width(), r.top() + random.generateDouble() * r.height());
        blot(_painter, at, 0.4 + 1.3 * random.generateDouble(), random.bounded(2) ? _leather.lighter(175) : _leather.darker(190), 40 + random.bounded(40));
    }
    _painter.restore();
    // La pasta de un libro de 1853, con sus raspones; sin la foto, el grano y los raspones de código.
    const bool real = layWhole(_painter, r, "libro-tapa", _scale, 0, 0.9, QPainter::CompositionMode_HardLight);
    if (!real) {
        drawVinylGrain(_painter, shape, _scale, 1.0);
        photoWear(_painter, shape, 0.85, _scale, _seed);
    }
    multiplyFiber(_painter, shape, _scale, _seed, real ? 0.4 : 0.8);
    _painter.save();
    _painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    // La tira de tela del lomo, más negra y opaca, y el canal donde dobla la tapa.
    _painter.fillRect(QRectF(r.left(), r.top(), 0.92, r.height()), QColor(14, 9, 8, 96));
    for (const auto& [x, w, c] : { std::tuple(0.92, 0.03, QColor(0, 0, 0, 130)), std::tuple(0.95, 0.02, QColor(255, 226, 180, 50)),
                                   std::tuple(0.30, 0.09, QColor(0, 0, 0, 90)), std::tuple(0.39, 0.03, QColor(255, 226, 180, 40)) }) {
        _painter.fillRect(QRectF(r.left() + x, r.top(), w, r.height()), c);
    }
    // Grietas: una larga de arriba abajo, donde siempre se dobló, y otras que se ramifican.
    const auto crack = [&](const QPointF& _a, const QPointF& _b, qreal _wide, int _alpha) {
        const QPolygonF line = wander(_a, _b, 0.24, random);
        const qreal phase = random.generateDouble() * 6;
        for (int i = 0; i + 1 < line.size(); ++i) {
            const qreal w = _wide * (0.25 + 0.75 * std::pow(0.5 + 0.5 * std::sin(i * 0.23 + phase), 2.0));
            _painter.setPen(QPen(QColor(10, 4, 0, 130), w + 0.022, Qt::SolidLine, Qt::RoundCap));
            _painter.drawLine(line.at(i) + QPointF(0.012, 0.016), line.at(i + 1) + QPointF(0.012, 0.016));
            QColor c = _core;
            c.setAlpha(_alpha);
            _painter.setPen(QPen(c, w, Qt::SolidLine, Qt::RoundCap));
            _painter.drawLine(line.at(i), line.at(i + 1));
        }
        return line;
    };
    crack({ r.left() + 2.05, r.top() }, { r.left() + 2.3, r.bottom() }, 0.034, 170);
    const std::pair<QPointF, QPointF> cracks[] = { { { 9.8, 4.7 }, { 8.1, 8.2 } },   { { 9.75, 6.6 }, { 7.9, 11.6 } },
                                                  { { 4.4, 0.5 }, { 5.0, 3.2 } },   { { 5.6, 11.7 }, { 5.3, 9.6 } },
                                                  { { 1.7, 7.0 }, { 3.6, 6.7 } },   { { 3.4, 11.7 }, { 4.2, 10.7 } } };
    for (const auto& [a, b] : cracks) {
        const QPolygonF line = crack(a, b, 0.045, 200);
        for (int k = 0; k < 4; ++k) {
            const QPointF from = line.at(int(line.size() * (0.2 + 0.18 * k)));
            const qreal turn = std::atan2(b.y() - a.y(), b.x() - a.x()) + (random.bounded(2) ? 0.7 : -0.7);
            crack(from, from + QPointF(std::cos(turn), std::sin(turn)) * (0.25 + 0.6 * random.generateDouble()), 0.02, 150);
        }
    }
    // Raspones y piquetes por donde asoma el cartón; más en las orillas.
    for (int i = 0; i < (real ? 200 : 620); ++i) {
        const bool rim = random.bounded(3) != 0;
        QPointF at(r.left() + random.generateDouble() * r.width(), r.top() + random.generateDouble() * r.height());
        const qreal in = 0.16 * std::pow(random.generateDouble(), 2.0);
        if (rim) {
            const int side = random.bounded(4);
            at = side == 0 ? QPointF(at.x(), r.top() + in) : side == 1 ? QPointF(at.x(), r.bottom() - in)
                : side == 2 ? QPointF(r.right() - in, at.y())           : QPointF(r.right() - in * 0.7, at.y());
        }
        QColor c = _core.lighter(104);
        c.setAlpha(60 + random.bounded(140));
        const qreal turn = random.generateDouble() * M_PI;
        _painter.setPen(QPen(c, 0.010 + 0.034 * std::pow(random.generateDouble(), 3), Qt::SolidLine, Qt::RoundCap));
        _painter.drawLine(at, at + QPointF(std::cos(turn), std::sin(turn)) * (rim ? 0.07 : 0.05) * random.generateDouble());
    }
    _painter.restore();
}

/** La etiqueta pegada, con filete doble, y el nombre a pluma: 19 × 4,8 cm. */
void bookLabel(QPainter& _painter, const QString& _title, const QPointF& _center, qreal _scale, uint _seed)
{
    const QRectF box(-3.55, -0.9, 7.1, 1.8);
    QRandomGenerator random(_seed);
    QPainterPath shape;
    shape.addRoundedRect(box, 0.2, 0.2);
    Layer layer(_scale);
    QPainter& p = layer.painter;
    p.translate(_center);
    p.rotate(-0.8);
    p.fillPath(shape, QColor(206, 180, 134));
    p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
    for (int i = 0; i < 60; ++i) {
        const QPointF at(box.left() + random.generateDouble() * box.width(), box.top() + random.generateDouble() * box.height());
        blot(p, at, 0.1 + 0.7 * random.generateDouble(), random.bounded(3) ? QColor(120, 78, 34) : QColor(236, 216, 176), 46);
    }
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    multiplyFiber(p, shape, _scale, _seed + 9, 1.0);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(92, 38, 18, 210), 0.07));
    p.drawRoundedRect(box.adjusted(0.12, 0.12, -0.12, -0.12), 0.13, 0.13);
    p.setPen(QPen(QColor(92, 38, 18, 190), 0.018));
    p.drawRoundedRect(box.adjusted(0.21, 0.21, -0.21, -0.21), 0.09, 0.09);
    p.setPen(QPen(QColor(70, 40, 16, 150), 0.02));
    p.drawPath(shape);
    // El nombre, a pluma, en uno o dos renglones: los que lo dejen más grande.
    QFont face(QStringLiteral("Snell Roundhand"));
    face.setBold(true);
    face.setPixelSize(100);
    const QFontMetricsF metrics(face);
    const QStringList words = _title.split(' ', Qt::SkipEmptyParts);
    const qreal line = metrics.ascent() * 0.98;
    qreal best = 0;
    QStringList rows;
    for (int count = 1; count <= std::min<int>(2, int(words.size())); ++count) {
        const QStringList made = balanced(words, count, metrics);
        qreal widest = 1;
        for (const auto& row : made) {
            widest = std::max(widest, metrics.horizontalAdvance(row));
        }
        const qreal scale = std::min(6.3 / widest, 1.34 / (line * made.size() + metrics.descent() * 0.4));
        if (scale > best * 1.05) {
            best = scale;
            rows = made;
        }
    }
    QPainterPath letters;
    letters.setFillRule(Qt::WindingFill);
    for (int i = 0; i < rows.size(); ++i) {
        letters.addText(-metrics.horizontalAdvance(rows.at(i)) / 2, metrics.capHeight() + i * line, face, rows.at(i));
    }
    const qreal high = metrics.capHeight() + (rows.size() - 1) * line;
    QTransform put;
    put.scale(best, best);
    put.translate(0, -high / 2);
    Layer ink(_scale);
    ink.painter.translate(_center);
    ink.painter.rotate(-0.8);
    const QPainterPath written = put.map(letters);
    ink.painter.fillPath(written, QColor(40, 20, 12, 238));
    ink.painter.strokePath(written, QPen(QColor(40, 20, 12, 238), 0.016)); // más cuerpo, para leerse de lejos
    ink.painter.end();
    InkWear::apply(&ink.image, QRectF(ink.image.rect()), _scale / kUnit, InkWear::Kind::Pen, _seed * 5 + 1);
    p.end();
    QPainter join(&layer.image);
    join.drawImage(0, 0, ink.image);
    join.end();
    _painter.drawImage(kArea.translated(0.012, 0.022), PaperShadow::of(layer.image, _scale, 0.04, QColor(10, 4, 0), 0.7));
    _painter.drawImage(kArea, layer.image);
}

QImage paintBook(const ProjectContents& _contents, const QColor& _color, qreal _pixelsPerCm)
{
    const qreal _scale = _pixelsPerCm * kUnit;
    const uint seed = uint(qHash(_contents.path));
    const QRectF r = kBook;
    // Pasta café casi negra; si el autor le puso color, ese, igual de oscuro.
    const QColor leather = _color == kBookLeather ? kBookLeather
                                                  : QColor::fromHslF(std::max(0.f, _color.hslHueF()),
                                                                std::min(0.42, _color.hslSaturationF() * 0.6), 0.20);
    const QColor board(196, 166, 120);
    const QColor hemp(206, 174, 118);
    Layer all(_scale);
    QPainter& painter = all.painter;

    // La tapa de atrás, vencida.
    painter.save();
    painter.translate(r.bottomLeft());
    painter.rotate(1.1);
    painter.translate(-r.bottomLeft());
    painter.fillPath(bookShape(), leather.darker(130));
    painter.setPen(QPen(board.darker(130), 0.03));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(bookShape());
    painter.restore();
    oldPages(painter, _scale, seed + 3);
    sewnSpine(painter, seed + 5);

    Layer front(_scale);
    oldLeather(front.painter, leather, board, _scale, seed ^ 0x51u);
    {
        // Las esquinas y la orilla de arriba, comidas: se ven las hojas.
        const QPointF a = r.topLeft(), b = r.topRight(), c = r.bottomRight(), d = r.bottomLeft();
        const QVector<QPolygonF> chunks {
            { b + QPointF(-1.5, -0.3), b + QPointF(-1.15, 0.22), b + QPointF(-0.5, 0.62), b + QPointF(-0.12, 1.25), b + QPointF(0.3, 1.4), b + QPointF(0.3, -0.3) },
            { c + QPointF(0.3, -1.75), c + QPointF(-0.1, -1.6), c + QPointF(-0.75, -0.95), c + QPointF(-1.45, -0.32), c + QPointF(-1.75, 0.3), c + QPointF(0.3, 0.3) },
            { d + QPointF(-0.3, -1.25), d + QPointF(0.12, -1.1), d + QPointF(0.5, -0.55), d + QPointF(0.95, -0.25), d + QPointF(1.05, 0.3), d + QPointF(-0.3, 0.3) },
            { a + QPointF(0.5, -0.3), a + QPointF(0.75, 0.14), a + QPointF(2.0, 0.2), a + QPointF(3.4, 0.1), a + QPointF(4.4, 0.17), a + QPointF(4.9, -0.3) },
        };
        tearCardboard(front.painter, {}, chunks, board, _scale, seed ^ 0x99u, r);
        front.painter.end();
    }
    painter.drawImage(kArea.translated(0.03, 0.07), PaperShadow::of(front.image, _scale, 0.12, QColor(20, 10, 2), 0.75));
    painter.drawImage(kArea, front.image);

    // Los cordeles: rodean el lomo y entran en la tapa por su ranura.
    QRandomGenerator random(seed + 21);
    for (const qreal t : { 0.13, 0.37, 0.62, 0.86 }) {
        const qreal y = r.top() + r.height() * t;
        const QPointF slot(r.left() + 0.98 + 0.12 * random.generateDouble(), y + 0.05);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(8, 3, 0, 210));
        painter.drawEllipse(slot + QPointF(0.05, 0.01), 0.13, 0.17);
        for (const qreal off : { -0.085, 0.085 }) {
            cord(painter, smooth({ { kBookSpine.left() - 0.02, y + off }, { kBookSpine.right() * 0.55, y + off - 0.02 },
                                   { r.left() + 0.3, y + off + 0.01 }, { slot.x(), slot.y() + off * 0.7 } }), 0.15, hemp, 0.085);
        }
        blot(painter, slot + QPointF(0.05, 0.01), 0.16, QColor(8, 3, 0), 220); // la punta se pierde en la ranura
        // Las vueltas que lo amarran a los cuadernillos.
        for (int k = 0; k < 6; ++k) {
            const qreal x = kBookSpine.left() + 0.05 + k * 0.105;
            cord(painter, { { x, y - 0.2 }, { x + 0.05, y + 0.2 } }, 0.05, hemp.darker(108), 0.05);
        }
    }
    // Cabos sueltos: cáñamo deshilachado y el hilo rojo de la costura.
    cord(painter, smooth({ { 0.12, 4.75 }, { -0.35, 4.6 }, { -0.62, 5.3 }, { -0.48, 6.2 }, { -0.2, 6.9 } }), 0.085, hemp.darker(112), 0.06);
    painter.setBrush(Qt::NoBrush);
    const QPolygonF threads[] = { smooth({ { 0.2, 9.2 }, { -0.25, 8.7 }, { -0.62, 7.9 }, { -0.5, 7.7 }, { -0.3, 8.5 }, { 0.05, 9.35 } }),
                                  smooth({ { 0.35, 10.6 }, { -0.1, 10.5 }, { -0.5, 10.9 }, { -0.3, 11.45 }, { 0.2, 11.4 }, { 0.42, 10.9 } }) };
    for (const auto& thread : threads) {
        QPainterPath path;
        path.addPolygon(thread);
        painter.setPen(QPen(QColor(20, 6, 2, 90), 0.045, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path.translated(0.02, 0.035));
        painter.setPen(QPen(QColor(122, 26, 20), 0.03, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
    }

    const qreal shift = 0.93;
    bookLabel(painter, _contents.title, { kFront.center().x() + 0.12 + shift, 5.95 }, _scale, seed);
    painter.save();
    painter.translate(shift, -0.10);
    drawCard(painter, _contents, QColor(226, 204, 160), _scale, seed);
    painter.restore();
    painter.save();
    painter.translate(shift - 0.12, 0.22);
    drawPoster(painter, _contents, _scale, true);
    painter.restore();
    painter.end();
    groundShadow(&all.image, _scale, 1.6);
    return all.image;
}

} // namespace

QVector<QPair<QColor, QString>> colors()
{
    return { { QColor(230, 202, 146), tr("Manila") },    { QColor(238, 228, 204), tr("Crema") },
             { QColor(242, 162, 172), tr("Rosa") },      { QColor(198, 180, 232), tr("Lila") },
             { QColor(180, 226, 162), tr("Menta") },     { QColor(162, 212, 236), tr("Cielo") },
             { QColor(246, 192, 142), tr("Durazno") },   { QColor(238, 180, 206), tr("Rosa claro") },
             { QColor(250, 226, 140), tr("Amarillo") },  { kBinderBlue, tr("Azul") },
             { QColor(214, 214, 206), tr("Gris") } };
}

QColor defaultColor(const QString& _path, Body _body)
{
    if (_body != Body::Folder) {
        return _body == Body::Binder ? kBinderBlue : kBookLeather;
    }
    return colors().at(qHash(_path) % 3 == 0 ? 1 : 0).first;
}

QRectF lookRect()
{
    return QRectF(kArea.topLeft() * kUnit, kArea.size() * kUnit);
}

Body bodyOf(int _level)
{
    return _level >= kBookLevel ? Body::Book : _level >= kBinderLevel ? Body::Binder : Body::Folder;
}

Body bodyOf(const ProjectContents& _contents)
{
    return bodyOf(_contents.exists ? _contents.level() : 0);
}

QSizeF size(Body _body)
{
    switch (_body) {
    case Body::Binder: // desde el lomo hasta las pestañas de los separadores
        return QSizeF(kCover.right() + 0.4, kCover.bottom()) * kUnit;
    case Body::Book:
        return QSizeF(kBook.right() + 0.15, kBook.bottom()) * kUnit;
    case Body::Folder:
        break;
    }
    return QSizeF(kWidthCm, kHeightCm);
}

QPainterPath outline(Body _body)
{
    static const QTransform real = QTransform::fromScale(kUnit, kUnit);
    static const QPainterPath folder = real.map(backShape().united(frontShape()));
    static const QPainterPath binder = [] {
        QPainterPath spine;
        spine.addRoundedRect(kSpine, 0.13, 0.13);
        return real.map(coverShape().united(spine));
    }();
    static const QPainterPath book = real.map(bookShape().united(bookBlock()));
    return _body == Body::Book ? book : _body == Body::Binder ? binder : folder;
}

QRectF menuRect(Body _body)
{
    const QRectF& cover = _body == Body::Book ? kBook : _body == Body::Binder ? kCover : kFront;
    return QRectF((cover.right() - 1.15) * kUnit, 7.35 * kUnit, 0.8 * kUnit, 0.45 * kUnit);
}

QImage paint(const ProjectContents& _contents, const QColor& _color, qreal _pixelsPerCm)
{
    switch (bodyOf(_contents)) {
    case Body::Book:
        return paintBook(_contents, _color, _pixelsPerCm);
    case Body::Binder:
        return paintBinder(_contents, _color, _pixelsPerCm);
    case Body::Folder:
        break;
    }
    const qreal _scale = _pixelsPerCm * kUnit; // píxeles por unidad del dibujo
    const uint seed = uint(qHash(_contents.path));
    // Del nivel 0 (vacía) al 5 (deshecha); en el 6 el proyecto se muda a un binder.
    const int level = _contents.exists ? _contents.level() : 0;
    const qreal full = std::array { 0.0, 0.28, 0.45, 0.66, 0.95, 1.0 }[level];
    // Cada nivel trae su marca, para que se note de lejos (el autor: «no noto cambio en los primeros
    // tres»): 1, hojas asomadas y orillas gastadas; 2, la esquina doblada; 3, el café y papeles
    // marcados; 4, el pasador, la cinta y los primeros desgarres; 5, deshecha.
    const qreal corner = std::array { 0.0, 0.0, 0.35, 0.6, 0.9, 1.0 }[level];
    const qreal spread = std::array { 0.0, 0.6, 0.8, 0.95, 1.25, 2.0 }[level];
    const qreal damage = std::array { 0.0, 0.0, 0.0, 0.0, 0.4, 1.0 }[level];
    const int sheets = std::array { 0, 5, 9, 14, 26, 54 }[level];
    const qreal wear = std::pow(full, 1.1) * (1 + 0.5 * damage);
    Layer all(_scale);
    QPainter& painter = all.painter;

    // La tapa de atrás, abierta un poco más mientras más lleva dentro.
    painter.save();
    painter.translate(kBack.bottomLeft());
    painter.rotate(0.9 * full + 1.3 * damage);
    painter.translate(-kBack.bottomLeft());
    cardboard(painter, backShape(), _color.darker(106), _scale, seed + 5);
    painter.setPen(QPen(QColor(70, 48, 22, 70), 0.016));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(backShape());
    // La etiqueta de la pestaña, con el número.
    const QRectF label(0.56, 0.15, 2.85, 0.41);
    painter.fillRect(label.translated(0.01, 0.02), QColor(60, 40, 15, 40));
    painter.fillRect(label, QColor(250, 247, 238));
    painter.fillRect(QRectF(label.topLeft(), QSizeF(label.width(), 0.07)), QColor(168, 52, 44));
    painter.setPen(kPrint);
    write(painter, label.adjusted(0, 0.07, 0, 0), Qt::AlignCenter, printFont(0.23, true), _contents.number);
    painter.restore();

    drawSheets(painter, _contents, sheets, spread, damage, seed);
    // Banderitas adhesivas de 1,2 cm en las hojas: una en el 2, tres desde el 3.
    const QColor flags[] = { QColor(240, 92, 120), QColor(250, 196, 60), QColor(92, 178, 220) };
    for (int i = 0; i < (level >= 3 ? 3 : level == 2 ? 1 : 0); ++i) {
        const QRectF flag(kFront.right() - 0.4, 1.7 + i * 0.75, 0.85 + 0.07 * i + 0.2 * damage, cm(1.2));
        painter.fillRect(flag.translated(0.02, 0.04), QColor(40, 26, 10, 60));
        painter.fillRect(flag, flags[(i + seed % 3) % 3]);
    }


    const QVector<Rip> rips = folderRips(wear, damage, seed);
    // La tapa de adelante, en su capa: así una rasgadura deja ver las hojas.
    Layer front(_scale);
    {
        QPainter& f = front.painter;
        cardboard(f, frontShape(), _color, _scale, seed + 17);
        f.save();
        f.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        // Los dobleces del lomo, marcados de fábrica.
        for (const qreal x : { 0.36, 0.56 }) {
            f.fillRect(QRectF(kFront.left() + x, kFront.top(), 0.022, kFront.height()), QColor(80, 54, 22, 58));
            f.fillRect(QRectF(kFront.left() + x + 0.022, kFront.top(), 0.022, kFront.height()), QColor(255, 252, 240, 90));
        }
        // Llena, la tapa se comba: luz al centro, sombra hacia las orillas.
        if (full > 0.05) {
            QRadialGradient bulge(QPointF(4.2, 5.2), 6.6);
            bulge.setColorAt(0.0, QColor(255, 255, 255, int(46 * full)));
            bulge.setColorAt(0.55, QColor(255, 255, 255, 0));
            bulge.setColorAt(1.0, QColor(60, 38, 10, int(62 * full)));
            f.fillRect(kFront, bulge);
        }
        f.restore();
        // Impreso de fábrica, arriba a la izquierda, chiquito.
        f.setPen(QColor(70, 48, 24, 170));
        write(f, QRectF(1.05, 1.02, 3.2, 0.3), Qt::AlignLeft | Qt::AlignVCenter, printFont(0.21, true), tr("AULA 122 · DIEZ50"));
        write(f, QRectF(1.05, 1.30, 3.2, 0.24), Qt::AlignLeft | Qt::AlignVCenter, printFont(0.15), tr("Archivo de proyectos"));
        if (const qreal coffee = level >= 3 ? 1.15 : 0; coffee > 0) {
            f.save();
            f.setCompositionMode(QPainter::CompositionMode_SourceAtop);
            coffeeRing(f, QPointF(2.45, 3.45), cm(4.0), coffee, seed ^ 0xcafeu, _scale);
            f.restore();
        }
        photoWear(f, frontShape(), wear, _scale, seed, true);
        wearFront(f, frontShape(), coreOf(_color), wear, seed ^ 0x3a7u);
        if (damage > 0.5) {
            f.save();
            f.setCompositionMode(QPainter::CompositionMode_SourceAtop);
            coffeeRing(f, QPointF(7.2, 8.7), cm(4.0), 1.1, seed ^ 0xbeefu, _scale);
            f.restore();
        }
        if (damage > 0) {
            ruinCardboard(f, coreOf(_color), damage, _scale, seed ^ 0x51u);
        }
        QVector<QPolygonF> chunks;
        if (damage >= 1) { // dos esquinas que ya no están
            const QPointF a = kFront.topLeft(), c = kFront.bottomRight();
            chunks << QPolygonF { a + QPointF(-0.3, -0.3), a + QPointF(1.65, -0.3), a + QPointF(1.3, 0.3), a + QPointF(0.75, 0.55), a + QPointF(0.4, 1.15), a + QPointF(-0.3, 1.5) }
                   << QPolygonF { c + QPointF(0.3, -1.9), c + QPointF(-0.3, -1.65), c + QPointF(-0.75, -1.0), c + QPointF(-1.25, -0.7), c + QPointF(-1.6, 0.3), c + QPointF(0.3, 0.3) };
        }
        tearCardboard(f, rips, chunks, coreOf(_color), _scale, seed ^ 0x99u);
        if (damage < 1) { // al final esa esquina ya no está
            dogEar(f, _color, corner);
        }
        f.setPen(QPen(QColor(70, 48, 22, 74), 0.016));
        f.setBrush(Qt::NoBrush);
        f.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        f.drawPath(frontShape());
        f.end();
    }
    // Su sombra sobre las hojas: la silueta de lo que quedó (con su rasgadura), difuminada.
    painter.drawImage(kArea.translated(0.02, 0.05),
                      PaperShadow::of(front.image, _scale, 0.09, QColor(50, 32, 10), 0.55));
    painter.drawImage(kArea, front.image);

    // El sello: rojo; sobre los cartones rosas o naranjas, azul, para que se lea.
    const int hue = _color.hslHue();
    const bool warm = _color.hslSaturation() > 120 && (hue < 35 || hue > 300);
    drawStamp(painter, _contents.title, { kFront.center().x() + 0.12, 6.08 },
              warm ? QColor(34, 44, 92, 232) : QColor(150, 32, 28, 228), false, _scale, seed);

    // Los remiendos van en la tapa: debajo de la tarjeta y de la foto.
    mend(painter, rips, frontShape(), false, _scale, seed);

    // La tarjeta: pastel sobre los cartones neutros; crema sobre una carpeta de color.
    const auto palette = colors();
    const bool neutral = _color == palette.at(0).first || _color == palette.at(1).first || _color == palette.last().first;
    drawCard(painter, _contents, neutral ? palette.at(2 + seed % 6).first : QColor(247, 240, 222), _scale, seed);
    drawPoster(painter, _contents, _scale);

    if (damage > 0.7) {
        redMarker(painter, { kFront.center().x() + 0.1, 6.08 }, seed);
    }
    if (level >= 4) {
        binderClip(painter, QPointF(3.85, -0.12), 1.5);
    }
    painter.end();

    groundShadow(&all.image, _scale, full);
    return all.image;
}

} // namespace FolderArt
