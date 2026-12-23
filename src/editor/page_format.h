#pragma once

#include "document/manuscript.h"

#include <QMarginsF>
#include <QSizeF>
#include <QTextBlockFormat>
#include <QTextCharFormat>

/**
 * Medidas de la página y de cada bloque, en puntos (72 por pulgada).
 *
 * Guion: plantilla "us" (carta) de STARC, src/corelib/templates/screenplay/us en el fork:
 * página 38.1/25.4/25.4/25.4 mm (izquierda, arriba, derecha, abajo), interlineado sencillo
 * fijo a 12 pt (6 renglones por pulgada) y los márgenes de cada bloque de esa plantilla.
 *
 * Novela y poema: Times New Roman 12 pt, interlineado doble, márgenes de 1 pulgada y sangría
 * de primera línea de 1.25 cm, sin espacio extra entre párrafos.
 *
 * Portada: la hoja del guion (márgenes de STARC) con renglones fijos de 12 pt, cada uno
 * alineado a la izquierda, al centro o a la derecha.
 */
namespace PageFormat {

constexpr qreal kPointsPerMm = 72.0 / 25.4;
constexpr qreal kFontSize = 12.0;

/** Carta: 8.5 × 11 pulgadas. Por ahora, el único tamaño. */
QSizeF pageSize();
QMarginsF pageMargins(Manuscript::Kind _kind);

/** El formato de párrafo de un bloque. Lleva el tipo de bloque guardado como propiedad. */
QTextBlockFormat blockFormat(Manuscript::Kind _kind, Manuscript::Block _block);
QTextCharFormat charFormat(Manuscript::Kind _kind, Manuscript::Block _block,
                           const QString& _fontFamily);

/** La alineación propia de un párrafo (novela y poema) va como propiedad del formato. */
inline constexpr int kAlignProperty = QTextFormat::UserProperty + 7;
/** Un personaje cuyo diálogo va a la derecha del de arriba (diálogo dual). */
inline constexpr int kDualProperty = QTextFormat::UserProperty + 8;
/**
 * El diálogo dual, como lo compone Final Draft (medido el 22-dic en tres guiones suyos: Obsession, I Play
 * Rocky y The Nines): dos columnas de 2 7/8" (7,3 cm) desde la orilla de la acción, con 1/4" (6,35 mm)
 * entre ellas; el nombre, centrado en la suya; diálogo y acotación, a todo el ancho de la columna.
 */
constexpr qreal kDualColumn = 2.875 * 72;
constexpr qreal kDualRight = (2.875 + 0.25) * 72;
/** Le pone al formato la alineación _align (Natural = la de su tipo, con su sangría). */
void applyAlign(Manuscript::Kind _kind, Manuscript::Block _block, Manuscript::Align _align,
                QTextBlockFormat& _format);
/** La alineación propia guardada en el formato (Natural si no tiene). */
Manuscript::Align alignOf(const QTextBlockFormat& _format);
/** La que se ve: la propia o, si no tiene, la de su tipo. */
Manuscript::Align shownAlign(Manuscript::Kind _kind, const QTextBlockFormat& _format);

/** El tipo guardado en un formato de párrafo (el del documento si no tiene). */
Manuscript::Block blockType(Manuscript::Kind _kind, const QTextBlockFormat& _format);

// Saltos del guion, con las reglas por defecto de STARC (settings_storage.cpp en el fork).
/** Al pulsar Enter al final de un bloque con texto: el tipo del bloque nuevo. */
Manuscript::Block nextOnEnter(Manuscript::Block _current);
/** Al pulsar Tab al final de un bloque con texto: el tipo del bloque nuevo. */
Manuscript::Block nextOnTab(Manuscript::Block _current);
/** Al pulsar Enter en un bloque vacío: a qué tipo cambia. */
Manuscript::Block changeOnEnter(Manuscript::Block _current);
/** Al pulsar Tab en un bloque vacío: a qué tipo cambia. */
Manuscript::Block changeOnTab(Manuscript::Block _current);

} // namespace PageFormat
