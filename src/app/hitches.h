#pragma once

#include <QAbstractEventDispatcher>
#include <QCoreApplication>
#include <QEvent>
#include <QObject>

#include <ctime>

/**
 * Los tirones cortos, que son los que se ven al abrir, cerrar y acercar (el autor, 22-dic): cuántos, el peor y si se trabajaba o se
 * esperaba (al disco, a iCloud o a que la Mac se desocupara).
 *
 * Se mide de cuadro a cuadro. Antes se medía de pausa a pausa, y mientras alguien se mueve sin parar macOS no le da pausas al
 * programa: decenas de cuadros buenos se sumaban como un tirón de 480 ms cuando el peor había sido de 27 (23-dic).
 */
class Hitches : public QObject
{
public:
    static constexpr int kLong = 50;

    struct Seen {
        int count = 0;
        qint64 worst = 0, work = 0; //!< ms
        QString what; //!< lo último que se tocó
    };

    explicit Hitches(QObject* _parent)
        : QObject(_parent)
    {
        const auto dispatcher = QAbstractEventDispatcher::instance();
        // Siempre desde cero: a veces macOS espera sin avisar antes, y ese reposo no es un tirón.
        connect(dispatcher, &QAbstractEventDispatcher::awake, this, &Hitches::mark);
        connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock, this, [this] {
            close();
            m_since = 0;
        });
        qApp->installEventFilter(this);
    }

    /** El reloj no avanza con la Mac dormida: dormir no es quedarse detenida. */
    static qint64 awake() { return qint64(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000); }
    /** Cuánto ha trabajado este hilo. */
    static qint64 worked() { return qint64(clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) / 1000000); }

    /** Qué se tocó por última vez (la pieza, nunca lo escrito): sin eso, una detención no dice nada. */
    const QString& lastTouch() const { return m_touch; }
    const Seen& seen() const { return m_seen; }
    void forget() { m_seen = {}; }

    bool eventFilter(QObject* _watched, QEvent* _event) override
    {
        const auto type = _event->type();
        if (type == QEvent::UpdateRequest) {
            close(); // el cuadro anterior, con todo lo que se hizo desde entonces
            mark();
        } else if (!_watched->isWidgetType()) {
            return false;
        } else if (type == QEvent::NativeGesture || type == QEvent::Wheel) {
            m_touch = QStringLiteral("%1 en %2").arg(type == QEvent::Wheel ? "desplazarse" : "pellizco",
                                                     (_watched->parent() ? _watched->parent() : _watched)->metaObject()->className());
        } else if (type == QEvent::MouseButtonPress || type == QEvent::KeyPress) {
            m_touch = QStringLiteral("%1 en %2 «%3»").arg(type == QEvent::KeyPress ? "tecla" : "clic",
                                                         _watched->metaObject()->className(), _watched->objectName());
        }
        return false;
    }

private:
    void mark()
    {
        m_since = awake();
        m_work = worked();
    }
    void close()
    {
        const qint64 took = m_since > 0 ? awake() - m_since : 0;
        if (took < kLong) {
            return;
        }
        ++m_seen.count;
        if (took > m_seen.worst) {
            m_seen.worst = took;
            m_seen.work = worked() - m_work;
            m_seen.what = m_touch;
        }
    }

    qint64 m_since = 0, m_work = 0;
    Seen m_seen;
    QString m_touch = QStringLiteral("nada todavía");
};
