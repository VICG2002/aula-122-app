#pragma once

#include "project_contents.h"

#include <QWidget>

class QGridLayout;
class QLabel;

/**
 * Los niveles de las carpetas, explicados (Ajustes › Carpetas; el autor, 21-dic): una carpeta por nivel.
 * Se ven hasta la más alta que se haya desbloqueado; las que faltan son su pura silueta con un candado.
 * Lo desbloqueado se recuerda (`Preferences::folderLevel`): quitar un proyecto no lo vuelve a cerrar.
 */
class LevelGallery : public QWidget
{
    Q_OBJECT

public:
    explicit LevelGallery(QWidget* _parent = nullptr);
    /** Cuántas carpetas por fila caben en _width (Ajustes lo dice al acomodarse). */
    void setRoom(int _width);
    /** Cuánto se tarda en juntar _points trabajando _hours al día, 5 días a la semana: «3 semanas», «1.4 años». */
    static QString timeFor(int _points, int _hours);
    /** Una hora de trabajo: una hoja de guion (50) y el tiempo dedicado (unos 25). En prosa y poema da lo mismo: valen más y toman más. */
    static constexpr int kPointsPerHour = 75;

private:
    /** Lee los proyectos en otro hilo: el que va más adelante dice qué está desbloqueado. */
    void place();
    void readProjects();
    void show(const QVector<ProjectContents>& _projects);
    void fillTimes(const ProjectContents& _project);
    /** De qué proyecto se ve el camino. */
    void choose(int _index);

    QVector<ProjectContents> m_projects; //!< del más avanzado al que menos
    class QComboBox* m_choice = nullptr;
    class LevelProgress* m_bar = nullptr;
    QLabel* m_progress = nullptr;
    QGridLayout* m_grid = nullptr;
    QLabel* m_timesTitle = nullptr;
    class TimesCard* m_times = nullptr;
    int m_columns = 0;
    QVector<class LevelCard*> m_cards;
};
