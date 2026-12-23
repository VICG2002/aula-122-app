#pragma once

#include "theme/glass.h"
#include "theme/theme.h"

#include <QComboBox>
#include <QEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include <QWidget>

/**
 * Un campo sobre vidrio: un hueco redondeado con su nombre chico adentro, arriba de lo escrito. Se
 * enciende la orilla cuando se escribe en él, y picarle en cualquier parte lleva el cursor.
 */
class GlassField : public QWidget
{
public:
    GlassField(const QString& _label, QWidget* _edit, QWidget* _parent = nullptr)
        : QWidget(_parent)
        , m_label(new QLabel(_label))
        , m_edit(_edit)
    {
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 9, 16, 10);
        layout->setSpacing(2);
        m_label->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(m_label);
        layout->addWidget(_edit);
        setCursor(qobject_cast<QComboBox*>(_edit) ? Qt::PointingHandCursor : Qt::IBeamCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAttribute(Qt::WA_Hover);
        _edit->installEventFilter(this);
        if (auto line = qobject_cast<QLineEdit*>(_edit)) {
            line->setTextMargins(-2, 0, 0, 0); // Qt le deja dos píxeles: todo parejo con su nombre
        }
        applyTheme();
    }

    void applyTheme()
    {
        QFont small = Theme::font(Theme::FontRole::Body2);
        small.setPixelSize(12);
        m_label->setFont(small);
        m_label->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(Glass::css(Glass::mute())));
        QFont text = Theme::formFieldFont();
        m_edit->setFont(text);
        m_edit->setStyleSheet(
            QStringLiteral("QLineEdit, QPlainTextEdit, QComboBox { background: transparent; border: none; padding: 0;"
                           " color: %1; selection-background-color: #2f6df0; selection-color: white; }"
                           "QComboBox { padding-right: 20px; min-height: 22px; combobox-popup: 0; }"
                           "QComboBox::drop-down { border: none; width: 18px; }"
                           "QComboBox::down-arrow { image: url(@flecha); width: 11px; height: 11px; }"
                           "QComboBox QAbstractItemView { background: %2; color: %1; border: 1px solid %3;"
                           " selection-background-color: #2f6df0; selection-color: white; outline: none; padding: 6px; }")
                .arg(Glass::css(Glass::ink()), Glass::palette().background.name(), Glass::css(Glass::line()))
                .replace(QLatin1String("@flecha"), Glass::arrowImage()));
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool light = Glass::settings().light;
        QColor well = light ? QColor(20, 30, 50, 20) : QColor(0, 0, 0, 44);
        if (underMouse()) {
            well.setAlpha(well.alpha() + 12);
        }
        p.setBrush(well);
        const bool focus = m_edit->hasFocus();
        p.setPen(focus ? QPen(Glass::accent(), 1.5) : QPen(Qt::NoPen));
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 14, 14);
    }
    void mousePressEvent(QMouseEvent* _event) override
    {
        if (auto combo = qobject_cast<QComboBox*>(m_edit)) {
            combo->showPopup();
        } else {
            m_edit->setFocus(Qt::MouseFocusReason);
        }
        _event->accept();
    }
    bool eventFilter(QObject* _watched, QEvent* _event) override
    {
        if (_event->type() == QEvent::FocusIn || _event->type() == QEvent::FocusOut) {
            update();
        }
        return QWidget::eventFilter(_watched, _event);
    }

private:
    QLabel* m_label;
    QWidget* m_edit;
};
