#pragma once

#include <QCursor>
#include <QElapsedTimer>
#include <QGraphicsObject>
#include <QImage>
#include <QPainterPath>
#include <QPixmap>

#include <atomic>
#include <functional>
#include <memory>

/**
 * Un papel sobre el tapete de la pantalla de proyectos: la carpeta de un proyecto o el post-it de la
 * frase. Se mide en cm (la escena está en cm del tapete) y se pinta como los papeles del corcho: una
 * vez, en una imagen que el zoom solo estira (`BoardView::drawLook`).
 *
 * La imagen se hace en otro hilo, así que ni abrir la pantalla ni pellizcar esperan a nadie: mientras
 * llega la nueva se ve la de antes, estirada y suavizada (la primera vez, la silueta lisa). Con el
 * zoom quieto se pide a la medida exacta, primero lo que está a la vista.
 */
class MatPaper : public QGraphicsObject
{
    Q_OBJECT

public:
    /** _key: con qué nombre se recuerda en los ajustes dónde quedó. */
    explicit MatPaper(const QString& _key);

    /** Lo que mide el papel (sin la sombra), en cm; su esquina es la posición en la escena. */
    virtual QSizeF sizeCm() const = 0;

    QString key() const { return m_key; }
    /** Lo movió el autor: no se acomoda solo. */
    bool placed() const { return m_placed; }
    void setPlaced(bool _placed) { m_placed = _placed; }

    void setSelected(bool _selected);
    bool selected() const { return m_selected; }

    /** Pide la imagen a _scale píxeles por cm si no está ya (o en camino). */
    void prepare(qreal _scale, int _priority);
    /** Lo que pesan sus imágenes. */
    qint64 bytes() const;
    /** Con la pantalla escondida: se queda con la de la mitad (la nítida se vuelve a pedir al verse). Dice si soltó algo. */
    bool rest();
    /** Si la imagen está al día y a esa medida. */
    bool ready(qreal _scale) const;
    bool busy() const { return m_busy > 0; }
    /** Píxeles por cm de la imagen que se tiene (0 = todavía ninguna). */
    qreal lookScale() const { return m_lookScale; }
    /** La imagen que se tiene, con su sombra, y lo que abarca en la escena. */
    QPixmap look() const { return m_look; }
    QRectF lookOnScene() const { return lookRect().translated(pos()); }
    /** Para pruebas: cuántas imágenes se han hecho. */
    int renders() const { return m_renders; }

    QRectF boundingRect() const override;
    QPainterPath shape() const override { return outline(); }
    void paint(QPainter* _painter, const QStyleOptionGraphicsItem* _option, QWidget* _widget) override;

signals:
    /** _add: con ⇧ o ⌘, se suma o se quita de lo elegido. */
    void pressed(bool _add);
    /** Se soltó sin arrastrarlo. */
    void clicked();
    void moved();
    /** Se soltó después de arrastrarlo. */
    void dropped();
    void doubleClicked();
    /** Llegó una imagen. */
    void rendered();

protected:
    using Renderer = std::function<QImage()>;
    /** Lo que pinta la imagen a esa escala: se arma aquí y corre en otro hilo (nada de `this`). */
    virtual Renderer renderer(qreal _scale) const = 0;
    /**
     * Una ya dibujada de medida parecida y no menor a _scale, si la hay: se enseña mientras se dibuja la exacta. Solo lee
     * (corre en otro hilo; dice su escala). Sin ella, vacía.
     */
    using StandIn = std::function<QImage(qreal*)>;
    virtual StandIn nearby(qreal) const { return {}; }
    /** Lo que abarca la imagen, en cm (el papel y su sombra). */
    virtual QRectF lookRect() const = 0;
    virtual QPainterPath outline() const = 0;
    virtual QColor baseColor() const = 0;
    /** Si todavía no sabe qué pintar (mientras, la silueta lisa: no se hace una imagen de más). */
    virtual bool waiting() const { return false; }
    /** Lo que va encima de la imagen y cambia con el ratón (los tres puntos). */
    virtual void paintOver(QPainter*) { }

    /** Una imagen muy chica para el primer cuadro; la que llegue se funde encima. */
    void setSketch(const QImage& _look, qreal _scale);
    /** Lo que se muestra mientras llega la primera imagen (y su escala). Corre en otro hilo: nada de `this`. */
    void standIn(StandIn _work);

    /** Cambió lo que se ve: hay que rehacer la imagen (mientras, se ve la de antes). */
    void invalidate();
    bool hovered() const { return m_hovered; }
    bool dragged() const { return m_dragging; }

    void hoverEnterEvent(QGraphicsSceneHoverEvent* _event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent* _event) override;
    void mousePressEvent(QGraphicsSceneMouseEvent* _event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent* _event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* _event) override;
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* _event) override;

private:
    void start(qreal _scale, int _priority);
    /** Llegó una imagen al hilo de la interfaz; _last, la que se pidió (no la parecida). */
    struct Arrival;
    void arrive(Arrival& _new);

    QString m_key;
    QPixmap m_look;
    bool m_isSketch = false; //!< m_look es solo el boceto
    QPixmap m_half; //!< la misma a la mitad: al alejarse mucho se usa esta (sin centelleo)
    QImage m_lift; //!< la sombra de cuando está levantado
    qreal m_lookScale = 0;
    int m_version = 1; //!< sube con cada `invalidate`
    int m_lookVersion = 0;
    int m_busy = 0; //!< cuántas vienen en camino: a lo más, la de paso y la definitiva
    qreal m_flyingScale = 0; //!< la última que se pidió
    int m_flyingVersion = 0;
    std::shared_ptr<std::atomic<int>> m_turns = std::make_shared<std::atomic<int>>(0);
    int m_taken = 0;
    qreal m_wanted = 0;
    int m_wantedPriority = 0;
    int m_renders = 0;
    QPixmap m_before; //!< la de antes, mientras la nueva entra
    qreal m_beforeScale = 0;
    QElapsedTimer m_fade;
    bool m_lifted = false; //!< con la sombra separada, o yendo hacia allá
    qreal m_liftFrom = 0;
    QElapsedTimer m_liftClock;

    bool m_placed = false;
    bool m_selected = false;
    bool m_hovered = false;
    bool m_dragging = false;
    QPointF m_grab;
};
