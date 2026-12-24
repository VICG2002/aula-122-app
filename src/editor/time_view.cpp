#include "time_view.h"

#include "theme/fit_text.h"
#include "theme/glass.h"
#include "theme/theme.h"

#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

constexpr int kTileHeight = 112;
constexpr int kBarsHeight = 150;
constexpr int kCell = 15;
constexpr int kCellGap = 3;
constexpr int kWeeks = 26;
constexpr int kRowHeight = 30;
constexpr int kMaxRows = 24;
constexpr int kSectionGap = 44;
constexpr int kStreakHeight = 104;
constexpr int kHabitChart = 170;
constexpr int kTwoCharts = 640; //!< con menos ancho, una gráfica bajo la otra

/** Escribiendo y pensando: los dos primeros colores de la paleta de las gráficas (validada). */
struct Colors {
    QColor writing, thinking, text, muted, grid, lane, surface;
};

Colors colors()
{
    const bool dark = (!Glass::settings().light);
    const auto& c = Glass::palette();
    Colors result;
    result.writing = dark ? QColor("#338ced") : QColor("#257de0");
    result.thinking = dark ? QColor("#00a888") : QColor("#00b894");
    result.text = c.onBackground;
    result.muted = Theme::between(c.onBackground, c.background);
    result.grid = Theme::nearby(c.background);
    result.lane = dark ? c.background.lighter(125) : c.background.darker(106);
    result.surface = c.background;
    return result;
}

void fillMark(QPainter& _painter, const QRectF& _rect, const QColor& _color, qreal _radius = 3)
{
    if (_rect.width() <= 0.5 || _rect.height() <= 0.5) {
        return;
    }
    QPainterPath path;
    const qreal radius = std::min({ _radius, _rect.width() / 2, _rect.height() / 2 });
    path.addRoundedRect(_rect, radius, radius);
    _painter.fillPath(path, _color);
}

/** _a con un _amount (0 a 1) de _b encima: los pasos de un solo color del calendario. */
QColor mix(const QColor& _b, const QColor& _a, qreal _amount)
{
    return QColor::fromRgbF(_a.redF() + (_b.redF() - _a.redF()) * _amount,
                            _a.greenF() + (_b.greenF() - _a.greenF()) * _amount,
                            _a.blueF() + (_b.blueF() - _a.blueF()) * _amount);
}

QFont textFont(qreal _pixels, int _weight = QFont::Normal)
{
    QFont result = Theme::font(Theme::FontRole::Body1);
    result.setPixelSize(qRound(_pixels));
    result.setWeight(QFont::Weight(_weight));
    return result;
}

/** «2 h 05», «12 min»: corto, para las cifras grandes y los ejes. */
QString shortTime(int _seconds)
{
    if (_seconds < 60) {
        return QObject::tr("%1 s").arg(_seconds);
    }
    const int minutes = _seconds / 60;
    if (minutes < 60) {
        return QObject::tr("%1 min").arg(minutes);
    }
    return QObject::tr("%1 h %2").arg(minutes / 60).arg(minutes % 60, 2, 10, QChar('0'));
}

QString detail(const WorkTime::Time& _time)
{
    return QObject::tr("%1 en total\n%2 escribiendo\n%3 pensando")
        .arg(WorkTime::format(_time.total()), WorkTime::format(_time.writing), WorkTime::format(_time.thinking));
}

const QStringList& rangeNames()
{
    static const QStringList names = { QObject::tr("Esta sesión"), QObject::tr("Hoy"), QObject::tr("7 días"),
                                       QObject::tr("30 días"), QObject::tr("Todo") };
    return names;
}

const QStringList& groupOrder()
{
    static const QStringList order = { QObject::tr("Documentos"), QObject::tr("Personajes"), QObject::tr("Locaciones"),
                                       QObject::tr("Corcho"), QObject::tr("Proyecto"), QObject::tr("Otros") };
    return order;
}

} // namespace

TimeView::TimeView(QWidget* _parent)
    : QWidget(_parent)
{
    setMouseTracking(true);
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

void TimeView::setData(const QVector<WorkTime::Day>& _days, const WorkTime::Time& _session,
                       const QMap<QString, WorkTime::Time>& _sessionPlaces, const QMap<QString, Place>& _names)
{
    m_days = _days;
    m_session = _session;
    m_sessionPlaces = _sessionPlaces;
    m_names = _names;
    updateGeometry();
    update();
}

QVector<TimeView::Row> TimeView::rows() const
{
    QMap<QString, WorkTime::Time> sum;
    int untracked = 0;
    int untrackedWriting = 0;
    if (m_range == 0) {
        sum = m_sessionPlaces;
    } else {
        const QDate today = QDate::currentDate();
        const QDate from = m_range == 1 ? today : m_range == 2 ? today.addDays(-6) : m_range == 3 ? today.addDays(-29)
                                                                                                    : QDate();
        for (const auto& day : m_days) {
            if (from.isValid() && day.date < from) {
                continue;
            }
            int placed = 0;
            int placedWriting = 0;
            for (auto it = day.places.cbegin(); it != day.places.cend(); ++it) {
                sum[it.key()].writing += it.value().writing;
                sum[it.key()].thinking += it.value().thinking;
                placed += it.value().total();
                placedWriting += it.value().writing;
            }
            untracked += qMax(0, day.writing + day.thinking - placed);
            untrackedWriting += qMax(0, day.writing - placedWriting);
        }
    }
    // Mirar esta pantalla también cuenta: su renglón está desde el principio. Si no, salía al segundo de abrirla y la
    // hoja crecía a la vista.
    if (m_names.contains(WorkTime::kStatistics)) {
        sum[WorkTime::kStatistics];
    }
    QVector<Row> result;
    for (auto it = sum.cbegin(); it != sum.cend(); ++it) {
        if (it.value().total() <= 0 && it.key() != QLatin1String(WorkTime::kStatistics)) {
            continue;
        }
        Place place = m_names.value(it.key());
        if (place.name.isEmpty()) {
            // Un documento o ficha que ya no está en la lista (quitado, renombrado).
            const QString key = it.key();
            place.name = key.section('/', -1).section('.', 0, -2);
            if (place.name.isEmpty()) {
                place.name = key;
            }
            place.group = key.startsWith("personajes/") ? QObject::tr("Personajes")
                : key.startsWith("locaciones/")         ? QObject::tr("Locaciones")
                : key.endsWith(".md")                   ? QObject::tr("Documentos")
                                                        : QObject::tr("Otros");
        }
        result.append({ it.key(), place, it.value() });
    }
    if (untracked >= 60) {
        result.append({ QString(), { QObject::tr("Sin desglose (antes del 20 de diciembre)"), QObject::tr("Otros") },
                        { untrackedWriting, untracked - untrackedWriting } });
    }
    // Por grupo y, dentro, de más a menos.
    std::stable_sort(result.begin(), result.end(), [](const Row& _a, const Row& _b) {
        const int ga = groupOrder().indexOf(_a.place.group);
        const int gb = groupOrder().indexOf(_b.place.group);
        if (ga != gb) {
            return (ga < 0 ? 99 : ga) < (gb < 0 ? 99 : gb);
        }
        return _a.time.total() > _b.time.total();
    });
    return result;
}

int TimeView::layoutHeight(int _width) const
{
    const auto list = rows();
    QStringList groups;
    for (const auto& row : list) {
        if (!groups.contains(row.place.group)) {
            groups.append(row.place.group);
        }
    }
    const int shown = std::min<int>(int(list.size()), kMaxRows);
    return 26 + kTileHeight + 18                                   // leyenda y cifras
        + habitsHeight(_width)                                     // racha y costumbre
        + kSectionGap + 24 + kBarsHeight + 26                      // 30 días
        + kSectionGap + 24 + 18 + 7 * (kCell + kCellGap) + 10      // calendario
        + kSectionGap + 24 + 40 + groups.size() * 30 + std::max(1, shown) * kRowHeight + 20; // dónde
}

QSize TimeView::sizeHint() const
{
    return { 800, layoutHeight(800) };
}

int TimeView::heightForWidth(int _width) const
{
    return layoutHeight(_width);
}

void TimeView::setHabits(const WorkTime::Habits& _habits)
{
    m_habits = _habits;
    updateGeometry();
    update();
}

int TimeView::habitsHeight(int _width) const
{
    const int charts = _width - 20 < kTwoCharts ? 2 * kHabitChart + 26 : kHabitChart;
    return kSectionGap + 24 + 18 + kStreakHeight + kSectionGap + 24 + 30 + charts;
}

void TimeView::paintHabits(QPainter& _painter, qreal _width, qreal& _y)
{
    QPainter& p = _painter;
    const Colors k = colors();
    const auto& h = m_habits;
    const auto title = [&](const QString& _title, const QString& _note) {
        p.setPen(k.text);
        p.setFont(textFont(17, QFont::Medium));
        p.drawText(QRectF(0, _y, _width, 24), Qt::AlignLeft | Qt::AlignVCenter, _title);
        const qreal used = p.fontMetrics().horizontalAdvance(_title) + 20;
        p.setPen(k.muted);
        p.setFont(textFont(13));
        p.drawText(QRectF(used, _y, _width - used, 24), Qt::AlignRight | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(_note, Qt::ElideRight, int(_width - used)));
        _y += 24;
    };
    const auto days = [](int _n) { return _n == 1 ? tr("1 día") : tr("%1 días").arg(_n); };

    // La racha: la de ahora, la más larga y cómo van las últimas cuatro semanas.
    _y += kSectionGap;
    title(tr("Racha"), tr("Contando todos tus proyectos"));
    _y += 18;
    {
        struct Tile {
            QString label, value, note;
        };
        const int change = h.previous > 0 ? qRound(100.0 * (h.recent - h.previous) / h.previous) : 0;
        const QList<Tile> tiles = {
            { tr("Días seguidos escribiendo"), days(h.streak),
              h.today ? tr("Hoy ya escribiste") : h.streak > 0 ? tr("Hoy todavía no: sigue viva hasta la medianoche")
                                                               : tr("Empieza con un minuto de escritura") },
            { tr("La más larga"), days(h.longest),
              h.longest > 0 && h.longest == h.streak ? tr("Es la de ahora")
                  : h.longest > 0 ? tr("Terminó el %1").arg(QLocale().toString(h.longestEnd, "d MMM yyyy")) : QString() },
            { tr("Escribiendo en 4 semanas"), shortTime(h.recent),
              !h.comparable        ? tr("Aún no hay con qué comparar")
                  : h.previous <= 0 ? tr("Nada en las 4 anteriores")
                  : change == 0     ? tr("Igual que en las 4 anteriores")
                                    : (change > 0 ? tr("%1 % más que en las 4 anteriores")
                                                  : tr("%1 % menos que en las 4 anteriores")).arg(std::abs(change)) },
        };
        const qreal gap = 14, tileW = (_width - gap * 2) / 3;
        for (int i = 0; i < tiles.size(); ++i) {
            const QRectF tile(i * (tileW + gap), _y, tileW, kStreakHeight);
            const auto& t = tiles.at(i);
            fillMark(p, tile, k.lane, 10);
            p.setPen(k.muted);
            p.setFont(fittedFont(textFont(13), t.label, tileW - 28, 10));
            p.drawText(tile.adjusted(16, 12, -12, 0), Qt::AlignLeft | Qt::AlignTop, t.label);
            p.setPen(k.text);
            p.setFont(fittedFont(textFont(32, QFont::Medium), t.value, tileW - 28));
            p.drawText(tile.adjusted(16, 32, -12, 0), Qt::AlignLeft | Qt::AlignTop, t.value);
            p.setPen(k.muted);
            p.setFont(fittedFont(textFont(12), t.note, tileW - 28, 9));
            p.drawText(tile.adjusted(16, 0, -12, -12), Qt::AlignLeft | Qt::AlignBottom,
                       p.fontMetrics().elidedText(t.note, Qt::ElideRight, int(tileW - 28)));
            m_hits.append({ tile, t.label + "\n" + t.value + "\n" + t.note });
        }
        _y += kStreakHeight;
    }

    // Cuándo: la conclusión en una frase y, debajo, de dónde sale.
    _y += kSectionGap;
    title(tr("Cuándo escribes"), tr("Últimas %1 semanas").arg(WorkTime::kHabitWeeks));
    const QStringList weekdays = { tr("lunes"), tr("martes"), tr("miércoles"), tr("jueves"),
                                   tr("viernes"), tr("sábado"), tr("domingo") };
    const QStringList plurals = { tr("lunes"), tr("martes"), tr("miércoles"), tr("jueves"),
                                  tr("viernes"), tr("sábados"), tr("domingos") };
    const QStringList parts = { tr("de madrugada"), tr("en la mañana"), tr("en la tarde"), tr("en la noche") };
    QString sentence;
    if (h.partKnown && h.bestWeekday >= 0) {
        sentence = tr("Escribes más %1 (%2 % de lo escrito), y tu mejor día son los %3.")
                       .arg(parts.at(int(h.bestPart))).arg(h.bestPartShare).arg(plurals.at(h.bestWeekday));
    } else if (h.partKnown) {
        sentence = tr("Escribes más %1 (%2 % de lo escrito).").arg(parts.at(int(h.bestPart))).arg(h.bestPartShare);
    } else if (h.bestWeekday >= 0) {
        sentence = tr("Tu mejor día son los %1. Para saber si escribes de mañana o de noche faltan unos días.")
                       .arg(plurals.at(h.bestWeekday));
    } else {
        sentence = tr("Todavía son pocos días para ver una costumbre.");
    }
    p.setPen(k.text);
    p.setFont(fittedFont(textFont(14), sentence, _width, 11));
    p.drawText(QRectF(0, _y, _width, 30), Qt::AlignLeft | Qt::AlignVCenter, sentence);
    _y += 30;

    // Un solo color; lo más alto, entero, y lo demás más tenue: el ojo va a la costumbre.
    const auto chart = [&](const QRectF& _area, const QString& _title, const QVector<int>& _values,
                           const std::function<QString(int)>& _axis, const std::function<QString(int)>& _tip) {
        p.setPen(k.muted);
        p.setFont(textFont(13));
        p.drawText(QRectF(_area.left(), _area.top(), _area.width(), 20), Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(_title, Qt::ElideRight, int(_area.width())));
        const QRectF plot(_area.left(), _area.top() + 30, _area.width(), _area.height() - 30 - 22);
        const int maximum = std::max(1, *std::max_element(_values.cbegin(), _values.cend()));
        const qreal slot = plot.width() / _values.size(), barW = std::min<qreal>(34, slot - 3);
        p.setPen(QPen(k.grid, 1));
        p.drawLine(plot.bottomLeft(), plot.bottomRight());
        p.setFont(textFont(11));
        for (int i = 0; i < _values.size(); ++i) {
            const qreal x = plot.left() + i * slot;
            const qreal height = plot.height() * _values.at(i) / maximum;
            const bool best = _values.at(i) == maximum && _values.at(i) > 0;
            const QRectF hit(x, plot.top(), slot, plot.height() + 22);
            if (m_hover == m_hits.size()) {
                p.fillRect(QRectF(x, plot.top(), slot, plot.height()), QColor(127, 127, 127, 28));
            }
            fillMark(p, QRectF(x + (slot - barW) / 2, plot.bottom() - height, barW, height),
                     best ? k.writing : mix(k.writing, k.lane, 0.5), 4);
            m_hits.append({ hit, _tip(i) });
            if (const QString label = _axis(i); !label.isEmpty()) {
                p.setPen(best ? k.text : k.muted);
                p.drawText(QRectF(x - 40, plot.bottom() + 4, slot + 80, 18), Qt::AlignCenter, label);
            }
        }
    };
    const bool stacked = _width < kTwoCharts;
    const qreal gap = 40, half = stacked ? _width : (_width - gap) * 0.4;
    const QStringList shorts = { tr("lun"), tr("mar"), tr("mié"), tr("jue"), tr("vie"), tr("sáb"), tr("dom") };
    chart(QRectF(0, _y, half, kHabitChart), tr("Escribiendo por día de la semana, en promedio"),
          QVector<int>(h.weekday, h.weekday + 7), [&](int _i) { return shorts.at(_i); },
          [&](int _i) { return tr("%1\n%2 escribiendo, en promedio").arg(weekdays.at(_i), WorkTime::format(h.weekday[_i])); });
    const auto clock = [](int _hour) {
        const int twelve = _hour % 12 == 0 ? 12 : _hour % 12;
        return _hour % 24 < 12 ? tr("%1 a. m.").arg(twelve) : tr("%1 p. m.").arg(twelve);
    };
    const QRectF second(stacked ? 0 : half + gap, stacked ? _y + kHabitChart + 26 : _y, stacked ? _width : _width - half - gap, kHabitChart);
    const QString since = h.hoursSince.isValid() ? tr("Por hora (se mide desde el %1)").arg(QLocale().toString(h.hoursSince, "d MMM"))
                                                 : tr("Por hora (se empieza a medir desde ahora)");
    chart(second, since, QVector<int>(h.hour, h.hour + 24),
          [&](int _i) { return _i % 6 == 0 ? clock(_i) : QString(); },
          [&](int _i) { return tr("De %1 a %2\n%3 escribiendo").arg(clock(_i), clock(_i + 1), WorkTime::format(h.hour[_i])); });
    _y += stacked ? 2 * kHabitChart + 26 : kHabitChart;
}

void TimeView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colors k = colors();
    m_hits.clear();
    const qreal w = width() - 20; // la barra de desplazamiento no tapa nada
    qreal y = 0;

    // Totales.
    const QDate today = QDate::currentDate();
    WorkTime::Time todayTime, week, month, all;
    QMap<QDate, WorkTime::Time> byDate;
    for (const auto& day : m_days) {
        const WorkTime::Time t{ day.writing, day.thinking };
        byDate[day.date].writing += t.writing;
        byDate[day.date].thinking += t.thinking;
        all.writing += t.writing;
        all.thinking += t.thinking;
        if (day.date == today) {
            todayTime.writing += t.writing;
            todayTime.thinking += t.thinking;
        }
        if (day.date > today.addDays(-7)) {
            week.writing += t.writing;
            week.thinking += t.thinking;
        }
        if (day.date > today.addDays(-30)) {
            month.writing += t.writing;
            month.thinking += t.thinking;
        }
    }

    const auto sectionTitle = [&](const QString& _title, const QString& _note = {}) {
        p.setPen(k.text);
        p.setFont(textFont(17, QFont::Medium));
        p.drawText(QRectF(0, y, w, 24), Qt::AlignLeft | Qt::AlignVCenter, _title);
        if (!_note.isEmpty()) {
            p.setPen(k.muted);
            p.setFont(textFont(13));
            p.drawText(QRectF(0, y, w, 24), Qt::AlignRight | Qt::AlignVCenter, _note);
        }
        y += 24;
    };

    // Leyenda (dos series: escribiendo y pensando), arriba de todo.
    {
        p.setFont(textFont(13));
        qreal x = 0;
        const QList<QPair<QColor, QString>> legend
            = { { k.writing, tr("Escribiendo") }, { k.thinking, tr("Pensando: el proyecto al frente, sin teclear") } };
        for (const auto& [color, name] : legend) {
            fillMark(p, QRectF(x, y + 7, 12, 12), color, 3);
            p.setPen(k.muted);
            const qreal tw = p.fontMetrics().horizontalAdvance(name);
            p.drawText(QRectF(x + 18, y, tw + 2, 26), Qt::AlignLeft | Qt::AlignVCenter, name);
            x += 18 + tw + 26;
        }
        y += 26;
    }

    // Cuatro cifras grandes.
    {
        const QList<QPair<QString, WorkTime::Time>> tiles
            = { { tr("Esta sesión"), m_session },
                { tr("Hoy"), todayTime },
                { tr("Últimos 7 días"), week },
                { m_days.isEmpty() ? tr("Desde siempre")
                                   : tr("Desde el %1").arg(QLocale().toString(m_days.first().date, "d MMM yyyy")),
                  all } };
        const qreal gap = 14;
        const qreal tileW = (w - gap * 3) / 4;
        for (int i = 0; i < tiles.size(); ++i) {
            const QRectF tile(i * (tileW + gap), y + 10, tileW, kTileHeight);
            fillMark(p, tile, k.lane, 10);
            const auto& [label, time] = tiles.at(i);
            p.setPen(k.muted);
            p.setFont(fittedFont(textFont(13), label, tileW - 28, 10));
            p.drawText(tile.adjusted(16, 12, -12, 0), Qt::AlignLeft | Qt::AlignTop, label);
            p.setPen(k.text);
            p.setFont(fittedFont(textFont(32, QFont::Medium), shortTime(time.total()), tileW - 28));
            p.drawText(tile.adjusted(16, 32, -12, 0), Qt::AlignLeft | Qt::AlignTop, shortTime(time.total()));
            // La barra: cuánto fue escribir y cuánto pensar.
            const QRectF bar(tile.left() + 16, tile.bottom() - 34, tile.width() - 32, 6);
            fillMark(p, bar, k.grid, 3);
            if (time.total() > 0) {
                const qreal split = bar.width() * time.writing / time.total();
                fillMark(p, QRectF(bar.left(), bar.top(), split, bar.height()), k.writing, 3);
                fillMark(p, QRectF(bar.left() + split + (split > 0 ? 2 : 0), bar.top(),
                                   bar.width() - split - (split > 0 ? 2 : 0), bar.height()),
                         k.thinking, 3);
            }
            p.setPen(k.muted);
            p.setFont(textFont(12));
            p.drawText(QRectF(bar.left(), bar.bottom() + 6, bar.width() + 12, 16), Qt::AlignLeft | Qt::AlignVCenter,
                       time.total() > 0 ? tr("%1 % escribiendo").arg(qRound(100.0 * time.writing / time.total()))
                                        : tr("sin tiempo"));
            m_hits.append({ tile, label + "\n" + detail(time) });
        }
        y += kTileHeight + 18;
    }

    paintHabits(p, w, y);

    // Los últimos 30 días.
    {
        y += kSectionGap;
        sectionTitle(tr("Los últimos 30 días"), tr("En 30 días: %1").arg(WorkTime::format(month.total())));
        const QRectF plot(44, y + 6, w - 44, kBarsHeight - 6);
        int maximum = 0;
        for (int i = 0; i < 30; ++i) {
            maximum = std::max(maximum, byDate.value(today.addDays(-i)).total());
        }
        // Un eje que termina en una cifra redonda.
        const QList<int> steps = { 5 * 60, 15 * 60, 30 * 60, 3600, 2 * 3600, 3 * 3600, 4 * 3600, 6 * 3600, 8 * 3600, 12 * 3600, 24 * 3600 };
        int top = steps.last();
        for (int step : steps) {
            if (step >= maximum) {
                top = step;
                break;
            }
        }
        p.setFont(textFont(11));
        for (int g = 0; g <= 2; ++g) {
            const qreal gy = plot.bottom() - plot.height() * g / 2.0;
            p.setPen(QPen(k.grid, 1));
            p.drawLine(QPointF(plot.left(), gy), QPointF(plot.right(), gy));
            p.setPen(k.muted);
            p.drawText(QRectF(0, gy - 8, 38, 16), Qt::AlignRight | Qt::AlignVCenter, shortTime(top * g / 2));
        }
        const qreal slot = plot.width() / 30;
        const qreal barW = std::max<qreal>(2, slot - 4);
        for (int i = 0; i < 30; ++i) {
            const QDate date = today.addDays(-29 + i);
            const WorkTime::Time t = byDate.value(date);
            const qreal x = plot.left() + i * slot + (slot - barW) / 2;
            const qreal hw = plot.height() * t.writing / top;
            const qreal ht = plot.height() * t.thinking / top;
            fillMark(p, QRectF(x, plot.bottom() - hw, barW, hw), k.writing, 3);
            fillMark(p, QRectF(x, plot.bottom() - hw - ht - (hw > 0 && ht > 0 ? 2 : 0), barW, ht), k.thinking, 3);
            const QRectF hit(plot.left() + i * slot, plot.top(), slot, plot.height() + 20);
            m_hits.append({ hit, QString(), -1, date, t });
            if (m_hover == m_hits.size() - 1) {
                p.fillRect(QRectF(hit.left(), plot.top(), hit.width(), plot.height()), QColor(127, 127, 127, 28));
            }
            if (i % 7 == 1 || i == 29) {
                p.setPen(k.muted);
                p.drawText(QRectF(x - 30, plot.bottom() + 4, barW + 60, 18), Qt::AlignCenter,
                           i == 29 ? tr("hoy") : QLocale().toString(date, "d MMM"));
            }
        }
        y += kBarsHeight + 26;
    }

    // El calendario: 26 semanas, un cuadro por día.
    {
        y += kSectionGap;
        int days = 0;
        for (auto it = byDate.cbegin(); it != byDate.cend(); ++it) {
            days += it.key() > today.addDays(-kWeeks * 7) && it.value().total() > 0;
        }
        sectionTitle(tr("Medio año"), tr("%1 días con trabajo").arg(days));
        // Cuatro niveles de un solo color, de claro a oscuro, por cuartiles de los días con tiempo.
        QVector<int> totals;
        for (auto it = byDate.cbegin(); it != byDate.cend(); ++it) {
            if (it.value().total() > 0) {
                totals.append(it.value().total());
            }
        }
        std::sort(totals.begin(), totals.end());
        const auto quantile = [&](qreal _q) { return totals.isEmpty() ? 1 : totals.at(int(_q * (totals.size() - 1))); };
        const int q1 = quantile(0.25), q2 = quantile(0.5), q3 = quantile(0.75);
        const auto level = [&](int _seconds) -> QColor {
            if (_seconds <= 0) {
                return k.lane;
            }
            const qreal amount = _seconds <= q1 ? 0.3 : _seconds <= q2 ? 0.55 : _seconds <= q3 ? 0.78 : 1.0;
            return mix(k.writing, k.lane, amount);
        };
        const QDate lastMonday = today.addDays(1 - today.dayOfWeek());
        const QDate start = lastMonday.addDays(-7 * (kWeeks - 1));
        const qreal left = 44;
        const qreal step = std::min<qreal>(kCell + kCellGap, (w - left) / kWeeks);
        const qreal cell = step - kCellGap;
        p.setFont(textFont(11));
        const QStringList weekdays = { tr("L"), QString(), tr("Mi"), QString(), tr("V"), QString(), tr("D") };
        for (int d = 0; d < 7; ++d) {
            p.setPen(k.muted);
            p.drawText(QRectF(0, y + 18 + d * step, 34, cell), Qt::AlignRight | Qt::AlignVCenter, weekdays.at(d));
        }
        int lastMonth = -1;
        for (int week = 0; week < kWeeks; ++week) {
            const QDate monday = start.addDays(week * 7);
            if (monday.month() != lastMonth) {
                lastMonth = monday.month();
                p.setPen(k.muted);
                p.drawText(QRectF(left + week * step, y, 60, 16), Qt::AlignLeft | Qt::AlignVCenter,
                           QLocale().toString(monday, "MMM"));
            }
            for (int d = 0; d < 7; ++d) {
                const QDate date = monday.addDays(d);
                if (date > today) {
                    continue;
                }
                const QRectF box(left + week * step, y + 18 + d * step, cell, cell);
                const WorkTime::Time t = byDate.value(date);
                fillMark(p, box, level(t.total()), 3);
                if (date == today) {
                    p.setPen(QPen(k.text, 1.2));
                    p.setBrush(Qt::NoBrush);
                    p.drawRoundedRect(box.adjusted(-1, -1, 1, 1), 3, 3);
                }
                m_hits.append({ box, QString(), -1, date, t, true });
            }
        }
        // La escala.
        const qreal scaleX = left + kWeeks * step + 18;
        if (scaleX + 120 < w) {
            p.setPen(k.muted);
            p.drawText(QRectF(scaleX, y + 18, 120, 16), Qt::AlignLeft | Qt::AlignVCenter, tr("menos"));
            for (int i = 0; i < 5; ++i) {
                fillMark(p, QRectF(scaleX + i * (cell + 3), y + 38, cell, cell),
                         i == 0 ? k.lane : mix(k.writing, k.lane, QList<qreal>{ 0, 0.3, 0.55, 0.78, 1.0 }.at(i)), 3);
            }
            p.drawText(QRectF(scaleX, y + 40 + cell, 120, 16), Qt::AlignLeft | Qt::AlignVCenter, tr("más"));
        }
        y += 18 + 7 * (kCell + kCellGap) + 10;
    }

    // Dónde: cada documento, versión, ficha y el corcho.
    {
        y += kSectionGap;
        sectionTitle(tr("Dónde"));
        // El periodo, en una fila de botones.
        p.setFont(textFont(13));
        qreal x = 0;
        for (int i = 0; i < rangeNames().size(); ++i) {
            const QString& name = rangeNames().at(i);
            const qreal bw = p.fontMetrics().horizontalAdvance(name) + 28;
            const QRectF chip(x, y + 8, bw, 28);
            if (i == m_range) {
                fillMark(p, chip, Glass::palette().accent, 14);
                p.setPen(Glass::palette().onAccent);
            } else {
                p.setPen(QPen(k.grid, 1));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(chip.adjusted(0.5, 0.5, -0.5, -0.5), 14, 14);
                p.setPen(k.muted);
            }
            p.drawText(chip, Qt::AlignCenter, name);
            m_hits.append({ chip, QString(), i });
            x += bw + 8;
        }
        y += 40;
        const auto list = rows();
        int maximum = 1;
        for (const auto& row : list) {
            maximum = std::max(maximum, row.time.total());
        }
        if (list.isEmpty()) {
            p.setPen(k.muted);
            p.setFont(textFont(14));
            p.drawText(QRectF(0, y, w, kRowHeight), Qt::AlignLeft | Qt::AlignVCenter, tr("Todavía no hay tiempo aquí."));
            return;
        }
        const qreal nameW = std::min<qreal>(280, w * 0.32);
        const qreal valueW = 90;
        const qreal barLeft = nameW + 16;
        const qreal barMax = w - barLeft - valueW - 12;
        QString group;
        for (int i = 0; i < list.size() && i < kMaxRows; ++i) {
            const auto& row = list.at(i);
            if (row.place.group != group) {
                group = row.place.group;
                p.setPen(k.muted);
                QFont caps = textFont(11, QFont::Medium);
                caps.setCapitalization(QFont::AllUppercase);
                caps.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
                p.setFont(caps);
                p.drawText(QRectF(0, y + 8, w, 22), Qt::AlignLeft | Qt::AlignBottom, group);
                y += 30;
            }
            const QRectF line(0, y, w, kRowHeight);
            if (m_hover == m_hits.size()) {
                fillMark(p, line.adjusted(-8, 1, 8, -1), QColor(127, 127, 127, 24), 6);
            }
            p.setPen(k.text);
            p.setFont(textFont(14));
            p.drawText(QRectF(0, y, nameW, kRowHeight), Qt::AlignLeft | Qt::AlignVCenter,
                       p.fontMetrics().elidedText(row.place.name, Qt::ElideMiddle, int(nameW)));
            const qreal total = barMax * row.time.total() / maximum;
            const qreal ww = total * row.time.writing / std::max(1, row.time.total());
            const QRectF bar(barLeft, y + 9, total, kRowHeight - 18);
            fillMark(p, QRectF(bar.left(), bar.top(), ww, bar.height()), k.writing, 3);
            const qreal gap = ww > 0 && row.time.thinking > 0 ? 2 : 0;
            fillMark(p, QRectF(bar.left() + ww + gap, bar.top(), total - ww - gap, bar.height()), k.thinking, 3);
            p.setPen(k.muted);
            p.setFont(textFont(13));
            p.drawText(QRectF(barLeft + total + 8, y, valueW + barMax - total, kRowHeight), Qt::AlignLeft | Qt::AlignVCenter,
                       shortTime(row.time.total()));
            m_hits.append({ line, row.place.name + "\n" + detail(row.time) });
            y += kRowHeight;
        }
        if (list.size() > kMaxRows) {
            p.setPen(k.muted);
            p.setFont(textFont(13));
            p.drawText(QRectF(0, y, w, kRowHeight), Qt::AlignLeft | Qt::AlignVCenter,
                       tr("y %1 lugares más").arg(list.size() - kMaxRows));
        }
    }
}

QString TimeView::tip(const Hit& _hit)
{
    if (!_hit.date.isValid()) {
        return _hit.text;
    }
    return QLocale().toString(_hit.date, _hit.withYear ? "dddd d 'de' MMMM yyyy" : "dddd d 'de' MMMM") + "\n" + detail(_hit.time);
}

void TimeView::mouseMoveEvent(QMouseEvent* _event)
{
    int hover = -1;
    for (int i = 0; i < m_hits.size(); ++i) {
        if (m_hits.at(i).rect.contains(_event->position())) {
            hover = i;
            break;
        }
    }
    setCursor(hover >= 0 && m_hits.at(hover).range >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (hover != m_hover) {
        m_hover = hover;
        update();
        const QString text = hover >= 0 ? tip(m_hits.at(hover)) : QString();
        if (!text.isEmpty()) {
            QToolTip::showText(_event->globalPosition().toPoint(), text, this);
        } else {
            QToolTip::hideText();
        }
    }
}

void TimeView::mousePressEvent(QMouseEvent* _event)
{
    for (const auto& hit : std::as_const(m_hits)) {
        if (hit.range >= 0 && hit.rect.contains(_event->position())) {
            m_range = hit.range;
            updateGeometry();
            update();
            return;
        }
    }
}

void TimeView::showEvent(QShowEvent* _event)
{
    QWidget::showEvent(_event);
    // Escondida, Qt no le dice a la hoja que cambió de alto: se quedaba con el de antes y crecía un segundo después.
    updateGeometry();
}

void TimeView::leaveEvent(QEvent*)
{
    m_hover = -1;
    QToolTip::hideText();
    update();
}
