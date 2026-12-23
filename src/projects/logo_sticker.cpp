#include "logo_sticker.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>

#include <array>
#include <cmath>

QImage logoSticker(const QSize& _size, int _pad, qreal _dpr, qreal _peel)
{
    const QRect rect(QPoint(), _size);
    const QImage logo(":/images/logo-color.png");
    QImage image(_size * _dpr, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(_dpr);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QRectF disc = QRectF(rect).adjusted(_pad, _pad - 1, -_pad, -_pad - 1);
    const qreal radius = disc.width() / 2;
    const QPointF middle = disc.center();
    // Hacia dónde se despega, dónde empieza a levantarse y qué tan cerrado es el rollo.
    const QPointF toward(std::cos(M_PI * 0.245), std::sin(M_PI * 0.245));
    const qreal start = radius * (1 - _peel), curl = radius * (0.09 + 0.16 * _peel);
    // La orilla vista desde arriba: lo que se enrolla no pasa del ancho del rollo.
    QPolygonF outline;
    for (int i = 0; i < 180; ++i) {
        const QPointF rim(std::cos(i * M_PI / 90) * radius, std::sin(i * M_PI / 90) * radius);
        const qreal past = QPointF::dotProduct(rim, toward) - start;
        const qreal seen = past <= 0 ? past : curl * std::sin(std::min(past / curl, M_PI / 2));
        outline << middle + rim + toward * (seen - past);
    }
    QPainterPath body;
    body.addPolygon(outline);
    body.closeSubpath();

    painter.setPen(Qt::NoPen);
    for (int i = 0; i < 4; ++i) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(0, 6, 18, 22), (i + 1) * radius * 0.035, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(body.translated(0, radius * 0.02));
    }
    // La esquina levantada deja una sombra más separada.
    QPainterPath raised;
    raised.addRect(QRectF(start, -radius * 2, radius * 2, radius * 4));
    const QPainterPath lifted = body.intersected(QTransform::fromTranslate(middle.x(), middle.y()).rotateRadians(M_PI * 0.245).map(raised));
    for (int i = 0; i < 5; ++i) {
        painter.setPen(QPen(QColor(0, 6, 18, 20), (i + 1) * radius * 0.04, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(lifted.translated(radius * 0.03, radius * 0.05));
    }
    painter.end();

    // La cara, plana y entera; después se enrolla.
    QImage face(image.size(), QImage::Format_ARGB32_Premultiplied);
    face.setDevicePixelRatio(_dpr);
    face.fill(Qt::transparent);
    painter.begin(&face);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath whole;
    whole.addEllipse(middle, radius, radius);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(244, 242, 236)); // el vinil blanco de la orilla
    painter.drawPath(whole);
    painter.setClipPath(whole);
    const qreal rim = radius * 0.055;
    painter.drawImage(disc.adjusted(rim, rim, -rim, -rim), logo);
    // Grano del vinil y rayoncitos, siempre los mismos.
    QRandomGenerator random(122);
    const int specks = int(radius * radius * 1.1);
    for (int i = 0; i < specks; ++i) {
        const QPointF at(disc.left() + random.generateDouble() * disc.width(), disc.top() + random.generateDouble() * disc.height());
        painter.fillRect(QRectF(at, QSizeF(0.7, 0.7)), i % 2 ? QColor(255, 255, 255, 20) : QColor(0, 0, 0, 24));
    }
    for (int i = 0; i < 9; ++i) {
        const QPointF from(disc.left() + random.generateDouble() * disc.width(), disc.top() + random.generateDouble() * disc.height());
        const qreal angle = random.generateDouble() * M_PI;
        painter.setPen(QPen(QColor(255, 255, 255, 34), 0.5));
        painter.drawLine(from, from + QPointF(std::cos(angle), std::sin(angle)) * radius * (0.1 + 0.25 * random.generateDouble()));
    }
    // El brillo ancho del plástico, y la luz y sombra de su grueso en la orilla.
    QLinearGradient gloss(disc.topLeft(), disc.bottomRight());
    gloss.setColorAt(0.10, QColor(255, 255, 255, 0));
    gloss.setColorAt(0.26, QColor(255, 255, 255, 58));
    gloss.setColorAt(0.36, QColor(255, 255, 255, 30));
    gloss.setColorAt(0.40, QColor(255, 255, 255, 0));
    gloss.setColorAt(0.82, QColor(0, 0, 0, 0));
    gloss.setColorAt(1.00, QColor(0, 0, 0, 40));
    painter.fillRect(disc, gloss);
    painter.end();

    // Visto desde arriba, en cada punto del rollo está su reverso, si el vinil alcanza a dar la vuelta, o la cara que sube.
    constexpr int kFine = 3;
    const QImage flat = face.copy();
    const auto sample = [&](const QPointF& _at) {
        const QPointF at = _at * _dpr - QPointF(0.5, 0.5);
        const int x = int(std::floor(at.x())), y = int(std::floor(at.y()));
        std::array<qreal, 4> sum {};
        for (int k = 0; k < 4; ++k) {
            const int px = x + (k & 1), py = y + (k >> 1);
            if (!flat.valid(px, py)) {
                continue;
            }
            const qreal share = (k & 1 ? at.x() - x : 1 - at.x() + x) * (k >> 1 ? at.y() - y : 1 - at.y() + y);
            const QRgb color = reinterpret_cast<const QRgb*>(flat.constScanLine(py))[px];
            sum[0] += qRed(color) * share;
            sum[1] += qGreen(color) * share;
            sum[2] += qBlue(color) * share;
            sum[3] += qAlpha(color) * share;
        }
        return sum;
    };
    for (int y = 0; y < face.height(); ++y) {
        auto line = reinterpret_cast<QRgb*>(face.scanLine(y));
        for (int x = 0; x < face.width(); ++x) {
            if (QPointF::dotProduct(QPointF(x + 1, y + 1) / _dpr - middle, toward) < start - curl * 0.8) {
                continue; // sigue pegado y lejos del rollo
            }
            std::array<qreal, 4> sum {};
            for (int k = 0; k < kFine * kFine; ++k) {
                const QPointF from = QPointF(x + (k % kFine + 0.5) / kFine, y + (k / kFine + 0.5) / kFine) / _dpr - middle;
                const qreal along = QPointF::dotProduct(from, toward), past = along - start;
                if (past >= curl) {
                    continue;
                }
                const QPointF aside = from - toward * along;
                const qreal half = std::sqrt(std::max(0.0, radius * radius - QPointF::dotProduct(aside, aside))); // hasta dónde llega el vinil aquí
                const qreal rise = std::asin(std::clamp(past / curl, -1.0, 1.0)), over = M_PI - rise;
                const qreal tip = (half - start) / curl; // cuánto dio la vuelta la punta
                if (tip > M_PI / 2 && over <= tip) {
                    const qreal light = 0.60 + 0.40 * std::sin((over - M_PI / 2) * 0.95 + 0.12); // la curva: oscura afuera, clara arriba
                    sum[0] += 250 * light;
                    sum[1] += 248 * light;
                    sum[2] += 242 * light;
                    sum[3] += 255;
                    continue;
                }
                auto color = sample(middle + (past > 0 ? aside + toward * (start + rise * curl) : from));
                // La cara que sube mira hacia la luz y brilla; más adentro le hace sombra lo que tiene encima.
                const qreal shine = past > 0 ? 70 * std::exp(-std::pow((rise - 0.55) / 0.22, 2)) : 0;
                const qreal edge = tip > M_PI / 2 ? curl * std::sin(std::min(tip, M_PI)) - past : curl;
                const qreal dark = tip > M_PI / 2 ? 0.45 * std::exp(-std::max(0.0, edge) / (curl * 0.45)) : past > 0 ? 0.35 * (1 - std::cos(rise)) : 0;
                for (int c = 0; c < 3; ++c) {
                    sum[c] += std::min(color[3], color[c] * (1 - dark) + shine * (1 - dark) * color[3] / 255);
                }
                sum[3] += color[3];
            }
            constexpr qreal kAll = kFine * kFine;
            line[x] = qRgba(int(sum[0] / kAll), int(sum[1] / kAll), int(sum[2] / kAll), int(sum[3] / kAll));
        }
    }
    painter.begin(&image);
    painter.drawImage(rect, face);
    return image;
}
