#include "glass.h"
#include "memory.h"

#include "theme/parallel.h"
#include "theme/theme.h"

#include <QEvent>
#include <QHash>
#include <QPainter>
#include <QPaintEvent>
#include <QSettings>
#include <QTimer>
#include <QWidget>

#include <private/qwidget_p.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace Glass {

namespace {
Settings& stored()
{
    static Settings settings = [] {
        QSettings s;
        Settings r;
        r.light = s.value("vidrio/claro", r.light).toBool();
        r.frost = std::clamp(s.value("vidrio/esmerilado", r.frost).toDouble(), 0.0, 1.0);
        r.refraction = std::clamp(s.value("vidrio/refraccion", r.refraction).toDouble(), 0.0, 60.0);
        r.shine = std::clamp(s.value("vidrio/brillo", r.shine).toDouble(), 0.0, 1.5);
        r.tone = s.value("vidrio/tono", r.tone).toString();
        r.colour = std::clamp(s.value("vidrio/color", r.colour).toDouble(), 0.0, 1.0);
        return r;
    }();
    return settings;
}
} // namespace

const Settings& settings()
{
    return stored();
}

void setSettings(const Settings& _settings)
{
    stored() = _settings;
    QSettings s;
    s.setValue("vidrio/claro", _settings.light);
    s.setValue("vidrio/esmerilado", _settings.frost);
    s.setValue("vidrio/refraccion", _settings.refraction);
    s.setValue("vidrio/brillo", _settings.shine);
    s.setValue("vidrio/tono", _settings.tone);
    s.setValue("vidrio/color", _settings.colour);
    emit Notifier::instance()->changed();
}

const QList<Tone>& tones()
{
    static const QList<Tone> list{
        { "azul", QObject::tr("Azul"), QColor(38, 132, 255), QColor(92, 64, 255) },
        { "turquesa", QObject::tr("Turquesa"), QColor(0, 196, 204), QColor(20, 104, 214) },
        { "esmeralda", QObject::tr("Esmeralda"), QColor(44, 196, 120), QColor(0, 122, 128) },
        { "ambar", QObject::tr("Ámbar"), QColor(255, 176, 44), QColor(226, 84, 40) },
        { "vino", QObject::tr("Vino"), QColor(236, 44, 92), QColor(140, 20, 74) },
        { "violeta", QObject::tr("Violeta"), QColor(186, 92, 255), QColor(88, 60, 236) },
        { "neutro", QObject::tr("Sin color"), QColor(), QColor() },
    };
    return list;
}

const Tone& tone()
{
    for (const auto& t : tones()) {
        if (t.key == stored().tone) {
            return t;
        }
    }
    return tones().first();
}

const Theme::Palette& palette()
{
    static Theme::Palette p;
    p = Theme::color();
    if (stored().light) {
        p.background = QColor(232, 237, 245);
        p.surface = QColor(218, 225, 236);
        p.onBackground = p.onSurface = QColor(21, 24, 31);
        p.accent = QColor(20, 84, 214);
        p.error = QColor(196, 34, 34);
    } else {
        p.background = QColor(34, 38, 47);
        p.surface = QColor(25, 28, 36);
        p.onBackground = p.onSurface = QColor(248, 248, 242);
        p.accent = QColor(74, 142, 255);
        p.error = QColor(255, 105, 105);
    }
    p.onAccent = Qt::white;
    return p;
}

QString fieldStyleSheet()
{
    const QColor well = stored().light ? QColor(20, 30, 50, 22) : QColor(0, 0, 0, 46);
    QColor over = well;
    over.setAlpha(well.alpha() + 14);
    return QStringLiteral(
               "QLineEdit, QPlainTextEdit, QComboBox, QSpinBox { background: %1; color: %2; border: 1px solid transparent;"
               " border-radius: 14px; padding: 9px 13px; selection-background-color: #2f6df0; selection-color: white; }"
               "QLineEdit:hover, QPlainTextEdit:hover, QComboBox:hover { background: %3; }"
               "QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus { border-color: #6aa3ff; }"
               "QComboBox { padding-right: 28px; combobox-popup: 0; }"
               "QComboBox::drop-down { border: none; width: 26px; }"
               "QComboBox::down-arrow { image: url(@flecha); width: 12px; height: 12px; margin-right: 10px; }"
               "QComboBox QAbstractItemView { background: transparent; color: %2; border: none;"
               " outline: none; padding: 6px; }"
               "QComboBox QAbstractItemView::item { min-height: 32px; padding: 0 12px; border-radius: 11px; }"
               "QComboBox QAbstractItemView::item:selected { background: %4; color: %2; }")
        .arg(css(well), css(ink()), css(over), css(on()))
        .replace(QLatin1String("@flecha"), arrowImage());
}

QString checkStyleSheet()
{
    return QStringLiteral(
               "QCheckBox, QRadioButton { background: transparent; color: %1; spacing: 12px; }"
               "QCheckBox:disabled, QRadioButton:disabled { color: %2; }"
               "QCheckBox::indicator, QRadioButton::indicator { width: 20px; height: 20px; border: 1.5px solid %2; }"
               "QCheckBox::indicator { border-radius: 7px; }"
               "QRadioButton::indicator { border-radius: 11px; }"
               "QCheckBox::indicator:checked { background: #3176fb; border-color: #3176fb; image: url(:/images/palomita.png); }"
               "QRadioButton::indicator:checked { border: 1.5px solid #3176fb;"
               " background: qradialgradient(cx:0.5, cy:0.5, radius:0.5, fx:0.5, fy:0.5, stop:0 white, stop:0.42 white,"
               " stop:0.5 #3176fb, stop:1 #3176fb); }"
               "QCheckBox::indicator:disabled, QRadioButton::indicator:disabled { border-color: %3; background: transparent; }")
        .arg(css(ink()), css(mute()), css(line()));
}

Notifier* Notifier::instance()
{
    static Notifier notifier;
    return &notifier;
}

QColor ink() { return stored().light ? QColor(21, 24, 31) : QColor(248, 248, 242); }
QColor mute() { return stored().light ? QColor(21, 24, 31, 173) : QColor(248, 248, 242, 168); }
QColor line() { return stored().light ? QColor(0, 0, 0, 31) : QColor(255, 255, 255, 33); }
QColor hover() { return stored().light ? QColor(255, 255, 255, 90) : QColor(255, 255, 255, 28); }
QColor on() { return stored().light ? QColor(255, 255, 255, 140) : QColor(255, 255, 255, 51); }
QColor accent() { return stored().light ? QColor(11, 63, 196) : QColor(143, 188, 255); }

QString arrowImage()
{
    return stored().light ? QStringLiteral(":/images/flecha-abajo-oscura.png") : QStringLiteral(":/images/flecha-abajo.png");
}

QString css(const QColor& _color)
{
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(_color.red()).arg(_color.green()).arg(_color.blue()).arg(_color.alpha());
}

QString styleSheet()
{
    const QColor well = stored().light ? QColor(20, 30, 50, 26) : QColor(0, 0, 0, 46);
    QString sheet = QStringLiteral(
        "QLabel { background: transparent; color: @ink; }"
        "QToolButton, QPushButton { border: none; background: transparent; color: @ink; border-radius: 14px;"
        " padding: 4px 10px; }"
        "QToolButton:hover, QPushButton:hover { background: @hover; }"
        "QToolButton:pressed, QPushButton:pressed, QToolButton:checked { background: @on; }"
        "QToolButton:disabled, QPushButton:disabled { color: @mute; }"
        "QToolButton::menu-indicator { image: none; width: 0; }"
        "QLineEdit { background: @well; color: @ink; border: 1px solid transparent; border-radius: 14px;"
        " padding: 6px 13px; selection-background-color: #2f6df0; selection-color: white; }"
        "QLineEdit:focus { border-color: #6aa3ff; }"
        "QPushButton#lleno { min-height: 20px; background: qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #1746d4, stop:1 #3176fb); color: white;"
        " border-radius: 17px; padding: 8px 20px; }"
        "QPushButton#lleno:disabled { background: @on; color: @mute; }"
        "QPushButton#contorno { min-height: 20px; border: 1px solid @on; border-radius: 17px; padding: 7px 18px; }"
        "QPushButton#chip { min-height: 20px; background: @well; border-radius: 17px; padding: 8px 17px; }"
        "QPushButton#chip:hover { background: @hover; }"
        "QPushButton#chip:checked { background: qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #1746d4, stop:1 #3176fb);"
        " color: white; }"
        "QPushButton#chip:disabled { color: @mute; }"
        "QSlider::groove:horizontal { height: 4px; border-radius: 2px; background: @on; }"
        "QSlider::sub-page:horizontal { height: 4px; border-radius: 2px; background: #3176fb; }"
        "QSlider::handle:horizontal { width: 18px; height: 18px; margin: -7px 0; border-radius: 9px; background: white; }"
        "QScrollArea, QStackedWidget, QTreeWidget, QListWidget { background: transparent; border: none; }"
        "QScrollBar:vertical { background: transparent; width: 9px; margin: 0; }"
        "QScrollBar::handle:vertical { background: @on; border-radius: 3px; min-height: 36px; margin: 0 3px 0 0; }"
        "QScrollBar::add-line, QScrollBar::sub-line, QScrollBar::add-page, QScrollBar::sub-page"
        " { background: transparent; height: 0; width: 0; }");
    return sheet.replace("@ink", css(ink())).replace("@mute", css(mute())).replace("@hover", css(hover()))
        .replace("@on", css(on())).replace("@well", css(well));
}

} // namespace Glass

namespace {

constexpr auto kSkinProperty = "vidrio";
/** El canto: hasta dónde se dobla lo de abajo, en puntos. */
constexpr qreal kBevel = 26;
/** Una celda de los difuminados, en puntos. */
constexpr qreal kCell = 4;
constexpr QPointF kLight(-0.552, -0.834);
constexpr int kShadowMargin = 48;

qreal smooth(qreal _a, qreal _b, qreal _x)
{
    const qreal t = std::clamp((_x - _a) / (_b - _a), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

/** Lo que le pasa a la luz en un punto de la orilla. */
struct Bend {
    qint16 dx = 0, dy = 0; //!< de dónde viene el rayo (hacia adentro)
    uchar cover = 0; //!< cuánto del píxel es vidrio
    uchar sharp = 0, mid = 0; //!< mezcla de nítido y difuminado corto; lo demás, ancho
    uchar shade = 255; //!< la línea del grueso
    uchar fresnel = 0;
    uchar glow[4] = { 0, 0, 0, 0 }; //!< la luz del canto en cada cuadrante
};

/** Las orillas de una pieza de vidrio: una esquina entera y el perfil de un lado recto. */
struct Edge {
    int extent = 0; //!< lado de la esquina, en píxeles
    int bevel = 0;
    std::vector<Bend> corner; //!< la de arriba a la izquierda; las otras son su espejo
    std::vector<Bend> top, left; //!< perfiles rectos; glow[0] arriba/izquierda, glow[1] abajo/derecha
};

Bend bendAt(qreal _depth, qreal _nx, qreal _ny, qreal _bevel, qreal _ratio, const Glass::Settings& _s)
{
    // _depth, en puntos hacia adentro; la normal apunta hacia afuera.
    Bend b;
    b.cover = uchar(std::clamp(0.5 + _depth * _ratio, 0.0, 1.0) * 255 + 0.5);
    const qreal x = std::clamp(_depth / _bevel, 0.004, 1.0);
    const qreal q = 1 - x;
    const qreal y = std::pow(1 - q * q * q * q, 0.25);
    const qreal slope = q * q * q / std::max(y * y * y, 0.02);
    const qreal in = std::atan(slope);
    const qreal out = std::asin(std::sin(in) / 1.5);
    const qreal move = (0.35 + 0.65 * y) * std::tan(in - out) * _s.refraction * 1.25 * _ratio;
    b.dx = qint16(std::lround(-_nx * move));
    b.dy = qint16(std::lround(-_ny * move));
    const qreal frost = _s.frost * (1 - 0.7 * smooth(0.55, 1, q));
    const qreal toMid = smooth(0, 0.42, frost), toWide = smooth(0.38, 1, frost);
    b.sharp = uchar((1 - toMid) * (1 - toWide) * 255 + 0.5);
    b.mid = uchar(toMid * (1 - toWide) * 255 + 0.5);
    b.shade = uchar((1 - 0.20 * std::exp(-(3.4 - _depth) * (3.4 - _depth) / 3.2) * (_s.light ? 0.4 : 1)) * 255 + 0.5);
    b.fresnel = uchar(std::clamp(std::pow(q, 5) * 0.22 * _s.shine, 0.0, 1.0) * 255 + 0.5);
    for (int i = 0; i < 4; ++i) {
        const qreal nx = i & 1 ? -_nx : _nx, ny = i & 2 ? -_ny : _ny;
        const qreal lobe = nx * kLight.x() + ny * kLight.y();
        const qreal a = std::pow(std::max(lobe, 0.0), 5), c = std::pow(std::max(-lobe, 0.0), 5);
        const qreal thread = smooth(1.25, 0.15, std::abs(_depth - 0.65));
        const qreal glow = (a + c * 0.7) * std::exp(-(1 - _depth) * (1 - _depth) / 34) * 0.20 * _s.shine
            + thread * (0.055 + 0.86 * a + 0.58 * c) * _s.shine;
        b.glow[i] = uchar(std::clamp(glow, 0.0, 1.0) * 255 + 0.5);
    }
    return b;
}

std::shared_ptr<const Edge> edgeFor(qreal _radius, qreal _bevel, qreal _ratio)
{
    // Una esquina se hace una vez por medida; al crecer una tarjeta la medida es casi siempre la misma.
    static QHash<QString, std::shared_ptr<const Edge>> made;
    const auto& s = Glass::settings();
    const QString key = QStringLiteral("%1/%2/%3/%4/%5/%6/%7").arg(qRound(_radius * 4)).arg(qRound(_bevel * 4))
                            .arg(_ratio).arg(s.light).arg(s.frost).arg(s.refraction).arg(s.shine);
    if (const auto found = made.constFind(key); found != made.constEnd()) {
        return *found;
    }
    if (made.size() > 60) {
        made.clear();
    }
    auto edge = std::make_shared<Edge>();
    edge->bevel = std::max(1, int(std::ceil(_bevel * _ratio)));
    edge->extent = std::max(edge->bevel, int(std::ceil(_radius * _ratio)));
    const int n = edge->extent;
    edge->corner.resize(size_t(n) * n);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const QPointF p((x + 0.5) / _ratio, (y + 0.5) / _ratio);
            const QPointF v(_radius - p.x(), _radius - p.y());
            qreal depth, nx, ny;
            if (v.x() > 0 && v.y() > 0) {
                const qreal length = std::max(1e-6, std::hypot(v.x(), v.y()));
                depth = _radius - length;
                nx = -v.x() / length;
                ny = -v.y() / length;
            } else if (p.x() < p.y()) {
                depth = p.x();
                nx = -1;
                ny = 0;
            } else {
                depth = p.y();
                nx = 0;
                ny = -1;
            }
            edge->corner[size_t(y) * n + x] = bendAt(depth, nx, ny, _bevel, _ratio, s);
        }
    }
    edge->top.resize(n);
    edge->left.resize(n);
    for (int i = 0; i < n; ++i) {
        const qreal depth = (i + 0.5) / _ratio;
        edge->top[i] = bendAt(depth, 0, -1, _bevel, _ratio, s);
        edge->top[i].glow[1] = edge->top[i].glow[2]; // abajo
        edge->left[i] = bendAt(depth, -1, 0, _bevel, _ratio, s); // glow[1] ya es la derecha
    }
    made.insert(key, edge);
    return edge;
}

struct Rgb {
    float r, g, b;
};

inline Rgb unpack(QRgb _c)
{
    return { float(qRed(_c)), float(qGreen(_c)), float(qBlue(_c)) };
}

/** Lee un difuminado entre celdas, sin escalones. */
inline Rgb sample(const QRgb* _bits, int _stride, int _w, int _h, float _x, float _y)
{
    _x = std::clamp(_x, 0.0f, float(_w - 1));
    _y = std::clamp(_y, 0.0f, float(_h - 1));
    const int x0 = int(_x), y0 = int(_y);
    const int x1 = std::min(x0 + 1, _w - 1), y1 = std::min(y0 + 1, _h - 1);
    const float tx = _x - x0, ty = _y - y0;
    const QRgb a = _bits[y0 * _stride + x0], b = _bits[y0 * _stride + x1];
    const QRgb c = _bits[y1 * _stride + x0], d = _bits[y1 * _stride + x1];
    const float wa = (1 - tx) * (1 - ty), wb = tx * (1 - ty), wc = (1 - tx) * ty, wd = tx * ty;
    return { qRed(a) * wa + qRed(b) * wb + qRed(c) * wc + qRed(d) * wd,
             qGreen(a) * wa + qGreen(b) * wb + qGreen(c) * wc + qGreen(d) * wd,
             qBlue(a) * wa + qBlue(b) * wb + qBlue(c) * wc + qBlue(d) * wd };
}

inline float luma(const Rgb& _c)
{
    return _c.r * 0.30f + _c.g * 0.59f + _c.b * 0.11f;
}

/**
 * El color del vidrio. Se mide con la luz de la zona, no con la del punto: así queda parejo aunque le
 * pase una hoja crema por debajo.
 */
struct Tint {
    bool light;
    float dense;
    float amount[256];
    Rgb top{ 0, 0, 0 }, bottom{ 0, 0, 0 };
    float colour = 0; //!< cuánto pesa el color del vidrio
    explicit Tint(bool _light, bool _dense, bool _vivid)
        : light(_light)
        , dense(_dense ? 1.0f : 0.0f)
    {
        for (int i = 0; i < 256; ++i) {
            const qreal l = i / 255.0;
            amount[i] = float(light ? 0.72 - 0.22 * smooth(0.1, 0.8, l) + dense * 0.12
                                    : (0.50 - 0.33 * smooth(0.06, 0.85, l)) * (1 - dense * 0.42));
        }
        // El color (el autor, 21-dic: «al liquid glass le falta color, sobre todo al menú de la
        // izquierda»): suma luz en el ahumado y tiñe el claro. En las pantallas con texto, apenas.
        if (const auto& tone = Glass::tone(); tone.top.isValid()) {
            const float weight = _dense ? 0.13f : _vivid ? (light ? 0.62f : 0.72f) : (light ? 0.30f : 0.34f);
            colour = float(Glass::settings().colour) * weight;
            top = unpack(tone.top.rgb());
            bottom = unpack(tone.bottom.rgb());
        }
    }
    Rgb operator()(Rgb _c, float _zone, float _down) const
    {
        const float grey = luma(_c);
        _c.r = grey + (_c.r - grey) * 1.42f;
        _c.g = grey + (_c.g - grey) * 1.42f;
        _c.b = grey + (_c.b - grey) * 1.42f;
        // Lo que manda es la zona, para no aplanar el detalle; pero nunca menos que lo que hay en el punto. En la frontera
        // entre algo claro y algo oscuro la zona sale a medias y lo claro se encendía: al bajar el corcho, una raya naranja
        // cruzaba la cápsula bajo sus iconos (el autor, 23-dic).
        const float k = amount[std::clamp(int(std::max(_zone, grey)), 0, 255)];
        const Rgb t{ top.r + (bottom.r - top.r) * _down, top.g + (bottom.g - top.g) * _down, top.b + (bottom.b - top.b) * _down };
        if (light) {
            // Teñir es quitarle los colores que no son el suyo: el claro sigue siendo claro.
            _c = { _c.r + (243.5f - _c.r) * k, _c.g + (247.4f - _c.g) * k, _c.b + (255.f - _c.b) * k };
            const float a = colour * 0.62f;
            return { _c.r + (t.r - _c.r) * a, _c.g + (t.g - _c.g) * a, _c.b + (t.b - _c.b) * a };
        }
        const float up = (1 - _down) * (1 - _down);
        const float a = colour * 0.82f, rest = 1 - colour * 0.45f;
        return { (15.3f + 12.7f * up + _c.r * k) * rest + t.r * a, (17.3f + 14.3f * up + _c.g * k) * rest + t.g * a,
                 (23.f + 16.8f * up + _c.b * k) * rest + t.b * a };
    }
};

inline int byte(float _v)
{
    return _v <= 0 ? 0 : _v >= 255 ? 255 : int(_v + 0.5f);
}

/** Difumina con cajas de 2r+1 celdas, tres veces (casi una campana). */
QImage boxBlur(const QImage& _source, int _r, int _passes)
{
    QImage image = _source;
    const int w = image.width(), h = image.height();
    const auto run = [&](QRgb* _bits, int _step, int _n, std::vector<QRgb>& line) {
        int r = 0, g = 0, b = 0;
        const auto at = [&](int _i) { return _bits[std::clamp(_i, 0, _n - 1) * _step]; };
        for (int i = -_r; i <= _r; ++i) {
            const QRgb c = at(i);
            r += qRed(c);
            g += qGreen(c);
            b += qBlue(c);
        }
        const int d = 2 * _r + 1;
        for (int i = 0; i < _n; ++i) {
            line[size_t(i)] = qRgb((r + _r) / d, (g + _r) / d, (b + _r) / d);
            const QRgb in = at(i + _r + 1), out = at(i - _r);
            r += qRed(in) - qRed(out);
            g += qGreen(in) - qGreen(out);
            b += qBlue(in) - qBlue(out);
        }
        for (int i = 0; i < _n; ++i) {
            _bits[i * _step] = line[size_t(i)];
        }
    };
    const int stride = int(image.bytesPerLine() / 4);
    auto bits = reinterpret_cast<QRgb*>(image.bits());
    for (int pass = 0; pass < _passes; ++pass) {
        Parallel::rows(h, 48, [&](int _from, int _to) {
            std::vector<QRgb> line(size_t(std::max(w, h)));
            for (int y = _from; y < _to; ++y) {
                run(bits + y * stride, 1, w, line);
            }
        });
        Parallel::rows(w, 48, [&](int _from, int _to) {
            std::vector<QRgb> line(size_t(std::max(w, h)));
            for (int x = _from; x < _to; ++x) {
                run(bits + x, stride, h, line);
            }
        });
    }
    return image;
}

/** La sombra de una pieza: una esquina hecha una vez y estirada por los lados, sin nada debajo del vidrio. */
class GlassShadow : public QWidget
{
public:
    explicit GlassShadow(QWidget* _parent)
        : QWidget(_parent)
    {
        setObjectName("sombraVidrio");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
    }
    void follow(QWidget* _target, const QRectF& _shape, qreal _radius, qreal _opacity)
    {
        if (parentWidget() != _target->parentWidget()) {
            setParent(_target->parentWidget());
        }
        if (!_target->parentWidget() || !_target->isVisibleTo(_target->parentWidget()) || _opacity <= 0.01
            || _shape.isEmpty()) {
            hide();
            return;
        }
        const QRectF piece = _shape.translated(_target->pos());
        const QRect area = piece.toAlignedRect().adjusted(-kShadowMargin, -kShadowMargin, kShadowMargin, kShadowMargin);
        const QRectF local = piece.translated(-area.topLeft());
        if (geometry() != area) {
            setGeometry(area);
        }
        if (local != m_piece || _radius != m_radius || _opacity != m_opacity) {
            m_piece = local;
            m_radius = _radius;
            m_opacity = _opacity;
            update();
        }
        if (isHidden()) {
            show();
        }
        stackUnder(_target);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const qreal ratio = devicePixelRatioF();
        const QPixmap& image = nine(m_radius, ratio);
        const qreal side = kShadowMargin + m_radius; // una esquina
        const qreal px = side * ratio;
        QPainter p(this);
        p.setOpacity(m_opacity);
        const QRectF r = m_piece.adjusted(-kShadowMargin, -kShadowMargin, kShadowMargin, kShadowMargin);
        const qreal end = image.width() - px;
        const qreal w = r.width() - 2 * side, h = r.height() - 2 * side;
        const auto part = [&](QPointF _at, QSizeF _size, QRectF _from) {
            if (_size.width() > 0 && _size.height() > 0) {
                p.drawPixmap(QRectF(_at, _size), image, _from);
            }
        };
        const QSizeF c(side, side), pc(px, px);
        p.setRenderHint(QPainter::SmoothPixmapTransform); // las esquinas van a su medida: con esto Qt copia tres veces más rápido (Motion::kExactCopy)
        part(r.topLeft(), c, QRectF(QPointF(0, 0), pc));
        part({ r.right() - side, r.top() }, c, QRectF(QPointF(end, 0), pc));
        part({ r.left(), r.bottom() - side }, c, QRectF(QPointF(0, end), pc));
        part({ r.right() - side, r.bottom() - side }, c, QRectF(QPointF(end, end), pc));
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        // Los lados solo miden el margen: hacia adentro no hay sombra.
        const qreal m = kShadowMargin + 1, pm = m * ratio;
        part({ r.left() + side, r.top() }, { w, m }, QRectF(px, 0, 1, pm));
        part({ r.left() + side, r.bottom() - m }, { w, m }, QRectF(px, image.height() - pm, 1, pm));
        part({ r.left(), r.top() + side }, { m, h }, QRectF(0, px, pm, 1));
        part({ r.right() - m, r.top() + side }, { m, h }, QRectF(image.width() - pm, px, pm, 1));
    }

private:
    static const QPixmap& nine(qreal _radius, qreal _ratio)
    {
        static QHash<QPair<int, int>, QPixmap> made;
        const QPair<int, int> key(qRound(_radius * 4), qRound(_ratio * 100));
        auto found = made.find(key);
        if (found == made.end()) {
            if (made.size() > 40) {
                made.clear();
            }
            const int side = int(std::ceil((2 * (kShadowMargin + _radius)) * _ratio)) + 2;
            QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
            const qreal full = side / _ratio;
            const QPointF center(full / 2, full / 2);
            const qreal half = full / 2 - kShadowMargin - _radius;
            const auto distance = [&](qreal _x, qreal _y) {
                const qreal dx = std::max(std::abs(_x - center.x()) - half, 0.0);
                const qreal dy = std::max(std::abs(_y - center.y()) - half, 0.0);
                return std::hypot(dx, dy) - _radius;
            };
            for (int y = 0; y < side; ++y) {
                auto out = reinterpret_cast<QRgb*>(image.scanLine(y));
                for (int x = 0; x < side; ++x) {
                    const qreal px = (x + 0.5) / _ratio, py = (y + 0.5) / _ratio;
                    const qreal d = distance(px, py);
                    const qreal air = std::max(distance(px, py - 6), 0.0);
                    // Ligera (el autor, 21-dic): apenas despega la pieza de la mesa.
                    qreal a = 0.13 * std::exp(-air * air / 380) + 0.07 * std::exp(-std::max(d, 0.0) / 2.2);
                    // Que se apague antes de llegar a la orilla de la imagen.
                    const qreal border = std::min({ px, py, full - px, full - py });
                    a *= smooth(0, 14, border) * std::clamp(0.5 + d * _ratio, 0.0, 1.0);
                    out[x] = qRgba(0, 0, 0, std::clamp(int(a * 255 + 0.5), 0, 255));
                }
            }
            found = made.insert(key, QPixmap::fromImage(image));
        }
        return *found;
    }

    QRectF m_piece;
    qreal m_radius = 0;
    qreal m_opacity = 1;
};

} // namespace

GlassSkin* GlassSkin::install(QWidget* _widget, qreal _radius)
{
    if (auto skin = of(_widget)) {
        skin->setRadius(_radius);
        return skin;
    }
    return new GlassSkin(_widget, _radius);
}

GlassSkin* GlassSkin::of(const QWidget* _widget)
{
    return _widget ? static_cast<GlassSkin*>(_widget->property(kSkinProperty).value<QObject*>()) : nullptr;
}

QVector<QRect> GlassSkin::areas(const QWidget* _host)
{
    QVector<QRect> all;
    for (const auto widget : _host->findChildren<QWidget*>()) {
        if (of(widget) && widget->isVisibleTo(_host) && !widget->isWindow()) {
            QRect r = QRect(widget->mapTo(_host, QPoint()), widget->size()) & _host->rect();
            // Dos que se tocan van juntos: el de arriba difumina al de abajo ya terminado.
            for (int i = 0; i < all.size();) {
                if (all.at(i).intersects(r)) {
                    r |= all.takeAt(i);
                    i = 0;
                } else {
                    ++i;
                }
            }
            if (!r.isEmpty()) {
                all.append(r);
            }
        }
    }
    return all;
}

GlassSkin::GlassSkin(QWidget* _widget, qreal _radius)
    : QObject(_widget)
    , m_widget(_widget)
    , m_radius(_radius)
{
    _widget->setProperty(kSkinProperty, QVariant::fromValue<QObject*>(this));
    _widget->setAutoFillBackground(false);
    _widget->installEventFilter(this);
    if (!_widget->isWindow()) { // a una ventana (un menú) la sombra se la pone macOS
        m_shadow = new GlassShadow(_widget->parentWidget());
    }
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, [this] {
        m_tintStale = true;
        m_strips = {};
        m_widget->update();
    });
    connect(_widget, &QObject::destroyed, this, [shadow = m_shadow] {
        if (shadow) {
            shadow->deleteLater();
        }
    });
    followShadow();
    Memory::watch(this, QStringLiteral("vidrio"),
                  [this] {
                      qint64 bytes = 0;
                      for (const auto image : { &m_sharp, &m_mid, &m_wide, &m_interior, &m_strips.top, &m_strips.bottom, &m_strips.left, &m_strips.right }) {
                          bytes += image->sizeInBytes();
                      }
                      return bytes;
                  },
                  [this](Memory::Want _want) {
                      if (m_sharp.isNull() || m_widget->isVisible()
                          || (_want == Memory::Want::Unused && m_hidden.isValid() && m_hidden.elapsed() < Memory::quietMs())) {
                          return false;
                      }
                      m_sharp = m_mid = m_wide = m_interior = {};
                      m_strips = {};
                      m_stale = true;
                      return true;
                  });
}

void GlassSkin::followShadow()
{
    if (m_shadow) {
        static_cast<GlassShadow*>(m_shadow.data())
            ->follow(m_widget, shape(), m_shapeRadius >= 0 ? m_shapeRadius : m_radius, m_opacity);
    }
}

QRectF GlassSkin::shape() const
{
    return m_shape.isNull() ? QRectF(m_widget->rect()) : m_shape;
}

void GlassSkin::setRadius(qreal _radius)
{
    if (m_radius != _radius) {
        m_radius = _radius;
        m_widget->update();
        followShadow();
    }
}

void GlassSkin::setShape(const QRectF& _shape, qreal _radius)
{
    const QRectF before = shape();
    m_shape = _shape;
    m_shapeRadius = _radius;
    m_widget->update((before | shape()).toAlignedRect().adjusted(-1, -1, 1, 1));
    followShadow();
}

void GlassSkin::setOpacity(qreal _opacity)
{
    if (m_opacity != _opacity) {
        m_opacity = _opacity;
        m_widget->update();
        followShadow();
    }
}

void GlassSkin::setDense(bool _dense)
{
    if (m_dense != _dense) {
        m_dense = _dense;
        m_tintStale = true;
        m_widget->update();
    }
}

void GlassSkin::setVivid(bool _vivid)
{
    if (m_vivid != _vivid) {
        m_vivid = _vivid;
        m_tintStale = true;
        m_widget->update();
    }
}

void GlassSkin::setBackdrop(const QImage& _image)
{
    m_sharp = _image.convertToFormat(QImage::Format_RGB32);
    m_ratio = _image.devicePixelRatio();
    m_frozen = true;
    m_stale = true;
    m_widget->update();
}

bool GlassSkin::eventFilter(QObject* _watched, QEvent* _event)
{
    if (_watched != m_widget) {
        return false;
    }
    switch (_event->type()) {
    case QEvent::Paint:
        paint(static_cast<QPaintEvent*>(_event));
        break;
    case QEvent::Show:
    case QEvent::Hide:
        m_hidden.start();
        [[fallthrough]];
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::ZOrderChange:
    case QEvent::ParentChange:
        if (m_shadow) {
            followShadow();
            if (_event->type() != QEvent::Move && _event->type() != QEvent::Resize) {
                QTimer::singleShot(0, this, [this] { followShadow(); });
            }
        }
        break;
    default:
        break;
    }
    return false;
}

/** Copia lo que ya hay pintado debajo. Dice si cambió. */
bool GlassSkin::readBackdrop(QPaintEvent* _event)
{
    QPoint offset;
    QPaintDevice* device = QWidgetPrivate::get(m_widget)->redirected(&offset);
    if (!device) {
        return false;
    }
    QImage held;
    const QImage* image = nullptr;
    if (device->devType() == QInternal::Image) {
        image = static_cast<const QImage*>(device);
    } else if (device->devType() == QInternal::Pixmap) {
        held = static_cast<QPixmap*>(device)->toImage();
        image = &held;
    }
    if (!image || image->isNull() || image->depth() != 32) {
        return false;
    }
    const qreal ratio = image->devicePixelRatio();
    const QSize size(qCeil(m_widget->width() * ratio), qCeil(m_widget->height() * ratio));
    const QPoint origin = (QPointF(-offset) * ratio).toPoint();
    // Dentro de un fundido de Qt se pinta en una imagen vacía: ahí no hay fondo que leer.
    {
        const QPoint probe = origin + (QPointF(_event->region().begin()->center()) * ratio).toPoint();
        if (!image->rect().contains(probe)
            || (image->hasAlphaChannel()
                && qAlpha(reinterpret_cast<const QRgb*>(image->constScanLine(probe.y()))[probe.x()]) < 255)) {
            return false;
        }
    }
    bool changed = false;
    if (m_sharp.size() != size || !qFuzzyCompare(m_ratio, ratio)) {
        m_sharp = QImage(size, QImage::Format_RGB32);
        const QColor base = Theme::color().surface;
        m_sharp.fill(base);
        m_ratio = ratio;
        changed = true;
    }
    for (const QRect& part : _event->region()) {
        QRect r = QRectF(QPointF(part.topLeft()) * ratio, QSizeF(part.size()) * ratio).toAlignedRect() & m_sharp.rect();
        r &= image->rect().translated(-origin);
        if (r.isEmpty()) {
            continue;
        }
        const size_t bytes = size_t(r.width()) * 4;
        for (int y = r.top(); y <= r.bottom(); ++y) {
            const uchar* from = image->constScanLine(y + origin.y()) + size_t(r.left() + origin.x()) * 4;
            uchar* to = m_sharp.scanLine(y) + size_t(r.left()) * 4;
            if (std::memcmp(from, to, bytes) != 0) {
                std::memcpy(to, from, bytes);
                changed = true;
            }
        }
    }
    return changed;
}

void GlassSkin::blurBackdrop()
{
    m_cell = std::max(1, qRound(kCell * m_ratio));
    const int w = (m_sharp.width() + m_cell - 1) / m_cell;
    const int h = (m_sharp.height() + m_cell - 1) / m_cell;
    QImage cells(w, h, QImage::Format_RGB32);
    const auto cellBits = reinterpret_cast<QRgb*>(cells.bits());
    const int cellStride = int(cells.bytesPerLine() / 4);
    Parallel::rows(h, 12, [&](int _from, int _to) {
        std::vector<quint32> sum(size_t(w) * 3);
        for (int y = _from; y < _to; ++y) {
            std::fill(sum.begin(), sum.end(), 0);
            // Un renglón sí y uno no: basta para difuminar y cuesta la mitad.
            int rows = 0;
            for (int j = 0; j < m_cell && y * m_cell + j < m_sharp.height(); j += 2, ++rows) {
                const auto in = reinterpret_cast<const QRgb*>(m_sharp.constScanLine(y * m_cell + j));
                for (int x = 0; x < w; ++x) {
                    const int from = x * m_cell, to = std::min(from + m_cell, m_sharp.width());
                    quint32 rb = 0, g = 0;
                    for (int i = from; i < to; ++i) {
                        rb += in[i] & 0xff00ff;
                        g += (in[i] >> 8) & 0xff;
                    }
                    // Hasta 256 píxeles por celda y renglón caben sin que rojo y azul se toquen.
                    const quint32 scale = quint32(m_cell) * 256 / quint32(to - from);
                    sum[size_t(x) * 3] += ((rb >> 16) * scale) >> 8;
                    sum[size_t(x) * 3 + 1] += (g * scale) >> 8;
                    sum[size_t(x) * 3 + 2] += ((rb & 0xffff) * scale) >> 8;
                }
            }
            const quint32 n = quint32(rows * m_cell);
            auto out = cellBits + y * cellStride;
            for (int x = 0; x < w; ++x) {
                out[x] = qRgb(int(sum[size_t(x) * 3] / n), int(sum[size_t(x) * 3 + 1] / n), int(sum[size_t(x) * 3 + 2] / n));
            }
        }
    });
    m_mid = boxBlur(cells, 1, 2);
    m_wide = boxBlur(m_mid, 4, 3);
    ++m_backdrops;
}

void GlassSkin::tintInterior()
{
    const auto& s = Glass::settings();
    const Tint tint(s.light, m_dense, m_vivid);
    const float toMid = float(smooth(0, 0.42, s.frost)), toWide = float(smooth(0.38, 1, s.frost));
    QImage cells(m_mid.size(), QImage::Format_RGB32);
    const auto cellBits = reinterpret_cast<QRgb*>(cells.bits());
    const int cellStride = int(cells.bytesPerLine() / 4);
    Parallel::rows(cells.height(), 24, [&](int _from, int _to) {
        for (int y = _from; y < _to; ++y) {
            const auto mid = reinterpret_cast<const QRgb*>(m_mid.constScanLine(y));
            const auto wide = reinterpret_cast<const QRgb*>(m_wide.constScanLine(y));
            auto out = cellBits + y * cellStride;
            const float down = cells.height() > 1 ? float(y) / (cells.height() - 1) : 0;
            for (int x = 0; x < cells.width(); ++x) {
                const Rgb a = unpack(mid[x]), b = unpack(wide[x]);
                const Rgb c = tint({ a.r + (b.r - a.r) * toWide, a.g + (b.g - a.g) * toWide, a.b + (b.b - a.b) * toWide },
                                   luma(b), down);
                out[x] = qRgb(byte(c.r), byte(c.g), byte(c.b));
            }
        }
    });
    m_interior = QImage(m_sharp.size(), QImage::Format_RGB32);
    QPainter p(&m_interior);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (toMid < 0.999f) {
        // Casi sin esmerilar: se asoma lo nítido, teñido con el mismo tono.
        QImage clear(m_sharp.size(), QImage::Format_RGB32);
        const auto clearBits = reinterpret_cast<QRgb*>(clear.bits());
        const int clearStride = int(clear.bytesPerLine() / 4);
        Parallel::rows(clear.height(), 32, [&](int _from, int _to) {
            for (int y = _from; y < _to; ++y) {
                const auto in = reinterpret_cast<const QRgb*>(m_sharp.constScanLine(y));
                const auto wide = reinterpret_cast<const QRgb*>(m_wide.constScanLine(std::min(y / m_cell, m_wide.height() - 1)));
                auto out = clearBits + y * clearStride;
                for (int x = 0; x < clear.width(); ++x) {
                    const Rgb c = tint(unpack(in[x]), luma(unpack(wide[x / m_cell])), float(y) / clear.height());
                    out[x] = qRgb(byte(c.r), byte(c.g), byte(c.b));
                }
            }
        });
        p.drawImage(0, 0, clear);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.setOpacity(toMid);
    }
    p.drawImage(QRectF(0, 0, cells.width() * m_cell, cells.height() * m_cell), cells);
}

/** Un pedazo de la orilla (_part, en píxeles de la pieza de tamaño _size puesta en _at). */
QImage GlassSkin::strip(const QRect& _part, const QSize& _size, const QPoint& _at) const
{
    QImage image(_part.size(), QImage::Format_ARGB32_Premultiplied);
    const auto& s = Glass::settings();
    const Tint tint(s.light, m_dense, m_vivid);
    const qreal radius = (m_shapeRadius >= 0 ? m_shapeRadius : m_radius);
    const qreal half = std::min(_size.width(), _size.height()) / m_ratio / 2;
    const qreal bevel = std::min(kBevel, std::max(half * 0.95, 4.0));
    const auto edge = edgeFor(std::min(radius, half), bevel, m_ratio);
    const int n = edge->extent;
    const int w = _size.width(), h = _size.height();
    const int sw = m_sharp.width(), sh = m_sharp.height();
    const auto sharp = reinterpret_cast<const QRgb*>(m_sharp.constBits());
    const int sharpStride = int(m_sharp.bytesPerLine() / 4);
    const auto mid = reinterpret_cast<const QRgb*>(m_mid.constBits());
    const auto wide = reinterpret_cast<const QRgb*>(m_wide.constBits());
    const int cellStride = int(m_mid.bytesPerLine() / 4);
    const int cw = m_mid.width(), ch = m_mid.height();
    const float perCell = 1.0f / m_cell;
    const auto outBits = reinterpret_cast<QRgb*>(image.bits());
    const int outStride = int(image.bytesPerLine() / 4);
    // Tramos de unos 12 000 píxeles o más: en una pieza chica, repartir cuesta más que hacerlo.
    Parallel::rows(_part.height(), std::max(1, 12000 / std::max(1, _part.width())), [&](int _from, int _to) {
        for (int j = _from; j < _to; ++j) {
            auto out = outBits + j * outStride;
            const int y = _part.top() + j;
            const bool low = y >= h - y - 1;
            const int fy = low ? h - 1 - y : y;
            const int by = y + _at.y();
            const auto inside = reinterpret_cast<const QRgb*>(m_interior.constScanLine(std::clamp(by, 0, sh - 1)));
            const float down = float(by) / std::max(1, sh - 1);
            for (int i = 0; i < _part.width(); ++i) {
                const int x = _part.left() + i;
                const bool right = x >= w - x - 1;
                const int fx = right ? w - 1 - x : x;
                const int bx = x + _at.x();
                const Bend* bend;
                int glow;
                if (fx < n && fy < n) {
                    bend = &edge->corner[size_t(fy) * n + fx];
                    glow = (right ? 1 : 0) + (low ? 2 : 0);
                } else if (fy < fx) {
                    bend = &edge->top[std::min(fy, n - 1)];
                    glow = low ? 1 : 0;
                } else {
                    bend = &edge->left[std::min(fx, n - 1)];
                    glow = right ? 1 : 0;
                }
                if (bend->cover == 0) {
                    out[i] = 0;
                    continue;
                }
                if (bend->dx == 0 && bend->dy == 0 && bend->shade == 255 && bend->glow[glow] == 0 && bend->cover == 255) {
                    out[i] = 0xff000000 | inside[std::clamp(bx, 0, sw - 1)];
                    continue;
                }
                const int dx = right ? -bend->dx : bend->dx, dy = low ? -bend->dy : bend->dy;
                const int px = std::clamp(bx + dx, 0, sw - 1), py = std::clamp(by + dy, 0, sh - 1);
                const float cx = (px + 0.5f) * perCell - 0.5f, cy = (py + 0.5f) * perCell - 0.5f;
                const Rgb broad = sample(wide, cellStride, cw, ch, cx, cy);
                Rgb c = broad;
                if (bend->sharp + bend->mid > 0) {
                    const float ws = bend->sharp / 255.0f, wm = bend->mid / 255.0f, wb = 1 - ws - wm;
                    const Rgb near = sample(mid, cellStride, cw, ch, cx, cy);
                    c = { broad.r * wb + near.r * wm, broad.g * wb + near.g * wm, broad.b * wb + near.b * wm };
                    if (bend->sharp > 0) {
                        // El vidrio separa un poco los colores: el rojo se dobla menos que el azul.
                        const int rx = std::clamp(bx + dx * 230 / 256, 0, sw - 1), ry = std::clamp(by + dy * 230 / 256, 0, sh - 1);
                        const int ux = std::clamp(bx + dx * 282 / 256, 0, sw - 1), uy = std::clamp(by + dy * 282 / 256, 0, sh - 1);
                        c.r += qRed(sharp[ry * sharpStride + rx]) * ws;
                        c.g += qGreen(sharp[py * sharpStride + px]) * ws;
                        c.b += qBlue(sharp[uy * sharpStride + ux]) * ws;
                    }
                }
                c = tint(c, luma(broad), down);
                const float f = bend->fresnel / 255.0f, m = bend->shade / 255.0f, a = bend->cover / 255.0f;
                const float g = bend->glow[glow];
                const int r8 = byte((c.r + broad.r * f) * m + g * 0.96f);
                const int g8 = byte((c.g + broad.g * f) * m + g * 0.98f);
                const int b8 = byte((c.b + broad.b * f) * m + g);
                if (bend->cover == 255) {
                    out[i] = qRgb(r8, g8, b8);
                } else {
                    out[i] = qRgba(int(r8 * a), int(g8 * a), int(b8 * a), bend->cover);
                }
            }
        }
    });
    return image;
}

void GlassSkin::paint(QPaintEvent* _event)
{
    if (m_opacity <= 0.004) {
        return;
    }
    if (!m_frozen) {
        const bool changed = readBackdrop(_event);
        if (changed) {
            m_stale = true;
            // Lo difuminado se extiende más allá de lo que cambió: la próxima vuelta, completo.
            if (_event->region().boundingRect() != m_widget->rect()) {
                QPointer<QWidget> widget(m_widget);
                QTimer::singleShot(0, m_widget, [widget] {
                    if (widget) {
                        widget->update();
                    }
                });
            }
        }
    }
    if (m_sharp.isNull()) {
        return; // sin fondo que leer todavía
    }
    if (m_stale) {
        blurBackdrop();
        m_stale = false;
        m_tintStale = true;
    }
    if (m_tintStale) {
        tintInterior();
        m_tintStale = false;
        m_strips = {};
    }
    const QRect box = QRectF(shape().topLeft() * m_ratio, shape().size() * m_ratio).toRect();
    if (box.width() < 2 || box.height() < 2) {
        return;
    }
    const qreal radius = m_shapeRadius >= 0 ? m_shapeRadius : m_radius;
    const qreal half = std::min(box.width(), box.height()) / m_ratio / 2;
    const int band = std::min({ int(std::ceil(std::max(std::min(radius, half), kBevel) * m_ratio)),
                                (box.height() + 1) / 2, (box.width() + 1) / 2 });
    const int middle = box.height() - 2 * band;
    if (m_strips.shape != box || m_strips.radius != radius) {
        const QSize size = box.size();
        const QPoint at = box.topLeft();
        m_strips = { box, radius, strip(QRect(0, 0, size.width(), band), size, at),
                     strip(QRect(0, size.height() - band, size.width(), band), size, at), {}, {} };
        if (middle > 0) {
            m_strips.left = strip(QRect(0, band, band, middle), size, at);
            m_strips.right = strip(QRect(size.width() - band, band, band, middle), size, at);
        }
    }
    QPainter p(m_widget);
    p.setRenderHint(QPainter::SmoothPixmapTransform); // a su medida: con esto Qt copia tres veces más rápido (Motion::kExactCopy)
    p.setOpacity(m_opacity);
    const auto put = [&](const QImage& _image, const QPoint& _at) {
        if (!_image.isNull()) {
            p.drawImage(QRectF(QPointF(box.topLeft() + _at) / m_ratio, QSizeF(_image.size()) / m_ratio), _image);
        }
    };
    put(m_strips.top, {});
    put(m_strips.bottom, { 0, box.height() - band });
    put(m_strips.left, { 0, band });
    put(m_strips.right, { box.width() - band, band });
    if (middle > 0 && box.width() > 2 * band) {
        const QRect inner(box.left() + band, box.top() + band, box.width() - 2 * band, middle);
        p.drawImage(QRectF(QPointF(inner.topLeft()) / m_ratio, QSizeF(inner.size()) / m_ratio), m_interior, inner);
    }
}
