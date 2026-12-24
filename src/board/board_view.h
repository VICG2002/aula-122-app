#pragma once

#include <QGraphicsView>
#include <QPixmap>
#include <QPointer>
#include <QVector>

class QTimer;
class QVariantAnimation;

/**
 * La vista de una mesa sin fin con papeles encima: el corcho de un proyecto (`CorkView`) y el tapete
 * de la pantalla de proyectos (`MatView`). Salió de la del corcho el 21-dic, para que las dos se
 * muevan igual y con el mismo código:
 *
 *  - Dos dedos (o la rueda) pasean; pellizco o ⌘ + rueda acercan alrededor del cursor; doble toque
 *    va y vuelve del 100 %.
 *  - Mientras el zoom se mueve, `settled()` es falso y cada papel estira la imagen que ya tiene;
 *    140 ms después de parar, `settledDown()`: todo a su medida exacta.
 *  - Clic sostenido en lo vacío y arrastrar: un área que elige los papeles que toca (`Marquee`; el autor, 22-dic: como en el
 *    escritorio). Con ⇧ o ⌘ se suma a lo elegido. Con la barra espaciadora o el botón de en medio se pasea la vista.
 *  - Cada papel se pinta una vez en una imagen y se pega con `drawLook`.
 */
class BoardView : public QGraphicsView
{
public:
    BoardView(QGraphicsScene* _scene, QWidget* _parent);

    qreal zoom() const { return m_zoom; }
    bool settled() const { return m_settled; }
    virtual qreal minZoom() const = 0;
    virtual qreal maxZoom() const = 0;
    void setZoom(qreal _zoom, const QPoint& _anchor);
    void setZoomCentered(qreal _zoom) { setZoom(_zoom, viewport()->rect().center()); }
    void setView(const QPointF& _center, qreal _zoom);
    /**
     * Se desliza hasta ahí. Si queda lejos va por arriba, como un mapa: se aleja a medio camino para que se vea de dónde a
     * dónde se fue. Si alguien toca la vista mientras tanto, manda quien la tocó.
     */
    void travelTo(const QPointF& _center, qreal _zoom);
    /** El zoom no lo movió nadie (se acomodó solo): no hay por qué esperar a que se suelte. */
    void settleNow();
    /** Pasea la vista (en píxeles de pantalla, como los dos dedos). */
    void panBy(const QPoint& _delta);
    QPointF center() const { return mapToScene(viewport()->rect().center()); }
    /** Cuántas veces se ha movido el zoom o el centro (para no pisar lo que hizo el autor). */
    int generation() const { return m_generation; }

    /** Puntos de pantalla por unidad de la mesa con zoom 1 (1 en el corcho; un cm en el tapete). */
    qreal baseScale() const { return m_base; }
    void setBaseScale(qreal _base);

    /**
     * El tamaño (píxeles por unidad) al que conviene pintar un papel ahora: escalones de √2 mientras
     * el zoom se mueve, el exacto cuando se detiene.
     */
    qreal renderScale(qreal _deviceScale) const;
    /**
     * Pega la imagen de un papel (hecha a _lookScale píxeles por unidad) en _area. A su medida va
     * píxel a píxel, alineada a la pantalla; si no, estirada (_smooth: suavizada).
     * Con _body (el puro papel), lo de alrededor, que es su sombra, se suaviza siempre.
     */
    static void drawLook(QPainter* _painter, const QRectF& _area, const QPixmap& _look,
                         qreal _lookScale, qreal _deviceScale, qreal _ratio, bool _smooth, const QRectF& _body = {});
    /** Con QImage, que se puede pintar en cualquier hilo. _edge: la orilla que se suaviza hacia adentro, en puntos del lienzo. */
    static void drawLook(QPainter* _painter, const QRectF& _area, const QImage& _look, qreal _lookScale, qreal _deviceScale,
                         qreal _ratio, bool _smooth, const QRectF& _body = {}, qreal _edge = 2);

protected:
    /** A dónde lleva el doble toque con dos dedos. */
    virtual qreal smartZoom() const { return std::abs(m_zoom - 1.0) < 0.01 ? 0.5 : 1.0; }
    /** Cambió el zoom (antes de corregir el desplazamiento: aquí se ajusta el área de la mesa). */
    virtual void zoomChanged() { }
    virtual void settledDown() { }

    /**
     * El área: mientras se arrastra solo se marcan los papeles (una línea azul que pinta la vista) y al soltar se eligen
     * todos de una vez. Así no se rehace ninguna imagen ni la barra a medio camino, haya diez papeles o dos mil.
     */
    struct Target {
        QRectF rect; //!< en la escena
        bool chosen = false; //!< ya estaba elegido
    };
    virtual QVector<Target> marqueeTargets() { return {}; }
    /** Se soltó: qué quedó elegido, en el orden de `marqueeTargets`. */
    virtual void marqueeDone(const QVector<bool>&) { }
    void startMarquee(const QPoint& _at, bool _add);
    bool marqueeOn() const { return m_marquee.on; }
    bool panning() const { return m_panning; }
    bool panReady() const { return m_space; }
    void cancelMarquee();

    void drawForeground(QPainter* _painter, const QRectF& _rect) override;
    void mousePressEvent(QMouseEvent* _event) override;
    void mouseMoveEvent(QMouseEvent* _event) override;
    void mouseReleaseEvent(QMouseEvent* _event) override;
    void keyPressEvent(QKeyEvent* _event) override;
    void keyReleaseEvent(QKeyEvent* _event) override;
    void focusOutEvent(QFocusEvent* _event) override;
    void scrollContentsBy(int _dx, int _dy) override;
    /** Si este clic pasea la vista (espacio o botón de en medio). */
    bool startsPan(const QMouseEvent* _event) const;

    bool viewportEvent(QEvent* _event) override;
    void wheelEvent(QWheelEvent* _event) override;

private:
    void unsettle();
    void applyTransform();

    void moveMarquee(const QPoint& _at);
    QRect marqueeRect() const;
    QRect outlineOf(int _index) const;

    struct {
        bool on = false;
        bool moved = false;
        QPointF from; //!< en la escena: el área crece si la vista se recorre
        QPoint press;
        QPoint at;
        QRect shown;
        QVector<Target> targets;
        QVector<bool> now;
    } m_marquee;
    QTimer* m_edge = nullptr; //!< recorre la vista con el ratón en la orilla
    bool m_panning = false;
    bool m_space = false;
    QPoint m_panFrom;

    QTimer* m_settle = nullptr;
    QPointer<QVariantAnimation> m_travel;
    qreal m_zoom = 1.0;
    qreal m_base = 1.0;
    int m_generation = 0;
    bool m_settled = true;
};
