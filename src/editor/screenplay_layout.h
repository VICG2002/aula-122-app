#pragma once

#include "document/manuscript.h"

#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QVector>

/**
 * La composición en hojas del guion, con las reglas de corte de página de STARC (y del estándar
 * de la industria). La de Qt solo empuja a la hoja siguiente el renglón que no cabe; aquí:
 *
 *  - Un encabezado de escena, un plano, un personaje o una acotación nunca se quedan solos al
 *    pie de la hoja: pasan a la siguiente con lo que les sigue.
 *  - Una transición no abre hoja sola: se lleva consigo el final de lo anterior.
 *  - Un párrafo de acción o de diálogo se parte entre renglones solo si quedan al menos dos de
 *    cada lado; si no, pasa entero.
 *  - Un diálogo que se parte lleva «(MÁS)» al pie y, arriba de la hoja siguiente,
 *    «PERSONAJE (CONT.)». Esas dos marcas solo se pintan: no son texto, no se guardan, no se
 *    pueden editar y no mueven el cursor.
 *  - Un diálogo dual (dos personajes lado a lado) nunca se parte entre dos hojas; si no cupiera ni en una
 *    entera, va uno debajo del otro.
 *  - El espacio antes de un bloque no cuenta al principio de una hoja.
 *
 * Las medidas salen del documento (pageSize y márgenes del marco raíz, como los pone PageView)
 * y de cada bloque (márgenes, sangría, alineación, alto fijo de renglón): las mismas que usa la
 * composición de Qt, así que el texto se ve igual.
 */
class ScreenplayLayout : public QAbstractTextDocumentLayout
{
    Q_OBJECT

public:
    explicit ScreenplayLayout(QTextDocument* _document);

    void draw(QPainter* _painter, const PaintContext& _context) override;
    int hitTest(const QPointF& _point, Qt::HitTestAccuracy _accuracy) const override;
    int pageCount() const override;
    QSizeF documentSize() const override;
    QRectF frameBoundingRect(QTextFrame* _frame) const override;
    QRectF blockBoundingRect(const QTextBlock& _block) const override;

    /** Una marca pintada: «(MÁS)» o «ROLÁN (CONT.)». */
    struct Mark {
        int page = 0;
        QPointF baseline; //!< en coordenadas del documento
        QString text;
        QTextCharFormat format;
    };
    QVector<Mark> marks() const;

    /** Cuántos párrafos se volvieron a componer en el último cambio (los demás se dejan como estaban). */
    int recomposed() const { return m_recomposed; }

    /**
     * Componer por adelantado, a pedacitos: mientras espera, los cambios no componen nada; `advance` da forma a los
     * párrafos que quepan en _ms (verdadero cuando ya no falta ninguno) y `finish` compone las hojas con lo hecho.
     */
    void wait() { m_waiting = true; }
    bool advance(qreal _ms);
    void finish();

    static QString moreText();
    static QString continuedText(const QString& _character);

protected:
    void documentChanged(int _from, int _charsRemoved, int _charsAdded) override;

private:
    struct Item {
        QTextBlock block;
        int line = 0;
        int lineCount = 1;
        qreal height = 0;  //!< alto del renglón
        qreal adjust = 0;  //!< lo que se sube el renglón para centrar la letra en su alto fijo
        qreal space = 0;   //!< espacio antes (solo el primer renglón del bloque)
        Manuscript::Block type = Manuscript::Block::Action;
        qreal top = 0;
        int page = 0;
        int pairStart = -1; //!< el primer renglón de su diálogo dual, si está en uno
    };
    /** Dónde va el texto de un párrafo: en su columna de siempre o en una de las dos del diálogo dual. */
    enum class Column { Normal, DualLeft, DualRight };

    /** Acomoda el texto si no lo está ya en esa columna. */
    void layoutBlockText(const QTextBlock& _block, Column _column);
    void relayout();
    /** El primer renglón de la hoja nueva si el corte cae antes de _index. */
    int chooseBreak(int _index, int _pageFirst) const;
    /** El bloque de personaje del diálogo al que pertenece el renglón _index (o inválido). */
    QTextBlock dialogueCharacter(int _index) const;
    int firstItemOf(int _index) const;

    qreal pageHeight() const;
    qreal pageTop(int _page) const;
    qreal pageBottom(int _page) const;

    /** Un diálogo dual ya puesto en su hoja: sus renglones [left, right) y [right, end). */
    struct Pair {
        int left = 0;
        int right = 0;
        int end = 0;
        qreal top = 0;
        qreal height = 0;
    };

    QVector<Item> m_items;
    QVector<Pair> m_pairs;
    qreal m_tallestPair = 0;
    QVector<Mark> m_marks;
    int m_pageCount = 1;
    int m_recomposed = 0;
    bool m_waiting = false;
    int m_shaped = 0; //!< mientras espera, cuántos párrafos ya tienen forma
    QSizeF m_size;
};
