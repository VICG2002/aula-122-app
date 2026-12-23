#pragma once

#include "theme/spring.h"

#include <QColor>
#include <QImage>
#include <QPixmap>
#include <QPointer>
#include <QRectF>
#include <QWidget>

#include <functional>

/**
 * El paso de la pantalla de proyectos a un proyecto y de regreso. La carpeta se levanta del tapete, viaja
 * al centro inclinándose con el movimiento, abre su tapa y de adentro sale la hoja, que crece hasta ser el
 * documento. Al volver, la hoja se guarda en su carpeta, la tapa se cierra y la carpeta regresa a su lugar.
 *
 * Todo va con resortes (el autor, 22-dic: «la siento muy tiesa»): no hay tramos que arranquen y se detengan; cada
 * destino nuevo se toma con la velocidad que se lleva.
 *
 * Es una capa opaca sobre toda la ventana con fotos fijas: nada de lo de abajo se pinta mientras se mueve.
 */
class ProjectFlight : public QWidget
{
public:
    /** _scene: lo que se ve ahora, sin la carpeta. */
    ProjectFlight(QWidget* _host, const QPixmap& _scene);

    /** La carpeta: su imagen con sombra, dónde está, y dónde está el puro cartón. Sin ella, solo se funden las dos pantallas. */
    void setFolder(const QPixmap& _look, const QRectF& _at, const QRectF& _body);
    /**
     * Cómo dibujarla más grande (_draw, en otro hilo, a tantos píxeles por cm; el cartón mide _cm). Solo se usa si la
     * espera se alarga: la imagen del tapete, estirada, se ve borrosa si uno se queda mirándola (el autor, 22-dic).
     */
    void setSharper(qreal _cm, const std::function<QImage(qreal)>& _draw);
    /** ¿Ya se ve la nítida? (para las pruebas) */
    bool sharp() const { return m_sharpMix >= 1; }
    /** La carpeta sube al centro y ahí se sigue acercando, despacio, hasta que se abra. */
    void lift(const std::function<void()>& _then);
    /** De lo que se ve a _scene; la carpeta se abre y su hoja crece hasta _page. */
    void openInto(const QPixmap& _scene, const QRectF& _page);
    /**
     * Lo mismo, retratando _next aquí: de a franjas, unas pocas por cuadro, sin que la carpeta deje de moverse. De una
     * sola vez costaba 20 ms, pegados a los de cargar el proyecto.
     */
    void openInto(QWidget* _next, const std::function<QRectF()>& _page);
    /** Al revés: la hoja de _page se guarda en la carpeta y viaja a su lugar en _scene. */
    void closeInto(const QPixmap& _scene, const QRectF& _page);
    /** La pantalla a la que se llega, ya retratada (para las pruebas). */
    const QPixmap& destination() const { return m_next; }
    /** Ya va de regreso: abrir otro proyecto no tiene que esperarla. */
    bool returning() const { return m_phase == Phase::Close; }
    /** Algo salió mal: la carpeta vuelve y la capa se quita. */
    void cancel();
    /** Un renglón abajo, mientras se espera (bajar de iCloud); vacío, ninguno. */
    void setNote(const QString& _note);
    QString note() const { return m_note; }

protected:
    void paintEvent(QPaintEvent* _event) override;
    bool eventFilter(QObject* _watched, QEvent* _event) override;

private:
    enum class Phase { Still, Lift, Open, Close, Cancel };

    void sharpen();
    /** Unas franjas más del retrato; cierto cuando ya está entero. */
    bool photograph();
    void paintFlight(QPaintEvent* _event);
    /** Las imágenes de este cuadro: se pinta por franjas en varios núcleos, y ahí no se usan QPixmap. */
    struct Looks {
        QImage scene, next, leaving, folder, sharp;
    };
    /** Todo el cuadro, en lo que toque de _region. Corre en varios hilos a la vez: aquí nada cambia. */
    void paintLayers(QPainter& _painter, const QRegion& _region, const Looks& _looks) const;
    void step(double _dt);
    void aim(const QRectF& _body);
    void place(const QRectF& _body);
    QRectF body() const;
    void go(Phase _phase);
    void finish();

    QPixmap m_scene, m_next;
    QPixmap m_leaving; //!< al volver: la pantalla con la hoja que se guarda
    QPixmap m_folder;
    QRectF m_margins; //!< dónde cae la imagen de la carpeta respecto al cartón, en partes de él
    QRectF m_home; //!< el cartón en su lugar del tapete
    QRectF m_page;
    QColor m_inside; //!< el cartón por dentro
    bool m_hasPage = false;
    QString m_note;
    std::function<QImage(qreal)> m_draw;
    qreal m_cm = 0;
    QPixmap m_sharp; //!< la nítida, mientras aparece encima de la otra
    double m_sharpMix = 0;

    Phase m_phase = Phase::Still;
    Spring m_x, m_y, m_w, m_h; //!< el cartón: su centro y su tamaño
    Spring m_tilt; //!< grados; sigue a la velocidad
    Spring m_cover; //!< 0 cerrada, 1 abierta del todo
    Spring m_paper; //!< 0 dentro de la carpeta, 1 ya es el documento
    Spring m_mix; //!< de una pantalla a la otra
    double m_time = 0; //!< en esta fase
    std::function<void()> m_then;
    QPointer<QWidget> m_subject; //!< lo que se está retratando
    std::function<QRectF()> m_subjectPage;
    QPixmap m_photo;
    int m_photoRow = 0; //!< hasta dónde va
    QVector<QRect> m_glassParts; //!< lo que tiene vidrio encima, que se retrata al final y sin partir
    Ticker* m_ticker;
};
