#include "page_view.h"
#include "theme/turns.h"

#include "links.h"
#include "marker.h"
#include "pdf_pages.h"
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QRegularExpression>
#include "storage/project_folder.h"

#include "page_format.h"
#include "emphasis.h"
#include "screenplay_layout.h"
#include "proofing.h"
#include "document/punctuation.h"
#include "theme/desk.h"
#include "theme/theme.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QClipboard>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QPointer>
#include <QGraphicsSceneContextMenuEvent>
#include <QGraphicsSceneDragDropEvent>
#include <QGraphicsSceneHoverEvent>
#include <QMenu>
#include <QPainterPath>
#include <QToolTip>
#include <QKeyEvent>
#include <QMimeData>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyleOptionGraphicsItem>
#include <QSettings>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTextFrame>
#include <QTextLayout>
#include <QTimer>
#include <QWheelEvent>

#include <array>

using Manuscript::Block;
using Manuscript::Kind;

namespace {
constexpr qreal kPageGap = 28.0;    // espacio entre hojas, en puntos
constexpr qreal kSidePadding = 48.0;
constexpr qreal kCachedLetter = 60; //!< más grande que esto (en píxeles), Qt traza cada letra en cada cuadro
constexpr qreal kMinZoom = 0.25;
constexpr qreal kMaxZoom = 5.0;
constexpr auto kZoomKey = "editor/zoom";

const QColor kPaper("#FDFBD4");
const QColor kInk("#1a1a17");
constexpr int kTypingPauseMs = 1200;

/** Lo revisado de un párrafo; se rehace cuando cambia su texto, su tipo o los ajustes. */
class ProofData : public QTextBlockUserData
{
public:
    QString text;
    int type = -1;
    int generation = -1;
    QVector<TextIssue> issues;
};

/** Lo copiado entre hojas de Aula: los párrafos con su tipo y su énfasis. */
constexpr auto kBlocksMimeType = "application/x-aula122-bloques";
/** Cada cuánto corta ⌘Z lo escrito de corrido: al empezar una palabra pasadas estas letras, o
 *  tras una pausa. */
constexpr int kUndoGroupLength = 30;
constexpr int kUndoPauseMs = 3000;
/** Cuántas hojas se guardan con su historial al cambiar de documento. */
constexpr int kKeptWriters = 40;

bool isOpeningContext(QChar _c)
{
    return _c.isSpace() || QStringLiteral("([{¿¡—–-«“").contains(_c);
}
} // namespace

// ---- WriterItem -------------------------------------------------------------------------------

WriterItem::WriterItem(Kind _kind, const QString& _fontFamily)
    : m_kind(_kind)
    , m_fontFamily(_fontFamily)
{
    setTextInteractionFlags(Qt::TextEditorInteraction);
    setDefaultTextColor(kInk);
    setAcceptDrops(true);
    setAcceptHoverEvents(true);
    setFlag(QGraphicsItem::ItemIsFocusable);
    m_pause = new QTimer(this);
    m_pause->setSingleShot(true);
    m_pause->setInterval(kTypingPauseMs + 50);
    connect(m_pause, &QTimer::timeout, this, [this] { update(); });
    connect(this, &WriterItem::cursorMoved, this, &WriterItem::refreshCursorArea);
    new Links::Painter(document(), &Links::onPaper);
}

WriterItem::~WriterItem()
{
    delete m_suggestions; // ventana propia, sin padre
}

void WriterItem::hideSuggestions()
{
    if (m_suggestions) {
        m_suggestions->hide();
    }
}

void WriterItem::updateSuggestions()
{
    if (m_kind != Kind::Screenplay || !hasFocus()) {
        hideSuggestions();
        return;
    }
    const auto cursor = textCursor();
    if (cursor.hasSelection() || currentBlockType() != Block::Character) {
        hideSuggestions();
        return;
    }
    const QTextBlock block = cursor.block();
    const QString text = block.text();
    const int at = cursor.position() - block.position();
    const QString after = text.mid(at).trimmed();
    if (!after.isEmpty() && after != QLatin1String(")")) {
        hideSuggestions(); // solo al final del renglón
        return;
    }
    const QString before = text.left(at);
    const int open = before.lastIndexOf('(');
    const bool extension = open >= 0 && before.indexOf(')', open) < 0;
    if (!extension && (open >= 0 || before.trimmed().isEmpty())) {
        hideSuggestions();
        return;
    }

    // Lo que ya se usa en el guion: cada nombre tantas veces como habla, y sus extensiones.
    static const QRegularExpression parenthesis(R"(\(([^)]*)\))");
    QStringList usedNames;
    QStringList usedExtensions;
    for (QTextBlock other = document()->begin(); other.isValid(); other = other.next()) {
        if (other == block
            || PageFormat::blockType(m_kind, other.blockFormat()) != Block::Character) {
            continue;
        }
        const QString cue = other.text().simplified();
        if (extension) {
            for (auto it = parenthesis.globalMatch(cue); it.hasNext();) {
                usedExtensions.append(it.next().captured(1).trimmed().toUpper());
            }
        } else {
            usedNames.append(ProjectFolder::characterName(cue));
        }
    }
    const QStringList items = extension
        ? Suggestions::extensions(usedExtensions, before.mid(open + 1))
        : Suggestions::names(usedNames, m_aids.characters, before.trimmed());
    if (items.isEmpty() || !scene() || scene()->views().isEmpty()) {
        hideSuggestions();
        return;
    }

    if (!m_suggestions) {
        m_suggestions = new Suggestions::Popup;
        connect(m_suggestions, &Suggestions::Popup::chosen, this,
                [this](const QString& _text) { acceptSuggestion(_text); });
    }
    m_suggestingExtension = extension;
    // Bajo el renglón, donde empieza lo que se completa (el nombre o el paréntesis).
    const int anchor = extension ? open : 0;
    QPointF point = document()->documentLayout()->blockBoundingRect(block).topLeft();
    if (auto layout = block.layout(); layout && layout->lineCount() > 0) {
        const QTextLine line = layout->lineForTextPosition(qMin(anchor, text.size()));
        if (line.isValid()) {
            point += QPointF(line.cursorToX(anchor), line.y() + line.height());
        }
    }
    auto view = scene()->views().constFirst();
    const QPoint global
        = view->viewport()->mapToGlobal(view->mapFromScene(mapToScene(point)) + QPoint(-8, 4));
    m_suggestions->showItems(items, global, Theme::font(Theme::FontRole::Body1), view->window());
}

void WriterItem::acceptSuggestion(const QString& _text)
{
    auto cursor = textCursor();
    const QTextBlock block = cursor.block();
    const QString before = block.text().left(cursor.position() - block.position());
    cursor.beginEditBlock();
    if (m_suggestingExtension) {
        cursor.setPosition(block.position() + before.lastIndexOf('(') + 1);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        cursor.insertText(_text + ')');
    } else {
        cursor.setPosition(block.position());
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        cursor.insertText(_text);
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
    hideSuggestions();
    emit cursorMoved();
}

void WriterItem::focusOutEvent(QFocusEvent* _event)
{
    hideSuggestions();
    QGraphicsTextItem::focusOutEvent(_event);
}

void WriterItem::setAids(const WritingAids& _aids)
{
    m_aids = _aids;
    ++m_aidsGeneration;
    update();
}

const WritingAids& WriterItem::aids() const
{
    return m_aids;
}

QVector<TextIssue> WriterItem::issuesFor(const QTextBlock& _block)
{
    if (!_block.isValid()) {
        return {};
    }
    const Block type = PageFormat::blockType(m_kind, _block.blockFormat());
    const int generation = m_aidsGeneration * 100000 + Spelling::instance().generation();
    QTextBlock block = _block;
    auto data = static_cast<ProofData*>(block.userData());
    const QString text = block.text();
    if (data && data->text == text && data->type == int(type) && data->generation == generation) {
        return data->issues;
    }
    if (!data) {
        data = new ProofData;
        block.setUserData(data);
    }
    data->text = text;
    data->type = int(type);
    data->generation = generation;
    data->issues.clear();

    // En el guion, encabezados, personajes y transiciones no se revisan: son mayúsculas,
    // abreviaturas y nombres propios.
    const bool proofable = !(type == Block::SceneHeading || type == Block::Character
                             || type == Block::Transition || type == Block::Shot
                             || type == Block::TitleMain);
    if (!proofable || text.trimmed().isEmpty()) {
        return data->issues;
    }
    if (m_aids.spelling) {
        data->issues += Spelling::instance().check(text, m_aids.knownWords, m_aids.skipUppercase);
    }
    if (m_aids.punctuation) {
        Punctuation::Options options;
        options.sentenceStart = type == Block::Action || type == Block::Dialogue
            || type == Block::Paragraph;
        options.repeatedWords = type != Block::Dialogue;
        auto found = Punctuation::check(text, options);
        for (const auto& issue : std::as_const(found)) {
            if (!m_ignoredPunctuation.contains(ignoreKey(block, issue))) {
                data->issues.append(issue);
            }
        }
    }
    std::stable_sort(data->issues.begin(), data->issues.end(),
                     [](const TextIssue& _a, const TextIssue& _b) { return _a.start < _b.start; });
    return data->issues;
}

int WriterItem::issueCount()
{
    int count = 0;
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        count += int(issuesFor(block).size());
    }
    return count;
}

QString WriterItem::ignoreKey(const QTextBlock& _block, const TextIssue& _issue) const
{
    const QString text = _block.text();
    return _issue.message + "|" + text.mid(std::max(0, _issue.start - 12), _issue.length + 24);
}

void WriterItem::paintIssues(QPainter* _painter, const QRectF& _exposed)
{
    if (!m_aids.spelling && !m_aids.punctuation) {
        return;
    }
    auto layout = document()->documentLayout();
    const auto cursor = textCursor();
    const bool typing = m_typing.isValid() && m_typing.elapsed() < kTypingPauseMs;
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        const QRectF rect = layout->blockBoundingRect(block);
        if (rect.bottom() < _exposed.top()) {
            continue;
        }
        if (rect.top() > _exposed.bottom()) {
            if (m_kind != Kind::Screenplay || rect.top() > _exposed.bottom() + PageFormat::pageSize().height()) {
                break;
            }
            continue; // la otra columna de un diálogo dual puede empezar más arriba
        }
        const auto issues = issuesFor(block);
        if (issues.isEmpty() || !block.layout()) {
            continue;
        }
        const bool current = block == cursor.block();
        const int caret = cursor.position() - block.position();
        for (const auto& issue : Proofing::marks(block.text(), issues)) {
            const int end = issue.start + std::max(1, issue.length);
            if (current) {
                // Lo que se está escribiendo no se marca: la palabra bajo el cursor nunca, y
                // la puntuación del párrafo hasta que se hace una pausa.
                if (issue.kind == TextIssue::Kind::Spelling && caret >= issue.start && caret <= end) {
                    continue;
                }
                if (issue.kind == TextIssue::Kind::Punctuation && typing) {
                    continue;
                }
            }
            auto textLayout = block.layout();
            for (int i = 0; i < textLayout->lineCount(); ++i) {
                const QTextLine line = textLayout->lineAt(i);
                const int from = std::max(issue.start, line.textStart());
                const int to = std::min(end, line.textStart() + line.textLength());
                if (from >= to) {
                    continue;
                }
                const QPointF origin = textLayout->position();
                const qreal y = origin.y() + line.y() + line.ascent() + 2.2;
                Proofing::drawWave(_painter, origin.x() + line.cursorToX(from),
                                   origin.x() + line.cursorToX(to), y,
                                   Proofing::colorFor(issue.kind));
            }
        }
    }
}

QRectF WriterItem::textColumn() const
{
    const auto frame = document()->rootFrame()->frameFormat();
    const qreal width = document()->textWidth() > 0 ? document()->textWidth()
                                                     : document()->size().width();
    return QRectF(frame.leftMargin() - 6, 0, width - frame.leftMargin() - frame.rightMargin() + 12,
                  document()->size().height());
}

QVector<TextIssue> WriterItem::issuesAt(const QPointF& _point, QTextBlock* _block)
{
    auto layout = document()->documentLayout();
    // La onda va debajo de la letra y los renglones del guion van pegados: un clic en ella caía en el renglón (o en el
    // párrafo) de abajo y el menú salía sin sugerencias. Se prueba ahí y un poco más arriba.
    for (const qreal up : { 0.0, 4.0 }) {
        const QPointF point = _point - QPointF(0, up);
        const int position = layout->hitTest(point, Qt::FuzzyHit);
        const QTextBlock block = position < 0 ? QTextBlock() : document()->findBlock(position);
        if (!block.isValid() || !layout->blockBoundingRect(block).adjusted(0, -1, 0, 5).contains(point)) {
            continue;
        }
        const auto found = Proofing::issuesAt(block.text(), issuesFor(block), position - block.position());
        if (!found.isEmpty()) {
            *_block = block;
            return found;
        }
    }
    return {};
}

void WriterItem::hoverMoveEvent(QGraphicsSceneHoverEvent* _event)
{
    QTextBlock block;
    if (const auto found = issuesAt(_event->pos(), &block); !found.isEmpty()) {
        QToolTip::showText(_event->screenPos(), Proofing::tooltip(found.first()));
    } else {
        QToolTip::hideText();
    }
    QGraphicsTextItem::hoverMoveEvent(_event);
}

void WriterItem::contextMenuEvent(QGraphicsSceneContextMenuEvent* _event)
{
    QTextBlock block;
    const auto found = issuesAt(_event->pos(), &block);
    if (found.isEmpty()) {
        // El menú de siempre, armado aquí: el de Qt trae iconos y renglones que no van.
        QMenu menu;
        addEditActions(&menu);
        // Lo subrayado que hay ahí se quita entero.
        const int at = document()->documentLayout()->hitTest(_event->pos(), Qt::ExactHit);
        const QTextBlock under = document()->findBlock(std::max(0, at));
        const auto all = at < 0 ? QVector<Mark>() : marks();
        for (const Mark& mark : all) {
            const int from = under.position() + mark.start;
            if (mark.page == under.blockNumber() && at >= from && at <= from + mark.length) {
                menu.addAction(tr("Quitar el subrayado"), this, [this, from, mark] { highlight(from, from + mark.length, 0); });
                break;
            }
        }
        menu.exec(_event->screenPos());
        return;
    }
    auto replace = [this, block](const TextIssue& issue, const QString& _text) {
        // La hoja se queda donde está: corregir una palabra no mueve la vista (ni la lleva al
        // cursor, que puede estar en otra parte del guion).
        QList<QPair<QPointer<QScrollBar>, int>> keep;
        if (scene()) {
            for (auto view : scene()->views()) {
                keep.append({ view->verticalScrollBar(), view->verticalScrollBar()->value() });
                keep.append({ view->horizontalScrollBar(), view->horizontalScrollBar()->value() });
            }
        }
        QTextCursor cursor(document());
        cursor.setPosition(block.position() + issue.replaceStart());
        cursor.setPosition(block.position() + issue.replaceStart() + issue.replaceLength(),
                           QTextCursor::KeepAnchor);
        QTextCursor letter(document());
        letter.setPosition(std::min(cursor.selectionStart() + 1, cursor.selectionEnd()));
        cursor.insertText(_text, letter.charFormat()); // la corregida sigue en itálica si lo estaba
        auto restore = [keep] {
            for (const auto& [bar, value] : keep) {
                if (bar) {
                    bar->setValue(value);
                }
            }
        };
        restore();
        // Lo que se reacomoda después (la paginación) tampoco la mueve.
        QTimer::singleShot(0, restore);
        QTimer::singleShot(50, restore);
    };

    QMenu menu;
    Proofing::fillMenu(&menu, block.text(), found, replace,
                       [this, block](const TextIssue& issue) {
                           m_ignoredPunctuation.insert(ignoreKey(block, issue));
                           ++m_aidsGeneration;
                       },
                       [this] { update(); });
    menu.addSeparator();
    addEditActions(&menu);
    menu.exec(_event->screenPos());
}

void WriterItem::addEditActions(QMenu* _menu)
{
    auto doc = document();
    const bool selection = textCursor().hasSelection();
    _menu->addAction(tr("Deshacer"), this, &WriterItem::undo)
        ->setEnabled(doc->isUndoAvailable());
    _menu->addAction(tr("Rehacer"), this, &WriterItem::redo)
        ->setEnabled(doc->isRedoAvailable());
    _menu->addSeparator();
    _menu->addAction(tr("Cortar"), this, &WriterItem::cut)->setEnabled(selection);
    _menu->addAction(tr("Copiar"), this, &WriterItem::copy)->setEnabled(selection);
    _menu->addAction(tr("Pegar"), this, &WriterItem::paste)
        ->setEnabled(!QApplication::clipboard()->text().isEmpty());
    if (const Dual dual = dualAtSelection(); dual.block >= 0) {
        _menu->addSeparator();
        _menu->addAction(dual.on ? tr("Quitar el diálogo dual") : tr("Diálogo dual"), this, &WriterItem::toggleDual);
    }
    _menu->addSeparator();
    _menu->addAction(tr("Seleccionar todo"), this, [this] {
        auto cursor = textCursor();
        cursor.select(QTextCursor::Document);
        setTextCursor(cursor);
    });
}

WriterItem::Dual WriterItem::dualAtSelection() const
{
    Dual found;
    if (m_kind != Kind::Screenplay) {
        return found;
    }
    QVector<Block> types;
    QVector<bool> duals;
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        types.append(PageFormat::blockType(m_kind, block.blockFormat()));
        duals.append(block.blockFormat().boolProperty(PageFormat::kDualProperty));
    }
    const auto cursor = textCursor();
    int first = document()->findBlock(cursor.selectionStart()).blockNumber();
    int last = document()->findBlock(cursor.selectionEnd()).blockNumber();
    // El triple clic y ⇧↓ dejan la selección al principio del párrafo que sigue, que no cuenta.
    if (last > first && document()->findBlockByNumber(last).position() == cursor.selectionEnd()) {
        --last;
    }
    for (const auto& pair : Manuscript::dualPairs(types, duals)) {
        if (first >= pair.left && last < pair.end) {
            return { pair.right, true };
        }
    }
    if (!cursor.hasSelection()) {
        return found;
    }
    // Lo elegido toca justo dos diálogos seguidos: se prueba con el segundo personaje marcado.
    int second = -1;
    for (int i = first + 1; i <= last; ++i) {
        if (types.at(i) == Block::Character) {
            if (second >= 0) {
                return found; // tres o más
            }
            second = i;
        }
    }
    if (second < 0) {
        return found;
    }
    duals[second] = true;
    for (const auto& pair : Manuscript::dualPairs(types, duals)) {
        if (pair.right == second && first >= pair.left && last < pair.end) {
            return { second, false };
        }
    }
    return found;
}

void WriterItem::toggleDual()
{
    const Dual dual = dualAtSelection();
    if (dual.block < 0) {
        return;
    }
    QTextCursor cursor(document()->findBlockByNumber(dual.block));
    auto format = cursor.blockFormat();
    if (dual.on) {
        format.clearProperty(PageFormat::kDualProperty);
    } else {
        format.setProperty(PageFormat::kDualProperty, true);
    }
    cursor.beginEditBlock();
    cursor.setBlockFormat(format);
    cursor.endEditBlock();
    update();
    emit cursorMoved();
}

void WriterItem::autoCorrect(const QString& _typed)
{
    auto cursor = textCursor();
    if (cursor.hasSelection() || _typed.isEmpty()) {
        return;
    }
    const QString text = cursor.block().text();
    const int at = cursor.position() - cursor.block().position(); // justo después de lo escrito
    auto replaceBefore = [&](int _length, const QString& _with) {
        QTextCursor edit = textCursor();
        edit.setPosition(cursor.position() - _length);
        edit.setPosition(cursor.position(), QTextCursor::KeepAnchor);
        edit.insertText(_with);
        setTextCursor(edit);
    };
    const QChar typed = _typed.back();

    if (m_aids.ellipsis && typed == '.' && at >= 3 && text.mid(at - 3, 3) == QLatin1String("...")
        && !(at >= 4 && text.at(at - 4) == '.')) {
        replaceBefore(3, QStringLiteral("…"));
        return;
    }
    if (m_aids.emDash && typed == '-' && at >= 2 && text.mid(at - 2, 2) == QLatin1String("--")) {
        replaceBefore(2, QStringLiteral("—"));
        return;
    }
    if (m_aids.quotes != WritingAids::Quotes::Straight && typed == '"') {
        const bool opening = at < 2 || isOpeningContext(text.at(at - 2));
        const bool latin = m_aids.quotes == WritingAids::Quotes::Latin;
        replaceBefore(1, opening ? (latin ? QStringLiteral("«") : QStringLiteral("“"))
                                 : (latin ? QStringLiteral("»") : QStringLiteral("”")));
        return;
    }
    if (m_aids.doubleCapitals && !typed.isLetterOrNumber()) {
        // "DOble" → "Doble": la palabra recién terminada.
        int start = at - 1;
        while (start > 0 && text.at(start - 1).isLetter()) {
            --start;
        }
        const QString word = text.mid(start, at - 1 - start);
        if (word.size() >= 3 && word.at(0).isUpper() && word.at(1).isUpper()) {
            bool restLower = true;
            for (int i = 2; i < word.size(); ++i) {
                restLower = restLower && word.at(i).isLower();
            }
            if (restLower) {
                QTextCursor edit = textCursor();
                edit.setPosition(cursor.block().position() + start + 1);
                edit.setPosition(cursor.block().position() + start + 2, QTextCursor::KeepAnchor);
                edit.insertText(word.at(1).toLower());
            }
        }
    }
}

Kind WriterItem::kind() const
{
    return m_kind;
}

QString WriterItem::fontFamily() const
{
    return m_fontFamily;
}

void WriterItem::setParagraphs(const QVector<Manuscript::Paragraph>& _paragraphs, bool _undoable)
{
    auto doc = document();
    const auto marked = _undoable ? marks() : QVector<Mark>(); // un cambio de fuera no borra lo subrayado
    QVector<Manuscript::Paragraph> paragraphs = _paragraphs;
    if (paragraphs.isEmpty()) {
        paragraphs.append({ Manuscript::defaultBlock(m_kind), QString() });
    }

    QTextCursor cursor(doc);
    cursor.beginEditBlock();
    cursor.select(QTextCursor::Document);
    cursor.removeSelectedText();
    for (int i = 0; i < paragraphs.size(); ++i) {
        const auto& paragraph = paragraphs.at(i);
        auto blockFormat = PageFormat::blockFormat(m_kind, paragraph.type);
        PageFormat::applyAlign(m_kind, paragraph.type, paragraph.align, blockFormat);
        if (paragraph.dual) {
            blockFormat.setProperty(PageFormat::kDualProperty, true);
        }
        const auto charFormat = letterFor(paragraph.type);
        if (i == 0) {
            cursor.setBlockFormat(blockFormat);
            cursor.setBlockCharFormat(charFormat);
            cursor.setCharFormat(charFormat);
        } else {
            cursor.insertBlock(blockFormat, charFormat);
        }
        // El texto por tramos: cada uno con su énfasis.
        int position = 0;
        for (const auto& span : paragraph.spans) {
            if (span.start > position) {
                cursor.insertText(paragraph.text.mid(position, span.start - position), charFormat);
            }
            cursor.insertText(paragraph.text.mid(span.start, span.length),
                              Emphasis::applied(charFormat, span.style));
            position = span.start + span.length;
        }
        if (position < paragraph.text.size()) {
            cursor.insertText(paragraph.text.mid(position), charFormat);
        }
        cursor.setCharFormat(charFormat);
    }
    hangPunctuation(&cursor);
    placeMarks(cursor, marked);
    cursor.endEditBlock();

    if (!_undoable) {
        doc->clearUndoRedoStacks();
    }
    doc->setModified(false);
}

namespace {
bool hangs(QChar _c)
{
    switch (_c.unicode()) {
    case u'«': case u'“': case u'"': case u'‘': case u'\'': case u'„': case u'‹':
        return true;
    default:
        return false;
    }
}
} // namespace

bool WriterItem::hangPunctuation(QTextCursor* _inEdit)
{
    if (m_kind != Kind::Novel && m_kind != Kind::Poem) {
        return false;
    }
    auto doc = document();
    bool changed = false;
    QTextCursor cursor(doc);
    for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        const Block type = PageFormat::blockType(m_kind, block.blockFormat());
        QTextBlockFormat own = PageFormat::blockFormat(m_kind, type);
        PageFormat::applyAlign(m_kind, type, PageFormat::alignOf(block.blockFormat()), own);
        const qreal base = own.textIndent();
        qreal wanted = base;
        const QString text = block.text();
        if (base > 0 && !text.isEmpty() && hangs(text.at(0))) {
            const auto it = block.begin();
            const QFont font = it.atEnd() ? doc->defaultFont() : it.fragment().charFormat().font();
            const auto device = doc->documentLayout()->paintDevice();
            const QFontMetricsF metrics = device ? QFontMetricsF(font, device) : QFontMetricsF(font);
            wanted = base - metrics.horizontalAdvance(text.at(0));
        }
        if (qAbs(block.blockFormat().textIndent() - wanted) < 0.01) {
            continue;
        }
        if (!changed && !_inEdit) {
            // En el mismo paso de deshacer que el cambio que lo provocó.
            cursor.joinPreviousEditBlock();
        }
        changed = true;
        QTextCursor at(block);
        if (_inEdit) {
            at = *_inEdit;
            at.setPosition(block.position());
        }
        QTextBlockFormat format = block.blockFormat();
        format.setTextIndent(wanted);
        at.setBlockFormat(format);
    }
    if (changed && !_inEdit) {
        cursor.endEditBlock();
    }
    return changed;
}

QVector<Manuscript::Paragraph> WriterItem::paragraphs() const
{
    QVector<Manuscript::Paragraph> result;
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        QString text = block.text();
        text.replace(QChar(0x2028), ' ').replace(QChar(0x2029), ' ');
        QVector<Manuscript::Span> spans;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const int style = fragment.isValid() ? Emphasis::of(fragment.charFormat()) & Emphasis::kOnlyStyle : 0;
            if (style != 0) {
                spans.append({ fragment.position() - block.position(), fragment.length(), style });
            }
        }
        result.append({ PageFormat::blockType(m_kind, block.blockFormat()), text,
                        Manuscript::normalizedSpans(spans, text.size()), PageFormat::alignOf(block.blockFormat()),
                        block.blockFormat().boolProperty(PageFormat::kDualProperty) });
    }
    return result;
}

Block WriterItem::currentBlockType() const
{
    // Con algo seleccionado, el tipo es el de lo seleccionado: el triple clic deja el cursor al
    // principio del párrafo siguiente.
    const auto cursor = textCursor();
    const auto block = cursor.hasSelection() ? document()->findBlock(cursor.selectionStart())
                                             : cursor.block();
    return PageFormat::blockType(m_kind, block.blockFormat());
}

void WriterItem::setCurrentBlockType(Block _type)
{
    auto cursor = textCursor();
    cursor.beginEditBlock();
    if (cursor.hasSelection()) {
        // Cada párrafo que tiene algo seleccionado, y ninguno más.
        QVector<QTextCursor> parts;
        for (auto block = document()->findBlock(cursor.selectionStart());
             block.isValid() && block.position() < cursor.selectionEnd(); block = block.next()) {
            parts.append(QTextCursor(block));
        }
        for (auto& part : parts) {
            applyType(part, _type);
        }
    } else {
        applyType(cursor, _type);
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
    emit cursorMoved();
}

void WriterItem::toggleEmphasis(Manuscript::Style _style)
{
    auto cursor = textCursor();
    if (!cursor.hasSelection()) {
        // Sin selección, cambia lo que se escriba a partir de aquí.
        auto format = cursor.charFormat();
        const int style = Emphasis::of(format) ^ _style;
        const auto base = letterFor(currentBlockType());
        format = Emphasis::applied(base, style);
        cursor.setCharFormat(format);
        setTextCursor(cursor);
        emit cursorMoved();
        return;
    }
    // Con selección: si toda la selección ya lo tiene, se quita; si no, se pone en toda.
    const int start = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    bool everywhere = true;
    for (auto block = document()->findBlock(start); block.isValid() && block.position() < end;
         block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const int from = qMax(start, fragment.position());
            const int to = qMin(end, fragment.position() + fragment.length());
            if (from < to && !(Emphasis::of(fragment.charFormat()) & _style)) {
                everywhere = false;
            }
        }
    }
    struct Piece {
        int from;
        int to;
        int style;
        Block type;
    };
    QVector<Piece> pieces;
    for (auto block = document()->findBlock(start); block.isValid() && block.position() < end;
         block = block.next()) {
        const Block type = PageFormat::blockType(m_kind, block.blockFormat());
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const int from = qMax(start, fragment.position());
            const int to = qMin(end, fragment.position() + fragment.length());
            if (from < to) {
                const int style = Emphasis::of(fragment.charFormat());
                pieces.append({ from, to, everywhere ? (style & ~_style) : (style | _style),
                                type });
            }
        }
    }
    cursor.beginEditBlock();
    for (const auto& piece : pieces) {
        QTextCursor part(document());
        part.setPosition(piece.from);
        part.setPosition(piece.to, QTextCursor::KeepAnchor);
        part.setCharFormat(
            Emphasis::applied(letterFor(piece.type), piece.style));
    }
    cursor.endEditBlock();
    setTextCursor(cursor);
    emit cursorMoved();
}

QVector<Mark> WriterItem::marks() const
{
    QVector<Mark> all;
    int number = 0;
    for (auto block = document()->begin(); block.isValid(); block = block.next(), ++number) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const int ink = Emphasis::inkOf(Emphasis::of(fragment.charFormat()));
            if (ink == 0) {
                continue;
            }
            const int start = fragment.position() - block.position();
            const QString color = Marker::inks().value(ink - 1, Marker::inks().first()).color;
            if (!all.isEmpty() && all.last().page == number && all.last().color == color && all.last().end() == start) {
                all.last().length += fragment.length(); // la misma marca, con una negrita en medio
                all.last().text += fragment.text();
                continue;
            }
            Mark mark;
            mark.page = number;
            mark.start = start;
            mark.length = fragment.length();
            mark.color = color;
            mark.text = fragment.text();
            all.append(mark);
        }
    }
    return all;
}

void WriterItem::placeMarks(QTextCursor& _edit, const QVector<Mark>& _marks)
{
    for (const Mark& mark : _marks) {
        if (mark.length <= 0) {
            continue;
        }
        QTextBlock block = document()->findBlockByNumber(mark.page);
        int start = mark.start;
        if (!block.isValid() || block.text().mid(start, mark.length) != mark.text) {
            // El párrafo se movió (cambió fuera de Aula): el más cercano que tenga ese texto.
            int least = -1;
            QTextBlock best;
            for (auto other = document()->begin(); other.isValid(); other = other.next()) {
                const int far = std::abs(other.blockNumber() - mark.page);
                if ((least < 0 || far < least) && !mark.text.isEmpty() && other.text().contains(mark.text)) {
                    least = far;
                    best = other;
                }
            }
            if (!best.isValid()) {
                continue; // ese texto ya no está
            }
            block = best;
            start = int(best.text().indexOf(mark.text));
        }
        const Block type = PageFormat::blockType(m_kind, block.blockFormat());
        const int from = block.position() + start, to = from + mark.length;
        QVector<std::array<int, 3>> parts;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const int a = std::max(from, fragment.position()), b = std::min(to, fragment.position() + fragment.length());
            if (a < b) {
                parts.append({ a, b, Emphasis::withInk(Emphasis::of(fragment.charFormat()), Marker::inkNumber(mark.color)) });
            }
        }
        for (const auto& [a, b, style] : parts) {
            _edit.setPosition(a);
            _edit.setPosition(b, QTextCursor::KeepAnchor);
            _edit.setCharFormat(Emphasis::applied(letterFor(type), style));
        }
    }
}

void WriterItem::setMarks(const QVector<Mark>& _marks, bool _undoable)
{
    const auto now = marks();
    const auto same = [](const Mark& _a, const Mark& _b) {
        return _a.page == _b.page && _a.start == _b.start && _a.length == _b.length && _a.color == _b.color;
    };
    if (std::equal(now.cbegin(), now.cend(), _marks.cbegin(), _marks.cend(), same)) {
        return;
    }
    const bool modified = document()->isModified();
    QTextCursor edit(document());
    edit.beginEditBlock();
    for (const Mark& mark : now) {
        const int from = document()->findBlockByNumber(mark.page).position() + mark.start;
        ink(edit, from, from + mark.length, 0);
    }
    placeMarks(edit, _marks);
    edit.endEditBlock();
    if (!_undoable) {
        document()->clearUndoRedoStacks();
    }
    document()->setModified(modified);
}

void WriterItem::ink(QTextCursor& _edit, int _from, int _to, int _ink)
{
    struct Part {
        int from, to, style;
        Block type;
    };
    QVector<Part> parts;
    for (auto block = document()->findBlock(_from); block.isValid() && block.position() < _to; block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const int a = std::max(_from, fragment.position()), b = std::min(_to, fragment.position() + fragment.length());
            if (a < b) {
                parts.append({ a, b, Emphasis::withInk(Emphasis::of(fragment.charFormat()), _ink),
                               PageFormat::blockType(m_kind, block.blockFormat()) });
            }
        }
    }
    for (const Part& part : parts) {
        _edit.setPosition(part.from);
        _edit.setPosition(part.to, QTextCursor::KeepAnchor);
        _edit.setCharFormat(Emphasis::applied(letterFor(part.type), part.style));
    }
}

void WriterItem::highlight(int _from, int _to, int _ink)
{
    if (_from > _to) {
        std::swap(_from, _to);
    }
    if (_from == _to) {
        return;
    }
    bool everywhere = true;
    for (auto block = document()->findBlock(_from); block.isValid() && block.position() < _to; block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            if (std::max(_from, fragment.position()) < std::min(_to, fragment.position() + fragment.length())
                && Emphasis::inkOf(Emphasis::of(fragment.charFormat())) != _ink) {
                everywhere = false;
            }
        }
    }
    QTextCursor edit(document());
    edit.beginEditBlock();
    ink(edit, _from, _to, everywhere ? 0 : _ink);
    edit.endEditBlock();
    m_group.length = 0; // lo que se escriba después es otro paso de ⌘Z
    update();
}

QVector<QRectF> WriterItem::bands(int _from, int _to) const
{
    QVector<QRectF> all;
    if (_from > _to) {
        std::swap(_from, _to);
    }
    for (auto block = document()->findBlock(_from); block.isValid() && block.position() < _to; block = block.next()) {
        const auto lines = block.layout();
        for (int i = 0; i < lines->lineCount(); ++i) {
            const QTextLine line = lines->lineAt(i);
            const int a = std::max(_from - block.position(), line.textStart());
            const int b = std::min(_to - block.position(), line.textStart() + line.textLength());
            if (a >= b) {
                continue;
            }
            const qreal limit = line.naturalTextRect().right();
            const qreal left = std::min(limit, line.cursorToX(a)), right = std::min(limit, line.cursorToX(b));
            const qreal base = lines->position().y() + line.y() + line.ascent();
            all.append(QRectF(lines->position().x() + left - 1, base - m_fontSize * 0.82, right - left + 2, m_fontSize * 1.08));
        }
    }
    return all;
}

void WriterItem::paintMarks(QPainter* _painter, const QRectF& _exposed) const
{
    auto layout = document()->documentLayout();
    const int wetFrom = std::min(m_inkFrom, m_inkTo), wetTo = std::max(m_inkFrom, m_inkTo);
    _painter->save();
    _painter->setPen(Qt::NoPen);
    _painter->setRenderHint(QPainter::Antialiasing);
    _painter->setCompositionMode(QPainter::CompositionMode_Multiply);
    const auto band = [&](const QTextBlock& _block, int _from, int _to, const QColor& _color) {
        _painter->setBrush(_color);
        for (const QRectF& r : bands(_block.position() + _from, _block.position() + _to)) {
            _painter->drawRoundedRect(r, 1.5, 1.5);
        }
    };
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        const QRectF rect = layout->blockBoundingRect(block);
        if (rect.bottom() < _exposed.top()) {
            continue;
        }
        if (rect.top() > _exposed.bottom()) {
            if (m_kind != Kind::Screenplay || rect.top() > _exposed.bottom() + PageFormat::pageSize().height()) {
                break;
            }
            continue;
        }
        if (!block.layout()) {
            continue;
        }
        // Tramos vecinos de la misma tinta, en una sola banda: encimadas se verían más oscuras en la unión.
        int start = -1, end = -1, ink = 0;
        const auto flush = [&] {
            if (ink > 0) {
                band(block, start, end, QColor(Marker::inks().value(ink - 1, Marker::inks().first()).color));
            }
            ink = 0;
        };
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const int now = Emphasis::inkOf(Emphasis::of(fragment.charFormat()));
            const int at = fragment.position() - block.position();
            if (now != ink || at != end) {
                flush();
                start = at;
                ink = now;
            }
            end = at + fragment.length();
        }
        flush();
        if (m_inkFrom >= 0 && wetFrom < wetTo) {
            band(block, std::max(0, wetFrom - block.position()), std::min(block.length(), wetTo - block.position()),
                 QColor(Marker::instance()->color()));
        }
    }
    _painter->restore();
}

int WriterItem::currentEmphasis() const
{
    return Emphasis::of(textCursor().charFormat()) & Emphasis::kOnlyStyle;
}

void WriterItem::setFontFamily(const QString& _family)
{
    m_fontFamily = _family;
    QTextCharFormat family;
    family.setFontFamilies({ _family, Manuscript::defaultFontFamily(m_kind) });

    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        cursor.setPosition(block.position());
        cursor.setPosition(block.position() + block.length() - 1, QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(family);
        cursor.mergeBlockCharFormat(family);
    }
    cursor.endEditBlock();

    auto current = textCursor();
    current.mergeCharFormat(family);
    setTextCursor(current);
}

QTextCharFormat WriterItem::letterFor(Block _type) const
{
    auto format = PageFormat::charFormat(m_kind, _type, m_fontFamily);
    format.setFontPointSize(m_fontSize);
    return format;
}

qreal WriterItem::fontSize() const
{
    return m_fontSize;
}

void WriterItem::setFontSize(qreal _points)
{
    _points = std::clamp(_points, 6.0, 72.0);
    if (qFuzzyCompare(_points, m_fontSize)) {
        return;
    }
    m_fontSize = _points;
    QTextCharFormat size;
    size.setFontPointSize(_points);
    const bool modified = document()->isModified();
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        cursor.setPosition(block.position());
        cursor.setPosition(block.position() + block.length() - 1, QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(size);
        cursor.mergeBlockCharFormat(size);
    }
    cursor.endEditBlock();
    auto current = textCursor();
    current.mergeCharFormat(size);
    setTextCursor(current);
    hangPunctuation();
    // El tamaño es del documento (se guarda aparte): no es un cambio del texto.
    document()->setModified(modified);
}

Manuscript::Align WriterItem::currentAlign() const
{
    const auto cursor = textCursor();
    const auto block = cursor.hasSelection() ? document()->findBlock(cursor.selectionStart()) : cursor.block();
    return PageFormat::shownAlign(m_kind, block.blockFormat());
}

void WriterItem::setCurrentAlign(Manuscript::Align _align)
{
    if (m_kind != Kind::Novel && m_kind != Kind::Poem) {
        return;
    }
    auto cursor = textCursor();
    const auto first = document()->findBlock(cursor.selectionStart());
    const auto last = document()->findBlock(cursor.selectionEnd());
    QTextCursor edit(document());
    edit.beginEditBlock();
    for (auto block = first; block.isValid(); block = block.next()) {
        const Block type = PageFormat::blockType(m_kind, block.blockFormat());
        QTextBlockFormat format = block.blockFormat();
        PageFormat::applyAlign(m_kind, type, _align, format);
        edit.setPosition(block.position());
        edit.setBlockFormat(format);
        if (block == last) {
            break;
        }
    }
    hangPunctuation(&edit);
    edit.endEditBlock();
    update();
}

QRectF WriterItem::cursorRect() const
{
    const auto cursor = textCursor();
    const auto block = cursor.block();
    const auto layout = block.layout();
    if (!layout) {
        return {};
    }
    const int positionInBlock = cursor.position() - block.position();
    const QTextLine line = layout->lineForTextPosition(positionInBlock);
    const QPointF origin = layout->position();
    if (!line.isValid()) {
        return QRectF(origin, QSizeF(1, PageFormat::kFontSize * 1.5));
    }
    return QRectF(origin.x() + line.cursorToX(positionInBlock), origin.y() + line.y(), 1,
                  line.height());
}

void WriterItem::applyType(QTextCursor& _cursor, Block _type)
{
    // La alineación propia del párrafo se queda aunque cambie su tipo.
    auto blockFormat = PageFormat::blockFormat(m_kind, _type);
    PageFormat::applyAlign(m_kind, _type, PageFormat::alignOf(_cursor.blockFormat()), blockFormat);
    if (_type == Block::Character && _cursor.blockFormat().boolProperty(PageFormat::kDualProperty)) {
        blockFormat.setProperty(PageFormat::kDualProperty, true);
    }
    const auto charFormat = letterFor(_type);
    _cursor.setBlockFormat(blockFormat);
    _cursor.setBlockCharFormat(charFormat);

    // El formato del bloque nuevo, sin perder las negritas, itálicas y subrayados propios.
    const QTextBlock block = _cursor.block();
    QVector<QPair<QPair<int, int>, int>> fragments;
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const auto fragment = it.fragment();
        if (fragment.isValid()) {
            fragments.append({ { fragment.position(), fragment.length() },
                               Emphasis::of(fragment.charFormat()) });
        }
    }
    for (const auto& fragment : fragments) {
        QTextCursor part(document());
        part.setPosition(fragment.first.first);
        part.setPosition(fragment.first.first + fragment.first.second, QTextCursor::KeepAnchor);
        part.setCharFormat(Emphasis::applied(charFormat, fragment.second));
    }
    _cursor.setCharFormat(Emphasis::applied(charFormat, Emphasis::of(_cursor.charFormat())));

    // Una acotación vacía que cambia de tipo no deja sus paréntesis atrás.
    if (_type != Block::Parenthetical && _cursor.block().text() == QLatin1String("()")) {
        QTextCursor parens(_cursor.block());
        parens.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        parens.removeSelectedText();
    }
    // La acotación se escribe entre paréntesis: se ponen solos, con el cursor adentro.
    if (_type == Block::Parenthetical && _cursor.block().text().isEmpty()) {
        _cursor.insertText("()", charFormat);
        _cursor.movePosition(QTextCursor::PreviousCharacter);
    }
}

void WriterItem::fixLetters(const QTextBlock& _block)
{
    const auto letter
        = letterFor(PageFormat::blockType(m_kind, _block.blockFormat()));
    QVector<std::pair<QTextCursor, QTextCharFormat>> wrong;
    for (auto it = _block.begin(); !it.atEnd(); ++it) {
        const auto fragment = it.fragment();
        const auto right = Emphasis::applied(letter, Emphasis::of(fragment.charFormat()));
        if (fragment.charFormat() != right) {
            QTextCursor part(document());
            part.setPosition(fragment.position());
            part.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
            wrong.append({ part, right });
        }
    }
    for (auto& [part, right] : wrong) {
        part.setCharFormat(right);
    }
    if (_block.charFormat() != letter) {
        QTextCursor(_block).setBlockCharFormat(letter);
    }
}

void WriterItem::removeSelection(QTextCursor& _cursor, bool _keepBreak)
{
    if (!_cursor.hasSelection()) {
        return;
    }
    const int start = _cursor.selectionStart();
    int end = _cursor.selectionEnd();
    const QTextBlock first = document()->findBlock(start);
    const Block type = PageFormat::blockType(m_kind, first.blockFormat());
    const bool fromStart = first.position() == start;
    const bool wholeParagraphs = fromStart && document()->findBlock(end).position() == end;
    if (_keepBreak && wholeParagraphs) {
        --end;
    }
    // Lo que se escriba encima toma el énfasis de la primera letra que reemplaza.
    _cursor.setPosition(std::min(start + 1, end));
    const int style = Emphasis::of(_cursor.charFormat());
    _cursor.setPosition(start);
    _cursor.setPosition(end, QTextCursor::KeepAnchor);
    _cursor.removeSelectedText();

    const QTextBlock block = _cursor.block();
    const bool emptied
        = fromStart && block.text().isEmpty() && (_keepBreak || !wholeParagraphs);
    const bool changed = PageFormat::blockType(m_kind, block.blockFormat()) != type;
    if (emptied && (changed || (_keepBreak && type == Block::Parenthetical))) {
        applyType(_cursor, type); // el del primer párrafo elegido, no el del último
    }
    fixLetters(_cursor.block());
    if (_keepBreak) {
        const Block now = PageFormat::blockType(m_kind, _cursor.blockFormat());
        _cursor.setCharFormat(
            Emphasis::applied(letterFor(now), style));
    }
}

void WriterItem::refreshCursorArea()
{
    if (m_aids.highlightLine) {
        update(); // la línea puede estar pintada en otra parte
        return;
    }
    const QRectF column = textColumn();
    const QRectF block = document()->documentLayout()->blockBoundingRect(textCursor().block());
    const QRectF area = QRectF(column.left(), block.top(), column.width(), block.height())
                            .adjusted(0, -4, 0, 8);
    if (area != m_cursorArea) {
        update(m_cursorArea);
        update(area);
        m_cursorArea = area;
    }
}

void WriterItem::insertBlock(Block _type)
{
    auto cursor = textCursor();
    cursor.beginEditBlock();
    // El párrafo nuevo sigue con la alineación del anterior (como en Word).
    auto format = PageFormat::blockFormat(m_kind, _type);
    PageFormat::applyAlign(m_kind, _type, PageFormat::alignOf(cursor.blockFormat()), format);
    cursor.insertBlock(format,
                       letterFor(_type));
    applyType(cursor, _type);
    cursor.endEditBlock();
    setTextCursor(cursor);
}

void WriterItem::undo()
{
    QTextCursor cursor(document());
    document()->undo(&cursor);
    setTextCursor(cursor);
    emit cursorMoved();
}

void WriterItem::redo()
{
    QTextCursor cursor(document());
    document()->redo(&cursor);
    setTextCursor(cursor);
    emit cursorMoved();
}

void WriterItem::copy() const
{
    const auto cursor = textCursor();
    if (!cursor.hasSelection()) {
        return;
    }
    QJsonArray blocks;
    const auto pieces = selectedPieces();
    for (const auto& piece : pieces) {
        QJsonArray runs;
        for (const auto& run : piece.runs) {
            runs.append(QJsonArray{ run.text, run.style & Emphasis::kOnlyStyle });
        }
        blocks.append(QJsonObject{ { "tipo", int(piece.type) }, { "tramos", runs }, { "dual", piece.dual } });
    }
    auto data = new QMimeData;
    data->setText(cursor.selectedText().replace(QChar(0x2029), '\n').replace(QChar(0x2028), '\n'));
    data->setData(kBlocksMimeType, QJsonDocument(blocks).toJson(QJsonDocument::Compact));
    QApplication::clipboard()->setMimeData(data);
}

void WriterItem::cut()
{
    auto cursor = textCursor();
    if (!cursor.hasSelection()) {
        return;
    }
    copy();
    cursor.beginEditBlock();
    removeSelection(cursor, false);
    cursor.endEditBlock();
    setTextCursor(cursor);
    emit cursorMoved();
}

void WriterItem::paste()
{
    const QMimeData* data = QApplication::clipboard()->mimeData();
    QVector<Piece> pieces;
    if (data && data->hasFormat(kBlocksMimeType)) {
        const auto blocks = QJsonDocument::fromJson(data->data(kBlocksMimeType)).array();
        for (const auto& block : blocks) {
            Piece piece{ Block(block.toObject().value("tipo").toInt()), {}, block.toObject().value("dual").toBool() };
            const auto runs = block.toObject().value("tramos").toArray();
            for (const auto& run : runs) {
                piece.runs.append({ run.toArray().at(0).toString(), run.toArray().at(1).toInt() });
            }
            pieces.append(piece);
        }
    }
    if (pieces.isEmpty()) {
        pastePlainText(QApplication::clipboard()->text());
    } else {
        auto cursor = textCursor();
        cursor.beginEditBlock();
        removeSelection(cursor, !pieces.last().runs.isEmpty());
        insertPieces(cursor, pieces);
        cursor.endEditBlock();
        setTextCursor(cursor);
    }
    emit cursorMoved();
}

void WriterItem::typeText(const QString& _text)
{
    auto cursor = textCursor();
    const int at = cursor.position();
    const bool follows = m_group.length > 0 && m_group.revision == document()->revision()
        && m_group.position == at && !cursor.hasSelection()
        && m_group.since.elapsed() < kUndoPauseMs;
    const bool wordStart
        = !_text.at(0).isSpace() && (at == 0 || document()->characterAt(at - 1).isSpace());
    const bool joins = follows && !(m_group.length >= kUndoGroupLength && wordStart);
    if (joins) {
        cursor.joinPreviousEditBlock();
    } else {
        cursor.beginEditBlock();
        m_group.length = 0;
    }
    removeSelection(cursor, true);
    // Lo que se escribe al final de algo subrayado ya no va subrayado; en medio, sí.
    if (const int style = Emphasis::of(cursor.charFormat()); Emphasis::inkOf(style) > 0) {
        QTextCursor next(cursor);
        const bool inside = !cursor.atBlockEnd() && next.movePosition(QTextCursor::NextCharacter)
            && Emphasis::inkOf(Emphasis::of(next.charFormat())) == Emphasis::inkOf(style);
        if (!inside) {
            cursor.setCharFormat(Emphasis::applied(letterFor(PageFormat::blockType(m_kind, cursor.blockFormat())),
                                                   Emphasis::withInk(style, 0)));
        }
    }
    cursor.insertText(_text);
    cursor.endEditBlock();
    setTextCursor(cursor);
    m_group.length += _text.size();
    m_group.position = cursor.position();
    m_group.revision = document()->revision();
    m_group.since.restart();
}

void WriterItem::pastePlainText(const QString& _text)
{
    QString text = _text;
    text.remove('\r');
    const QStringList lines = text.split('\n');
    auto cursor = textCursor();
    cursor.beginEditBlock();
    removeSelection(cursor, !text.endsWith('\n'));
    // El del párrafo donde va a caer, ya sin lo que se reemplaza.
    const Block type = PageFormat::blockType(m_kind, cursor.blockFormat());
    const auto charFormat = letterFor(type);
    for (int i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            cursor.insertBlock(PageFormat::blockFormat(m_kind, type), charFormat);
        }
        cursor.insertText(lines.at(i), charFormat);
    }
    fixLetters(cursor.block());
    cursor.endEditBlock();
    setTextCursor(cursor);
}

void WriterItem::keyPressEvent(QKeyEvent* _event)
{
    const auto modifiers = _event->modifiers() & ~Qt::KeypadModifier;
    const bool plainKey = modifiers == Qt::NoModifier || modifiers == Qt::ShiftModifier;
    // Con la lista de sugerencias abierta, ↑ ↓ la recorren, Intro o Tab eligen y Esc la cierra.
    if (m_suggestions && m_suggestions->isVisible() && plainKey) {
        switch (_event->key()) {
        case Qt::Key_Up:
            m_suggestions->moveSelection(-1);
            return;
        case Qt::Key_Down:
            m_suggestions->moveSelection(1);
            return;
        case Qt::Key_Escape:
            hideSuggestions();
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Tab:
            acceptSuggestion(m_suggestions->current());
            return;
        default:
            break;
        }
    }
    // Después de cada tecla, la lista se pone al día con lo escrito (o se esconde).
    struct Refresh {
        WriterItem* item;
        ~Refresh() { item->updateSuggestions(); }
    } refresh { this };
    auto cursor = textCursor();
    const Block current = currentBlockType();
    // En la acotación, el ")" de cierre no cuenta: "(texto|)" está al final del bloque.
    const QString block = cursor.block().text();
    const int inBlock = cursor.position() - cursor.block().position();
    const bool beforeClosing = current == Block::Parenthetical && !cursor.hasSelection()
        && block.mid(inBlock).trimmed() == QLatin1String(")");
    const bool blockEmpty = !cursor.hasSelection()
        && (block.trimmed().isEmpty() || block.trimmed() == QLatin1String("()"));
    const bool atBlockEnd = (cursor.atBlockEnd() && !cursor.hasSelection()) || beforeClosing;

    // Los de Qt cortan y copian sin los tipos de bloque; aquí, los mismos del menú.
    using Action = void (WriterItem::*)();
    for (const auto& [key, action] : { std::pair<QKeySequence::StandardKey, Action>
                                       { QKeySequence::Paste, &WriterItem::paste },
                                       { QKeySequence::Cut, &WriterItem::cut },
                                       { QKeySequence::Undo, &WriterItem::undo },
                                       { QKeySequence::Redo, &WriterItem::redo } }) {
        if (_event->matches(key)) {
            (this->*action)();
            return;
        }
    }
    if (_event->matches(QKeySequence::Copy)) {
        copy();
        return;
    }

    const bool isEnter = _event->key() == Qt::Key_Return || _event->key() == Qt::Key_Enter;
    if (cursor.hasSelection()
        && (_event->key() == Qt::Key_Backspace || _event->key() == Qt::Key_Delete)) {
        cursor.beginEditBlock();
        removeSelection(cursor, false);
        cursor.endEditBlock();
        setTextCursor(cursor);
        emit cursorMoved();
        return;
    }
    if (isEnter && plainKey && cursor.hasSelection()) {
        // En lugar de lo elegido, un renglón nuevo; si era un párrafo entero, queda vacío.
        cursor.beginEditBlock();
        removeSelection(cursor, true);
        const QString rest = cursor.block().text();
        if (!rest.isEmpty() && rest != QLatin1String("()")) {
            const Block next = m_kind != Kind::Screenplay && current == Block::Heading
                ? Manuscript::defaultBlock(m_kind)
                : current;
            cursor.insertBlock(PageFormat::blockFormat(m_kind, next),
                               letterFor(next));
            applyType(cursor, next);
        }
        cursor.endEditBlock();
        setTextCursor(cursor);
        emit cursorMoved();
        return;
    }
    if (isEnter && plainKey) {
        // Sin saltos de línea suaves: en el .md no habría cómo distinguirlos.
        if (m_kind == Kind::Screenplay) {
            if (blockEmpty) {
                const Block changed = PageFormat::changeOnEnter(current);
                if (changed != current) {
                    setCurrentBlockType(changed);
                }
                return;
            }
            if (beforeClosing) {
                cursor.movePosition(QTextCursor::EndOfBlock);
                setTextCursor(cursor);
            }
            insertBlock(atBlockEnd ? PageFormat::nextOnEnter(current) : current);
        } else {
            insertBlock(current == Block::Heading ? Manuscript::defaultBlock(m_kind) : current);
        }
        emit cursorMoved();
        return;
    }

    if (_event->key() == Qt::Key_Tab || _event->key() == Qt::Key_Backtab) {
        if (m_kind == Kind::Screenplay && _event->key() == Qt::Key_Tab && plainKey) {
            if (blockEmpty) {
                setCurrentBlockType(PageFormat::changeOnTab(current));
            } else if (atBlockEnd) {
                if (beforeClosing) {
                    cursor.movePosition(QTextCursor::EndOfBlock);
                    setTextCursor(cursor);
                }
                insertBlock(PageFormat::nextOnTab(current));
                emit cursorMoved();
            }
        }
        return; // nunca un tabulador dentro del texto
    }

    const QString typed = plainKey ? _event->text() : QString();
    if (m_aids.avoidDoubleSpaces && typed == QLatin1String(" ") && !cursor.hasSelection()
        && inBlock > 0 && block.at(inBlock - 1) == ' ') {
        return; // un espacio basta
    }

    m_typing.restart();
    m_pause->start();
    if (!typed.isEmpty() && typed.at(0).isPrint()) {
        typeText(typed);
        autoCorrect(typed);
        _event->accept();
    } else {
        const int blocks = document()->blockCount();
        QGraphicsTextItem::keyPressEvent(_event);
        if (document()->blockCount() < blocks) {
            auto joined = textCursor(); // se juntaron dos párrafos: en el mismo paso de ⌘Z
            joined.joinPreviousEditBlock();
            fixLetters(joined.block());
            joined.endEditBlock();
        }
    }
    emit cursorMoved();
}

void WriterItem::paint(QPainter* _painter, const QStyleOptionGraphicsItem* _option,
                       QWidget* _widget)
{
    // Sin el recuadro punteado que Qt dibuja alrededor del texto con foco: en la hoja se veía
    // como una raya.
    QStyleOptionGraphicsItem option(*_option);
    option.state &= ~(QStyle::State_HasFocus | QStyle::State_Selected);
    const auto cursor = textCursor();

    // La línea actual, apenas marcada detrás del texto.
    if (m_aids.highlightLine && !cursor.hasSelection()) {
        const QRectF line = cursorRect();
        QColor tint = Theme::color().accent;
        tint.setAlphaF(0.10);
        const QRectF column = textColumn();
        _painter->fillRect(QRectF(column.left(), line.top(), column.width(), line.height()), tint);
    }

    paintMarks(_painter, _option->exposedRect);
    // Mientras se acerca, las letras muy grandes se pintan un poco más chicas y se estiran: pasado cierto tamaño Qt ya no
    // guarda cada letra y la vuelve a trazar, 40 a 100 ms por cuadro. Quieto el zoom, a su medida exacta.
    const auto view = _widget ? qobject_cast<PageView*>(_widget->parentWidget()) : nullptr;
    const qreal scale = _painter->transform().m11() * (_widget ? _widget->devicePixelRatioF() : 1);
    const QRectF seen = _option->exposedRect & boundingRect();
    if (view && view->isZooming() && paintsRough(scale) && !seen.isEmpty()) {
        const qreal rough = kCachedLetter / letterPixels();
        QImage image((seen.size() * rough).toSize() + QSize(1, 1), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter letters(&image);
        letters.setRenderHints(_painter->renderHints());
        letters.scale(rough, rough);
        letters.translate(-seen.topLeft());
        QStyleOptionGraphicsItem part(option);
        part.exposedRect = seen;
        QGraphicsTextItem::paint(&letters, &part, _widget);
        letters.end();
        _painter->save();
        _painter->setRenderHint(QPainter::SmoothPixmapTransform);
        _painter->drawImage(QRectF(seen.topLeft(), QSizeF(image.size()) / rough), image);
        _painter->restore();
    } else {
        QGraphicsTextItem::paint(_painter, &option, _widget);
    }
    paintIssues(_painter, _option->exposedRect);
}

qreal WriterItem::letterPixels() const
{
    return std::max<qreal>(1, QFontInfo(font()).pixelSize());
}

bool WriterItem::paintsRough(qreal _scale) const
{
    return letterPixels() * _scale > kCachedLetter;
}

bool WriterItem::sceneEvent(QEvent* _event)
{
    // QGraphicsTextItem se queda con Tab antes de keyPressEvent (para que no mueva el foco) y
    // lo inserta tal cual. Aquí Tab cambia de bloque, así que pasa por nuestro manejador.
    if (_event->type() == QEvent::KeyPress) {
        auto keyEvent = static_cast<QKeyEvent*>(_event);
        if (keyEvent->key() == Qt::Key_Tab || keyEvent->key() == Qt::Key_Backtab) {
            keyPressEvent(keyEvent);
            return true;
        }
    }
    return QGraphicsTextItem::sceneEvent(_event);
}

void WriterItem::mousePressEvent(QGraphicsSceneMouseEvent* _event)
{
    if (m_aids.marker && Marker::instance()->isOn() && _event->button() == Qt::LeftButton) {
        // Con el marcatextos en la mano no se elige texto: se subraya (el autor, 22-dic).
        hideSuggestions();
        setFocus(Qt::MouseFocusReason);
        m_inkFrom = m_inkTo = document()->documentLayout()->hitTest(_event->pos(), Qt::FuzzyHit);
        _event->accept();
        return;
    }
    m_pressedLink = _event->button() == Qt::LeftButton && _event->modifiers() == Qt::NoModifier
        ? Links::at(document(), _event->pos())
        : QString();
    QGraphicsTextItem::mousePressEvent(_event);
    refreshCursorArea();
}

void WriterItem::mouseDoubleClickEvent(QGraphicsSceneMouseEvent* _event)
{
    m_pressedLink.clear();
    if (m_aids.marker && Marker::instance()->isOn() && _event->button() == Qt::LeftButton) {
        // Doble clic: la palabra entera.
        QTextCursor word(document());
        word.setPosition(std::max(0, document()->documentLayout()->hitTest(_event->pos(), Qt::FuzzyHit)));
        word.select(QTextCursor::WordUnderCursor);
        m_inkFrom = word.selectionStart();
        m_inkTo = word.selectionEnd();
        update();
        _event->accept();
        return;
    }
    QGraphicsTextItem::mouseDoubleClickEvent(_event);
    refreshCursorArea();
}

void WriterItem::mouseMoveEvent(QGraphicsSceneMouseEvent* _event)
{
    if (m_inkFrom >= 0) {
        const int at = document()->documentLayout()->hitTest(_event->pos(), Qt::FuzzyHit);
        if (at >= 0 && at != m_inkTo) {
            m_inkTo = at;
            update();
        }
        ensureVisible(QRectF(_event->pos(), QSizeF(1, 1)), 0, 4);
        return;
    }
    QGraphicsTextItem::mouseMoveEvent(_event);
    if (_event->buttons() & Qt::LeftButton) {
        refreshCursorArea();
    }
}

void WriterItem::mouseReleaseEvent(QGraphicsSceneMouseEvent* _event)
{
    hideSuggestions();
    if (m_inkFrom >= 0) {
        const int from = std::exchange(m_inkFrom, -1), to = std::exchange(m_inkTo, -1);
        if (from == to) {
            auto cursor = textCursor(); // un clic solo pone el cursor
            cursor.setPosition(from);
            setTextCursor(cursor);
        }
        highlight(from, to, Marker::inkNumber(Marker::instance()->color()));
        emit cursorMoved();
        return;
    }
    QGraphicsTextItem::mouseReleaseEvent(_event);
    emit cursorMoved();
    // Un clic en un vínculo lo abre; arrastrar sobre él elige texto, como siempre.
    if (const QString link = std::exchange(m_pressedLink, {});
        !link.isEmpty() && !textCursor().hasSelection() && Links::at(document(), _event->pos()) == link) {
        Links::open(link);
    }
}

void WriterItem::inputMethodEvent(QInputMethodEvent* _event)
{
    // Mostrar el acento que espera letra no cambia el texto, aunque Qt cuente una revisión más.
    const bool sameText = m_group.revision == document()->revision();
    const auto keepGroup = [this, sameText] {
        if (sameText) {
            m_group.revision = document()->revision();
        }
    };
    if (!_event->preeditString().isEmpty() && textCursor().hasSelection()) {
        // Un acento encima de lo elegido: se quita aquí, como con cualquier letra, y la letra que
        // llegue entra en el mismo paso de ⌘Z.
        auto cursor = textCursor();
        cursor.beginEditBlock();
        removeSelection(cursor, true);
        cursor.endEditBlock();
        setTextCursor(cursor);
        m_group.length = 1;
        m_group.position = cursor.position();
        m_group.revision = document()->revision();
        m_group.since.restart();
    }
    if (!_event->commitString().isEmpty() && _event->replacementLength() == 0
        && _event->preeditString().isEmpty()) {
        // «á», «ñ»: se quita el acento que esperaba letra y lo demás entra como cualquier tecla,
        // en el mismo paso de ⌘Z que su palabra.
        QInputMethodEvent clear;
        QGraphicsTextItem::inputMethodEvent(&clear);
        keepGroup();
        m_typing.restart();
        m_pause->start();
        typeText(_event->commitString());
        autoCorrect(_event->commitString());
        _event->accept();
    } else {
        QGraphicsTextItem::inputMethodEvent(_event);
        if (_event->commitString().isEmpty() && _event->replacementLength() == 0) {
            keepGroup();
        }
    }
    updateSuggestions(); // las letras con acento llegan por aquí
    emit cursorMoved();
}

WriterItem* WriterItem::dragSource(const QGraphicsSceneDragDropEvent* _event) const
{
    for (QWidget* widget = _event->source(); widget; widget = widget->parentWidget()) {
        if (auto view = qobject_cast<PageView*>(widget)) {
            return view->writer();
        }
    }
    return nullptr;
}

void WriterItem::dragEnterEvent(QGraphicsSceneDragDropEvent* _event)
{
    if (!_event->mimeData()->hasText()) {
        _event->ignore();
        return;
    }
    QGraphicsTextItem::dragEnterEvent(_event);
    if (auto source = dragSource(_event); source && source != this) {
        _event->setDropAction(Qt::CopyAction);
        _event->accept();
    }
}

void WriterItem::dragMoveEvent(QGraphicsSceneDragDropEvent* _event)
{
    QGraphicsTextItem::dragMoveEvent(_event);
    // De una hoja a otra se copia: al comparar, la otra suele ser una versión anterior y no debe
    // perder texto. Se dice desde aquí para que el puntero muestre el "+" de copiar.
    if (auto source = dragSource(_event); source && source != this) {
        _event->setDropAction(Qt::CopyAction);
        _event->accept();
    }
}

void WriterItem::dropEvent(QGraphicsSceneDragDropEvent* _event)
{
    // El cursor del arrastre se suelta aquí. Este manejador sustituye al de Qt, que es quien lo
    // quitaba: si se queda, la hoja pinta siempre ese, clavado donde se soltó el texto, y parece
    // congelada. Va con un evento de salida propio: Qt lo atiende por su tipo, y con el de soltar
    // volvería a insertar el texto.
    QGraphicsSceneDragDropEvent leave(QEvent::GraphicsSceneDragLeave);
    QGraphicsTextItem::dragLeaveEvent(&leave);

    // Solo texto plano: lo que se arrastra desde otra app no trae sus formatos.
    if (!_event->mimeData()->hasText()) {
        _event->ignore();
        return;
    }
    const QString text = _event->mimeData()->text();
    const int position = document()->documentLayout()->hitTest(_event->pos(), Qt::FuzzyHit);

    // Lo que viene de una hoja trae sus tipos de bloque y su énfasis, si la selección sigue
    // siendo lo que se arrastró (el archivo se pudo recargar a medio camino).
    auto source = dragSource(_event);
    const bool known = source && position >= 0 && source->textCursor().hasSelection()
        && source->textCursor().selection().toPlainText() == text;

    // En esta misma hoja y sin ⌥: se mueve. Quitar el original toca aquí; Qt solo lo quita
    // cuando el texto cae en otro lado.
    if (known && source == this && _event->dropAction() == Qt::MoveAction) {
        moveSelection(position);
        _event->accept();
        emit cursorMoved();
        return;
    }

    if (known) {
        const auto pieces = source->selectedPieces();
        QTextCursor target(document());
        target.setPosition(position);
        target.beginEditBlock();
        insertPieces(target, pieces);
        target.endEditBlock();
        setTextCursor(target);
    } else {
        if (position >= 0) {
            auto cursor = textCursor();
            cursor.setPosition(position);
            setTextCursor(cursor);
        }
        pastePlainText(text);
    }
    if (source && source != this) {
        // Copiar, nunca mover: con "mover", Qt borraría el original de la otra hoja. Y se sigue
        // escribiendo donde cayó el texto.
        _event->setDropAction(Qt::CopyAction);
        _event->accept();
        setFocus(Qt::MouseFocusReason);
        if (_event->widget() && _event->widget()->parentWidget()) {
            _event->widget()->parentWidget()->setFocus(Qt::MouseFocusReason);
        }
    } else {
        _event->acceptProposedAction();
    }
    emit cursorMoved();
}

QVector<WriterItem::Piece> WriterItem::selectedPieces() const
{
    const auto source = textCursor();
    const int start = source.selectionStart();
    const int end = source.selectionEnd();
    QVector<Piece> pieces;
    for (auto block = document()->findBlock(start); block.isValid() && block.position() <= end;
         block = block.next()) {
        Piece piece { PageFormat::blockType(m_kind, block.blockFormat()), {},
                      block.blockFormat().boolProperty(PageFormat::kDualProperty) };
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const int from = qMax(start, fragment.position());
            const int to = qMin(end, fragment.position() + fragment.length());
            if (from < to) {
                piece.runs.append({ fragment.text().mid(from - fragment.position(), to - from),
                                    Emphasis::of(fragment.charFormat()) });
            }
        }
        pieces.append(piece);
    }
    return pieces;
}

void WriterItem::insertPieces(QTextCursor& _target, const QVector<Piece>& _pieces)
{
    const Block targetType = PageFormat::blockType(m_kind, _target.blockFormat());
    const bool several = _pieces.size() > 1;
    // Un tramo dentro de un párrafo toma el tipo de donde cae. Con varios párrafos cada uno
    // conserva el suyo, salvo en los extremos que se juntan con texto que ya estaba ahí.
    const bool joinsBefore = !_target.atBlockStart();
    const bool joinsAfter = !_target.atBlockEnd();
    for (int i = 0; i < _pieces.size(); ++i) {
        const auto& piece = _pieces.at(i);
        const bool first = i == 0;
        const bool last = i == _pieces.size() - 1;
        Block type = piece.type;
        if (!several || (first && joinsBefore) || (last && (joinsAfter || piece.runs.isEmpty()))) {
            type = targetType;
        }
        // De otra clase de documento (del guion a la sinopsis), los tipos que aquí no existen.
        if (!Manuscript::blocksOf(m_kind).contains(type)) {
            type = Manuscript::defaultBlock(m_kind);
        }
        auto blockFormat = PageFormat::blockFormat(m_kind, type);
        if (piece.dual && several && type == Block::Character) {
            blockFormat.setProperty(PageFormat::kDualProperty, true);
        }
        const auto charFormat = letterFor(type);
        if (!first) {
            _target.insertBlock(blockFormat, charFormat);
        } else if (several && !joinsBefore) {
            _target.setBlockFormat(blockFormat);
            _target.setBlockCharFormat(charFormat);
        }
        for (const auto& run : piece.runs) {
            _target.insertText(run.text, Emphasis::applied(charFormat, run.style));
        }
        if (last) {
            fixLetters(_target.block()); // lo que ya estaba y quedó junto
        }
    }
}

void WriterItem::moveSelection(int _position)
{
    auto source = textCursor();
    if (_position >= source.selectionStart() && _position <= source.selectionEnd()) {
        return; // soltado sobre sí mismo
    }
    const auto pieces = selectedPieces();
    QTextCursor target(document());
    target.setPosition(_position);
    target.beginEditBlock();
    insertPieces(target, pieces);
    // "source" se corrió solo con lo insertado: sigue marcando el original.
    removeSelection(source, false);
    fixLetters(target.block());
    target.endEditBlock();
    setTextCursor(target);
}

// ---- PageView ---------------------------------------------------------------------------------

PageView::PageView(QWidget* _parent)
    : QGraphicsView(_parent)
{
    setScene(new QGraphicsScene(this));
    setFrameShape(QFrame::NoFrame);
    setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing
                   | QPainter::SmoothPixmapTransform);
    setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);
    setOptimizationFlags(QGraphicsView::DontAdjustForAntialiasing);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // El pellizco del trackpad llega como gesto nativo (QNativeGestureEvent). No se pide
    // grabGesture(Qt::PinchGesture): en macOS eso desvía el gesto nativo al reconocedor de Qt y
    // el zoom nunca llega aquí.

    QPalette palette = this->palette();
    QColor highlight = Theme::color().accent;
    highlight.setAlphaF(0.35);
    palette.setColor(QPalette::Highlight, highlight);
    palette.setColor(QPalette::HighlightedText, kInk);
    palette.setColor(QPalette::Text, kInk);
    setPalette(palette);

    connect(Marker::instance(), &Marker::changed, this, [this] {
        if (viewport()->underMouse()) {
            showPointer(viewport()->mapFromGlobal(QCursor::pos()));
        } else if (viewport()->cursor().shape() == Qt::BitmapCursor) {
            viewport()->setCursor(Qt::ArrowCursor);
        }
    });
    m_sharpen = new QTimer(this);
    m_sharpen->setSingleShot(true);
    m_sharpen->setInterval(140);
    // Solo si en movimiento se pintó a menos detalle: si no, ya está nítido.
    connect(m_sharpen, &QTimer::timeout, this, [this] {
        if (m_pdf || (m_writer && m_writer->paintsRough(transform().m11() * devicePixelRatioF()))) {
            viewport()->update();
        }
    });
    m_zoom = std::clamp(QSettings().value(kZoomKey, 1.25).toReal(), kMinZoom, kMaxZoom);
    setTransform(QTransform::fromScale(m_zoom, m_zoom));
}

PageView::~PageView()
{
    dropAhead();
    forgetKept();
}

void PageView::forgetKept()
{
    for (const auto& kept : std::as_const(m_kept)) {
        delete kept.second;
    }
    m_kept.clear();
    m_key.clear(); // la de ahora ya no se guarda al cambiarla
}

namespace {
/** Una hoja recién creada, con la página, los márgenes y la letra de su tipo. */
void setUp(WriterItem* _writer, qreal _fontSize)
{
    const Kind kind = _writer->kind();
    auto doc = _writer->document();
    doc->setUndoRedoEnabled(true);
    QFont base = PageFormat::charFormat(kind, Manuscript::defaultBlock(kind), _writer->fontFamily()).font();
    base.setPointSizeF(_fontSize);
    doc->setDefaultFont(base);
    _writer->setFontSize(_fontSize);
    doc->clearUndoRedoStacks();

    // La paginación la hace el propio QTextDocument: cada "página" del documento mide una hoja
    // más el espacio entre hojas, y ese espacio se suma al margen inferior. Así el texto
    // nunca cae en el hueco y el zoom no toca la composición.
    doc->setDocumentMargin(0);
    const QSizeF page = PageFormat::pageSize();
    const QMarginsF margins = PageFormat::pageMargins(kind);
    doc->setPageSize(QSizeF(page.width(), page.height() + kPageGap));
    QTextFrameFormat frame = doc->rootFrame()->frameFormat();
    frame.setLeftMargin(margins.left());
    frame.setRightMargin(margins.right());
    frame.setTopMargin(margins.top());
    frame.setBottomMargin(margins.bottom() + kPageGap);
    doc->rootFrame()->setFrameFormat(frame);
    if (kind == Kind::Screenplay || kind == Kind::TitlePage) {
        // El guion se compone con las reglas de corte de STARC (y sus «(MÁS)» y «(CONT.)»). La
        // página de título, con los mismos renglones de 12 puntos, comparte cómo se pinta.
        doc->setDocumentLayout(new ScreenplayLayout(doc));
    }
}
} // namespace

void PageView::composeAhead(Kind _kind, const QString& _fontFamily, qreal _fontSize, const QString& _key, const QString& _text)
{
    dropAhead();
    if (_kind != Kind::Screenplay || _key.isEmpty() || _key == m_key) {
        return; // la composición de Qt no se puede hacer por partes
    }
    auto writer = new WriterItem(_kind, _fontFamily);
    setUp(writer, _fontSize);
    auto layout = static_cast<ScreenplayLayout*>(writer->document()->documentLayout());
    layout->wait();
    writer->setParagraphs(Manuscript::parse(_kind, _text), false);
    m_ahead = { _key, _text, _fontSize, writer };
    if (!m_aheadTimer) {
        m_aheadTimer = new QTimer(this);
        connect(m_aheadTimer, &QTimer::timeout, this, [this] {
            constexpr qreal kSliceMs = 2.5; // cabe entre dos cuadros, también a 120
            auto ahead = static_cast<ScreenplayLayout*>(m_ahead.writer->document()->documentLayout());
            if (ahead->advance(kSliceMs)) {
                m_aheadTimer->stop();
            }
        });
    }
    m_aheadTimer->start(4);
}

void PageView::dropAhead()
{
    if (m_aheadTimer) {
        m_aheadTimer->stop();
    }
    delete m_ahead.writer;
    m_ahead = {};
}

WriterItem* PageView::reset(Kind _kind, const QString& _fontFamily, const QString& _key,
                            bool* _kept, qreal _fontSize)
{
    if (_kept) {
        *_kept = false;
    }
    if (m_writer) {
        scene()->removeItem(m_writer);
        if (m_key.isEmpty()) {
            delete m_writer;
        } else {
            m_kept.prepend({ m_key, m_writer });
        }
        m_writer = nullptr;
    }
    m_key = _key;
    m_cameWith = {};
    m_held = {};
    if (m_pdf) {
        m_pdf->disconnect(this);
        m_pdf.reset();
    }
    if (m_marks) {
        m_marks->disconnect(this);
        m_marks = nullptr;
    }
    m_pdfFile.clear();
    m_picked = {};
    m_pressedPage = -1;
    m_matches.clear();
    m_needle.clear();
    for (int i = 0; i < m_kept.size() && !_key.isEmpty(); ++i) {
        if (m_kept.at(i).first != _key) {
            continue;
        }
        auto writer = m_kept.takeAt(i).second;
        if (writer->kind() != _kind || writer->fontFamily() != _fontFamily) {
            delete writer;
            break;
        }
        m_writer = writer;
        scene()->addItem(m_writer);
        m_writer->setFontSize(_fontSize); // si cambió desde fuera, sin perder el historial
        m_writer->setAids(m_aids);
        updatePageGeometry();
        if (_kept) {
            *_kept = true;
        }
        return m_writer;
    }
    while (m_kept.size() > kKeptWriters) {
        delete m_kept.takeLast().second;
    }
    if (m_ahead.writer && !_key.isEmpty() && m_ahead.key == _key && m_ahead.writer->kind() == _kind
        && m_ahead.writer->fontFamily() == _fontFamily && qFuzzyCompare(m_ahead.fontSize, _fontSize)) {
        m_aheadTimer->stop();
        m_writer = std::exchange(m_ahead.writer, nullptr);
        m_cameWith = m_ahead.text;
        m_ahead = {};
    } else {
        dropAhead();
        m_writer = new WriterItem(_kind, _fontFamily);
        setUp(m_writer, _fontSize);
    }
    scene()->addItem(m_writer);
    auto doc = m_writer->document();

    connect(doc->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this,
            &PageView::updatePageGeometry);
    m_writer->setAids(m_aids);
    connect(m_writer, &WriterItem::cursorMoved, this, &PageView::ensureCursorVisible);
    connect(doc, &QTextDocument::contentsChanged, this, [this] {
        // Después de que el documento se acomode.
        QTimer::singleShot(0, this, &PageView::ensureCursorVisible);
    });
    if (_kind == Kind::Novel || _kind == Kind::Poem) {
        // Comillas colgadas, después de cada cambio (no dentro de él: el documento aún se cierra).
        connect(doc, &QTextDocument::contentsChanged, m_writer, [writer = QPointer<WriterItem>(m_writer)] {
            QTimer::singleShot(0, writer, [writer] {
                if (writer) {
                    writer->hangPunctuation();
                }
            });
        });
    }

    if (auto layout = qobject_cast<ScreenplayLayout*>(doc->documentLayout())) {
        layout->finish(); // lo que se adelantó, en sus hojas
    }
    updatePageGeometry();
    // Cada documento abre desde arriba, no donde se quedó el anterior.
    verticalScrollBar()->setValue(verticalScrollBar()->minimum());
    return m_writer;
}

WriterItem* PageView::writer() const
{
    return m_writer;
}

qreal PageView::zoom() const
{
    return m_zoom;
}

void PageView::setZoom(qreal _zoom)
{
    const qreal zoom = std::clamp(_zoom, kMinZoom, kMaxZoom);
    if (qFuzzyCompare(zoom, m_zoom)) {
        return;
    }
    m_held = {};
    m_zoom = zoom;
    m_sharpen->start();
    Turns::moving(); // lo de segundo plano cede
    setTransform(QTransform::fromScale(m_zoom, m_zoom));
    updatePageGeometry();
    QSettings().setValue(kZoomKey, m_zoom);
    emit zoomChanged(m_zoom);
}

void PageView::zoomIn()
{
    setZoom(m_zoom * 1.1);
}

void PageView::zoomOut()
{
    setZoom(m_zoom / 1.1);
}

void PageView::zoomToWidth()
{
    setZoom((viewport()->width() - 2 * Theme::px24) / widestSheet());
}

int PageView::pageCount() const
{
    return m_pageCount;
}

PageView::Place PageView::place() const
{
    if (m_held.top > -1e6 && m_held.cursor >= 0) {
        return m_held; // todavía nadie lo movió (quizá ni se ha visto)
    }
    return { mapToScene(0, 0).y(), m_writer ? m_writer->textCursor().position() : -1 };
}

void PageView::setPlace(const Place& _place)
{
    if (!m_writer || _place.cursor < 0) {
        return;
    }
    auto cursor = m_writer->textCursor();
    cursor.setPosition(std::min(_place.cursor, m_writer->document()->characterCount() - 1));
    m_writer->setTextCursor(cursor);
    m_held = { _place.top, cursor.position() };
    holdPlace();
}

bool PageView::holdPlace()
{
    if (m_held.cursor < 0) {
        return false;
    }
    if (!m_writer || m_writer->textCursor().position() != m_held.cursor || m_writer->textCursor().hasSelection()) {
        m_held = {};
        return false;
    }
    auto bar = verticalScrollBar();
    const Place held = m_held; // mover la barra no cuenta como que alguien se desplazó
    bar->setValue(bar->value() + qRound((held.top - mapToScene(0, 0).y()) * m_zoom));
    m_held = held;
    return true;
}

void PageView::focusWriter()
{
    if (!m_writer) {
        return;
    }
    if (m_pdf) {
        setFocus(Qt::OtherFocusReason); // para bajar con las teclas
        return;
    }
    scene()->setFocusItem(m_writer);
    setFocus(Qt::OtherFocusReason);
    // Si la vista aún no se ve (se está cambiando de pantalla), el foco no se queda: se
    // repite cuando ya esté a la vista, para escribir sin tener que hacer clic.
    QTimer::singleShot(0, this, [this] {
        if (m_writer && isVisible()) {
            scene()->setFocusItem(m_writer);
            setFocus(Qt::OtherFocusReason);
            ensureCursorVisible();
        }
    });
}

void PageView::showPage(int _page)
{
    if (!m_writer) {
        return;
    }
    m_held = {};
    layoutPageCount(); // compuesto, para que la hoja exista
    const QPointF top = sheetRect(std::clamp(_page, 0, std::max(0, layoutPageCount() - 1))).topLeft();
    const QPointF center = mapToScene(viewport()->rect().center());
    const qreal half = viewport()->height() / 2.0 / qMax(0.05, m_zoom);
    centerOn(QPointF(center.x(), top.y() + half - kPageGap / 2.0));
    if (m_pdf) {
        return;
    }
    // El cursor, al principio de esa hoja: escribir no salta a otra parte.
    auto document = m_writer->document();
    const qreal pageTop = std::clamp(_page, 0, std::max(0, layoutPageCount() - 1)) * document->pageSize().height();
    const QSizeF size = document->pageSize();
    for (qreal y = pageTop + 1; y < pageTop + size.height(); y += 6) {
        const int position = document->documentLayout()->hitTest(QPointF(size.width() / 2, y), Qt::FuzzyHit);
        if (position < 0) {
            continue;
        }
        const QTextBlock block = document->findBlock(position);
        // El primer párrafo que empieza (o sigue) en esta hoja.
        if (document->documentLayout()->blockBoundingRect(block).bottom() > pageTop) {
            QTextCursor cursor(document);
            cursor.setPosition(position);
            cursor.movePosition(QTextCursor::StartOfLine);
            m_writer->setTextCursor(cursor);
            break;
        }
    }
}

void PageView::setSeeThrough(bool _seeThrough)
{
    m_seeThrough = _seeThrough;
    viewport()->setAutoFillBackground(!_seeThrough);
    setAutoFillBackground(!_seeThrough);
    setStyleSheet(_seeThrough ? QStringLiteral("QGraphicsView { background: transparent; border: none; }") : QString());
    viewport()->update();
}

QRectF PageView::pageRectOnScreen(int _page) const
{
    if (!m_writer) {
        return {};
    }
    return mapFromScene(sheetRect(_page)).boundingRect();
}

int PageView::pageAtCenter() const
{
    if (!m_writer) {
        return 0;
    }
    return std::clamp(sheetAt(mapToScene(viewport()->rect().center()).y()), 0, std::max(0, m_pageCount - 1));
}

qreal PageView::pagePitch() const
{
    return PageFormat::pageSize().height() + kPageGap;
}

void PageView::refreshSideScroll()
{
    // Si la hoja cabe, no hay nada que correr a los lados (solo sobraba el aire de sus orillas).
    setHorizontalScrollBarPolicy(widestSheet() * transform().m11() <= viewport()->width()
                                     ? Qt::ScrollBarAlwaysOff
                                     : Qt::ScrollBarAsNeeded);
}

void PageView::resizeEvent(QResizeEvent* _event)
{
    QGraphicsView::resizeEvent(_event);
    refreshSideScroll();
    holdPlace();
}

void PageView::updatePageGeometry()
{
    const int pages = m_writer ? layoutPageCount() : 1;
    setSceneRect(-kSidePadding, -kPageGap, widestSheet() + 2 * kSidePadding, sheetRect(pages - 1).bottom() + 2 * kPageGap);
    refreshSideScroll();
    if (pages != m_pageCount) {
        m_pageCount = pages;
        emit pageCountChanged(pages);
    }
    viewport()->update();
}

void PageView::ensureCursorVisible()
{
    if (m_pdf || !m_writer || !m_writer->hasFocus() || holdPlace()) {
        return;
    }
    // Lo que se toca con el ratón ya está a la vista: mover la hoja haría que el segundo clic (o
    // lo que se está seleccionando) cayera en otra parte. Igual con una selección a la vista.
    if (m_byMouse) {
        return;
    }
    if (m_writer->textCursor().hasSelection()) {
        const QRectF rect = m_writer->mapRectToScene(m_writer->cursorRect());
        if (viewport()->rect().contains(mapFromScene(rect).boundingRect())) {
            return;
        }
    }
    revealCursor();
}

void PageView::setAids(const WritingAids& _aids)
{
    m_aids = _aids;
    if (m_writer) {
        m_writer->setAids(_aids);
    }
}

void PageView::revealCursor()
{
    if (!m_writer || m_pdf) {
        return;
    }
    m_writer->refreshCursorArea();
    const QRectF rect = m_writer->mapRectToScene(m_writer->cursorRect());
    if (m_aids.typewriter && m_writer->hasFocus()) {
        // Máquina de escribir: la línea que se escribe se queda a media pantalla.
        centerOn(mapToScene(viewport()->rect().center()).x(), rect.center().y());
        return;
    }
    // Margen generoso: lo encontrado no debe quedar debajo del widget flotante.
    ensureVisible(rect, 0, int(140 / std::max(m_zoom, 0.1)));
}

void PageView::drawBackground(QPainter* _painter, const QRectF& _rect)
{
    const int first = std::max(0, sheetAt(_rect.top()));
    const int last = std::min(m_pageCount - 1, sheetAt(_rect.bottom()));
    if (!m_seeThrough) {
        // La mesa, en píxeles de la ventana: no se mueve ni crece con las hojas.
        const QRect seen = mapFromScene(_rect).boundingRect().adjusted(-1, -1, 1, 1) & viewport()->rect();
        // Debajo de las hojas no se ve: pintarla ahí era un tercio de este fondo.
        QRegion around(seen);
        for (int i = first; i <= last; ++i) {
            const QRect sheet = mapFromScene(sheetRect(i)).boundingRect();
            around -= sheet.adjusted(3, 3, -3, -3);
        }
        _painter->save();
        _painter->resetTransform();
        for (const QRect& part : around) {
            Desk::instance()->paint(_painter, viewport(), part);
        }
        _painter->restore();
    }

    _painter->setPen(Qt::NoPen);
    for (int i = first; i <= last; ++i) {
        const QRectF sheet = sheetRect(i);
        // Sombra suave alrededor (nunca debajo: ahí no se ve y cuesta) y la hoja.
        for (const auto& [grow, drop, alpha] : { std::tuple{ 9.0, 5.0, 14 }, { 5.0, 3.5, 20 }, { 2.0, 2.0, 34 }, { 0.6, 0.8, 60 } }) {
            const QRectF out = sheet.adjusted(-grow, -grow * 0.6, grow, grow).translated(0, drop);
            const QColor dark(0, 0, 0, alpha);
            _painter->fillRect(QRectF(out.topLeft(), QPointF(sheet.left(), out.bottom())), dark);
            _painter->fillRect(QRectF(QPointF(sheet.right(), out.top()), out.bottomRight()), dark);
            _painter->fillRect(QRectF(QPointF(sheet.left(), sheet.bottom()), QPointF(sheet.right(), out.bottom())), dark);
            if (out.top() < sheet.top()) {
                _painter->fillRect(QRectF(QPointF(sheet.left(), out.top()), sheet.topRight()), dark);
            }
        }
        if (m_pdf) {
            paintPdfSheet(_painter, i);
            _painter->setPen(Qt::NoPen);
            continue;
        }
        // La orilla, suavizada; adentro no hace falta (son los mismos píxeles) y cuesta mucho menos.
        const qreal rim = 3 / std::max(0.01, _painter->transform().m11());
        const QRectF inner = sheet.adjusted(rim, rim, -rim, -rim);
        const qreal lap = rim * 1.5; // se enciman un poco: opaco sobre opaco
        _painter->fillRect(QRectF(sheet.left(), sheet.top(), sheet.width(), lap), kPaper);
        _painter->fillRect(QRectF(sheet.left(), sheet.bottom() - lap, sheet.width(), lap), kPaper);
        _painter->fillRect(QRectF(sheet.left(), sheet.top() + rim / 2, lap, sheet.height() - rim), kPaper);
        _painter->fillRect(QRectF(sheet.right() - lap, sheet.top() + rim / 2, lap, sheet.height() - rim), kPaper);
        const bool smooth = _painter->testRenderHint(QPainter::Antialiasing);
        _painter->setRenderHint(QPainter::Antialiasing, false);
        _painter->fillRect(inner & _rect.adjusted(-rim, -rim, rim, rim), kPaper);
        _painter->setRenderHint(QPainter::Antialiasing, smooth);
    }
}

void PageView::scrollContentsBy(int _dx, int _dy)
{
    QGraphicsView::scrollContentsBy(_dx, _dy);
    if (viewport()->underMouse()) {
        showPointer(viewport()->mapFromGlobal(QCursor::pos())); // lo que pasó debajo del ratón quieto
    }
    viewport()->update();
}

void PageView::drawForeground(QPainter* _painter, const QRectF& _rect)
{
    // Guion: número de página arriba a la derecha desde la segunda, como en la plantilla de STARC.
    if (m_pdf || !m_writer || m_writer->kind() != Kind::Screenplay) {
        return;
    }
    const QSizeF page = PageFormat::pageSize();
    const QMarginsF margins = PageFormat::pageMargins(Kind::Screenplay);
    const qreal pitch = pagePitch();
    const int first = std::max(1, int(std::floor(_rect.top() / pitch)));
    const int last = std::min(m_pageCount - 1, int(std::floor(_rect.bottom() / pitch)));

    QFont font(m_writer->fontFamily());
    font.setPointSizeF(PageFormat::kFontSize);
    _painter->setPen(kInk);

    // Números de escena a la izquierda del encabezado (o a los dos lados, como STARC): cada
    // encabezado es una escena nueva. Recorrer los bloques es barato (la composición ya está
    // hecha) y así el número nunca se queda viejo.
    QFont bold = font;
    bold.setBold(true);
    _painter->setFont(bold);
    const QFontMetricsF metrics(bold);
    const qreal gutter = 0.3 * 72; // separación entre el número y el texto
    int scene = 0;
    for (auto block = m_writer->document()->begin(); block.isValid(); block = block.next()) {
        if (PageFormat::blockType(Kind::Screenplay, block.blockFormat())
            != Manuscript::Block::SceneHeading) {
            continue;
        }
        ++scene;
        const auto layout = block.layout();
        if (!layout || layout->lineCount() == 0) {
            continue;
        }
        const QTextLine line = layout->lineAt(0);
        const qreal top = layout->position().y() + line.y();
        if (top > _rect.bottom() || m_sceneNumbers == SceneNumbers::None) {
            break;
        }
        if (top + line.height() < _rect.top()) {
            continue;
        }
        const qreal baseline = top + line.ascent();
        const QString number = QString::number(scene) + '.';
        _painter->drawText(QPointF(margins.left() - gutter - metrics.horizontalAdvance(number),
                                   baseline),
                           number);
        if (m_sceneNumbers == SceneNumbers::Both) {
            _painter->drawText(QPointF(page.width() - margins.right() + gutter, baseline), number);
        }
    }

    _painter->setFont(font);
    for (int i = first; i <= last; ++i) {
        const QRectF numberRect(0, i * pitch + margins.top() / 2 - PageFormat::kFontSize,
                                page.width() - margins.right(), PageFormat::kFontSize * 2);
        _painter->drawText(numberRect, Qt::AlignRight | Qt::AlignVCenter,
                           QString("%1.").arg(i + 1));
    }
}

int PageView::layoutPageCount() const
{
    if (m_pdf) {
        return std::max(1, m_pdf->count());
    }
    return m_writer ? std::max(1, m_writer->document()->pageCount()) : 0;
}

QVector<qreal> PageView::blockPages() const
{
    QVector<qreal> pages;
    if (!m_writer) {
        return pages;
    }
    auto document = m_writer->document();
    auto layout = document->documentLayout();
    const qreal pitch = pagePitch();
    qreal end = 0;
    for (auto block = document->begin(); block.isValid(); block = block.next()) {
        const QRectF rect = layout->blockBoundingRect(block);
        pages.append(rect.top() / pitch);
        end = rect.bottom() / pitch;
    }
    pages.append(end);
    return pages;
}

void PageView::paintPage(QPainter* _painter, int _page, bool _marks)
{
    if (!m_writer || m_pdf) {
        return;
    }
    if (m_pageCount != layoutPageCount()) {
        updatePageGeometry(); // el número de página de la última hoja depende de esto
    }
    const QSizeF page = PageFormat::pageSize();
    const qreal pitch = pagePitch();
    const QRectF sheet(0, _page * pitch, page.width(), page.height());
    _painter->save();
    _painter->translate(0, -_page * pitch);
    _painter->setClipRect(sheet);
    if (_marks) {
        m_writer->paintMarks(_painter, sheet);
    }
    QAbstractTextDocumentLayout::PaintContext context;
    context.clip = sheet;
    context.cursorPosition = -1;
    context.palette.setColor(QPalette::Text, kInk);
    m_writer->document()->documentLayout()->draw(_painter, context);
    drawForeground(_painter, sheet);
    _painter->restore();
}

PageView::SceneNumbers PageView::sceneNumbers() const
{
    return m_sceneNumbers;
}

void PageView::setSceneNumbers(SceneNumbers _where)
{
    if (m_sceneNumbers == _where) {
        return;
    }
    m_sceneNumbers = _where;
    viewport()->update();
}

bool PageView::handleGesture(QEvent* _event)
{
    if (_event->type() != QEvent::NativeGesture) {
        return false;
    }
    auto gesture = static_cast<QNativeGestureEvent*>(_event);
    switch (gesture->gestureType()) {
    case Qt::BeginNativeGesture:
    case Qt::EndNativeGesture:
        // Aceptar el inicio hace que macOS siga mandando el resto del gesto a esta vista.
        _event->accept();
        return true;
    case Qt::ZoomNativeGesture:
        setZoom(m_zoom * (1.0 + gesture->value()));
        _event->accept();
        return true;
    case Qt::SmartZoomNativeGesture:
        if (std::abs(m_zoom - 1.0) < 0.01) {
            zoomToWidth();
        } else {
            setZoom(1.0);
        }
        _event->accept();
        return true;
    default:
        return false;
    }
}

bool PageView::viewportEvent(QEvent* _event)
{
    if (handleGesture(_event)) {
        return true;
    }
    const bool done = QGraphicsView::viewportEvent(_event);
    switch (_event->type()) {
    case QEvent::Enter:
        showPointer(static_cast<QEnterEvent*>(_event)->position().toPoint());
        break;
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease:
        showPointer(static_cast<QMouseEvent*>(_event)->position().toPoint());
        break;
    default:
        break;
    }
    return done;
}

void PageView::showPointer(const QPoint& _at)
{
    if (scene()->mouseGrabberItem() == m_writer && m_writer) {
        return; // al elegir texto y salirse de la hoja, se sigue eligiendo
    }
    const QPointF at = mapToScene(_at);
    const int sheet = sheetAt(at.y());
    const bool onSheet = m_writer && sheet >= 0 && sheet < m_pageCount && sheetRect(sheet).contains(at);
    if (m_marking || (onSheet && Marker::instance()->isOn() && takesMarker())) {
        // Con el marcatextos en la mano, el puntero es el marcatextos (el autor, 22-dic).
        if (viewport()->cursor().shape() != Qt::BitmapCursor || m_cursorInk != Marker::instance()->color()) {
            m_cursorInk = Marker::instance()->color();
            viewport()->setCursor(Marker::instance()->cursor());
        }
        return;
    }
    if (m_pdf) {
        if (viewport()->cursor().shape() != (onSheet ? Qt::IBeamCursor : Qt::ArrowCursor)) {
            viewport()->setCursor(onSheet ? Qt::IBeamCursor : Qt::ArrowCursor);
        }
        return;
    }
    const Qt::CursorShape shape = !onSheet ? Qt::ArrowCursor
        : Links::at(m_writer->document(), m_writer->mapFromScene(at)).isEmpty() ? Qt::IBeamCursor
                                                                                 : Qt::PointingHandCursor;
    if (viewport()->cursor().shape() != shape) {
        viewport()->setCursor(shape);
    }
}

bool PageView::event(QEvent* _event)
{
    if (_event->type() == QEvent::KeyPress || _event->type() == QEvent::InputMethod) {
        m_held = {}; // se escribe o se mueve el cursor: la hoja vuelve a seguirlo
    }
    // A veces el gesto llega a la vista y no a su área visible.
    if (handleGesture(_event)) {
        return true;
    }
    return QGraphicsView::event(_event);
}

void PageView::wheelEvent(QWheelEvent* _event)
{
    m_held = {};
    // ⌘ + rueda (o pellizco en ratones que lo mandan así) también acerca y aleja.
    if (_event->modifiers() & Qt::ControlModifier) {
        const qreal steps = _event->angleDelta().y() / 120.0;
        setZoom(m_zoom * std::pow(1.1, steps));
        _event->accept();
        return;
    }
    QGraphicsView::wheelEvent(_event);
}

QRectF PageView::sheetRect(int _page) const
{
    if (m_pdf) {
        const int page = std::clamp(_page, 0, std::max(0, int(m_tops.size()) - 1));
        const QSizeF size = m_pdf->size(page);
        return QRectF(QPointF((m_widest - size.width()) / 2, m_tops.value(page)), size);
    }
    return QRectF(QPointF(0, _page * pagePitch()), PageFormat::pageSize());
}

int PageView::sheetAt(qreal _y) const
{
    if (m_pdf) {
        return int(std::upper_bound(m_tops.cbegin(), m_tops.cend(), _y) - m_tops.cbegin()) - 1;
    }
    return int(std::floor(_y / pagePitch()));
}

qreal PageView::widestSheet() const
{
    return m_pdf ? m_widest : PageFormat::pageSize().width();
}

bool PageView::takesMarker() const
{
    return m_pdf || (m_writer && m_aids.marker);
}

void PageView::refreshPdf()
{
    if (!m_pdf) {
        return;
    }
    const auto fresh = PdfPages::of(m_pdf->path());
    if (fresh == m_pdf || !fresh->isValid()) {
        return;
    }
    const int scrolled = verticalScrollBar()->value();
    showPdf(fresh, m_marks, m_pdfFile);
    verticalScrollBar()->setValue(scrolled);
}

void PageView::showPdf(const std::shared_ptr<PdfPages>& _pages, Marks* _marks, const QString& _file)
{
    if (m_pdf) {
        m_pdf->disconnect(this);
    }
    if (m_marks) {
        m_marks->disconnect(this);
    }
    m_pdf = _pages;
    m_marks = _marks;
    m_pdfFile = _file;
    m_tops.clear();
    m_widest = 1;
    qreal y = 0;
    for (int i = 0; i < m_pdf->count(); ++i) {
        m_tops.append(y);
        y += m_pdf->size(i).height() + kPageGap;
        m_widest = std::max(m_widest, m_pdf->size(i).width());
    }
    if (m_writer) {
        m_writer->setTextInteractionFlags(Qt::NoTextInteraction);
        m_writer->hide();
    }
    connect(m_pdf.get(), &PdfPages::pageReady, this, [this](int _page) {
        viewport()->update(mapFromScene(sheetRect(_page)).boundingRect().adjusted(-2, -2, 2, 2));
    });
    connect(m_pdf.get(), &PdfPages::textReady, this, &PageView::pdfTextReady);
    m_pdf->readAhead();
    if (m_marks) {
        connect(m_marks, &Marks::changed, this, [this](const QString& _changed) {
            if (_changed == m_pdfFile) {
                viewport()->update();
            }
        });
    }
    m_pageCount = -1; // que avise aunque sea el mismo número
    updatePageGeometry();
    verticalScrollBar()->setValue(verticalScrollBar()->minimum());
}

void PageView::paintPdfSheet(QPainter* _painter, int _page)
{
    const QRectF sheet = sheetRect(_page);
    auto marks = m_marks ? m_marks->marks(m_pdfFile) : QVector<Mark>();
    const bool here = m_picked.page == _page && !m_picked.strokes.isEmpty();
    if (here && m_marking) {
        Mark wet = m_picked;
        wet.color = Marker::instance()->color();
        marks.append(wet);
    }
    const qreal ratio = _painter->device() ? _painter->device()->devicePixelRatio() : devicePixelRatioF();
    const int pixels = qRound(sheet.width() * _painter->transform().m11() * ratio);
    m_pdf->paint(_painter, sheet, _page, marks, pixels, !m_sharpen->isActive());
    if (here && !m_marking) {
        QColor tint = Theme::color().accent;
        tint.setAlphaF(0.32);
        for (const QRectF& r : m_pdf->strokes(m_picked)) {
            _painter->fillRect(r.translated(sheet.topLeft()), tint);
        }
    }
}

int PageView::pdfPageAt(const QPoint& _at, QPointF* _point) const
{
    const QPointF at = mapToScene(_at);
    const int page = sheetAt(at.y());
    if (!m_pdf || page < 0 || page >= m_pdf->count() || !sheetRect(page).contains(at)) {
        return -1;
    }
    *_point = at - sheetRect(page).topLeft();
    return page;
}

void PageView::copyPicked() const
{
    if (!m_picked.text.isEmpty()) {
        QApplication::clipboard()->setText(m_picked.text.simplified());
    }
}

QPair<int, int> PageView::findInPdf(const QString& _needle, bool _backward, bool _again)
{
    if (!m_pdf || _needle.isEmpty()) {
        m_matches.clear();
        m_needle.clear();
        m_picked = {};
        viewport()->update();
        return {};
    }
    if (_needle != m_needle || !_again || !m_pdf->textIsReady()) {
        // Desde la página que se ve (o donde se iba), como en los demás documentos.
        const Match from = m_match >= 0 && m_match < m_matches.size() ? m_matches.at(m_match) : Match { pageAtCenter(), 0 };
        const bool same = _needle == m_needle;
        m_needle = _needle;
        m_matches.clear();
        for (int page = 0; page < m_pdf->count(); ++page) {
            const QString text = m_pdf->text(page);
            for (qsizetype at = text.indexOf(_needle, 0, Qt::CaseInsensitive); at >= 0;
                 at = text.indexOf(_needle, at + _needle.size(), Qt::CaseInsensitive)) {
                m_matches.append({ page, int(at) });
            }
        }
        m_match = 0;
        while (m_match < m_matches.size()
               && (m_matches.at(m_match).page < from.page
                   || (m_matches.at(m_match).page == from.page && m_matches.at(m_match).start < from.start))) {
            ++m_match;
        }
        if (same && _again) {
            m_match += _backward ? -1 : 1;
        }
    } else {
        m_match += _backward ? -1 : 1;
    }
    if (m_matches.isEmpty()) {
        m_match = -1;
        m_picked = {};
        viewport()->update();
        return {};
    }
    m_match = (m_match % int(m_matches.size()) + int(m_matches.size())) % int(m_matches.size()); // da la vuelta
    m_picked = m_pdf->stretch(m_matches.at(m_match).page, m_matches.at(m_match).start, int(_needle.size()));
    if (const auto strokes = m_pdf->strokes(m_picked); !strokes.isEmpty()) {
        ensureVisible(strokes.first().translated(sheetRect(m_picked.page).topLeft()), 40, int(140 / std::max(m_zoom, 0.1)));
    }
    viewport()->update();
    return { m_match + 1, int(m_matches.size()) };
}

void PageView::mouseMoveEvent(QMouseEvent* _event)
{
    if (!m_pdf || m_pressedPage < 0 || !(_event->buttons() & Qt::LeftButton)) {
        QGraphicsView::mouseMoveEvent(_event);
        return;
    }
    // Más allá de la orilla, la hoja avanza.
    const int y = _event->position().toPoint().y();
    if (y < 0 || y > viewport()->height()) {
        verticalScrollBar()->setValue(verticalScrollBar()->value() + (y < 0 ? y : y - viewport()->height()) / 2);
    }
    const QPointF to = mapToScene(_event->position().toPoint()) - sheetRect(m_pressedPage).topLeft();
    if (m_picked.strokes.isEmpty() && (to - m_pressedAt).manhattanLength() * m_zoom < QApplication::startDragDistance() / 2.0) {
        return; // un clic con el pulso tembloroso no marca nada
    }
    Mark now = m_pdf->between(m_pressedPage, m_pressedAt, to);
    if (!m_marking && now.length == 0) {
        now = {}; // en un escaneado no hay texto que elegir
    }
    if (!(now == m_picked)) {
        m_picked = now;
        viewport()->update();
    }
}

void PageView::keyPressEvent(QKeyEvent* _event)
{
    if (_event->key() == Qt::Key_Escape && Marker::instance()->isOn() && takesMarker()) {
        Marker::instance()->setOn(false);
        return;
    }
    if (m_pdf && _event->matches(QKeySequence::Copy)) {
        copyPicked();
        return;
    }
    if (m_pdf && _event->key() == Qt::Key_Space) {
        verticalScrollBar()->triggerAction(_event->modifiers() & Qt::ShiftModifier ? QAbstractSlider::SliderPageStepSub
                                                                                    : QAbstractSlider::SliderPageStepAdd);
        return;
    }
    QGraphicsView::keyPressEvent(_event);
}

void PageView::contextMenuEvent(QContextMenuEvent* _event)
{
    if (!m_pdf) {
        QGraphicsView::contextMenuEvent(_event);
        return;
    }
    QMenu menu;
    QPointF at;
    const int page = pdfPageAt(_event->pos(), &at);
    const auto marks = m_marks ? m_marks->marks(m_pdfFile) : QVector<Mark>();
    const Mark* mark = page < 0 ? nullptr : PdfPages::markAt(marks, page, at / m_pdf->scale(page));
    menu.addAction(tr("Copiar"), this, &PageView::copyPicked)->setEnabled(!m_picked.text.isEmpty());
    if (mark) {
        menu.addAction(tr("Quitar el subrayado"), this, [this, id = mark->id] { m_marks->erase(m_pdfFile, id); });
    }
    menu.addAction(Marker::instance()->isOn() ? tr("Dejar el marcatextos") : tr("Marcatextos"), Marker::instance(),
                   &Marker::toggle);
    menu.exec(_event->globalPos());
}

void PageView::mousePressEvent(QMouseEvent* _event)
{
    m_held = {};
    if (m_pdf) {
        setFocus(Qt::MouseFocusReason);
        m_picked = {};
        m_pressedPage = -1;
        m_match = -1;
        if (_event->button() == Qt::LeftButton) {
            m_pressedPage = pdfPageAt(_event->position().toPoint(), &m_pressedAt);
            m_marking = m_pressedPage >= 0 && Marker::instance()->isOn() && m_marks;
        }
        viewport()->update();
        _event->accept();
        return;
    }
    // Un clic fuera del texto (en el gris o en el hueco entre hojas) no debe quitarle el foco:
    // deja el cursor en el lugar más cercano del texto.
    if (m_writer && !itemAt(_event->pos())) {
        // Sin focusWriter(): ese además lleva la hoja hasta el cursor.
        scene()->setFocusItem(m_writer);
        setFocus(Qt::MouseFocusReason);
        const QPointF scenePos = mapToScene(_event->pos());
        const int position = m_writer->document()->documentLayout()->hitTest(
            m_writer->mapFromScene(scenePos), Qt::FuzzyHit);
        auto cursor = m_writer->textCursor();
        if (position >= 0) {
            cursor.setPosition(position);
        } else {
            cursor.movePosition(QTextCursor::End);
        }
        m_writer->setTextCursor(cursor);
        m_byMouse = true;
        emit m_writer->cursorMoved();
        m_byMouse = false;
        _event->accept();
        return;
    }
    // Qt desplaza la hoja para enseñar entero un renglón cortado por la orilla: con el clic, no.
    const QPoint still(horizontalScrollBar()->value(), verticalScrollBar()->value());
    QGraphicsView::mousePressEvent(_event);
    horizontalScrollBar()->setValue(still.x());
    verticalScrollBar()->setValue(still.y());
}

void PageView::mouseDoubleClickEvent(QMouseEvent* _event)
{
    if (m_pdf) {
        mousePressEvent(_event);
        return;
    }
    const QPoint still(horizontalScrollBar()->value(), verticalScrollBar()->value());
    QGraphicsView::mouseDoubleClickEvent(_event);
    horizontalScrollBar()->setValue(still.x());
    verticalScrollBar()->setValue(still.y());
}

void PageView::mouseReleaseEvent(QMouseEvent* _event)
{
    if (m_pdf) {
        if (m_marking && m_marks && !m_picked.strokes.isEmpty()) {
            Mark stroke = std::exchange(m_picked, {});
            stroke.color = Marker::instance()->color();
            m_marks->paint(m_pdfFile, stroke, [this](int _page, int _start, int _length) { return m_pdf->stretch(_page, _start, _length); });
        }
        m_marking = false;
        m_pressedPage = -1;
        viewport()->update();
        _event->accept();
        return;
    }
    m_byMouse = true;
    QGraphicsView::mouseReleaseEvent(_event);
    m_byMouse = false;
}
