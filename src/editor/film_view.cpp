#include "film_view.h"

#include "theme/fit_text.h"
#include "theme/glass.h"
#include "theme/steady_animation.h"
#include "theme/theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QHelpEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace {

constexpr int kTileHeight = 84;
constexpr int kNarrow = 640;       // de aquí para abajo, la ventana es chica
constexpr int kWhereTop = 8;      // los renglones de interior y exterior, bajo la tira
constexpr int kWhereRow = 17;
constexpr int kWhereHeight = 13;
constexpr int kKeyRow = 24;        // un renglón de la leyenda
constexpr qreal kLensPower = 4.2;  // cuánto abre la lupa
constexpr int kLaneHeight = 24;
constexpr int kLabelWidth = 118;
constexpr int kMaxLanes = 12;

/** La paleta de las gráficas (pasos validados para fondo claro y oscuro). */
struct Colors {
    std::array<QColor, Statistics::kMoments> moments; //!< por Statistics::Moment
    QColor bar, text, muted, grid, lane;
    QColor where; //!< interior y exterior: un tono neutro, que el color solo diga la hora del día
};

/** Tinta sobre un color de la gráfica: la que se lea mejor. */
QColor inkOn(const QColor& _color)
{
    return qGray(_color.rgb()) > 125 ? QColor(20, 20, 20, 215) : QColor(255, 255, 255, 235);
}

QColor mixed(const QColor& _color, const QColor& _with, qreal _how)
{
    const auto blend = [_how](int _a, int _b) { return int(std::lround(_a + (_b - _a) * _how)); };
    return { blend(_color.red(), _with.red()), blend(_color.green(), _with.green()), blend(_color.blue(), _with.blue()) };
}

enum class Where { None, Interior, Exterior, Both };

Where whereOf(const QString& _intro)
{
    return _intro.isEmpty() ? Where::None
        : _intro.contains('/') ? Where::Both
        : _intro.startsWith("INT") ? Where::Interior
                                   : Where::Exterior;
}

/** Los momentos del día que hay en la película, en su orden. */
QVector<Statistics::Moment> momentsOf(const Statistics::Report& _report)
{
    using Statistics::Moment;
    QVector<Moment> result;
    for (const Moment moment : { Moment::Dawn, Moment::Morning, Moment::Day, Moment::Afternoon, Moment::Dusk,
                                 Moment::Night, Moment::Unknown }) {
        if (std::any_of(_report.scenes.begin(), _report.scenes.end(),
                        [&](const auto& _scene) { return _scene.moment == moment; })) {
            result.append(moment);
        }
    }
    return result;
}

/** Acomoda la leyenda en los renglones que haga falta; devuelve cuántos fueron. */
int keyRows(const QStringList& _names, const QFont& _font, qreal _room,
            const std::function<void(int, const QPointF&)>& _place = {})
{
    const QFontMetricsF metrics(_font);
    qreal x = 0;
    int row = 0;
    for (int i = 0; i < _names.size(); ++i) {
        const qreal w = 29 + metrics.horizontalAdvance(_names.at(i));
        if (x > 0 && x + w > _room) {
            x = 0;
            ++row;
        }
        if (_place) {
            _place(i, { x, qreal(row * kKeyRow) });
        }
        x += w + 18;
    }
    return row + 1;
}

QStringList momentNames(const Statistics::Report& _report)
{
    QStringList names;
    for (const auto moment : momentsOf(_report)) {
        names.append(Statistics::momentName(moment));
    }
    return names;
}

Colors colors()
{
    const bool dark = (!Glass::settings().light);
    const auto& c = Glass::palette();
    Colors result;
    using Statistics::Moment;
    const auto set = [&](Moment _moment, const char* _dark, const char* _light) {
        result.moments[size_t(_moment)] = QColor(dark ? _dark : _light);
    };
    // Comprobados con el validador de la skill dataviz: se distinguen todos entre sí, también con daltonismo.
    set(Moment::Dawn, "#7f5cd6", "#8b5cf0");
    set(Moment::Morning, "#0f8f6c", "#35bda5");
    set(Moment::Day, "#cb9318", "#d99b00");
    set(Moment::Afternoon, "#b9500f", "#b04a10");
    set(Moment::Dusk, "#ec6a98", "#e0588c");
    set(Moment::Night, "#3f9ae6", "#0b5fa8");
    set(Moment::Unknown, "#6b6b6b", "#b5b5b5");
    result.bar = dark ? QColor("#338ced") : QColor("#257de0");
    result.text = c.onBackground;
    result.muted = Theme::between(c.onBackground, c.background);
    result.grid = Theme::nearby(c.background);
    result.lane = dark ? c.background.lighter(118) : c.background.darker(104);
    result.where = QColor(dark ? "#dfe5f0" : "#3d4656");
    return result;
}

QString clock(qreal _pages)
{
    return Statistics::duration(_pages);
}

/** Rectángulo con las puntas redondeadas solo si cabe. */
void fillMark(QPainter& _painter, const QRectF& _rect, const QColor& _color, qreal _radius = 3)
{
    if (_rect.width() <= 0 || _rect.height() <= 0) {
        return;
    }
    QPainterPath path;
    const qreal radius = std::min({ _radius, _rect.width() / 2, _rect.height() / 2 });
    path.addRoundedRect(_rect, radius, radius);
    _painter.fillPath(path, _color);
}

} // namespace

FilmView::FilmView(QWidget* _parent)
    : QWidget(_parent)
{
    setMouseTracking(true);
    m_lensMove = new SteadyAnimation(this);
    m_lensMove->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_lensMove, &QVariantAnimation::valueChanged, this, [this](const QVariant& _value) {
        m_lens = _value.toReal();
        update();
    });
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

void FilmView::setReport(const Statistics::Report& _report)
{
    m_report = _report;
    m_lensMove->stop();
    m_lens = 0;
    m_hover = m_hoverLane = -1;
    m_starts.clear();
    m_total = 0;
    for (const auto& scene : m_report.scenes) {
        m_starts.append(m_total);
        m_total += std::max<qreal>(0, scene.length);
    }
    m_cast.clear();
    for (const auto& character : m_report.characters) {
        if (character.totalScenes() > 0) {
            m_cast.append(character);
        }
    }
    std::stable_sort(m_cast.begin(), m_cast.end(), [](const auto& _a, const auto& _b) {
        return _a.totalScenes() > _b.totalScenes();
    });
    m_cast.resize(std::min<qsizetype>(m_cast.size(), kMaxLanes));
    updateGeometry();
    update();
}

FilmView::Layout FilmView::layoutFor(int _width) const
{
    const bool narrow = _width < kNarrow;
    Layout result;
    result.left = narrow ? 92 : kLabelWidth;
    result.strip = kTileHeight + 40 + 38;
    result.stripHeight = narrow ? 60 : 72;
    result.where = result.strip + result.stripHeight + kWhereTop;
    result.axis = result.where + 2 * kWhereRow + 4;
    result.keys = result.axis + 28;
    const int rows = keyRows(momentNames(m_report), Theme::font(Theme::FontRole::Caption),
                             narrow ? _width : _width - result.left);
    result.lanes = result.keys + rows * kKeyRow + 26 + 34;
    result.height = int(std::ceil(result.lanes)) + int(m_cast.size()) * kLaneHeight + 100; // y cabe el globo del último
    return result;
}

QSize FilmView::sizeHint() const
{
    return { 800, layoutFor(800).height };
}

int FilmView::heightForWidth(int _width) const
{
    return layoutFor(_width).height;
}

qreal FilmView::xOf(qreal _pages, const Layout& _layout) const
{
    const qreal span = width() - _layout.left;
    const qreal plain = span * _pages / m_total;
    if (m_lens <= 0) {
        return _layout.left + plain;
    }
    // Una campana alrededor del cursor. Cada lado se reparte por su cuenta: el principio, el final y lo que
    // está bajo el cursor no se mueven nunca; solo se abre lo de alrededor.
    const qreal at = std::clamp<qreal>(m_lensX - _layout.left, 0, span);
    const qreal center = m_total * at / span;
    const qreal wide = m_total / 31;
    const auto grown = [&](qreal _distance) {
        return _distance + m_lens * kLensPower * wide * std::sqrt(M_PI) / 2 * std::erf(_distance / wide);
    };
    if (_pages < center) {
        return _layout.left + at * (1 - grown(center - _pages) / grown(center));
    }
    return center >= m_total
        ? _layout.left + span
        : _layout.left + at + (span - at) * grown(_pages - center) / grown(m_total - center);
}

int FilmView::sceneAt(const QPointF& _point, int* _lane) const
{
    if (m_total <= 0 || _point.x() < 0) {
        return -1;
    }
    const Layout layout = layoutFor(width());
    if (_point.x() < layout.left || _point.x() > width()) {
        return -1;
    }
    const bool strip = _point.y() >= layout.strip && _point.y() < layout.axis;
    const int lane = int(std::floor((_point.y() - layout.lanes) / kLaneHeight));
    if (!strip && (lane < 0 || lane >= m_cast.size())) {
        return -1;
    }
    if (_lane) {
        *_lane = strip ? -1 : lane;
    }
    const qreal pages = m_total * (_point.x() - layout.left) / (width() - layout.left);
    const int scene = int(std::upper_bound(m_starts.begin(), m_starts.end(), pages) - m_starts.begin()) - 1;
    return std::clamp(scene, 0, int(m_starts.size()) - 1);
}

void FilmView::setLens(bool _on)
{
    const qreal end = _on ? 1 : 0;
    if ((m_lensMove->state() == QAbstractAnimation::Running ? m_lensMove->endValue().toReal() : m_lens) == end) {
        return;
    }
    m_lensMove->stop();
    m_lensMove->setStartValue(m_lens);
    m_lensMove->setEndValue(end);
    m_lensMove->setDuration(_on ? 180 : 220);
    m_lensMove->start();
}

/** Los bloques: las escenas entre una transición y la siguiente van pegadas; la transición es el aire. */
void FilmView::paintStrip(QPainter& _painter, const Layout& _layout) const
{
    const Colors k = colors();
    const QFont small = Theme::font(Theme::FontRole::Caption);
    const QFontMetricsF metrics(small);
    QFont figures = small; // los números de escena, sin aire entre cifras: caben en más bloques
    figures.setLetterSpacing(QFont::AbsoluteSpacing, 0);
    const QFontMetricsF figure(figures);
    _painter.setFont(figures);
    const int count = int(m_report.scenes.size());
    const auto end = [&](int _i) { return _i + 1 < count ? m_starts.at(_i + 1) : m_total; };
    for (int first = 0; first < count;) {
        int next = first + 1;
        while (next < count && m_report.scenes.at(next).transition.isEmpty()) {
            ++next;
        }
        const qreal from = xOf(m_starts.at(first), _layout) + (first > 0 ? 1 : 0);
        const qreal to = xOf(end(next - 1), _layout) - (next < count ? 1 : 0);
        const QRectF block(from, _layout.strip, std::max<qreal>(1.5, to - from), _layout.stripHeight);
        const qreal radius = std::min<qreal>(8, block.width() / 2.4);
        QPainterPath shape;
        shape.addRoundedRect(block, radius, radius);
        for (int i = first; i < next; ++i) {
            const auto& scene = m_report.scenes.at(i);
            const qreal a = std::max(block.left(), xOf(m_starts.at(i), _layout));
            const QRectF rect(a, block.top(), std::max<qreal>(0.5, std::min(block.right(), xOf(end(i), _layout)) - a),
                              block.height());
            const QColor color = k.moments[size_t(scene.moment)];
            QLinearGradient light(rect.topLeft(), rect.bottomLeft());
            light.setColorAt(0, mixed(color, Qt::white, 0.10));
            light.setColorAt(0.45, color);
            light.setColorAt(1, mixed(color, Qt::black, 0.09));
            _painter.save();
            _painter.setClipRect(rect);
            _painter.fillPath(shape, light);
            _painter.restore();
            if (i > first && rect.width() > 1.5) {
                // Cerca de la esquina redonda, el hilo se acorta para no asomarse.
                const qreal in = std::clamp<qreal>(std::min(rect.left() - block.left(), block.right() - rect.left()), 0, radius);
                const qreal off = radius - std::sqrt(radius * radius - (radius - in) * (radius - in));
                _painter.fillRect(QRectF(rect.left() - 0.5, rect.top() + off, 1, rect.height() - 2 * off), QColor(10, 14, 24, 115));
            }
            const QString number = QString::number(scene.number);
            const qreal room = figure.horizontalAdvance(number);
            if (rect.width() >= room + 3) {
                _painter.setPen(inkOn(color));
                _painter.drawText(QPointF(rect.left() + std::min<qreal>(5, (rect.width() - room) / 2), rect.bottom() - 8),
                                  number);
            }
        }
        // El canto del vidrio: un filo de luz arriba.
        _painter.save();
        _painter.setClipRect(QRectF(block.left(), block.top(), block.width(), radius + 1));
        _painter.setPen(QPen(QColor(255, 255, 255, 80), 1));
        _painter.drawPath(shape.translated(0, 0.5));
        _painter.restore();
        first = next;
    }
    if (m_hover >= 0) {
        const qreal a = xOf(m_starts.at(m_hover), _layout), b = xOf(end(m_hover), _layout);
        const QRectF ring(a, _layout.strip, std::max<qreal>(3, b - a), _layout.stripHeight);
        const qreal radius = std::min<qreal>(6, ring.width() / 2.4);
        _painter.setPen(QPen(Glass::settings().light ? k.text : QColor(Qt::white), 2));
        _painter.setBrush(Qt::NoBrush);
        _painter.drawRoundedRect(ring, radius, radius);
    }

    // Dónde pasa cada escena: un renglón para interior y otro para exterior; si es en los dos, se marca en los dos.
    const bool narrow = width() < kNarrow;
    for (int row = 0; row < 2; ++row) {
        const qreal top = _layout.where + row * kWhereRow;
        const QString name = row == 0 ? tr("Interior") : tr("Exterior");
        _painter.setFont(narrow ? small : Theme::font(Theme::FontRole::Body2));
        _painter.setPen(k.text);
        _painter.drawText(QRectF(0, top - 2, _layout.left - 12, kWhereHeight + 4), Qt::AlignRight | Qt::AlignVCenter, name);
        fillMark(_painter, QRectF(_layout.left, top, width() - _layout.left, kWhereHeight), k.lane, 3);
        for (int i = 0; i < count; ++i) {
            const Where where = whereOf(m_report.scenes.at(i).intro);
            if (where != Where::Both && where != (row == 0 ? Where::Interior : Where::Exterior)) {
                continue;
            }
            const qreal a = xOf(m_starts.at(i), _layout), b = xOf(end(i), _layout);
            fillMark(_painter, QRectF(a + 0.5, top, std::max<qreal>(1.2, b - a - 1), kWhereHeight), k.where, 2);
        }
    }

    _painter.setFont(small);
    // El eje, en minutos. Con la lupa, los que quedarían encimados no se escriben.
    _painter.setPen(k.muted);
    const qreal perMinute = 60.0 / Statistics::secondsPerPage();
    const int minutes = int(std::ceil(m_total / perMinute));
    const int step = minutes > 120 ? 20 : minutes > 40 ? 10 : 5;
    const qreal y = _layout.axis;
    qreal last = -1;
    for (int m = 0; m * perMinute <= m_total; m += step) {
        const QString text = m == 0 ? QString("0") : tr("%1 min").arg(m);
        const qreal w = metrics.horizontalAdvance(text);
        const qreal x = m == 0 ? _layout.left : xOf(m * perMinute, _layout) - w / 2;
        if (x > last && x + w <= width()) {
            _painter.drawText(QRectF(x, y, w + 2, 16), Qt::AlignLeft | Qt::AlignVCenter, text);
            last = x + w + 8;
        }
    }
}

/** Qué escena es la que está bajo el cursor. */
void FilmView::paintBalloon(QPainter& _painter, const Layout& _layout) const
{
    if (m_hover < 0) {
        return;
    }
    const auto& scene = m_report.scenes.at(m_hover);
    QStringList facts = { Statistics::duration(scene.length),
                          Statistics::momentName(scene.moment)
                              + (scene.inherited ? tr(", como la anterior") : QString()) };
    if (!scene.transition.isEmpty()) {
        facts.append(scene.transition);
    }
    if (m_hoverLane >= 0) {
        const QString name = m_cast.at(m_hoverLane).name;
        if (scene.characters.contains(name)) {
            facts = { tr("%1 habla").arg(name) };
        } else if (scene.mentioned.contains(name)) {
            facts = { tr("Se nombra a %1").arg(name) };
        }
    }
    const QString heading = QString("%1. %2").arg(scene.number).arg(scene.heading);
    const QString detail = facts.join(QStringLiteral(" · "));
    const QFont body = Theme::font(Theme::FontRole::Body2), small = Theme::font(Theme::FontRole::Caption);
    constexpr qreal kWide = 300, kPad = 14;
    const auto wrap = Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap;
    const QRectF room(0, 0, kWide - 2 * kPad, 400);
    const QRectF top = QFontMetricsF(body).boundingRect(room, wrap, heading);
    const QRectF bottom = QFontMetricsF(small).boundingRect(room, wrap, detail);
    const qreal from = xOf(m_starts.at(m_hover), _layout);
    const qreal to = xOf(m_hover + 1 < m_starts.size() ? m_starts.at(m_hover + 1) : m_total, _layout);
    const qreal y = m_hoverLane < 0 ? _layout.axis + 22
                                    : _layout.lanes + (m_hoverLane + 1) * kLaneHeight + 4;
    const QRectF box(std::clamp<qreal>((from + to - kWide) / 2, 1, std::max<qreal>(1, width() - kWide - 1)), y, kWide,
                     top.height() + bottom.height() + 27);
    const bool light = Glass::settings().light;
    _painter.save();
    _painter.setOpacity(m_lens);
    for (int i = 6; i > 0; --i) { // una sombra ligera
        fillMark(_painter, box.adjusted(-i, -i + 3, i, i + 3), QColor(0, 0, 0, 9), 14 + i);
    }
    QPainterPath path;
    path.addRoundedRect(box, 14, 14);
    _painter.fillPath(path, QColor(light ? "#f3f5fa" : "#2a3040"));
    _painter.setPen(QPen(QColor(255, 255, 255, light ? 200 : 90), 1));
    _painter.drawPath(path);
    const Colors k = colors();
    _painter.setFont(body);
    _painter.setPen(k.text);
    _painter.drawText(QRectF(box.left() + kPad, box.top() + 11, room.width(), top.height()), wrap, heading);
    _painter.setFont(small);
    _painter.setPen(k.muted);
    _painter.drawText(QRectF(box.left() + kPad, box.top() + 16 + top.height(), room.width(), bottom.height()), wrap, detail);
    _painter.restore();
}

void FilmView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const Colors k = colors();
    const Layout layout = layoutFor(this->width());
    const qreal width = this->width();
    qreal y = 0;

    QFont heading = Theme::font(Theme::FontRole::Subtitle1);
    QFont body = Theme::font(Theme::FontRole::Body2);
    QFont caption = Theme::font(Theme::FontRole::Caption);
    QFont big = Theme::font(Theme::FontRole::H4);

    auto title = [&](const QString& _text, const QString& _note = {}) {
        painter.setFont(heading);
        painter.setPen(k.text);
        painter.drawText(QRectF(0, y, width, 24), Qt::AlignLeft | Qt::AlignVCenter, _text);
        if (!_note.isEmpty()) {
            painter.setFont(caption);
            painter.setPen(k.muted);
            painter.drawText(QRectF(0, y, width, 24), Qt::AlignRight | Qt::AlignVCenter, _note);
        }
        y += 34;
    };

    // --- Las cifras: lo que se pregunta primero.
    const QList<QPair<QString, QString>> tiles = {
        { clock(m_report.pages), tr("duración") },
        { QString::number(m_report.pages, 'f', 1), tr("páginas") },
        { QString::number(m_report.scenes.size()), tr("escenas") },
        { QString::number(m_report.speakingCharacters()), tr("personajes con diálogo") },
        { QString::number(m_report.locations.size()), tr("locaciones") },
    };
    const qreal tileWidth = (width - (tiles.size() - 1) * 16) / tiles.size();
    for (int i = 0; i < tiles.size(); ++i) {
        const QRectF tile(i * (tileWidth + 16), y, tileWidth, kTileHeight);
        fillMark(painter, tile, k.lane, 10);
        painter.setFont(fittedFont(big, tiles.at(i).first, tileWidth - 26));
        painter.setPen(k.text);
        painter.drawText(tile.adjusted(16, 10, -8, -30), Qt::AlignLeft | Qt::AlignVCenter,
                         tiles.at(i).first);
        painter.setFont(caption);
        painter.setPen(k.muted);
        painter.drawText(tile.adjusted(16, kTileHeight - 30, -8, -10),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         QFontMetricsF(caption).horizontalAdvance(tiles.at(i).second) > tileWidth - 24
                             ? tiles.at(i).second.section(' ', 0, 0)
                             : tiles.at(i).second);
    }
    y += kTileHeight + 40;

    if (m_report.scenes.isEmpty() || m_total <= 0) {
        painter.setFont(body);
        painter.setPen(k.muted);
        painter.drawText(QRectF(0, y, width, 40), Qt::AlignLeft, tr("El guion todavía no tiene escenas."));
        return;
    }

    // --- La película en un solo renglón, de principio a fin (el autor, 22-dic).
    title(tr("La película, escena por escena"));
    paintStrip(painter, layout);

    // Leyenda (los colores nunca solos: cada uno con su nombre).
    painter.setFont(caption);
    const bool narrow = width < kNarrow;
    const QPointF origin(narrow ? 0 : layout.left, layout.keys);
    const auto keys = [&](const QStringList& _names, const std::function<void(int, const QRectF&)>& _swatch) {
        keyRows(_names, caption, width - origin.x(), [&](int _i, const QPointF& _at) {
            const QPointF at = origin + _at;
            _swatch(_i, QRectF(at.x(), at.y() + 5, 22, 14));
            painter.setPen(k.muted);
            painter.drawText(QRectF(at.x() + 29, at.y(), width, kKeyRow), Qt::AlignLeft | Qt::AlignVCenter, _names.at(_i));
        });
    };
    const auto moments = momentsOf(m_report);
    keys(momentNames(m_report), [&](int _i, const QRectF& _rect) {
        fillMark(painter, _rect, k.moments[size_t(moments.at(_i))], 4);
    });
    // --- Quién está en cada escena: justo debajo, la misma escena en la misma columna.
    y = layout.lanes - 34;
    title(tr("Quién está en cada escena"));
    const qreal left = layout.left;
    for (int row = 0; row < m_cast.size(); ++row) {
        const auto& character = m_cast.at(row);
        fillMark(painter, QRectF(left, y, width - left, kLaneHeight - 4), k.lane, 3);
        painter.setFont(fittedFont(narrow ? caption : body, character.name, left - 13));
        painter.setPen(k.text);
        painter.drawText(QRectF(0, y, left - 12, kLaneHeight - 4), Qt::AlignRight | Qt::AlignVCenter,
                         painter.fontMetrics().elidedText(character.name, Qt::ElideRight, int(left - 12)));
        for (int i = 0; i < m_report.scenes.size(); ++i) {
            const auto& scene = m_report.scenes.at(i);
            const bool speaks = scene.characters.contains(character.name);
            if (!speaks && !scene.mentioned.contains(character.name)) {
                continue;
            }
            const qreal x0 = xOf(m_starts.at(i), layout);
            const qreal x1 = xOf(i + 1 < m_starts.size() ? m_starts.at(i + 1) : m_total, layout);
            QColor color = k.bar;
            color.setAlphaF(speaks ? 1 : 0.35);
            fillMark(painter, QRectF(x0 + 0.5, y, std::max<qreal>(1.5, x1 - x0 - 1), kLaneHeight - 4), color, 2.5);
        }
        y += kLaneHeight;
    }
    y += 8;
    qreal x = left;
    painter.setFont(caption);
    QColor faded = k.bar;
    faded.setAlphaF(0.35);
    for (const auto& [color, text] : { std::pair(k.bar, tr("Habla")), std::pair(faded, tr("Se le nombra sin hablar")) }) {
        fillMark(painter, QRectF(x, y + 9, 10, 10), color, 2);
        painter.setPen(k.muted);
        const int w = painter.fontMetrics().horizontalAdvance(text);
        painter.drawText(QRectF(x + 16, y + 4, w + 4, 20), Qt::AlignLeft | Qt::AlignVCenter, text);
        x += 16 + w + 22;
    }

    paintBalloon(painter, layout);
}

/** Las cuentas exactas, al posarse en un nombre: cuántas escenas hay de ese momento o en ese lugar. */
QString FilmView::countAt(const QPointF& _point) const
{
    const int count = int(m_report.scenes.size());
    if (count == 0) {
        return {};
    }
    const Layout layout = layoutFor(width());
    const auto say = [&](const QString& _name, int _scenes) {
        return tr("%1: %2 de %3 escenas (%4 %)").arg(_name).arg(_scenes).arg(count).arg(qRound(100.0 * _scenes / count));
    };
    if (_point.x() < layout.left && _point.y() >= layout.where - 2 && _point.y() < layout.where + 2 * kWhereRow) {
        const bool inside = _point.y() < layout.where + kWhereRow - 2;
        int only = 0, both = 0;
        for (const auto& scene : m_report.scenes) {
            const Where where = whereOf(scene.intro);
            only += where == (inside ? Where::Interior : Where::Exterior);
            both += where == Where::Both;
        }
        return say(inside ? tr("Solo interior") : tr("Solo exterior"), only) + "\n" + say(tr("Interior y exterior"), both);
    }
    QString result;
    const bool narrow = width() < kNarrow;
    const QPointF origin(narrow ? 0 : layout.left, layout.keys);
    const QStringList names = momentNames(m_report);
    const auto moments = momentsOf(m_report);
    const QFont font = Theme::font(Theme::FontRole::Caption);
    keyRows(names, font, width() - origin.x(), [&](int _i, const QPointF& _at) {
        const QSizeF size(29 + QFontMetricsF(font).horizontalAdvance(names.at(_i)), kKeyRow);
        if (QRectF(origin + _at, size).contains(_point)) {
            result = say(names.at(_i), int(std::count_if(m_report.scenes.begin(), m_report.scenes.end(), [&](const auto& _scene) {
                return _scene.moment == moments.at(_i);
            })));
        }
    });
    return result;
}

bool FilmView::event(QEvent* _event)
{
    if (_event->type() == QEvent::ToolTip) {
        const auto help = static_cast<QHelpEvent*>(_event);
        const QString text = countAt(help->pos());
        text.isEmpty() ? QToolTip::hideText() : QToolTip::showText(help->globalPos(), text, this);
        return true;
    }
    return QWidget::event(_event);
}

void FilmView::mouseMoveEvent(QMouseEvent* _event)
{
    int lane = -1;
    const int scene = sceneAt(_event->position(), &lane);
    if (scene >= 0) {
        m_hover = scene;
        m_hoverLane = lane;
        m_lensX = _event->position().x();
        setCursor(Qt::PointingHandCursor);
        update();
    } else if (m_hover >= 0) {
        m_hover = m_hoverLane = -1;
        unsetCursor();
        update();
    }
    setLens(scene >= 0);
}

void FilmView::mousePressEvent(QMouseEvent* _event)
{
    if (const int scene = sceneAt(_event->position()); scene >= 0) {
        emit sceneClicked(m_report.scenes.at(scene).number);
    }
}

void FilmView::leaveEvent(QEvent*)
{
    m_hover = m_hoverLane = -1;
    setLens(false);
    update();
}
