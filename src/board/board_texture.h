#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QSizeF>
#include <QVector>

#include <functional>
#include <memory>

class QPainter;
class QWidget;

/**
 * La textura de una mesa que no se acaba (el corcho, el tapete de corte): una imagen que se repite
 * sin costura, con niveles de detalle. Es el sistema del corcho, sacado aquí el 21-dic para que la
 * pantalla de proyectos use el mismo en vez de otro propio (el autor: «rehicimos el sistema y no
 * partimos del que ya teníamos en el corcho»).
 *
 *  - Al alejarse, versiones reducidas de antemano (mipmaps): menos resolución, sin parpadeo ni
 *    moiré, y rápido. Mientras el zoom se mueve se estira la más cercana; al detenerse se hace la
 *    exacta en otro hilo (no traba) y se pinta píxel a píxel.
 *  - La foto se lee solo tan grande como la pide la pantalla a ese zoom (el autor, 23-dic): de lejos, la mitad o un cuarto, que pesan
 *    cuatro o dieciséis veces menos y se leen antes. Al acercarse, la más fina se pide desde que empieza el movimiento. Quieta
 *    la vista queda solo la exacta: lo demás se suelta (`Memory`) y se vuelve a leer al moverse.
 *  - `preload` la lee y la reduce en otro hilo; mientras, `paint` pone su boceto (`setSketch`): la misma imagen muy chica, que se
 *    lee en un milisegundo, y al llegar la nítida se funde con ella (el autor, 22-dic). Sin boceto, el color de fondo.
 */
class BoardTexture
{
public:
    /**
     * _load da la imagen reducida a la mitad tantas veces como se le diga (0 = entera); se llama desde otro hilo, quizá varias
     * veces. Si no se dice cuánto mide (`setImageSize`), siempre se pide entera.
     */
    using Loader = std::function<QImage(int _halvings)>;
    BoardTexture(Loader _load, qreal _texelsPerUnit, const QColor& _placeholder);
    ~BoardTexture();
    BoardTexture(const BoardTexture&) = delete;
    BoardTexture& operator=(const BoardTexture&) = delete;

    /** El tamaño del mosaico en unidades de la mesa. */
    QSizeF tileSize() const;

    /** Cuánto mide la imagen, si se sabe de antemano: preguntarlo ya no obliga a leerla entera. */
    void setImageSize(const QSize& _size);
    /** El boceto se guarda en la caché de la Mac con este nombre; quien cambie la imagen le cambia el nombre. */
    void setSketch(const QString& _name);
    /** La lee aquí mismo (para llamarla desde otro hilo). Quien la pinte antes, espera: nunca un color liso. */
    void loadAhead() const { load(m_shared, firstTier()); }

    /** La lee en otro hilo; _done se llama en el de la interfaz cuando ya se puede pintar. */
    void preload(const std::function<void()>& _done = {});
    bool ready() const;

    /**
     * Pinta _sceneRect (en unidades de la mesa). Con _settled false (zoom en movimiento) no se
     * pide la versión exacta. _viewport se repinta cuando la exacta esté lista.
     */
    void paint(QPainter* _painter, const QRectF& _sceneRect, qreal _zoom, qreal _ratio,
               bool _settled, QWidget* _viewport = nullptr);

    /**
     * Lo que va pintado directamente sobre la mesa (los hilos del corcho), solo en el siguiente `paint`: se pinta en las
     * mismas franjas, en varios núcleos a la vez, así que _over no puede cambiar nada. Recibe el pedazo que toca, en
     * unidades de la mesa. `paint` dice si lo hizo; si no, le toca a quien llama.
     */
    using Over = std::function<void(QPainter*, const QRectF&)>;
    bool paint(QPainter* _painter, const QRectF& _sceneRect, qreal _zoom, qreal _ratio, bool _settled, QWidget* _viewport,
               const Over& _over);

    /** El nivel que conviene a _scale (píxeles de pantalla por unidad), para usarlo de brocha. */
    QPixmap levelPixmap(qreal _pixelsPerUnit, bool _settled = true, QWidget* _viewport = nullptr);

    /** Se va a ver otra vez: lo que se soltó se vuelve a leer desde ya. */
    void wake();
    /** Lo que ocupa. */
    qint64 bytes() const;
    /** Con qué nivel se cuenta (0 = la foto entera). Para las pruebas. */
    int tier() const;

    /** Para mipmaps de otras imágenes: el nivel de una cadena que conviene a _texelsPerPixel. */
    static int levelFor(qreal _texelsPerPixel, int _levels);

    /** El tono medio (para lo que se pinta antes de que cargue). */
    QColor average() const;

    /** Para pruebas: espera a que termine la versión exacta en curso. */
    void waitForExact();
    /** Si se está haciendo la exacta (la mesa todavía no está del todo nítida). */
    bool exactPending() const;

private:
    struct Shared;
    /** Lee la imagen aquí mismo si nadie la ha leído (o espera a quien la está leyendo). */
    void build() const;
    /** La lee reducida _tier veces a la mitad, si no hay ya una así o más fina. */
    static void load(const std::shared_ptr<Shared>& _shared, int _tier);
    void adopt() const;
    /** Con qué nivel se empieza: el que se usó la última vez. */
    int firstTier() const;
    /** El nivel que pide _scale (píxeles de pantalla por píxel de la foto); si falta, se manda leer. Regresa el que hay. */
    int need(qreal _scale, bool _settled, QWidget* _viewport);
    bool release(bool _all);
    void enlist();
    int levelCount() const;
    /** La exacta para _scale si ya está; si no, la pide (en otro hilo) y devuelve null. */
    const QPixmap* exact(qreal _scale, qreal _ratio, QWidget* _viewport);

    std::shared_ptr<Shared> m_shared;
    qreal m_texelsPerUnit = 1;
    QSize m_size;
    QColor m_placeholder;
    mutable QVector<QPixmap> m_levels; //!< 0 = la foto completa; cada uno, la mitad del anterior. Nulos los que no se han leído
    mutable int m_adopted = -1; //!< de qué lectura son
    int m_needed = -1; //!< el último nivel que pidió la pantalla
    QElapsedTimer m_sourceUsed; //!< cuándo se usó por última vez la foto (y no solo la exacta)
    QPointer<QWidget> m_seenIn;
    std::unique_ptr<QObject> m_member; //!< con lo que se apunta en `Memory`
    QPixmap m_exact; //!< la versión justa para el último zoom quieto
    bool paintStretched(QPainter* _painter, const QRectF& _sceneRect, const QImage& _texture, qreal _ratio, bool _smooth);
    /** Pinta _over sobre `m_stretched`, el tramo de renglones de _from a _to; _area es lo que ahí está pintado, en píxeles. */
    void paintOver(int _from, int _to, const QRect& _area, const QTransform& _world, qreal _ratio);
    const Over* m_over = nullptr; //!< solo durante un `paint`
    bool m_overDone = false;
    QImage m_stretched; //!< se reutiliza de un cuadro a otro
    qreal m_exactScale = 0;
    void paintSketch(QPainter* _painter, const QRectF& _sceneRect, qreal _opacity) const;
    QPixmap m_sketch; //!< vacío en cuanto la nítida terminó de entrar
    QSize m_sketchOf; //!< lo que mide la imagen entera
    bool m_sketchSeen = false;
    QElapsedTimer m_entering;
    bool m_preloading = false;
};
