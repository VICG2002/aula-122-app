#pragma once

#include "theme/spring.h"
#include "theme/steady_animation.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QWidget>

#include <algorithm>
#include <functional>
#include <utility>

/**
 * Algo en la mano: sigue al ratón por encima de todo hasta que se suelta el botón, aunque la pantalla de donde salió ya
 * no esté. Escucha a toda la app, no a un widget: el que recibió el clic puede esconderse. Esc lo deja.
 */
class Carried : public QWidget
{
public:
    Carried(QWidget* _host, const QPixmap& _look, const QPointF& _mouse)
        : QWidget(_host)
        , m_look(_look)
        , m_mouse(_mouse)
    {
        m_look.setDevicePixelRatio(1);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        QApplication::setOverrideCursor(Qt::ClosedHandCursor);
        qApp->installEventFilter(this);
    }
    ~Carried() override { letGo(); }

protected:
    /** El ratón se movió (m_mouse). */
    virtual void moved() = 0;
    /** Se soltó el botón. */
    virtual void released() = 0;
    /** Esc. */
    virtual void cancelled() = 0;

    /** La mano queda libre: el ratón y el teclado vuelven a ser de la app. */
    void letGo()
    {
        if (std::exchange(m_held, false)) {
            qApp->removeEventFilter(this);
            QApplication::restoreOverrideCursor();
        }
    }
    bool held() const { return m_held; }

    bool eventFilter(QObject*, QEvent* _event) override
    {
        switch (_event->type()) {
        case QEvent::MouseMove: {
            const auto mouse = static_cast<QMouseEvent*>(_event);
            m_mouse = parentWidget()->mapFromGlobal(mouse->globalPosition());
            if (!(mouse->buttons() & Qt::LeftButton)) {
                released(); // se soltó fuera de la ventana
            } else {
                moved();
            }
            return true;
        }
        case QEvent::MouseButtonRelease:
            if (static_cast<QMouseEvent*>(_event)->button() == Qt::LeftButton) {
                m_mouse = parentWidget()->mapFromGlobal(static_cast<QMouseEvent*>(_event)->globalPosition());
                released();
                return true;
            }
            return false;
        case QEvent::KeyPress:
            if (static_cast<QKeyEvent*>(_event)->key() == Qt::Key_Escape) {
                cancelled();
                return true;
            }
            return false;
        default:
            return false;
        }
    }

    QPixmap m_look;
    QPointF m_mouse;

private:
    bool m_held = true;
};

/** Una credencial en la mano: sale de la Memoria y se clava en el corcho. */
class CarriedCard : public Carried
{
public:
    CarriedCard(QWidget* _host, const QPixmap& _look, const QRectF& _from, const QPointF& _mouse)
        : Carried(_host, _look, _mouse)
        , m_width(_from.width())
        , m_first(_from.width())
        , m_final(_from.width())
        , m_ratio(_from.height() / _from.width())
        , m_grip((_mouse.x() - _from.x()) / _from.width(), (_mouse.y() - _from.y()) / _from.height())
        , m_grow(new SteadyAnimation(this))
    {
        setObjectName("credencialEnLaMano");
        place();
        show();
        raise();
        m_grow->setDuration(320);
        m_grow->setStartValue(0.0);
        m_grow->setEndValue(1.0);
        m_grow->setEasingCurve(QEasingCurve::InOutCubic);
        connect(m_grow, &QVariantAnimation::valueChanged, this, [this](const QVariant& _t) {
            m_width = m_first + (m_final - m_first) * _t.toReal();
            place();
        });
    }

    /** El ancho que tendrá donde se suelte. */
    void setFinalWidth(qreal _width)
    {
        m_first = m_width;
        m_final = _width;
        m_grow->start();
    }
    /** Se soltó, con su centro en este punto del anfitrión. */
    std::function<void(const QPoint& _center)> dropped;

protected:
    void moved() override { place(); }
    void released() override { drop(); }
    void cancelled() override { leave(); }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const QRectF card = this->card().translated(-pos());
        const qreal round = card.width() * 0.037;
        painter.setPen(Qt::NoPen);
        for (int i = 6; i >= 1; --i) {
            painter.setBrush(QColor(20, 12, 6, 15));
            painter.drawRoundedRect(card.adjusted(-i * 2.0, -i, i * 2.0, i * 2.6 + 5), round + i * 2, round + i * 2);
        }
        painter.drawPixmap(card, m_look, QRectF(m_look.rect()));
    }

private:
    QRectF card() const
    {
        const QSizeF size(m_width, m_width * m_ratio);
        return QRectF(m_mouse - QPointF(m_grip.x() * size.width(), m_grip.y() * size.height()), size);
    }
    void place() { setGeometry(card().toAlignedRect().adjusted(-16, -10, 16, 26)); update(); }
    void drop()
    {
        if (m_done) {
            return;
        }
        m_width = m_final;
        const QPoint center = card().center().toPoint();
        const auto then = dropped;
        leave();
        if (then) {
            then(center);
        }
    }
    void leave()
    {
        m_done = true;
        letGo();
        m_grow->stop();
        hide();
        deleteLater();
    }

    qreal m_width, m_first, m_final, m_ratio;
    QPointF m_grip;
    SteadyAnimation* m_grow;
    bool m_done = false;
};

/**
 * Un papel tomado del widget del corcho (el autor, 23-dic): crece desde su botón hasta su medida, cuelga del ratón por
 * donde va su chincheta y se mece con el movimiento. Al soltarlo se endereza y se posa; si no hay dónde, regresa al botón.
 */
class CarriedPaper : public Carried
{
public:
    /**
     * _look: el papel con su sombra. _size: lo que mide en la ventana ya clavado. _grip: por dónde se toma, desde su esquina.
     * _home: el botón de donde sale.
     */
    CarriedPaper(QWidget* _host, const QPixmap& _look, const QSizeF& _size, const QPointF& _grip, const QRectF& _home,
                 const QPointF& _mouse)
        : Carried(_host, _look, _mouse)
        , m_size(_size)
        , m_grip(_grip)
        , m_home(_home)
        , m_at(_home.center())
        , m_ticker(new Ticker(this, [this](double _dt) { step(_dt); }))
    {
        setObjectName("papelEnLaMano");
        // Del tamaño del botón al suyo, apenas más grande: está levantado.
        m_small = std::min(1.0, _home.height() / std::max(1.0, std::max(_size.width(), _size.height())));
        m_scale.jump(m_small);
        m_scale.target = kLifted;
        m_scale.response = 0.34;
        m_scale.damping = 0.72;
        m_reach.jump(0);
        m_reach.target = 1;
        m_reach.response = 0.26;
        m_tilt.response = 0.55;
        m_tilt.damping = 0.38; // se mece un par de veces
        place();
        show();
        raise();
        m_ticker->start();
    }

    /** ¿Se puede soltar ahí? (en el anfitrión) */
    std::function<bool(const QPointF& _mouse)> accepts;
    /** Se soltó ahí. Lo que quede clavado se enseña hasta `landed`: mientras, se ve este. */
    std::function<void(const QPointF& _mouse)> dropped;
    /** Ya está posado (después de esto, se va). */
    std::function<void()> landed;

protected:
    void moved() override
    {
        // Colgado de la mano: al llevarlo a la derecha, lo de abajo se queda atrás.
        m_push += m_mouse.x() - m_before.x();
        m_before = m_mouse;
    }
    void released() override
    {
        if (accepts && !accepts(m_mouse)) {
            cancelled();
            return;
        }
        letGo();
        m_state = State::Landing;
        m_scale.target = 1;
        m_scale.response = 0.2;
        m_scale.damping = 0.6; // el golpecito de clavarlo
        m_tilt.target = 0;
        m_tilt.response = 0.18;
        m_tilt.damping = 0.9;
        m_reach.target = 1;
        m_reach.response = 0.1;
        if (dropped) {
            dropped(m_mouse);
        }
    }
    void cancelled() override
    {
        letGo();
        m_state = State::Returning;
        m_scale.target = m_small;
        m_scale.response = 0.26;
        m_scale.damping = 1;
        m_reach.target = 0;
        m_reach.response = 0.26;
        m_tilt.target = 0;
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        painter.translate(m_at - QPointF(pos()));
        painter.rotate(m_tilt.value);
        painter.scale(m_scale.value, m_scale.value);
        // Aparece al salir del botón y se desvanece al volver a él.
        painter.setOpacity(std::clamp(m_reach.value * 3, 0.0, 1.0));
        painter.drawPixmap(QRectF(-m_grip, m_size), m_look, QRectF(m_look.rect()));
    }

private:
    static constexpr double kLifted = 1.05;
    enum class State { Held, Landing, Returning };

    void step(double _dt)
    {
        if (m_state == State::Held) {
            // La inclinación sigue a la velocidad (píxeles por segundo), suavizada.
            m_speed += (m_push / _dt - m_speed) * std::min(1.0, _dt * 14);
            m_push = 0;
            m_tilt.target = std::clamp(m_speed * 0.012, -11.0, 11.0);
        }
        m_scale.step(_dt);
        m_reach.step(_dt);
        m_tilt.step(_dt);
        place();
        if (m_state == State::Landing && m_scale.resting(0.004) && m_tilt.resting(0.15) && m_reach.resting(0.01)) {
            finish();
        } else if (m_state == State::Returning && m_reach.resting(0.02)) {
            landed = {};
            finish();
        }
    }
    void finish()
    {
        m_ticker->stop();
        if (const auto then = std::exchange(landed, {})) {
            then();
        }
        hide();
        deleteLater();
    }
    void place()
    {
        m_at = m_home.center() + (m_mouse - m_home.center()) * m_reach.value;
        QTransform onto;
        onto.translate(m_at.x(), m_at.y());
        onto.rotate(m_tilt.value);
        onto.scale(m_scale.value, m_scale.value);
        setGeometry(onto.mapRect(QRectF(-m_grip, m_size)).toAlignedRect().adjusted(-2, -2, 2, 2));
        update();
    }

    QSizeF m_size;
    QPointF m_grip;
    QRectF m_home;
    QPointF m_at; //!< dónde va lo que se toma
    QPointF m_before = m_mouse;
    double m_push = 0, m_speed = 0, m_small = 0.1;
    Spring m_scale, m_reach, m_tilt;
    State m_state = State::Held;
    Ticker* m_ticker;
};
