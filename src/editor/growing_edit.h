#pragma once

#include <QAbstractTextDocumentLayout>
#include <QScrollBar>
#include <QWheelEvent>

#include <cmath>
#include <QEvent>
#include <QPlainTextEdit>
#include <QTextBlock>

/**
 * Un cuadro de texto que mide lo que tiene escrito y crece (o se encoge) para que todo quepa,
 * sin barra de desplazamiento: las fichas y la logline.
 *
 * Se mide de verdad, renglón por renglón ya acomodados al ancho, y se le suma el marco que le
 * ponen la hoja de estilo y el sistema (lo que sobra entre el cuadro y su área de texto). Antes
 * se calculaba con «renglones × alto de letra + un margen a ojo», y con letras de otro tamaño
 * o párrafos largos el cuadro quedaba corto o largo.
 */
class GrowingEdit : public QPlainTextEdit
{
public:
    explicit GrowingEdit(int _minimumLines = 1, QWidget* _parent = nullptr)
        : QPlainTextEdit(_parent)
        , m_minimumLines(_minimumLines)
    {
        setTabChangesFocus(true);
        document()->setDocumentMargin(0); // el aire lo pone el campo
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
                this, [this] { fit(); });
    }

    void fit()
    {
        qreal content = 0;
        for (auto block = document()->begin(); block.isValid(); block = block.next()) {
            content += blockBoundingRect(block).height();
        }
        const qreal line = fontMetrics().lineSpacing();
        content = std::max(content, line * m_minimumLines);
        // El marco: borde y relleno de la hoja de estilo, y los márgenes del área de texto.
        const int chrome = std::max(0, height() - viewport()->height());
        const int wanted = int(std::ceil(content + 2 * document()->documentMargin())) + chrome;
        if (wanted != height()) {
            setFixedHeight(wanted);
        }
        // Lo de arriba siempre a la vista: el cuadro ya es tan alto como su texto.
        if (verticalScrollBar()->value() != 0) {
            verticalScrollBar()->setValue(0);
        }
    }

protected:
    void resizeEvent(QResizeEvent* _event) override
    {
        QPlainTextEdit::resizeEvent(_event);
        fit();
    }

    bool event(QEvent* _event) override
    {
        const bool result = QPlainTextEdit::event(_event);
        // Al aplicar la hoja de estilo o el tipo de letra cambia el marco: se vuelve a medir.
        if (_event->type() == QEvent::StyleChange || _event->type() == QEvent::FontChange
            || _event->type() == QEvent::Polish || _event->type() == QEvent::Show) {
            fit();
        }
        return result;
    }

    /** La rueda o el trackpad mueven la ficha entera, no el cuadro (que no se desplaza). */
    void wheelEvent(QWheelEvent* _event) override
    {
        _event->ignore();
    }

private:
    int m_minimumLines = 1;
};
