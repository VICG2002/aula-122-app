#pragma once

#include "credential.h"
#include "links.h"
#include "theme/ink_wear.h"
#include "theme/sketches.h"
#include "theme/textures.h"

#include <QHash>
#include <QMutex>

// Las piezas del corcho (editor/cork_page.h): el texto de una nota, la nota (post-it, ficha o
// foto), el hilo y la vista. Van en un encabezado para que las pruebas las puedan tocar.

#include "board/board_view.h"
#include "board/tape.h"
#include "cork_page.h"
#include "app/preferences.h"
#include "cork_documents.h"
#include "cork_look.h"
#include "marker.h"
#include "video_links.h"
#include "cork_paper.h"
#include "cork_texture.h"

#include "emphasis.h"
#include "proofing.h"
#include "theme/theme.h"
#include "theme/widgets.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QImageReader>
#include <QKeyEvent>
#include <QMimeData>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QScrollBar>
#include <QStyleOptionGraphicsItem>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QElapsedTimer>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>
#include <QMenu>

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <utility>

#include <cmath>

using namespace cork;

// ---------------------------------------------------------------------------------------------
// El texto de un post-it o una ficha.

class CorkNote;

class CorkNoteText : public QGraphicsTextItem
{
public:
    CorkNoteText(CorkPage* _page, QGraphicsItem* _parent)
        : QGraphicsTextItem(_parent)
        , m_page(_page)
    {
        setDefaultTextColor(kInk);
        setTextInteractionFlags(Qt::NoTextInteraction);
        setAcceptedMouseButtons(Qt::NoButton);
        m_links = new Links::Painter(document(), &Links::onPaper, [this] { return isVideoName(); });
    }
    void setEditing(bool _on)
    {
        setTextInteractionFlags(_on ? Qt::TextEditorInteraction : Qt::NoTextInteraction);
        setAcceptedMouseButtons(_on ? Qt::LeftButton | Qt::RightButton : Qt::NoButton);
        setFlag(ItemIsFocusable, _on);
        if (!_on) {
            auto cursor = textCursor();
            cursor.clearSelection();
            setTextCursor(cursor);
        }
    }

    void paint(QPainter* _painter, const QStyleOptionGraphicsItem* _option, QWidget* _widget) override
    {
        // Sin el recuadro punteado que Qt pinta alrededor del texto con foco: se escribe en el papel.
        QStyleOptionGraphicsItem option(*_option);
        option.state &= ~(QStyle::State_Selected | QStyle::State_HasFocus);
        QGraphicsTextItem::paint(_painter, &option, _widget);
        paintIssues(_painter);
    }

    /** ¿Lo escrito es el nombre de un video, y por eso todo es vínculo? */
    bool isVideoName() const;
    /** Su foto se volvió la de un video, o dejó de serlo: el azul se pone o se quita. */
    void linkChanged()
    {
        m_checkedWords = -1;
        m_links->rehighlight();
    }

    /** Los avisos de ortografía y puntuación del texto de ahora (se revisa solo si cambió). */
    const QVector<TextIssue>& issues()
    {
        if (isVideoName()) { // así se llama: no es algo que corregir
            m_issues.clear();
            m_checkedWords = -1;
            return m_issues;
        }
        const QString text = toPlainText();
        if (text != m_checkedText || Proofing::settings().knownWords.size() != m_checkedWords
            || Spelling::instance().generation() != m_checkedGeneration) {
            m_checkedGeneration = Spelling::instance().generation(); // una palabra añadida al diccionario
            m_checkedText = text;
            m_checkedWords = Proofing::settings().knownWords.size();
            m_issues = Proofing::check(text, true);
        }
        return m_issues;
    }
    /** La onda roja o azul bajo cada aviso, en las coordenadas del texto (como en las hojas). */
    void paintIssues(QPainter* _painter)
    {
        const auto& found = issues();
        if (found.isEmpty()) {
            return;
        }
        const QString text = m_checkedText;
        const bool live = textInteractionFlags() != Qt::NoTextInteraction;
        const int cursorAt = textCursor().position();
        QTextDocument* doc = document();
        _painter->save();
        for (const auto& issue : Proofing::marks(text, found)) {
            const int from = issue.start, to = issue.start + issue.length;
            // La palabra que se está escribiendo no se marca.
            if (live && cursorAt >= from && cursorAt <= to) {
                continue;
            }
            for (QTextBlock block = doc->findBlock(from); block.isValid() && block.position() < to;
                 block = block.next()) {
                const QRectF box = doc->documentLayout()->blockBoundingRect(block);
                QTextLayout* layout = block.layout();
                for (int i = 0; layout && i < layout->lineCount(); ++i) {
                    const QTextLine line = layout->lineAt(i);
                    const int a = qMax(from - block.position(), line.textStart());
                    const int b = qMin(to - block.position(), line.textStart() + line.textLength());
                    if (a >= b) {
                        continue;
                    }
                    const qreal y = box.top() + line.y() + line.ascent() + 2.5;
                    Proofing::drawWave(_painter, box.left() + line.cursorToX(a), box.left() + line.cursorToX(b), y,
                                       Proofing::colorFor(issue.kind));
                }
            }
        }
        _painter->restore();
    }

protected:
    void focusOutEvent(QFocusEvent* _event) override
    {
        QGraphicsTextItem::focusOutEvent(_event);
        // Al abrir un menú contextual el foco se va un momento: eso no termina la escritura.
        if (_event->reason() != Qt::PopupFocusReason && _event->reason() != Qt::ActiveWindowFocusReason
            && textInteractionFlags() != Qt::NoTextInteraction) {
            finish();
        }
    }
    void keyPressEvent(QKeyEvent* _event) override;
    void inputMethodEvent(QInputMethodEvent* _event) override;
    void contextMenuEvent(QGraphicsSceneContextMenuEvent* _event) override;

private:
    void finish();
    CorkNote* note() const;
    CorkPage* m_page;
    Links::Painter* m_links = nullptr;
    QString m_checkedText;
    int m_checkedWords = -1;
    int m_checkedGeneration = -1;
    QVector<TextIssue> m_issues;
};

// ---------------------------------------------------------------------------------------------
// Un post-it, una ficha o una foto.

/** Lo elegido, sutil: una línea fina pegada al papel. */
inline void paintOutline(QPainter* _painter, const QRectF& _paper, qreal _lod)
{
    const qreal gap = 1.5 * screenUnit(_lod);
    _painter->save();
    _painter->setRenderHint(QPainter::Antialiasing, false);
    QColor line = kSelection;
    line.setAlpha(190);
    _painter->setPen(QPen(line, 0)); // cosmético: un píxel a cualquier zoom
    _painter->setBrush(Qt::NoBrush);
    _painter->drawRect(_paper.adjusted(-gap, -gap, gap, gap));
    _painter->restore();
}
/** La esquina para cambiar el tamaño. */
inline void paintGrip(QPainter* _painter, const QRectF& _paper)
{
    _painter->setRenderHint(QPainter::Antialiasing);
    _painter->setPen(QPen(QColor(0, 0, 0, 90), 1.2));
    for (int i = 1; i <= 3; ++i) {
        const qreal d = i * 4.5;
        _painter->drawLine(QPointF(_paper.right() - d, _paper.bottom() - 2), QPointF(_paper.right() - 2, _paper.bottom() - d));
    }
}

/**
 * Lo que se pinta de un papel en este cuadro, en valores: lo decide el hilo de la interfaz (`CorkNote::frame`) y se pinta en
 * varios núcleos a la vez, junto con el corcho y los hilos (`CorkView::drawBackground`). Con cientos de papeles a la vista,
 * pintarlos uno por uno era la mitad de cada cuadro del pellizco (el autor, 23-dic: «debería aguantar el nivel 10 sin sudar»).
 */
struct NoteFrame {
    enum class Kind { Nothing, Far, Look };
    Kind kind = Kind::Nothing;
    QPointF pos;
    QRectF paper;
    QRectF bounds; //!< todo lo que mancha, en unidades del corcho
    // Muy lejos: un rectángulo de su color, con su sombra; la foto, en miniatura.
    bool pin = false;
    QPointF pinAt;
    CorkBoard::PinStyle pinStyle = CorkBoard::PinStyle::Ball;
    QColor color;
    qreal down = 0;
    QImage photo;
    QRectF inner, source;
    // De cerca: su imagen, y la anterior si se está fundiendo con ella.
    QImage look, from;
    QRectF area, fromArea;
    qreal scale = 1, fromScale = 1, mix = 1;
    qreal round = 0; //!< las esquinas redondas de la credencial
    bool still = true;
    bool chosen = false; //!< con muchos elegidos, su línea también va aquí (con pocos, encima: `CorkNote::paint`)

    /** _painter ya está en el lugar del papel. */
    void paint(QPainter* _painter, qreal _deviceScale, qreal _ratio, qreal _edge) const
    {
        if (kind == Kind::Far) {
            paintFar(_painter, _deviceScale);
        } else if (kind == Kind::Look) {
            if (from.isNull()) {
                BoardView::drawLook(_painter, area, look, scale, _deviceScale, _ratio, still, paper, _edge);
                return;
            }
            // La anterior entera y la nueva encima, solo dentro de la tarjeta, que es opaca: así la mezcla es exacta y la
            // sombra, que es la misma en las dos, no se suma.
            BoardView::drawLook(_painter, fromArea, from, fromScale, _deviceScale, _ratio, still, paper, _edge);
            QPainterPath card;
            round > 0 ? card.addRoundedRect(paper, round, round) : card.addRect(paper);
            _painter->save();
            _painter->setClipPath(card, Qt::IntersectClip);
            _painter->setOpacity(_painter->opacity() * mix);
            BoardView::drawLook(_painter, area, look, scale, _deviceScale, _ratio, still, paper, _edge);
            _painter->restore();
        }
    }

private:
    void paintFar(QPainter* _painter, qreal _deviceScale) const
    {
        const QRectF& r = paper;
        _painter->save();
        _painter->setRenderHint(QPainter::Antialiasing, true);
        if (pin) {
            drawPin(_painter, pinAt, color, pinStyle);
            _painter->restore();
            return;
        }
        _painter->setPen(Qt::NoPen);
        // La sombra: lo que oscurece la de cerca, para que no brinque al pasar de una a otra. Suavizada: a esta
        // distancia mide menos de un píxel, y sin suavizar aparecía y desaparecía al hacer zoom (el autor, 22-dic).
        const QColor shade(40, 24, 10, 70); // café como las demás
        const qreal under = 1.0 / qMax<qreal>(0.01, _deviceScale); // un píxel por debajo del papel
        const qreal side = 4.8;
        _painter->fillRect(QRectF(QPointF(r.left() + 2, r.bottom() - under), QPointF(r.right() + side, r.bottom() + down)), shade);
        _painter->fillRect(QRectF(QPointF(r.right() - under, r.top() + 4), QPointF(r.right() + side, r.bottom() - under)), shade);
        _painter->fillRect(r, color); // con la orilla suavizada: en píxeles enteros tapaba parte de la sombra
        _painter->setRenderHint(QPainter::Antialiasing, false);
        if (!photo.isNull()) {
            _painter->drawImage(inner, photo, source);
        }
        _painter->restore();
    }
};

class CorkNote : public QGraphicsItem
{
public:
    CorkNote(CorkPage* _page, const CorkBoard::Item& _item)
        : m_page(_page)
        , m_item(_item)
    {
        setFlags(ItemIsSelectable | ItemIsMovable | ItemSendsGeometryChanges);
        setAcceptHoverEvents(true);
        setPos(_item.rect.topLeft());
        m_size = _item.rect.size();
        m_unformed = hasText();
        m_page->rememberNote(this);
    }

    ~CorkNote() override { m_page->forgetNote(this); }

    enum { Type = UserType + 1 };
    int type() const override { return Type; }

    const CorkBoard::Item& item() const { return m_item; }
    QString id() const { return m_item.id; }
    CorkBoard::Kind kind() const { return m_item.kind; }

    /** Lo que se guarda: con la posición, el tamaño, el texto y su énfasis de ahora. */
    CorkBoard::Item current() const
    {
        CorkBoard::Item item = m_item;
        item.rect = QRectF(pos(), m_size);
        if (m_text) { // si todavía no se ha formado, lo que se leyó del disco
            item.text = m_text->toPlainText();
            item.spans = spansOf(m_text->document());
        }
        return item;
    }
    /** El énfasis de un texto, en tramos. */
    static QVector<CorkBoard::Span> spansOf(const QTextDocument* _document)
    {
        QVector<CorkBoard::Span> spans;
        for (QTextBlock block = _document->begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment fragment = it.fragment();
                const int style = Emphasis::of(fragment.charFormat()) & 7;
                if (!style) {
                    continue;
                }
                if (!spans.isEmpty() && spans.last().style == style
                    && spans.last().start + spans.last().length == fragment.position()) {
                    spans.last().length += fragment.length();
                } else {
                    spans.append({ fragment.position(), fragment.length(), style });
                }
            }
        }
        return spans;
    }

    // --- Conjuntos de fichas (el autor, 22-dic; ver CorkPage, «Conjuntos») ---
    /** Un texto con su énfasis, sin papel: lo que pasa de una ficha a la siguiente. */
    struct Passage {
        QString text;
        QVector<CorkBoard::Span> spans;
        int cursor = 0;
    };
    /** Cómo quedaría lo escrito después de _edit, quepa o no. */
    Passage passageAfter(const std::function<void(QTextCursor&)>& _edit) const
    {
        const auto trial = trialCopy();
        QTextCursor cursor = trialCursor(trial.get());
        _edit(cursor);
        return { trial->toPlainText(), spansOf(trial.get()), cursor.position() };
    }
    /** Cuántas letras de _passage caben en este papel vacío. */
    int fittingLength(const Passage& _passage) const
    {
        const auto trial = trialCopy();
        const auto fits = [&](int _length) {
            QTextCursor cursor(trial.get());
            cursor.select(QTextCursor::Document);
            const QTextBlockFormat block = cursor.blockFormat();
            cursor.insertText(_passage.text.left(_length), QTextCharFormat());
            cursor.select(QTextCursor::Document);
            cursor.mergeBlockFormat(block);
            putSpans(trial.get(), _passage.spans);
            return heightFits(trial->size().height());
        };
        int low = 0, high = _passage.text.size();
        if (fits(high)) {
            return high;
        }
        while (low < high) {
            const int middle = (low + high + 1) / 2;
            fits(middle) ? low = middle : high = middle - 1;
        }
        return low;
    }
    QString deck() const { return m_item.deck; }
    int deckOrder() const { return m_item.order; }
    bool continued() const { return m_item.continued; }
    void setDeck(const QString& _deck, int _order, bool _continued)
    {
        m_item.deck = _deck;
        m_item.order = _deck.isEmpty() ? 0 : _order;
        m_item.continued = !_deck.isEmpty() && _continued;
    }
    /** Cuántas son en su conjunto (para el «2 / 5» de la esquina); 0 = suelta. */
    int deckTotal() const { return m_deckTotal; }
    void setDeckNumber(int _order, int _total)
    {
        if (m_item.order != _order || m_deckTotal != _total) {
            m_item.order = _order;
            m_deckTotal = _total;
            invalidate();
        }
    }
    /** Es el reflejo ampliado de una ficha del corcho (`CardDeck`): no se mueve ni se clava, solo se escribe. */
    bool mirror() const { return m_mirror; }
    void becomeMirror()
    {
        m_mirror = true;
        setFlags({});
        setAcceptHoverEvents(false);
    }
    /**
     * Ampliadas, las letras pasan de 64 píxeles: Qt no las guarda y las traza en cada cuadro (22 ms; el autor, 22-dic: «debe
     * correr a 60 fps»). Mientras se desliza, lo escrito va en su propia imagen; quieta, no: ver `CardDeck::setMoving`.
     */
    void holdLetters(bool _on)
    {
        if (words()) {
            words()->setCacheMode(_on ? QGraphicsItem::DeviceCoordinateCache : QGraphicsItem::NoCache);
        }
    }
    /** Toma todo de _item (texto, tamaño, color, rayado); lo que no cambió no se toca. */
    void assign(const CorkBoard::Item& _item, int _total)
    {
        CorkBoard::Item now = current();
        const bool text = now.text != _item.text || now.spans != _item.spans;
        now.text = _item.text;
        now.spans = _item.spans;
        now.rect = _item.rect;
        const bool look = !(now == _item) || m_size != _item.rect.size() || m_deckTotal != _total;
        if (!text && !look) {
            return;
        }
        prepareGeometryChange();
        m_item = _item;
        m_size = _item.rect.size();
        m_deckTotal = _total;
        if (text) {
            setText(_item.text, _item.spans);
        } else {
            layoutText();
        }
        invalidate();
    }
    /** Lleva texto: los post-its, las fichas y las fotos con espacio para escribir (las hojas no). */
    bool hasText() const
    {
        return m_item.kind == CorkBoard::Kind::PostIt || m_item.kind == CorkBoard::Kind::Card || m_item.caption;
    }

    // --- Polaroid: el espacio para escribir debajo de la foto (el autor, 21-dic) ---
    bool hasCaption() const { return m_item.caption; }
    /** Lo que mide el espacio de una foto de _width de ancho (como en una polaroid: un cuarto del ancho). */
    static qreal captionBand(qreal _width) { return qBound<qreal>(30, _width * 0.22, 150); }
    qreal band() const { return m_item.caption ? captionBand(m_size.width()) : 0; }
    /** El papel sin ese espacio: el marco de la foto. */
    QRectF frameRect() const { return paper().adjusted(0, 0, 0, -band()); }
    /** Pone o quita el espacio; la foto no cambia de tamaño. Lo escrito se conserva aunque se quite. */
    void setCaption(bool _on)
    {
        if (m_item.kind != CorkBoard::Kind::Photo || m_item.caption == _on) {
            return;
        }
        if (!_on) {
            const auto now = current();
            m_item.text = now.text;
            m_item.spans = now.spans;
        }
        prepareGeometryChange();
        const qreal space = captionBand(m_size.width());
        m_size.rheight() += _on ? space : -space;
        m_item.caption = _on;
        if (_on) {
            if (m_item.text.isEmpty()) {
                // Como se escribe una polaroid: con plumón y al centro. La letra la eligió el autor (23-dic).
                m_item.font = m_item.font.isEmpty() ? QStringLiteral("Bradley Hand") : m_item.font;
                m_item.align = CorkBoard::HAlign::Center;
                m_item.valign = CorkBoard::VAlign::Middle;
            }
            makeText();
            // Lo que se escribió con la foto más grande: la letra baja hasta que quepa.
            for (qreal size = std::floor(fontSize()); !textFits() && size >= 8; --size) {
                m_item.fontSize = size;
                layoutText();
            }
        } else {
            delete m_text;
            m_text = nullptr;
            m_unformed = false;
        }
        invalidate();
        m_page->noteGeometryChanged(this);
    }

    // --- La foto de un video (el autor, 23-dic): su miniatura y, abajo, su nombre, que es el vínculo ---
    QString videoLink() const { return m_item.link; }
    /** Vacío: vuelve a ser una foto; lo escrito se queda, ya sin vínculo. */
    void setVideoLink(const QString& _url)
    {
        m_item.link = _url;
        if (m_text) {
            m_text->linkChanged();
        }
        invalidate();
    }
    /** Falta su miniatura o su nombre (se pegó sin internet, por ejemplo). */
    static bool isVideoPending(const CorkBoard::Item& _item)
    {
        return _item.kind == CorkBoard::Kind::Photo && !_item.link.isEmpty()
            && (_item.file.isEmpty() || _item.text == VideoLinks::placeholder(_item.link));
    }
    /** El nombre entero en su espacio: la letra baja hasta que quepa y, si ni así, termina en puntos. */
    void fitVideoName()
    {
        if (!words()) {
            return;
        }
        constexpr int kMost = 19, kLeast = 10;
        for (int size = kMost; size >= kLeast; --size) {
            m_item.fontSize = size;
            layoutText();
            if (textFits()) {
                return;
            }
        }
        QString name = words()->toPlainText();
        while (!textFits() && name.size() > 1) {
            name = name.left(name.size() - 1).trimmed();
            setText(name + QChar(0x2026));
        }
    }
    /** Llegó lo que faltaba: la miniatura (ya en el proyecto, de _source píxeles) y el nombre. Lo que ya cambió el autor se queda. */
    void completeVideo(const QString& _name, const QString& _file, const QSize& _source)
    {
        if (m_item.file.isEmpty() && !_file.isEmpty() && !_source.isEmpty()) {
            prepareGeometryChange();
            m_item.file = _file;
            // El lado largo no cambia; si el video es vertical, el papel se angosta sin mover su chincheta.
            const qreal longSide = m_size.width(), inner = longSide - 2 * kPhotoBorder;
            const qreal aspect = qreal(_source.width()) / _source.height();
            QSizeF size = aspect >= 1 ? QSizeF(longSide, inner / aspect + 2 * kPhotoBorder)
                                      : QSizeF(inner * aspect + 2 * kPhotoBorder, longSide);
            size.rheight() += m_item.caption ? captionBand(size.width()) : 0;
            setPos(pos() + QPointF((longSide - size.width()) / 2, 0));
            m_size = size;
            m_photoMissing = false;
            m_photoStep = 0;
            m_developing = true;
            layoutText();
            if (scene()) {
                m_page->noteGeometryChanged(this);
            }
        }
        if (!_name.isEmpty() && !editing()) {
            const QString waiting = VideoLinks::placeholder(m_item.link);
            if (words() && words()->toPlainText() == waiting) {
                setText(_name);
                fitVideoName();
            } else if (!words() && m_item.text == waiting) {
                m_item.text = _name;
            }
        }
        invalidate();
    }

    void setColor(const QColor& _color)
    {
        m_item.color = _color;
        invalidate();
    }
    QColor pinColor() const { return m_item.pin.isValid() ? m_item.pin : kPinColor; }
    void setPinColor(const QColor& _color)
    {
        m_item.pin = _color;
        invalidate();
    }
    CorkBoard::PinStyle pinStyle() const { return m_item.pinStyle; }
    void setPinStyle(CorkBoard::PinStyle _style)
    {
        m_item.pinStyle = _style;
        invalidate();
    }
    void setRuling(CorkBoard::Ruling _ruling)
    {
        m_item.ruling = _ruling;
        layoutText();
        invalidate();
    }

    QRectF paper() const { return QRectF(QPointF(0, 0), m_size); }
    /** Con lugar para la sombra y para el contorno y el halo de lo elegido (ver screenUnit). */
    QRectF boundingRect() const override
    {
        QRectF area = cacheArea().adjusted(-8, -8, 8, 8);
        if (m_cropping && !m_photoSource.isEmpty()) {
            area |= wholePhotoRect().adjusted(-4, -4, 4, 4);
        }
        return area;
    }
    QPainterPath shape() const override
    {
        QPainterPath path;
        // Sin «WindingFill», donde la chincheta y el papel se enciman quedaría un hueco.
        path.setFillRule(Qt::WindingFill);
        path.addRect(paper());
        if (m_cropping) {
            // Las agarraderas se toman también por fuera del marco.
            const qreal reach = qMax<qreal>(kPhotoBorder + 2, 11 * viewUnit());
            path.addRect(paper().adjusted(-reach, -reach, reach, reach));
        }
        if (isPin()) {
            path.clear();
            path.setFillRule(Qt::WindingFill);
        }
        if (showsPin()) {
            path.addEllipse(pinLocal(), pinGrab(m_item.pinStyle), pinGrab(m_item.pinStyle));
        }
        return path;
    }

    /** Una chincheta suelta, sin papel: se mueve arrastrándola y de ella salen hilos si se mantiene presionada. */
    bool isPin() const { return m_item.kind == CorkBoard::Kind::Pin; }
    QPointF pinLocal() const { return isPin() ? paper().center() : QPointF(m_size.width() / 2, kPinTop); }
    QPointF pinScene() const { return mapToScene(pinLocal()); }
    void setThreaded(bool _threaded)
    {
        if (m_threaded != _threaded) {
            m_threaded = _threaded;
            update();
        }
    }
    bool showsPin() const
    {
        // Las fichas y las fotos van clavadas; los post-its se pegan solos y muestran la
        // chincheta al pasar por encima (para tender un hilo) o si ya tienen uno.
        return m_item.kind != CorkBoard::Kind::PostIt || m_threaded || m_hover || m_page->pinFocus() == this;
    }

    // --- Texto ---
    bool editing() const { return m_text && m_text->textInteractionFlags() != Qt::NoTextInteraction; }
    void startEditing(const QPointF& _local = QPointF(qQNaN(), qQNaN()))
    {
        if (!words()) {
            return;
        }
        words()->setEditing(true);
        words()->setVisible(true);
        words()->setFocus(Qt::MouseFocusReason);
        auto cursor = words()->textCursor();
        if (!std::isnan(_local.x())) {
            const int position = words()->document()->documentLayout()->hitTest(
                words()->mapFromParent(_local), Qt::FuzzyHit);
            cursor.setPosition(qMax(0, position));
        } else if (m_leftAt >= 0 && m_leftAt < words()->document()->characterCount()) {
            cursor.setPosition(m_leftAt); // donde se quedó
        } else {
            cursor.movePosition(QTextCursor::End);
        }
        words()->setTextCursor(cursor);
        update();
    }
    void stopEditing()
    {
        if (m_text) {
            m_leftAt = m_text->textCursor().position();
            words()->setEditing(false);
            words()->clearFocus();
            words()->setVisible(false);
        }
        invalidate();
    }
    CorkNoteText* text() const { return words(); }
    /**
     * Lo escrito se forma la primera vez que hace falta (al pintarlo, al pasar el ratón, al escribir): formar mil textos era casi
     * todo lo que tardaba en abrir un corcho grande, y la mayoría está fuera de la vista (el autor, 23-dic).
     */
    CorkNoteText* words() const
    {
        if (m_unformed) {
            auto self = const_cast<CorkNote*>(this);
            self->m_unformed = false;
            self->m_quiet = true; // el papel no cambió: nada que volver a pintar
            self->makeText();
            self->m_quiet = false;
        }
        return m_text;
    }
    void setText(const QString& _text, const QVector<CorkBoard::Span>& _spans = {})
    {
        if (!words()) {
            return;
        }
        m_laying = true;
        m_leftAt = -1;
        words()->setPlainText(_text);
        QTextDocument* doc = words()->document();
        putSpans(doc, _spans);
        m_laying = false;
        layoutText();
        doc->clearUndoRedoStacks();
    }

    static void putSpans(QTextDocument* _document, const QVector<CorkBoard::Span>& _spans)
    {
        for (const auto& span : _spans) {
            QTextCursor cursor(_document);
            cursor.setPosition(qMin(span.start, _document->characterCount() - 1));
            cursor.setPosition(qMin(span.start + span.length, _document->characterCount() - 1), QTextCursor::KeepAnchor);
            cursor.mergeCharFormat(Emphasis::applied(QTextCharFormat(), span.style));
        }
    }

    // --- Letra y disposición (el autor, 20-dic) ---
    QString fontFamily() const { return m_item.font.isEmpty() ? QStringLiteral("Helvetica Neue") : m_item.font; }
    /** El tamaño de la letra, en unidades del corcho. */
    qreal fontSize() const
    {
        if (m_item.fontSize <= 0 && m_item.kind == CorkBoard::Kind::Photo) {
            return qBound<qreal>(11, band() * 0.38, 40); // crece con la foto
        }
        return m_item.fontSize > 0 ? m_item.fontSize : (m_item.kind == CorkBoard::Kind::Card ? kCardFont : kPostItFont);
    }
    CorkBoard::HAlign align() const { return m_item.align; }
    CorkBoard::VAlign valign() const { return m_item.valign; }
    /**
     * Cambia la letra o su tamaño. Si con eso el texto ya no cabe en el papel, no se cambia y
     * devuelve false (lo que se escribe nunca se sale del papel).
     */
    bool setTypography(const QString& _family, qreal _size)
    {
        const CorkBoard::Item before = m_item;
        m_item.font = _family == QLatin1String("Helvetica Neue") ? QString() : _family;
        m_item.fontSize = _size;
        layoutText();
        if (!textFits() && !words()->toPlainText().isEmpty()) {
            m_item = before;
            layoutText();
            return false;
        }
        return true;
    }
    void setAlignment(CorkBoard::HAlign _align)
    {
        m_item.align = _align;
        layoutText();
    }
    void setVerticalAlignment(CorkBoard::VAlign _valign)
    {
        m_item.valign = _valign;
        layoutText();
    }
    /** ⌘B, ⌘I, ⌘U sin escribir: a todo el texto de la nota. */
    /** false si en negritas ya no cabría (y entonces no cambia). */
    bool toggleEmphasis(Manuscript::Style _style)
    {
        if (!words()) {
            return true;
        }
        if (!fitsAfter([_style](QTextCursor& _cursor) {
                _cursor.select(QTextCursor::Document);
                Emphasis::toggle(_cursor, _style);
            })) {
            return false;
        }
        QTextCursor cursor(words()->document());
        cursor.select(QTextCursor::Document);
        Emphasis::toggle(cursor, _style);
        invalidate();
        return true;
    }

    /** El renglón: en las fichas cae sobre las rayas (una o varias, según la letra). */
    qreal lineHeight() const
    {
        if (m_item.kind != CorkBoard::Kind::Card) {
            return 0;
        }
        return kCardLine * qMax<qreal>(1, std::ceil(fontSize() * 1.3 / kCardLine - 0.05));
    }
    /**
     * El renglón de lo escrito debajo de una foto: entre las letras de un renglón y las del siguiente
     * queda la mitad del aire que trae la tipografía (el autor, 22-dic).
     */
    qreal captionLine() const
    {
        QFont font(fontFamily());
        font.setPixelSize(qMax(6, qRound(fontSize())));
        const QFontMetricsF metrics(font);
        const qreal letters = metrics.tightBoundingRect(QStringLiteral("dbÁpg")).height();
        return letters + std::max<qreal>(0, metrics.height() - letters) / 2;
    }
    qreal textMargin() const { return m_item.kind == CorkBoard::Kind::Card ? 14 : m_item.kind == CorkBoard::Kind::Photo ? 12 : 16; }
    static constexpr qreal kTextBottom = 10;
    qreal textBottom() const { return m_item.kind == CorkBoard::Kind::Photo ? 5 : kTextBottom; }

    /** El formato del texto: letra, ancho y renglones. Luego lo acomoda (placeText). */
    void layoutText()
    {
        if (!words()) {
            return;
        }
        m_laying = true;
        QFont font(fontFamily());
        font.setPixelSize(qMax(6, qRound(fontSize())));
        words()->setFont(font);
        words()->setTextWidth(qMax<qreal>(20, m_size.width() - 2 * textMargin()));
        const Qt::Alignment align = m_item.align == CorkBoard::HAlign::Center ? Qt::AlignHCenter
            : m_item.align == CorkBoard::HAlign::Right                       ? Qt::AlignRight
                                                                            : Qt::AlignLeft;
        const qreal line = m_item.kind == CorkBoard::Kind::Photo ? captionLine() : lineHeight();
        // Solo los párrafos que no lo tienen ya (cada cambio de formato es un paso de ⌘Z).
        for (QTextBlock block = words()->document()->begin(); block.isValid(); block = block.next()) {
            const QTextBlockFormat now = block.blockFormat();
            const bool lineOk = line > 0 ? (now.lineHeightType() == QTextBlockFormat::FixedHeight
                                            && qFuzzyCompare(now.lineHeight(), line))
                                         : now.lineHeightType() == QTextBlockFormat::SingleHeight;
            if ((now.alignment() & Qt::AlignHorizontal_Mask) == align && lineOk) {
                continue;
            }
            QTextBlockFormat format;
            format.setAlignment(align);
            if (line > 0) {
                format.setLineHeight(line, QTextBlockFormat::FixedHeight);
            } else {
                format.setLineHeight(0, QTextBlockFormat::SingleHeight);
            }
            QTextCursor cursor(block);
            cursor.mergeBlockFormat(format);
        }
        m_laying = false;
        placeText();
        invalidate();
    }

    /**
     * Dónde va el texto: sobre las rayas, nunca debajo de la chincheta y arriba, al centro o
     * abajo según la disposición.
     */
    void placeText()
    {
        if (!words()) {
            return;
        }
        const bool card = m_item.kind == CorkBoard::Kind::Card;
        QTextDocument* document = words()->document();
        const qreal docMargin = document->documentMargin();
        const qreal pitch = lineHeight();
        const bool photo = m_item.kind == CorkBoard::Kind::Photo;
        qreal y = (card ? 14 : photo ? frameRect().bottom() - 4 : kPostItTextTop) - docMargin;
        const QTextBlock first = document->firstBlock();
        const bool measured = first.layout() && first.layout()->lineCount() > 0;
        qreal baselineInDoc = 0;
        if (measured) {
            const QTextLine line = first.layout()->lineAt(0);
            baselineInDoc = document->documentLayout()->blockBoundingRect(first).top() + line.y() + line.ascent();
        }
        if (card && m_item.ruling != CorkBoard::Ruling::Blank && measured) {
            // El texto se sienta sobre las rayas: el primer renglón cae en una (en la de color, el
            // título; en la cuadrícula, en una de cada dos líneas). Los siguientes caen solos.
            const qreal target = m_item.ruling == CorkBoard::Ruling::Lines ? kCardHeader : kCardLine * 1.5;
            y = target - kBaselineLift - baselineInDoc;
        }
        if (photo && measured) {
            // Con los renglones juntos Qt sube también el primero: aquí vuelve a su lugar.
            y += docMargin + first.layout()->lineAt(0).ascent() - baselineInDoc;
        }
        // Que la chincheta nunca tape el primer renglón (el autor, 20-dic): las mayúsculas empiezan
        // debajo de ella. En las fichas rayadas se baja de raya en raya para seguir sobre una.
        const qreal step = card && m_item.ruling == CorkBoard::Ruling::Grid ? kCardLine / 2
            : card && m_item.ruling == CorkBoard::Ruling::Lines            ? kCardLine
                                                                            : 0;
        if (measured && !photo) {
            QFont font(fontFamily());
            font.setPixelSize(qMax(6, qRound(fontSize())));
            const qreal capHeight = QFontMetricsF(font).capHeight();
            const qreal clearance = pinLocal().y() + pinBottom(m_item.pinStyle) + 4;
            while (y + baselineInDoc - capHeight < clearance) {
                y = step > 0 ? y + step : clearance + capHeight - baselineInDoc;
            }
        }
        m_textTop = y;
        // Arriba, en medio o abajo: se reparte lo que sobra (en las rayadas, de renglón en renglón).
        if (m_item.valign != CorkBoard::VAlign::Top) {
            const qreal used = y + document->size().height() - docMargin;
            qreal extra = m_size.height() - textBottom() - used;
            if (m_item.valign == CorkBoard::VAlign::Middle) {
                extra /= 2;
            }
            if (step > 0 && pitch > 0) {
                extra = std::floor(extra / pitch) * pitch;
            }
            y += qMax<qreal>(0, extra);
        }
        words()->setPos(textMargin() - docMargin, y);
    }

    /** ¿El texto (de _height de alto) cabe en el papel? */
    bool heightFits(qreal _height) const
    {
        return m_textTop + _height - words()->document()->documentMargin() <= m_size.height() - textBottom() + 0.5;
    }
    bool textFits() const { return !words() || heightFits(words()->document()->size().height()); }
    /**
     * ¿Cabría el texto después de _edit (que se hace sobre una copia, con el cursor de ahora)?
     * Un cambio que no lo hace crecer siempre pasa (una nota vieja que ya no cabía se puede borrar).
     */
    bool fitsAfter(const std::function<void(QTextCursor&)>& _edit) const
    {
        const auto trial = trialCopy();
        QTextCursor cursor = trialCursor(trial.get());
        _edit(cursor);
        const qreal height = trial->size().height();
        return heightFits(height) || height <= words()->document()->size().height() + 0.01;
    }
    /** Una copia de lo escrito, con su letra y su ancho, para probar cambios. */
    std::unique_ptr<QTextDocument> trialCopy() const
    {
        const QTextDocument* doc = words()->document();
        std::unique_ptr<QTextDocument> trial(doc->clone());
        trial->setDefaultFont(doc->defaultFont());
        trial->setDocumentMargin(doc->documentMargin());
        trial->setTextWidth(doc->textWidth());
        return trial;
    }
    /** El cursor de ahora, en esa copia. */
    QTextCursor trialCursor(QTextDocument* _trial) const
    {
        const QTextCursor now = words()->textCursor();
        QTextCursor cursor(_trial);
        cursor.setPosition(qMin(now.anchor(), _trial->characterCount() - 1));
        cursor.setPosition(qMin(now.position(), _trial->characterCount() - 1), QTextCursor::KeepAnchor);
        return cursor;
    }
    /** Lo más que cabe de _text, para pegarlo (lo que no cabe se queda fuera). */
    QString fittingPrefix(const QString& _text) const
    {
        const auto fits = [this, &_text](int _length) {
            return fitsAfter([&](QTextCursor& _cursor) { _cursor.insertText(_text.left(_length)); });
        };
        if (fits(_text.size())) {
            return _text;
        }
        int low = 0, high = _text.size();
        while (low < high) {
            const int middle = (low + high + 1) / 2;
            if (fits(middle)) {
                low = middle;
            } else {
                high = middle - 1;
            }
        }
        return _text.left(low);
    }
    /** El alto más chico del papel para que su texto quepa con este ancho. */
    qreal minimumTextHeight() const
    {
        if (!words() || words()->toPlainText().isEmpty()) {
            return 0;
        }
        return m_textTop + words()->document()->size().height() - words()->document()->documentMargin() + textBottom();
    }

    // --- Foto ---
    QRectF photoRect() const { return frameRect().adjusted(kPhotoBorder, kPhotoBorder, -kPhotoBorder, -kPhotoBorder); }
    void setPhoto(const QImage& _image, const QSize& _sourceSize, int _step = 0)
    {
        m_photoStep = _step;
        m_photo = _image;
        m_photoSource = _sourceSize;
        m_photoMissing = _image.isNull();
        if (!_image.isNull() && std::exchange(m_developing, false)) {
            m_fadeNext = true; // la miniatura recién bajada aparece poco a poco, como se revela una foto
        }
        invalidate();
    }
    /** La de un video cuya miniatura no se ha podido bajar. */
    bool noPhotoYet() const { return m_item.file.isEmpty(); }
    int photoWidth() const { return m_photo.isNull() ? 0 : m_photo.width(); }
    QSize photoSource() const { return m_photoSource; }

    // --- Recorte de la foto (el autor, 20-dic) ---
    /** El recorte más grande con la forma del marco (zoom 1): la foto llena el marco. */
    QSizeF fillCrop() const
    {
        if (m_photoSource.isEmpty()) {
            return { 1, 1 };
        }
        const QRectF inner = photoRect();
        const qreal frame = inner.width() / qMax<qreal>(1, inner.height());
        const qreal image = qreal(m_photoSource.width()) / m_photoSource.height();
        return image > frame ? QSizeF(frame / image, 1) : QSizeF(1, image / frame);
    }
    /** Qué parte de la foto se ve (0 a 1): la elegida o, sin recorte, la del centro. */
    QRectF effectiveCrop() const
    {
        if (!m_item.crop.isEmpty()) {
            return m_item.crop;
        }
        const QSizeF fill = fillCrop();
        return QRectF(QPointF((1 - fill.width()) / 2, (1 - fill.height()) / 2), fill);
    }
    static QRectF clampCrop(QRectF _crop)
    {
        _crop.setWidth(qMin<qreal>(1, _crop.width()));
        _crop.setHeight(qMin<qreal>(1, _crop.height()));
        _crop.moveLeft(qBound<qreal>(0, _crop.left(), 1 - _crop.width()));
        _crop.moveTop(qBound<qreal>(0, _crop.top(), 1 - _crop.height()));
        return _crop;
    }
    /** Unidades del corcho por píxel de la foto original. */
    qreal photoScale() const
    {
        if (m_photoSource.isEmpty()) {
            return 1;
        }
        return photoRect().width() / (effectiveCrop().width() * m_photoSource.width());
    }
    /** Dónde caería la foto entera (para verla tenue alrededor del marco mientras se recorta). */
    QRectF wholePhotoRect() const
    {
        const QRectF inner = photoRect();
        const QRectF crop = effectiveCrop();
        const qreal k = photoScale();
        return QRectF(inner.left() - crop.left() * k * m_photoSource.width(),
                      inner.top() - crop.top() * k * m_photoSource.height(), k * m_photoSource.width(),
                      k * m_photoSource.height());
    }
    bool cropping() const { return m_cropping; }
    void setCropping(bool _on)
    {
        if (m_cropping == _on || m_item.kind != CorkBoard::Kind::Photo) {
            return;
        }
        prepareGeometryChange();
        m_cropping = _on;
        if (_on && m_item.crop.isEmpty()) {
            m_item.crop = effectiveCrop();
        }
        invalidate();
    }
    /** Cuánto se acerca la foto dentro del marco (1 = la llena). */
    qreal cropZoom() const { return fillCrop().width() / qMax(0.0001, effectiveCrop().width()); }
    void setCropZoom(qreal _zoom)
    {
        const QSizeF fill = fillCrop();
        const qreal zoom = qBound<qreal>(1, _zoom, 8);
        const QPointF center = effectiveCrop().center();
        QRectF crop(QPointF(), fill / zoom);
        crop.moveCenter(center);
        prepareGeometryChange();
        m_item.crop = clampCrop(crop);
        invalidate();
    }
    void resetCrop()
    {
        prepareGeometryChange();
        m_item.crop = m_cropping ? QRectF(QPointF((1 - fillCrop().width()) / 2, (1 - fillCrop().height()) / 2), fillCrop())
                                 : QRectF();
        invalidate();
    }
    /** La proporción del marco (sin el borde) que corresponde al recorte. */
    qreal cropAspect() const
    {
        if (m_photoSource.isEmpty()) {
            return 4.0 / 3.0;
        }
        const QRectF crop = effectiveCrop();
        return (crop.width() * m_photoSource.width()) / qMax(0.0001, crop.height() * m_photoSource.height());
    }

    /**
     * Pasa de post-it a ficha (o al revés) con el tamaño y el color de lo nuevo; el texto se
     * queda. Si no cabe en el papel nuevo, no cambia y devuelve false.
     */
    bool setKind(CorkBoard::Kind _kind, const QColor& _color, CorkBoard::Ruling _ruling)
    {
        const CorkBoard::Item before = m_item;
        const QSizeF beforeSize = m_size;
        prepareGeometryChange();
        m_item.kind = _kind;
        if (_kind != CorkBoard::Kind::Card) {
            setDeck({}, 0, false);
            m_deckTotal = 0;
        }
        m_item.color = _color;
        m_item.ruling = _ruling;
        m_size = CorkBoard::defaultSize(_kind);
        layoutText();
        if (!textFits()) {
            prepareGeometryChange();
            m_item = before;
            m_size = beforeSize;
            layoutText();
            return false; // (el número del conjunto lo repone CorkPage al terminar el paso)
        }
        m_page->noteGeometryChanged(this);
        invalidate();
        return true;
    }

    // --- Tamaño ---
    QSizeF size() const { return m_size; }
    /**
     * Cambia el tamaño (los de verdad, desde la barra o el menú). Si el texto ya no cabe, no
     * cambia y devuelve false.
     */
    bool setSize(const QSizeF& _size)
    {
        const QSizeF before = m_size;
        prepareGeometryChange();
        m_size = _size;
        layoutText();
        if (!textFits()) {
            prepareGeometryChange();
            m_size = before;
            layoutText();
            return false;
        }
        m_page->noteGeometryChanged(this);
        invalidate();
        return true;
    }
    /** El tamaño para un tamaño de verdad (en pulgadas): las fotos, por su lado largo. */
    QSizeF sizeFor(const QSizeF& _inches) const
    {
        if (m_item.kind == CorkBoard::Kind::Photo) {
            const qreal longSide = CorkBoard::inches(_inches.width());
            const qreal aspect = cropAspect();
            const qreal inner = longSide - 2 * kPhotoBorder;
            QSizeF size = aspect >= 1 ? QSizeF(longSide, inner / aspect + 2 * kPhotoBorder)
                                      : QSizeF(inner * aspect + 2 * kPhotoBorder, longSide);
            size.rheight() += m_item.caption ? captionBand(size.width()) : 0;
            return size;
        }
        if (m_item.kind == CorkBoard::Kind::Page) {
            // La medida de la hoja, a la misma escala que la carta de la lista (un PDF trae la suya).
            const QSizeF real = m_page->documents()->pageSize(m_item.file, m_item.page) / 72.0;
            const qreal part = _inches.width() / 8.5;
            return { CorkBoard::inches(real.width() * part), CorkBoard::inches(real.height() * part) };
        }
        return { CorkBoard::inches(_inches.width()), CorkBoard::inches(_inches.height()) };
    }

    // --- Hoja de un documento ---
    bool isPdf() const { return m_item.kind == CorkBoard::Kind::Page && ProjectFolder::isPdf(m_item.file); }
    /** Alto entre ancho de la hoja. */
    qreal sheetRatio() const
    {
        const QSizeF size = m_page->documents()->pageSize(m_item.file, m_item.page);
        return size.width() > 0 ? size.height() / size.width() : 11.0 / 8.5;
    }
    /** ¿Se le puede pasar el marcatextos? Un PDF, siempre; los demás, si se eligió en Ajustes. */
    bool takesMarker() const
    {
        return m_item.kind == CorkBoard::Kind::Page
            && (ProjectFolder::isPdf(m_item.file) || Preferences::flag(Preferences::Flag::Marker));
    }
    /** Un punto del papel, en puntos de la hoja. */
    QPointF onSheet(const QPointF& _local) const
    {
        const QRectF r = paper();
        const QSizeF size = m_page->documents()->pageSize(m_item.file, m_item.page);
        return { (_local.x() - r.left()) / r.width() * size.width(), (_local.y() - r.top()) / r.height() * size.height() };
    }
    int documentPage() const { return m_item.page; }
    void setDocumentPage(int _page)
    {
        m_item.page = qMax(0, _page);
        if (const qreal high = m_size.width() * sheetRatio(); isPdf() && std::abs(high - m_size.height()) > 0.5) {
            prepareGeometryChange(); // en un PDF, cada página trae su medida
            m_size.setHeight(high);
            m_page->noteGeometryChanged(this);
        }
        // La imagen que hay es de otra página: se pide la nueva ya (antes se quedaba la vieja,
        // porque ya tenía el tamaño justo, hasta que algo más la rehacía; el autor, 21-dic).
        m_documentStale = true;
        invalidate();
        m_page->requestDocumentPage(this, qMax(64, m_document.width()));
    }
    /** La página que muestra la imagen que hay ahora (-1 si ninguna). */
    int shownDocumentPage() const { return m_document.isNull() ? -1 : m_documentImagePage; }
    void setDocumentImage(const QImage& _image, int _page = -1)
    {
        m_documentImagePage = _page < 0 ? m_item.page : _page;
        m_document = _image;
        m_documentMissing = _image.isNull();
        m_documentStale = false;
        if (m_item.kind == CorkBoard::Kind::Credential) {
            m_fadeNext = true; // al llegar su imagen (`take`): empezar aquí cortaba el fundido que ya iba
        }
        invalidate();
    }
    QPainterPath cardShape() const
    {
        QPainterPath card;
        if (m_item.kind != CorkBoard::Kind::Credential) {
            card.addRect(paper());
            return card;
        }
        const qreal round = paper().width() * Credential::kCorner;
        card.addRoundedRect(paper(), round, round);
        return card;
    }
    /** De qué ancho se pidió la credencial la última vez. */
    int credentialStep() const { return m_credentialStep; }
    void setCredentialStep(int _step) { m_credentialStep = _step; }
    /**
     * Pone la página nueva y rehace ya la imagen del papel, sin esperar turno: así las copias de una hoja cambian
     * todas en el mismo cuadro (el autor, 22-dic). false si se ve igual que antes (y entonces no se repinta).
     */
    bool showDocumentImage(const QImage& _image, int _page)
    {
        if (!_image.isNull() && _page == m_documentImagePage && _image == m_document) {
            m_documentStale = false;
            return false;
        }
        setDocumentImage(_image, _page);
        if (!m_cache.isNull()) {
            renderCache(m_cacheScale);
        }
        return true;
    }
    const QImage& documentImage() const { return m_document; }
    /** Una copia nace con lo que ya se ve en su original: ni en blanco ni leyendo otra vez la foto. */
    void takeImages(const CorkNote& _other)
    {
        m_document = _other.m_document;
        m_documentImagePage = _other.m_documentImagePage;
        m_documentStale = _other.m_documentStale;
        m_documentMissing = _other.m_documentMissing;
        m_photo = _other.m_photo;
        m_photoSource = _other.m_photoSource;
        m_photoStep = _other.m_photoStep;
        m_photoMissing = _other.m_photoMissing;
        invalidate();
    }
    /** El documento cambió: se vuelve a pintar (mientras, se ve la página de antes). */
    void markDocumentStale()
    {
        m_documentStale = true;
        m_documentMissing = false;
        invalidate();
    }
    /** Las medidas en que se pintan hojas y credenciales (`CorkPage::renderDocumentPages`), y la que toca para verse de _wanted. */
    static constexpr int kPageLeast = 256;
    static constexpr int kPageMost = 2560;
    static int pageStep(int _wanted)
    {
        int step = kPageLeast;
        while (step < _wanted && step < kPageMost) {
            step = std::min(step * 2, kPageMost);
        }
        return step;
    }
    /** No se pudo leer: se ve el papel solo. */
    bool documentMissing() const { return m_documentMissing; }
    /**
     * ¿La imagen que hay ya no sirve para verse de _wanted píxeles? Nunca por ser la más chica o la más
     * grande que hay: se pedía otra vez la misma y el corcho se repintaba sin parar (22-dic).
     */
    bool pageNeedsOther(int _wanted) const
    {
        const int now = m_document.width();
        return (now < _wanted * 0.85 && now < kPageMost) || (now > _wanted * 2.5 && now > kPageLeast);
    }
    bool documentStale() const { return m_documentStale; }
    /** Lo que se ve es provisional (un PDF que viene en camino): `pdfArrived` trae la buena. */
    void awaitDocument() { m_documentStale = true; }
    int documentImageWidth() const { return m_document.isNull() ? 0 : m_document.width(); }
    /** El escalón de tamaño que ya se cargó (o se intentó) para la foto. */
    int photoStep() const { return m_photoStep; }
    bool photoMissing() const { return m_photoMissing; }

    /**
     * Lo que se ve, listo para pintarse en cualquier hilo (`NoteLook`). El texto va ya pintado: componerlo se queda aquí.
     * El que se está escribiendo no va: ese está vivo, encima.
     */
    NoteLook lookAt(qreal _scale)
    {
        NoteLook look;
        look.item = m_item;
        look.size = m_size;
        look.lifted = isLifted();
        look.pinned = showsPin();
        look.pinAt = pinLocal();
        look.pinColor = pinColor();
        look.deckTotal = m_deckTotal;
        if (m_item.kind == CorkBoard::Kind::Photo) {
            look.photo = m_photo;
            look.photoMissing = m_photoMissing;
            look.photoArea = photoRect();
            look.photoCrop = m_photo.isNull() ? QRectF() : effectiveCrop();
        }
        look.document = m_document;
        look.documentMissing = m_documentMissing;
        if (words() && !editing() && !words()->document()->isEmpty()) {
            look.family = fontFamily();
            const auto layer = [&](const std::function<void(QPainter*)>& _draw) {
                QImage image(NoteLook::pixelsOf(m_size, _scale), QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QPainter painter(&image);
                painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
                painter.scale(_scale, _scale);
                painter.translate(-NoteLook::areaOf(m_size).topLeft());
                painter.setClipRect(paper());
                painter.translate(words()->pos());
                _draw(&painter);
                return image;
            };
            look.ink = layer([this](QPainter* _painter) {
                QAbstractTextDocumentLayout::PaintContext context;
                context.palette.setColor(QPalette::Text, kInk);
                words()->document()->documentLayout()->draw(_painter, context);
            });
            if (!words()->issues().isEmpty()) {
                look.waves = layer([this](QPainter* _painter) { words()->paintIssues(_painter); });
            }
        }
        return look;
    }
    /**
     * Pide lo que falta para verse nítido a esa escala: la foto o la página, al tamaño en que se ve (más grande al
     * acercarse). Se hacen en otro hilo; al llegar, el papel se vuelve a dibujar.
     */
    void askFor(qreal _scale)
    {
        switch (m_item.kind) {
        case CorkBoard::Kind::Photo: {
            // Recortada, se ve más de cerca: se pide más grande.
            const int wanted = int(std::ceil(photoRect().width() / qMax(0.05, effectiveCrop().width()) * _scale));
            if (!noPhotoYet() && !m_photoMissing && (m_photo.isNull() || m_photo.width() < wanted * 0.85 || m_photo.width() > wanted * 2.5)) {
                m_page->requestPhoto(this, wanted);
            }
            break;
        }
        case CorkBoard::Kind::Credential:
            if (m_document.isNull() && !m_documentMissing && !m_sketchTried) {
                // Primero, borrosa: la de la última vez en esta ficha, aunque este papel sea nuevo (el autor, 22-dic).
                m_sketchTried = true;
                bool current = false;
                m_document = m_page->credentialSketch(m_item, &current);
                m_documentStale = !current;
            }
            Q_FALLTHROUGH();
        case CorkBoard::Kind::Page: {
            const int wanted = int(std::ceil(paper().width() * _scale));
            if (!m_documentMissing && (m_documentStale || m_document.isNull() || pageNeedsOther(wanted))) {
                m_page->requestDocumentPage(this, wanted);
            }
            break;
        }
        default:
            break;
        }
    }
    /** ¿Ya está lo suyo? Mientras no, su boceto se ve mejor que el papel en blanco. */
    bool isComplete() const
    {
        switch (m_item.kind) {
        case CorkBoard::Kind::Photo:
            return noPhotoYet() || m_photoMissing || !m_photo.isNull();
        case CorkBoard::Kind::Credential:
            return m_documentMissing || (!m_document.isNull() && !m_documentStale);
        case CorkBoard::Kind::Page:
            return m_documentMissing || !m_document.isNull();
        default:
            return true;
        }
    }

    /** Lo que mide la imagen del papel: el papel con su sombra (la levantada es la mayor). */
    QRectF cacheArea() const { return paper().adjusted(-10, -6, 16, 22); }

    /**
     * Levantado: con su sombra separada. Con muchos elegidos no (basta la línea azul): rehacer cientos de imágenes de
     * golpe solo por la sombra detenía el corcho al soltar el área.
     */
    bool isLifted() const { return !m_mirror && (m_dragging || (isSelected() && !m_page->manyChosen())); }

    /** La clave de lo que se ve: si cambia, la imagen ya no sirve. */
    quint64 contentKey() const
    {
        quint64 key = m_version * 64;
        key += isLifted() ? 1 : 0;
        key += showsPin() ? 2 : 0;
        key += editing() ? 4 : 0;
        key += m_cropping ? 8 : 0;
        return key ^ (quint64(qRound(m_size.width() * 4)) << 40) ^ (quint64(qRound(m_size.height() * 4)) << 52);
    }
    /** Algo cambió en lo que se ve (color, texto, rayado, foto…): se vuelve a pintar. */
    void invalidate()
    {
        if (m_quiet) {
            return;
        }
        ++m_version;
        update();
        if (scene() && !m_mirror) {
            m_page->mapChanged(sceneBoundingRect());
        }
    }

    /** Muy chico, se pinta más grande y se promedia: cuántas veces a la mitad. */
    int halvesFor(qreal _scale) const
    {
        // Su orilla cae a medio píxel y, redondeada a píxeles enteros, tapaba o destapaba la mitad de la sombra (el autor,
        // 22-dic). Las fotos no: son las que llegan de a cientos, y su orilla no lo necesita.
        const qreal pixels = m_size.width() * _scale;
        return m_item.kind == CorkBoard::Kind::Photo ? 0 : pixels < kSmallPixels / 2 ? 2 : pixels < kSmallPixels ? 1 : 0;
    }
    static QImage finished(const NoteLook& _look, qreal _scale, int _halves)
    {
        QImage image = _look.drawn(_scale * (1 << _halves));
        for (int i = 0; i < _halves; ++i) {
            image = halved(image);
        }
        return image;
    }
    /** Pinta su imagen aquí mismo: solo lo que no puede esperar (lo que se edita, los mosaicos del mapa). */
    void renderCache(qreal _scale)
    {
        const Birth one = birth(_scale);
        born(finished(one.look, one.scale, one.halves), one.scale);
    }
    /** Lo que hace falta para pintar su imagen en cualquier hilo; al tenerla, `born`. */
    struct Birth {
        CorkNote* note = nullptr;
        NoteLook look;
        qreal scale = 1;
        int halves = 0;
    };
    Birth birth(qreal _scale)
    {
        askFor(_scale);
        const int halves = halvesFor(_scale);
        m_flight = 0; // la que viniera en camino ya es vieja
        return { this, lookAt(_scale * (1 << halves)), _scale, halves };
    }
    void born(const QImage& _image, qreal _scale) { take(_image, _scale, contentKey()); }
    /** La pinta otro hilo; mientras llega se ve la que haya (`rendered`). */
    void renderAway(qreal _scale)
    {
        if (m_cache.isNull() && !(editing() || m_cropping)) {
            // Preparándose escondido no pasa por `paint`: sin esto se pintaba el papel en blanco y su boceto ya no se buscaba
            // (el autor, 23-dic: los PDF y las hojas bajaban vacíos aunque ya se hubieran visto).
            findSketch();
        }
        if (m_sketched && !isComplete()) {
            // El boceto sigue; al llegar la foto o la página, `invalidate` trae hasta aquí otra vez. Mientras, se pide una
            // vez y no en cada cuadro (el reloj que las pide volvería a empezar).
            if (m_askedVersion != m_version || !m_asked.isValid() || m_asked.elapsed() > 300) {
                m_askedVersion = m_version;
                m_asked.start();
                askFor(_scale);
            }
            return;
        }
        askFor(_scale);
        const int halves = halvesFor(_scale);
        m_flight = m_page->renderElsewhere(this, lookAt(_scale * (1 << halves)), _scale, halves, contentKey());
    }
    /** Llegó la imagen que pintó otro hilo (nula si al tocarle el turno ya no se veía). */
    void rendered(quint64 _flight, const QImage& _image, qreal _scale, quint64 _key)
    {
        if (_flight != m_flight) {
            return;
        }
        m_flight = 0;
        // Una vieja solo entra si lo que se ve tampoco está al día.
        if (!_image.isNull() && (_key == contentKey() || m_cacheKey != contentKey())) {
            take(_image, _scale, _key);
        }
        update();
        if (m_page->mapShowing()) {
            m_page->mapChanged(sceneBoundingRect());
        }
        if (std::exchange(m_again, false)) {
            m_page->scheduleRender(this);
        }
    }
    void take(const QImage& _image, qreal _scale, quint64 _key)
    {
        if (std::exchange(m_fadeNext, false) || m_sketched) {
            fadeFromNow();
        }
        m_sketched = false;
        m_cache = QPixmap::fromImage(_image);
        m_cacheScale = _scale;
        m_cacheKey = _key;
        keepSketch();
    }
    // --- El boceto: cualquier papel, sea lo que sea, nace con lo último que se vio de él (`Sketches`).
    QString sketchKey() const { return m_page->sketchKey(m_item.id); }
    /** Lo que decide cómo se ve, menos dónde está: si cambió, el boceto ya no es de esto. */
    QString sketchStamp() const
    {
        CorkBoard one;
        one.items.append(current());
        one.items.first().rect.moveTo(0, 0);
        // «g2»: el grano del papel cambió de medida (23-dic). Quien cambie cómo se ve un papel lo sube.
        return QStringLiteral("g2 ") + QString::number(qHash(one.toJson()), 16) + QLatin1Char(' ') + QString::number(m_deckTotal)
            + (showsPin() ? QStringLiteral(" p") : QString());
    }
    /** Se pone su boceto, si lo hay. Una vez: lo que siga es nítido. */
    void findSketch()
    {
        if (m_sketchLooked || m_mirror) {
            return;
        }
        m_sketchLooked = true;
        QString stamp;
        const QImage look = Sketches::find(sketchKey(), &stamp);
        if (look.isNull() || stamp != sketchStamp()) {
            return;
        }
        m_cache = QPixmap::fromImage(look);
        m_cacheScale = look.width() / cacheArea().width();
        m_cacheKey = 0; // no es de nada de ahora: se pide la nítida
        m_sketched = true;
    }
    void keepSketch()
    {
        // Quieta la vista y tal como queda: ni levantado, ni a medio escribir, ni esperando su página.
        if (m_mirror || m_keptVersion == m_version || !m_page->viewSettledNow() || isLifted() || editing() || m_cropping || m_hover
            || !isComplete() || m_documentStale || m_cacheKey != contentKey()) {
            return;
        }
        m_keptVersion = m_version;
        Sketches::keep(sketchKey(), sketchStamp(), m_cache.toImage());
    }
    bool sketched() const { return m_sketched; }
    /** Para las pruebas: en qué va su imagen. */
    QString state() const
    {
        return QStringLiteral("versión %1, imagen a %2 (pedida a %3), vigente %4, boceto %5, en camino %6, completa %7, vieja %8, hoja %9 de %10, vista en %11 de %12")
            .arg(m_version).arg(m_cacheScale).arg(m_wantedScale).arg(m_cacheKey == contentKey()).arg(m_sketched).arg(m_flight)
            .arg(isComplete()).arg(m_documentStale).arg(m_document.width()).arg(m_credentialStep).arg(m_lastFrame).arg(m_page->frame());
    }
    /** Lo que se ve en este momento se queda debajo y lo que llegue se funde encima (ver `paint`). */
    void fadeFromNow()
    {
        if (m_cache.isNull() || m_mirror || !m_page->mayFade()) {
            return;
        }
        if (!m_fadeFrom.isNull() && m_fade.isValid() && m_fade.elapsed() < kFadeMs && m_fadeFrom.size() == m_cache.size()) {
            // La de antes iba a medio fundir: tal como iba.
            QPainter painter(&m_fadeFrom);
            painter.scale(m_fadeFromScale, m_fadeFromScale);
            painter.translate(-cacheArea().topLeft());
            painter.setClipPath(cardShape());
            painter.setOpacity(m_fade.elapsed() / qreal(kFadeMs));
            painter.resetTransform();
            painter.drawPixmap(0, 0, m_cache);
        } else {
            m_fadeFrom = m_cache;
            m_fadeFromScale = m_cacheScale;
        }
        m_fade.invalidate();
    }
    /** La misma imagen a la mitad: cada píxel, el promedio de cuatro. */
    static QImage halved(const QImage& _image)
    {
        // Con medidas nones, un renglón vacío más: así cada píxel nuevo abarca exactamente dos.
        const QSize even((_image.width() + 1) / 2 * 2, (_image.height() + 1) / 2 * 2);
        const QImage whole = _image.size() == even ? _image : _image.copy(QRect(QPoint(), even));
        return whole.scaled(even / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    void halveCache()
    {
        m_cache = QPixmap::fromImage(halved(m_cache.toImage()));
        m_cacheScale /= 2;
    }
    /** Deja lista su imagen a esa escala, poco a poco, aunque todavía no se vea. */
    void prepare(qreal _scale)
    {
        if (m_cacheKey != contentKey() || !qFuzzyCompare(m_cacheScale, _scale)) {
            m_wantedScale = _scale;
            m_page->scheduleRender(this);
        }
    }
    /** El escalón que pidió el último cuadro, si todavía hace falta (lo llama CorkPage poco a poco). */
    bool renderWanted()
    {
        if (m_wantedScale <= 0 || (m_cacheKey == contentKey() && qFuzzyCompare(m_cacheScale, m_wantedScale))) {
            return false;
        }
        if (m_flight) {
            m_again = true; // una a la vez: al llegar la que viene, se pide esta
            return false;
        }
        renderAway(m_wantedScale);
        return true;
    }
    /** Suelta la imagen (memoria) si hace rato que no se ve. */
    qint64 cacheBytes() const
    {
        return qint64(m_cache.width()) * m_cache.height() * 4 + m_photo.sizeInBytes() + m_document.sizeInBytes();
    }
    /** Lejos de la vista: suelta también la foto o la página. Vuelven de la caché del disco. */
    void forgetSource()
    {
        m_photo = {};
        m_photoStep = 0;
        m_document = {};
        m_documentStale = true;
        m_sketchTried = false;
        invalidate();
    }
    static constexpr qreal kFarPixels = 28;
    static constexpr qreal kSmallPixels = 130;
    NoteFrame farFrame(qreal _deviceScale)
    {
        NoteFrame one;
        one.kind = NoteFrame::Kind::Far;
        one.paper = paper();
        if (isPin()) {
            one.pin = true;
            one.pinAt = pinLocal();
            one.pinStyle = m_item.pinStyle;
            one.color = pinColor();
            return one;
        }
        one.down = m_item.kind == CorkBoard::Kind::PostIt ? 12.0 : 9.6;
        switch (m_item.kind) {
        case CorkBoard::Kind::PostIt:
            one.color = m_item.color.isValid() ? m_item.color : CorkBoard::postItColors().first().first;
            break;
        case CorkBoard::Kind::Card:
            one.color = m_item.color.isValid() ? m_item.color : CorkBoard::cardColors().first().first;
            break;
        case CorkBoard::Kind::Page:
            one.color = CorkDocuments::paper(m_item.file);
            break;
        case CorkBoard::Kind::Credential:
            one.color = Credential::paper(m_item.layout);
            break;
        default:
            one.color = QColor("#F6F4EE");
            break;
        }
        if (m_item.kind == CorkBoard::Kind::Photo) {
            one.inner = photoRect();
            const int wanted = qMax(16, int(std::ceil(one.inner.width() * _deviceScale)));
            if (!noPhotoYet() && !m_photoMissing && m_photo.isNull()) {
                m_page->requestPhoto(this, wanted);
            }
            if (!m_photo.isNull()) {
                const QRectF crop = effectiveCrop();
                const QSizeF image = m_photo.size();
                one.photo = m_photo;
                one.source = QRectF(crop.left() * image.width(), crop.top() * image.height(), crop.width() * image.width(),
                                    crop.height() * image.height());
            }
        }
        return one;
    }
    /** Una foto que no se ve se queda en miniatura (al volver a verse, se pide la nítida). */
    void shrinkPhoto(int _width)
    {
        if (m_photo.width() <= _width) {
            return;
        }
        m_photo = m_photo.scaledToWidth(_width, Qt::FastTransformation);
        m_photoStep = 0;
        invalidate();
    }
    int lastFrame() const { return m_lastFrame; }
    /** ¿Lo que se ve ya es lo definitivo a esa escala? (Las pruebas miden cuánto tarda en serlo.) */
    bool isSharp(qreal _deviceScale) const
    {
        if (m_size.width() * _deviceScale < kFarPixels * 1.2) {
            return true;
        }
        if (m_cache.isNull() || m_cacheKey != contentKey() || m_cacheScale < _deviceScale * 0.98) {
            return false;
        }
        const int wanted = int(paper().width() * _deviceScale);
        switch (m_item.kind) {
        case CorkBoard::Kind::Photo:
            return noPhotoYet() || m_photoMissing || m_photo.width() >= std::min<qreal>(m_photoSource.width(), photoRect().width() / effectiveCrop().width() * _deviceScale) * 0.85;
        case CorkBoard::Kind::Page:
        case CorkBoard::Kind::Credential:
            return m_documentMissing || (!m_documentStale && !m_document.isNull() && (m_document.width() >= wanted * 0.85 || m_document.width() >= kPageMost));
        default:
            return true;
        }
    }
    /** ¿Se ve algo de lo suyo (aunque sea borroso), y no solo el papel en blanco? */
    bool showsSomething() const
    {
        return m_item.kind == CorkBoard::Kind::Photo ? noPhotoYet() || m_photoMissing || !m_photo.isNull()
            : m_item.kind == CorkBoard::Kind::Page || m_item.kind == CorkBoard::Kind::Credential ? m_documentMissing || !m_document.isNull()
                                                                                                  : true;
    }
    /**
     * Suelta su imagen, pero deja una chiquita: al volver a verse sale borrosa un momento, nunca en blanco, y no hay que
     * pintarla en el hilo de la interfaz (mil papeles así ocupan unos 15 MB).
     */
    void shrinkCache()
    {
        constexpr int kLeft = 64;
        if (m_cache.width() <= kLeft * 2 || m_sketched) {
            return;
        }
        const QSize half = m_cache.size().scaled(kLeft, kLeft * 4, Qt::KeepAspectRatio);
        const qreal ratio = qreal(half.width()) / m_cache.width();
        m_cache = QPixmap::fromImage(m_cache.toImage().scaled(half * 2, Qt::IgnoreAspectRatio, Qt::FastTransformation)
                                         .scaled(half, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        m_cacheScale *= ratio;
        m_fadeFrom = QPixmap();
        m_flight = 0;
    }
    void dropCache()
    {
        m_cache = QPixmap();
        m_fadeFrom = QPixmap();
        m_flight = 0;
        m_sketched = false;
        m_sketchLooked = false; // al volver a verse, borrosa primero
        m_cacheScale = 0;
        m_cacheKey = 0;
    }

    /**
     * Lo elegido, sutil: una línea fina pegada al papel (1 píxel de pantalla a cualquier zoom). Recta y sin suavizar: a un
     * píxel se ve igual, y trazar 200 rectángulos redondeados con suavizado era la mitad de lo que costaba arrastrarlos.
     */
    void paintChosen(QPainter* _painter, qreal _lod) const
    {
        if (!isPin()) { // el de una chincheta es un aro (ver `paint`)
            paintOutline(_painter, paper(), _lod);
        }
    }

    /**
     * Qué se pinta de este papel a _deviceScale (píxeles por unidad), y de paso pide lo que le falte: su imagen a esa medida,
     * su foto o su página.
     */
    NoteFrame frame(qreal deviceScale)
    {
        if (m_page->coveredByMap() && !isSelected() && !editing() && !m_cropping) {
            // Lo pinta el mapa. Cuenta como visto: su imagen se guarda para rehacer el mosaico
            // (si se soltaba, cada mosaico nuevo rehacía las imágenes de todos sus papeles).
            m_lastFrame = m_page->frame();
            m_seen->store(m_lastFrame, std::memory_order_relaxed);
            return {};
        }
        m_lastFrame = m_page->frame();
        m_seen->store(m_lastFrame, std::memory_order_relaxed);
        // Muy lejos (el papel mide menos de ~28 píxeles en pantalla): un rectángulo de su color
        // con una sombra plana, y la foto en miniatura. Ni textura ni texto, que a ese tamaño no se
        // ven, ni imagen propia: con miles de papeles a la vista era lo que trababa el zoom.
        // Con margen, como el mapa: se pasa a lo lejano por debajo de 28 píxeles y se vuelve por
        // encima de 34, para que no salte de una forma a otra en el límite.
        m_far = m_size.width() * deviceScale < (m_far ? kFarPixels * 1.2 : kFarPixels);
        const bool alone = isSelected() && !m_page->manyChosen();
        if (m_far && !alone && !editing() && !m_cropping) {
            return farFrame(deviceScale);
        }
        // De lejos y en movimiento, la imagen es igual o más chica que la pantalla, nunca más grande: la sombra mide ahí
        // uno o dos píxeles y reducirla se los salta (parpadeaba; el autor, 22-dic); estirada solo se suaviza.
        const bool small = !m_page->viewSettledNow() && !m_page->renderingMap() && m_size.width() * deviceScale < kSmallPixels;
        const qreal wanted = m_page->renderScale(deviceScale) * (small ? M_SQRT1_2 : 1.0);
        const qreal least = small ? 0.7 : 0.98;
        if (m_page->renderingMap() && !m_cache.isNull()) {
            // En un mosaico: la imagen que haya, a la escala que sea. Solo si cambió lo que se ve,
            // o si es mucho más chica que el mosaico (se vería borrosa), se pide otra y al llegar
            // rehace el mosaico (renderWanted). Más grande sirve: el mosaico la reduce.
            if (m_cacheKey != contentKey() || m_cacheScale < wanted * 0.6) {
                m_wantedScale = wanted;
                m_page->scheduleRender(this);
            }
        } else if (m_cache.isNull() || m_cacheKey != contentKey()) {
            // Cambió lo que se ve, o es la primera vez. Lo que se tiene en la mano (se escribe, se recorta, se mueve) se
            // pinta aquí, ya; en un mosaico del mapa también, que se guarda tal cual. Lo demás lo pinta otro hilo, y mientras
            // se ve lo que había: rehacer imágenes en este hilo era lo que trababa el corcho (22-dic, bitácora: tirones de
            // 50 a 380 ms al pasear). Si no hay nada, su boceto; y si tampoco, chico y con tiempo se pinta aquí.
            const bool urgent = editing() || alone || m_cropping || m_page->renderingMap() || m_page->wholeFrame();
            if (m_cache.isNull() && !(editing() || m_cropping)) {
                findSketch();
            }
            const bool waits = m_sketched && !isComplete(); // su boceto es mejor que el papel en blanco
            const bool little = m_cache.isNull() && m_size.width() * m_size.height() * wanted * wanted < 200000;
            if (!waits && (urgent || little) && m_page->gathering() && m_page->bear(this, wanted, urgent)) {
                return {}; // nacen todos juntos, entre núcleos, antes de pintar este mismo cuadro
            }
            if (!waits && (urgent || (little && !m_page->gathering() && m_page->renderBudgetLeft()))) {
                renderCache(wanted);
            } else {
                m_wantedScale = wanted;
                m_page->scheduleRender(this);
                if (m_cache.isNull()) {
                    return farFrame(deviceScale);
                }
            }
        } else if (!qFuzzyCompare(m_cacheScale, wanted)
                   && (m_page->viewSettledNow() || m_cacheScale < deviceScale * least)) {
            // Otro tamaño. En movimiento solo si la imagen ya se queda chica (se vería borrosa). Quieta la
            // vista, a su medida exacta. Mientras se hace (poco a poco, sin trabar), la que hay.
            m_wantedScale = wanted;
            m_page->scheduleRender(this);
        } else if (m_cacheScale >= deviceScale * least * 2.04 && m_page->renderBudgetLeft()) {
            // Al alejarse, la imagen se parte a la mitad en vez de pintarse otra vez: cuesta mucho menos, y reducir más
            // de dos veces se salta píxeles (la sombra, que es angosta, parpadeaba; el autor, 22-dic).
            halveCache();
        }
        NoteFrame one;
        one.kind = NoteFrame::Kind::Look;
        one.paper = paper();
        one.look = m_cache.toImage(); // la misma, sin copiarla
        one.scale = m_cacheScale;
        // Lo que de verdad abarca la imagen: mide píxeles enteros, un poco más que el papel. Estirada al área exacta, el
        // papel y su sombra se recorrían cada vez que se rehacía al hacer zoom (el autor, 22-dic).
        one.area = QRectF(cacheArea().topLeft(), QSizeF(m_cache.size()) / m_cacheScale);
        // A su medida, píxel a píxel. En movimiento se escala sin suavizar: la imagen difiere de la
        // pantalla en poco y no se nota, y suavizar miles de papeles por cuadro era lo que más
        // costaba (21-dic: con 400 fotos, el pellizco pasó de 18 a 8 cuadros tarde de 60).
        // La orilla con la sombra, siempre suavizada (es poca): sin suavizar perdía o repetía renglones y parpadeaba.
        one.still = m_page->viewSettledNow();
        const bool fading = !m_fadeFrom.isNull() && !m_sketched && (m_fade.isValid() || m_cacheKey == contentKey()) && !m_page->renderingMap();
        if (fading && !m_fade.isValid()) {
            m_fade.start();
        }
        if (fading && m_fade.elapsed() < kFadeMs) {
            one.from = m_fadeFrom.toImage();
            one.fromScale = m_fadeFromScale;
            one.fromArea = QRectF(cacheArea().topLeft(), QSizeF(m_fadeFrom.size()) / m_fadeFromScale);
            one.mix = qreal(m_fade.elapsed()) / kFadeMs;
            one.round = m_item.kind == CorkBoard::Kind::Credential ? paper().width() * Credential::kCorner : 0;
            m_page->fadeOn(this);
        } else if (fading) {
            m_fadeFrom = QPixmap();
            m_fade.invalidate();
        }
        return one;
    }

    /** ¿Se puede pintar junto con el corcho? Lo que se tiene en la mano, no: lleva cosas encima. */
    bool isPlain() const
    {
        const bool chosen = isSelected() && (!m_page->manyChosen() || isPin() || m_page->pinFocus() == this);
        return !m_mirror && !chosen && !editing() && !m_cropping && m_wet.isEmpty() && isVisible() && opacity() >= 1;
    }
    /** Su imagen se hizo en este cuadro, junto con otras (`CorkPage::bearAll`). */
    bool isNewborn() const { return m_bornIn == m_page->frame(); }
    void setBornIn(int _frame) { m_bornIn = _frame; }
    /** En este cuadro ya se pintó con el corcho. */
    void setPainted(int _frame) { m_paintedIn = _frame; }

    void paint(QPainter* _painter, const QStyleOptionGraphicsItem* _option, QWidget*) override
    {
        if (m_page->papersArePainted() && m_paintedIn == m_page->frame() && !m_page->renderingMap() && !m_mirror) {
            return;
        }
        const qreal lod = _option->levelOfDetailFromTransform(_painter->worldTransform());
        const qreal ratio = _painter->device() ? _painter->device()->devicePixelRatioF() : 1.0;
        const qreal deviceScale = lod * ratio;
        if (m_mirror) {
            if (m_cacheKey != contentKey() || !qFuzzyCompare(m_cacheScale, deviceScale)) {
                renderCache(deviceScale);
            }
            BoardView::drawLook(_painter, cacheArea(), m_cache, m_cacheScale, deviceScale, ratio, true);
            return;
        }
        const NoteFrame one = frame(deviceScale);
        one.paint(_painter, deviceScale, ratio, 2);
        if (one.kind != NoteFrame::Kind::Look) {
            if (one.kind == NoteFrame::Kind::Far && isSelected() && !m_page->renderingMap()) {
                paintChosen(_painter, lod);
            }
            return;
        }

        const QRectF r = paper();
        if (!m_wet.isEmpty()) {
            const QSizeF size = m_page->documents()->pageSize(m_item.file, m_item.page);
            const QTransform onto = QTransform::fromScale(r.width() / size.width(), r.height() / size.height())
                * QTransform::fromTranslate(r.left(), r.top());
            _painter->save();
            _painter->setCompositionMode(QPainter::CompositionMode_Multiply);
            _painter->setRenderHint(QPainter::Antialiasing);
            _painter->setPen(Qt::NoPen);
            _painter->setBrush(QColor(Marker::instance()->color()));
            for (const QRectF& band : std::as_const(m_wet)) {
                _painter->drawRoundedRect(onto.mapRect(band), 1.5, 1.5);
            }
            _painter->restore();
        }
        if (m_cropping && !m_photo.isNull()) {
            // Recortando: la foto entera, tenue, alrededor del marco; dentro, la parte que queda.
            const QRectF whole = wholePhotoRect();
            const QRectF inner = photoRect();
            QPainterPath outside;
            outside.addRect(whole);
            QPainterPath frame;
            frame.addRect(inner);
            _painter->save();
            _painter->setClipPath(outside.subtracted(frame));
            _painter->setOpacity(0.42);
            _painter->setRenderHint(QPainter::SmoothPixmapTransform);
            _painter->drawImage(whole, m_photo);
            _painter->restore();
            const qreal screen = screenUnit(lod);
            _painter->setRenderHint(QPainter::Antialiasing);
            _painter->setPen(QPen(QColor(255, 255, 255, 230), 1.5 * screen, Qt::DashLine));
            _painter->setBrush(Qt::NoBrush);
            _painter->drawRect(inner);
            _painter->setPen(QPen(kSelection, 1.0 * screen));
            _painter->drawRect(whole);
            paintCropHandles(_painter, lod);
        }
        if (isSelected() && (isPin() || m_page->pinFocus() == this)) {
            // Elegida la chincheta, no el papel: el aro va en ella.
            const qreal screen = screenUnit(lod);
            _painter->setRenderHint(QPainter::Antialiasing);
            QColor line = kSelection;
            line.setAlpha(220);
            _painter->setPen(QPen(line, 1.5 * screen));
            _painter->setBrush(Qt::NoBrush);
            if (m_item.pinStyle == CorkBoard::PinStyle::Tape) {
                const QRectF tape(QPointF(-kTapeWidth / 2 - 5, -kTapeHeight / 2 - 5), QSizeF(kTapeWidth + 10, kTapeHeight + 10));
                _painter->drawRoundedRect(tape.translated(pinLocal() + QPointF(0, -kTapeLift)), 4, 4);
            } else {
                const qreal scale = pinScale(m_item.pinStyle);
                const QPointF center = pinLocal()
                    + (m_item.pinStyle == CorkBoard::PinStyle::MapPin ? QPointF(-2.5, -7.5) * scale : QPointF());
                const qreal radius = (m_item.pinStyle == CorkBoard::PinStyle::MapPin ? kPinRadius * 0.95 * scale
                                                                                     : pinRadius(m_item.pinStyle)) + 5;
                _painter->drawEllipse(center, radius, radius);
            }
        } else if (isSelected() && !editing()) { // al escribir, sin marco (el autor, 20-dic)
            paintChosen(_painter, lod);
            paintGrip(_painter, r);
        }
    }

    /**
     * El cursor dice lo que va a pasar (el autor, 22-dic): con el botón apretado, lo que se está haciendo;
     * suelto, lo que haría un clic en ese punto. Lo pone la vista (`CorkView::showCursor`): ningún papel
     * tiene cursor propio, porque el de lo escrito se quedaba encima del de mover.
     */
    /** ¿Aquí el ratón subraya? En la chincheta y en la esquina, no: siguen sirviendo para lo suyo. */
    bool marksAt(const QPointF& _local, Qt::KeyboardModifiers _modifiers) const
    {
        return m_mode == Mode::Ink
            || (Marker::instance()->isOn() && takesMarker() && !(_modifiers & Qt::AltModifier) && !nearPin(_local)
                && !nearGrip(_local) && paper().contains(_local) && m_mode == Mode::None);
    }
    Qt::CursorShape cursorAt(const QPointF& _local, Qt::KeyboardModifiers _modifiers) const
    {
        switch (m_mode) {
        case Mode::Move:
            if (editing() && !m_carried) {
                return Qt::IBeamCursor; // todavía es un clic: pone el cursor; la mano, al arrastrar
            }
            return Qt::ClosedHandCursor;
        case Mode::Pan:
            return Qt::ClosedHandCursor;
        case Mode::Resize:
            return Qt::SizeFDiagCursor;
        case Mode::CropEdge:
            return cropCursor(m_cropEdges);
        case Mode::Pin:
            return Qt::CrossCursor;
        case Mode::Duplicate:
            return Qt::DragCopyCursor;
        case Mode::Select:
        case Mode::Ink:
            return Qt::IBeamCursor;
        case Mode::None:
            break;
        }
        if (const int edges = cropEdgesAt(_local)) {
            return cropCursor(edges);
        }
        if (nearPin(_local) && !isPin()) {
            return Qt::CrossCursor;
        }
        if ((_modifiers & Qt::AltModifier) && !m_cropping && !editing()) {
            return Qt::DragCopyCursor;
        }
        if (!linkAt(_local).isEmpty()) {
            return Qt::PointingHandCursor;
        }
        if (editing() && paper().contains(_local)) {
            return Qt::IBeamCursor;
        }
        return nearGrip(_local) && !m_cropping ? Qt::SizeFDiagCursor : Qt::OpenHandCursor;
    }

    /** El vínculo escrito en ese punto del papel (el autor, 22-dic: un clic lo abre). */
    QString linkAt(const QPointF& _local) const
    {
        if (editing() && !m_item.link.isEmpty()) {
            return {}; // corrigiendo el nombre del video: un clic pone el cursor
        }
        return words() && !m_cropping ? Links::at(words()->document(), words()->mapFromParent(_local), m_item.link) : QString();
    }

protected:
    bool nearPin(const QPointF& _local) const
    {
        return showsPin() && QLineF(_local, pinLocal()).length() <= pinGrab(m_item.pinStyle);
    }
    /** Qué orillas del marco agarra un punto al recortar (izquierda 1, derecha 2, arriba 4, abajo 8). */
    enum CropEdge { CropLeft = 1, CropRight = 2, CropTop = 4, CropBottom = 8 };
    qreal viewUnit() const
    {
        const auto views = scene() ? scene()->views() : QList<QGraphicsView*>();
        return views.isEmpty() ? 1.0 : screenUnit(views.first()->transform().m11());
    }
    int cropEdgesAt(const QPointF& _local) const
    {
        if (!m_cropping || m_photoSource.isEmpty()) {
            return 0;
        }
        const QRectF r = frameRect();
        const qreal reach = qMax<qreal>(kPhotoBorder + 2, 11 * viewUnit());
        if (!r.adjusted(-reach, -reach, reach, reach).contains(_local)) {
            return 0;
        }
        int edges = 0;
        if (std::abs(_local.x() - r.left()) < reach) {
            edges |= CropLeft;
        } else if (std::abs(_local.x() - r.right()) < reach) {
            edges |= CropRight;
        }
        if (std::abs(_local.y() - r.top()) < reach) {
            edges |= CropTop;
        } else if (std::abs(_local.y() - r.bottom()) < reach) {
            edges |= CropBottom;
        }
        return edges;
    }
    static Qt::CursorShape cropCursor(int _edges)
    {
        const bool horizontal = _edges & (CropLeft | CropRight);
        const bool vertical = _edges & (CropTop | CropBottom);
        if (horizontal && vertical) {
            const bool main = ((_edges & CropLeft) && (_edges & CropTop)) || ((_edges & CropRight) && (_edges & CropBottom));
            return main ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
        }
        return horizontal ? Qt::SizeHorCursor : Qt::SizeVerCursor;
    }
    /** Las agarraderas del recorte: escuadras en las esquinas y barras a media orilla. */
    void paintCropHandles(QPainter* _painter, qreal _lod) const
    {
        const qreal unit = screenUnit(_lod);
        const QRectF r = frameRect();
        const qreal arm = qMin<qreal>(18 * unit, qMin(r.width(), r.height()) / 3);
        const qreal bar = qMin<qreal>(14 * unit, qMin(r.width(), r.height()) / 4);
        _painter->save();
        _painter->setRenderHint(QPainter::Antialiasing);
        QPainterPath marks;
        for (const QPointF& corner : { r.topLeft(), r.topRight(), r.bottomLeft(), r.bottomRight() }) {
            const qreal sx = corner.x() == r.left() ? 1 : -1;
            const qreal sy = corner.y() == r.top() ? 1 : -1;
            marks.moveTo(corner + QPointF(sx * arm, 0));
            marks.lineTo(corner);
            marks.lineTo(corner + QPointF(0, sy * arm));
        }
        marks.moveTo(r.center().x() - bar, r.top());
        marks.lineTo(r.center().x() + bar, r.top());
        marks.moveTo(r.center().x() - bar, r.bottom());
        marks.lineTo(r.center().x() + bar, r.bottom());
        marks.moveTo(r.left(), r.center().y() - bar);
        marks.lineTo(r.left(), r.center().y() + bar);
        marks.moveTo(r.right(), r.center().y() - bar);
        marks.lineTo(r.right(), r.center().y() + bar);
        // Una orilla oscura debajo para que se vea sobre cualquier foto o corcho.
        _painter->setPen(QPen(QColor(0, 0, 0, 110), 6 * unit, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        _painter->drawPath(marks);
        _painter->setPen(QPen(Qt::white, 3.5 * unit, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        _painter->drawPath(marks);
        _painter->restore();
    }

    bool nearGrip(const QPointF& _local) const
    {
        return isSelected() && !isPin() && _local.x() > m_size.width() - kGrip && _local.y() > m_size.height() - kGrip
            && paper().contains(_local);
    }

    void hoverEnterEvent(QGraphicsSceneHoverEvent*) override
    {
        if (!m_hover) {
            m_hover = true;
            update();
        }
    }
    void hoverLeaveEvent(QGraphicsSceneHoverEvent*) override
    {
        if (m_hover) {
            m_hover = false;
            update();
        }
    }

    void mousePressEvent(QGraphicsSceneMouseEvent* _event) override
    {
        m_mode = Mode::None;
        if (_event->button() != Qt::LeftButton) {
            QGraphicsItem::mousePressEvent(_event);
            return;
        }
        if (m_mirror) {
            // Ampliada, un clic ya escribe ahí; si se sigue arrastrando, se elige texto.
            m_pressedLink = _event->modifiers() == Qt::NoModifier ? linkAt(_event->pos()) : QString();
            m_page->writeInDeck(this, _event->pos());
            m_mode = Mode::Select;
            m_selectFrom = words()->textCursor().position();
            _event->accept();
            return;
        }
        m_page->cancelScheduledEdit();
        if (m_page->connectingFrom(this)) {
            _event->accept();
            return;
        }
        m_page->finishEditing(editing() ? this : nullptr);
        // Antes que la chincheta: la barra de arriba del marco cae junto a ella.
        if (const int edges = cropEdgesAt(_event->pos())) {
            // Recortando: cada orilla y esquina del marco se mueve sola y la foto se queda quieta
            // (el autor, 21-dic: «idealmente deberías reacomodar el alto y el ancho»).
            m_mode = Mode::CropEdge;
            m_cropEdges = edges;
            m_cropPress = _event->scenePos();
            m_cropPos = pos();
            m_cropInner = photoRect();
            m_cropWhole = wholePhotoRect();
            _event->accept();
            return;
        }
        if (nearPin(_event->pos()) && !isPin()) {
            // La chincheta: un clic la elige; arrastrar o mantener presionado suelta un hilo.
            m_mode = Mode::Pin;
            m_pressScene = _event->scenePos();
            m_page->startHold(_event->scenePos(), [this](const QPointF& _at) {
                m_page->startThread(this, _at);
                m_page->moveThread(_at);
            });
            _event->accept();
            return;
        }
        m_page->setPinFocus(nullptr); // el papel, no su chincheta
        if (marksAt(_event->pos(), _event->modifiers())) {
            // Con el marcatextos en la mano, arrastrar sobre una hoja la subraya; no la mueve.
            m_mode = Mode::Ink;
            m_inkFrom = m_inkTo = onSheet(_event->pos());
            m_wet.clear();
            _event->accept();
            return;
        }
        if (m_cropping) {
            // Recortando: arrastrar mueve la foto dentro del marco.
            m_mode = Mode::Pan;
            m_panFrom = _event->pos();
            m_panCrop = effectiveCrop();
            _event->accept();
            return;
        }
        if (_event->modifiers() & Qt::AltModifier) {
            // Con ⌥, arrastrar deja el original en su lugar y se lleva una copia (el autor, 22-dic).
            // La copia nace al mover el ratón: un clic con ⌥ solo elige.
            m_mode = Mode::Duplicate;
            m_pressScene = _event->scenePos();
            if (!isSelected()) {
                scene()->clearSelection();
                setSelected(true);
            }
            _event->accept();
            return;
        }
        if (nearGrip(_event->pos())) {
            m_mode = Mode::Resize;
            m_resizeFrom = _event->pos();
            m_resizeSize = m_size;
            _event->accept();
            return;
        }
        m_pressedLink = _event->modifiers() == Qt::NoModifier ? linkAt(_event->pos()) : QString();
        m_mode = Mode::Move;
        m_wasSelected = isSelected();
        m_pressPos = pos();
        m_pressScene = _event->scenePos();
        m_carried = false;
        if (isPin()) {
            // Suelta: arrastrada se mueve; sostenida sin moverla, suelta un hilo como las demás.
            m_page->startHold(_event->scenePos(), [this](const QPointF& _at) {
                m_mode = Mode::Pin;
                m_dragging = false;
                m_page->startThread(this, _at);
                m_page->moveThread(_at);
            });
        }
        m_page->bringToFront(isSelected() ? m_page->selectedNotes() : QList<CorkNote*>{ this });
        QGraphicsItem::mousePressEvent(_event);
        m_dragging = true;
        update();
    }
    void mouseMoveEvent(QGraphicsSceneMouseEvent* _event) override
    {
        switch (m_mode) {
        case Mode::Select: {
            const int position = words()->document()->documentLayout()->hitTest(
                words()->mapFromParent(_event->pos()), Qt::FuzzyHit);
            auto cursor = words()->textCursor();
            cursor.setPosition(m_selectFrom);
            cursor.setPosition(qMax(0, position), QTextCursor::KeepAnchor);
            words()->setTextCursor(cursor);
            return;
        }
        case Mode::Ink:
            m_inkTo = onSheet(_event->pos());
            m_wet = m_page->documents()->bands(m_item.file, m_item.page, m_inkFrom, m_inkTo);
            update();
            return;
        case Mode::Pin:
            m_page->trackPress(_event->scenePos());
            if (!m_page->threading() && QLineF(_event->scenePos(), m_pressScene).length() > 4) {
                m_page->startThread(this, _event->scenePos());
            }
            if (m_page->threading()) {
                m_page->moveThread(_event->scenePos());
            }
            return;
        case Mode::Duplicate:
            if (m_page->duplicating() || QLineF(_event->scenePos(), m_pressScene).length() * m_page->zoom() > 4) {
                m_page->dragCopies(_event->scenePos() - m_pressScene);
            }
            return;
        case Mode::Pan: {
            if (m_photoSource.isEmpty()) {
                return;
            }
            const QPointF delta = _event->pos() - m_panFrom;
            const qreal k = photoScale();
            QRectF crop = m_panCrop;
            crop.translate(-delta.x() / (k * m_photoSource.width()), -delta.y() / (k * m_photoSource.height()));
            prepareGeometryChange();
            m_item.crop = clampCrop(crop);
            invalidate();
            return;
        }
        case Mode::CropEdge: {
            const QPointF d = _event->scenePos() - m_cropPress;
            const qreal minimum = 24;
            QRectF r = m_cropInner;
            const QRectF& whole = m_cropWhole;
            if (m_cropEdges & CropLeft) {
                r.setLeft(qBound(whole.left(), m_cropInner.left() + d.x(), r.right() - minimum));
            }
            if (m_cropEdges & CropRight) {
                r.setRight(qBound(r.left() + minimum, m_cropInner.right() + d.x(), whole.right()));
            }
            if (m_cropEdges & CropTop) {
                r.setTop(qBound(whole.top(), m_cropInner.top() + d.y(), r.bottom() - minimum));
            }
            if (m_cropEdges & CropBottom) {
                r.setBottom(qBound(r.top() + minimum, m_cropInner.bottom() + d.y(), whole.bottom()));
            }
            prepareGeometryChange();
            m_item.crop = clampCrop(QRectF((r.left() - whole.left()) / whole.width(), (r.top() - whole.top()) / whole.height(),
                                           r.width() / whole.width(), r.height() / whole.height()));
            m_size = r.size() + QSizeF(2 * kPhotoBorder, 2 * kPhotoBorder);
            m_size.rheight() += band();
            layoutText();
            setPos(m_cropPos + (r.topLeft() - m_cropInner.topLeft()));
            invalidate();
            m_page->noteGeometryChanged(this);
            return;
        }
        case Mode::Resize: {
            const QPointF delta = _event->pos() - m_resizeFrom;
            const QSizeF minimum = m_item.kind == CorkBoard::Kind::Photo ? QSizeF(60, 50) : QSizeF(90, 70);
            QSizeF size(qMax(minimum.width(), m_resizeSize.width() + delta.x()),
                        qMax(minimum.height(), m_resizeSize.height() + delta.y()));
            if (m_item.kind == CorkBoard::Kind::Photo && m_cropping && !m_photoSource.isEmpty()) {
                // Recortando, el marco cambia libre y la foto se queda a su escala: se ve más o
                // menos de ella (sin pasar de la foto entera).
                const qreal k = photoScale();
                const QRectF crop = effectiveCrop();
                size.setWidth(qMin(size.width(), k * m_photoSource.width() + 2 * kPhotoBorder));
                const qreal space = m_item.caption ? captionBand(size.width()) : 0;
                size.setHeight(qBound(space + 2 * kPhotoBorder + 24, size.height(),
                                      k * m_photoSource.height() + 2 * kPhotoBorder + space));
                prepareGeometryChange();
                m_size = size;
                const QRectF inner = photoRect();
                m_item.crop = clampCrop(QRectF(crop.topLeft(), QSizeF(inner.width() / (k * m_photoSource.width()),
                                                                    inner.height() / (k * m_photoSource.height()))));
                layoutText();
                invalidate();
                m_page->noteGeometryChanged(this);
                return;
            }
            if (m_item.kind == CorkBoard::Kind::Photo && !m_photoSource.isEmpty()) {
                // Las fotos conservan la proporción de lo que se ve de ellas.
                size.setHeight((size.width() - 2 * kPhotoBorder) / cropAspect() + 2 * kPhotoBorder
                               + (m_item.caption ? captionBand(size.width()) : 0));
            } else if (m_item.kind == CorkBoard::Kind::Credential) {
                size.setHeight(size.width() * 2.125 / 3.37);
            } else if (m_item.kind == CorkBoard::Kind::Page) {
                size.setHeight(size.width() * sheetRatio());
            }
            prepareGeometryChange();
            const QSizeF before = m_size;
            m_size = size;
            if (words() && m_item.kind == CorkBoard::Kind::Photo) {
                layoutText();
                if (!textFits() && size.width() < before.width()) {
                    m_size = before; // no se achica más que lo escrito
                    layoutText();
                }
            } else if (words()) {
                // Lo escrito nunca se sale: el papel no se achica más que su texto.
                layoutText();
                const qreal needed = minimumTextHeight();
                if (m_size.height() < needed) {
                    m_size.setHeight(needed);
                    layoutText();
                }
            }
            invalidate();
            m_page->noteGeometryChanged(this);
            return;
        }
        case Mode::Move:
            // Un clic que tiembla no mueve: ni la chincheta suelta (sostenida, suelta un hilo) ni el papel donde se
            // escribe (ahí pone el cursor).
            if (!m_carried && (isPin() || editing())
                && QLineF(_event->scenePos(), m_pressScene).length() * m_page->zoom() <= 4) {
                return;
            }
            m_carried = true;
            m_page->releaseHold();
            QGraphicsItem::mouseMoveEvent(_event);
            return;
        case Mode::None:
            break;
        }
        QGraphicsItem::mouseMoveEvent(_event);
    }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* _event) override
    {
        const Mode mode = m_mode;
        m_mode = Mode::None;
        m_dragging = false;
        switch (mode) {
        case Mode::Select:
            if (const QString link = std::exchange(m_pressedLink, {});
                !link.isEmpty() && !words()->textCursor().hasSelection() && linkAt(_event->pos()) == link) {
                Links::open(link);
            }
            return;
        case Mode::Pin:
            m_page->releaseHold();
            if (m_page->threading()) {
                m_page->endThread(_event->scenePos());
            } else {
                m_page->setPinFocus(this);
            }
            return;
        case Mode::Ink:
            if (!std::exchange(m_wet, {}).isEmpty()) {
                m_page->highlight(this, m_inkFrom, m_inkTo);
            }
            update();
            return;
        case Mode::Duplicate:
            m_page->dropCopies();
            return;
        case Mode::Resize:
        case Mode::Pan:
        case Mode::CropEdge:
            m_page->commit();
            return;
        case Mode::Move: {
            m_page->releaseHold();
            QGraphicsItem::mouseReleaseEvent(_event);
            const bool moved = QLineF(pos(), m_pressPos).length() > 0.5;
            if (moved) {
                m_page->commit();
            }
            // Un clic solo elige (y arrastrar mueve); para escribir, doble clic (el autor, 20-dic). En un vínculo, lo abre.
            if (const QString link = std::exchange(m_pressedLink, {});
                !moved && !link.isEmpty() && linkAt(_event->pos()) == link) {
                Links::open(link);
            } else if (!moved && editing()) {
                // Escribiendo, un clic en cualquier parte del papel solo mueve el cursor (el autor, 23-dic: antes, fuera de
                // los renglones, cerraba la escritura y lo que se tecleaba después se perdía).
                startEditing(_event->pos());
            }
            update();
            return;
        }
        case Mode::None:
            break;
        }
        QGraphicsItem::mouseReleaseEvent(_event);
    }
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* _event) override
    {
        m_mode = Mode::None;
        m_pressedLink.clear();
        m_page->cancelScheduledEdit();
        if (editing()) {
            // Escribiendo, el doble clic elige una palabra.
            QGraphicsItem::mouseDoubleClickEvent(_event);
            return;
        }
        if (_event->button() == Qt::LeftButton && m_item.kind == CorkBoard::Kind::Card && !m_mirror) {
            // Una ficha se acerca a la pantalla, como las hojas (el autor, 22-dic), con las de su conjunto.
            m_page->openDeck(this, _event->pos());
            _event->accept();
            return;
        }
        if (_event->button() == Qt::LeftButton && m_item.kind == CorkBoard::Kind::Page) {
            m_wet.clear();
            // Doble clic en una hoja: se edita el documento (con el widget de las hojas).
            m_page->editDocument(this);
            _event->accept();
            return;
        }
        if (_event->button() == Qt::LeftButton && m_item.kind == CorkBoard::Kind::Photo && !m_cropping
            && !(words() && _event->pos().y() > frameRect().bottom() - kPhotoBorder)) {
            if (!isSelected()) {
                scene()->clearSelection();
                setSelected(true);
            }
            m_page->setCropping(this, true);
            _event->accept();
            return;
        }
        if (_event->button() == Qt::LeftButton && words()) {
            // Doble clic: a escribir, con el cursor donde se hizo clic (desde ahí se escribe o se
            // elige texto). Colores, rayado y chincheta están en la barra de arriba.
            if (!isSelected()) {
                scene()->clearSelection();
                setSelected(true);
            }
            startEditing(_event->pos());
            // Si se sigue arrastrando sin soltar, se elige texto (como en cualquier editor).
            m_mode = Mode::Select;
            m_selectFrom = words()->textCursor().position();
        }
        _event->accept();
    }
    void contextMenuEvent(QGraphicsSceneContextMenuEvent* _event) override
    {
        if (m_mirror) {
            _event->accept();
            return;
        }
        if (!isSelected()) {
            scene()->clearSelection();
            setSelected(true);
        }
        m_page->noteMenu(this, _event->screenPos());
        _event->accept();
    }
    QVariant itemChange(GraphicsItemChange _change, const QVariant& _value) override
    {
        if (m_mirror) {
            return QGraphicsItem::itemChange(_change, _value);
        }
        if (_change == ItemPositionChange && scene()) {
            m_page->mapChanged(sceneBoundingRect()); // de donde se va
        } else if (_change == ItemPositionHasChanged) {
            m_page->mapChanged(sceneBoundingRect());
            m_page->noteGeometryChanged(this);
        } else if (_change == ItemSelectedHasChanged && !_value.toBool() && editing()) {
            m_page->editingFinished(this);
        }
        return QGraphicsItem::itemChange(_change, _value);
    }

private:
    void makeText()
    {
        m_unformed = false;
        m_text = new CorkNoteText(m_page, this);
        words()->setVisible(false); // se pinta dentro de la imagen del papel
        setText(m_item.text, m_item.spans);
        // Lo que se escribe se guarda solo, aunque no se termine de escribir, y se vuelve a
        // acomodar (centrado o abajo, según la disposición).
        QObject::connect(words()->document(), &QTextDocument::contentsChanged, m_page, [this, page = m_page] {
            if (!m_laying) {
                placeText();
                update();
                if (m_mirror) {
                    page->deckTyped(this);
                }
            }
            page->scheduleSave();
        });
    }
    enum class Mode { None, Move, Resize, Duplicate, Select, Pin, Pan, CropEdge, Ink };
    QPointF m_inkFrom, m_inkTo; //!< el marcatextos sobre la hoja, en puntos de la hoja
    QVector<QRectF> m_wet;      //!< lo que se está subrayando
    int m_cropEdges = 0;
    QPointF m_cropPress;
    QPointF m_cropPos;
    QRectF m_cropInner;
    QRectF m_cropWhole;
    bool m_mirror = false;
    int m_deckTotal = 0;
    bool m_laying = false; //!< se está dando formato al texto (no es algo que escribió el autor)
    qreal m_textTop = 0; //!< dónde empieza el texto si va arriba (para medir si cabe)
    bool m_cropping = false;
    QRectF m_panCrop; //!< el recorte al empezar a mover la foto dentro del marco
    QPointF m_panFrom;
    QPointF m_pressScene;
    int m_selectFrom = 0;
    QString m_pressedLink; //!< el vínculo donde se apretó el botón
    CorkPage* m_page;
    CorkBoard::Item m_item;
    QSizeF m_size;
    CorkNoteText* m_text = nullptr; //!< se pide con `words`: se forma al hacer falta
    bool m_unformed = false; //!< tiene texto y todavía no se forma
    bool m_quiet = false;
    QImage m_photo;
    QImage m_document; //!< la página del documento (hojas)
    bool m_documentMissing = false;
    bool m_documentStale = false;
    QSize m_photoSource;
    bool m_photoMissing = false;
    bool m_developing = false; //!< acaba de bajar la miniatura de su video
    int m_documentImagePage = -1; //!< de qué página es m_document
    // La credencial que llega se funde sobre la que se veía (borrosa o sin foto).
    static constexpr int kFadeMs = 160;
    QPixmap m_fadeFrom;
    qreal m_fadeFromScale = 0;
    QElapsedTimer m_fade;
    int m_credentialStep = 0;
    bool m_sketchTried = false;
    bool m_sketchLooked = false; //!< ya se buscó su boceto
    bool m_fadeNext = false; //!< la imagen que llegue se funde sobre la que se ve
    bool m_sketched = false; //!< lo que hay en m_cache es el boceto
    quint64 m_keptVersion = 0; //!< de qué versión se guardó el boceto
    quint64 m_flight = 0; //!< la imagen que está pintando otro hilo
    quint64 m_askedVersion = 0;
    QElapsedTimer m_asked; //!< cuándo se pidió lo que falta
    bool m_again = false; //!< al llegar esa, hace falta otra
    int m_bornIn = -1;
    int m_paintedIn = -1; //!< en qué cuadro se pintó con el corcho
    bool m_far = false; //!< se pintó lejano el último cuadro (para el margen)
    int m_photoStep = 0;
    // La imagen del papel (ver paint) y lo que dice qué tan vigente está.
    QPixmap m_cache;
    qreal m_cacheScale = 0;
    quint64 m_cacheKey = 0;
    qreal m_wantedScale = 0;
    quint64 m_version = 1;
    int m_lastFrame = 0;
public:
    /** El último cuadro en que se pintó, compartido con los hilos que leen fotos: una foto que
     *  ya no se ve no se lee (21-dic, noche). */
    std::shared_ptr<std::atomic<int>> seenFrame() const { return m_seen; }
private:
    std::shared_ptr<std::atomic<int>> m_seen = std::make_shared<std::atomic<int>>(0);
    bool m_hover = false;
    bool m_threaded = false;
    bool m_dragging = false;
    bool m_carried = false; //!< ya se movió de verdad desde que se apretó el botón
    int m_leftAt = -1; //!< dónde se quedó el cursor al dejar de escribir (-1: al final)
    Mode m_mode = Mode::None;
    bool m_wasSelected = false;
    QPointF m_pressPos;
    QPointF m_resizeFrom;
    QSizeF m_resizeSize;
};

inline void CorkNoteText::finish()
{
    m_page->editingFinished(static_cast<CorkNote*>(parentItem()));
}

inline CorkNote* CorkNoteText::note() const
{
    return static_cast<CorkNote*>(parentItem());
}

inline bool CorkNoteText::isVideoName() const
{
    return !note()->videoLink().isEmpty();
}

inline void CorkNoteText::keyPressEvent(QKeyEvent* _event)
{
    if (_event->key() == Qt::Key_Escape) {
        if (note()->mirror()) {
            m_page->closeDeckSoon();
        } else {
            finish();
        }
        return;
    }
    if (_event->matches(QKeySequence::Paste)) {
        m_page->paste(); // solo texto plano, y solo lo que cabe en el papel
        return;
    }
    // Lo que se escribe tiene que caber en el papel (el autor, 20-dic): con la letra de ahora, lo
    // que ya no cabe no entra. Borrar siempre se puede.
    const bool newLine = _event->key() == Qt::Key_Return || _event->key() == Qt::Key_Enter;
    const QString typed = _event->text();
    const bool inserts = newLine
        || (!typed.isEmpty() && (typed.at(0).isPrint() || typed.at(0) == QLatin1Char('\t')) && !(_event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)));
    const auto edit = [newLine, typed](QTextCursor& _cursor) {
        if (newLine) {
            _cursor.insertBlock();
        } else {
            _cursor.insertText(typed);
        }
    };
    if (inserts && !note()->fitsAfter(edit)) {
        m_page->overflow(note(), edit); // en una ficha, sigue en la de la derecha
        return;
    }
    QGraphicsTextItem::keyPressEvent(_event);
}

inline void CorkNoteText::inputMethodEvent(QInputMethodEvent* _event)
{
    // Los acentos (´ + e) llegan así: también tienen que caber.
    const QString commit = _event->commitString();
    const auto edit = [commit](QTextCursor& _cursor) { _cursor.insertText(commit); };
    if (!commit.isEmpty() && !note()->fitsAfter(edit)) {
        QInputMethodEvent nothing;
        QGraphicsTextItem::inputMethodEvent(&nothing);
        m_page->overflow(note(), edit);
        return;
    }
    QGraphicsTextItem::inputMethodEvent(_event);
}

inline void CorkNoteText::contextMenuEvent(QGraphicsSceneContextMenuEvent* _event)
{
    // Escribiendo, sobre una palabra marcada: sus sugerencias. Si no, el menú del papel (no el
    // de copiar y pegar de Qt, que pega con formato).
    const bool live = textInteractionFlags() != Qt::NoTextInteraction;
    const QString text = toPlainText();
    QVector<TextIssue> found;
    for (const qreal up : { 0.0, 4.0 }) { // la onda va debajo de la letra
        if (found.isEmpty()) {
            const int position = document()->documentLayout()->hitTest(_event->pos() - QPointF(0, up), live ? Qt::FuzzyHit : Qt::ExactHit);
            found = position < 0 ? found : Proofing::issuesAt(text, issues(), position);
        }
    }
    if (found.isEmpty()) {
        _event->ignore();
        return;
    }
    QMenu menu;
    const auto recheck = [this] {
        m_checkedText.clear();
        note()->invalidate();
        update();
    };
    Proofing::fillMenu(
        &menu, text, found,
        [this, live, recheck](const TextIssue& _issue, const QString& _replacement) {
            const auto put = [&](QTextCursor& _cursor) {
                _cursor.setPosition(_issue.replaceStart());
                _cursor.setPosition(_issue.replaceStart() + _issue.replaceLength(), QTextCursor::KeepAnchor);
                _cursor.insertText(_replacement);
            };
            if (!note()->fitsAfter(put)) {
                m_page->textIsFull(note());
                return;
            }
            QTextCursor cursor(document());
            put(cursor);
            if (!live) { // sin abrir el papel para escribir: es un cambio completo
                recheck();
                m_page->commit();
            }
        },
        [recheck](const TextIssue&) { recheck(); }, recheck);
    if (!live) {
        menu.addSeparator();
        auto paperMenu = menu.addAction(QObject::tr("Opciones del papel…"));
        const QPoint at = _event->screenPos();
        QObject::connect(paperMenu, &QAction::triggered, m_page, [page = m_page, paper = QPointer<CorkNoteText>(this), at] {
            if (paper) {
                page->noteMenu(paper->note(), at);
            }
        }, Qt::QueuedConnection);
    }
    menu.exec(_event->screenPos());
    _event->accept();
}

// ---------------------------------------------------------------------------------------------
// Un hilo entre dos chinchetas: cuelga un poco, como uno de verdad.

/**
 * Cuenta cada hilo que nace o muere. Sus puntas no cambian (desanclar uno hace otro), así que el
 * índice de hilos por papel del corcho solo se rehace cuando este número cambia.
 */
inline quint64 g_threadGeneration = 0;

/**
 * Un hilo como se ve, en valores: se pinta en cualquier hilo del procesador y a la vez en varios (`BoardTexture::Over`).
 * Un QPainterPath compartido no se puede: guarda sus medidas la primera vez que se las piden.
 */
struct ThreadLook {
    QPointF a, c, b; //!< la curva
    QVector<QLineF> twist; //!< las vueltas
    QColor color;
    bool selected = false, hover = false;

    QRectF bounds() const
    {
        const qreal left = std::min({ a.x(), b.x(), c.x() }), right = std::max({ a.x(), b.x(), c.x() });
        const qreal top = std::min({ a.y(), b.y(), c.y() }), bottom = std::max({ a.y(), b.y(), c.y() });
        return QRectF(left, top, right - left, bottom - top).adjusted(-14, -14, 14, 18);
    }
    /** Lo que se ve de él en _seen (unidades del corcho). */
    void paint(QPainter* _painter, const QRectF& _seen) const
    {
        const QRectF near = _seen.adjusted(-8, -8, 8, 8);
        if (!bounds().intersects(near)) {
            return;
        }
        QPainterPath path(a);
        path.quadTo(c, b);
        _painter->setRenderHint(QPainter::Antialiasing);
        _painter->setBrush(Qt::NoBrush);
        if (selected || hover) {
            // Sutil, como el de los papeles.
            QColor halo = kSelection;
            halo.setAlpha(selected ? 120 : 55);
            _painter->setPen(QPen(halo, 6.5, Qt::SolidLine, Qt::RoundCap));
            _painter->drawPath(path);
        }
        // Sombra teñida del café del corcho, no negra.
        _painter->setPen(QPen(shadowTint(80), 5.0, Qt::SolidLine, Qt::RoundCap));
        _painter->drawPath(path.translated(1.5, 3.5));
        // Hilo torcido: el cuerpo un poco más oscuro, las vueltas claras y su surco.
        const qreal lod = QStyleOptionGraphicsItem::levelOfDetailFromTransform(_painter->worldTransform()) / screenRatio;
        const bool light = color.lightness() > 200;
        _painter->setPen(QPen(light ? color.darker(118) : color.darker(135), 4.7, Qt::SolidLine, Qt::RoundCap));
        _painter->drawPath(path);
        if (lod > 0.3) {
            // Las vueltas: una franja clara inclinada y su surco oscuro, como un cordón de algodón. Solo las de aquí.
            QPainterPath turns;
            for (const QLineF& one : twist) {
                if (near.contains(one.p1())) {
                    turns.moveTo(one.p1());
                    turns.lineTo(one.p2());
                }
            }
            QColor ridge = light ? QColor(255, 255, 255) : color.lighter(165);
            _painter->setPen(QPen(ridge, 1.55, Qt::SolidLine, Qt::FlatCap));
            _painter->drawPath(turns);
            QColor groove = color.darker(light ? 150 : 230);
            groove.setAlpha(170);
            _painter->setPen(QPen(groove, 0.95, Qt::SolidLine, Qt::FlatCap));
            _painter->drawPath(turns.translated(1.25, 0.78));
        } else {
            _painter->setPen(QPen(color, 2.2, Qt::SolidLine, Qt::RoundCap));
            _painter->drawPath(path);
        }
    }
    qreal screenRatio = 1; //!< píxeles por punto de la ventana: en una franja el lienzo ya viene en píxeles
};

class CorkThread : public QGraphicsItem
{
public:
    CorkThread(CorkPage* _page, CorkNote* _from, CorkNote* _to, const QColor& _color)
        : m_page(_page)
        , m_from(_from)
        , m_to(_to)
        , m_color(_color.isValid() ? _color : CorkBoard::threadColors().first().first)
    {
        ++g_threadGeneration;
        setZValue(kThreadZ);
        setFlag(ItemIsSelectable, _to != nullptr);
        setAcceptHoverEvents(true);
        updateGeometry();
    }
    ~CorkThread() override { ++g_threadGeneration; }
    enum { Type = UserType + 2 };
    int type() const override { return Type; }

    CorkNote* from() const { return m_from; }
    CorkNote* to() const { return m_to; }
    QColor color() const { return m_color; }
    void setColor(const QColor& _color)
    {
        m_color = _color;
        update();
    }
    void setLooseEnd(const QPointF& _scenePos)
    {
        m_loose = _scenePos;
        updateGeometry();
    }
    CorkBoard::Thread current() const
    {
        return { m_from ? m_from->id() : QString(), m_to ? m_to->id() : QString(), m_color };
    }

    void updateGeometry()
    {
        if (scene()) {
            m_page->mapChanged(sceneBoundingRect());
        }
        prepareGeometryChange();
        const QPointF a = m_from ? m_from->pinScene() : QPointF();
        const QPointF b = m_to ? m_to->pinScene() : m_loose;
        const qreal length = QLineF(a, b).length();
        const qreal sag = qMin<qreal>(60, length * 0.07);
        const QPointF c = (a + b) / 2 + QPointF(0, sag * 2);
        QPainterPath path(a);
        path.quadTo(c, b);
        m_path = path;
        if (scene()) {
            m_page->mapChanged(path.boundingRect());
        }
        // La torsión del hilo: rayitas inclinadas a lo largo (cada 3,75 unidades), hechas una vez
        // por forma. Punto y tangente salen de la fórmula de la curva: pointAtPercent volvía a
        // medir el hilo entero por cada rayita, y arrastrar 200 papeles con hilos se trababa.
        m_twist.clear();
        m_curve = { a, c, b };
        const auto point = [&](qreal _t) { return (1 - _t) * (1 - _t) * a + 2 * (1 - _t) * _t * c + _t * _t * b; };
        qreal along16 = 0;
        QPointF previous = a;
        for (int i = 1; i <= 16; ++i) {
            const QPointF next = point(i / 16.0);
            along16 += QLineF(previous, next).length();
            previous = next;
        }
        const int marks = qMax(2, int(along16 / 3.75));
        for (int i = 1; i < marks; ++i) {
            const qreal t = qreal(i) / marks;
            const QPointF at = point(t);
            QPointF along = 2 * (1 - t) * (c - a) + 2 * t * (b - c);
            const qreal norm = std::hypot(along.x(), along.y());
            along = norm > 0 ? along / norm : QPointF(1, 0);
            const QPointF across(-along.y(), along.x());
            m_twist.append(QLineF(at - across * 1.95 - along * 1.25, at + across * 1.95 + along * 1.25));
        }
    }

    QRectF boundingRect() const override { return m_path.boundingRect().adjusted(-14, -14, 14, 18); }
    QPainterPath shape() const override
    {
        QPainterPathStroker stroker;
        stroker.setWidth(12);
        return stroker.createStroke(m_path);
    }
    void paint(QPainter* _painter, const QStyleOptionGraphicsItem* _option, QWidget*) override
    {
        if (m_page->coveredByMap() && !isSelected() && m_to) {
            return; // lo pinta el mapa (el que se está tendiendo, no)
        }
        if (m_page->threadsArePainted() && m_to && !m_page->renderingMap()) {
            return; // ya van con el fondo
        }
        look(1).paint(_painter, _option->exposedRect);
    }
    /** _ratio: cuántos píxeles del lienzo son un punto de la ventana, si el lienzo no lo dice. */
    ThreadLook look(qreal _ratio) const
    {
        ThreadLook one;
        one.a = m_curve[0];
        one.c = m_curve[1];
        one.b = m_curve[2];
        one.twist = m_twist;
        one.color = m_color;
        one.selected = isSelected();
        one.hover = m_hover;
        one.screenRatio = _ratio;
        return one;
    }

protected:
    void hoverEnterEvent(QGraphicsSceneHoverEvent*) override
    {
        m_hover = true;
        update();
    }
    void hoverLeaveEvent(QGraphicsSceneHoverEvent*) override
    {
        m_hover = false;
        update();
    }
    void mousePressEvent(QGraphicsSceneMouseEvent* _event) override
    {
        if (_event->button() != Qt::LeftButton || !m_to) {
            QGraphicsItem::mousePressEvent(_event);
            return;
        }
        // Un clic lo elige; arrastrar o mantener presionado lo desancla de la punta más cercana.
        m_pressScene = _event->scenePos();
        m_page->startHold(_event->scenePos(), [this](const QPointF& _at) {
            m_page->startRewire(this, _at);
            m_page->moveThread(_at);
        });
        QGraphicsItem::mousePressEvent(_event);
        _event->accept();
    }
    void mouseMoveEvent(QGraphicsSceneMouseEvent* _event) override
    {
        m_page->trackPress(_event->scenePos());
        if (!m_page->threading() && QLineF(_event->scenePos(), m_pressScene).length() > 4) {
            m_page->startRewire(this, _event->scenePos());
        }
        if (m_page->threading()) {
            m_page->moveThread(_event->scenePos());
        }
    }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* _event) override
    {
        m_page->releaseHold();
        if (m_page->threading()) {
            m_page->endThread(_event->scenePos());
            return;
        }
        QGraphicsItem::mouseReleaseEvent(_event);
    }
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* _event) override
    {
        // Elegirlo: sus colores aparecen en la barra de arriba.
        if (flags() & ItemIsSelectable) {
            scene()->clearSelection();
            setSelected(true);
        }
        _event->accept();
    }
    void contextMenuEvent(QGraphicsSceneContextMenuEvent* _event) override
    {
        scene()->clearSelection();
        setSelected(true);
        m_page->threadMenu(this, _event->screenPos());
        _event->accept();
    }

private:
    CorkPage* m_page;
    CorkNote* m_from;
    CorkNote* m_to;
    QColor m_color;
    QPointF m_loose;
    QPainterPath m_path;
    std::array<QPointF, 3> m_curve; //!< de chincheta a chincheta, con su panza
    QVector<QLineF> m_twist;
    QPointF m_pressScene;
    bool m_hover = false;
};

// ---------------------------------------------------------------------------------------------
// La vista: el corcho infinito, el zoom y el desplazamiento.

class CorkView : public BoardView
{
public:
    CorkView(CorkPage* _page, QGraphicsScene* _scene)
        : BoardView(_scene, _page)
        , m_page(_page)
    {
        setAcceptDrops(true);
        setFocusPolicy(Qt::StrongFocus);
        // Un corcho sin orillas a la vista.
        setSceneRect(-200000, -200000, 400000, 400000);
    }

    qreal minZoom() const override { return kMinZoom; }
    /**
     * El zoom máximo: el que pone la foto 4K del corcho entera de orilla a orilla de la vista
     * (el autor, 20-dic). Más cerca se pixelearía. Al menos 100 %.
     */
    qreal maxZoom() const override
    {
        const qreal tile = CorkTexture::instance().tileSize().width();
        return qMax<qreal>(1.0, viewport()->width() / qMax<qreal>(1.0, tile));
    }

    /** Pone el cursor que toca: a lo que se está moviendo, tendiendo o escribiendo, o a lo que hay debajo. */
    void showCursor()
    {
        const QPoint at = viewport()->mapFromGlobal(QCursor::pos());
        showCursor(at, QGuiApplication::keyboardModifiers());
    }
    void showCursor(const QPoint& _at, Qt::KeyboardModifiers _modifiers)
    {
        Qt::CursorShape shape = Qt::ArrowCursor;
        bool marking = false;
        const QPointF scenePos = mapToScene(_at);
        if (panning()) {
            shape = Qt::ClosedHandCursor;
        } else if (panReady()) {
            shape = Qt::OpenHandCursor;
        } else if (marqueeOn()) {
            shape = Qt::ArrowCursor;
        } else if (m_page->threading() || m_page->m_connectFrom) {
            // Con un hilo en la mano: la mano que señala, donde se puede clavar.
            CorkNote* from = m_page->threading() ? m_page->m_threadFrom : m_page->m_connectFrom;
            shape = m_page->noteAt(scenePos, from) ? Qt::PointingHandCursor : Qt::CrossCursor;
        } else {
            QGraphicsItem* item = scene()->mouseGrabberItem() ? scene()->mouseGrabberItem() : itemAt(_at);
            if (item && item->type() == QGraphicsTextItem::Type) {
                item = item->parentItem();
            }
            if (auto note = dynamic_cast<CorkNote*>(item)) {
                shape = note->cursorAt(note->mapFromScene(scenePos), _modifiers);
                marking = note->marksAt(note->mapFromScene(scenePos), _modifiers);
            } else if (dynamic_cast<CorkThread*>(item)) {
                shape = Qt::PointingHandCursor;
            }
        }
        if (marking) {
            if (m_markerShown != Marker::instance()->color()) {
                m_markerShown = Marker::instance()->color();
                viewport()->setCursor(Marker::instance()->cursor());
            }
            return;
        }
        if (std::exchange(m_markerShown, {}) != QString() || viewport()->cursor().shape() != shape) {
            viewport()->setCursor(shape);
        }
    }

protected:
    void zoomChanged() override { m_page->updateZoomLabel(); }
    void settledDown() override { m_page->viewSettled(); }

    void paintEvent(QPaintEvent* _event) override
    {
        BoardView::paintEvent(_event);
        m_page->setThreadsPainted(false); // vale solo para este cuadro
        m_page->frameDone();
    }

    void drawBackground(QPainter* _painter, const QRectF& _rect) override
    {
        _painter->save();
        _painter->setRenderHint(QPainter::Antialiasing, false);
        _painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        // Los hilos y los papeles van directo sobre el corcho: se pintan con él, entre núcleos. Uno por uno eran la
        // mitad de cada cuadro del pellizco (23-dic, el corcho de Faro: 25 hilos).
        const qreal ratio = viewport()->devicePixelRatioF();
        // Lejos, el mapa (un poco más cerca que su escala, para que al entrar no se vea borroso).
        // Con margen (21-dic): se entra al mapa por debajo de 1,15 veces su escala y se sale por
        // encima de 1,35; sin él, un pellizco que tiembla justo en el límite cambiaba de mapa a
        // papeles en cada cuadro y se veía parpadear.
        const qreal scale = zoom() * ratio;
        m_page->setMapShowing(scale < CorkPage::kMapScale * (m_page->mapShowing() ? 1.35 : 1.15));
        m_page->nextFrame();
        QVector<ThreadLook> threads;
        QVector<NoteFrame> papers;
        QVector<CorkNote*> taken;
        if (!m_page->mapShowing()) {
            // Los papeles, de atrás hacia adelante hasta el primero que no se pueda pintar así (lo elegido, que va encima): lo
            // que siga tiene que ir después de él, como siempre.
            bool open = true;
            const QTransform world = _painter->worldTransform();
            const qreal deviceScale = QStyleOptionGraphicsItem::levelOfDetailFromTransform(world) * ratio;
            open = world.type() <= QTransform::TxScale && !m_page->renderingMap() && !m_page->m_oneByOne;
            m_page->setGathering(open);
            for (auto item : scene()->items(_rect, Qt::IntersectsItemBoundingRect, Qt::AscendingOrder)) {
                if (item->type() == CorkThread::Type) {
                    if (const auto thread = static_cast<CorkThread*>(item); thread->to() && thread->isVisible() && thread->opacity() >= 1) {
                        threads.append(thread->look(ratio));
                    } else {
                        open = open && (!thread->isVisible() || thread->opacity() <= 0); // el que se está tendiendo va en su lugar
                    }
                } else if (item->type() == CorkNote::Type && open) {
                    auto note = static_cast<CorkNote*>(item);
                    if (!note->isPlain()) {
                        open = !note->isVisible() || note->opacity() <= 0;
                        continue;
                    }
                    papers.append(note->frame(deviceScale));
                    taken.append(note);
                } else if (!item->parentItem()) {
                    open = false;
                }
            }
            m_page->setGathering(false);
            m_page->bearAll();
            for (int i = 0; i < papers.size(); ++i) {
                if (taken.at(i)->isNewborn()) {
                    papers[i] = taken.at(i)->frame(deviceScale);
                }
                papers[i].pos = taken.at(i)->pos();
                papers[i].bounds = taken.at(i)->sceneBoundingRect();
                papers[i].chosen = taken.at(i)->isSelected();
            }
        }
        const QPainter::RenderHints hints = renderHints();
        const auto over = [&](QPainter* _on, const QRectF& _seen) {
            for (const auto& thread : threads) {
                thread.paint(_on, _seen);
            }
            const QTransform world = _on->worldTransform();
            const qreal deviceScale = QStyleOptionGraphicsItem::levelOfDetailFromTransform(world); // la franja ya viene en píxeles
            for (const auto& paper : papers) {
                if (paper.bounds.intersects(_seen)) {
                    _on->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform, false);
                    _on->setRenderHints(hints, true);
                    _on->setWorldTransform(QTransform::fromTranslate(paper.pos.x(), paper.pos.y()) * world);
                    paper.paint(_on, deviceScale, 1, 2 * ratio);
                    if (paper.chosen && paper.kind != NoteFrame::Kind::Nothing) {
                        paintOutline(_on, paper.paper, deviceScale / ratio);
                        if (paper.kind == NoteFrame::Kind::Look) {
                            paintGrip(_on, paper.paper);
                        }
                    }
                }
            }
            _on->setWorldTransform(world);
        };
        const bool painted = CorkTexture::instance().paint(_painter, _rect, zoom(), ratio, settled(), viewport(),
                                                           threads.isEmpty() && papers.isEmpty() ? BoardTexture::Over() : BoardTexture::Over(over));
        if (painted) {
            for (auto note : std::as_const(taken)) {
                note->setPainted(m_page->frame());
            }
        }
        if (m_page->mapShowing()) {
            m_page->paintMap(_painter, _rect, scale);
        }
        m_page->setThreadsPainted(painted);
        _painter->restore();
    }

    /** Los papeles que el área puede elegir (los hilos se van con ellos). */
    QVector<Target> marqueeTargets() override
    {
        m_targets.clear();
        QVector<Target> targets;
        for (auto item : scene()->items()) {
            if (item->type() == CorkNote::Type) {
                auto note = static_cast<CorkNote*>(item);
                m_targets.append(note);
                targets.append({ note->paper().translated(note->pos()), note->isSelected() });
            }
        }
        return targets;
    }
    void marqueeDone(const QVector<bool>& _chosen) override
    {
        // Todos de una vez, con un solo aviso: uno por papel rehacía la barra y recorría el corcho entero cada vez.
        {
            const QSignalBlocker quiet(scene());
            for (int i = 0; i < _chosen.size() && i < m_targets.size(); ++i) {
                m_targets.at(i)->setSelected(_chosen.at(i));
            }
        }
        m_targets.clear();
        emit scene()->selectionChanged();
        showCursor();
    }

    void mousePressEvent(QMouseEvent* _event) override
    {
        if (startsPan(_event)) {
            BoardView::mousePressEvent(_event);
            return;
        }
        QGraphicsItem* item = itemAt(_event->pos());
        if (item && item->type() == QGraphicsTextItem::Type) {
            item = item->parentItem();
        }
        if (!item && _event->button() == Qt::LeftButton) {
            m_page->cancelScheduledEdit();
            m_page->finishEditing();
            if (m_page->m_connectFrom) {
                m_page->m_connectFrom = nullptr;
            }
            // Arrastrar desde lo vacío elige un área, como en el escritorio (el autor, 22-dic).
            const bool add = _event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
            if (!add) {
                scene()->clearSelection();
            }
            startMarquee(_event->pos(), add);
            showCursor(_event->pos(), _event->modifiers());
            _event->accept();
            return;
        }
        QGraphicsView::mousePressEvent(_event);
        showCursor(_event->pos(), _event->modifiers());
    }
    void mouseMoveEvent(QMouseEvent* _event) override
    {
        BoardView::mouseMoveEvent(_event);
        showCursor(_event->pos(), _event->modifiers());
    }
    void mouseReleaseEvent(QMouseEvent* _event) override
    {
        BoardView::mouseReleaseEvent(_event);
        showCursor(_event->pos(), _event->modifiers());
    }
    void mouseDoubleClickEvent(QMouseEvent* _event) override
    {
        if (!itemAt(_event->pos()) && _event->button() == Qt::LeftButton) {
            // Doble clic en el corcho vacío: un post-it ahí mismo.
            const QSizeF size = CorkBoard::defaultSize(CorkBoard::Kind::PostIt);
            m_page->addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank,
                            mapToScene(_event->pos()) - QPointF(size.width() / 2, 20));
            _event->accept();
            return;
        }
        QGraphicsView::mouseDoubleClickEvent(_event);
        showCursor(_event->pos(), _event->modifiers());
    }
    void keyReleaseEvent(QKeyEvent* _event) override
    {
        BoardView::keyReleaseEvent(_event);
        if (_event->key() == Qt::Key_Alt || _event->key() == Qt::Key_Shift) {
            showCursor(viewport()->mapFromGlobal(QCursor::pos()), _event->modifiers());
        }
    }
    void keyPressEvent(QKeyEvent* _event) override
    {
        if (_event->key() == Qt::Key_Alt || _event->key() == Qt::Key_Shift) {
            // Con ⌥ se duplica: se ve sin esperar a mover el ratón.
            showCursor(viewport()->mapFromGlobal(QCursor::pos()), _event->modifiers());
        }
        if (m_page->editingText()) {
            QGraphicsView::keyPressEvent(_event);
            return;
        }
        switch (_event->key()) {
        case Qt::Key_Backspace:
        case Qt::Key_Delete:
            m_page->deleteSelection();
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter: {
            const auto notes = m_page->selectedNotes();
            if (notes.size() == 1) {
                m_page->startWriting(notes.first());
            }
            return;
        }
        case Qt::Key_Escape:
            if (marqueeOn()) {
                cancelMarquee();
                return;
            }
            if (m_page->m_cropping) {
                m_page->setCropping(m_page->m_cropping, false);
                return;
            }
            if (Marker::instance()->isOn()) {
                Marker::instance()->setOn(false); // Esc deja el marcatextos
                return;
            }
            scene()->clearSelection();
            m_page->m_connectFrom = nullptr;
            showCursor();
            return;
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Up:
        case Qt::Key_Down: {
            const qreal step = (_event->modifiers() & Qt::ShiftModifier) ? 20 : 2;
            const QPointF delta(_event->key() == Qt::Key_Left ? -step : _event->key() == Qt::Key_Right ? step : 0,
                                _event->key() == Qt::Key_Up ? -step : _event->key() == Qt::Key_Down ? step : 0);
            for (auto note : m_page->selectedNotes()) {
                note->moveBy(delta.x(), delta.y());
            }
            m_page->commit();
            return;
        }
        default:
            if (m_page->resumeWriting(_event)) {
                return;
            }
            break;
        }
        BoardView::keyPressEvent(_event);
    }
    void contextMenuEvent(QContextMenuEvent* _event) override
    {
        if (itemAt(_event->pos())) {
            QGraphicsView::contextMenuEvent(_event);
            return;
        }
        m_page->boardMenu(mapToScene(_event->pos()), _event->globalPos());
    }

    void dragEnterEvent(QDragEnterEvent* _event) override
    {
        if (_event->mimeData()->hasUrls() || _event->mimeData()->hasImage()
            || _event->mimeData()->hasText() || _event->mimeData()->hasFormat("application/x-aula-hoja")) {
            _event->acceptProposedAction();
        }
    }
    void dragMoveEvent(QDragMoveEvent* _event) override { _event->acceptProposedAction(); }
    void dropEvent(QDropEvent* _event) override
    {
        const QPointF at = mapToScene(_event->position().toPoint());
        const QMimeData* data = _event->mimeData();
        if (data->hasFormat("application/x-aula-hoja")) {
            // Una hoja desde el panel de documentos.
            const QStringList parts = QString::fromUtf8(data->data("application/x-aula-hoja")).split('\n');
            if (parts.size() == 2) {
                m_page->addPage(parts.at(0), parts.at(1).toInt(), at);
            }
            _event->acceptProposedAction();
            return;
        }
        QStringList images, pdfs;
        for (const QUrl& url : data->urls()) {
            if (url.isLocalFile() && isImageFile(url.toLocalFile())) {
                images.append(url.toLocalFile());
            } else if (url.isLocalFile() && ProjectFolder::isPdf(url.toLocalFile())) {
                pdfs.append(url.toLocalFile());
            }
        }
        if (!pdfs.isEmpty()) {
            m_page->pinPdfsSoon(pdfs, at);
        }
        if (!images.isEmpty()) {
            m_page->addPhotos(images, at);
        } else if (const QStringList videos = CorkPage::videosIn(data); !videos.isEmpty()) {
            m_page->addVideos(videos, at); // antes que la imagen: el navegador manda las dos cosas
        } else if (!pdfs.isEmpty()) {
            // (ya van en camino)
        } else if (data->hasImage()) {
            QString error;
            const QString file = m_page->m_file.addPhoto(qvariant_cast<QImage>(data->imageData()), &error);
            if (!file.isEmpty()) {
                m_page->addPhotos({ m_page->photoPath(file) }, at);
            }
        } else if (data->hasText()) {
            m_page->addText(data->text(), at);
        }
        _event->acceptProposedAction();
    }

    void resizeEvent(QResizeEvent* _event) override
    {
        QGraphicsView::resizeEvent(_event);
        if (zoom() > maxZoom()) {
            setZoomCentered(maxZoom());
        }
    }

    void scrollContentsBy(int _dx, int _dy) override
    {
        QGraphicsView::scrollContentsBy(_dx, _dy);
        m_page->placeToolbar();
    }

private:
    CorkPage* m_page;
    QString m_markerShown; //!< de qué color es el marcatextos que se ve como puntero
    QVector<CorkNote*> m_targets; //!< los del área que se está arrastrando
};

