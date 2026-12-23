#pragma once

#include <QFont>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QString>

/** _font, o la más grande que quepa: una cifra o un título se achican antes que cortarse. */
inline QFont fittedFont(QFont _font, const QString& _text, qreal _width, int _least = 11)
{
    int size = _font.pixelSize() > 0 ? _font.pixelSize() : QFontInfo(_font).pixelSize();
    _font.setPixelSize(size);
    while (size > _least && QFontMetricsF(_font).horizontalAdvance(_text) > _width) {
        _font.setPixelSize(--size);
    }
    return _font;
}
