#include "paper_shadow.h"

#include <QVector>

#include <algorithm>
#include <cmath>

namespace PaperShadow {

QImage of(const QImage& _look, qreal _scale, qreal _blur, const QColor& _color, qreal _strength)
{
    const qreal density = std::min(24.0, _scale);
    const QSize size(std::max(1, int(std::round(_look.width() * density / _scale))),
                     std::max(1, int(std::round(_look.height() * density / _scale))));
    const QImage small = _look.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int w = size.width(), h = size.height();
    QVector<float> alpha(w * h), other(w * h);
    for (int y = 0; y < h; ++y) {
        auto line = reinterpret_cast<const QRgb*>(small.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            alpha[y * w + x] = qAlpha(line[x]);
        }
    }
    // Tres promedios seguidos se parecen a un difuminado gaussiano.
    // El ancho se fija en centímetros (los píxeles enteros de la medida de diseño) y aquí se reparte también en
    // fracciones de píxel: redondeado a esta medida, la sombra engordaba y adelgazaba con el zoom (el autor, 22-dic).
    const int design = std::max(1, int(std::round(_blur * 24)));
    const double spread = design * (design + 1) / 3.0 * (density / 24) * (density / 24);
    int r = 0;
    while ((r + 1) * (r + 2) / 3.0 <= spread + 1e-9) {
        ++r;
    }
    const float edge = float((spread * (2 * r + 1) - r * (r + 1) * (2 * r + 1) / 3.0) / (2 * ((r + 1) * (r + 1) - spread)));
    const float share = 1.0f / (2 * r + 1 + 2 * edge);
    const auto pass = [&](const QVector<float>& _in, QVector<float>& _out, int _count, int _lines, int _step, int _jump) {
        for (int l = 0; l < _lines; ++l) {
            const int start = l * _jump;
            float sum = 0;
            for (int i = 0; i <= std::min(r, _count - 1); ++i) {
                sum += _in[start + i * _step];
            }
            for (int i = 0; i < _count; ++i) {
                const float beyond = (i - r - 1 >= 0 ? _in[start + (i - r - 1) * _step] : 0)
                    + (i + r + 1 < _count ? _in[start + (i + r + 1) * _step] : 0);
                _out[start + i * _step] = (sum + edge * beyond) * share;
                if (i + r + 1 < _count) {
                    sum += _in[start + (i + r + 1) * _step];
                }
                if (i - r >= 0) {
                    sum -= _in[start + (i - r) * _step];
                }
            }
        }
    };
    for (int k = 0; k < 3; ++k) {
        pass(alpha, other, w, h, 1, w);
        pass(other, alpha, h, w, w, 1);
    }
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < h; ++y) {
        auto line = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            line[x] = qPremultiply(qRgba(_color.red(), _color.green(), _color.blue(),
                                         std::clamp(int(alpha[y * w + x] * _strength), 0, 255)));
        }
    }
    return out;
}

} // namespace PaperShadow
