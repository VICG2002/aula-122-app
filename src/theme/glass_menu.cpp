#include "glass_menu.h"

#include "theme/widgets.h"

#include "theme/glass.h"
#include "theme/menu_rules.h"
#include "theme/motion.h"
#include "theme/steady_animation.h"
#include "theme/theme.h"

#include <QApplication>
#include <QComboBox>
#include <QAbstractItemView>
#include <QEvent>
#include <QMenu>
#include <QPainter>
#include <QPointer>

namespace {

bool isList(const QWidget* _widget)
{
    return _widget->inherits("QComboBoxPrivateContainer");
}

/** La ventana sobre la que se abre un menú (un submenú se abre sobre la de su menú). */
QWidget* hostOf(QWidget* _popup)
{
    QWidget* host = _popup->parentWidget();
    while (host) {
        host = host->window();
        if (host->windowType() != Qt::Popup) {
            break;
        }
        host = host->parentWidget();
    }
    if (!host) {
        host = QApplication::activeWindow();
    }
    if (!host || !host->isVisible() || host->windowType() == Qt::Popup) {
        host = nullptr;
        for (QWidget* window : QApplication::topLevelWidgets()) {
            if (window->isVisible() && window->windowType() != Qt::Popup && window != _popup
                && window->geometry().contains(_popup->geometry().center())) {
                host = window;
            }
        }
    }
    return host;
}

/** Lo que el menú va a tapar. Lo que cae fuera de la ventana, del color medio de lo que sí se ve. */
QImage behind(QWidget* _popup, QWidget* _host)
{
    const qreal ratio = _popup->devicePixelRatioF();
    QImage image((QSizeF(_popup->size()) * ratio).toSize(), QImage::Format_RGB32);
    image.fill(Glass::palette().background);
    if (_host) {
        const QRect area(_host->mapFromGlobal(_popup->mapToGlobal(QPoint())), _popup->size());
        const QRect seen = area & _host->rect();
        if (!seen.isEmpty()) {
            QPixmap picture = _host->grab(seen);
            if (seen != area) {
                image.fill(picture.scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).toImage().pixelColor(0, 0));
            }
            picture.setDevicePixelRatio(1);
            QPainter painter(&image);
            painter.drawPixmap(QRectF(QPointF(seen.topLeft() - area.topLeft()) * ratio, QSizeF(seen.size()) * ratio), picture,
                               QRectF(picture.rect()));
        }
    }
    image.setDevicePixelRatio(ratio);
    return image;
}

/** La copia del menú que se desvanece al cerrarlo. */
class Ghost : public QWidget
{
public:
    Ghost(QWidget* _host, const QPixmap& _picture, const QRect& _area)
        : QWidget(_host)
        , m_picture(_picture)
    {
        setObjectName("menuQueSeVa");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(_area);
        auto fade = new SteadyAnimation(this);
        fade->setDuration(Menus::kPopOutMs);
        fade->setStartValue(1.0);
        fade->setEndValue(0.0);
        connect(fade, &QVariantAnimation::valueChanged, this, [this](const QVariant& _v) {
            m_opacity = _v.toReal();
            update();
        });
        connect(fade, &QVariantAnimation::finished, this, [this] {
            hide();
            deleteLater();
        });
        fade->start();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(Motion::kExactCopy);
        painter.setOpacity(m_opacity);
        painter.drawPixmap(0, 0, m_picture);
    }

private:
    QPixmap m_picture;
    qreal m_opacity = 1;
};

class Dresser : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override
    {
        if (!_watched->isWidgetType()) {
            return false;
        }
        switch (_event->type()) {
        case QEvent::Polish:
            if (qobject_cast<QMenu*>(_watched)) {
                GlassMenu::prepare(static_cast<QWidget*>(_watched));
            } else if (auto box = qobject_cast<QComboBox*>(_watched)) {
                // Su lista es una ventana que Qt hace al abrirla: transparente tiene que nacer.
                if (QWidget* list = box->view()->parentWidget(); list && isList(list)) {
                    GlassMenu::prepare(list);
                }
            }
            break;
        case QEvent::Show:
            if (auto widget = static_cast<QWidget*>(_watched); widget->isWindow() && GlassSkin::of(widget)
                && (qobject_cast<QMenu*>(widget) || isList(widget))) {
                open(widget);
            }
            break;
        case QEvent::Hide:
            if (auto widget = static_cast<QWidget*>(_watched); widget->isWindow() && GlassSkin::of(widget)
                && (qobject_cast<QMenu*>(widget) || isList(widget))) {
                close(widget);
            }
            break;
        default:
            break;
        }
        return false;
    }

private:
    static void open(QWidget* _popup)
    {
        GlassMenu::lookThrough(_popup, hostOf(_popup));
        auto animation = new SteadyAnimation(_popup);
        animation->setDuration(Menus::kPopInMs);
        animation->setStartValue(0.0);
        animation->setEndValue(1.0);
        animation->setEasingCurve(QEasingCurve::OutCubic);
        QObject::connect(animation, &QVariantAnimation::valueChanged, _popup,
                         [_popup](const QVariant& _v) { _popup->setWindowOpacity(_v.toReal()); });
        _popup->setWindowOpacity(0.0);
        animation->start(QAbstractAnimation::DeleteWhenStopped);
    }
    static void close(QWidget* _popup)
    {
        QWidget* host = hostOf(_popup);
        if (!host || QCoreApplication::closingDown() || _popup->size().isEmpty()) {
            return;
        }
        const QRect area(host->mapFromGlobal(_popup->mapToGlobal(QPoint())), _popup->size());
        const qreal ratio = _popup->devicePixelRatioF();
        QPixmap picture((QSizeF(_popup->size()) * ratio).toSize());
        picture.setDevicePixelRatio(ratio);
        picture.fill(Qt::transparent);
        {
            QPainter painter(&picture);
            _popup->render(&painter, QPoint(), QRegion(), QWidget::DrawChildren);
        }
        auto ghost = new Ghost(host, picture, area);
        ghost->show();
        ghost->raise();
    }
};

} // namespace

void GlassMenu::prepare(QWidget* _popup)
{
    if (GlassSkin::of(_popup)) {
        return;
    }
    _popup->setAttribute(Qt::WA_TranslucentBackground);
    GlassSkin::install(_popup, Widgets::kMenuRadius)->setDense(true);
}

void GlassMenu::lookThrough(QWidget* _popup, QWidget* _host)
{
    GlassSkin::of(_popup)->setBackdrop(behind(_popup, _host));
}

void GlassMenu::install()
{
    static bool installed = false;
    if (!installed && qApp) {
        installed = true;
        qApp->installEventFilter(new Dresser(qApp));
    }
}
