#pragma once

#include "editor/suggestions.h"

#include "document/manuscript.h"
#include "document/spelling.h"
#include "storage/marks.h"

#include <memory>

#include <QTimer>
#include <QElapsedTimer>
#include <QGraphicsTextItem>
#include <QTextCharFormat>
#include <QGraphicsView>
#include <QPointer>
#include <QSet>

class Marks;
class PdfPages;
class QTextBlock;
class QTimer;

/**
 * Lo que el editor revisa y corrige mientras se escribe. Lo llena el editor desde Ajustes y
 * cada hoja nueva lo hereda.
 */
struct WritingAids {
    // Revisión (subrayado ondulado).
    bool spelling = true;
    bool punctuation = true;
    /** No revisar la ortografía de lo que va todo en MAYÚSCULAS (personajes, encabezados). */
    bool skipUppercase = true;
    /** Los nombres de la memoria, palabra por palabra y por identidad (ProjectFolder::nameKey). */
    QSet<QString> knownWords;
    /** Los personajes de la memoria, para sugerirlos al escribir un renglón de personaje. */
    QStringList characters;

    // Corrección al escribir (las mismas que STARC).
    bool avoidDoubleSpaces = true;
    bool ellipsis = false;
    bool emDash = false;
    enum class Quotes { Straight, English, Latin };
    Quotes quotes = Quotes::Straight;
    bool doubleCapitals = true;

    // Ayudas de la vista.
    bool highlightLine = false;
    bool typewriter = false;
    /** El marcatextos también en lo que se escribe (en los PDF, siempre). */
    bool marker = false;
};

/**
 * El texto que se escribe. Es un QGraphicsTextItem: así la página se acerca y se aleja con
 * una transformación de la vista, sin volver a acomodar el texto, y el zoom es instantáneo.
 *
 * Conoce el tipo de documento y aplica sus reglas: en el guion, Enter y Tab saltan de un
 * bloque a otro como en STARC; en novela y poema, Enter abre un párrafo o verso nuevo.
 */
class WriterItem : public QGraphicsTextItem
{
    Q_OBJECT

public:
    WriterItem(Manuscript::Kind _kind, const QString& _fontFamily);
    ~WriterItem() override;
    /** Si a esa escala (en píxeles de la pantalla) las letras son tan grandes que en movimiento se pintan estiradas. */
    bool paintsRough(qreal _scale) const;

    Manuscript::Kind kind() const;
    QString fontFamily() const;

    /** Reemplaza todo el texto. Con _undoable, el cambio se puede deshacer con ⌘Z. */
    void setParagraphs(const QVector<Manuscript::Paragraph>& _paragraphs, bool _undoable);
    QVector<Manuscript::Paragraph> paragraphs() const;

    Manuscript::Block currentBlockType() const;
    /** Cambia el tipo del bloque donde está el cursor (⌘1… en el guion). */
    void setCurrentBlockType(Manuscript::Block _type);

    /**
     * Negrita, itálica o subrayado (⌘B, ⌘I, ⌘U): sobre la selección, o sobre lo que se escriba
     * a partir del cursor si no hay selección.
     */
    void toggleEmphasis(Manuscript::Style _style);
    /**
     * Lo subrayado con marcatextos. No va en el .md (se guarda en .aula/marcas.json) pero se deshace con ⌘Z como lo
     * escrito. setMarks busca cada marca por su texto si el párrafo se movió.
     */
    QVector<Mark> marks() const;
    void setMarks(const QVector<Mark>& _marks, bool _undoable);
    /** Pasa el marcatextos por [_from, _to); si todo eso ya era de esa tinta, la quita. _ink 0 la quita siempre. */
    void highlight(int _from, int _to, int _ink);
    /** Pinta lo subrayado que se vea en _exposed: va debajo del texto. */
    void paintMarks(QPainter* _painter, const QRectF& _exposed) const;
    /** Dónde cae un tramo de letras, renglón por renglón (para pintarlo antes de soltar el ratón). */
    QVector<QRectF> bands(int _from, int _to) const;

    /** El énfasis (Manuscript::Style) donde está el cursor. */
    int currentEmphasis() const;

    /** Cambia la tipografía de todo el documento sin tocar negritas ni mayúsculas. */
    void setFontFamily(const QString& _family);
    /** El tamaño de la letra de todo el documento, en puntos (12 por defecto). */
    qreal fontSize() const;
    void setFontSize(qreal _points);
    /** Novela y poema: la alineación del párrafo del cursor (o del primero seleccionado). */
    Manuscript::Align currentAlign() const;
    /** La cambia en los párrafos seleccionados (o en el del cursor), en un solo paso de ⌘Z. */
    void setCurrentAlign(Manuscript::Align _align);
    /**
     * Comillas colgadas (novela y poema): un párrafo con sangría que empieza con comillas las saca
     * a la izquierda, para que la primera letra quede donde empiezan los demás párrafos. Es la
     * sangría del párrafo menos lo que mide la comilla; el cambio va en el mismo paso de ⌘Z que
     * lo escrito. Devuelve si cambió algo.
     */
    bool hangPunctuation(QTextCursor* _inEdit = nullptr);

    /** Lo que depende de dónde está el cursor (línea resaltada, subrayados) se vuelve a pintar. */
    void refreshCursorArea();
    /** Rectángulo del cursor, en coordenadas del documento. */
    QRectF cursorRect() const;

    /** Deshacer y rehacer, con el cursor (y la vista) donde cambió el texto. */
    void undo();
    void redo();
    /**
     * Cortar, copiar y pegar. Entre hojas de Aula va con sus tipos de bloque y su énfasis; a
     * otros programas, como texto plano.
     */
    void cut();
    void copy() const;
    void paste();
    /** Pega texto plano: cada renglón, un bloque del tipo actual. */
    void pastePlainText(const QString& _text);
    /** Deshacer, rehacer, cortar, copiar, pegar y seleccionar todo, para el clic derecho. */
    void addEditActions(class QMenu* _menu);

    /**
     * El diálogo dual de lo elegido (el autor, 22-dic): dos diálogos seguidos del guion pueden ir lado a lado.
     * block es el párrafo del segundo personaje (-1 si lo elegido no son dos diálogos seguidos ni está en uno
     * dual) y on dice si ya lo es.
     */
    struct Dual {
        int block = -1;
        bool on = false;
    };
    Dual dualAtSelection() const;
    void toggleDual();

    void setAids(const WritingAids& _aids);
    const WritingAids& aids() const;
    /** Lo que la revisión encuentra en un párrafo (se guarda hasta que el párrafo cambia). */
    QVector<TextIssue> issuesFor(const QTextBlock& _block);
    /** Todos los hallazgos del documento, en orden: para contar y para ir de uno en uno. */
    int issueCount();

signals:
    void cursorMoved();

protected:
    bool sceneEvent(QEvent* _event) override;
    void paint(QPainter* _painter, const QStyleOptionGraphicsItem* _option, QWidget* _widget) override;
    void keyPressEvent(QKeyEvent* _event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* _event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent* _event) override;
    void mousePressEvent(QGraphicsSceneMouseEvent* _event) override;
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* _event) override;
    void focusOutEvent(QFocusEvent* _event) override;
    void inputMethodEvent(QInputMethodEvent* _event) override;
    void dragEnterEvent(QGraphicsSceneDragDropEvent* _event) override;
    void dragMoveEvent(QGraphicsSceneDragDropEvent* _event) override;
    void dropEvent(QGraphicsSceneDragDropEvent* _event) override;
    void hoverMoveEvent(QGraphicsSceneHoverEvent* _event) override;
    void contextMenuEvent(QGraphicsSceneContextMenuEvent* _event) override;

private:
    qreal letterPixels() const;
    void ink(QTextCursor& _edit, int _from, int _to, int _ink);
    void placeMarks(QTextCursor& _edit, const QVector<Mark>& _marks);
    /** Dónde empezó y por dónde va el marcatextos; -1 si no se está subrayando. */
    int m_inkFrom = -1;
    int m_inkTo = -1;
    void applyType(QTextCursor& _cursor, Manuscript::Block _type);
    void insertBlock(Manuscript::Block _type);
    /** Un párrafo (o un tramo) seleccionado, con su tipo y su énfasis. */
    struct Piece {
        struct Run {
            QString text;
            int style = 0;
        };
        Manuscript::Block type;
        QVector<Run> runs;
        bool dual = false;
    };
    QVector<Piece> selectedPieces() const;
    /** Los pone en _target (sin abrir ni cerrar el paso de deshacer), que queda al final. */
    void insertPieces(QTextCursor& _target, const QVector<Piece>& _pieces);
    /** Lleva la selección a _position en un solo paso de deshacer, con sus bloques y énfasis. */
    void moveSelection(int _position);
    /** La hoja de donde viene lo que se arrastra: esta, la otra al comparar, o ninguna. */
    WriterItem* dragSource(const QGraphicsSceneDragDropEvent* _event) const;
    /**
     * Pone lo tecleado agrupándolo para ⌘Z: unas cuantas palabras por paso. Qt junta todo lo que
     * se escribe de corrido, y un solo ⌘Z se llevaba párrafos enteros.
     */
    void typeText(const QString& _text);
    /**
     * Quita lo seleccionado. Con _keepBreak (cuando algo lo va a reemplazar), un párrafo elegido
     * entero (triple clic) conserva su renglón: lo nuevo queda en su lugar y con su tipo, en vez
     * de pegarse al párrafo de abajo. Va dentro del paso de deshacer de quien llama.
     */
    void removeSelection(QTextCursor& _cursor, bool _keepBreak);
    /** La letra que toca al tipo del párrafo, en todo él: al juntar dos, un pedazo traía la suya. */
    void fixLetters(const QTextBlock& _block);

    /** Corrige lo que se acaba de escribir (tres puntos, comillas, DOble MAyúscula…). */
    void autoCorrect(const QString& _typed);
    /** El hallazgo bajo el punto dado (en coordenadas del texto), con su párrafo. */
    QVector<TextIssue> issuesAt(const QPointF& _point, QTextBlock* _block);
    void paintIssues(QPainter* _painter, const QRectF& _exposed);
    /** La columna de texto de la hoja (sin márgenes), en coordenadas del documento. */
    QRectF textColumn() const;
    QString ignoreKey(const QTextBlock& _block, const TextIssue& _issue) const;
    /** Muestra, cambia o esconde la lista de nombres o extensiones del renglón de personaje. */
    void updateSuggestions();
    void hideSuggestions();
    /** Pone lo elegido en la lista: el nombre, o la extensión con su paréntesis de cierre. */
    void acceptSuggestion(const QString& _text);

    Manuscript::Kind m_kind;
    QString m_fontFamily;
    qreal m_fontSize = 12.0; // PageFormat::kFontSize
    /** La letra de un bloque: la de su tipo con la tipografía y el tamaño del documento. */
    QTextCharFormat letterFor(Manuscript::Block _type) const;
    WritingAids m_aids;
    /** Para no subrayar mientras se escribe: el párrafo actual se revisa tras una pausa. */
    QElapsedTimer m_typing;
    QTimer* m_pause = nullptr;
    int m_aidsGeneration = 0;
    /** El paso de deshacer que se está escribiendo (ver typeText). */
    struct {
        int length = 0;
        int position = -1;
        int revision = -1;
        QElapsedTimer since;
    } m_group;
    QString m_pressedLink; //!< el vínculo donde se apretó el botón: se abre al soltar ahí mismo
    QRectF m_cursorArea; //!< el párrafo del cursor la última vez que se pintó
    QSet<QString> m_ignoredPunctuation;
    class Suggestions::Popup* m_suggestions = nullptr;
    bool m_suggestingExtension = false;
};

/**
 * Las hojas tamaño carta, una debajo de otra, con el zoom del trackpad.
 */
class PageView : public QGraphicsView
{
    Q_OBJECT

public:
    explicit PageView(QWidget* _parent = nullptr);
    ~PageView() override;

    /**
     * Prepara un documento nuevo del tipo dado. Con _key (la ruta del archivo), la hoja que se
     * deja se guarda con su historial: al volver a ese archivo se devuelve la misma, ⌘Z incluido,
     * y *_kept queda en verdadero. Sin _key, la anterior se borra.
     */
    WriterItem* reset(Manuscript::Kind _kind, const QString& _fontFamily,
                      const QString& _key = {}, bool* _kept = nullptr, qreal _fontSize = 12.0);
    /**
     * El guion que está por abrirse, compuesto a pedacitos mientras se mueve otra cosa (la carpeta que sube): dar forma
     * a 1500 párrafos en un solo cuadro detenía la ventana. `reset` lo toma si es el mismo archivo, con la misma letra.
     */
    void composeAhead(Manuscript::Kind _kind, const QString& _fontFamily, qreal _fontSize, const QString& _key,
                      const QString& _text);
    void dropAhead();
    /** ¿Ya no le falta nada a lo que se adelanta? (También si no hay nada adelantándose.) */
    bool aheadIsReady() const { return !m_aheadTimer || !m_aheadTimer->isActive(); }
    /** ¿La hoja de ahora llegó compuesta con este mismo texto (el del archivo, letra por letra)? */
    bool cameWith(const QString& _text) const { return !m_cameWith.isNull() && m_cameWith == _text; }
    /** Suelta las hojas guardadas (al cerrar el proyecto). */
    void forgetKept();
    WriterItem* writer() const;

    /**
     * Un PDF en vez de un texto (el autor, 22-dic), después de reset(Kind::Pdf): sus páginas, del tamaño que tengan. Solo
     * se ve, se busca, se copia y se subraya. El texto (writer()) queda vacío y escondido: no hay qué escribir.
     */
    /** Vuelve a leer el PDF si cambió en el disco. */
    void refreshPdf();
    void showPdf(const std::shared_ptr<PdfPages>& _pages, Marks* _marks, const QString& _file);
    bool isPdf() const { return m_pdf != nullptr; }
    PdfPages* pdf() const { return m_pdf.get(); }
    /** Lo elegido en el PDF con el ratón. */
    QString pickedText() const { return m_picked.text; }
    void copyPicked() const;
    /** Busca en el PDF; devuelve en cuál va (desde 1) y cuántas hay. */
    QPair<int, int> findInPdf(const QString& _needle, bool _backward, bool _again);
    /** La hoja _page en la escena. */
    QRectF sheetRect(int _page) const;
    /** Qué hoja cae en _y (en la escena). */
    int sheetAt(qreal _y) const;
    /** ¿El marcatextos sirve aquí? En un PDF siempre; en los demás, si así está en Ajustes. */
    bool takesMarker() const;

    qreal zoom() const;
    void setZoom(qreal _zoom);
    bool isZooming() const { return m_sharpen && m_sharpen->isActive(); }
    void zoomIn();
    void zoomOut();
    /** Que la hoja ocupe el ancho de la ventana. */
    void zoomToWidth();

    int pageCount() const;

    /** En qué parte del documento se está: la altura de la escena que se ve arriba y el cursor. */
    struct Place {
        qreal top = -1;
        int cursor = -1;
    };
    Place place() const;
    /**
     * Vuelve a donde se dejó el documento, y ahí se queda aunque la vista cambie de tamaño o tome el foco
     * (abrir un proyecto hace las dos cosas), hasta que alguien escriba, se desplace o toque la hoja.
     */
    void setPlace(const Place& _place);

    void focusWriter();
    /** Lleva la vista hasta el cursor (por ejemplo, tras encontrar una palabra). */
    void ensureCursorVisible();
    /** Igual, aunque el foco esté en otro lado (en el campo de búsqueda, por ejemplo). */
    void revealCursor();

    /**
     * Dibuja la hoja _page (desde 0) tal como se imprime: el texto, el número de página y los
     * de escena, sin el papel crema ni el cursor. Con _marks, también lo subrayado (para el corcho). El pintor está en puntos, con el origen en
     * la esquina superior izquierda de la hoja.
     */
    void paintPage(QPainter* _painter, int _page, bool _marks = false);
    /** Cuántas hojas ocupa el documento ya compuesto (lo compone si hace falta). */
    int layoutPageCount() const;
    /** Lleva la vista al principio de la hoja _page (desde 0), con un poco de corcho arriba. */
    void showPage(int _page);
    /** Sin fondo: alrededor de las hojas se ve lo que hay detrás (el corcho). */
    void setSeeThrough(bool _seeThrough);
    /** De una hoja a la siguiente: el alto de la hoja y su hueco. */
    qreal pagePitch() const;
    /** Dónde está la hoja `_page` en la pantalla de la vista (coordenadas del viewport). */
    QRectF pageRectOnScreen(int _page) const;
    /** La hoja más cercana al centro de lo que se ve. */
    int pageAtCenter() const;
    /**
     * Dónde empieza cada párrafo, en hojas desde 0 (2.5 = a media tercera hoja), y al final
     * dónde termina el texto. Para las estadísticas: una hoja, un minuto.
     */
    QVector<qreal> blockPages() const;

    /** Dónde se dibuja el número de escena del guion. */
    enum class SceneNumbers { Left, Both, None };
    SceneNumbers sceneNumbers() const;
    void setSceneNumbers(SceneNumbers _where);

    /** Revisión, corrección y ayudas de la vista: rigen para la hoja actual y las siguientes. */
    const WritingAids& aids() const { return m_aids; }
    void setAids(const WritingAids& _aids);

signals:
    void zoomChanged(qreal _zoom);
    void pageCountChanged(int _count);
    /** Ya se leyó todo el texto del PDF: la búsqueda puede contar completo. */
    void pdfTextReady();

protected:
    void drawBackground(QPainter* _painter, const QRectF& _rect) override;
    /** La mesa está quieta detrás de las hojas: al desplazarse se repinta todo. */
    void resizeEvent(QResizeEvent* _event) override;
    void scrollContentsBy(int _dx, int _dy) override;
    void drawForeground(QPainter* _painter, const QRectF& _rect) override;
    bool viewportEvent(QEvent* _event) override;
    /** Sobre las hojas, la barra de escribir; en la mesa y entre hojas, la flecha (el autor, 22-dic). */
    void showPointer(const QPoint& _at);
    bool event(QEvent* _event) override;
    void wheelEvent(QWheelEvent* _event) override;
    void mousePressEvent(QMouseEvent* _event) override;
    void mouseMoveEvent(QMouseEvent* _event) override;
    void mouseReleaseEvent(QMouseEvent* _event) override;
    void mouseDoubleClickEvent(QMouseEvent* _event) override;
    void keyPressEvent(QKeyEvent* _event) override;
    void contextMenuEvent(QContextMenuEvent* _event) override;

private:
    /** La hoja que está a la altura _y de la escena (la de arriba, si cae en el hueco). */
    /** El ancho de la hoja más ancha. */
    qreal widestSheet() const;
    /** La hoja del PDF bajo el ratón y el punto dentro de ella; -1 si no hay. */
    int pdfPageAt(const QPoint& _at, QPointF* _point) const;
    void paintPdfSheet(QPainter* _painter, int _page);
    std::shared_ptr<PdfPages> m_pdf;
    QPointer<Marks> m_marks;
    QString m_pdfFile;
    QVector<qreal> m_tops; //!< dónde empieza cada página del PDF
    qreal m_widest = 0;
    QTimer* m_sharpen = nullptr; //!< al dejar de acercar, las páginas a su medida
    Mark m_picked;               //!< lo elegido (o lo que se está subrayando)
    QPointF m_pressedAt;
    int m_pressedPage = -1;
    bool m_marking = false;
    QString m_cursorInk; //!< de qué color es el puntero que se puso
    struct Match {
        int page = 0;
        int start = 0;
    };
    QVector<Match> m_matches;
    QString m_needle;
    int m_match = -1;
    void refreshSideScroll();
    /** Pone la vista en el lugar que se está cuidando; falso si no hay ninguno (o el cursor ya se fue a otra parte). */
    bool holdPlace();
    Place m_held;
    void updatePageGeometry();
    /** Pellizco y doble toque del trackpad. */
    bool handleGesture(QEvent* _event);

    WriterItem* m_writer = nullptr;
    QString m_key;
    /** Las hojas que se dejaron, de la más reciente a la más vieja. */
    QList<QPair<QString, WriterItem*>> m_kept;
    /** La hoja que se compone por adelantado; todavía no está en la escena. */
    struct Ahead {
        QString key;
        QString text;
        qreal fontSize = 0;
        WriterItem* writer = nullptr;
    };
    Ahead m_ahead;
    QTimer* m_aheadTimer = nullptr;
    QString m_cameWith;
    bool m_byMouse = false; //!< se está atendiendo un clic: la hoja no se desplaza
    qreal m_zoom = 1.0;
    bool m_seeThrough = false;
    int m_pageCount = 1;
    SceneNumbers m_sceneNumbers = SceneNumbers::Left;
    WritingAids m_aids;
};
