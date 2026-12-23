#pragma once

#include "document/work_time.h"

#include "document/statistics.h"
#include "time_view.h"

#include <QWidget>

#include <functional>

class QButtonGroup;
class QBoxLayout;
class QComboBox;
class QLabel;
class QStackedWidget;
class QTableWidget;
class QVBoxLayout;

/**
 * El panel de estadísticas del guion: primero la película a la vista (FilmView) y luego los
 * informes de STARC en tablas: escenas, locaciones, reparto y texto. Se elige la versión; los números se calculan con la página ya compuesta en el
 * formato estándar (una página, un minuto).
 */
class StatisticsPage : public QWidget
{
    Q_OBJECT

public:
    explicit StatisticsPage(QWidget* _parent = nullptr);

    struct Version {
        QString file;
        QString label;
    };
    using Compute = std::function<Statistics::Report(const QString& _file)>;

    /** Las versiones a elegir (la de _current seleccionada) y cómo calcular cada una. */
    void setVersions(const QVector<Version>& _versions, const QString& _current,
                     const Compute& _compute);
    /** Vuelve a calcular la versión elegida (tras escribir en ella). */
    void refresh();
    using Place = TimeView::Place;
    /** La pestaña «Tiempo»: los días con tiempo (del más viejo al más nuevo), esta sesión, y
     *  cómo se llama cada lugar (documento, ficha, corcho). */
    void setHabits(const WorkTime::Habits& _habits);
    void setWorkTime(const QVector<WorkTime::Day>& _days, int _sessionWriting, int _sessionThinking,
                     const QMap<QString, WorkTime::Time>& _sessionPlaces = {},
                     const QMap<QString, Place>& _names = {});

signals:
    /** Doble clic en una escena: ir a ella. */
    void sceneActivated(const QString& _file, int _sceneNumber);

protected:
    void resizeEvent(QResizeEvent* _event) override;
    /** Cada tabla reparte su ancho cuando cambia. */
    bool eventFilter(QObject* _object, QEvent* _event) override;

private:
    void applyTheme();
    void show(const Statistics::Report& _report);
    QTableWidget* makeTable(const QStringList& _headers, const QStringList& _brief = {});

    QVector<Version> m_versions;
    Compute m_compute;
    QString m_file;

    QWidget* m_card = nullptr;
    QLabel* m_heading = nullptr;
    QComboBox* m_version = nullptr;
    QList<QWidget*> m_tabs;
    QButtonGroup* m_tabGroup = nullptr;
    QStackedWidget* m_stack = nullptr;
    QBoxLayout* m_header = nullptr;
    class FilmView* m_film = nullptr;
    QLabel* m_summary = nullptr;
    QWidget* m_figures = nullptr;
    TimeView* m_time = nullptr;
    QTableWidget* m_blocks = nullptr;
    QTableWidget* m_scenes = nullptr;
    QTableWidget* m_locations = nullptr;
    QTableWidget* m_cast = nullptr;
};
