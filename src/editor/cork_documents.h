#pragma once

#include "document/manuscript.h"
#include "storage/marks.h"
#include "storage/project_folder.h"

#include <QDateTime>
#include <QColor>
#include <QImage>
#include <QObject>
#include <QSizeF>
#include <QString>

#include <functional>
#include <map>
#include <memory>

class PageView;
class PdfPages;

/**
 * Las páginas de los documentos del proyecto, pintadas para el corcho: las hojas carta que se
 * clavan y las miniaturas del panel de la derecha. Cada documento se compone una vez (con la
 * misma hoja del editor, PageView, así que se ve igual que al escribir y al exportar) y se
 * vuelve a componer solo si su archivo cambió.
 */
class CorkDocuments
{
public:
    CorkDocuments();
    ~CorkDocuments();

    void setProject(const ProjectFolder& _project);
    void clear();

    /**
     * Compone el documento a pedacitos, para cuando se prepara el corcho sin que nadie lo espere. Verdadero cuando ya se
     * puede pedir sin detener la ventana; falso mientras sigue en eso (volver a preguntar en un momento).
     */
    bool prepare(const QString& _file);
    /** Cuántas páginas tiene (0 si no se pudo leer). */
    int pageCount(const QString& _file);
    /** Cambia cuando cambian el archivo o su letra; vacía si no se pudo leer. */
    QString version(const QString& _file);
    /**
     * La página _page (desde 0), _width píxeles de ancho: la tinta sobre transparente, con lo subrayado. Un PDF se
     * dibuja en otro hilo: mientras llega se da lo que haya (o nada), _exact queda en falso y luego avisa `pageArrived`.
     */
    QImage render(const QString& _file, int _page, int _width, bool* _exact = nullptr);
    /** Llegó la página de un PDF. */
    std::function<void(const QString& _file, int _page)> pageArrived;
    /** Lo que mide la hoja en puntos (72 por pulgada): carta, salvo en un PDF, que trae la suya. */
    QSizeF pageSize(const QString& _file, int _page);
    /** El papel: crema como las hojas del editor; blanco en un PDF. */
    static QColor paper(const QString& _file);

    // --- Marcatextos sobre una hoja clavada (puntos de la hoja, desde su esquina) ---
    /** Las bandas que quedarían subrayadas de un punto al otro. */
    QVector<QRectF> bands(const QString& _file, int _page, const QPointF& _from, const QPointF& _to);
    /** Las subraya; lo que cambió, para ⌘Z. */
    Marks::Change highlight(const QString& _file, int _page, const QPointF& _from, const QPointF& _to, const QString& _color);
    /** La marca bajo un punto; vacía si no hay. */
    QString markAt(const QString& _file, int _page, const QPointF& _at);
    /** La tinta de una página de un documento ya compuesto. */
    static QImage paint(PageView* _view, int _page, int _width, bool _marks = true);
    /** Título y versión, para mostrarlo («Guion · V.6.0»). */
    QString title(const QString& _file) const;
    Manuscript::Kind kind(const QString& _file) const;
    /** La tipografía con que se ve el documento (la del proyecto para los de su tipo). */
    QString fontFor(Manuscript::Kind _kind) const;
    /** Que se vuelva a leer (se editó). */
    void forget(const QString& _file);

    static constexpr qreal kPageWidth = 612; //!< carta, en puntos
    static constexpr qreal kPageHeight = 792;

private:
    struct Entry {
        QString version() const
        {
            return stamp.toString(Qt::ISODateWithMs) + '|' + QString::number(size) + '|' + letters.toString(Qt::ISODateWithMs)
                + '|' + QString::number(marks);
        }
        QDateTime stamp;
        qint64 size = -1;
        std::unique_ptr<PageView> view;
        int pages = 0;
        int marks = -1; //!< de qué versión de lo subrayado es lo compuesto
        QDateTime letters; //!< fecha de .aula/letra.json (la tipografía del documento)
    };
    Entry* entry(const QString& _file);
    /** El PDF, abierto y avisando; nulo si no lo es. */
    PdfPages* pdf(const QString& _file);
    QPair<int, int> letters(Entry* _entry, int _page, const QPointF& _from, const QPointF& _to) const;

    ProjectFolder m_project;
    std::map<QString, Entry> m_entries;
    /** El que se compone por adelantado; `entry` lo toma si su texto sigue siendo el mismo. */
    QString m_aheadFile;
    std::unique_ptr<PageView> m_ahead;
    bool isFresh(const QString& _file) const;
    QString familyOf(const QString& _file, Manuscript::Kind _kind) const;
    qreal sizeOf(const QString& _file) const;
    std::map<QString, std::shared_ptr<PdfPages>> m_pdfs;
    std::unique_ptr<QObject> m_listener;
};
