#pragma once

#include <QAbstractButton>
#include <QComboBox>
#include <QProxyStyle>
#include <QSlider>
#include <QTabBar>
#include <QWidget>

/**
 * El estilo de macOS con un cambio: la selección marca solo los caracteres, como en Word o en
 * Google Docs. El de macOS pinta el renglón entero, hasta la orilla, en cuanto la selección pasa
 * de un renglón a otro. Vale para las hojas, las fichas y cualquier otro cuadro de texto.
 */
class AppStyle : public QProxyStyle
{
public:
    using QProxyStyle::QProxyStyle;

    // Sin barra de título, macOS dice que hasta arriba hay una zona reservada y Qt encoge los acomodos
    // de lo que cae ahí. Aquí todo llega hasta la orilla; lo que no debe quedar bajo los tres botones de la
    // ventana se acomoda solo (PaneBar, PageSheet).
    using QProxyStyle::polish;
    void polish(QWidget* _widget) override
    {
        _widget->setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea, false);
        // Lo que se toca, con la mano que señala; lo que ya eligió su cursor se queda con él.
        if (!_widget->testAttribute(Qt::WA_SetCursor)
            && (qobject_cast<QAbstractButton*>(_widget) || qobject_cast<QComboBox*>(_widget)
                || qobject_cast<QSlider*>(_widget) || qobject_cast<QTabBar*>(_widget))) {
            _widget->setCursor(Qt::PointingHandCursor);
        }
        QProxyStyle::polish(_widget);
    }

    int styleHint(StyleHint _hint, const QStyleOption* _option = nullptr,
                  const QWidget* _widget = nullptr,
                  QStyleHintReturn* _return = nullptr) const override
    {
        if (_hint == SH_RichText_FullWidthSelection) {
            return 0;
        }
        return QProxyStyle::styleHint(_hint, _option, _widget, _return);
    }
};
