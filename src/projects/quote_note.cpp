#include "quote_note.h"
#include "theme/turns.h"

#include "editor/cork_paper.h"
#include "paper_shadow.h"
#include "theme/ink_wear.h"

#include <utility>
#include <QTimer>
#include <QMutexLocker>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QFile>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace {

struct Quote {
    QString text;
    QString author;
    QString language;
};

/**
 * La frase entre comillas, las de su idioma (el autor, 21-dic: «se te olvidaron las comillas»): en
 * inglés “…”, y las comillas que ya trae adentro pasan a ser las simples ‘…’; en francés « … », con
 * espacio fino que no se parte; en español, las latinas «…».
 */
QString quoted(const QString& _text, const QString& _language)
{
    QString text = _text.trimmed();
    if (_language == QLatin1String("fr")) {
        return QStringLiteral("«\u202F") + text + QStringLiteral("\u202F»");
    }
    if (_language == QLatin1String("es")) {
        text.replace(QChar('"'), QChar(0x201C)); // las de adentro, inglesas (RAE: «…“…”…»)
        return QStringLiteral("«") + text + QStringLiteral("»");
    }
    bool open = true;
    for (auto& ch : text) {
        if (ch == QChar('"')) {
            ch = open ? QChar(0x2018) : QChar(0x2019);
            open = !open;
        }
    }
    return QChar(0x201C) + text + QChar(0x201D);
}

/** Las frases de STARC en su idioma original (inglés casi todas; Gide, Renard, Bresson y Godard en
 *  francés): resources/frases.json. */
const QVector<Quote>& quotes()
{
    static const QVector<Quote> all = [] {
        QVector<Quote> result;
        QFile file(":/texto/frases.json");
        if (file.open(QIODevice::ReadOnly)) {
            for (const auto& value : QJsonDocument::fromJson(file.readAll()).array()) {
                const auto object = value.toObject();
                result.append({ object.value("frase").toString(), object.value("autor").toString(),
                                object.value("idioma").toString() });
            }
        }
        return result;
    }();
    return all;
}

/** Courier New (el autor, 21-dic): la frase en itálicas, el autor en negritas. */
QFont quoteFont(int _pixels)
{
    QFont font(QStringLiteral("Courier New"));
    font.setPixelSize(_pixels);
    font.setItalic(true);
    return font;
}

QFont authorFont(int _pixels)
{
    QFont font(QStringLiteral("Courier New"));
    font.setPixelSize(_pixels);
    font.setBold(true);
    return font;
}

// Fichas de verdad: 6 × 4 in y, si la frase no cabe, 8 × 5 in.
const QSizeF kCard(15.24, 10.16);
const QSizeF kLargeCard(20.32, 12.70);
constexpr qreal kTilt = -1.6; // grados: puesta a mano, un poco chueca
constexpr qreal kHeaderCm = 1.35; // la raya roja
constexpr qreal kRowCm = 0.71; // los renglones de una ficha (9/32 in)
constexpr qreal kMarginCm = 0.75;
constexpr qreal kAuthorCm = 0.52;
const QColor kPaper("#FBFAF5"); // la cartulina blanca de las fichas del corcho
const QColor kInk(34, 32, 30); // tinta de máquina, casi negra

constexpr qreal kLayoutCm = 100;

int rowsOf(const QSizeF& _size)
{
    return int((_size.height() - kHeaderCm - 0.3) / kRowCm);
}

/** La frase partida en renglones de _width (en píxeles de composición). */
QStringList wrapped(const QString& _text, const QFont& _font, qreal _width)
{
    const QFontMetricsF metrics(_font);
    QStringList lines;
    QString line;
    for (const QString& word : _text.split(QRegularExpression(QStringLiteral("[ \\n]+")), Qt::SkipEmptyParts)) {
        const QString longer = line.isEmpty() ? word : line + QChar(' ') + word;
        if (!line.isEmpty() && metrics.horizontalAdvance(longer) > _width) {
            lines.append(line);
            line = word;
        } else {
            line = longer;
        }
    }
    lines.append(line);
    return lines;
}

/** La ficha con su frase, a _scale píxeles por cm (desde cualquier hilo). */
QImage paintNote(const QStringList& _lines, const QString& _author, const QSizeF& _size, int _fontPixels, int _step,
                 const QImage& _grain, qreal _scale, const QRectF& _area)
{
    QImage image((_area.size() * _scale).toSize(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    const QPointF center = QPointF(_size.width() / 2, _size.height() / 2) - _area.topLeft();
    const uint seed = uint(qHash(_lines.join(' ')));
    const QRectF card(QPointF(-_size.width() / 2, -_size.height() / 2), _size); // en cm
    {
        QPainter painter(&image);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        painter.translate(center * _scale);
        painter.rotate(kTilt);
        painter.scale(_scale, _scale);
        QPainterPath shape;
        shape.addRoundedRect(card, 0.08, 0.08);
        painter.fillPath(shape, kPaper);
        painter.setClipPath(shape);
        // El grano de cartulina del corcho, a su medida: `kTileUnits` unidades (200/3 por pulgada).
        const qreal units = _scale * 2.54 / (200.0 / 3.0);
        painter.save();
        painter.setCompositionMode(QPainter::CompositionMode_Multiply);
        painter.setOpacity(qBound(0.0, (units - 0.35) / 0.5, 1.0));
        QBrush grain(_grain);
        const qreal k = CorkPaper::kTileUnits / _grain.width() * 2.54 / (200.0 / 3.0);
        grain.setTransform(QTransform(k, 0, 0, k, card.left() - seed % 9, card.top() - (seed / 9) % 7));
        painter.fillRect(card, grain);
        painter.restore();
        const auto rule = [&](qreal _y, const QColor& _color, qreal _thick) {
            painter.fillRect(QRectF(card.left(), card.top() + _y - _thick / 2, card.width(), std::max(_thick, 1.0 / _scale)), _color);
        };
        rule(kHeaderCm, QColor(214, 84, 77, 190), 0.035);
        for (int i = 1; i <= rowsOf(_size); ++i) {
            rule(kHeaderCm + i * kRowCm, QColor(120, 165, 205, 125), 0.026);
        }
        // El grueso: una orilla clara arriba y una oscura abajo.
        rule(0.02, QColor(255, 255, 255, 170), 0.03);
        rule(_size.height() - 0.015, QColor(0, 0, 0, 34), 0.03);
    }
    // Lo escrito, en su capa, con la textura de tinta de máquina. Se sienta en los renglones.
    QImage ink(image.size(), QImage::Format_ARGB32_Premultiplied);
    ink.fill(Qt::transparent);
    {
        QPainter pen(&ink);
        pen.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
        pen.translate(center * _scale);
        pen.rotate(kTilt);
        pen.scale(_scale / kLayoutCm, _scale / kLayoutCm);
        const qreal cm = kLayoutCm;
        const QPointF corner = card.topLeft() * cm;
        const auto rowAt = [&](int _row) { return corner.y() + (kHeaderCm + _row * kRowCm - 0.07) * cm; };
        const int rows = rowsOf(_size);
        // Al centro de lo que queda entre la raya roja y el autor, sin salirse de los renglones.
        const int spare = std::max(0, (rows - 1 - int(_lines.size()) * _step) / 2);
        pen.setPen(kInk);
        pen.setFont(quoteFont(_fontPixels));
        for (int i = 0; i < _lines.size(); ++i) {
            pen.drawText(QPointF(corner.x() + kMarginCm * cm, rowAt(spare + (i + 1) * _step)), _lines.at(i));
        }
        const QFont author = authorFont(int(kAuthorCm * cm));
        pen.setFont(author);
        const QString name = QStringLiteral("— ") + _author;
        pen.drawText(QPointF(corner.x() + (_size.width() - kMarginCm) * cm - QFontMetricsF(author).horizontalAdvance(name),
                             rowAt(rows)), name);
    }
    InkWear::apply(&ink, QRectF(ink.rect()), _scale, InkWear::Kind::Print, seed);
    QPainter painter(&image);
    painter.drawImage(0, 0, ink);
    // La sombra sobre el tapete: una cartulina acostada, apenas levantada.
    painter.setCompositionMode(QPainter::CompositionMode_DestinationOver);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF target(image.rect());
    const QImage near = PaperShadow::of(image, _scale, 0.05, QColor(0, 6, 18), 0.36);
    const QImage wide = PaperShadow::of(image, _scale, 0.14, QColor(0, 6, 18), 0.30);
    painter.drawImage(target.translated(0, 0.05 * _scale), near);
    painter.drawImage(target.translated(0, 0.13 * _scale), wide);
    return image;
}

} // namespace

/** Hasta dónde se deja acercar el tapete, más o menos: 90 píxeles por cm (el último escalón de `FolderArt::ahead`). */
constexpr qreal kCloseScale = 90.51;

QuoteNote::QuoteNote()
    : MatPaper(QStringLiteral("proyectos/carpetas/frase"))
{
    setCursor(Qt::OpenHandCursor);
    nextQuote();
    auto idle = new QTimer(this);
    idle->setSingleShot(true);
    idle->setInterval(2500); // como las carpetas
    connect(this, &MatPaper::rendered, idle, qOverload<>(&QTimer::start));
    connect(idle, &QTimer::timeout, this, [this] {
        const auto view = scene() && !scene()->views().isEmpty() ? scene()->views().first() : nullptr;
        if (view && view->isVisible() && !std::exchange(m_closeAsked, true)) {
            Turns::line(Turns::Turn::Soon).start([close = m_close, work = renderer(kCloseScale)] {
                QImage look = work();
                QMutexLocker lock(&close->mutex);
                close->look = std::move(look);
            }, -10);
        }
    });
}

void QuoteNote::nextQuote()
{
    const auto& all = quotes();
    if (all.isEmpty()) {
        m_quote = tr("Aula 122");
        m_author = tr("Diez50");
    } else {
        int index = QRandomGenerator::global()->bounded(int(all.size()));
        if (all.size() > 1 && index == m_index) {
            index = (index + 1) % int(all.size());
        }
        m_index = index;
        m_quote = quoted(all.at(index).text, all.at(index).language);
        m_author = all.at(index).author;
    }
    prepareGeometryChange();
    layoutText();
    m_close = std::make_shared<Close>();
    m_closeAsked = false;
    invalidate();
}

void QuoteNote::layoutText()
{
    // La letra más grande que quepa: de a dos renglones (1,15 a 0,85 cm) o de a uno (0,64 a 0,48); si ni
    // así, la ficha grande. Se compone siempre a 100 píxeles por cm (`kLayoutCm`) y se escala al pintarse:
    // así el texto corta igual a cualquier zoom y no salta al acercarse (el autor, 21-dic).
    const qreal cm = kLayoutCm;
    const auto fits = [this, cm](const QSizeF& _size, int _pixels, int _step) {
        const qreal width = (_size.width() - 2 * kMarginCm) * cm;
        m_lines = wrapped(m_quote, quoteFont(_pixels), width);
        const QFontMetricsF metrics(quoteFont(_pixels));
        for (const QString& line : std::as_const(m_lines)) {
            if (metrics.horizontalAdvance(line) > width) {
                return false;
            }
        }
        m_size = _size;
        m_fontPixels = _pixels;
        m_step = _step;
        return m_lines.size() * _step <= rowsOf(_size) - 1; // el último es del autor
    };
    for (const QSizeF& size : { kCard, kLargeCard }) {
        for (const auto& [step, most, least] : { std::tuple(2, 115, 85), std::tuple(1, 64, 48) }) {
            for (int pixels = most; pixels >= least; --pixels) {
                if (fits(size, pixels, step)) {
                    return;
                }
            }
        }
    }
}

QRectF QuoteNote::lookRect() const
{
    return QRectF(QPointF(), sizeCm()).adjusted(-0.6, -0.6, 0.6, 0.7);
}

QPainterPath QuoteNote::outline() const
{
    const QPointF half(m_size.width() / 2, m_size.height() / 2);
    QPainterPath path;
    path.addRect(QRectF(-half, m_size));
    return (QTransform().translate(half.x(), half.y()).rotate(kTilt)).map(path);
}

QColor QuoteNote::baseColor() const
{
    return kPaper;
}

MatPaper::StandIn QuoteNote::nearby(qreal _scale) const
{
    if (_scale > kCloseScale || _scale < kCloseScale / 3) {
        return {};
    }
    return [close = m_close](qreal* _at) {
        QMutexLocker lock(&close->mutex);
        *_at = kCloseScale;
        return close->look;
    };
}

MatPaper::Renderer QuoteNote::renderer(qreal _scale) const
{
    const qreal units = _scale * 2.54 / (200.0 / 3.0);
    const QImage grain = CorkPaper::image(CorkPaper::Grain::Card, units);
    return [lines = m_lines, author = m_author, size = m_size, pixels = m_fontPixels, step = m_step, grain, _scale,
            area = lookRect()] { return paintNote(lines, author, size, pixels, step, grain, _scale, area); };
}
