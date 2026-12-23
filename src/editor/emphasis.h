#pragma once

#include "document/manuscript.h"

#include <QFont>
#include <QTextCharFormat>
#include <QTextFormat>

class QPlainTextEdit;
class QTextCursor;

/**
 * Negritas, itálicas y subrayados escritos por el autor, en cualquier texto editable: las hojas
 * (WriterItem) y los cuadros de varias líneas (fichas, logline).
 *
 * El énfasis propio va como propiedad del formato de carácter, aparte del que ya trae el bloque
 * (el encabezado de escena es negrita por sí mismo): así, al cambiar el tipo de bloque, lo
 * propio se conserva y lo del bloque cambia. En el .md va con las marcas de
 * Manuscript::encodeInline.
 */
namespace Emphasis {

constexpr int kProperty = QTextFormat::UserProperty + 20;

inline int of(const QTextCharFormat& _format)
{
    return _format.intProperty(kProperty);
}

/**
 * La tinta del marcatextos (desde 1, en el orden de Marker::inks) viaja con el énfasis, en los bits de arriba: así la
 * conserva todo lo que ya conservaba una negrita (cambiar el tipo de bloque, mover, ⌘Z). Al .md no va: kOnlyStyle.
 */
constexpr int kOnlyStyle = 0x7;
constexpr int kInkShift = 8;
inline int inkOf(int _style) { return (_style >> kInkShift) & 0xf; }
inline int withInk(int _style, int _ink) { return (_style & ~(0xf << kInkShift)) | (_ink << kInkShift); }

/** El formato base con el énfasis encima. */
inline QTextCharFormat applied(QTextCharFormat _base, int _style)
{
    _base.setProperty(kProperty, _style);
    if (_style & Manuscript::Bold) {
        _base.setFontWeight(QFont::Bold);
    }
    if (_style & Manuscript::Italic) {
        _base.setFontItalic(true);
    }
    if (_style & Manuscript::Underline) {
        _base.setFontUnderline(true);
    }
    return _base;
}

/** Pone en el cuadro un texto con marcas (una línea, un párrafo). */
void setMarkdown(QPlainTextEdit* _edit, const QString& _markdown);
/** El texto del cuadro con sus marcas. */
QString markdown(const QPlainTextEdit* _edit);
/** ⌘B, ⌘I, ⌘U en un cuadro: sobre la selección o sobre lo que se escriba después. */
void toggle(QPlainTextEdit* _edit, Manuscript::Style _style);
/** Lo mismo sobre un cursor de cualquier documento (las notas del corcho). */
void toggle(QTextCursor& _cursor, Manuscript::Style _style);
/** El texto sin marcas (para mostrarlo donde no se edita: la tarjeta del proyecto). */
QString plain(const QString& _markdown);

} // namespace Emphasis
