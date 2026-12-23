#pragma once

#include "theme/theme.h"

#include <QElapsedTimer>
#include <QColor>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QRectF>
#include <QVector>

class QPainter;
class QPaintEvent;
class QWidget;

/**
 * El vidrio de los menús (el autor, 21-dic: «todo basado en liquid glass»). Lo que flota sobre la mesa
 * o el corcho es una pieza de vidrio esmerilado: difumina lo que tiene debajo y, en la orilla, lo
 * dobla como un canto redondo de verdad (índice 1,5), con una línea de luz en dos esquinas.
 *
 * Se hace en la CPU: al pintarse un widget translúcido, la imagen de la ventana ya trae lo de abajo;
 * de ahí se lee. Nada se rehace si lo de abajo no cambió.
 */
namespace Glass {

/** Los ajustes del vidrio (Ajustes › Mesa y vidrio). */
struct Settings {
    bool light = false; //!< claro, o ahumado
    qreal frost = 0.62; //!< qué tan esmerilado, 0 a 1
    qreal refraction = 26; //!< cuánto dobla la orilla
    qreal shine = 0.8; //!< el brillo del canto
    QString tone = QStringLiteral("azul"); //!< el color del vidrio (ver tones)
    qreal colour = 0.6; //!< cuánto color, 0 a 1
};
const Settings& settings();
/** Un color de vidrio: va de arriba a abajo, de uno a otro, como un vidrio grueso a contraluz. */
struct Tone {
    QString key, name;
    QColor top, bottom;
};
const QList<Tone>& tones();
/** El de los ajustes; el de la lista vacía («neutro») no pinta nada. */
const Tone& tone();
/** Guarda los ajustes y repinta todo el vidrio de la app. */
void setSettings(const Settings& _settings);

// Los colores de lo que va escrito sobre el vidrio.
QColor ink();
QColor mute();
QColor line();
QColor hover();
QColor on();
QColor accent();
/** La flecha de las listas, clara u oscura según el vidrio (para url(…) en una hoja de estilo). */
QString arrowImage();
/** «rgba(…)» para una hoja de estilo. */
QString css(const QColor& _color);
/**
 * Los colores del tema para lo que se escribe o se pinta sobre vidrio (Proyecto, Memoria,
 * Estadísticas, Ajustes): la tinta va con el vidrio, ahumado o claro, no con la apariencia.
 */
const Theme::Palette& palette();
/** Los campos de un formulario sobre vidrio. */
QString fieldStyleSheet();
/** Casillas y opciones redondas. */
QString checkStyleSheet();
/** Botones, campos y etiquetas sobre vidrio, iguales en toda la app. */
QString styleSheet();
/** Lo que difumina el fondo cambió de ajustes. */
class Notifier : public QObject
{
    Q_OBJECT
public:
    static Notifier* instance();
signals:
    void changed();
};

} // namespace Glass

/**
 * Vuelve de vidrio a un widget: pinta el vidrio antes de que el widget pinte lo suyo (que debe ir sin
 * fondo), y le pone su sombra. El vidrio puede ocupar solo una parte del widget (`setShape`): así
 * crece una tarjeta desde su botón sin que nada se reacomode en cada cuadro.
 */
class GlassSkin : public QObject
{
public:
    static GlassSkin* install(QWidget* _widget, qreal _radius);
    static GlassSkin* of(const QWidget* _widget);
    /** Dónde hay vidrio a la vista dentro de _host: a quien lo retrate por partes, cada uno le sale bien solo entero. */
    static QVector<QRect> areas(const QWidget* _host);

    void setRadius(qreal _radius);
    qreal radius() const { return m_radius; }
    /** Dónde está el vidrio dentro del widget; vacío = todo. */
    void setShape(const QRectF& _shape, qreal _radius = -1);
    QRectF shape() const;
    void setOpacity(qreal _opacity);
    qreal opacity() const { return m_opacity; }
    /** Más oscuro (o más claro): para las pantallas con mucho texto. */
    void setDense(bool _dense);
    /** Con más color que los demás: la cápsula y los botones redondos (el autor, 21-dic). */
    void setVivid(bool _vivid);
    /** Lo que hay debajo, dado aparte (en píxeles, del tamaño del widget): ya no se lee de la ventana. */
    void setBackdrop(const QImage& _image);
    /** Escondido un rato, soltó sus imágenes: hay que volver a dárselo. */
    bool isEmpty() const { return m_sharp.isNull(); }

    /** Cuántas veces se rehízo el fondo (para las pruebas). */
    int backdropCount() const { return m_backdrops; }

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override;

private:
    explicit GlassSkin(QWidget* _widget, qreal _radius);
    void paint(QPaintEvent* _event);
    void followShadow();
    bool readBackdrop(QPaintEvent* _event);
    void blurBackdrop();
    void tintInterior();
    QImage strip(const QRect& _part, const QSize& _size, const QPoint& _at) const;

    QWidget* m_widget = nullptr;
    QPointer<QWidget> m_shadow;
    qreal m_radius = 26;
    QRectF m_shape;
    qreal m_shapeRadius = -1;
    qreal m_opacity = 1;
    bool m_dense = false;
    bool m_vivid = false;
    bool m_frozen = false;
    int m_backdrops = 0;
    QElapsedTimer m_hidden; //!< desde cuándo no se ve

    qreal m_ratio = 1;
    QImage m_sharp; //!< lo de abajo, tal cual
    int m_cell = 8; //!< cuántos píxeles mide una celda de los difuminados
    QImage m_mid, m_wide; //!< difuminado corto y ancho, una celda por píxel
    QImage m_interior; //!< el centro del vidrio, ya teñido
    bool m_stale = true;
    bool m_tintStale = true;

    struct Strips {
        QRect shape;
        qreal radius = -1;
        QImage top, bottom, left, right;
    };
    Strips m_strips;
};
