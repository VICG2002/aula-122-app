#include "editor/pdf_pages.h"
#include "theme/memory.h"
#include "theme/turns.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>
#include <QPdfDocument>
#include <QPdfSelection>
#include <QPointer>

#include <algorithm>
#include <cmath>

namespace {

const qint64 kMostBytes = Memory::share(160);
constexpr int kMostWaiting = 10;
constexpr qreal kLetter = 792; //!< el lado largo de una carta, en puntos

/** De una en una: el lector de PDF trabaja así, y con más solo se estorbarían. */
Turns::Line& turns()
{
    static auto line = new Turns::Line(Turns::Turn::Seen, 1); // vive lo que la app
    return *line;
}

QImage draw(QPdfDocument* _document, int _page, int _width, const QSizeF& _size)
{
    const QSize pixels(_width, std::max(1, qRound(_width * _size.height() / _size.width())));
    const QImage ink = _document->render(_page, pixels);
    if (ink.isNull()) {
        return {};
    }
    QImage sheet(pixels, QImage::Format_RGB32); // el papel de un PDF es blanco
    sheet.fill(Qt::white);
    QPainter painter(&sheet);
    painter.drawImage(0, 0, ink);
    return sheet;
}

/**
 * Los renglones de unos pedazos de texto. Muchos PDF dan una caja por letra, cada una de su alto (la coma, abajo; el
 * apóstrofo, arriba): se juntan las que van en el mismo renglón. _pad: cuánto se sale la tinta, en altos de letra.
 */
QVector<QRectF> bands(const QList<QPolygonF>& _bounds, qreal _pad)
{
    QVector<QRectF> pieces;
    qreal tall = 0;
    for (const QPolygonF& polygon : _bounds) {
        if (const QRectF r = polygon.boundingRect(); r.width() > 0.05 && r.height() > 0.05) {
            pieces.append(r);
        }
    }
    QVector<QRectF> rects;
    for (const QRectF& r : pieces) {
        if (!rects.isEmpty()) {
            QRectF& last = rects.last();
            tall = std::max(last.height(), r.height());
            if (std::abs(last.center().y() - r.center().y()) < 0.7 * tall && r.left() - last.right() < tall * 2.2
                && r.left() >= last.left() - tall) {
                last |= r;
                continue;
            }
        }
        rects.append(r);
    }
    for (QRectF& r : rects) {
        const qreal pad = r.height() * _pad;
        r.adjust(-pad, -pad, pad, pad);
    }
    return rects;
}

} // namespace

std::shared_ptr<PdfPages> PdfPages::of(const QString& _path)
{
    struct Known {
        QString stamp;
        std::weak_ptr<PdfPages> pages;
    };
    static QHash<QString, Known> all;
    const QFileInfo info(_path);
    const QString stamp = QStringLiteral("%1 %2").arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size());
    auto& known = all[_path];
    if (auto pages = known.pages.lock(); pages && known.stamp == stamp) {
        return pages;
    }
    std::shared_ptr<PdfPages> fresh(new PdfPages(_path), [](PdfPages* _old) { _old->deleteLater(); });
    known = { stamp, fresh };
    return fresh;
}

PdfPages::PdfPages(const QString& _path)
    : m_path(_path)
    , m_document(new QPdfDocument, [](QPdfDocument* _old) { _old->deleteLater(); })
{
    if (!QFileInfo::exists(_path)) {
        m_error = tr("El archivo ya no está en el proyecto.");
        return;
    }
    switch (m_document->load(_path)) {
    case QPdfDocument::Error::None:
        break;
    case QPdfDocument::Error::IncorrectPassword:
        m_error = tr("El PDF tiene contraseña. Guárdalo sin ella (en Vista Previa) y vuelve a traerlo.");
        return;
    default:
        m_error = tr("El PDF está dañado o no se puede leer.");
        return;
    }
    for (int i = 0; i < m_document->pageCount(); ++i) {
        const QSizeF size = m_document->pagePointSize(i);
        m_sizes.append(size.width() > 1 && size.height() > 1 ? size : QSizeF(612, 792));
    }
    if (m_sizes.isEmpty()) {
        m_error = tr("El PDF no tiene páginas.");
    }
}

PdfPages::~PdfPages() = default;

qreal PdfPages::scale(int _page) const
{
    const QSizeF size = m_sizes.value(_page, QSizeF(612, 792));
    const qreal longest = std::max(size.width(), size.height());
    return longest > 1300 || longest < 280 ? kLetter / longest : 1;
}

QSizeF PdfPages::size(int _page) const
{
    return m_sizes.value(_page, QSizeF(612, 792)) * scale(_page);
}

QImage PdfPages::ready(int _page, int _width, bool* _exact) const
{
    const int width = std::clamp(_width, 16, kMostPixels);
    const Shot* best = nullptr;
    for (const Shot& shot : m_shots) {
        if (shot.page != _page) {
            continue;
        }
        if (shot.width == width) {
            if (_exact) {
                *_exact = true;
            }
            return shot.image;
        }
        // La más chica de las que alcanzan; si ninguna alcanza, la más grande.
        const bool enough = shot.width > width;
        if (!best || (enough ? best->width < width || shot.width < best->width : best->width < width && shot.width > best->width)) {
            best = &shot;
        }
    }
    if (_exact) {
        *_exact = false;
    }
    return best ? best->image : QImage();
}

QImage PdfPages::image(int _page, int _width, bool* _exact)
{
    if (_page < 0 || _page >= count()) {
        return {};
    }
    const int width = std::clamp(_width, 16, kMostPixels);
    bool exact = false;
    const QImage found = ready(_page, width, &exact);
    if (_exact) {
        *_exact = exact;
    }
    if (exact) {
        for (int i = 1; i < m_shots.size(); ++i) {
            if (m_shots.at(i).page == _page && m_shots.at(i).width == width) {
                m_shots.move(i, 0); // recién usada
                break;
            }
        }
        return found;
    }
    // Lo último que se pide es lo que se está viendo: va primero, y lo más viejo ya no hace falta.
    m_wanted.removeAll({ _page, width });
    m_wanted.prepend({ _page, width });
    while (m_wanted.size() > kMostWaiting) {
        m_wanted.removeLast();
    }
    pump();
    return found;
}

void PdfPages::readAhead()
{
    m_reading = true;
    pump();
}

void PdfPages::pump()
{
    if (m_working || !isValid()) {
        return;
    }
    if (m_wanted.isEmpty()) {
        if (!m_reading) {
            return;
        }
        int next = 0;
        while (m_words.contains(next)) {
            ++next;
        }
        if (next >= count()) {
            m_reading = false;
            emit textReady();
            return;
        }
        m_working = true;
        turns().start([self = QPointer<PdfPages>(this), document = m_document, next] {
            const auto all = document->getAllText(next);
            const Words words { all.text(), bands(all.bounds(), 0) };
            Turns::toScreen([self, next, words] {
                if (self) {
                    self->m_working = false;
                    if (!self->m_words.contains(next)) {
                        self->m_words.insert(next, words);
                    }
                    self->pump();
                }
            });
        });
        return;
    }
    m_working = true;
    const auto [page, width] = m_wanted.takeFirst();
    turns().start([self = QPointer<PdfPages>(this), document = m_document, page = page, width = width, size = m_sizes.at(page)] {
        const QImage image = draw(document.get(), page, width, size);
        Turns::toScreen([self, page, width, image] {
            if (!self) {
                return;
            }
            self->m_working = false;
            if (!image.isNull()) {
                // De cada página bastan dos medidas: la de ahora y la de antes.
                int same = 0;
                for (int i = 0; i < self->m_shots.size(); ++i) {
                    if (self->m_shots.at(i).page == page && (++same > 2 || self->m_shots.at(i).width == width)) {
                        self->m_bytes -= self->m_shots.at(i).image.sizeInBytes();
                        self->m_shots.removeAt(i--);
                    }
                }
                self->m_shots.prepend({ page, width, image });
                self->m_bytes += image.sizeInBytes();
                while (self->m_bytes > kMostBytes && self->m_shots.size() > 2) {
                    self->m_bytes -= self->m_shots.last().image.sizeInBytes();
                    self->m_shots.removeLast();
                }
                emit self->pageReady(page);
            }
            self->pump();
        });
    });
}

bool PdfPages::waitForDone(int _ms)
{
    return turns().waitForDone(_ms);
}

QImage PdfPages::renderNow(int _page, int _width) const
{
    return isValid() && _page >= 0 && _page < count()
        ? draw(m_document.get(), _page, std::clamp(_width, 16, kMostPixels), m_sizes.at(_page))
        : QImage();
}

void PdfPages::paint(QPainter* _painter, const QRectF& _target, int _page, const QVector<Mark>& _marks, int _pixels,
                     bool _ask)
{
    _painter->save();
    bool exact = false;
    QImage picture = _ask ? image(_page, _pixels, &exact) : ready(_page, _pixels, &exact);
    const qreal ratio = _painter->device() ? _painter->device()->devicePixelRatio() : 1;
    const QTransform at = _painter->transform();
    if (picture.isNull()) {
        _painter->fillRect(_target, Qt::white);
    } else if (const QRectF seen = at.mapRect(_target); exact && at.type() <= QTransform::TxScale
               && std::abs(seen.width() * ratio - picture.width()) < 1.5) {
        // A su medida: píxel sobre píxel, sin volver a escalar (la letra queda nítida y cuesta mucho menos).
        picture.setDevicePixelRatio(ratio);
        _painter->fillRect(_target, Qt::white);
        _painter->resetTransform();
        _painter->drawImage(QPointF(qRound(seen.x() * ratio) / ratio, qRound(seen.y() * ratio) / ratio), picture);
        _painter->setTransform(at);
    } else {
        _painter->setRenderHint(QPainter::SmoothPixmapTransform);
        _painter->drawImage(_target, picture);
    }
    // El marcatextos va «multiplicado»: tiñe el papel y deja la letra igual de negra.
    const QSizeF size = m_sizes.value(_page, QSizeF(612, 792));
    _painter->setCompositionMode(QPainter::CompositionMode_Multiply);
    _painter->setRenderHint(QPainter::Antialiasing);
    _painter->setPen(Qt::NoPen);
    const qreal sx = _target.width() / size.width(), sy = _target.height() / size.height();
    for (const Mark& mark : _marks) {
        if (mark.page != _page) {
            continue;
        }
        // Una sola figura: donde dos renglones se tocan no se ve más oscuro.
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        for (const QRectF& r : mark.strokes) {
            path.addRoundedRect(QRectF(_target.x() + r.x() * sx, _target.y() + r.y() * sy, r.width() * sx, r.height() * sy),
                                1.5 * sx, 1.5 * sy);
        }
        _painter->setBrush(QColor(mark.color));
        _painter->drawPath(path);
    }
    _painter->restore();
}

const PdfPages::Words& PdfPages::words(int _page)
{
    auto found = m_words.find(_page);
    if (found == m_words.end()) {
        Words fresh;
        if (_page >= 0 && _page < count()) {
            const auto all = m_document->getAllText(_page);
            fresh.text = all.text();
            fresh.boxes = bands(all.bounds(), 0);
        }
        found = m_words.insert(_page, fresh);
    }
    return found.value();
}

bool PdfPages::hasText(int _page)
{
    return !words(_page).boxes.isEmpty();
}

QString PdfPages::text(int _page)
{
    return words(_page).text;
}

Mark PdfPages::stretch(int _page, int _start, int _length)
{
    Mark mark;
    mark.page = _page;
    mark.start = _start;
    mark.length = _length;
    if (_length > 0 && isValid()) {
        const auto found = m_document->getSelectionAtIndex(_page, _start, _length);
        mark.text = found.text();
        mark.strokes = bands(found.bounds(), 0.18);
    }
    return mark;
}

Mark PdfPages::between(int _page, const QPointF& _from, const QPointF& _to)
{
    Mark mark;
    mark.page = _page;
    if (!isValid()) {
        return mark;
    }
    const qreal k = 1 / scale(_page);
    const QRectF sheet(QPointF(), m_sizes.value(_page));
    const auto inside = [&](const QPointF& _p) {
        return QPointF(std::clamp(_p.x() * k, 0.0, sheet.width()), std::clamp(_p.y() * k, 0.0, sheet.height()));
    };
    QPointF a = inside(_from), b = inside(_to);
    const auto& boxes = words(_page).boxes;
    if (boxes.isEmpty()) {
        // Escaneado: una banda recta del alto de un renglón, o lo que se abarque si se arrastra hacia abajo.
        QRectF band = QRectF(a, b).normalized();
        const qreal least = 13 * k;
        if (band.height() < least) {
            band = QRectF(band.x(), a.y() - least / 2, band.width(), least);
        }
        if (band.width() > 2 * k) {
            mark.strokes = { band & sheet };
        }
        return mark;
    }
    // El lector solo entiende puntos encima de una letra: cada uno se lleva al renglón más cercano, así que se puede
    // empezar en el margen o terminar entre dos párrafos.
    const auto onto = [&](const QPointF& _p) {
        const QRectF* best = nullptr;
        qreal least = 1e18;
        for (const QRectF& box : boxes) {
            const qreal dy = _p.y() < box.top() ? box.top() - _p.y() : std::max(0.0, _p.y() - box.bottom());
            const qreal dx = _p.x() < box.left() ? box.left() - _p.x() : std::max(0.0, _p.x() - box.right());
            const qreal far = dy * 1000 + dx;
            if (far < least) {
                least = far;
                best = &box;
            }
        }
        const qreal edge = std::min(0.5, best->width() / 4);
        return QPointF(std::clamp(_p.x(), best->left() + edge, best->right() - edge), best->center().y());
    };
    a = onto(a);
    b = onto(b);
    // Hacia atrás el lector se come la última letra: siempre de arriba abajo y de izquierda a derecha.
    if (b.y() < a.y() - 2 || (std::abs(a.y() - b.y()) <= 2 && b.x() < a.x())) {
        std::swap(a, b);
    }
    const auto found = m_document->getSelection(_page, a, b);
    if (!found.isValid()) {
        return mark;
    }
    const int from = std::min(found.startIndex(), found.endIndex());
    const int length = std::abs(found.endIndex() - found.startIndex());
    if (length == 0) {
        return mark;
    }
    mark.start = from;
    mark.length = length;
    mark.text = found.text();
    mark.strokes = bands(found.bounds(), 0.18);
    return mark;
}

QVector<QRectF> PdfPages::strokes(const Mark& _mark) const
{
    const qreal k = scale(_mark.page);
    QVector<QRectF> rects;
    for (const QRectF& r : _mark.strokes) {
        rects.append(QRectF(r.topLeft() * k, r.size() * k));
    }
    return rects;
}

const Mark* PdfPages::markAt(const QVector<Mark>& _marks, int _page, const QPointF& _pdfPoint)
{
    for (int i = int(_marks.size()) - 1; i >= 0; --i) {
        const Mark& mark = _marks.at(i);
        if (mark.page == _page && std::any_of(mark.strokes.cbegin(), mark.strokes.cend(), [&](const QRectF& _r) { return _r.contains(_pdfPoint); })) {
            return &mark;
        }
    }
    return nullptr;
}
