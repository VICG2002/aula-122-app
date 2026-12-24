#pragma once

#include "document/work_time.h"

#include <QMap>
#include <QWidget>

/**
 * La pestaña Tiempo de Estadísticas, pintada a mano (como la película):
 *  - cuatro cifras grandes (esta sesión, hoy, 7 días, desde siempre) con su barra
 *    escribiendo / pensando;
 *  - la racha y cuándo se escribe (día de la semana y hora), contando todos los proyectos;
 *  - los últimos 30 días, una barra apilada por día;
 *  - el calendario de las últimas 26 semanas (más oscuro = más tiempo);
 *  - dónde se trabajó: cada documento, versión, ficha y el corcho, con su barra, en el periodo
 *    que se elija (hoy, 7 días, 30 días, todo).
 * Pasar el cursor da las cifras exactas.
 */
class TimeView : public QWidget
{
    Q_OBJECT

public:
    /** Cómo se llama un lugar y a qué grupo va (Documentos, Personajes, Locaciones, Corcho…). */
    struct Place {
        QString name;
        QString group;
    };

    explicit TimeView(QWidget* _parent = nullptr);

    void setData(const QVector<WorkTime::Day>& _days, const WorkTime::Time& _session,
                 const QMap<QString, WorkTime::Time>& _sessionPlaces, const QMap<QString, Place>& _names);
    /** La racha y la costumbre, con los días de todos los proyectos. */
    void setHabits(const WorkTime::Habits& _habits);

    QSize sizeHint() const override;
    int heightForWidth(int _width) const override;
    bool hasHeightForWidth() const override { return true; }

protected:
    void paintEvent(QPaintEvent* _event) override;
    void mouseMoveEvent(QMouseEvent* _event) override;
    void mousePressEvent(QMouseEvent* _event) override;
    void leaveEvent(QEvent* _event) override;
    void showEvent(QShowEvent* _event) override;

private:
    struct Hit {
        QRectF rect;
        QString text;
        int range = -1; //!< un botón del periodo
        QDate date; //!< un día: su globo se escribe al señalarlo (pedirle la fecha a macOS cuesta 0,15 ms)
        WorkTime::Time time;
        bool withYear = false;
    };
    struct Row {
        QString key;
        Place place;
        WorkTime::Time time;
    };
    static QString tip(const Hit& _hit);
    QVector<Row> rows() const;
    int layoutHeight(int _width) const;
    int habitsHeight(int _width) const;
    void paintHabits(QPainter& _painter, qreal _width, qreal& _y);
    WorkTime::Habits m_habits;

    QVector<WorkTime::Day> m_days;
    WorkTime::Time m_session;
    QMap<QString, WorkTime::Time> m_sessionPlaces;
    QMap<QString, Place> m_names;
    int m_range = 2; //!< 0 esta sesión, 1 hoy, 2 7 días, 3 30 días, 4 todo
    QVector<Hit> m_hits;
    int m_hover = -1;
};
