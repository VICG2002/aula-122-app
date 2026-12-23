#pragma once

#include <QElapsedTimer>
#include <QColor>
#include <QObject>
#include <QPixmap>
#include <QSize>

class QPainter;
class QRect;
class QWidget;

/**
 * La mesa que se ve detrás de los documentos (el autor, 21-dic): vinil de color, corcho o tapete de
 * corte, un poco oscurecidos. De inicio, un vinil gris sobrio; se cambia en la tuerca o en Ajustes ›
 * Mesa y vidrio.
 *
 * Es una sola imagen del tamaño de la pantalla, quieta detrás de las hojas: ningún pedazo se repite
 * (el autor: «se nota cómo las vas repitiendo»). Se hace en otro hilo y, mientras, se ve su color liso.
 */
class Desk : public QObject
{
    Q_OBJECT

public:
    static Desk* instance();

    /** "vinil", "corcho", "azul" o "verde". */
    QString kind() const { return m_kind; }
    void setKind(const QString& _kind);
    QColor vinyl() const { return m_vinyl; }
    void setVinyl(const QColor& _color);
    /** Lo mismo mientras se arrastra en el panel de colores: al momento, sin fundido. */
    void previewVinyl(const QColor& _color);
    /** Cuánto se oscurece, 0 a 0,85; cada mesa recuerda el suyo. */
    qreal darkness() const;
    void setDarkness(qreal _darkness);
    static qreal defaultDarkness(const QString& _kind);

    /** Los colores de vinil que se ofrecen; el primero es el predeterminado. */
    static const QList<QPair<QString, QString>>& vinylColors();

    /** Pinta la parte de la mesa que cae en _rect del widget (quieta respecto a la ventana). */
    void paint(QPainter* _painter, const QWidget* _widget, const QRect& _rect);
    /** Deja lista la imagen para la ventana de _widget, antes de que haga falta. */
    void prepare(const QWidget* _widget);
    /** El color medio de la mesa, ya oscurecida. */
    QColor average() const;
    /** ¿Ya está la imagen, o todavía se ve el color liso? */
    bool ready() const { return !m_pixmap.isNull(); }

signals:
    /** Ya llegó otra mesa u otro color, pero aún se ve la de antes (para fundirlas). */
    void aboutToChange();
    /** Cambió la mesa, o llegó su imagen: hay que repintar. */
    void changed();

private:
    Desk();
    void request(const QSize& _pixels, bool _repaint = false);
    /** Rehace la imagen, en otro hilo. _fade: al llegar, se funde con la de antes. */
    void compose(bool _fade = false);

    QString m_kind;
    QColor m_vinyl;
    QImage m_texture; //!< la mesa sin oscurecer (el vinil, en gris)
    QString m_textureKind;
    QString m_shownKind; //!< de cuál es m_pixmap
    QElapsedTimer m_used; //!< desde que se usó m_texture
    QSize m_wanted;
    QString m_loading;
    bool m_composing = false, m_again = false, m_fade = false;
    QPixmap m_pixmap; //!< lista para pintar
};
