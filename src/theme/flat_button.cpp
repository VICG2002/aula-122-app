#include "flat_button.h"

#include "theme.h"

#include <QPainter>
#include <QPainterPath>

FlatButton::FlatButton(const QString& _iconGlyph, const QString& _text, QWidget* _parent)
    : QAbstractButton(_parent)
    , m_glyph(_iconGlyph)
{
    setText(_text);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    connect(Theme::instance(), &Theme::changed, this, qOverload<>(&QWidget::update));
}

void FlatButton::setUseAccentColor(bool _use)
{
    m_accent = _use;
    update();
}

QSize FlatButton::sizeHint() const
{
    if (text().isEmpty()) {
        return { 40, 40 };
    }
    const QFontMetrics metrics(Theme::font(Theme::FontRole::Button));
    const int glyphWidth = m_glyph.isEmpty() ? 0 : 24 + Theme::px8;
    return { Theme::px16 + glyphWidth + metrics.horizontalAdvance(text()) + Theme::px16, 40 };
}

void FlatButton::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor color = m_accent ? Theme::color().accent : Theme::color().onBackground;

    if (m_hovered || isDown() || hasFocus() || isChecked()) {
        QColor veil = color;
        veil.setAlphaF(isDown() || isChecked() ? 0.24 : 0.12);
        QPainterPath path;
        if (text().isEmpty()) {
            path.addEllipse(QRectF(rect()).adjusted(2, 2, -2, -2));
        } else {
            path.addRoundedRect(rect(), Theme::cardRadius, Theme::cardRadius);
        }
        painter.fillPath(path, veil);
    }

    painter.setPen(isEnabled() ? color : Theme::between(color, Theme::color().background));
    if (text().isEmpty()) {
        painter.setFont(Theme::iconFont(24));
        painter.drawText(rect(), Qt::AlignCenter, m_glyph);
        return;
    }

    int x = Theme::px16;
    if (!m_glyph.isEmpty()) {
        painter.setFont(Theme::iconFont(24));
        painter.drawText(QRect(x, 0, 24, height()), Qt::AlignCenter, m_glyph);
        x += 24 + Theme::px8;
    }
    painter.setFont(Theme::font(Theme::FontRole::Button));
    painter.drawText(QRect(x, 0, width() - x, height()), Qt::AlignLeft | Qt::AlignVCenter, text());
}

void FlatButton::enterEvent(QEnterEvent*)
{
    m_hovered = true;
    update();
}

void FlatButton::leaveEvent(QEvent*)
{
    m_hovered = false;
    update();
}
