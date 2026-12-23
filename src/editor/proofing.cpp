#include "proofing.h"

#include "links.h"
#include "theme/glass.h"

#include "document/punctuation.h"
#include "theme/theme.h"

#include <QAbstractTextDocumentLayout>
#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>
#include <QToolTip>

#include <algorithm>

namespace Proofing {

namespace {
// Como en Word: rojo la ortografía, azul la puntuación.
const QColor kSpellingMark("#e5322d");
const QColor kPunctuationMark("#1f6fe5");

Settings s_settings;
int s_generation = 0;
QList<QPointer<Field>>& fields()
{
    static QList<QPointer<Field>> list;
    return list;
}

bool isWordChar(QChar _c)
{
    return _c.isLetterOrNumber() || _c == QLatin1Char('\'') || _c == QChar(0x2019);
}
} // namespace

const Settings& settings()
{
    return s_settings;
}

void setSettings(const Settings& _settings)
{
    s_settings = _settings;
    ++s_generation;
    refreshFields();
}

void refreshFields()
{
    auto& list = fields();
    list.removeAll(nullptr);
    for (const auto& field : std::as_const(list)) {
        if (field->m_overlay) {
            field->m_overlay->update();
        }
    }
}

QColor colorFor(TextIssue::Kind _kind)
{
    return _kind == TextIssue::Kind::Spelling ? kSpellingMark : kPunctuationMark;
}

void drawWave(QPainter* _painter, qreal _x1, qreal _x2, qreal _y, const QColor& _color)
{
    constexpr qreal amplitude = 1.0;
    constexpr qreal step = 2.0;
    QPainterPath path;
    path.moveTo(_x1, _y);
    bool up = true;
    for (qreal x = _x1; x < _x2; x += step) {
        path.lineTo(std::min(x + step, _x2), _y + (up ? -amplitude : amplitude));
        up = !up;
    }
    QPen pen(_color, 0.75);
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::RoundCap);
    _painter->save();
    _painter->setRenderHint(QPainter::Antialiasing, true);
    _painter->setBrush(Qt::NoBrush);
    _painter->strokePath(path, pen);
    _painter->restore();
}

QPair<int, int> displaySpan(const QString& _text, const TextIssue& _issue)
{
    int start = std::clamp(_issue.start, 0, int(_text.size()));
    int end = std::clamp(_issue.start + std::max(1, _issue.length), start, int(_text.size()));
    if (_issue.kind == TextIssue::Kind::Spelling) {
        return { start, end - start };
    }
    if (_issue.spanLength > 0) {
        start = std::clamp(_issue.spanStart, 0, int(_text.size()));
        end = std::clamp(_issue.spanStart + _issue.spanLength, start, int(_text.size()));
    }
    // Siempre palabras enteras (el autor, 22-dic: la onda se quedaba en una letra o en una sola palabra): si el aviso trae
    // letras, hasta la orilla de sus palabras; si solo son espacios o signos, con lo que hay a los dos lados.
    while (end < _text.size() && end > start && isWordChar(_text.at(end)) && isWordChar(_text.at(end - 1))) {
        ++end;
    }
    while (start > 0 && start < end && isWordChar(_text.at(start - 1)) && isWordChar(_text.at(start))) {
        --start;
    }
    bool letters = false;
    bool blank = true;
    for (int i = start; i < end; ++i) {
        letters = letters || _text.at(i).isLetterOrNumber();
        blank = blank && _text.at(i).isSpace();
    }
    if (!letters) {
        int left = start;
        while (left > 0 && _text.at(left - 1).isSpace()) {
            --left;
        }
        const bool wordBefore = left > 0 && isWordChar(_text.at(left - 1));
        while (left > 0 && !_text.at(left - 1).isSpace() && isWordChar(_text.at(left - 1)) == wordBefore) {
            --left;
        }
        int right = end;
        while (blank && right < _text.size() && _text.at(right).isSpace()) {
            ++right;
        }
        if (right < _text.size() && !_text.at(right).isSpace()) {
            const bool wordAfter = isWordChar(_text.at(right));
            while (right < _text.size() && !_text.at(right).isSpace() && isWordChar(_text.at(right)) == wordAfter) {
                ++right;
            }
        }
        start = left;
        end = std::max(right, end);
    }
    // Los espacios de las orillas no llevan onda.
    while (end > start + 1 && _text.at(end - 1).isSpace()) {
        --end;
    }
    while (start < end - 1 && _text.at(start).isSpace()) {
        ++start;
    }
    return { start, end - start };
}

QVector<Mark> marks(const QString& _text, const QVector<TextIssue>& _issues)
{
    QVector<Mark> result;
    // Donde hay una falta manda el rojo; el azul sigue a los lados. Dos ondas encimadas no se leían.
    for (const auto& issue : _issues) {
        if (issue.kind == TextIssue::Kind::Spelling) {
            result.append({ issue.start, issue.length, issue.kind });
        }
    }
    const int reds = int(result.size());
    for (const auto& issue : _issues) {
        if (issue.kind == TextIssue::Kind::Spelling) {
            continue;
        }
        const auto span = displaySpan(_text, issue);
        int from = span.first;
        const int end = span.first + span.second;
        for (int i = 0; i < reds && from < end; ++i) {
            const int redStart = result.at(i).start;
            const int redEnd = redStart + result.at(i).length;
            if (redEnd <= from || redStart >= end) {
                continue;
            }
            if (redStart > from) {
                result.append({ from, redStart - from, issue.kind });
            }
            from = redEnd;
        }
        if (from < end) {
            result.append({ from, end - from, issue.kind });
        }
    }
    return result;
}

QVector<TextIssue> issuesAt(const QString& _text, const QVector<TextIssue>& _issues, int _position)
{
    QVector<QPair<int, TextIssue>> found;
    for (const auto& issue : _issues) {
        const auto span = displaySpan(_text, issue);
        if (_position >= span.first && _position <= span.first + span.second) {
            // Primero la palabra mal escrita; luego, el aviso más preciso.
            found.append({ issue.kind == TextIssue::Kind::Spelling ? 0 : span.second, issue });
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& _a, const auto& _b) { return _a.first < _b.first; });
    QVector<TextIssue> result;
    for (const auto& [size, issue] : std::as_const(found)) {
        result.append(issue);
    }
    return result;
}

QString tooltip(const TextIssue& _issue)
{
    QString tip = _issue.message;
    if (_issue.kind == TextIssue::Kind::Spelling) {
        tip += QStringLiteral("\nClic derecho para ver sugerencias.");
    } else if (_issue.hasReplacement) {
        tip += QStringLiteral("\nClic derecho para corregir.");
    }
    return tip;
}

void fillMenu(QMenu* _menu, const QString& _text, const QVector<TextIssue>& _issues,
              const std::function<void(const TextIssue&, const QString&)>& _replace,
              const std::function<void(const TextIssue&)>& _ignore, const std::function<void()>& _refresh)
{
    for (const auto& issue : _issues) {
        if (!_menu->isEmpty()) {
            _menu->addSeparator();
        }
        fillMenu(_menu, _text, issue, [_replace, issue](const QString& _new) { _replace(issue, _new); },
                 [_ignore, issue] { _ignore(issue); }, _refresh);
    }
}

void fillMenu(QMenu* _menu, const QString& _text, const TextIssue& _issue,
              const std::function<void(const QString&)>& _replace,
              const std::function<void()>& _ignore, const std::function<void()>& _refresh)
{
    const QString word = _text.mid(_issue.start, _issue.length);
    if (_issue.kind == TextIssue::Kind::Spelling) {
        const auto suggestions = Spelling::instance().suggestions(word);
        if (suggestions.isEmpty()) {
            _menu->addAction(QObject::tr("Sin sugerencias"))->setEnabled(false);
        }
        for (const QString& suggestion : suggestions) {
            auto action = _menu->addAction(suggestion);
            QObject::connect(action, &QAction::triggered, _menu,
                             [_replace, suggestion] { _replace(suggestion); });
            QFont bold = action->font();
            bold.setBold(true);
            action->setFont(bold);
        }
        _menu->addSeparator();
        QObject::connect(_menu->addAction(QObject::tr("Añadir «%1» al diccionario").arg(word)),
                         &QAction::triggered, _menu, [word, _refresh] {
                             Spelling::instance().addToPersonal(word);
                             _refresh();
                             refreshFields();
                         });
        QObject::connect(_menu->addAction(QObject::tr("Ignorar «%1» por ahora").arg(word)),
                         &QAction::triggered, _menu, [word, _refresh] {
                             Spelling::instance().ignore(word);
                             _refresh();
                             refreshFields();
                         });
    } else {
        if (_issue.hasReplacement) {
            const QString current = _text.mid(_issue.replaceStart(), _issue.replaceLength());
            QString label = _issue.fixLabel;
            if (label.isEmpty()) {
                if (_issue.replacement.trimmed().isEmpty() && !_issue.replacement.isEmpty()) {
                    label = QObject::tr("Dejar un espacio");
                } else if (_issue.replacement.isEmpty()) {
                    label = current.trimmed().isEmpty()
                        ? QObject::tr("Quitar el espacio")
                        : QObject::tr("Quitar «%1»").arg(current.trimmed());
                } else {
                    label = QObject::tr("Cambiar por «%1»").arg(_issue.replacement.trimmed());
                }
            }
            const QString replacement = _issue.replacement;
            auto action = _menu->addAction(label);
            QFont bold = action->font();
            bold.setBold(true);
            action->setFont(bold);
            QObject::connect(action, &QAction::triggered, _menu,
                             [_replace, replacement] { _replace(replacement); });
        }
        _menu->addAction(_issue.message)->setEnabled(false);
        _menu->addSeparator();
        QObject::connect(_menu->addAction(QObject::tr("Ignorar este aviso")), &QAction::triggered,
                         _menu, [_ignore, _refresh] {
                             _ignore();
                             _refresh();
                         });
    }
}

QVector<TextIssue> check(const QString& _text, bool _sentenceStart)
{
    QVector<TextIssue> issues;
    if (_text.trimmed().isEmpty()) {
        return issues;
    }
    if (s_settings.spelling && Spelling::instance().isLoaded()) {
        issues += Spelling::instance().check(_text, s_settings.knownWords, s_settings.skipUppercase);
    }
    if (s_settings.punctuation) {
        Punctuation::Options options;
        options.sentenceStart = _sentenceStart;
        issues += Punctuation::check(_text, options);
    }
    std::stable_sort(issues.begin(), issues.end(),
                     [](const TextIssue& _a, const TextIssue& _b) { return _a.start < _b.start; });
    return issues;
}

// ---------------------------------------------------------------------------------------------

/** Una lámina transparente encima del campo: ahí se pinta la onda. No recibe el ratón. */
class FieldOverlay : public QWidget
{
public:
    FieldOverlay(Field* _field, QWidget* _parent)
        : QWidget(_parent)
        , m_field(_field)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(_parent->rect());
        show();
        raise();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        m_field->paint(&painter);
    }

private:
    Field* m_field;
};

Field::Field(QWidget* _edit, bool _sentenceStart)
    : QObject(_edit)
    , m_sentenceStart(_sentenceStart)
{
    fields().append(this);
}

void Field::attach(QPlainTextEdit* _edit, bool _sentenceStart)
{
    if (!_edit || of(_edit)) {
        return;
    }
    auto field = new Field(_edit, _sentenceStart);
    field->m_plain = _edit;
    auto viewport = _edit->viewport();
    auto links = new Links::Painter(_edit->document(), &Links::onGlass);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, links, &QSyntaxHighlighter::rehighlight);
    viewport->setMouseTracking(true);
    field->m_overlay = new FieldOverlay(field, viewport);
    viewport->installEventFilter(field);
    _edit->installEventFilter(field);
    auto overlay = field->m_overlay;
    auto follow = [overlay, viewport] {
        // Al desplazarse, el visor mueve a sus hijos: la lámina vuelve a cubrirlo entero.
        overlay->setGeometry(viewport->rect());
        overlay->update();
    };
    connect(_edit, &QPlainTextEdit::textChanged, overlay, follow);
    connect(_edit->verticalScrollBar(), &QScrollBar::valueChanged, overlay, follow);
    connect(_edit->horizontalScrollBar(), &QScrollBar::valueChanged, overlay, follow);
}

void Field::attach(QLineEdit* _edit, bool _sentenceStart)
{
    if (!_edit || of(_edit)) {
        return;
    }
    auto field = new Field(_edit, _sentenceStart);
    field->m_line = _edit;
    field->m_overlay = new FieldOverlay(field, _edit);
    _edit->installEventFilter(field);
    auto overlay = field->m_overlay;
    connect(_edit, &QLineEdit::textChanged, overlay, qOverload<>(&QWidget::update));
    connect(_edit, &QLineEdit::cursorPositionChanged, overlay, qOverload<>(&QWidget::update));
}

Field* Field::of(QWidget* _edit)
{
    return _edit ? _edit->findChild<Field*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
}

void Field::setHistory(std::function<void(bool)> _travel, std::function<bool(bool)> _can)
{
    m_travel = std::move(_travel);
    m_can = std::move(_can);
}

QMenu* Field::standardMenu(const QPoint& _point)
{
    QMenu* menu = m_plain ? m_plain->createStandardContextMenu(_point)
                          : (m_line ? m_line->createStandardContextMenu() : nullptr);
    if (!menu || !m_travel) {
        return menu;
    }
    for (auto action : menu->actions()) {
        const bool back = action->objectName() == QLatin1String("edit-undo");
        if (back || action->objectName() == QLatin1String("edit-redo")) {
            QObject::disconnect(action, &QAction::triggered, nullptr, nullptr);
            action->setEnabled(m_can(back));
            connect(action, &QAction::triggered, this, [this, back] { m_travel(back); });
        }
    }
    return menu;
}

QString Field::text() const
{
    if (m_plain) {
        return m_plain->toPlainText();
    }
    return m_line ? m_line->text() : QString();
}

QString Field::ignoreKey(const TextIssue& _issue) const
{
    return _issue.message + "|" + text().mid(std::max(0, _issue.start - 12), _issue.length + 24);
}

QVector<TextIssue> Field::issues()
{
    const QString current = text();
    const int generation = s_generation * 100000 + Spelling::instance().generation();
    if (current == m_cachedText && generation == m_cachedGeneration) {
        return m_cached;
    }
    m_cachedText = current;
    m_cachedGeneration = generation;
    m_cached.clear();
    QVector<TextIssue> found;
    if (m_plain) {
        // Párrafo por párrafo, con la posición en el texto entero.
        for (auto block = m_plain->document()->begin(); block.isValid(); block = block.next()) {
            for (auto issue : check(block.text(), m_sentenceStart)) {
                issue.start += block.position();
                found.append(issue);
            }
        }
    } else {
        found = check(current, m_sentenceStart);
    }
    for (const auto& issue : std::as_const(found)) {
        if (issue.kind == TextIssue::Kind::Spelling || !m_ignored.contains(ignoreKey(issue))) {
            m_cached.append(issue);
        }
    }
    return m_cached;
}

int Field::positionAt(const QPoint& _point) const
{
    if (m_plain) {
        return m_plain->cursorForPosition(_point).position();
    }
    return m_line ? m_line->cursorPositionAt(_point) : -1;
}

QVector<TextIssue> Field::issuesAt(const QPoint& _point)
{
    // La onda va debajo de la letra: un clic en ella puede caer ya en el renglón de abajo.
    for (const int up : { 0, 5 }) {
        const int position = positionAt(_point - QPoint(0, up));
        if (position >= 0) {
            const auto found = Proofing::issuesAt(text(), issues(), position);
            if (!found.isEmpty()) {
                return found;
            }
        }
    }
    return {};
}

void Field::paint(QPainter* _painter)
{
    const auto found = issues();
    if (found.isEmpty()) {
        return;
    }
    const QString current = text();

    if (m_plain) {
        const int caret = m_plain->hasFocus() ? m_plain->textCursor().position() : -1;
        for (const auto& issue : marks(current, found)) {
            const int from = issue.start;
            const int to = issue.start + issue.length;
            // La palabra que se está escribiendo no se marca.
            if (issue.kind == TextIssue::Kind::Spelling && caret >= from && caret <= to) {
                continue;
            }
            QTextBlock block = m_plain->document()->findBlock(from);
            auto layout = block.layout();
            if (!block.isValid() || !layout || layout->lineCount() == 0) {
                continue;
            }
            // Dónde queda el bloque en el visor: el cursor al principio del bloque no es
            // ambiguo (siempre en su primera línea).
            QTextCursor head(block);
            const QRect headRect = m_plain->cursorRect(head);
            const QTextLine first = layout->lineAt(0);
            const qreal originX = headRect.left() - first.cursorToX(0);
            const qreal originY = headRect.top() - first.y();
            const int a = from - block.position();
            const int b = to - block.position();
            for (int i = 0; i < layout->lineCount(); ++i) {
                const QTextLine line = layout->lineAt(i);
                const int x1i = std::max(a, line.textStart());
                const int x2i = std::min(b, line.textStart() + line.textLength());
                if (x1i >= x2i) {
                    continue;
                }
                const qreal y = originY + line.y() + line.ascent() + 2.2;
                drawWave(_painter, originX + line.cursorToX(x1i), originX + line.cursorToX(x2i), y,
                         colorFor(issue.kind));
            }
        }
        return;
    }

    if (!m_line || current.isEmpty() || m_line->echoMode() != QLineEdit::Normal) {
        return;
    }
    // QLineEdit no dice dónde dibuja cada letra; se calcula con la métrica y se ancla con
    // la primera letra (cursorPositionAt sí es público): así vale aunque el texto se corra.
    const QFontMetricsF metrics(m_line->font());
    const int middle = m_line->height() / 2;
    // La primera letra que se ve (si el texto se corrió, no es la primera del texto) y el
    // punto donde el cursor pasa a la siguiente: la mitad de esa letra.
    const int seen = std::clamp(m_line->cursorPositionAt(QPoint(0, middle)), 0,
                                int(current.size()) - 1);
    int boundary = -1;
    for (int x = 0; x < m_line->width(); ++x) {
        if (m_line->cursorPositionAt(QPoint(x, middle)) > seen) {
            boundary = x;
            break;
        }
    }
    if (boundary < 0) {
        return;
    }
    const qreal base = boundary - metrics.horizontalAdvance(current.left(seen))
        - metrics.horizontalAdvance(current.mid(seen, 1)) / 2.0;
    const qreal y = (m_line->height() + metrics.ascent() - metrics.descent()) / 2.0 + 2.2;
    const int caret = m_line->hasFocus() ? m_line->cursorPosition() : -1;
    _painter->setClipRect(m_line->rect().adjusted(2, 0, -2, 0));
    for (const auto& issue : marks(current, found)) {
        const int from = issue.start;
        const int to = issue.start + issue.length;
        if (issue.kind == TextIssue::Kind::Spelling && caret >= from && caret <= to) {
            continue;
        }
        const qreal x1 = base + metrics.horizontalAdvance(current.left(from));
        const qreal x2 = base + metrics.horizontalAdvance(current.left(to));
        drawWave(_painter, x1, x2, y, colorFor(issue.kind));
    }
}

void Field::replace(const TextIssue& _issue, const QString& _text)
{
    if (m_plain) {
        QTextCursor cursor(m_plain->document());
        cursor.setPosition(_issue.replaceStart());
        cursor.setPosition(_issue.replaceStart() + _issue.replaceLength(), QTextCursor::KeepAnchor);
        cursor.insertText(_text);
    } else if (m_line) {
        // Como si se escribiera: el campo avisa (textEdited) y se guarda.
        m_line->setSelection(_issue.replaceStart(), _issue.replaceLength());
        m_line->insert(_text);
    }
}

QString Field::linkAt(const QPoint& _point) const
{
    if (!m_plain) {
        return {};
    }
    const auto cursor = m_plain->cursorForPosition(_point);
    const int at = cursor.positionInBlock();
    for (const auto& link : Links::find(cursor.block().text())) {
        if (at < link.start || at > link.start + link.length) {
            continue;
        }
        // La letra más cercana puede estar lejos: el punto tiene que caer en su renglón y entre sus orillas.
        const QRect here = m_plain->cursorRect(cursor);
        QTextCursor edge(cursor.block());
        edge.setPosition(cursor.block().position() + link.start);
        const QRect from = m_plain->cursorRect(edge);
        edge.setPosition(cursor.block().position() + link.start + link.length);
        const QRect to = m_plain->cursorRect(edge);
        const bool inside = _point.y() >= here.top() && _point.y() <= here.bottom()
            && (here.top() > from.top() || _point.x() >= from.left())
            && (here.top() < to.top() || _point.x() <= to.left());
        return inside ? link.url : QString();
    }
    return {};
}

bool Field::eventFilter(QObject* _watched, QEvent* _event)
{
    switch (_event->type()) {
    case QEvent::MouseButtonPress: {
        const auto mouse = static_cast<QMouseEvent*>(_event);
        m_pressedLink = m_plain && _watched == m_plain->viewport() && mouse->button() == Qt::LeftButton
                && mouse->modifiers() == Qt::NoModifier
            ? linkAt(mouse->position().toPoint())
            : QString();
        break;
    }
    case QEvent::MouseButtonDblClick:
        m_pressedLink.clear();
        break;
    case QEvent::MouseMove:
        if (m_plain && _watched == m_plain->viewport()) {
            const auto mouse = static_cast<QMouseEvent*>(_event);
            const auto shape = mouse->buttons() == Qt::NoButton && !linkAt(mouse->position().toPoint()).isEmpty()
                ? Qt::PointingHandCursor
                : Qt::IBeamCursor;
            if (m_plain->viewport()->cursor().shape() != shape) {
                m_plain->viewport()->setCursor(shape);
            }
        }
        break;
    case QEvent::MouseButtonRelease:
        // Un clic en un vínculo lo abre; arrastrar sobre él elige texto, como siempre.
        if (const QString link = std::exchange(m_pressedLink, {}); !link.isEmpty() && !m_plain->textCursor().hasSelection()
            && linkAt(static_cast<QMouseEvent*>(_event)->position().toPoint()) == link) {
            Links::open(link);
        }
        break;
    case QEvent::Resize:
    case QEvent::Show:
        // La lámina cubre el visor (o el campo de una línea) entero, crezca como crezca.
        if (m_overlay && m_overlay->parentWidget()) {
            m_overlay->setGeometry(m_overlay->parentWidget()->rect());
        }
        break;
    case QEvent::FocusIn:
    case QEvent::FocusOut:
        if (m_overlay) {
            m_overlay->update();
        }
        break;
    case QEvent::ToolTip: {
        auto help = static_cast<QHelpEvent*>(_event);
        if (const auto found = issuesAt(help->pos()); !found.isEmpty()) {
            QToolTip::showText(help->globalPos(), tooltip(found.first()), static_cast<QWidget*>(_watched));
            return true;
        }
        break;
    }
    case QEvent::ContextMenu: {
        auto event = static_cast<QContextMenuEvent*>(_event);
        const auto found = issuesAt(event->pos());
        if (found.isEmpty()) {
            // Sin aviso: el menú de siempre, pero sin los iconos que le pone Qt.
            QMenu* standard = standardMenu(event->pos());
            if (!standard) {
                break;
            }
            Theme::tidyMenu(standard);
            standard->exec(event->globalPos());
            delete standard;
            return true;
        }
        // Las sugerencias arriba; abajo, el menú de siempre (cortar, copiar, pegar).
        QMenu menu;
        QPointer<Field> self(this);
        fillMenu(&menu, text(), found,
                 [self](const TextIssue& _issue, const QString& _text) {
                     if (self) {
                         self->replace(_issue, _text);
                     }
                 },
                 [self](const TextIssue& _issue) {
                     if (self) {
                         self->m_ignored.insert(self->ignoreKey(_issue));
                         self->m_cachedGeneration = -1;
                     }
                 },
                 [self] {
                     if (self && self->m_overlay) {
                         self->m_cachedGeneration = -1;
                         self->m_overlay->update();
                     }
                 });
        QMenu* standard = standardMenu(event->pos());
        if (standard) {
            standard->setParent(&menu, standard->windowFlags());
            menu.addSeparator();
            menu.addActions(standard->actions());
        }
        Theme::tidyMenu(&menu);
        menu.exec(event->globalPos());
        return true;
    }
    default:
        break;
    }
    return QObject::eventFilter(_watched, _event);
}

} // namespace Proofing
