#include "emphasis.h"

#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

namespace Emphasis {

namespace {
// Los cuadros se leen y escriben como prosa: **negrita**, *itálica*, <u>subrayado</u>.
constexpr auto kKind = Manuscript::Kind::Novel;
} // namespace

void setMarkdown(QPlainTextEdit* _edit, const QString& _markdown)
{
    if (!_markdown.contains('*') && !_markdown.contains('<') && !_markdown.contains('\\')) {
        _edit->setPlainText(_markdown);
        return;
    }
    _edit->clear();
    QTextCursor cursor(_edit->document());
    const QTextCharFormat base = cursor.charFormat();
    const QStringList lines = _markdown.split('\n');
    for (int i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            cursor.insertBlock();
        }
        const auto paragraph
            = Manuscript::decodeInline(kKind, Manuscript::Block::Paragraph, lines.at(i));
        int position = 0;
        for (const auto& span : paragraph.spans) {
            if (span.start > position) {
                cursor.insertText(paragraph.text.mid(position, span.start - position), base);
            }
            cursor.insertText(paragraph.text.mid(span.start, span.length),
                              applied(base, span.style));
            position = span.start + span.length;
        }
        cursor.insertText(paragraph.text.mid(position), base);
    }
    _edit->document()->clearUndoRedoStacks();
    _edit->moveCursor(QTextCursor::Start);
}

QString markdown(const QPlainTextEdit* _edit)
{
    QStringList lines;
    for (auto block = _edit->document()->begin(); block.isValid(); block = block.next()) {
        Manuscript::Paragraph paragraph;
        paragraph.text = block.text();
        QVector<Manuscript::Span> spans;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            if (fragment.isValid() && of(fragment.charFormat()) != 0) {
                spans.append({ fragment.position() - block.position(), fragment.length(),
                               of(fragment.charFormat()) });
            }
        }
        paragraph.spans = Manuscript::normalizedSpans(spans, paragraph.text.size());
        // Sin énfasis, el texto tal cual: un cuadro que no se tocó guarda lo mismo que había.
        lines.append(paragraph.spans.isEmpty() ? paragraph.text
                                               : Manuscript::encodeInline(kKind, paragraph));
    }
    return lines.join('\n');
}

void toggle(QPlainTextEdit* _edit, Manuscript::Style _style)
{
    auto cursor = _edit->textCursor();
    toggle(cursor, _style);
    _edit->setTextCursor(cursor);
}

void toggle(QTextCursor& cursor, Manuscript::Style _style)
{
    if (!cursor.hasSelection()) {
        auto format = cursor.charFormat();
        const int style = of(format) ^ _style;
        QTextCharFormat base;
        format = applied(base, style);
        if (!(style & Manuscript::Bold)) {
            format.setFontWeight(QFont::Normal);
        }
        format.setFontItalic(style & Manuscript::Italic);
        format.setFontUnderline(style & Manuscript::Underline);
        cursor.setCharFormat(format);
        return;
    }
    const int start = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    auto doc = cursor.document();
    bool everywhere = true;
    struct Piece {
        int from;
        int to;
        int style;
    };
    QVector<Piece> pieces;
    for (auto block = doc->findBlock(start); block.isValid() && block.position() < end;
         block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const int from = qMax(start, fragment.position());
            const int to = qMin(end, fragment.position() + fragment.length());
            if (from < to) {
                const int style = of(fragment.charFormat());
                everywhere = everywhere && (style & _style);
                pieces.append({ from, to, style });
            }
        }
    }
    cursor.beginEditBlock();
    for (const auto& piece : pieces) {
        const int style = everywhere ? (piece.style & ~_style) : (piece.style | _style);
        QTextCharFormat format = applied(QTextCharFormat(), style);
        format.setFontWeight(style & Manuscript::Bold ? QFont::Bold : QFont::Normal);
        format.setFontItalic(style & Manuscript::Italic);
        format.setFontUnderline(style & Manuscript::Underline);
        QTextCursor part(doc);
        part.setPosition(piece.from);
        part.setPosition(piece.to, QTextCursor::KeepAnchor);
        part.mergeCharFormat(format);
    }
    cursor.endEditBlock();
}

QString plain(const QString& _markdown)
{
    QStringList lines;
    for (const QString& line : _markdown.split('\n')) {
        lines.append(Manuscript::decodeInline(kKind, Manuscript::Block::Paragraph, line).text);
    }
    return lines.join('\n');
}

} // namespace Emphasis
