#include "desk.h"
#include "memory.h"
#include "turns.h"

#include "projects/cutting_mat.h"
#include "theme/textures.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QPointer>
#include <QRadialGradient>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>

#include <utility>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

/** Súbelo si cambia cómo se ve el vinil: la imagen guardada en la caché se rehace. */
constexpr int kVinylVersion = 1;
/** Lo que mide un centímetro de vinil, en píxeles de la imagen. */
constexpr double kPixelsPerCm = 63;
/** El gris medio del vinil: ahí el color queda como se eligió. */
constexpr double kMiddle = 0.549;

/** Ruido de corrido (sin repetirse) sobre toda la imagen. */
struct Noise {
    int nx, ny;
    double step;
    std::vector<double> v;
    Noise(const QSize& _size, double _cell, QRandomGenerator& _random)
        : nx(int(_size.width() / _cell) + 3)
        , ny(int(_size.height() / _cell) + 3)
        , step(1 / _cell)
        , v(size_t(nx) * ny)
    {
        for (auto& x : v) {
            x = _random.generateDouble();
        }
    }
    double at(double _x, double _y) const
    {
        _x = std::clamp(_x * step, 0.0, nx - 2.001);
        _y = std::clamp(_y * step, 0.0, ny - 2.001);
        const int i = int(_x), j = int(_y);
        const double u = _x - i, w = _y - j, su = u * u * (3 - 2 * u), sw = w * w * (3 - 2 * w);
        const auto g = [&](int _a, int _b) { return v[size_t(_b) * nx + _a]; };
        return (g(i, j) * (1 - su) + g(i + 1, j) * su) * (1 - sw) + (g(i, j + 1) * (1 - su) + g(i + 1, j + 1) * su) * sw;
    }
};

/** Los granitos del vinil: centros al azar, sin ejes, para que no se adivine una cuadrícula. */
struct Pebbles {
    int nx, ny;
    double cell;
    std::vector<QPointF> at;
    Pebbles(const QSize& _size, double _cell, QRandomGenerator& _random)
        : nx(int(_size.width() / _cell) + 5)
        , ny(int(_size.height() / _cell) + 5)
        , cell(_cell)
        , at(size_t(nx) * ny)
    {
        for (auto& p : at) {
            const double x = _random.generateDouble();
            p = QPointF(x, _random.generateDouble());
        }
    }
    float height(double _x, double _y) const
    {
        _x = _x / cell + 2;
        _y = _y / cell + 2;
        const int i = int(_x), j = int(_y);
        double a = 9, b = 9;
        for (int v = std::max(0, j - 1); v <= std::min(ny - 1, j + 1); ++v) {
            for (int u = std::max(0, i - 1); u <= std::min(nx - 1, i + 1); ++u) {
                const QPointF& o = at[size_t(v) * nx + u];
                const double dx = u + o.x() - _x, dy = v + o.y() - _y, d = dx * dx + dy * dy;
                if (d < a) {
                    b = a;
                    a = d;
                } else if (d < b) {
                    b = d;
                }
            }
        }
        const double e = std::min(1.0, (std::sqrt(b) - std::sqrt(a)) * 1.7);
        return float(e * (2 - e));
    }
};

/**
 * El vinil, en gris: el grano se calcula de corrido y la piel de la foto (si está) va en parches al
 * azar, girados y fundidos por la orilla. Nada se repite en toda la pantalla.
 */
QImage makeVinyl(const QSize& _size)
{
    QRandomGenerator random(122);
    const int w = _size.width(), h = _size.height();
    QImage skin(_size, QImage::Format_ARGB32_Premultiplied);
    skin.fill(QColor(128, 128, 128));
    const QImage photo = Textures::image("tapete-piel");
    if (!photo.isNull()) {
        QPainter p(&skin);
        p.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);
        constexpr int side = 760;
        const int count = std::max(30, int(90.0 * w * h / (2800.0 * 1750.0)));
        for (int n = 0; n < count; ++n) {
            QImage patch(side, side, QImage::Format_ARGB32_Premultiplied);
            patch.fill(Qt::transparent);
            QPainter q(&patch);
            q.setRenderHint(QPainter::SmoothPixmapTransform);
            q.translate(side / 2, side / 2);
            q.rotate(random.generateDouble() * 360);
            const double s = 12 * kPixelsPerCm / photo.width() * (0.85 + 0.4 * random.generateDouble());
            q.scale(random.bounded(2) ? s : -s, s);
            QBrush b(photo);
            const int bx = random.bounded(photo.width());
            b.setTransform(QTransform::fromTranslate(bx, random.bounded(photo.height())));
            q.fillRect(QRectF(-side / s, -side / s, 2 * side / s, 2 * side / s), b);
            q.resetTransform();
            q.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            QRadialGradient g(side / 2, side / 2, side / 2);
            g.setColorAt(0, Qt::black);
            g.setColorAt(0.45, Qt::black);
            g.setColorAt(1, Qt::transparent);
            q.fillRect(patch.rect(), g);
            q.end();
            const double x = random.generateDouble() * (w + side) - side;
            p.drawImage(QPointF(x, random.generateDouble() * (h + side) - side), patch);
        }
    }
    const Pebbles pebbles(_size, 0.105 * kPixelsPerCm, random);
    const Noise blot(_size, 5.1 * kPixelsPerCm, random), wide(_size, 11.3 * kPixelsPerCm, random);
    std::vector<float> rise(size_t(w + 3) * (h + 3));
    for (int y = 0; y < h + 3; ++y) {
        for (int x = 0; x < w + 3; ++x) {
            rise[size_t(y) * (w + 3) + x] = pebbles.height(x, y);
        }
    }
    QImage image(_size, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y) {
        auto out = reinterpret_cast<QRgb*>(image.scanLine(y));
        const auto sk = reinterpret_cast<const QRgb*>(skin.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const double slope = rise[size_t(y) * (w + 3) + x] - rise[size_t(y + 2) * (w + 3) + x + 2];
            const double soft = (blot.at(x, y) - 0.5) * 0.045 + (wide.at(x, y) - 0.5) * 0.05;
            const double v = kMiddle + 0.062 * slope + 0.22 * (qGreen(sk[x]) / 255.0 - 0.5) + soft;
            const int g = std::clamp(int(255 * v), 0, 255);
            out[x] = qRgb(g, g, g);
        }
    }
    // Roces en manojos, cada uno distinto.
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(kPixelsPerCm, kPixelsPerCm);
    for (int i = 0; i < 26; ++i) {
        const double ax = random.generateDouble() * w / kPixelsPerCm;
        const QPointF at(ax, random.generateDouble() * h / kPixelsPerCm);
        const double t = random.generateDouble() * M_PI;
        const QPointF d(std::cos(t), std::sin(t)), n(-d.y(), d.x());
        const int m = 2 + random.bounded(7);
        for (int j = 0; j < m; ++j) {
            const QPointF f = at + n * (.04 * j) + d * (random.generateDouble() * .3);
            const int alpha = 14 + random.bounded(28);
            p.setPen(QPen(QColor(255, 255, 255, alpha), .007 + .01 * random.generateDouble(), Qt::SolidLine, Qt::RoundCap));
            p.drawLine(f, f + d * (.3 + 1.1 * random.generateDouble()));
        }
    }
    p.end();
    return image;
}

QImage vinylImage(const QSize& _size)
{
    const QFileInfo photo(Textures::folder() + "/tapete-piel.png");
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/mesa";
    const QString file = QStringLiteral("%1/vinil-%2-%3x%4-%5.jpg").arg(folder).arg(kVinylVersion)
                             .arg(_size.width()).arg(_size.height())
                             .arg(photo.exists() ? photo.lastModified().toSecsSinceEpoch() : 0);
    QImage image(file);
    if (image.size() == _size) {
        return image.convertToFormat(QImage::Format_RGB32);
    }
    image = makeVinyl(_size);
    if (QDir().mkpath(folder)) {
        QSaveFile out(file);
        if (out.open(QIODevice::WriteOnly) && image.save(&out, "JPG", 88)) {
            out.commit();
        }
    }
    return image;
}

/** La foto del corcho, de orilla a orilla: una sola vez, sin repetirse. */
QImage corkImage(const QSize& _size)
{
    const QImage photo(":/images/corcho.jpg");
    if (photo.isNull()) {
        QImage flat(_size, QImage::Format_RGB32);
        flat.fill(QColor("#B38B5D"));
        return flat;
    }
    const QSize scaled = photo.size().scaled(_size, Qt::KeepAspectRatioByExpanding);
    if (scaled.width() >= photo.width()) {
        return photo.scaled(scaled, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
            .copy(QRect(QPoint(), _size)).convertToFormat(QImage::Format_RGB32);
    }
    // El grano, a la mitad de la foto como mínimo: más chico se ve ruido.
    return photo.copy(QRect(QPoint((photo.width() - _size.width()) / 2, (photo.height() - _size.height()) / 2), _size))
        .convertToFormat(QImage::Format_RGB32);
}

QImage textureFor(const QString& _kind, const QSize& _size)
{
    if (_kind == QLatin1String("corcho")) {
        return corkImage(_size);
    }
    if (_kind == QLatin1String("azul") || _kind == QLatin1String("verde")) {
        return CuttingMat::still(_kind == QLatin1String("verde"), _size);
    }
    return vinylImage(_size);
}

QString validKind(const QString& _kind)
{
    static const QStringList kinds{ "vinil", "corcho", "azul", "verde" };
    return kinds.contains(_kind) ? _kind : kinds.first();
}

} // namespace

Desk* Desk::instance()
{
    static Desk* desk = new Desk;
    return desk;
}

Desk::Desk()
{
    const QSettings s;
    m_kind = validKind(s.value("mesa/tipo").toString());
    m_vinyl = QColor(s.value("mesa/vinil").toString());
    if (m_vinyl == QColor("#7a3b3f")) {
        m_vinyl = QColor("#8f1232"); // el «Vino» de antes, apagado; ahora es rojo vino (el autor, 21-dic)
    }
    if (!m_vinyl.isValid()) {
        m_vinyl = QColor(vinylColors().first().first);
    }
    if (qApp) {
        setParent(qApp); // la imagen se suelta antes de cerrar la pantalla
        // Sin oscurecer solo sirve para cambiarle el color: quieta, basta con la que se ve.
        Memory::watch(this, QStringLiteral("mesa de los documentos"),
                      [this] { return qint64(m_texture.sizeInBytes()) + qint64(m_pixmap.width()) * m_pixmap.height() * 4; },
                      [this](Memory::Want _want) {
                          if (m_texture.isNull() || m_composing || !ready()
                              || (_want == Memory::Want::Unused && m_used.elapsed() < Memory::quietMs())) {
                              return false;
                          }
                          m_texture = {};
                          return true;
                      });
    }
}

const QList<QPair<QString, QString>>& Desk::vinylColors()
{
    static const QList<QPair<QString, QString>> colors{
        { "#2b2d33", tr("Negro") }, { "#5d6470", tr("Grafito") }, { "#8a8f98", tr("Gris claro") }, { "#33517a", tr("Azul marino") },
        { "#2f6b5a", tr("Verde botella") }, { "#8f1232", tr("Rojo vino") }, { "#8a6a45", tr("Tabaco") },
        { "#6a5580", tr("Ciruela") },
    };
    return colors;
}

qreal Desk::defaultDarkness(const QString& _kind)
{
    return _kind == QLatin1String("vinil") ? 0.24 : _kind == QLatin1String("corcho") ? 0.56 : 0.50;
}

qreal Desk::darkness() const
{
    return std::clamp(QSettings().value("mesa/oscuro-" + m_kind, defaultDarkness(m_kind)).toDouble(), 0.0, 0.85);
}

void Desk::setKind(const QString& _kind)
{
    const QString kind = validKind(_kind);
    if (kind == m_kind) {
        return;
    }
    m_kind = kind;
    QSettings().setValue("mesa/tipo", kind);
    if (!m_wanted.isEmpty()) {
        request(m_wanted);
    }
}

void Desk::setVinyl(const QColor& _color)
{
    if (!_color.isValid() || _color == m_vinyl) {
        return;
    }
    m_fade = true;
    previewVinyl(_color);
}

void Desk::previewVinyl(const QColor& _color)
{
    if (!_color.isValid() || _color == m_vinyl) {
        return;
    }
    m_vinyl = _color;
    QSettings().setValue("mesa/vinil", _color.name());
    compose();
}

void Desk::setDarkness(qreal _darkness)
{
    QSettings().setValue("mesa/oscuro-" + m_kind, std::clamp(_darkness, 0.0, 0.85));
    compose();
}

QColor Desk::average() const
{
    const QColor base = m_kind == QLatin1String("vinil") ? m_vinyl
        : m_kind == QLatin1String("corcho")  ? QColor("#B38B5D")
        : m_kind == QLatin1String("verde")   ? QColor(0x1f, 0x6a, 0x47)
                                             : QColor(66, 148, 204);
    const qreal d = darkness();
    return QColor(int(base.red() * (1 - d) + 8 * d), int(base.green() * (1 - d) + 9 * d),
                  int(base.blue() * (1 - d) + 12 * d));
}

void Desk::request(const QSize& _pixels, bool _repaint)
{
    m_wanted = _pixels;
    if (m_textureKind == m_kind && m_texture.size() == _pixels) {
        compose();
        return;
    }
    if (!_repaint && m_shownKind == m_kind && m_pixmap.size() == _pixels) {
        return; // ya está pintada; la textura se soltó
    }
    const QString key = QStringLiteral("%1/%2x%3").arg(m_kind).arg(_pixels.width()).arg(_pixels.height());
    if (m_loading == key) {
        return;
    }
    m_loading = key;
    QPointer<Desk> self(this);
    Turns::line(Turns::Turn::Seen).start([self, key, kind = m_kind, _pixels] {
        const QImage texture = textureFor(kind, _pixels);
        if (!qApp) {
            return;
        }
        QMetaObject::invokeMethod(qApp, [self, key, kind, texture] {
            if (!self || self->m_loading != key) {
                return; // mientras se hacía, se eligió otra
            }
            self->m_loading.clear();
            self->m_texture = texture;
            self->m_textureKind = kind;
            self->compose(true);
        }, Qt::QueuedConnection);
    });
}

/** La textura, teñida (con el vinil) y oscurecida. */
static QImage shaded(const QImage& _texture, const QColor& _vinyl, qreal d)
{
    QImage image(_texture.size(), QImage::Format_RGB32);
    const bool vinyl = _vinyl.isValid();
    // Una tabla por color: teñir y oscurecer cuesta una lectura por canal.
    QRgb reds[256], greens[256], blues[256];
    const QColor tint = vinyl ? _vinyl : QColor(Qt::white);
    for (int i = 0; i < 256; ++i) {
        const double k = vinyl ? i / (255 * kMiddle) : i / 255.0;
        const auto shade = [&](int _c, int _dark) {
            return uint(std::clamp(int(_c * k * (1 - d) + _dark * d + 0.5), 0, 255));
        };
        reds[i] = shade(tint.red(), 8) << 16;
        greens[i] = shade(tint.green(), 9) << 8;
        blues[i] = shade(tint.blue(), 12);
    }
    for (int y = 0; y < image.height(); ++y) {
        const auto in = reinterpret_cast<const QRgb*>(_texture.constScanLine(y));
        auto out = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            out[x] = 0xff000000 | reds[qRed(in[x])] | greens[qGreen(in[x])] | blues[qBlue(in[x])];
        }
    }
    return image;
}

void Desk::compose(bool _fade)
{
    m_fade = m_fade || _fade;
    m_used.start();
    if (m_texture.isNull() && m_shownKind == m_kind && !m_wanted.isEmpty()) {
        request(m_wanted, true); // se había soltado: al llegar se compone con el color de ese momento
        return;
    }
    if (m_texture.isNull() || m_textureKind != m_kind) {
        emit changed();
        return;
    }
    if (m_composing) {
        m_again = true; // al terminar la que se está haciendo, la última que se pidió
        return;
    }
    // En otro hilo: a 2× son 30 ms, y al arrastrar el deslizador se pide en cada paso.
    m_composing = true;
    QPointer<Desk> self(this);
    Turns::line(Turns::Turn::Seen).start(
        [self, texture = m_texture, kind = m_kind, color = m_kind == QLatin1String("vinil") ? m_vinyl : QColor(), d = darkness()] {
            QImage image = shaded(texture, color, d);
            if (!qApp) {
                return;
            }
            QMetaObject::invokeMethod(qApp, [self, kind, image = std::move(image)]() mutable {
                if (!self) {
                    return;
                }
                self->m_composing = false;
                const bool again = std::exchange(self->m_again, false);
                if (kind == self->m_kind) {
                    if (std::exchange(self->m_fade, false)) {
                        emit self->aboutToChange();
                    }
                    self->m_pixmap = QPixmap::fromImage(std::move(image));
                    self->m_shownKind = kind;
                    emit self->changed();
                }
                if (again || kind != self->m_kind) {
                    self->compose();
                }
            }, Qt::QueuedConnection);
        }, 5);
}

void Desk::prepare(const QWidget* _widget)
{
    const qreal ratio = _widget->devicePixelRatioF();
    const QWidget* window = _widget->window();
    // Del tamaño de la pantalla: agrandar la ventana no rehace nada.
    QSize points = window->size();
    if (const auto screen = _widget->screen()) {
        points = points.expandedTo(screen->size());
    }
    const QSize pixels = (QSizeF(points) * ratio).toSize();
    if (m_wanted != pixels) {
        request(pixels);
    }
}

void Desk::paint(QPainter* _painter, const QWidget* _widget, const QRect& _rect)
{
    prepare(_widget);
    const qreal ratio = _widget->devicePixelRatioF();
    const QWidget* window = _widget->window();
    if (m_pixmap.isNull()) {
        _painter->fillRect(_rect, average());
        return;
    }
    const QPointF at = _widget->mapTo(window, _rect.topLeft());
    const QRectF source(at * ratio, QSizeF(_rect.size()) * ratio);
    if (!QRectF(m_pixmap.rect()).contains(source)) {
        _painter->fillRect(_rect, average()); // llega la del tamaño nuevo
    }
    _painter->drawPixmap(QRectF(_rect), m_pixmap, source);
}
