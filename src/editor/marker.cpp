#include "editor/marker.h"

#include "theme/widgets.h"

#include <QAction>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>

namespace {

constexpr auto kColorKey = "marcatextos/color";

/**
 * Un marcatextos (el autor, 22-dic: el de antes parecía un lápiz): cuerpo ancho y corto con su tapa atrás, hombro y punta
 * cortada en diagonal. Dibujado derecho, con la punta abajo en (0, 0), y luego inclinado.
 */
struct Shape {
    QPainterPath body, tip;
};
Shape shape()
{
    Shape all;
    QPainterPath barrel;
    barrel.addRoundedRect(QRectF(-4.3, -18.2, 8.6, 11.6), 1.7, 1.7);
    QPainterPath shoulder;
    shoulder.moveTo(-4.3, -8.4);
    shoulder.lineTo(4.3, -8.4);
    shoulder.lineTo(4.3, -6.6);
    shoulder.lineTo(2.5, -4.6);
    shoulder.lineTo(-2.5, -4.6);
    shoulder.lineTo(-4.3, -6.6);
    shoulder.closeSubpath();
    all.body = barrel.united(shoulder);
    all.tip.moveTo(-2.5, -3.5);
    all.tip.lineTo(2.5, -3.5);
    all.tip.lineTo(2.5, -2.0);
    all.tip.lineTo(-2.5, 0.6);
    all.tip.closeSubpath();
    return all;
}

QTransform leaning(const QPointF& _tip)
{
    return QTransform().translate(_tip.x(), _tip.y()).rotate(38);
}

} // namespace

Marker* Marker::instance()
{
    static auto one = new Marker;
    return one;
}

Marker::Marker()
    : QObject(qApp)
    , m_color(QSettings().value(kColorKey, inks().first().color).toString())
{
    if (!QColor(m_color).isValid()) {
        m_color = inks().first().color;
    }
}

const QVector<Marker::Ink>& Marker::inks()
{
    static const QVector<Ink> all = {
        { QCoreApplication::translate("Marker", "Amarillo"), "#fff04d" }, { QCoreApplication::translate("Marker", "Verde"), "#a4f587" },
        { QCoreApplication::translate("Marker", "Azul"), "#93dcff" },     { QCoreApplication::translate("Marker", "Rosa"), "#ffa6d2" },
        { QCoreApplication::translate("Marker", "Naranja"), "#ffc36b" },  { QCoreApplication::translate("Marker", "Morado"), "#d4b8ff" },
    };
    return all;
}

int Marker::inkNumber(const QString& _color)
{
    for (int i = 0; i < inks().size(); ++i) {
        if (inks().at(i).color.compare(_color, Qt::CaseInsensitive) == 0) {
            return i + 1;
        }
    }
    return 1;
}

void Marker::setOn(bool _on)
{
    if (m_on != _on) {
        m_on = _on;
        emit changed();
    }
}

void Marker::setColor(const QString& _color)
{
    if (m_color != _color) {
        m_color = _color;
        QSettings().setValue(kColorKey, _color);
        emit changed();
    }
}

QCursor Marker::cursor() const
{
    const qreal ratio = qGuiApp->devicePixelRatio();
    constexpr int kSide = 28;
    QPixmap look(QSize(kSide, kSide) * ratio);
    look.setDevicePixelRatio(ratio);
    look.fill(Qt::transparent);
    QPainter painter(&look);
    painter.scale(kSide / 24.0, kSide / 24.0);
    // Una orilla clara: se distingue también sobre el corcho y la mesa oscura.
    painter.setRenderHint(QPainter::Antialiasing);
    const QPointF tip(5.6, 20.4);
    painter.setTransform(leaning(tip), true);
    const Shape marker = shape();
    painter.setBrush(Qt::white);
    painter.setPen(QPen(Qt::white, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(marker.body);
    painter.drawPath(marker.tip);
    painter.setPen(QPen(QColor("#2a2a2a"), 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(QColor("#2a2a2a"));
    painter.drawPath(marker.body);
    painter.setBrush(QColor(m_color));
    painter.drawPath(marker.tip);
    painter.fillRect(QRectF(-4.3, -12.4, 8.6, 2.2), QColor(m_color)); // la banda del color, como en los de verdad
    painter.end();
    return QCursor(look, qRound(tip.x() * kSide / 24), qRound(tip.y() * kSide / 24));
}

QIcon Marker::icon(const QColor& _line, bool _on, int _side)
{
    QPixmap look((QSizeF(_side, _side) * Widgets::iconRatio()).toSize());
    look.setDevicePixelRatio(Widgets::iconRatio());
    look.fill(Qt::transparent);
    QPainter painter(&look);
    painter.scale(_side / 24.0, _side / 24.0);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor pale = _line;
    pale.setAlphaF(_line.alphaF() * 0.5);
    const QColor ink = _on ? QColor(instance()->color()) : pale;
    // La raya que deja: es lo que dice «subrayar».
    painter.setPen(QPen(ink, 3.4, Qt::SolidLine, Qt::FlatCap));
    painter.drawLine(QPointF(2.5, 21.3), QPointF(21.5, 21.3));
    painter.setPen(Qt::NoPen);
    painter.setTransform(leaning(QPointF(7.4, 18.2)), true);
    const Shape marker = shape();
    painter.setBrush(_line);
    painter.drawPath(marker.body);
    painter.setBrush(_on ? ink : _line);
    painter.drawPath(marker.tip);
    painter.end();
    return QIcon(look);
}

QIcon Marker::swatch(const QString& _color, int _side)
{
    QPixmap look((QSizeF(_side, _side) * Widgets::iconRatio()).toSize());
    look.setDevicePixelRatio(Widgets::iconRatio());
    look.fill(Qt::transparent);
    QPainter painter(&look);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(0, 0, 0, 60), 1));
    painter.setBrush(QColor(_color));
    painter.drawEllipse(QRectF(1.5, 1.5, _side - 3, _side - 3));
    painter.end();
    return QIcon(look);
}

void Marker::fillInks(QMenu* _menu)
{
    _menu->clear();
    for (const Ink& ink : inks()) {
        auto action = _menu->addAction(swatch(ink.color, 16), ink.name, this, [this, color = ink.color] { setColor(color); });
        action->setIconVisibleInMenu(true);
        action->setCheckable(true);
        action->setChecked(ink.color == m_color);
    }
}
