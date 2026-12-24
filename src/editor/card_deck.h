#pragma once

#include "cork_items.h"
#include "theme/steady_animation.h"

/**
 * Las fichas de un conjunto, ampliadas y en columna sobre el corcho oscurecido (el autor, 22-dic: «al editarlas
 * podrían acercarse a la pantalla como lo hace el guion y podrías scrollear para ver las otras»). Cada una es
 * un reflejo de la del corcho: lo que se escribe aquí pasa a la suya al momento (`CorkPage::deckTyped`), así
 * que el guardado y ⌘Z son los de siempre. Al final, un hueco punteado agrega otra.
 */
class CardDeck : public QGraphicsView
{
public:
    explicit CardDeck(CorkPage* _page)
        : QGraphicsView(_page)
        , m_page(_page)
        , m_cards(new QGraphicsScene(this))
        , m_scrolled(new QTimer(this))
    {
        setObjectName("conjuntoFichas");
        setScene(m_cards);
        m_cards->setItemIndexMethod(QGraphicsScene::NoIndex);
        m_cards->setStickyFocus(true); // un clic en la cartulina, fuera de los renglones, sigue escribiendo
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
        setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
        setFocusPolicy(Qt::StrongFocus);
        setAutoFillBackground(false);
        viewport()->setAutoFillBackground(false);
        setStyleSheet(QStringLiteral("QGraphicsView { background: transparent; border: none; }"));
        m_more = new More;
        m_cards->addItem(m_more);
        m_scrolled->setSingleShot(true);
        m_scrolled->setInterval(120);
        QObject::connect(m_scrolled, &QTimer::timeout, this, [this] {
            setMoving(false);
            // Sin escribir, la elegida es la que quedó al centro.
            if (!editingNote()) {
                if (const QString id = atCenter(); !id.isEmpty() && id != m_current) {
                    m_current = id;
                    m_page->deckMoved();
                }
            }
        });
        QObject::connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
            setMoving(true);
            m_scrolled->start(120);
        });
        hide();
    }
    ~CardDeck() override { m_cards->clear(); }

    QString current() const { return m_current; }
    void setCurrent(const QString& _id) { m_current = _id; }
    QStringList ids() const { return m_ids; }
    CorkNote* card(const QString& _id) const { return m_mirrors.value(_id); }
    CorkNote* editingNote() const
    {
        for (auto mirror : m_mirrors) {
            if (mirror->editing()) {
                return mirror;
            }
        }
        return nullptr;
    }

    /** Pone las fichas _notes (las del corcho, en orden); las que ya estaban se quedan, con lo nuevo. */
    void setCards(const QList<CorkNote*>& _notes)
    {
        QHash<QString, CorkNote*> before = std::exchange(m_mirrors, {});
        m_ids.clear();
        for (auto note : _notes) {
            CorkNote* mirror = before.take(note->id());
            if (!mirror) {
                mirror = new CorkNote(m_page, note->current());
                mirror->becomeMirror();
                mirror->setCursor(Qt::IBeamCursor);
                m_cards->addItem(mirror);
            }
            mirror->assign(note->current(), note->deckTotal());
            // La vista pudo empezar a moverse antes de que existiera esta ficha: sin esto, sus letras se trazaban en cada cuadro
            // de la primera apertura (20 a 40 ms a 2×; 23-dic).
            mirror->holdLetters(m_moving);
            m_mirrors.insert(note->id(), mirror);
            m_ids.append(note->id());
        }
        for (auto gone : std::as_const(before)) {
            m_cards->removeItem(gone);
            // Puede ser la que está recibiendo la tecla.
            QTimer::singleShot(0, m_page, [gone] { delete gone; });
        }
        arrange();
    }
    void clearCards()
    {
        setCards({});
        m_current.clear();
    }

    /** Dónde se ve el papel de una ficha, en coordenadas de la página del corcho. */
    QRectF cardRect(const QString& _id) const
    {
        auto mirror = card(_id);
        if (!mirror) {
            return {};
        }
        return QRectF(mapFromScene(mirror->mapRectToScene(mirror->paper())).boundingRect())
            .translated(viewport()->mapTo(m_page, QPoint()));
    }
    /** La cara exacta de una ficha ampliada, para el vuelo. */
    QImage look(const QString& _id)
    {
        auto mirror = card(_id);
        if (!mirror) {
            return {};
        }
        const QRectF source = mirror->mapRectToScene(mirror->paper());
        const qreal ratio = transform().m11() * devicePixelRatioF();
        QImage image((source.size() * ratio).toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHints(renderHints());
        m_cards->render(&painter, QRectF(QPointF(), QSizeF(image.size())), source, Qt::IgnoreAspectRatio);
        return image;
    }

    void goTo(const QString& _id, bool _animated)
    {
        auto mirror = card(_id);
        if (!mirror) {
            return;
        }
        m_current = _id;
        const QPointF middle = mirror->mapRectToScene(mirror->paper()).center();
        const int before = verticalScrollBar()->value();
        centerOn(0, middle.y());
        const int after = verticalScrollBar()->value();
        if (m_slide) {
            m_slide->stop();
        }
        if (!_animated || before == after || !isVisible()) {
            return;
        }
        verticalScrollBar()->setValue(before);
        auto slide = new SteadyAnimation(this);
        slide->setDuration(300);
        slide->setStartValue(before);
        slide->setEndValue(after);
        slide->setEasingCurve(QEasingCurve::InOutCubic);
        QObject::connect(slide, &QVariantAnimation::valueChanged, this,
                         [this](const QVariant& _value) { verticalScrollBar()->setValue(_value.toInt()); });
        m_slide = slide;
        slide->start(QAbstractAnimation::DeleteWhenStopped);
    }
    /** A escribir en una ficha, con el cursor en _position (-1, al final). */
    void write(const QString& _id, int _position = -1)
    {
        auto mirror = card(_id);
        if (!mirror) {
            return;
        }
        if (auto other = editingNote(); other && other != mirror) {
            other->stopEditing();
        }
        m_current = _id;
        setFocus();
        mirror->startEditing();
        if (_position >= 0) {
            auto cursor = mirror->text()->textCursor();
            cursor.setPosition(qMin(_position, mirror->text()->document()->characterCount() - 1));
            mirror->text()->setTextCursor(cursor);
        }
    }
    /**
     * Mientras algo se mueve, lo escrito va en su propia imagen; quieto o tecleando, se pinta directo. En una pantalla
     * Retina, Qt repone mal un pedazo de esa imagen (solo la mitad del renglón que cambió): la letra nueva salía cortada y
     * el cursor no se veía (el autor, 23-dic).
     */
    void setMoving(bool _on)
    {
        if (m_moving == _on) {
            return;
        }
        m_moving = _on;
        for (auto mirror : std::as_const(m_mirrors)) {
            mirror->holdLetters(_on);
        }
    }
    /** Pinta una vez lo que se va a ver: trazar letras de este tamaño no cabe en un cuadro, y al llegar volando ya están. */
    void readyLetters()
    {
        setMoving(true);
        m_scrolled->start(900); // lo que tarda el vuelo, con holgura
        const qreal ratio = devicePixelRatioF();
        QPixmap away((QSizeF(viewport()->size()) * ratio).toSize());
        away.setDevicePixelRatio(ratio);
        viewport()->render(&away, QPoint(), QRegion(), DrawWindowBackground);
    }
    /** La siguiente (o la anterior). false si no hay. */
    bool step(int _by)
    {
        const int at = int(m_ids.indexOf(m_current)) + _by;
        if (at < 0 || at >= m_ids.size()) {
            return false;
        }
        const bool writing = editingNote();
        goTo(m_ids.at(at), true);
        if (writing) {
            write(m_ids.at(at));
        }
        m_page->deckMoved();
        return true;
    }
    /** Las demás aparecen (o se van) mientras la elegida llega volando. */
    void setOthersOpacity(qreal _opacity)
    {
        for (auto it = m_mirrors.cbegin(); it != m_mirrors.cend(); ++it) {
            it.value()->setOpacity(it.key() == m_current ? 1.0 : _opacity);
        }
        m_more->setOpacity(_opacity);
    }

protected:
    void wheelEvent(QWheelEvent* _event) override
    {
        // Si todavía se estaba deslizando hacia una ficha, manda la mano.
        if (m_slide) {
            m_slide->stop();
        }
        QGraphicsView::wheelEvent(_event);
    }
    void resizeEvent(QResizeEvent* _event) override
    {
        QGraphicsView::resizeEvent(_event);
        arrange();
        goTo(m_current, false);
    }
    bool event(QEvent* _event) override
    {
        // Tab y ⇧Tab pasan de una ficha a otra (Qt las usaría para cambiar de control).
        if (_event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent*>(_event)->key();
            if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
                step(key == Qt::Key_Tab ? 1 : -1);
                return true;
            }
        }
        return QGraphicsView::event(_event);
    }
    void keyPressEvent(QKeyEvent* _event) override
    {
        if (editingNote()) {
            QGraphicsView::keyPressEvent(_event);
            return;
        }
        switch (_event->key()) {
        case Qt::Key_Escape:
            m_page->closeDeckSoon();
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            write(m_current);
            return;
        case Qt::Key_Up:
        case Qt::Key_Left:
        case Qt::Key_PageUp:
            step(-1);
            return;
        case Qt::Key_Down:
        case Qt::Key_Right:
        case Qt::Key_PageDown:
            step(1);
            return;
        case Qt::Key_Backspace:
        case Qt::Key_Delete:
            m_page->deleteSelection();
            return;
        default:
            QGraphicsView::keyPressEvent(_event);
        }
    }
    void mousePressEvent(QMouseEvent* _event) override
    {
        QGraphicsItem* item = itemAt(_event->position().toPoint());
        if (!item) {
            m_page->closeDeckSoon(); // un clic fuera cierra, como en las hojas
            _event->accept();
            return;
        }
        if (item == m_more) {
            if (_event->button() == Qt::LeftButton && !m_ids.isEmpty()) {
                m_page->addCardAfter(m_ids.last());
            }
            _event->accept();
            return;
        }
        QGraphicsView::mousePressEvent(_event);
    }

private:
    /** El hueco punteado del final: otra ficha. */
    class More : public QGraphicsItem
    {
    public:
        More() { setCursor(Qt::PointingHandCursor); }
        QSizeF size{ 300, 56 };
        QRectF boundingRect() const override { return QRectF(QPointF(-2, -2), size + QSizeF(4, 4)); }
        void paint(QPainter* _painter, const QStyleOptionGraphicsItem*, QWidget*) override
        {
            _painter->setPen(QPen(QColor(255, 250, 240, 170), 1.2, Qt::DashLine));
            _painter->setBrush(QColor(255, 250, 240, 26));
            _painter->drawRoundedRect(QRectF(QPointF(), size), 4, 4);
            QFont font("Helvetica Neue");
            font.setPixelSize(13);
            _painter->setFont(font);
            _painter->setPen(QColor(255, 250, 240, 220));
            _painter->drawText(QRectF(QPointF(), size), Qt::AlignCenter, QObject::tr("+  Otra ficha"));
        }
        void resize(const QSizeF& _size)
        {
            prepareGeometryChange();
            size = _size;
        }
    };

    static constexpr qreal kGap = 26;

    /** Todas al centro, una debajo de otra, tan grandes como quepan dejando ver la orilla de las vecinas. */
    void arrange()
    {
        qreal widest = 1, tallest = 1;
        for (const auto& id : std::as_const(m_ids)) {
            const QSizeF size = m_mirrors.value(id)->size();
            widest = std::max(widest, size.width());
            tallest = std::max(tallest, size.height());
        }
        const QSizeF room(std::max(200, viewport()->width()), std::max(200, viewport()->height()));
        const qreal scale = std::clamp(std::min(std::min(room.width() * 0.8, 900.0) / widest, room.height() * 0.62 / tallest), 0.4, 4.0);
        qreal y = 0;
        for (const auto& id : std::as_const(m_ids)) {
            auto mirror = m_mirrors.value(id);
            mirror->setPos(-mirror->size().width() / 2, y);
            y += mirror->size().height() + kGap;
        }
        m_more->resize(QSizeF(widest, 56));
        m_more->setPos(-widest / 2, y);
        y += 56;
        const QSizeF seen = room / scale;
        const qreal first = m_ids.isEmpty() ? 0 : m_mirrors.value(m_ids.first())->size().height();
        const qreal last = m_ids.isEmpty() ? 0 : m_mirrors.value(m_ids.last())->size().height();
        // Que la primera y la última también puedan quedar al centro.
        const qreal above = std::max<qreal>(20, (seen.height() - first) / 2);
        const qreal below = std::max<qreal>(20, (seen.height() - last) / 2 - 56 - kGap);
        if (!qFuzzyCompare(transform().m11(), scale)) {
            setTransform(QTransform::fromScale(scale, scale));
        }
        setSceneRect(QRectF(-seen.width() / 2, -above, seen.width(), y + above + below));
    }
    QString atCenter() const
    {
        const qreal middle = mapToScene(viewport()->rect().center()).y();
        QString best;
        qreal least = 1e9;
        for (const auto& id : m_ids) {
            const qreal away = std::abs(m_mirrors.value(id)->sceneBoundingRect().center().y() - middle);
            if (away < least) {
                least = away;
                best = id;
            }
        }
        return best;
    }

    CorkPage* m_page;
    QGraphicsScene* m_cards;
    QTimer* m_scrolled;
    QHash<QString, CorkNote*> m_mirrors;
    QStringList m_ids;
    QString m_current;
    More* m_more = nullptr;
    bool m_moving = false;
    QPointer<QVariantAnimation> m_slide;
};
