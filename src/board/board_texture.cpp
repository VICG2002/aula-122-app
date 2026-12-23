#include "board_texture.h"
#include "theme/memory.h"
#include "theme/turns.h"

#include "theme/sketches.h"

#include "theme/parallel.h"

#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QSaveFile>
#include <QSettings>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTimer>
#include <QCoreApplication>
#include <QPainter>
#include <QPointer>
#include <QGraphicsView>
#include <QWidget>

#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

namespace {
/** Un cuarto: con esto se cuenta siempre, aunque se suelte lo demás. */
constexpr int kKeptTier = 2;
} // namespace

/** Lo que comparten los hilos: sobrevive a la textura si se va con un trabajo en curso. */
struct BoardTexture::Shared {
    QString sketch; //!< dónde va el boceto
    Loader source;
    QSize size; //!< lo que mide entera; vacío = no se sabe, y se lee siempre entera
    QMutex loading; //!< lo tiene quien está leyendo la imagen
    std::atomic<bool> loaded{ false };
    // Con `mutex`:
    QMutex mutex;
    QVector<QImage> levels; //!< del más fino al más chico; nulos los que no se han leído
    int top = 0; //!< el más fino que hay
    int reads = 0; //!< cuántas veces cambió `levels`
    int coming = -1; //!< el nivel que se está leyendo
    QColor average;
    // La exacta en curso.
    qreal pendingScale = 0;
    QImage ready;
    qreal readyScale = 0;
};

BoardTexture::BoardTexture(Loader _load, qreal _texelsPerUnit, const QColor& _placeholder)
    : m_shared(std::make_shared<Shared>())
    , m_texelsPerUnit(_texelsPerUnit)
    , m_placeholder(_placeholder)
{
    m_shared->source = std::move(_load);
}

BoardTexture::~BoardTexture() = default;

void BoardTexture::setImageSize(const QSize& _size)
{
    m_size = _size;
    m_shared->size = _size;
}

void BoardTexture::load(const std::shared_ptr<Shared>& _shared, int _tier)
{
    QMutexLocker lock(&_shared->loading);
    const int tier = _shared->size.isEmpty() ? 0 : _tier;
    {
        QMutexLocker known(&_shared->mutex);
        if (_shared->loaded && _shared->top <= tier) {
            return;
        }
    }
    QImage level = _shared->source(tier);
    if (level.isNull()) {
        return;
    }
    level = std::move(level).convertToFormat(QImage::Format_RGB32);
    // Un nivel que ya se tenía se queda: rehacerlo podría cambiar un punto a media vista.
    QVector<QImage> before;
    {
        QMutexLocker known(&_shared->mutex);
        before = _shared->levels;
    }
    QVector<QImage> levels(tier);
    while (true) {
        const int at = int(levels.size());
        const bool had = at < before.size() && !before.at(at).isNull();
        levels.append(had ? before.at(at) : level);
        level = levels.last();
        if (level.width() < 128 || level.height() < 64) {
            break;
        }
        level = level.scaled(level.width() / 2, level.height() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    // El tono medio: el último nivel, promediado.
    qint64 r = 0, g = 0, b = 0;
    for (int y = 0; y < level.height(); ++y) {
        for (int x = 0; x < level.width(); ++x) {
            const QRgb pixel = level.pixel(x, y);
            r += qRed(pixel);
            g += qGreen(pixel);
            b += qBlue(pixel);
        }
    }
    const qint64 n = qMax<qint64>(1, qint64(level.width()) * level.height());
    if (!_shared->sketch.isEmpty() && !_shared->loaded) {
        const QSize full = _shared->size.isEmpty() ? levels.first().size() : _shared->size;
        for (const auto& one : std::as_const(levels)) {
            if (!one.isNull() && one.width() <= 520) {
                Sketches::keep(_shared->sketch, QStringLiteral("%1x%2").arg(full.width()).arg(full.height()), one, one.width());
                break;
            }
        }
    }
    QMutexLocker known(&_shared->mutex);
    _shared->levels = levels;
    _shared->top = tier;
    ++_shared->reads;
    _shared->average = QColor(int(r / n), int(g / n), int(b / n));
    _shared->loaded = true;
}

int BoardTexture::levelCount() const
{
    int count = 1;
    for (QSize size = m_size; size.width() >= 128 && size.height() >= 64; size /= 2) {
        ++count;
    }
    return m_size.isEmpty() ? int(m_levels.size()) : count;
}

int BoardTexture::firstTier() const
{
    if (m_size.isEmpty()) {
        return 0;
    }
    // La mesa se abre casi siempre al zoom en que se dejó: se lee de una vez la que va a hacer falta.
    const int last = m_shared->sketch.isEmpty() ? 1 : QSettings().value("texturas/" + m_shared->sketch, 1).toInt();
    return std::clamp(last, 0, kKeptTier);
}

int BoardTexture::tier() const
{
    QMutexLocker lock(&m_shared->mutex);
    return m_shared->top;
}

void BoardTexture::enlist()
{
    if (m_member) {
        return;
    }
    m_member = std::make_unique<QObject>();
    Memory::watch(m_member.get(), QStringLiteral("mesas"), [this] { return bytes(); }, [this](Memory::Want _want) {
        const bool shown = m_seenIn && m_seenIn->isVisible();
        if (!ready() || (_want == Memory::Want::Unused && m_sourceUsed.isValid() && m_sourceUsed.elapsed() < Memory::quietMs())) {
            return false;
        }
        return release(!shown);
    });
}

qint64 BoardTexture::bytes() const
{
    qint64 all = m_exact.isNull() ? 0 : qint64(m_exact.width()) * m_exact.height() * 4;
    all += m_stretched.sizeInBytes();
    QMutexLocker lock(&m_shared->mutex);
    for (const auto& one : std::as_const(m_shared->levels)) {
        all += one.sizeInBytes();
    }
    return all;
}

/** Suelta lo fino. Con _hidden no se está viendo; si se ve, solo sobra lo que la exacta ya sustituye. */
bool BoardTexture::release(bool _hidden)
{
    const bool had = !m_stretched.isNull();
    m_stretched = {};
    if (m_size.isEmpty() || (!_hidden && m_exact.isNull())) {
        return had;
    }
    QMutexLocker lock(&m_shared->mutex);
    if (m_shared->top >= kKeptTier || m_shared->coming >= 0 || m_shared->pendingScale > 0 || m_shared->levels.size() <= kKeptTier) {
        return had;
    }
    for (int i = 0; i < kKeptTier; ++i) {
        m_shared->levels[i] = {};
    }
    m_shared->top = kKeptTier;
    ++m_shared->reads;
    lock.unlock();
    adopt();
    return true;
}

void BoardTexture::wake()
{
    if (m_needed >= 0) {
        m_sourceUsed.start();
        need(std::exp2(-m_needed), true, m_seenIn);
    }
}

int BoardTexture::need(qreal _scale, bool _settled, QWidget* _viewport)
{
    m_sourceUsed.start();
    if (_viewport) {
        m_seenIn = _viewport;
    }
    enlist();
    if (m_size.isEmpty()) {
        return 0;
    }
    // En movimiento, la que haría falta un poco más cerca: así llega antes que el zoom.
    const int wanted = levelFor(1.0 / (_settled ? _scale * 0.995 : _scale * 1.4), levelCount());
    if (_settled && wanted != m_needed) {
        m_needed = wanted;
        if (!m_shared->sketch.isEmpty()) {
            QSettings().setValue("texturas/" + m_shared->sketch, std::min(wanted, kKeptTier));
        }
    }
    QMutexLocker lock(&m_shared->mutex);
    const int top = m_shared->top;
    if (wanted >= top || (m_shared->coming >= 0 && m_shared->coming <= wanted)) {
        return top;
    }
    m_shared->coming = wanted;
    lock.unlock();
    const QPointer<QWidget> viewport(m_seenIn);
    Turns::line(Turns::Turn::Seen).start([shared = m_shared, wanted, viewport] {
        load(shared, wanted);
        {
            QMutexLocker lock(&shared->mutex);
            if (shared->coming == wanted) {
                shared->coming = -1;
            }
        }
        Turns::toScreen([viewport] {
            if (viewport) {
                auto view = qobject_cast<QGraphicsView*>(viewport.data());
                view = view ? view : qobject_cast<QGraphicsView*>(viewport->parentWidget());
                if (view) {
                    view->resetCachedContent();
                    view->viewport()->update();
                } else {
                    viewport->update();
                }
            }
        });
    }, 10);
    return top;
}

void BoardTexture::setSketch(const QString& _name)
{
    m_shared->sketch = QStringLiteral("mesa|") + _name;
    QString size; // lo que mide la imagen entera
    const QImage look = Sketches::find(m_shared->sketch, &size);
    m_sketchOf = QSize(size.section('x', 0, 0).toInt(), size.section('x', 1, 1).toInt());
    if (!m_sketchOf.isEmpty()) {
        m_sketch = QPixmap::fromImage(look);
    }
}

void BoardTexture::paintSketch(QPainter* _painter, const QRectF& _sceneRect, qreal _opacity) const
{
    QBrush brush(m_sketch);
    const QSizeF tile = QSizeF(m_sketchOf) / m_texelsPerUnit;
    brush.setTransform(QTransform::fromScale(tile.width() / m_sketch.width(), tile.height() / m_sketch.height()));
    _painter->save();
    _painter->setRenderHint(QPainter::SmoothPixmapTransform);
    _painter->setOpacity(_opacity);
    _painter->fillRect(_sceneRect, brush);
    _painter->restore();
}

void BoardTexture::adopt() const
{
    QMutexLocker lock(&m_shared->mutex);
    if (!m_shared->loaded || m_adopted == m_shared->reads) {
        return;
    }
    m_adopted = m_shared->reads;
    m_levels.clear();
    for (const QImage& level : std::as_const(m_shared->levels)) {
        // Comparte los píxeles con la imagen (no la copia: la foto del corcho pesa 32 MB).
        QImage shared = level;
        m_levels.append(shared.isNull() ? QPixmap() : QPixmap::fromImage(std::move(shared)));
    }
}

void BoardTexture::build() const
{
    if (!m_shared->loaded) {
        load(m_shared, firstTier());
    }
    adopt();
}

void BoardTexture::preload(const std::function<void()>& _done)
{
    if (ready()) {
        if (_done) {
            _done();
        }
        return;
    }
    m_preloading = true;
    Turns::line(Turns::Turn::Seen).start([shared = m_shared, tier = firstTier(), _done] {
        load(shared, tier);
        if (_done && qApp) {
            QMetaObject::invokeMethod(qApp, _done, Qt::QueuedConnection);
        }
    }, 10);
}

bool BoardTexture::ready() const
{
    return m_shared->loaded;
}

QSizeF BoardTexture::tileSize() const
{
    if (!m_size.isEmpty()) {
        return QSizeF(m_size) / m_texelsPerUnit;
    }
    build();
    return QSizeF(m_levels.first().size()) / m_texelsPerUnit;
}

QColor BoardTexture::average() const
{
    build();
    return m_shared->average;
}

int BoardTexture::levelFor(qreal _texelsPerPixel, int _levels)
{
    // El nivel más reducido que todavía tiene al menos un píxel por píxel de pantalla.
    if (_texelsPerPixel <= 1.0 || _levels <= 1) {
        return 0;
    }
    const int level = int(std::floor(std::log2(_texelsPerPixel)));
    return qBound(0, level, _levels - 1);
}

QPixmap BoardTexture::levelPixmap(qreal _pixelsPerUnit, bool _settled, QWidget* _viewport)
{
    build();
    const qreal scale = qMax<qreal>(1e-6, _pixelsPerUnit) / m_texelsPerUnit;
    const int top = need(scale, _settled, _viewport);
    adopt();
    return m_levels.at(std::max(top, levelFor(1.0 / scale, int(m_levels.size()))));
}

const QPixmap* BoardTexture::exact(qreal _scale, qreal _ratio, QWidget* _viewport)
{
    // _scale: píxeles de pantalla por píxel de la foto.
    const auto close = [_scale](qreal _other) { return _other > 0 && std::abs(_other / _scale - 1.0) < 0.005; };
    if (close(1.0) && !m_levels.first().isNull()) {
        // La foto mide justo lo que la pantalla pide: es la exacta.
        m_sourceUsed.start();
        m_levels.first().setDevicePixelRatio(_ratio);
        return &m_levels.first();
    }
    {
        QMutexLocker lock(&m_shared->mutex);
        if (!m_shared->ready.isNull()) {
            // Llegó una del otro hilo.
            m_exact = QPixmap::fromImage(std::move(m_shared->ready));
            m_exactScale = m_shared->readyScale;
            m_shared->ready = QImage();
            m_shared->readyScale = 0;
        }
        if (close(m_exactScale)) {
            m_exact.setDevicePixelRatio(_ratio);
            return &m_exact;
        }
        if (close(m_shared->pendingScale)) {
            return nullptr; // ya se está haciendo
        }
    }
    // Hace falta la foto: si la que hay se queda corta, primero esa (al llegar se vuelve a pintar y a pedir la exacta).
    const int fits = levelFor(1.0 / (_scale * 0.995), int(m_levels.size()));
    if (need(_scale, true, _viewport) > fits) {
        return nullptr;
    }
    const QSize full = m_size.isEmpty() ? m_levels.first().size() : m_size;
    const QSize size(qMax(8, qRound(full.width() * _scale)), qMax(8, qRound(full.height() * _scale)));
    // Desde el nivel apenas mayor (menos trabajo) cuando lo hay.
    QImage source;
    {
        QMutexLocker lock(&m_shared->mutex);
        source = m_shared->levels.value(fits);
        if (source.isNull()) {
            return nullptr;
        }
        m_shared->pendingScale = _scale;
    }
    QPointer<QWidget> viewport(_viewport);
    Turns::line(Turns::Turn::Seen).start([shared = m_shared, source, size, _scale, viewport] {
        QImage scaled = source.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        {
            QMutexLocker lock(&shared->mutex);
            if (shared->pendingScale != _scale) {
                return; // ya se pidió otra
            }
            shared->ready = std::move(scaled);
            shared->readyScale = _scale;
            shared->pendingScale = 0;
        }
        QMetaObject::invokeMethod(qApp, [viewport] {
            if (auto view = qobject_cast<QGraphicsView*>(viewport.data())) {
                view->resetCachedContent(); // guarda el fondo ya pintado: hay que rehacerlo
                view->viewport()->update();
            } else if (viewport) {
                viewport->update();
            }
        }, Qt::QueuedConnection);
    });
    return nullptr;
}

void BoardTexture::waitForExact()
{
    Turns::line(Turns::Turn::Seen).waitForDone();
}

bool BoardTexture::exactPending() const
{
    QMutexLocker lock(&m_shared->mutex);
    return m_shared->pendingScale > 0 || !m_shared->ready.isNull();
}

/**
 * La textura estirada, repartida entre núcleos: con mil fotos, estirarla con QPainter era más de la mitad de
 * cada cuadro. Dice falso si no puede (la vista girada, otro formato) y se pinta como siempre.
 */
bool BoardTexture::paintStretched(QPainter* _painter, const QRectF& _sceneRect, const QImage& _texture, qreal _ratio,
                                  bool _smooth)
{
    const QTransform world = _painter->transform();
    if (world.type() > QTransform::TxScale || world.m11() <= 0 || world.m22() <= 0 || _texture.format() != QImage::Format_RGB32) {
        return false;
    }
    const QRectF seen = world.mapRect(_sceneRect);
    const QRect area = QRectF(seen.topLeft() * _ratio, seen.size() * _ratio).toAlignedRect();
    if (area.isEmpty()) {
        return true;
    }
    if (area.width() > 16000 || area.height() > 16000) {
        return false;
    }
    if (m_stretched.width() < area.width() || m_stretched.height() < area.height()) {
        m_stretched = QImage(area.size().expandedTo(m_stretched.size()), QImage::Format_RGB32);
    }
    // De píxel de pantalla a píxel de la textura, que se repite: en qué columna (o renglón) cae y cuánto le
    // toca de la siguiente (0 a 256).
    struct Place {
        int at, next, part;
    };
    const auto places = [&](int _from, int _count, qreal _origin, qreal _scale, qreal _tile, int _texels) {
        std::vector<Place> made;
        made.reserve(size_t(_count));
        const qreal step = _texels / (_tile * _scale * _ratio);
        for (int i = 0; i < _count; ++i) {
            qreal t = (_from + i + 0.5 - _origin * _ratio) * step - (_smooth ? 0.5 : 0);
            t -= std::floor(t / _texels) * _texels;
            const int at = std::min(int(t), _texels - 1);
            made.push_back({ at, at + 1 < _texels ? at + 1 : 0, int((t - at) * 256) });
        }
        return made;
    };
    const QSizeF tile = tileSize();
    const auto columns = places(area.left(), area.width(), world.dx(), world.m11(), tile.width(), _texture.width());
    const auto lines = places(area.top(), area.height(), world.dy(), world.m22(), tile.height(), _texture.height());
    const auto in = reinterpret_cast<const QRgb*>(_texture.constBits());
    const qsizetype inStride = _texture.bytesPerLine() / 4;
    const auto out = reinterpret_cast<QRgb*>(m_stretched.bits());
    const qsizetype outStride = m_stretched.bytesPerLine() / 4;
    const int width = area.width();
    Parallel::rows(area.height(), 64, [&](int _from, int _to) {
        const auto mix = [](QRgb _a, QRgb _b, uint _part) { // dos colores a la vez; _part, de 0 a 256
            const uint rb = ((_a & 0xff00ff) * (256 - _part) + (_b & 0xff00ff) * _part) >> 8;
            const uint g = ((_a & 0x00ff00) * (256 - _part) + (_b & 0x00ff00) * _part) >> 8;
            return (rb & 0xff00ff) | (g & 0x00ff00);
        };
        for (int y = _from; y < _to; ++y) {
            const Place& line = lines[size_t(y)];
            const QRgb* top = in + line.at * inStride;
            const QRgb* low = in + line.next * inStride;
            QRgb* to = out + y * outStride;
            if (!_smooth) {
                for (int x = 0; x < width; ++x) {
                    to[x] = top[columns[size_t(x)].at];
                }
                continue;
            }
            for (int x = 0; x < width; ++x) {
                const Place& c = columns[size_t(x)];
                to[x] = 0xff000000
                    | mix(mix(top[c.at], top[c.next], uint(c.part)), mix(low[c.at], low[c.next], uint(c.part)), uint(line.part));
            }
        }
        paintOver(_from, _to, area, world, _ratio);
    });
    m_overDone = m_over;
    _painter->save();
    _painter->resetTransform();
    _painter->setRenderHint(QPainter::SmoothPixmapTransform); // a su medida: Motion::kExactCopy
    _painter->drawImage(QRectF(QPointF(area.topLeft()) / _ratio, QSizeF(area.size()) / _ratio), m_stretched,
                        QRectF(QPointF(), QSizeF(area.size())));
    _painter->restore();
    return true;
}

void BoardTexture::paintOver(int _from, int _to, const QRect& _area, const QTransform& _world, qreal _ratio)
{
    if (!m_over || _to <= _from) {
        return;
    }
    // Solo este tramo: el resto de la imagen lo están escribiendo otros núcleos.
    QImage band(m_stretched.bits() + _from * m_stretched.bytesPerLine(), _area.width(), _to - _from, m_stretched.bytesPerLine(),
                QImage::Format_RGB32);
    QPainter p(&band);
    p.setTransform(_world * QTransform::fromScale(_ratio, _ratio) * QTransform::fromTranslate(-_area.x(), -_area.y() - _from));
    (*m_over)(&p, p.transform().inverted().mapRect(QRectF(band.rect())));
}

bool BoardTexture::paint(QPainter* _painter, const QRectF& _sceneRect, qreal _zoom, qreal _ratio, bool _settled, QWidget* _viewport,
                         const Over& _over)
{
    m_over = _over && m_sketch.isNull() ? &_over : nullptr; // con el boceto fundiéndose encima, no: los taparía
    m_overDone = false;
    paint(_painter, _sceneRect, _zoom, _ratio, _settled, _viewport);
    m_over = nullptr;
    return m_overDone;
}

void BoardTexture::paint(QPainter* _painter, const QRectF& _sceneRect, qreal _zoom, qreal _ratio,
                         bool _settled, QWidget* _viewport)
{
    const QPointer<QWidget> target(_viewport);
    const auto again = [target] {
        // El tapete guarda su fondo ya pintado: hay que decirle que cambió.
        if (target) {
            auto view = qobject_cast<QGraphicsView*>(target.data());
            view = view ? view : qobject_cast<QGraphicsView*>(target->parentWidget());
            if (view) {
                view->resetCachedContent();
                view->viewport()->update();
            } else {
                target->update();
            }
        }
    };
    if (!ready() && (m_preloading || (!m_sketch.isNull() && _viewport))) {
        if (m_sketch.isNull()) {
            _painter->fillRect(_sceneRect, m_placeholder);
        } else {
            paintSketch(_painter, _sceneRect, 1);
            m_sketchSeen = true;
        }
        if (!m_preloading) {
            preload(again);
        }
        return;
    }
    build();
    if (!m_sketch.isNull()) {
        constexpr int kEnterMs = 180;
        if (!m_sketchSeen || (m_entering.isValid() && m_entering.elapsed() >= kEnterMs)) {
            m_sketch = {};
        } else {
            if (!m_entering.isValid()) {
                m_entering.start();
            }
            QTimer::singleShot(12, qApp, again);
        }
    }
    const auto over = qScopeGuard([&] {
        if (!m_sketch.isNull()) {
            paintSketch(_painter, _sceneRect, 1 - std::min(1.0, m_entering.elapsed() / 180.0));
        }
    });
    const QSizeF tile = tileSize();
    // Píxeles de pantalla por píxel de la foto.
    const qreal scale = _zoom * _ratio / m_texelsPerUnit;

    if (_viewport) {
        m_seenIn = _viewport;
    }
    if (_settled && scale <= 1.005) {
        if (const QPixmap* pixmap = exact(scale, _ratio, _viewport)) {
            // A la medida exacta: se pinta en píxeles de pantalla, sin volver a escalar.
            _painter->save();
            const QTransform world = _painter->transform();
            _painter->resetTransform();
            const QPointF origin = world.map(QPointF(0, 0));
            const QRectF visible = world.mapRect(_sceneRect);
            const qreal w = pixmap->width() / _ratio;
            const qreal h = pixmap->height() / _ratio;
            const int i0 = int(std::floor((visible.left() - origin.x()) / w));
            const int i1 = int(std::floor((visible.right() - origin.x()) / w));
            const int j0 = int(std::floor((visible.top() - origin.y()) / h));
            const int j1 = int(std::floor((visible.bottom() - origin.y()) / h));
            const QRect area = QRectF(visible.topLeft() * _ratio, visible.size() * _ratio).toAlignedRect();
            if (m_over && world.type() <= QTransform::TxScale && !area.isEmpty() && area.width() < 16000 && area.height() < 16000) {
                if (m_stretched.width() < area.width() || m_stretched.height() < area.height()) {
                    m_stretched = QImage(area.size().expandedTo(m_stretched.size()), QImage::Format_RGB32);
                }
                QImage tile = pixmap->toImage();
                tile.setDevicePixelRatio(1);
                uchar* const bits = m_stretched.bits();
                const auto step = m_stretched.bytesPerLine();
                Parallel::rows(area.height(), 64, [&](int _from, int _to) {
                    QImage band(bits + _from * step, area.width(), _to - _from, step, QImage::Format_RGB32);
                    QPainter p(&band);
                    for (int j = j0; j <= j1; ++j) {
                        for (int i = i0; i <= i1; ++i) {
                            p.drawImage(QPoint(qRound((origin.x() + i * w) * _ratio) - area.x(),
                                               qRound((origin.y() + j * h) * _ratio) - area.y() - _from), tile);
                        }
                    }
                    p.end();
                    paintOver(_from, _to, area, world, _ratio);
                });
                m_overDone = true;
                _painter->setRenderHint(QPainter::SmoothPixmapTransform); // a su medida: Motion::kExactCopy
                _painter->drawImage(QRectF(QPointF(area.topLeft()) / _ratio, QSizeF(area.size()) / _ratio), m_stretched,
                                    QRectF(QPointF(), QSizeF(area.size())));
                _painter->restore();
                return;
            }
            for (int j = j0; j <= j1; ++j) {
                for (int i = i0; i <= i1; ++i) {
                    const qreal x = std::round((origin.x() + i * w) * _ratio) / _ratio;
                    const qreal y = std::round((origin.y() + j * h) * _ratio) / _ratio;
                    _painter->drawPixmap(QPointF(x, y), *pixmap);
                }
            }
            _painter->restore();
            return;
        }
    }

    // En movimiento (o mientras se hace la exacta): la última exacta si es parecida, o el nivel
    // que queda apenas más chico que la pantalla (se estira un poco y se ve suave; el más grande
    // se encogería sin promediar y centellearía).
    const int top = need(scale, _settled, _viewport);
    adopt();
    const QPixmap* pixmap = nullptr;
    if (!m_exact.isNull() && std::abs(m_exactScale / scale - 1.0) < 0.25) {
        pixmap = &m_exact;
    } else {
        int level = levelFor(1.0 / scale, int(m_levels.size()));
        if (scale < 1.0 && level + 1 < m_levels.size() && std::exp2(-(level + 1)) >= scale * 0.75) {
            ++level;
        }
        level = std::max(level, top);
        pixmap = &m_levels.at(level);
        // La fina viene en camino: mejor la exacta de hace un momento, si alcanza a ser más nítida que lo que hay.
        if (!m_exact.isNull() && std::exp2(-level) < scale * 0.7 && m_exactScale > std::exp2(-level)) {
            pixmap = &m_exact;
        }
    }
    // En movimiento, sin suavizar: el nivel ya está a menos de 1,33 veces el tamaño de pantalla y
    // la mesa es grano, no se nota; suavizar la vista entera era el 40 % de cada cuadro del zoom
    // con muchas fotos. Quieto, la exacta (arriba), nítida. Más cerca que la foto, siempre
    // suavizada: borrosa, nunca en cuadritos.
    const bool smooth = _settled || pixmap->width() * 1.2 < tile.width() * _zoom * _ratio;
    if (paintStretched(_painter, _sceneRect, pixmap->toImage(), _ratio, smooth)) {
        return;
    }
    const QRectF source(QPointF(), QSizeF(pixmap->size()));
    _painter->save();
    _painter->setRenderHint(QPainter::SmoothPixmapTransform, smooth);
    const int i0 = int(std::floor(_sceneRect.left() / tile.width()));
    const int i1 = int(std::floor(_sceneRect.right() / tile.width()));
    const int j0 = int(std::floor(_sceneRect.top() / tile.height()));
    const int j1 = int(std::floor(_sceneRect.bottom() / tile.height()));
    for (int j = j0; j <= j1; ++j) {
        for (int i = i0; i <= i1; ++i) {
            _painter->drawPixmap(QRectF(QPointF(i * tile.width(), j * tile.height()), tile), *pixmap,
                                 source);
        }
    }
    _painter->restore();
}
