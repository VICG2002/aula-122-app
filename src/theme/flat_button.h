#pragma once

#include <QAbstractButton>

/**
 * El botón plano de STARC: ícono de Material Design + texto en mayúsculas, en color de acento,
 * con un velo al pasar el ratón. Sin texto queda como botón de ícono redondo.
 */
class FlatButton : public QAbstractButton
{
    Q_OBJECT

public:
    explicit FlatButton(const QString& _iconGlyph, const QString& _text = {},
                        QWidget* _parent = nullptr);

    /** Por defecto el color de acento; en barras sobre fondo oscuro conviene onBackground. */
    void setUseAccentColor(bool _use);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* _event) override;
    void enterEvent(QEnterEvent* _event) override;
    void leaveEvent(QEvent* _event) override;

private:
    QString m_glyph;
    bool m_hovered = false;
    bool m_accent = true;
};
