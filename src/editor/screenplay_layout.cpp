#include "screenplay_layout.h"

#include "page_format.h"

#include <QElapsedTimer>
#include <QPainter>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextLayout>

#include <algorithm>

using Manuscript::Block;

namespace {

/** Un bloque que no se queda al pie: lo que le sigue va con él. */
bool keepsWithNext(Block _type)
{
    return _type == Block::SceneHeading || _type == Block::Character || _type == Block::Shot;
}

/** Los bloques que se pueden partir entre hojas (con dos renglones de cada lado). */
bool splittable(Block _type)
{
    return _type == Block::Action || _type == Block::Dialogue;
}

bool inDialogue(Block _type)
{
    return _type == Block::Dialogue || _type == Block::Parenthetical;
}

constexpr int kMinLinesEachSide = 2;
constexpr qreal kEpsilon = 0.01;

} // namespace

ScreenplayLayout::ScreenplayLayout(QTextDocument* _document)
    : QAbstractTextDocumentLayout(_document)
{
}

QString ScreenplayLayout::moreText()
{
    return QStringLiteral("(MÁS)");
}

QString ScreenplayLayout::continuedText(const QString& _character)
{
    const QString name = _character.trimmed().toUpper();
    return name.contains(QLatin1String("(CONT")) ? name : name + QStringLiteral(" (CONT.)");
}

qreal ScreenplayLayout::pageHeight() const
{
    return document()->pageSize().height();
}

qreal ScreenplayLayout::pageTop(int _page) const
{
    return _page * pageHeight() + document()->rootFrame()->frameFormat().topMargin();
}

qreal ScreenplayLayout::pageBottom(int _page) const
{
    return (_page + 1) * pageHeight() - document()->rootFrame()->frameFormat().bottomMargin();
}

void ScreenplayLayout::documentChanged(int _from, int _charsRemoved, int _charsAdded)
{
    Q_UNUSED(_charsRemoved)
    auto doc = document();
    QTextBlock block = doc->findBlock(_from);
    const QTextBlock last = doc->findBlock(std::max(0, _from + _charsAdded));
    if (!block.isValid()) {
        block = doc->begin();
    }
    for (; block.isValid(); block = block.next()) {
        block.clearLayout();
        if (block == last) {
            break;
        }
    }
    if (m_waiting) {
        m_shaped = 0;
        return;
    }
    relayout();
}

bool ScreenplayLayout::advance(qreal _ms)
{
    QElapsedTimer clock;
    clock.start();
    auto block = document()->findBlockByNumber(m_shaped);
    for (; block.isValid(); block = block.next()) {
        if (clock.nsecsElapsed() > _ms * 1e6) {
            return false;
        }
        layoutBlockText(block, Column::Normal); // los del diálogo dual se acomodan al terminar
        ++m_shaped;
    }
    return true;
}

void ScreenplayLayout::finish()
{
    if (m_waiting) {
        m_waiting = false;
        relayout();
    }
}

void ScreenplayLayout::layoutBlockText(const QTextBlock& _block, Column _column)
{
    const auto frame = document()->rootFrame()->frameFormat();
    const qreal column = document()->pageSize().width() - frame.leftMargin() - frame.rightMargin();
    const QTextBlockFormat format = _block.blockFormat();

    const bool dual = _column != Column::Normal;
    const qreal width = dual ? PageFormat::kDualColumn : column - format.leftMargin() - format.rightMargin();
    const qreal left = _column == Column::DualRight ? PageFormat::kDualRight : dual ? 0 : format.leftMargin();
    const qreal firstIndent = dual ? 0 : format.textIndent();
    QTextLayout* layout = _block.layout();
    if (layout->lineCount() > 0) {
        const QTextLine line = layout->lineAt(0);
        // Qt guarda las medidas en 1/64 de punto: 439,2 vuelve como 439,1875. Con menos margen que ese, los párrafos
        // de acción y los encabezados parecían cambiados siempre y cada tecla recomponía el guion entero.
        constexpr qreal kQtStep = 1.0 / 64;
        if (std::abs(line.width() - std::max<qreal>(1, width - firstIndent)) <= kQtStep
            && std::abs(line.position().x() - left - firstIndent) <= kQtStep) {
            return; // ya está
        }
        layout->clearLayout();
    }
    ++m_recomposed;
    QTextOption option = document()->defaultTextOption();
    const bool name = PageFormat::blockType(Manuscript::Kind::Screenplay, format) == Block::Character;
    option.setAlignment(!dual ? format.alignment() : name ? Qt::AlignHCenter : Qt::AlignLeft);
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout->setTextOption(option);

    layout->beginLayout();
    bool first = true;
    while (true) {
        QTextLine line = layout->createLine();
        if (!line.isValid()) {
            break;
        }
        const qreal indent = first ? firstIndent : 0;
        line.setLineWidth(std::max<qreal>(1, width - indent));
        line.setPosition(QPointF(left + indent, 0));
        first = false;
    }
    layout->endLayout();
}

QTextBlock ScreenplayLayout::dialogueCharacter(int _index) const
{
    if (_index <= 0 || _index >= m_items.size() || !inDialogue(m_items.at(_index).type)) {
        return {};
    }
    // Hacia atrás por el mismo diálogo hasta su personaje.
    for (int i = _index - 1; i >= 0; --i) {
        const Block type = m_items.at(i).type;
        if (type == Block::Character) {
            return m_items.at(i).block;
        }
        if (!inDialogue(type)) {
            return {};
        }
    }
    return {};
}

int ScreenplayLayout::firstItemOf(int _index) const
{
    return _index - m_items.at(_index).line;
}

int ScreenplayLayout::chooseBreak(int _index, int _pageFirst) const
{
    int candidate = _index;
    while (candidate > _pageFirst) {
        const Item& item = m_items.at(candidate);
        if (item.pairStart >= 0 && candidate > item.pairStart) {
            candidate = item.pairStart; // un diálogo dual no se parte
            continue;
        }
        if (item.line > 0) {
            // Dentro de un bloque.
            if (!splittable(item.type) || item.line < kMinLinesEachSide) {
                candidate = firstItemOf(candidate);
                continue;
            }
            const int after = item.lineCount - item.line;
            if (after < kMinLinesEachSide) {
                const int moved = item.line - (kMinLinesEachSide - after);
                candidate = moved >= kMinLinesEachSide ? firstItemOf(candidate) + moved
                                                       : firstItemOf(candidate);
                continue;
            }
            return candidate;
        }
        // Antes de un bloque.
        const Item& previous = m_items.at(candidate - 1);
        if (item.type == Block::Transition) {
            // La transición no abre hoja sola: se lleva el final de lo anterior.
            const int start = firstItemOf(candidate - 1);
            candidate = splittable(previous.type) && previous.lineCount >= 2 * kMinLinesEachSide
                ? start + previous.lineCount - kMinLinesEachSide
                : start;
            continue;
        }
        if (keepsWithNext(previous.type)
            || (previous.type == Block::Parenthetical && item.type == Block::Dialogue)) {
            candidate = firstItemOf(candidate - 1);
            continue;
        }
        return candidate;
    }
    return _index; // no hay mejor corte en esta hoja: se corta donde no cupo
}

void ScreenplayLayout::relayout()
{
    auto doc = document();
    const auto frame = doc->rootFrame()->frameFormat();
    m_recomposed = 0;

    // 1. Cada párrafo, acomodado al ancho de su columna (solo los que cambiaron) y en renglones.
    m_items.clear();
    m_pairs.clear();
    m_tallestPair = 0;
    QVector<Block> types;
    QVector<bool> duals;
    bool anyDual = false;
    for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        const QTextBlockFormat format = block.blockFormat();
        types.append(PageFormat::blockType(Manuscript::Kind::Screenplay, format));
        duals.append(format.boolProperty(PageFormat::kDualProperty));
        anyDual = anyDual || duals.last();
    }
    QVector<Manuscript::DualPair> pairs;
    if (anyDual) {
        // Una pareja más alta que la hoja no se puede componer lado a lado: va una debajo de otra.
        for (const auto& pair : Manuscript::dualPairs(types, duals)) {
            const auto height = [&](int _from, int _to, Column _column) {
                qreal total = 0;
                for (int i = _from; i < _to; ++i) {
                    const auto block = doc->findBlockByNumber(i);
                    layoutBlockText(block, _column);
                    total += block.layout()->lineCount() * block.blockFormat().lineHeight();
                }
                return total;
            };
            if (std::max(height(pair.left, pair.right, Column::DualLeft), height(pair.right, pair.end, Column::DualRight))
                <= pageBottom(0) - pageTop(0)) {
                pairs.append(pair);
            }
        }
    }
    int nextPair = 0;
    int number = -1;
    for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        ++number;
        while (nextPair < pairs.size() && number >= pairs.at(nextPair).end) {
            ++nextPair;
        }
        const Manuscript::DualPair* pair
            = nextPair < pairs.size() && number >= pairs.at(nextPair).left ? &pairs.at(nextPair) : nullptr;
        layoutBlockText(block, !pair ? Column::Normal : number < pair->right ? Column::DualLeft : Column::DualRight);
        QTextLayout* layout = block.layout();
        if (pair && number == pair->left) {
            m_pairs.append({ int(m_items.size()), 0, 0, 0, 0 });
        } else if (pair && number == pair->right) {
            m_pairs.last().right = int(m_items.size());
        }
        const QTextBlockFormat format = block.blockFormat();
        const Block type = PageFormat::blockType(Manuscript::Kind::Screenplay, format);
        const int lines = layout->lineCount();
        for (int i = 0; i < lines; ++i) {
            const QTextLine line = layout->lineAt(i);
            Item item;
            item.block = block;
            item.line = i;
            item.lineCount = lines;
            item.type = type;
            item.space = i == 0 ? format.topMargin() : 0;
            if (format.lineHeightType() == QTextBlockFormat::FixedHeight) {
                item.height = format.lineHeight();
                item.adjust = line.ascent() + std::max<qreal>(line.leading(), 0)
                    - item.height * 4 / 5;
            } else if (format.lineHeightType() == QTextBlockFormat::ProportionalHeight) {
                item.height = line.height() * format.lineHeight() / 100.0;
            } else {
                item.height = line.height();
            }
            item.pairStart = pair ? m_pairs.last().left : -1;
            m_items.append(item);
        }
        if (pair && number == pair->end - 1) {
            m_pairs.last().end = int(m_items.size());
        }
    }
    for (auto& pair : m_pairs) {
        const auto height = [this](int _from, int _to) {
            qreal total = 0;
            for (int i = _from; i < _to; ++i) {
                total += m_items.at(i).height;
            }
            return total;
        };
        pair.height = std::max(height(pair.left, pair.right), height(pair.right, pair.end));
        m_tallestPair = std::max(m_tallestPair, pair.height);
    }

    // 2. En hojas, con las reglas de corte.
    m_marks.clear();
    int page = 0;
    int pageFirst = 0;
    qreal y = pageTop(0);
    bool atTop = true;
    const auto pairAt = [this](int _item) -> Pair* {
        const auto it = std::lower_bound(m_pairs.begin(), m_pairs.end(), _item,
                                         [](const Pair& _pair, int _at) { return _pair.left < _at; });
        return it != m_pairs.end() && it->left == _item ? &*it : nullptr;
    };
    for (int i = 0; i < m_items.size();) {
        Item& item = m_items[i];
        const qreal space = atTop ? 0 : item.space;
        Pair* pair = item.pairStart == i ? pairAt(i) : nullptr;
        if (!atTop && y + space + (pair ? pair->height : item.height) > pageBottom(page) + kEpsilon) {
            int next = chooseBreak(i, pageFirst);
            // Un diálogo partido lleva (MÁS) al pie, en el renglón que sigue al último (en Final Draft cae
            // fuera de la caja del texto; el autor, 22-dic): solo tiene que caber en ese.
            QTextBlock character = dialogueCharacter(next);
            int tries = 0;
            while (character.isValid() && next > pageFirst && tries++ < 8) {
                const Item& last = m_items.at(next - 1);
                if (last.top + last.height <= pageBottom(page) + kEpsilon) {
                    break;
                }
                next = chooseBreak(next - 1, pageFirst);
                character = dialogueCharacter(next);
            }
            if (next <= pageFirst) {
                next = i;
                character = {};
            }
            if (character.isValid()) {
                const Item& last = m_items.at(next - 1);
                const auto characterFormat = character.blockFormat();
                const qreal x = frame.leftMargin() + characterFormat.leftMargin();
                const QTextLine nameLine = character.layout()->lineAt(0);
                const qreal lineHeight = characterFormat.lineHeight();
                const qreal ascent = lineHeight * 4 / 5 - std::max<qreal>(nameLine.leading(), 0);
                const QTextCharFormat charFormat = character.charFormat();
                m_marks.append({ page, QPointF(x, last.top + last.height + ascent), moreText(),
                                 charFormat });
                ++page;
                y = pageTop(page);
                m_marks.append({ page, QPointF(x, y + ascent), continuedText(character.text()),
                                 charFormat });
                y += lineHeight;
            } else {
                ++page;
                y = pageTop(page);
            }
            pageFirst = next;
            atTop = true;
            i = next;
            continue;
        }
        if (pair) {
            pair->top = y + space;
            for (const auto& [from, to] : { std::pair(pair->left, pair->right), std::pair(pair->right, pair->end) }) {
                qreal top = pair->top;
                for (int k = from; k < to; ++k) {
                    m_items[k].top = top;
                    m_items[k].page = page;
                    top += m_items.at(k).height;
                }
            }
            y = pair->top + pair->height;
            atTop = false;
            i = pair->end;
            continue;
        }
        item.top = y + space;
        item.page = page;
        y = item.top + item.height;
        atTop = false;
        ++i;
    }
    m_pageCount = std::max(1, page + 1);

    // 3. Las posiciones de cada renglón, relativas a su bloque.
    for (int i = 0; i < m_items.size(); ++i) {
        const Item& item = m_items.at(i);
        QTextLayout* layout = item.block.layout();
        if (item.line == 0) {
            layout->setPosition(QPointF(frame.leftMargin(), item.top));
        }
        QTextLine line = layout->lineAt(item.line);
        line.setPosition(
            QPointF(line.position().x(), item.top - layout->position().y() - item.adjust));
    }

    const QSizeF size(doc->pageSize().width(), m_pageCount * pageHeight());
    const bool sizeChanged = size != m_size;
    m_size = size;
    if (sizeChanged) {
        emit documentSizeChanged(size);
        emit pageCountChanged(m_pageCount);
    }
    emit update();
}

QVector<ScreenplayLayout::Mark> ScreenplayLayout::marks() const
{
    return m_marks;
}

void ScreenplayLayout::draw(QPainter* _painter, const PaintContext& _context)
{
    const QRectF clip = _context.clip.isValid() ? _context.clip : QRectF(QPointF(), m_size);
    const int cursorWidth = property("cursorWidth").isValid() ? property("cursorWidth").toInt() : 1;
    _painter->save();
    _painter->setPen(_context.palette.color(QPalette::Text));
    int nextItem = 0; // los renglones de m_items van en el orden del documento
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        QTextLayout* layout = block.layout();
        if (!layout || layout->lineCount() == 0) {
            continue;
        }
        nextItem += layout->lineCount();
        const QRectF rect = blockBoundingRect(block).adjusted(0, -24, 0, 24);
        if (rect.bottom() < clip.top()) {
            continue;
        }
        if (rect.top() > clip.bottom()) {
            if (rect.top() > clip.bottom() + m_tallestPair) {
                break;
            }
            continue; // la columna derecha de un diálogo dual empieza más arriba que el final de la izquierda
        }
        const int position = block.position();
        const int length = block.length();
        const int firstItem = nextItem - layout->lineCount();
        layout->draw(_painter, QPointF(), {}, clip);

        // La selección se pinta aquí y no con QTextLayout::draw: los renglones del guion van más
        // juntos que el alto de su letra, las cajas de dos renglones se enciman y Qt, al separar
        // lo seleccionado de lo demás, dejaba texto sin pintar (parecía borrado).
        for (const auto& selection : _context.selections) {
            const int start = selection.cursor.selectionStart() - position;
            const int end = selection.cursor.selectionEnd() - position;
            for (int i = 0; i < layout->lineCount() && firstItem + i < m_items.size(); ++i) {
                const QTextLine line = layout->lineAt(i);
                const int from = std::max(start, line.textStart());
                const int to = std::min(end, line.textStart() + line.textLength());
                if (from >= to) {
                    continue;
                }
                const Item& item = m_items.at(firstItem + i);
                const qreal limit = line.naturalTextRect().right();
                const qreal left = std::min(limit, line.cursorToX(from));
                const qreal right = std::min(limit, line.cursorToX(to));
                const QRectF box(layout->position().x() + left, item.top, right - left, item.height);
                if (box.isEmpty() || !box.intersects(clip)) {
                    continue;
                }
                _painter->save();
                _painter->setClipRect(box, Qt::IntersectClip);
                _painter->fillRect(box, selection.format.background());
                _painter->setPen(selection.format.foreground().color());
                line.draw(_painter, layout->position());
                _painter->restore();
            }
        }

        const int cursor = _context.cursorPosition;
        if ((cursor >= position && cursor < position + length)
            || (cursor < -1 && !layout->preeditAreaText().isEmpty()
                && block.contains(layout->preeditAreaPosition()))) {
            const int inBlock = cursor < -1 ? layout->preeditAreaPosition() - (cursor + 2)
                                            : cursor - position;
            layout->drawCursor(_painter, QPointF(), inBlock, cursorWidth);
        }
    }

    // (MÁS) y (CONT.): solo pintados.
    for (const auto& mark : std::as_const(m_marks)) {
        if (mark.baseline.y() < clip.top() - 24 || mark.baseline.y() > clip.bottom() + 24) {
            continue;
        }
        QFont font = mark.format.font();
        _painter->setFont(font);
        _painter->drawText(mark.baseline, mark.text);
    }
    _painter->restore();
}

int ScreenplayLayout::hitTest(const QPointF& _point, Qt::HitTestAccuracy _accuracy) const
{
    if (m_items.isEmpty()) {
        return -1;
    }
    // El renglón que contiene la altura del punto; si cae en un hueco, el anterior más cercano.
    const auto above = [](qreal _y, const Item& _item) { return _y < _item.top; };
    auto from = m_items.begin(), to = m_items.end();
    const qreal frameLeft = document()->rootFrame()->frameFormat().leftMargin();
    for (const auto& pair : m_pairs) {
        // En un diálogo dual, la columna donde cae el punto.
        if (_point.y() >= pair.top && _point.y() < pair.top + pair.height) {
            const bool right = _point.x() > frameLeft + (PageFormat::kDualColumn + PageFormat::kDualRight) / 2;
            from = m_items.begin() + (right ? pair.right : pair.left);
            to = m_items.begin() + (right ? pair.end : pair.right);
            break;
        }
        if (pair.top > _point.y()) {
            break;
        }
    }
    const auto after = std::upper_bound(from, to, _point.y(), above);
    const Item& item = after == from ? *from : *(after - 1);
    QTextLayout* layout = item.block.layout();
    const QTextLine line = layout->lineAt(item.line);
    if (_accuracy == Qt::ExactHit) {
        const QRectF box(layout->position().x() + line.x(), item.top, line.naturalTextWidth(),
                         item.height);
        if (!box.contains(_point)) {
            return -1;
        }
    }
    const int inBlock = line.xToCursor(_point.x() - layout->position().x());
    return item.block.position() + inBlock;
}

int ScreenplayLayout::pageCount() const
{
    return m_pageCount;
}

QSizeF ScreenplayLayout::documentSize() const
{
    return m_size;
}

QRectF ScreenplayLayout::frameBoundingRect(QTextFrame* _frame) const
{
    Q_UNUSED(_frame)
    return QRectF(QPointF(), m_size);
}

QRectF ScreenplayLayout::blockBoundingRect(const QTextBlock& _block) const
{
    if (!_block.isValid() || !_block.layout()) {
        return {};
    }
    const QTextLayout* layout = _block.layout();
    QRectF rect = layout->boundingRect();
    rect.moveTopLeft(layout->position());
    return rect;
}
