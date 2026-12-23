#pragma once

#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QWidget>

class QVariantAnimation;

/**
 * Transiciones chicas de toda la app: rápidas (100–320 ms), con salida suave (OutCubic) y sin
 * rebotes largos. Ninguna bloquea: si llega otra antes de terminar, la nueva manda.
 */
namespace Motion {

/**
 * Para copiar una imagen a su medida exacta (píxel por píxel) en cada cuadro. No suaviza nada, porque no hay
 * nada que escalar, pero sin esto Qt copia lo translúcido por su rutina de escalar: a 2×, una ventana entera
 * tarda 1,8 ms en vez de 0,6 y, con opacidad, 2,9 en vez de 0,8. Lo que sí se estira se decide aparte.
 */
inline constexpr QPainter::RenderHint kExactCopy = QPainter::SmoothPixmapTransform;

/** Menús y listas desplegables, de vidrio y con un fundido corto (`theme/glass_menu`). Una vez, al arrancar. */
void install();

/** Sacude un widget a los lados (algo no salió: búsqueda sin resultados, un error). */
void shake(QWidget* _widget);

/**
 * Un aviso flotante abajo al centro de _parent: entra subiendo y aparece, se queda unos segundos y se
 * va igual. Un aviso nuevo reemplaza al que se ve. Los errores se marcan en rojo y se sacuden.
 */
void toast(QWidget* _parent, const QString& _text, bool _error = false);

/**
 * Muestra u oculta un widget con un fundido (nada aparece ni desaparece de golpe; el autor, 21-dic).
 * Recuerda lo último pedido: pedir lo mismo otra vez no hace nada. Con _ms = 0, al instante.
 */
void fade(QWidget* _widget, bool _shown, int _ms = 220);

/**
 * Hace aparecer con un fundido un widget que ya se ve, sin tocar si se muestra o no (una barra de
 * desplazamiento, que la maneja su área). No usar en algo que contenga un QGraphicsView o un área
 * de desplazamiento: Qt no puede pintarlos dentro de un efecto (deja partes sin pintar).
 */
void fadeIn(QWidget* _widget, int _ms = 200);

/**
 * Funde lo que se veía (_before) con lo que queda (_after): una capa opaca que llena _host, con la de
 * después entera abajo y la de antes desvaneciéndose encima. Al terminar se quita y queda lo de verdad,
 * que ya es idéntico. Lo que deba verse encima (los flotantes) se levanta después de llamarla.
 */
QWidget* dissolve(QWidget* _host, const QPixmap& _before, const QPixmap& _after, int _ms = 240);
/**
 * El corcho entra bajando desde arriba, encima de lo que hubiera, y sale hacia abajo (el autor, 22-dic). Con
 * resorte: si se arrepiente a medio camino, sigue desde donde va. _sheet es lo que se mueve; _still, lo que se queda quieto. Son fotos: nada se vuelve a pintar debajo.
 */
QWidget* lower(QWidget* _host, const QPixmap& _sheet, const QPixmap& _still, bool _in);
/** Lo que se ve de un widget opaco, para fundirlo; vacío si no está a la vista. */
QPixmap look(QWidget* _widget);

/** Una copia del widget que se desvanece en su lugar (para lo que se esconde de golpe). */
void fadeOutCopy(QWidget* _widget, QWidget* _over, int _ms = 180);

/**
 * Una sombra suave bajo un widget flotante, pintada una vez y guardada como imagen (se rehace solo
 * si el widget cambia de tamaño). En lugar de QGraphicsDropShadowEffect, que vuelve a pintar el
 * widget y a difuminarlo en cada cuadro en que algo se mueve debajo (el corcho, una hoja al
 * desplazarse): con muchas fotos era una décima parte de cada cuadro.
 */
void softShadow(QWidget* _widget, int _cornerRadius = 17, int _blur = 18, QPoint _offset = QPoint(0, 3),
                QColor _color = QColor(0, 0, 0, 110));

/**
 * Cambia una imagen con un fundido y un pequeño salto (el disquete de guardado). Pinta en un QLabel;
 * si la imagen es la misma, no anima.
 */
class IconSwap : public QWidget
{
public:
    explicit IconSwap(QWidget* _parent = nullptr);
    void setPixmap(const QPixmap& _pixmap, bool _animate = true);
    QPixmap pixmap() const { return m_current; }

protected:
    void paintEvent(QPaintEvent* _event) override;

private:
    QPixmap m_previous, m_current;
    qreal m_progress = 1.0;
    QVariantAnimation* m_animation = nullptr;
};

} // namespace Motion
