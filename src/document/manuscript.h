#pragma once

#include <QString>
#include <QVector>

/**
 * El modelo mínimo de un documento: una lista de párrafos, cada uno con su tipo.
 * Aquí vive la traducción entre ese modelo y el .md en disco, sin nada de interfaz,
 * para poder probarla sola.
 *
 * - Guion: Fountain (https://fountain.io), con dos marcas propias documentadas abajo.
 * - Novela: Markdown; un párrafo por bloque separado por línea en blanco, "# " para capítulos.
 * - Poema: un verso por línea; una línea vacía separa estrofas; "# " para el título.
 * - Portada: una línea por renglón de la hoja, como la página de título de STARC. Cada línea
 *   vacía es un renglón vacío. "> texto <" va centrada (como en Fountain), ">> texto" a la
 *   derecha, y lo demás a la izquierda ("\" escapa una línea que empieza con ">" o "\").
 */
namespace Manuscript {

/** Pdf: un PDF traído al proyecto (el autor, 22-dic). Solo se ve: no tiene párrafos ni se escribe nunca. */
enum class Kind { Screenplay, Novel, Poem, TitlePage, Pdf };

enum class Block : int {
    // Prosa y poesía
    Paragraph = 0,
    Heading = 1,
    Verse = 2,
    // Guion (mismos nombres que TextParagraphType en STARC)
    SceneHeading = 10,
    Action,
    Character,
    Parenthetical,
    Dialogue,
    Transition,
    Shot,
    // Portada
    TitleLeft = 20,
    TitleCenter,
    TitleRight,
    /** El título de la obra: centrado, mayúsculas, negritas y subrayado. */
    TitleMain,
};

/**
 * Alineación propia de un párrafo de novela o poema (el autor, 21-dic). Natural = la de su tipo
 * (el título centrado, lo demás a la izquierda). En el .md, como en la portada: "> texto <"
 * centrado, ">> texto" a la derecha y "<< texto" a la izquierda (solo cuando su tipo no lo es).
 */
enum class Align : int { Natural = 0, Left = 1, Center = 2, Right = 3 };
/** La alineación que tiene un bloque si no se le pone otra. */
Align naturalAlign(Kind _kind, Block _block);

/** Énfasis dentro de un párrafo (se combinan: negrita | itálica). */
enum Style : int { Bold = 1, Italic = 2, Underline = 4 };

/** Un tramo del texto con énfasis: desde start, length caracteres, con style. */
struct Span {
    int start = 0;
    int length = 0;
    int style = 0;

    bool operator==(const Span& _other) const
    {
        return start == _other.start && length == _other.length && style == _other.style;
    }
};

struct Paragraph {
    Block type = Block::Paragraph;
    /** El texto sin marcas: lo que se lee, se cuenta y se busca. */
    QString text;
    /**
     * Negritas, itálicas y subrayados, ordenados y sin encimarse. En el .md van como en
     * Fountain: **negrita**, *itálica*, _subrayado_ (en novela y poema, <u>subrayado</u>,
     * porque en Markdown "_" es itálica). Un "*" o "_" del texto se escribe "\*", "\_".
     */
    QVector<Span> spans = {};
    /** Solo en novela y poema; Natural si es la de su tipo. */
    Align align = Align::Natural;
    /**
     * Solo en un personaje del guion: su diálogo va a la derecha del que tiene arriba (diálogo dual;
     * El autor, 22-dic). En el .md, como en Fountain: «NOMBRE ^».
     */
    bool dual = false;

    bool operator==(const Paragraph& _other) const
    {
        return type == _other.type && text == _other.text && spans == _other.spans && align == _other.align
            && dual == _other.dual;
    }
};

/** Dos diálogos lado a lado: el de la izquierda va de left a right - 1 y el otro, de right a end - 1. */
struct DualPair {
    int left = 0;
    int right = 0;
    int end = 0;
};
/** Las parejas de un guion, por el tipo de cada párrafo y cuáles son personajes marcados como duales. */
QVector<DualPair> dualPairs(const QVector<Block>& _types, const QVector<bool>& _duals);
QVector<DualPair> dualPairs(const QVector<Paragraph>& _paragraphs);

/** El estilo (Style combinado) del carácter _position de un párrafo. */
int styleAt(const Paragraph& _paragraph, int _position);
/** Junta tramos vecinos del mismo estilo y quita los vacíos. */
QVector<Span> normalizedSpans(QVector<Span> _spans, int _textLength);
/** El texto con sus marcas de énfasis, como va en el .md. */
QString encodeInline(Kind _kind, const Paragraph& _paragraph);
/** Lo contrario: quita las marcas y devuelve el texto con sus tramos. */
Paragraph decodeInline(Kind _kind, Block _type, const QString& _marked);

Kind kindFromString(const QString& _value);
QString kindToString(Kind _kind);
/** Nombre para mostrar: "Guion", "Novela/Ensayo", "Poema", "Página de título". */
QString kindDisplayName(Kind _kind);
/** Tipografía por defecto del tipo de documento. */
QString defaultFontFamily(Kind _kind);
/** El bloque con el que empieza un documento vacío y el que se usa si falta información. */
Block defaultBlock(Kind _kind);
/** Los tipos de bloque que tiene cada clase de documento, en el orden del selector. */
QVector<Block> blocksOf(Kind _kind);
/** Nombre para mostrar de un bloque: "Encabezado de escena", "Diálogo"... */
QString blockDisplayName(Block _block);

/** La versión con la que empieza todo documento. */
inline constexpr auto kFirstVersion = "V.1.0";

/**
 * Página de título nueva al estilo de STARC: el título, el crédito y la versión centrados a un
 * tercio de la hoja.
 */
QVector<Paragraph> titlePageTemplate(const QString& _title, Kind _projectKind,
                                     const QString& _version = kFirstVersion,
                                     const QString& _author = {});

/** ¿Es este renglón la versión de una página de título? ("V.2.0", "v 3", "Versión 4.2") */
bool isVersionLine(const QString& _text);
/** La versión escrita en la página de título; vacía si no tiene. */
QString versionIn(const QVector<Paragraph>& _titlePage);
/**
 * La página de título con su renglón de versión cambiado a _version. Si no tenía, lo agrega
 * centrado debajo del crédito.
 */
QVector<Paragraph> withVersion(QVector<Paragraph> _titlePage, const QString& _version);

/** ¿Es este renglón el crédito de una página de título? ("Escrito por", "de", "Una novela de") */
bool isCreditLine(const QString& _text);
/**
 * La página de título con el autor en su renglón: el centrado que sigue al crédito. Solo se
 * escribe si ese renglón está vacío o dice _previous (el autor anterior): nunca se pisa lo
 * que el autor haya escrito a mano. Si no hay renglón de autor, se agrega debajo del crédito.
 * Sin crédito, la página queda igual.
 */
QVector<Paragraph> withAuthor(QVector<Paragraph> _titlePage, const QString& _author,
                              const QString& _previous = {});

/** El autor que dice la página de título (el centrado que sigue al crédito), o vacío. */
QString authorOf(const QVector<Paragraph>& _titlePage);

QVector<Paragraph> parse(Kind _kind, const QString& _markdown);
QString write(Kind _kind, const QVector<Paragraph>& _paragraphs);
/** Como parse y write, pero con las marcas de énfasis dentro del texto (sin tramos). */
QVector<Paragraph> parseMarked(Kind _kind, const QString& _markdown);
QString writeMarked(Kind _kind, const QVector<Paragraph>& _paragraphs);

} // namespace Manuscript
