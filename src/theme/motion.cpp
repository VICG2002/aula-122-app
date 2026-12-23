#include "motion.h"
#include "spring.h"
#include "steady_animation.h"

#include <vector>

#include "glass_menu.h"
#include "theme.h"

#include <QApplication>
#include <QEasingCurve>
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPropertyAnimation>
#include <QTimer>
#include <QVariantAnimation>

namespace Motion {

namespace {

constexpr auto kToastName = "avisoFlotante";

/** El aviso: una píldora pintada a mano (sin efectos de gráficos, que pesan). */
class Toast : public QWidget
{
public:
    Toast(QWidget* _parent)
        : QWidget(_parent)
    {
        setObjectName(kToastName);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        m_animation = new SteadyAnimation(this);
        m_animation->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant& _value) {
            m_progress = _value.toReal();
            place();
            update();
        });
        connect(m_animation, &QVariantAnimation::finished, this, [this] {
            if (m_progress <= 0.0) {
                hide();
            }
        });
        m_stay = new QTimer(this);
        m_stay->setSingleShot(true);
        connect(m_stay, &QTimer::timeout, this, [this] { animateTo(0.0, 220); });
        _parent->installEventFilter(this);
    }

    void say(const QString& _text, bool _error)
    {
        m_text = _text;
        setProperty("texto", _text); // para las pruebas
        m_error = _error;
        QFont font = Theme::font(Theme::FontRole::Body2);
        setFont(font);
        const QFontMetrics metrics(font);
        resize(metrics.horizontalAdvance(m_text) + 40, metrics.height() + 22);
        show();
        raise();
        animateTo(1.0, 240);
        // Lo que dice un error se lee más despacio.
        m_stay->start(_error ? 6000 : 2600);
        if (_error) {
            QTimer::singleShot(240, this, [this] { m_shake = true; shake(this); });
        }
    }

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override
    {
        if (_watched == parent() && _event->type() == QEvent::Resize) {
            place();
        }
        return false;
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setOpacity(m_progress);
        const auto& c = Theme::color();
        const QRectF pill = QRectF(rect()).adjusted(4, 2, -4, -6);
        // Sombra en capas, teñida del fondo.
        for (int i = 0; i < 3; ++i) {
            QColor shade = c.shadow;
            shade.setAlpha(28 - i * 8);
            painter.setPen(Qt::NoPen);
            painter.setBrush(shade);
            const qreal grow = i * 1.5;
            painter.drawRoundedRect(pill.translated(0, 2.5).adjusted(-grow, -grow, grow, grow),
                                    pill.height() / 2 + grow, pill.height() / 2 + grow);
        }
        QColor fill = c.surface;
        fill.setAlpha(245);
        painter.setBrush(fill);
        painter.setPen(m_error ? QPen(c.error, 1.2) : Qt::NoPen);
        painter.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
        painter.setPen(m_error ? c.error : c.onSurface);
        painter.drawText(pill, Qt::AlignCenter, m_text);
    }

private:
    void animateTo(qreal _target, int _ms)
    {
        m_animation->stop();
        m_animation->setDuration(_ms);
        m_animation->setStartValue(m_progress);
        m_animation->setEndValue(_target);
        m_animation->start();
    }
    void place()
    {
        if (m_shake) {
            return; // la sacudida mueve el aviso; place no la pisa
        }
        auto host = parentWidget();
        const int rest = host->height() - height() - 28;
        move((host->width() - width()) / 2, rest + qRound((1.0 - m_progress) * 14));
    }

public:
    bool m_shake = false;

private:
    QString m_text;
    bool m_error = false;
    qreal m_progress = 0.0;
    QVariantAnimation* m_animation = nullptr;
    QTimer* m_stay = nullptr;
};

} // namespace

void install()
{
    GlassMenu::install();
}

void shake(QWidget* _widget)
{
    if (!_widget || _widget->property("sacudiendo").toBool()) {
        return;
    }
    _widget->setProperty("sacudiendo", true);
    const QPoint base = _widget->pos();
    auto animation = new SteadyAnimation(_widget);
    animation->setDuration(320);
    animation->setStartValue(0.0);
    animation->setEndValue(1.0);
    QPointer<QWidget> widget(_widget);
    QObject::connect(animation, &QVariantAnimation::valueChanged, _widget, [widget, base](const QVariant& _value) {
        // Una oscilación que se apaga: 3 idas y vueltas, de 8 píxeles a nada.
        const qreal t = _value.toReal();
        const qreal offset = std::sin(t * 3.14159265 * 6) * 8.0 * (1.0 - t);
        widget->move(base + QPoint(qRound(offset), 0));
    });
    QObject::connect(animation, &QVariantAnimation::finished, _widget, [widget, base] {
        widget->move(base);
        widget->setProperty("sacudiendo", false);
        if (auto toast = dynamic_cast<Toast*>(widget.data())) {
            toast->m_shake = false;
        }
    });
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

void toast(QWidget* _parent, const QString& _text, bool _error)
{
    if (!_parent || _text.isEmpty()) {
        return;
    }
    auto toast = dynamic_cast<Toast*>(_parent->findChild<QWidget*>(kToastName, Qt::FindDirectChildrenOnly));
    if (!toast) {
        toast = new Toast(_parent);
    }
    toast->say(_text, _error);
}

IconSwap::IconSwap(QWidget* _parent)
    : QWidget(_parent)
{
    m_animation = new SteadyAnimation(this);
    m_animation->setDuration(260);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant& _value) {
        m_progress = _value.toReal();
        update();
    });
}

void IconSwap::setPixmap(const QPixmap& _pixmap, bool _animate)
{
    const bool same = !m_current.isNull() && _pixmap.toImage() == m_current.toImage();
    m_previous = m_current;
    m_current = _pixmap;
    if (!_animate || same || m_previous.isNull()) {
        m_animation->stop();
        m_progress = 1.0;
        update();
        return;
    }
    m_animation->stop();
    m_progress = 0.0;
    m_animation->start();
}

void IconSwap::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF area = rect();
    const auto draw = [&](const QPixmap& _pixmap, qreal _opacity, qreal _scale) {
        if (_pixmap.isNull() || _opacity <= 0) {
            return;
        }
        const QSizeF size = _pixmap.deviceIndependentSize() * _scale;
        painter.setOpacity(_opacity);
        painter.drawPixmap(QRectF(area.center() - QPointF(size.width() / 2, size.height() / 2), size),
                           _pixmap, _pixmap.rect());
    };
    // La anterior se encoge y se va; la nueva llega un poco grande y se asienta.
    draw(m_previous, 1.0 - m_progress, 1.0 - 0.25 * m_progress);
    const qreal pop = m_progress < 0.6 ? 0.75 + 0.42 * (m_progress / 0.6) : 1.17 - 0.17 * ((m_progress - 0.6) / 0.4);
    draw(m_current, m_progress, m_progress >= 1.0 ? 1.0 : pop);
}

void fade(QWidget* _widget, bool _shown, int _ms)
{
    if (!_widget) {
        return;
    }
    const QVariant wanted = _widget->property("motionShown");
    const bool running = _widget->findChild<QVariantAnimation*>("fundido", Qt::FindDirectChildrenOnly);
    if (wanted.isValid() && wanted.toBool() == _shown && (running || _widget->isVisible() == _shown)) {
        return; // ya va (o ya está) hacia allá
    }
    _widget->setProperty("motionShown", _shown);
    if (auto previous = _widget->findChild<QVariantAnimation*>("fundido", Qt::FindDirectChildrenOnly)) {
        previous->setObjectName(QString());
        previous->stop();
        previous->deleteLater();
    }
    if (_ms <= 0) {
        _widget->setGraphicsEffect(nullptr);
        _widget->setVisible(_shown);
        return;
    }
    auto effect = qobject_cast<QGraphicsOpacityEffect*>(_widget->graphicsEffect());
    const qreal from = effect ? effect->opacity() : (_widget->isVisible() ? 1.0 : 0.0);
    if (!effect) {
        effect = new QGraphicsOpacityEffect(_widget);
        effect->setOpacity(from);
        _widget->setGraphicsEffect(effect);
    }
    _widget->show();
    auto animation = new SteadyAnimation(_widget);
    animation->setObjectName("fundido");
    animation->setDuration(_ms);
    animation->setStartValue(from);
    animation->setEndValue(_shown ? 1.0 : 0.0);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    QPointer<QWidget> widget = _widget;
    QObject::connect(animation, &QVariantAnimation::valueChanged, _widget, [widget](const QVariant& _value) {
        if (widget) {
            if (auto e = qobject_cast<QGraphicsOpacityEffect*>(widget->graphicsEffect())) {
                e->setOpacity(_value.toReal());
            }
        }
    });
    QObject::connect(animation, &QVariantAnimation::finished, _widget, [widget, _shown] {
        if (widget) {
            widget->setGraphicsEffect(nullptr);
            widget->setVisible(_shown);
        }
    });
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

void fadeIn(QWidget* _widget, int _ms)
{
    if (!_widget || !_widget->isVisible()) {
        return;
    }
    // Su sombra (si tiene) llega con él.
    if (auto parent = _widget->parentWidget()) {
        for (auto shadow : parent->findChildren<QWidget*>("sombraSuave", Qt::FindDirectChildrenOnly)) {
            if (shadow->property("sombraDe").value<QObject*>() == _widget && shadow->isVisible()) {
                fadeIn(shadow, _ms);
            }
        }
    }
    auto effect = new QGraphicsOpacityEffect(_widget);
    effect->setOpacity(0);
    _widget->setGraphicsEffect(effect);
    auto animation = new SteadyAnimation(_widget);
    animation->setDuration(_ms);
    animation->setStartValue(0.0);
    animation->setEndValue(1.0);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    QPointer<QGraphicsOpacityEffect> guard = effect;
    QObject::connect(animation, &QVariantAnimation::valueChanged, _widget, [guard](const QVariant& _v) {
        if (guard) {
            guard->setOpacity(_v.toReal());
        }
    });
    QPointer<QWidget> widget = _widget;
    QObject::connect(animation, &QVariantAnimation::finished, _widget, [widget, guard] {
        if (widget && guard && widget->graphicsEffect() == guard) {
            widget->setGraphicsEffect(nullptr);
        }
    });
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

namespace {

class Dissolve : public QWidget
{
public:
    Dissolve(QWidget* _host, const QPixmap& _before, const QPixmap& _after)
        : QWidget(_host)
        , m_before(_before)
        , m_after(_after)
    {
        setObjectName("fundidoDePantalla");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(_host->rect());
        _host->installEventFilter(this);
    }
    void setMix(qreal _mix)
    {
        m_mix = _mix;
        update();
    }

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override
    {
        if (_watched == parent() && _event->type() == QEvent::Resize) {
            hide(); // las fotos ya no miden lo que la ventana
            deleteLater();
        }
        return false;
    }
    void paintEvent(QPaintEvent* _event) override
    {
        QPainter painter(this);
        painter.setRenderHint(Motion::kExactCopy);
        const auto put = [&](const QPixmap& _picture) {
            for (const QRect& part : _event->region()) {
                const qreal ratio = _picture.devicePixelRatio();
                painter.drawPixmap(QRectF(part), _picture, QRectF(QPointF(part.topLeft()) * ratio, QSizeF(part.size()) * ratio));
            }
        };
        put(m_after);
        if (m_mix < 1) {
            painter.setOpacity(1 - m_mix);
            put(m_before);
        }
    }

private:
    QPixmap m_before, m_after;
    qreal m_mix = 0;
};

/**
 * El corcho que baja sobre lo que haya y sale hacia abajo. Lo de atrás se mueve un poco en el mismo sentido y
 * se oscurece: se siente que uno está delante del otro. Son dos fotos que se copian en píxeles enteros, sin escalar.
 */
class Lowering : public QWidget
{
public:
    explicit Lowering(QWidget* _host)
        : QWidget(_host)
        , m_ticker(new Ticker(this, [this](double _dt) { step(_dt); }))
    {
        setObjectName("fundidoDePantalla"); // el que llegue después lo reemplaza, como a un fundido
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(_host->rect());
        _host->installEventFilter(this);
        m_at.response = 0.52;
        m_at.jump(-1);
    }
    /** Hacia dónde va. Si ya venía en camino, sigue desde ahí y con la velocidad que lleva. */
    void send(const QPixmap& _sheet, const QPixmap& _still, bool _in)
    {
        if (m_sheet.isNull() && !_in) {
            m_at.jump(0);
        }
        m_sheet = _sheet;
        m_still = _still;
        m_in = _in;
        // Al salir apunta más abajo de la orilla: se va con vuelo, no frenando.
        m_at.target = _in ? 0 : 1.2;
        m_at.response = _in ? 0.52 : 0.64;
        m_ticker->start();
        update();
    }

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override
    {
        if (_watched == parent() && _event->type() == QEvent::Resize) {
            finish();
        }
        return false;
    }
    void paintEvent(QPaintEvent* _event) override
    {
        QPainter painter(this);
        painter.setRenderHint(Motion::kExactCopy);
        painter.setClipRegion(_event->region());
        const qreal ratio = m_sheet.devicePixelRatio();
        const auto whole = [ratio](qreal _y) { return qRound(_y * ratio) / ratio; };
        const qreal top = whole(m_at.value * height()), bottom = top + height();
        const auto put = [&](const QPixmap& _picture, qreal _shift, const QRectF& _part) {
            const QRectF part = _part & QRectF(rect());
            if (part.height() > 0) {
                painter.drawPixmap(part, _picture, QRectF((part.topLeft() - QPointF(0, _shift)) * ratio, part.size() * ratio));
            }
        };
        constexpr qreal kFollow = 0.12; // cuánto acompaña lo de atrás
        const qreal cover = 1 - std::min<qreal>(1, std::abs(m_at.value)); // 1: el corcho lo tapa todo
        const bool above = top > 0; // ya va saliendo: lo de atrás se ve arriba
        const QRectF rest = above ? QRectF(0, 0, width(), top) : QRectF(0, bottom, width(), height() - bottom);
        put(m_still, whole((above ? -1 : 1) * kFollow * cover * height()), rest);
        painter.fillRect(rest, QColor(0, 0, 0, int(70 * cover)));
        constexpr qreal kShadow = 44;
        const qreal edge = above ? top : bottom;
        if (edge > 0 && edge < height()) {
            const qreal way = above ? -1 : 1;
            QLinearGradient shade(0, edge, 0, edge + way * kShadow);
            shade.setColorAt(0, QColor(0, 0, 0, 105));
            shade.setColorAt(0.35, QColor(0, 0, 0, 40));
            shade.setColorAt(1, QColor(0, 0, 0, 0));
            painter.fillRect(QRectF(0, above ? edge - kShadow : edge, width(), kShadow), shade);
        }
        put(m_sheet, top, QRectF(0, top, width(), height()));
    }

private:
    void step(double _dt)
    {
        m_at.step(_dt);
        update();
        if (m_in ? m_at.resting(0.4 / std::max(1, height())) : m_at.value >= 1) {
            finish();
        }
    }
    void finish()
    {
        m_ticker->stop();
        setObjectName({}); // ya no cuenta como en camino
        hide();
        deleteLater();
    }

    QPixmap m_sheet, m_still;
    Spring m_at; //!< dónde va el corcho, en altos de ventana: −1 arriba, 0 en su lugar, 1 abajo
    bool m_in = true;
    Ticker* m_ticker;
};

} // namespace

QPixmap look(QWidget* _widget)
{
    return _widget && _widget->isVisible() && !_widget->size().isEmpty() ? _widget->grab() : QPixmap();
}

QWidget* lower(QWidget* _host, const QPixmap& _sheet, const QPixmap& _still, bool _in)
{
    if (!_host || !_host->isVisible() || _sheet.isNull() || _still.isNull() || _sheet.size() != _still.size()) {
        return nullptr;
    }
    Lowering* layer = nullptr;
    for (auto old : _host->findChildren<QWidget*>("fundidoDePantalla", Qt::FindDirectChildrenOnly)) {
        if (auto same = dynamic_cast<Lowering*>(old); same && !layer) {
            layer = same;
            continue;
        }
        old->hide();
        old->deleteLater();
    }
    if (!layer) {
        layer = new Lowering(_host);
    }
    layer->send(_sheet, _still, _in);
    layer->show();
    layer->raise();
    return layer;
}

QWidget* dissolve(QWidget* _host, const QPixmap& _before, const QPixmap& _after, int _ms)
{
    if (!_host || !_host->isVisible() || _before.isNull() || _after.isNull() || _before.size() != _after.size()) {
        return nullptr;
    }
    // Si llega otro cambio antes de terminar, el nuevo manda.
    for (auto old : _host->findChildren<QWidget*>("fundidoDePantalla", Qt::FindDirectChildrenOnly)) {
        old->hide();
        old->deleteLater();
    }
    auto layer = new Dissolve(_host, _before, _after);
    layer->show();
    layer->raise();
    auto animation = new SteadyAnimation(layer);
    animation->setDuration(_ms);
    animation->setStartValue(0.0);
    animation->setEndValue(1.0);
    animation->setEasingCurve(QEasingCurve::InOutSine);
    QObject::connect(animation, &QVariantAnimation::valueChanged, layer, [layer](const QVariant& _v) { layer->setMix(_v.toReal()); });
    QObject::connect(animation, &QVariantAnimation::finished, layer, [layer] {
        layer->hide();
        layer->deleteLater();
    });
    animation->start(QAbstractAnimation::DeleteWhenStopped);
    return layer;
}

void fadeOutCopy(QWidget* _widget, QWidget* _over, int _ms)
{
    if (!_widget || !_over || !_widget->isVisible() || _widget->size().isEmpty()) {
        return;
    }
    auto copy = new QLabel(_over);
    copy->setAttribute(Qt::WA_TransparentForMouseEvents);
    copy->setAttribute(Qt::WA_TranslucentBackground);
    copy->setStyleSheet("background: transparent;");
    // Sobre nada: `grab()` pondría detrás el fondo liso de la paleta y se vería un cuadrado.
    const qreal ratio = _widget->devicePixelRatioF();
    QPixmap picture(_widget->size() * ratio);
    picture.setDevicePixelRatio(ratio);
    picture.fill(Qt::transparent);
    {
        QPainter painter(&picture);
        _widget->render(&painter, QPoint(), QRegion(), QWidget::DrawChildren);
    }
    copy->setPixmap(picture);
    copy->setGeometry(QRect(_widget->mapTo(_over, QPoint()), _widget->size()));
    copy->show();
    copy->raise();
    copy->setProperty("motionShown", true);
    fade(copy, false, _ms);
    QTimer::singleShot(_ms + 100, copy, &QObject::deleteLater);
}

namespace {

/** La sombra: hermana del widget, justo debajo de él, transparente al ratón. */
class SoftShadow : public QWidget
{
public:
    SoftShadow(QWidget* _target, int _corner, int _blur, QPoint _offset, QColor _color)
        : QWidget(_target->parentWidget())
        , m_target(_target)
        , m_corner(_corner)
        , m_blur(_blur)
        , m_offset(_offset)
        , m_color(_color)
    {
        setObjectName("sombraSuave");
        setProperty("sombraDe", QVariant::fromValue<QObject*>(_target));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        _target->installEventFilter(this);
        follow();
    }

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override
    {
        if (_watched == m_target) {
            switch (_event->type()) {
            case QEvent::Move:
            case QEvent::Resize:
            case QEvent::Show:
            case QEvent::Hide:
            case QEvent::ZOrderChange:
            case QEvent::ParentChange:
                QTimer::singleShot(0, this, [this] { follow(); });
                follow();
                break;
            default:
                break;
            }
        }
        return QWidget::eventFilter(_watched, _event);
    }
    void paintEvent(QPaintEvent*) override
    {
        if (m_image.isNull()) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(Motion::kExactCopy);
        painter.drawImage(QPointF(), m_image);
    }

private:
    void follow()
    {
        if (!m_target) {
            return;
        }
        if (parentWidget() != m_target->parentWidget()) {
            setParent(m_target->parentWidget());
        }
        const bool visible = m_target->isVisibleTo(m_target->parentWidget()) && m_target->parentWidget();
        if (!visible) {
            hide();
            return;
        }
        const int margin = m_blur + 2;
        const QRect area = m_target->geometry().adjusted(-margin, -margin, margin, margin).translated(m_offset);
        if (area.size() != m_size || !qFuzzyCompare(devicePixelRatioF(), m_ratio)) {
            m_size = area.size();
            m_ratio = devicePixelRatioF();
            m_image = shadowImage(m_target->size(), margin);
        }
        if (geometry() != area) {
            setGeometry(area);
        }
        show();
        stackUnder(m_target);
    }
    QImage shadowImage(QSize _size, int _margin) const
    {
        const qreal ratio = m_ratio;
        const QSize full((QSizeF(_size + QSize(2 * _margin, 2 * _margin)) * ratio).toSize());
        QImage mask(full, QImage::Format_Alpha8);
        mask.fill(0);
        {
            QPainter painter(&mask);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.scale(ratio, ratio);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0, 0, 0, 255));
            const qreal corner = qMin<qreal>(m_corner, qMin(_size.width(), _size.height()) / 2.0);
            painter.drawRoundedRect(QRectF(_margin, _margin, _size.width(), _size.height()), corner, corner);
        }
        // Tres pasadas de caja: se parece a un desenfoque gaussiano (el de QGraphicsDropShadowEffect).
        const int radius = qMax(1, qRound(m_blur * ratio / 3.0));
        for (int pass = 0; pass < 3; ++pass) {
            boxBlur(mask, radius, true);
            boxBlur(mask, radius, false);
        }
        QImage shadow(full, QImage::Format_ARGB32_Premultiplied);
        shadow.fill(Qt::transparent);
        for (int y = 0; y < full.height(); ++y) {
            const uchar* a = mask.constScanLine(y);
            auto out = reinterpret_cast<QRgb*>(shadow.scanLine(y));
            for (int x = 0; x < full.width(); ++x) {
                const int alpha = a[x] * m_color.alpha() / 255;
                out[x] = qPremultiply(qRgba(m_color.red(), m_color.green(), m_color.blue(), alpha));
            }
        }
        shadow.setDevicePixelRatio(ratio);
        return shadow;
    }
    static void boxBlur(QImage& _mask, int _radius, bool _horizontal)
    {
        // Directo sobre la memoria de la imagen (scanLine() por píxel la revisaba cada vez).
        const int w = _mask.width(), h = _mask.height();
        uchar* bits = _mask.bits();
        const qsizetype stride = _mask.bytesPerLine();
        const int lines = _horizontal ? h : w, length = _horizontal ? w : h;
        const qsizetype step = _horizontal ? 1 : stride;
        std::vector<int> buffer(size_t(length) + 2 * _radius + 1, 0);
        const int window = 2 * _radius + 1;
        for (int line = 0; line < lines; ++line) {
            uchar* start = _horizontal ? bits + line * stride : bits + line;
            for (int i = 0; i < length; ++i) {
                buffer[size_t(i + _radius)] = start[i * step];
            }
            int sum = 0;
            for (int i = 0; i < window; ++i) {
                sum += buffer[size_t(i)];
            }
            for (int i = 0; i < length; ++i) {
                start[i * step] = uchar(sum / window);
                sum += buffer[size_t(i + window)] - buffer[size_t(i)];
            }
            // (los bordes de buffer siguen en 0)
        }
    }

    QPointer<QWidget> m_target;
    int m_corner;
    int m_blur;
    QPoint m_offset;
    QColor m_color;
    QSize m_size;
    qreal m_ratio = 0;
    QImage m_image;
};

} // namespace

void softShadow(QWidget* _widget, int _cornerRadius, int _blur, QPoint _offset, QColor _color)
{
    if (!_widget || !_widget->parentWidget()) {
        return;
    }
    _widget->setGraphicsEffect(nullptr);
    new SoftShadow(_widget, _cornerRadius, _blur, _offset, _color);
}

} // namespace Motion
