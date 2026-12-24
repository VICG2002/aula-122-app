#pragma once

#include "safe_write.h"
#include "document/manuscript.h"

#include <QDateTime>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

/**
 * Un proyecto de Aula 122 es una carpeta de archivos .md.
 *
 *   <Proyecto>/
 *     _proyecto.md   ficha: frontmatter con titulo, tipo, creado, fuente y la lista de documentos
 *     portada.md     la página de título
 *     texto.md       el texto principal
 *     <otros>.md     más documentos del proyecto (notas, sinopsis, otra versión...)
 *
 * La lista de documentos, en orden, vive en el frontmatter de _proyecto.md:
 *
 *   documentos:
 *     - portada.md | portada | Página de título
 *     - texto.md | guion | Guion | V.1.0
 *     - texto V.2.0.md | guion | Guion | V.2.0
 *
 * Los documentos con el mismo nombre y tipo son versiones de uno solo (el guion y sus
 * iteraciones). Todo documento empieza en la V.1.0; la página de título no lleva versión.
 *
 * La memoria del proyecto son dos carpetas de fichas sueltas, una por archivo:
 *   personajes/<Nombre>.md   y   locaciones/<Nombre>.md
 *
 * Un proyecto sin lista (de antes de que hubiera varios documentos) tiene solo texto.md.
 * Quitar un documento no lo borra: se mueve a _papelera/ dentro del proyecto.
 *
 * Todo lo que se escribe pasa por QSaveFile: o el archivo queda completo o no se toca.
 */
class ProjectFolder
{
public:
    struct Document {
        QString file; //!< nombre del archivo dentro de la carpeta, p. ej. "texto.md"
        Manuscript::Kind kind = Manuscript::Kind::Novel;
        QString title;
        /** "V.1.0", "V.2.0"...; vacía en la página de título y en las fichas de la memoria. */
        QString version;

        bool operator==(const Document& _other) const
        {
            return file == _other.file && kind == _other.kind && title == _other.title
                && version == _other.version;
        }
    };

    /** Un documento con todas sus versiones, en el orden de la lista. */
    struct DocumentGroup {
        QString title;
        Manuscript::Kind kind = Manuscript::Kind::Novel;
        QVector<Document> versions;
    };

    static constexpr auto kProjectFile = "_proyecto.md";
    static constexpr auto kTextFile = "texto.md";
    static constexpr auto kTitlePageFile = "portada.md";
    static constexpr auto kTrashFolder = "_papelera";
    static constexpr auto kCharactersFolder = "personajes";
    static constexpr auto kLocationsFolder = "locaciones";

    /** Abre una carpeta existente. isValid() dice si es un proyecto. */
    explicit ProjectFolder(const QString& _path = {});

    /**
     * Crea <parentDir>/<title>/ con su ficha y un texto vacío.
     * Falla (devuelve un proyecto inválido y llena _error) si la carpeta ya existe con contenido.
     */
    static ProjectFolder create(const QString& _parentDir, const QString& _title,
                                Manuscript::Kind _kind = Manuscript::Kind::Novel,
                                QString* _error = nullptr);

    /** ¿Es esta carpeta un proyecto de Aula 122? */
    static bool isProject(const QString& _path);

    bool isValid() const;
    QString path() const;
    QString projectFilePath() const;
    QString textFilePath() const;

    /** El titulo del frontmatter; si falta, el nombre de la carpeta. */
    QString title() const;

    /** El tipo de documento ("tipo" en el frontmatter). Sin tipo o desconocido: novela. */
    Manuscript::Kind kind() const;

    /** La tipografía elegida para este proyecto; vacía si usa la de su tipo. */
    QString fontFamily() const;
    /** Guarda la tipografía; vacía la quita y vuelve a la de su tipo. */
    bool setFontFamily(const QString& _family, QString* _error = nullptr) const;

    /**
     * Tipografía y tamaño de un documento (novela y poema; el autor, 21-dic), en
     * .aula/letra.json. Vacía y 0 = los del proyecto. Una versión nueva hereda los de su origen.
     */
    struct Typography {
        QString family;
        qreal size = 0;
        bool operator==(const Typography&) const = default;
    };
    Typography documentTypography(const QString& _file) const;
    bool setDocumentTypography(const QString& _file, const Typography& _typography,
                               QString* _error = nullptr) const;

    // --- Ficha del proyecto (título, sinopsis, imagen de portada) ------------------------------

    /** Cambia el título (el de la ficha; la carpeta conserva su nombre). */
    bool setTitle(const QString& _title, QString* _error = nullptr) const;
    /** La frase gancho y la logline (en la ficha). */
    QString tagline() const;
    bool setTagline(const QString& _tagline, QString* _error = nullptr) const;
    QString logline() const;
    bool setLogline(const QString& _logline, QString* _error = nullptr) const;

    /** El autor del proyecto ("autor" en la ficha); vacío si usa el de Ajustes. */
    QString author() const;
    bool setAuthor(const QString& _author, QString* _error = nullptr) const;
    /**
     * Pone el autor en la página de título (el renglón que sigue al crédito), solo si está
     * vacío o dice _previous. No escribe si no cambia nada. Con _replace (el autor se cambió
     * a propósito en Ajustes o en la pestaña del proyecto) lo pone diga lo que diga.
     */
    bool setTitlePageAuthor(const QString& _author, const QString& _previous = {},
                            QString* _error = nullptr, bool _replace = false) const;

    /**
     * Lo que no se despliega en el panel lateral: nombres de documento ("Sinopsis") y las
     * secciones de la memoria ("memoria/personajes", "memoria/locaciones"). Nada se borra.
     */
    QStringList hiddenItems() const;
    bool setHidden(const QString& _item, bool _hidden, QString* _error = nullptr) const;
    static QString memoryKey(const QString& _folder);

    /** La sinopsis: el texto de _proyecto.md debajo de la ficha. */
    QString synopsis() const;
    bool setSynopsis(const QString& _synopsis, QString* _error = nullptr) const;
    /** La imagen de portada del proyecto (cubierta.jpg, .png…); vacía si no hay. */
    QString coverImagePath() const;
    /**
     * Copia la imagen como cubierta.<ext>. La anterior, si la había, va a _papelera/.
     * Con _sourcePath vacío solo quita la actual (a la papelera).
     */
    bool setCoverImage(const QString& _sourcePath, QString* _error = nullptr) const;

    // --- Documentos ---------------------------------------------------------------------------

    /** Los documentos del proyecto, en orden. Nunca vacía en un proyecto válido. */
    QVector<Document> documents() const
    {
        return documents(nullptr);
    }
    /** Como documents(), pero vacía y con _error si _proyecto.md no se pudo leer. */
    QVector<Document> documents(QString* _error) const;
    /** El texto de un archivo en UTF-8, UTF-16 con marca o, si no es ninguno, Windows-1252. */
    static QString decodeText(const QByteArray& _bytes);
    /** Guarda la lista (orden, nombres y tipos) en _proyecto.md. */
    bool setDocuments(const QVector<Document>& _documents, QString* _error = nullptr) const;
    /** El documento principal: el primero del tipo del proyecto (si no, el primero que no es portada). */
    Document mainDocument() const;
    /** Los documentos agrupados con sus versiones. */
    QVector<DocumentGroup> documentGroups() const;
    /** El grupo al que pertenece el archivo (vacío si no está en la lista). */
    DocumentGroup groupOf(const QString& _file) const;
    /** La siguiente versión del grupo de _file: tras V.1.0 y V.2.0 viene V.3.0. */
    QString nextVersion(const QString& _file) const;
    /**
     * Nueva versión del documento: copia su texto a un archivo nuevo, que queda en la lista
     * después de la última versión del grupo. Devuelve la versión nueva (file vacío si falló).
     */
    Document addVersion(const QString& _file, const QString& _version,
                        QString* _error = nullptr, bool _copyText = true) const;

    /**
     * El color de un documento o versión, como en STARC ("#rrggbb"; vacío si no tiene). Vive en
     * la lista "colores" de la ficha ("- archivo | #color").
     */
    QString documentColor(const QString& _file) const;
    QHash<QString, QString> documentColors() const;
    bool setDocumentColor(const QString& _file, const QString& _color,
                          QString* _error = nullptr) const;
    bool setVersion(const QString& _file, const QString& _version,
                    QString* _error = nullptr) const;
    /**
     * Pone la versión en la página de título (el primer documento de ese tipo). No escribe si
     * ya la tenía.
     */
    bool setTitlePageVersion(const QString& _version, QString* _error = nullptr) const;
    /**
     * Para proyectos de antes de las versiones: si la página de título ya dice una versión y el
     * documento principal no tiene una guardada, el documento la adopta (no se pisa la portada).
     */
    void adoptTitlePageVersion() const;

    // --- Memoria (personajes y locaciones) ----------------------------------------------------

    /** Las fichas de una carpeta de la memoria, en orden alfabético. */
    QVector<Document> memoryEntries(const QString& _folder) const;
    Document addMemoryEntry(const QString& _folder, const QString& _name,
                            QString* _error = nullptr) const;
    /**
     * Crea una ficha por cada personaje (o locación) del guion que todavía no la tenga.
     * Devuelve cuántas creó.
     */
    int fillMemoryFromScreenplay(const QString& _folder, QString* _error = nullptr) const;
    static bool isMemoryFile(const QString& _file);
    /**
     * La foto de una ficha: un archivo con su mismo nombre junto al .md («personajes/ROLÁN.jpg»).
     * Así se ve también en Obsidian. Vacía si no tiene.
     */
    QString memoryPhotoPath(const QString& _file) const;
    /**
     * Copia la imagen como foto de la ficha. La anterior, si había, va a _papelera/. Con
     * _sourcePath vacío solo quita la que hay.
     */
    bool setMemoryPhoto(const QString& _file, const QString& _sourcePath,
                        QString* _error = nullptr) const;
    /** Clave de "ocultos" que apaga la memoria entera. */
    static constexpr auto kMemoryKey = "memoria";

    /**
     * La identidad de un nombre de la memoria: mayúsculas, sin acentos y solo letras y números.
     * "ROLAN" y "Rolán", "INSTITUTO MORELOS -PASILLOS" e "INSTITUTO MORELOS - PASILLOS" son el
     * mismo. Vacía si el nombre no tiene letras ni números ("-").
     */
    static QString nameKey(const QString& _name);
    /** ¿Es una palabra del oficio (FIN, CORTE A, FUNDIDO…) y no un nombre? */
    static bool isScreenplayTerm(const QString& _name);
    /** El texto sin acentos (para buscar un nombre en la acción sin que importen). */
    static QString withoutAccents(const QString& _text);
    /** El nombre de un personaje a partir de su renglón ("ROLÁN (V.O.)" → "ROLÁN"). */
    static QString characterName(const QString& _cue);
    /** La locación de un encabezado ("INT. CASA DE ROLÁN - NOCHE" → "CASA DE ROLÁN"). */
    static QString locationName(const QString& _heading);
    /**
     * Crea la ficha si aún no hay una con ese nombre (sin importar mayúsculas). Devuelve true
     * si la creó; false si ya estaba o si falló (entonces llena _error).
     */
    bool ensureMemoryEntry(const QString& _folder, const QString& _name,
                           QString* _error = nullptr) const;
    /** El guion vigente: la última versión del primer documento de guion (vacío si no hay). */
    QString currentScreenplayFile() const;

    /** Cuántas veces aparece una ficha en el guion. */
    struct Appearances {
        int scenes = 0;    //!< escenas en que habla, se le nombra en la acción o (locación) ocurre
        int dialogues = 0; //!< réplicas (renglones de personaje)
        int actions = 0;   //!< párrafos de acción que lo nombran
        QVector<int> sceneNumbers; //!< número (1, 2…) de cada escena, en orden; 0 = antes de la primera
        int total() const { return dialogues + actions; }
    };
    /**
     * Cuenta, para cada nombre, sus apariciones en el guion. Personajes: réplicas, párrafos de
     * acción que lo nombran (palabra completa, sin importar mayúsculas) y escenas. Locaciones:
     * escenas cuyo encabezado es esa locación. La clave es el nombre en mayúsculas.
     */
    static QHash<QString, Appearances> countAppearances(
        const QVector<Manuscript::Paragraph>& _screenplay, const QString& _folder,
        const QStringList& _names);
    /** Un documento de la lista o una ficha de la memoria; file vacío si no existe. */
    Document findDocument(const QString& _file) const;

    /**
     * Crea un documento nuevo al final de la lista, con un archivo de nombre libre derivado
     * del título, y con _text como contenido. Devuelve el documento (file vacío si falló).
     */
    Document addDocument(Manuscript::Kind _kind, const QString& _title,
                         const QString& _text = {}, QString* _error = nullptr) const;
    /**
     * Trae un PDF: copia el archivo al proyecto (el original no se toca) y lo pone al final de la lista.
     * No se edita ni tiene versiones; lo subrayado va aparte, en .aula/marcas.json.
     */
    Document addPdf(const QString& _sourcePath, QString* _error = nullptr) const;
    static bool isPdf(const QString& _file);
    bool renameDocument(const QString& _file, const QString& _title,
                        QString* _error = nullptr) const;
    /** Saca el documento de la lista y mueve su archivo a _papelera/. No borra nada. */
    bool removeDocument(const QString& _file, QString* _error = nullptr) const;

    QString documentPath(const QString& _file) const;
    /** _raw, si se pide, son los bytes tal cual (sin valor si no hay archivo): los pide replaceDocument. */
    QString readDocument(const QString& _file, QString* _error = nullptr,
                         std::optional<QByteArray>* _raw = nullptr) const;
    bool writeDocument(const QString& _file, const QString& _text,
                       QString* _error = nullptr) const;
    /** Lo escribe solo si en el disco sigue lo que se vio (_seen); si no, no lo toca y responde Changed. */
    SafeWrite::Result replaceDocument(const QString& _file, const QString& _text,
                                      const std::optional<QByteArray>& _seen,
                                      QString* _error = nullptr) const;
    /** Como writeConflictCopy, para cualquier documento. */
    QString writeDocumentConflictCopy(const QString& _file, const QString& _text,
                                      QString* _error = nullptr) const;

    /** Última vez que se escribió el texto (o la ficha, si no hay texto). */
    QDateTime lastModified() const;

    /** Primera línea con contenido del texto, para la tarjeta. */
    QString firstLine(int _maxLength = 200) const;

    QString readText(QString* _error = nullptr) const;
    bool writeText(const QString& _text, QString* _error = nullptr) const;

    /**
     * Guarda _text junto al original como "texto (conflicto AAAA-MM-DD HHMMSS).md", sin tocar
     * texto.md. Es la salida segura cuando las dos versiones chocan y nadie ha elegido.
     * Devuelve la ruta escrita, o vacío si falló.
     */
    QString writeConflictCopy(const QString& _text, QString* _error = nullptr) const;

    /** Lee una clave simple ("clave: valor") del frontmatter de un .md. */
    static QString frontmatterValue(const QString& _markdown, const QString& _key);
    /**
     * Devuelve el .md con la clave puesta en su frontmatter (agregada, cambiada o, con valor
     * vacío, quitada). Lo demás del archivo queda igual.
     */
    static QString withFrontmatterValue(const QString& _markdown, const QString& _key,
                                        const QString& _value);
    /** Lee una lista ("clave:" seguida de renglones "  - valor") del frontmatter. */
    static QStringList frontmatterList(const QString& _markdown, const QString& _key);
    /** Devuelve el .md con la lista puesta en su frontmatter (vacía: quitada). */
    static QString withFrontmatterList(const QString& _markdown, const QString& _key,
                                       const QStringList& _values);

private:
    QString m_path;
};
