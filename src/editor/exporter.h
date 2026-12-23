#pragma once

#include "document/manuscript.h"
#include "editor/page_view.h"

#include <QString>
#include <QVector>

/**
 * Exportar un documento del proyecto (con su página de título delante, si se pide).
 *
 * - PDF: las hojas tal como se ven en el editor (mismas medidas, saltos y números de página
 *   y de escena), en papel blanco.
 * - Word (.docx): se escribe el WordprocessingML directo, con hoja carta, los márgenes y
 *   sangrías del estándar (los de PageFormat), renglones exactos de 12 pt, número de página
 *   desde la segunda hoja y "mantener con el siguiente" en encabezados y personajes. Word
 *   recompone los saltos con las mismas medidas.
 * - Fountain: el guion tal cual (Aula ya lo guarda en Fountain), con la portada en las claves
 *   Title, Credit, Author y Draft date.
 * - Markdown: el .md del documento.
 *
 * Nunca escribe sobre los archivos del proyecto: solo crea el archivo que se eligió.
 */
namespace Exporter {

enum class Format { Pdf, Word, Fountain, Markdown };

struct Part {
    Manuscript::Kind kind = Manuscript::Kind::Novel;
    QVector<Manuscript::Paragraph> paragraphs;
    QString fontFamily;
    /** Tamaño de la letra del documento, en puntos. */
    qreal fontSize = 12.0;
};

QString extension(Format _format);
QString displayName(Format _format);

bool write(Format _format, const QString& _path, const QVector<Part>& _parts,
           PageView::SceneNumbers _sceneNumbers, QString* _error = nullptr);

/** Las claves de portada de Fountain a partir de una página de título de Aula. */
QString fountainTitlePage(const QVector<Manuscript::Paragraph>& _titlePage);

} // namespace Exporter
