#pragma once

#include <QDate>
#include <QMap>
#include <QString>
#include <QVector>

/**
 * El tiempo de trabajo en un proyecto, como el de Final Draft: cuánto se estuvo escribiendo y
 * cuánto pensando. Lo mide el editor segundo a segundo con reglas fijas:
 *
 *  - escribiendo: el texto cambió hace menos de kWritingSeconds;
 *  - pensando: el proyecto está al frente y hubo actividad (teclear, mover el cursor, abrir
 *    algo) hace menos de kIdleSeconds, pero no se está tecleando;
 *  - más de kIdleSeconds sin actividad, o Aula en segundo plano: no cuenta.
 *
 * Se guarda por día en <proyecto>/.aula/tiempo.json (Obsidian no muestra carpetas con punto),
 * con el desglose por lugar (desde el 20-dic): cada documento o versión por su archivo, cada ficha
 * por el suyo (personajes/ROLÁN.md), y «corcho», «proyecto» y «estadisticas».
 *   { "2026-12-08": { "escribiendo": 1830, "pensando": 2410,
 *                     "lugares": { "texto.md": { "escribiendo": 1800, "pensando": 2000 },
 *                                  "corcho": { "escribiendo": 30, "pensando": 410 } } } }
 * Los días de antes no tienen «lugares»: su tiempo queda sin desglose. Desde el 22-dic, también a qué
 * hora fue («horas», de 0 a 23, con la misma forma); los de antes no la tienen y no se inventa.
 */
namespace WorkTime {

constexpr int kWritingSeconds = 5;
constexpr int kIdleSeconds = 5 * 60;

/** Los lugares que no son un archivo. */
constexpr auto kCork = "corcho";
constexpr auto kProject = "proyecto";
constexpr auto kStatistics = "estadisticas";

struct Time {
    int writing = 0;  //!< segundos
    int thinking = 0; //!< segundos
    int total() const { return writing + thinking; }
};

struct Day {
    QDate date;
    int writing = 0;  //!< segundos
    int thinking = 0; //!< segundos
    QMap<QString, Time> places; //!< por lugar (vacío en los días de antes del desglose)
    QMap<int, Time> hours; //!< por hora del día (vacío en los días de antes)
};

QString filePath(const QString& _projectPath);
/** Los días con tiempo, del más viejo al más nuevo. */
QVector<Day> load(const QString& _projectPath);
/** Suma segundos al día _date (lee, suma y escribe de una vez). */
bool add(const QString& _projectPath, const QDate& _date, int _writing, int _thinking,
         QString* _error = nullptr);
/** Suma segundos por lugar al día _date (los totales del día, también). */
bool add(const QString& _projectPath, const QDate& _date, const QMap<QString, Time>& _places,
         QString* _error = nullptr);
/** Lo mismo, y a qué hora del día fue. */
bool add(const QString& _projectPath, const QDate& _date, const QMap<QString, Time>& _places,
         const QMap<int, Time>& _hours, QString* _error = nullptr);
/** Los días de varios proyectos, sumados por fecha. */
QVector<Day> merge(const QVector<QVector<Day>>& _projects);

/** Un día cuenta para la racha si se escribió al menos esto. */
constexpr int kWritingDaySeconds = 60;
constexpr int kHabitWeeks = 12; //!< cuánto se mira para la tendencia

/** Las partes del día en que se puede escribir. */
enum class DayPart { EarlyMorning, Morning, Afternoon, Night }; // de 0 a 6, a 12, a 19, a 24
DayPart partOf(int _hour);

/** Cómo escribe quien usa Aula: la racha y la costumbre. Reglas fijas, sobre los días de load() o merge(). */
struct Habits {
    int streak = 0; //!< días seguidos escribiendo, hasta hoy (o ayer, si hoy todavía no)
    bool today = false; //!< ¿hoy ya se escribió?
    int longest = 0;
    QDate longestEnd;
    int recent = 0, previous = 0; //!< segundos escribiendo: las últimas 4 semanas y las 4 de antes
    bool comparable = false; //!< hay datos desde antes de esas 8 semanas
    int weekday[7] = {}; //!< promedio de segundos escribiendo cada día de la semana (0, lunes)
    int hour[24] = {}; //!< segundos escribiendo a cada hora
    int daysWithWriting = 0; //!< en las semanas que se miran
    int daysWithHours = 0;
    QDate hoursSince; //!< desde cuándo se anota la hora
    int bestWeekday = -1; //!< -1 si aún no hay datos bastantes
    bool partKnown = false;
    DayPart bestPart = DayPart::Morning;
    int bestPartShare = 0; //!< qué parte de lo escrito, en %
};
Habits habits(const QVector<Day>& _days, const QDate& _today);

/** "2 h 05 min", "12 min", "40 s". */
QString format(int _seconds);

} // namespace WorkTime
