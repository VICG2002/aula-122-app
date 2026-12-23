#include "work_time.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QObject>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace WorkTime {

namespace {
constexpr auto kWriting = "escribiendo";
constexpr auto kThinking = "pensando";
constexpr auto kPlaces = "lugares";
constexpr auto kHours = "horas";

/** _ok es falso si el archivo está pero no se pudo leer o no se entiende. */
QJsonObject read(const QString& _projectPath, bool* _ok = nullptr)
{
    QFile file(filePath(_projectPath));
    const bool exists = file.exists();
    if (!file.open(QIODevice::ReadOnly)) {
        if (_ok) {
            *_ok = !exists;
        }
        return {};
    }
    const auto json = QJsonDocument::fromJson(file.readAll());
    if (_ok) {
        *_ok = json.isObject();
    }
    return json.object();
}
} // namespace

QString filePath(const QString& _projectPath)
{
    return QDir(_projectPath).filePath(".aula/tiempo.json");
}

QVector<Day> load(const QString& _projectPath)
{
    QVector<Day> days;
    const QJsonObject root = read(_projectPath);
    for (auto it = root.begin(); it != root.end(); ++it) {
        const QDate date = QDate::fromString(it.key(), Qt::ISODate);
        if (!date.isValid()) {
            continue;
        }
        const QJsonObject day = it.value().toObject();
        Day entry{ date, day.value(kWriting).toInt(), day.value(kThinking).toInt(), {}, {} };
        const QJsonObject places = day.value(kPlaces).toObject();
        for (auto place = places.begin(); place != places.end(); ++place) {
            const QJsonObject time = place.value().toObject();
            entry.places.insert(place.key(), { time.value(kWriting).toInt(), time.value(kThinking).toInt() });
        }
        const QJsonObject hours = day.value(kHours).toObject();
        for (auto hour = hours.begin(); hour != hours.end(); ++hour) {
            bool ok = false;
            const int h = hour.key().toInt(&ok);
            if (ok && h >= 0 && h < 24) {
                const QJsonObject time = hour.value().toObject();
                entry.hours.insert(h, { time.value(kWriting).toInt(), time.value(kThinking).toInt() });
            }
        }
        days.append(entry);
    }
    std::sort(days.begin(), days.end(),
              [](const Day& _a, const Day& _b) { return _a.date < _b.date; });
    return days;
}

bool add(const QString& _projectPath, const QDate& _date, int _writing, int _thinking,
         QString* _error)
{
    return add(_projectPath, _date, QMap<QString, Time>{ { QString(), { _writing, _thinking } } }, _error);
}

bool add(const QString& _projectPath, const QDate& _date, const QMap<QString, Time>& _places,
         QString* _error)
{
    return add(_projectPath, _date, _places, QMap<int, Time>{}, _error);
}

bool add(const QString& _projectPath, const QDate& _date, const QMap<QString, Time>& _places,
         const QMap<int, Time>& _hours, QString* _error)
{
    int _writing = 0;
    int _thinking = 0;
    for (const Time& time : _places) {
        _writing += qMax(0, time.writing);
        _thinking += qMax(0, time.thinking);
    }
    if (_writing <= 0 && _thinking <= 0) {
        return true;
    }
    // Puede venir de otro hilo (archivo en iCloud): leer y escribir, de uno en uno.
    static QMutex mutex;
    const QMutexLocker lock(&mutex);
    bool ok = true;
    QJsonObject root = read(_projectPath, &ok);
    if (!ok) {
        // Escribir ahora dejaría solo el día de hoy: se intenta después.
        if (_error) {
            *_error = QObject::tr("No se pudo leer %1.").arg(filePath(_projectPath));
        }
        return false;
    }
    const QString key = _date.toString(Qt::ISODate);
    QJsonObject day = root.value(key).toObject();
    day.insert(kWriting, day.value(kWriting).toInt() + qMax(0, _writing));
    day.insert(kThinking, day.value(kThinking).toInt() + qMax(0, _thinking));
    // El desglose (un lugar vacío es tiempo sin lugar: solo cuenta en el total).
    QJsonObject places = day.value(kPlaces).toObject();
    for (auto it = _places.cbegin(); it != _places.cend(); ++it) {
        if (it.key().isEmpty() || it.value().total() <= 0) {
            continue;
        }
        QJsonObject time = places.value(it.key()).toObject();
        time.insert(kWriting, time.value(kWriting).toInt() + qMax(0, it.value().writing));
        time.insert(kThinking, time.value(kThinking).toInt() + qMax(0, it.value().thinking));
        places.insert(it.key(), time);
    }
    if (!places.isEmpty()) {
        day.insert(kPlaces, places);
    }
    QJsonObject hours = day.value(kHours).toObject();
    for (auto it = _hours.cbegin(); it != _hours.cend(); ++it) {
        if (it.key() < 0 || it.key() > 23 || it.value().total() <= 0) {
            continue;
        }
        const QString hour = QString::number(it.key());
        QJsonObject time = hours.value(hour).toObject();
        time.insert(kWriting, time.value(kWriting).toInt() + qMax(0, it.value().writing));
        time.insert(kThinking, time.value(kThinking).toInt() + qMax(0, it.value().thinking));
        hours.insert(hour, time);
    }
    if (!hours.isEmpty()) {
        day.insert(kHours, hours);
    }
    root.insert(key, day);

    QDir().mkpath(QDir(_projectPath).filePath(".aula"));
    QSaveFile file(filePath(_projectPath));
    if (!file.open(QIODevice::WriteOnly)
        || file.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
        if (_error) {
            *_error = file.errorString();
        }
        return false;
    }
    return true;
}

QVector<Day> merge(const QVector<QVector<Day>>& _projects)
{
    QMap<QDate, Day> all;
    for (const auto& project : _projects) {
        for (const auto& day : project) {
            Day& sum = all[day.date];
            sum.date = day.date;
            sum.writing += day.writing;
            sum.thinking += day.thinking;
            for (auto it = day.hours.cbegin(); it != day.hours.cend(); ++it) {
                sum.hours[it.key()].writing += it.value().writing;
                sum.hours[it.key()].thinking += it.value().thinking;
            }
        }
    }
    return all.values();
}

DayPart partOf(int _hour)
{
    return _hour < 6 ? DayPart::EarlyMorning : _hour < 12 ? DayPart::Morning : _hour < 19 ? DayPart::Afternoon : DayPart::Night;
}

Habits habits(const QVector<Day>& _days, const QDate& _today)
{
    Habits result;
    QMap<QDate, int> written; // solo los días que cuentan
    QDate first;
    for (const auto& day : _days) {
        if (day.date > _today) {
            continue; // un reloj adelantado no hace racha
        }
        if (!first.isValid() || day.date < first) {
            first = day.date;
        }
        if (day.writing >= kWritingDaySeconds) {
            written[day.date] += day.writing;
        }
    }
    result.today = written.contains(_today);
    for (QDate date = result.today ? _today : _today.addDays(-1); written.contains(date); date = date.addDays(-1)) {
        ++result.streak;
    }
    int run = 0;
    QDate last;
    for (auto it = written.cbegin(); it != written.cend(); ++it) {
        run = last.isValid() && last.addDays(1) == it.key() ? run + 1 : 1;
        last = it.key();
        if (run >= result.longest) {
            result.longest = run;
            result.longestEnd = last;
        }
    }
    if (!first.isValid()) {
        return result;
    }
    result.comparable = first <= _today.addDays(-55);
    // Desde que hay datos, sin contar días en que Aula aún no medía.
    const QDate from = std::max(first, _today.addDays(1 - 7 * kHabitWeeks));
    int times[7] = {};
    qint64 sum[7] = {};
    for (QDate date = from; date <= _today; date = date.addDays(1)) {
        ++times[date.dayOfWeek() - 1];
    }
    qint64 part[4] = {}, withHour = 0;
    for (const auto& day : _days) {
        if (day.date > _today) {
            continue;
        }
        const qint64 ago = day.date.daysTo(_today);
        if (ago < 28) {
            result.recent += day.writing;
        } else if (ago < 56) {
            result.previous += day.writing;
        }
        if (!day.hours.isEmpty() && (!result.hoursSince.isValid() || day.date < result.hoursSince)) {
            result.hoursSince = day.date;
        }
        if (day.date < from) {
            continue;
        }
        sum[day.date.dayOfWeek() - 1] += day.writing;
        result.daysWithWriting += day.writing >= kWritingDaySeconds;
        int hourly = 0;
        for (auto it = day.hours.cbegin(); it != day.hours.cend(); ++it) {
            result.hour[it.key()] += it.value().writing;
            part[int(partOf(it.key()))] += it.value().writing;
            hourly += it.value().writing;
        }
        withHour += hourly;
        result.daysWithHours += hourly >= kWritingDaySeconds;
    }
    for (int i = 0; i < 7; ++i) {
        result.weekday[i] = times[i] ? int(sum[i] / times[i]) : 0;
    }
    // Con menos de dos semanas o cinco días escritos, un «escribes los martes» sería casualidad.
    if (from.daysTo(_today) >= 13 && result.daysWithWriting >= 5) {
        result.bestWeekday = int(std::max_element(result.weekday, result.weekday + 7) - result.weekday);
    }
    if (result.daysWithHours >= 5 && withHour >= 30 * 60) {
        const auto best = std::max_element(part, part + 4);
        result.partKnown = true;
        result.bestPart = DayPart(best - part);
        result.bestPartShare = int(std::lround(100.0 * *best / withHour));
    }
    return result;
}

QString format(int _seconds)
{
    if (_seconds < 60) {
        return QObject::tr("%1 s").arg(_seconds);
    }
    const int minutes = _seconds / 60;
    if (minutes < 60) {
        return QObject::tr("%1 min").arg(minutes);
    }
    return QObject::tr("%1 h %2 min").arg(minutes / 60).arg(minutes % 60, 2, 10, QChar('0'));
}

} // namespace WorkTime
