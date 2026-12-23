#pragma once

#include "document/manuscript.h"
#include "storage/project_folder.h"

#include <QStringList>

/**
 * Importar es crear un proyecto nuevo a partir de un archivo de otro programa. Nunca toca el
 * archivo de origen: lo lee y escribe .md nuevos en una carpeta nueva.
 *
 * Formatos:
 *   - STARC (.starc): portada, guion, sinopsis, tratamiento y documentos de texto, cada uno con
 *     todas sus versiones y sus colores; las fichas de personajes y locaciones con todos sus
 *     campos. Lo que está en la papelera de STARC no se importa. De la portada se trae la
 *     versión actual (Aula tiene una sola y le escribe la versión del guion).
 *   - KIT Scenarist (.kitsp): el guion, su borrador y los datos de portada.
 *   - Final Draft (.fdx), Fountain (.fountain, .spmd) y Markdown (.md).
 *   - Word (.docx, .doc), Google Docs descargado como .docx u .odt, RTF, ODT, HTML y texto:
 *     macOS los convierte con textutil y cada párrafo se clasifica con las reglas de STARC
 *     (sangría, alineación, mayúsculas). Si no hay encabezados de escena, es prosa.
 *   - PDF: el texto con su disposición (pdftotext -layout si está instalado) y las mismas
 *     reglas. Un PDF de guion se recupera bien; uno escaneado no tiene texto que leer.
 */
namespace Importer {

struct Document {
    Manuscript::Kind kind = Manuscript::Kind::Screenplay;
    QString title;
    QVector<Manuscript::Paragraph> paragraphs;
    /**
     * La versión ("V.5.1"). Documentos seguidos con el mismo título y tipo son versiones de uno
     * solo, de la más vieja a la más nueva.
     */
    QString version = {};
    QString color = {};   //!< "#rrggbb" o vacío
    bool hidden = false;  //!< no se despliega en el menú (como "visible=false" en STARC)
};

/** Una ficha de la memoria, ya escrita como .md. */
struct MemoryEntry {
    QString folder; //!< ProjectFolder::kCharactersFolder o kLocationsFolder
    QString name;
    QString markdown;
};

struct Imported {
    QString title;                          //!< nombre del proyecto
    Manuscript::Kind kind = Manuscript::Kind::Novel; //!< tipo del proyecto
    QVector<Document> documents;            //!< en orden; la portada, si la hay, primero
    QVector<MemoryEntry> memory;            //!< fichas de personajes y locaciones
    QString tagline;                        //!< frase gancho
    QString logline;
    QByteArray cover;                       //!< el póster, tal como venía (jpg, png...)
    QStringList notes;                      //!< avisos para el autor (qué no se importó)
    QString error;
};

struct Result {
    ProjectFolder project;
    QStringList notes;
    QString error;
};

/** Filtro para el diálogo de abrir archivo. */
QString fileFilter();

/** Lee el archivo y devuelve sus documentos, sin escribir nada. */
Imported read(const QString& _filePath);

/** Lee el archivo y crea con él un proyecto en _parentDir. */
Result importAsProject(const QString& _filePath, const QString& _parentDir);

// Expuestos para las pruebas.
struct Line {
    QString text;
    qreal leftMargin = 0;  //!< en puntos
    bool centered = false;
    bool rightAligned = false;
    int emptyLinesBefore = 0;
    bool spaceBefore = false; //!< margen superior o renglón vacío antes
    /** Diálogo dual de un PDF: 1, columna izquierda; 2, derecha (0, no lo es). */
    int dual = 0;
    QVector<Manuscript::Span> spans = {}; //!< cursivas, negritas y subrayados (Word, RTF, ODT, HTML)
};
/** Clasifica renglones de un guion como lo hace STARC (AbstractDocumentImporter). */
QVector<Manuscript::Paragraph> classifyScreenplay(const QVector<Line>& _lines,
                                                  bool _joinWrappedLines);
/** Cuántos renglones parecen encabezados de escena. */
int countSceneHeadings(const QVector<Line>& _lines);
/** Lee un .fdx (Final Draft). */
Imported readFinalDraft(const QByteArray& _xml, const QString& _fallbackTitle);

} // namespace Importer
