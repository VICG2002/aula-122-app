#pragma once

#include "mat_paper.h"
#include "project_contents.h"

/**
 * Un proyecto en el tapete: una carpeta con su póster sujeto con un clip, su nombre en un sello y su
 * descripción en una tarjeta (`FolderArt`). Un clic la elige, doble clic abre el proyecto; el menú,
 * con el clic derecho o en los tres puntos que salen al pasar el ratón.
 */
class ProjectFolderItem : public MatPaper
{
    Q_OBJECT

public:
    explicit ProjectFolderItem(const QString& _path);

    QString path() const { return m_path; }
    QSizeF sizeCm() const override;

    /** Vuelve a leer el proyecto (en otro hilo); la carpeta solo se rehace si algo cambió. */
    void refresh();
    /** Si todavía se está leyendo. */
    /** Ya se leyó: se sabe en qué va y cuánto mide. */
    bool known() const { return m_loaded; }
    bool reading() const { return m_reading; }
    const ProjectContents& contents() const { return m_contents; }

    /** El color del cartón (inválido = el de siempre, manila o crema). */
    void setColor(const QColor& _color);
    QColor color() const;

signals:
    /** Pasó de carpeta a binder (o al revés): mide otra cosa. */
    void resized();
    void openRequested(const QString& _path);
    void removeRequested(const QString& _path);
    void trashRequested(const QString& _path);

protected:
    Renderer renderer(qreal _scale) const override;
    StandIn nearby(qreal _scale) const override;
    QRectF lookRect() const override;
    QPainterPath outline() const override;
    QColor baseColor() const override { return color(); }
    bool waiting() const override { return !m_loaded; }
    void paintOver(QPainter* _painter) override;
    void hoverEnterEvent(QGraphicsSceneHoverEvent* _event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* _event) override;
    void contextMenuEvent(QGraphicsSceneContextMenuEvent* _event) override;

private:
    void showMenu(const QPoint& _globalPos);

    QString m_path;
    ProjectContents m_contents;
    bool m_reading = false;
    bool m_loaded = false; //!< ya se leyó al menos una vez
    ProjectContents m_aheadOf; //!< de qué se dejaron dibujadas las medidas de más cerca
    QColor m_aheadColor;
    QColor m_color;
};
