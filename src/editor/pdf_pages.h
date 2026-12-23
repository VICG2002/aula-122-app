#pragma once

#include "storage/marks.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QSizeF>
#include <QVector>

#include <memory>

class QPainter;
class QPdfDocument;

/**
 * Las páginas de un PDF, para verlas en las hojas, al comparar y en el corcho (el autor, 22-dic). Uno por archivo,
 * compartido. Las páginas se dibujan en otro hilo y se guardan; mientras llega la de la medida pedida se da la más
 * parecida que haya, así que nunca se espera en blanco si ya se había visto.
 *
 * Todo va en puntos de la página, con el origen arriba a la izquierda. Una página enorme (un plano, un póster) o
 * diminuta se muestra con el lado largo de una carta: scale() dice cuánto.
 */
class PdfPages : public QObject
{
    Q_OBJECT

public:
    /** El del archivo; si cambió en disco, uno nuevo. Nunca nulo: isValid() dice si se pudo abrir. */
    static std::shared_ptr<PdfPages> of(const QString& _path);
    ~PdfPages() override;

    bool isValid() const { return !m_sizes.isEmpty(); }
    /** Por qué no se pudo abrir. */
    QString error() const { return m_error; }
    QString path() const { return m_path; }
    int count() const { return int(m_sizes.size()); }
    /** Lo que mide la página al 100 %, en puntos. */
    QSizeF size(int _page) const;
    /** Puntos en pantalla por punto del PDF (1 salvo en páginas enormes o diminutas). */
    qreal scale(int _page) const;

    /** La página de _width píxeles de ancho; si no está, la más parecida (o nula) y se manda hacer. */
    QImage image(int _page, int _width, bool* _exact = nullptr);
    /** Lo mismo sin pedirla: lo que haya. */
    QImage ready(int _page, int _width, bool* _exact = nullptr) const;
    /** Espera a la que se está dibujando (hasta _ms); luego hay que llamar `Turns::deliver`. */
    static bool waitForDone(int _ms);
    /** Dibujada aquí mismo (para exportar y las pruebas). */
    QImage renderNow(int _page, int _width) const;

    /** Pinta la página en _target: papel blanco, la imagen y lo subrayado. Sin _ask, con lo que ya haya. */
    void paint(QPainter* _painter, const QRectF& _target, int _page, const QVector<Mark>& _marks, int _pixels,
               bool _ask = true);

    // --- El texto ---
    /** Lo que queda entre dos puntos de la página (en puntos de la hoja, como size()), como al elegir texto. */
    Mark between(int _page, const QPointF& _from, const QPointF& _to);
    /** Un tramo por letras. */
    Mark stretch(int _page, int _start, int _length);
    /** Si la página trae texto (un escaneado no). */
    bool hasText(int _page);
    /** El texto de la página, para buscar. */
    QString text(int _page);
    /** Lee el texto de todas en el otro hilo, cuando no haya páginas que dibujar; al acabar, textReady. */
    void readAhead();
    bool textIsReady() const { return m_words.size() >= count(); }
    /** Las bandas de una marca en puntos de la hoja. */
    QVector<QRectF> strokes(const Mark& _mark) const;
    /** La marca bajo un punto de la hoja; nula si no hay. */
    static const Mark* markAt(const QVector<Mark>& _marks, int _page, const QPointF& _pdfPoint);

    static constexpr int kMostPixels = 3200;

signals:
    /** Llegó una imagen de esta página. */
    void pageReady(int _page);
    void textReady();

private:
    explicit PdfPages(const QString& _path);
    struct Words {
        QString text;
        QVector<QRectF> boxes; //!< cada renglón (o pedazo de renglón)
    };
    const Words& words(int _page);
    void pump();

    QString m_path;
    QString m_error;
    std::shared_ptr<QPdfDocument> m_document;
    QVector<QSizeF> m_sizes; //!< como las da el PDF
    struct Shot {
        int page = 0;
        int width = 0;
        QImage image;
    };
    QList<Shot> m_shots; //!< de la más reciente a la más vieja
    qint64 m_bytes = 0;
    QList<QPair<int, int>> m_wanted;
    bool m_working = false;
    bool m_reading = false; //!< se pidió leer todo el texto
    QHash<int, Words> m_words;
};
