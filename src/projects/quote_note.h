#pragma once

#include "mat_paper.h"

#include <QMutex>

#include <memory>

/**
 * Una ficha de cartulina en el tapete de la pantalla de proyectos con una frase sobre la escritura y su
 * autor. Las frases son las de STARC en su idioma (`resources/frases.json`); cambia cada vez que se
 * vuelve aquí.
 *
 * Era un post-it; el autor (21-dic) la pidió en una flash card para que la letra fuera más grande. Mide
 * 15,2 × 10,2 cm o, si la frase no cabe, 20,3 × 12,7. En Courier New (la frase en itálicas, el autor en
 * negritas), sentada en los renglones y con textura de tinta de máquina.
 */
class QuoteNote : public MatPaper
{
    Q_OBJECT

public:
    QuoteNote();

    /** Pone otra frase (nunca la misma dos veces seguidas). */
    void nextQuote();
    QString quote() const { return m_quote; }
    QString author() const { return m_author; }
    QSizeF sizeCm() const override { return m_size; }
    /** El alto de la letra, en cm. */
    qreal fontCm() const { return m_fontPixels / 100.0; }

protected:
    Renderer renderer(qreal _scale) const override;
    StandIn nearby(qreal _scale) const override;
    QRectF lookRect() const override;
    QPainterPath outline() const override;
    QColor baseColor() const override;

private:
    /** Elige el tamaño de la ficha y de la letra para la frase de ahora. */
    void layoutText();

    QString m_quote;
    QString m_author;
    int m_index = -1;
    QStringList m_lines; //!< la frase, ya partida
    QSizeF m_size { 15.24, 10.16 };
    int m_fontPixels = 64;
    /** La de cerca, hecha por adelantado sin prisa: es la que se enseña al acercarse mientras llega la exacta. */
    struct Close {
        QMutex mutex;
        QImage look;
    };
    std::shared_ptr<Close> m_close = std::make_shared<Close>();
    bool m_closeAsked = false;
    int m_step = 1; //!< cada cuántos renglones va uno escrito
};
