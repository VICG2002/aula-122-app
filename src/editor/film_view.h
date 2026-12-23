#pragma once

#include "document/statistics.h"

#include <QWidget>

/**
 * La película a la vista, de principio a fin en un solo renglón: el ancho de cada escena es su duración; el
 * color, el momento del día; los dos renglones de abajo, si es interior, exterior o ambos. Donde hay una transición, los bloques se
 * separan. Debajo, en las mismas columnas, quién está en cada escena.
 * Al pasar el cursor, una lupa abre las escenas de alrededor sin que nada se salga del renglón; un clic abre la escena.
 */
class FilmView : public QWidget
{
    Q_OBJECT

public:
    explicit FilmView(QWidget* _parent = nullptr);

    void setReport(const Statistics::Report& _report);

    QSize sizeHint() const override;
    int heightForWidth(int _width) const override;
    bool hasHeightForWidth() const override { return true; }

signals:
    void sceneClicked(int _sceneNumber);

protected:
    bool event(QEvent* _event) override;
    void paintEvent(QPaintEvent* _event) override;
    void mouseMoveEvent(QMouseEvent* _event) override;
    void mousePressEvent(QMouseEvent* _event) override;
    void leaveEvent(QEvent* _event) override;

private:
    /** Dónde va cada cosa, según el ancho. */
    struct Layout {
        qreal left = 0;
        qreal strip = 0, stripHeight = 0;
        qreal where = 0; //!< interior y exterior
        qreal axis = 0;
        qreal keys = 0; //!< la leyenda
        qreal lanes = 0;
        int height = 0;
    };
    Layout layoutFor(int _width) const;
    /** De minutos de película a su lugar en el renglón, con la lupa puesta. */
    qreal xOf(qreal _pages, const Layout& _layout) const;
    /** La escena bajo el cursor (-1 si no hay). La lupa no mueve lo que está bajo el cursor. */
    int sceneAt(const QPointF& _point, int* _lane = nullptr) const;
    QString countAt(const QPointF& _point) const;
    void setLens(bool _on);
    void paintStrip(QPainter& _painter, const Layout& _layout) const;
    void paintBalloon(QPainter& _painter, const Layout& _layout) const;

    Statistics::Report m_report;
    QVector<Statistics::Character> m_cast; //!< los que más escenas tienen, de más a menos
    QVector<qreal> m_starts;               //!< dónde empieza cada escena, en páginas
    qreal m_total = 0;
    int m_hover = -1;    //!< escena bajo el cursor
    int m_hoverLane = -1; //!< personaje bajo el cursor
    class SteadyAnimation* m_lensMove = nullptr;
    qreal m_lens = 0;    //!< de 0 (sin lupa) a 1
    qreal m_lensX = 0;   //!< dónde está el cursor
};
