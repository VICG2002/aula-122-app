#pragma once

#include "storage/action_history.h"
#include "theme/glass.h"

#include <QColor>
#include <QObject>

#include <memory>

class QWidget;

/**
 * El ⌘Z de Ajustes y de la tarjeta de la tuerca. Lo que se ve (mesa y vidrio) se anota solo, venga de
 * donde venga; cada control de Ajustes, por el nombre de su renglón: así el historial sirve aunque
 * Ajustes se cierre y se vuelva a abrir.
 */
class SettingsHistory : public QObject
{
    Q_OBJECT

public:
    static SettingsHistory* instance();

    /** Anota lo que se cambie a mano en este control (o en los que tenga adentro). */
    void watch(QWidget* _control, const QString& _name);
    /** Deshace o rehace lo último: en Ajustes (_page), todo; sin ellos, solo mesa y vidrio. */
    bool travel(bool _back, QWidget* _page, QString* _label, QString* _error);
    bool can(bool _back, QWidget* _page) const;

private:
    SettingsHistory();
    struct Look {
        QString kind;
        QColor vinyl;
        qreal darkness = 0;
        Glass::Settings glass;
        bool operator==(const Look& _other) const;
    };
    static Look now();
    void put(const Look& _look);
    void lookChanged();
    void changed(QWidget* _control, const QVariant& _value);

    ActionHistory m_looks;
    ActionHistory m_controls;
    QWidget* m_page = nullptr; //!< los Ajustes abiertos, mientras se viaja
    Look m_look;
    std::shared_ptr<Look> m_lookAfter;
    QElapsedTimer m_lookTime;
};
