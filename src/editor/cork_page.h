#pragma once

#include "document/manuscript.h"
#include "theme/turns.h"
#include "theme/motion.h"
#include "storage/cork_board.h"
#include "storage/marks.h"
#include "storage/project_folder.h"

#include <atomic>
#include <functional>
#include <QPointer>
#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QImage>
#include <QPoint>
#include <QSet>
#include <QWidget>

#include <memory>

class FileWatch;
class QMenu;
class QMimeData;
namespace cork {
struct NoteLook;
}
class QTextCursor;
class QFrame;
class QLabel;
class QTimer;
class QGraphicsScene;
class QGraphicsItem;
class CorkView;
class CorkNote;
class CorkThread;
class CorkDocuments;
class CardDeck;
class CarriedPaper;
class CorkDrawer;
class ComparePane;
class PageView;
class QToolButton;

/**
 * La pestaña Corcho de un proyecto: un tablero para vomitar ideas. Post-its de colores pastel,
 * fichas en blanco, con cuadrícula o con renglones, y fotos, unidos con hilos.
 *
 *  - Clic sostenido y arrastrar mueve (varios a la vez si están elegidos); la esquina de abajo a
 *    la derecha cambia el tamaño.
 *  - Clic en uno ya elegido (o Intro) escribe en él; Esc termina.
 *  - Doble clic cambia el color (y, en una ficha, el rayado). Doble clic en el corcho vacío
 *    pega un post-it nuevo ahí.
 *  - Arrastrar desde la chincheta tiende un hilo hasta otro elemento. Arrastrar un papel con ⌥ lo duplica.
 *  - Arrastrar desde el corcho vacío elige un área; con espacio o el botón de en medio se pasea. Pellizco,
 *    ⌘+rueda o ⌘+ y ⌘− acercan y alejan.
 *  - Fotos: arrastrarlas desde Finder, pegarlas o con el botón Foto. Se copian a corcho/.
 *
 * Todo se guarda solo en .aula/corcho.json (ver storage/cork_board.h).
 */
class CorkPage : public QWidget
{
    Q_OBJECT

public:
    explicit CorkPage(QWidget* _parent = nullptr);
    void setOneByOne(bool _on) { m_oneByOne = _on; }
    ~CorkPage() override;

    /** Abre el corcho del proyecto (si ya estaba abierto, no hace nada). */
    /**
     * Antes de bajar: con sus fotos y sus papeles hechos. El corcho baja como una imagen fija; lo que no estuviera
     * al tomarla no se veía hasta que terminaba de bajar (el autor, 22-dic: «tarda demasiado en aparecer»).
     */
    void arriveComplete();
    /** Deja listo el corcho de un proyecto que todavía no se mira: papeles y fotos. */
    void warmUp(const ProjectFolder& _project);
    /**
     * Con el proyecto recién abierto, sin esperar a nada: trae a la memoria, en otros hilos, lo que se vio del corcho la última
     * vez (bocetos, páginas y credenciales) y las texturas. `warmUp` espera a que nadie toque nada, y para abrir el corcho hay que
     * mover el ratón: a quien entraba directo le tocaba todo en blanco (el autor, 23-dic).
     */
    void readAhead(const ProjectFolder& _project);
    bool setProject(const ProjectFolder& _project, QString* _error = nullptr);
    void closeProject();
    bool hasProject() const;
    /** Guarda ya lo pendiente. false si no se pudo escribir. */
    bool saveNow();

    // Edición (los atajos del menú llegan aquí cuando el corcho está a la vista).
    void undo();
    void redo();
    void cut();
    void copy();
    void paste();
    void selectAll();
    /** ¿Se está escribiendo en un post-it o una ficha? */
    bool editingText() const;

    // Zoom
    void zoomIn();
    void zoomOut();
    void zoomActualSize();
    /** Que se vea todo lo que hay clavado. */
    void zoomToFit();
    /** Lleva la vista, deslizándose, a donde están las cosas (todo a la vista, sin pasar del 100 %). */
    void goHome();
    qreal zoom() const;

    /** Agrega un elemento en _at (en unidades del corcho; sin _at, al centro de la vista). */
    CorkNote* addNote(CorkBoard::Kind _kind, const QColor& _color = {},
                      CorkBoard::Ruling _ruling = CorkBoard::Ruling::Blank,
                      const QPointF& _at = QPointF(qQNaN(), qQNaN()), bool _edit = true);
    /** Cómo nace un elemento: con los últimos colores y sujeción que se eligieron. Sin id ni lugar. */
    static CorkBoard::Item freshItem(CorkBoard::Kind _kind, const QColor& _color, CorkBoard::Ruling _ruling);
    /** Copia las fotos al proyecto y las clava a partir de _at. */
    void addPhotos(const QStringList& _files, const QPointF& _at = QPointF(qQNaN(), qQNaN()));
    /** Elige fotos y las clava en _at (sin él, al centro). */
    void choosePhotos(const QPointF& _at = QPointF(qQNaN(), qQNaN()));
    /**
     * Clava links de video como fotos (el autor, 23-dic): la miniatura y, abajo, el nombre del video en azul, que es el
     * vínculo. La miniatura se baja una vez y se guarda en corcho/, como las demás fotos: se ve sin internet.
     */
    void addVideos(const QStringList& _links, const QPointF& _at = QPointF(qQNaN(), qQNaN()));
    /** Los links de video que trae el portapapeles o lo que se arrastra (nada, si trae algo más). */
    static QStringList videosIn(const QMimeData* _data);

    /** Une dos elementos con un hilo (si no lo estaban ya). */
    /** false si ya estaban unidos (o no se puede). */
    bool addThread(CorkNote* _from, CorkNote* _to, const QColor& _color = {});
    /** Si algo cambió desde el último paso, lo vuelve un paso de ⌘Z y programa el guardado. */
    void commit();

    /** Clava una hoja (página _page) del documento _file del proyecto. */
    CorkNote* addPage(const QString& _file, int _page, const QPointF& _at = QPointF(qQNaN(), qQNaN()));
    /** ⌘B, ⌘I, ⌘U: en lo que se escribe, o en todo el texto de lo elegido. */
    void toggleEmphasis(Manuscript::Style _style);
    /** El documento que se elige a la izquierda: se despliega en el panel de la derecha. */
    /** Clava la credencial de un personaje (su ficha), con el centro en _center. */
    CorkNote* addCredential(const QString& _file, const QPointF& _center = QPointF(qQNaN(), qQNaN()));
    /** Qué punto del tablero se ve en _here (de esta página). */
    QPointF boardPoint(const QPoint& _here) const;
    /** Vuelve a pintar las credenciales cuya ficha o foto cambió. */
    void refreshCredentials();
    /** La credencial borrosa de la última vez, para el primer cuadro (nula si nunca se ha pintado). */
    QImage credentialSketch(const CorkBoard::Item& _item, bool* _current);
    /** Pinta la credencial en otro hilo, de _step píxeles, y al llegar la funde con lo que se veía. */
    void renderCredential(CorkNote* _note, int _step);
    /** Las hojas cuyo documento cambió desde que se pintaron (escrito a la izquierda o fuera de Aula). */
    void refreshSheets();
    /** Una ficha cambió de archivo (de nombre): su credencial la sigue. */
    void fileRenamed(const QString& _from, const QString& _to);
    void setCurrentDocument(const QString& _file);
    /** El panel de documentos de la derecha. */
    void setDrawerOpen(bool _open);
    /** Mueve el cajón sin cambiar lo recordado (al editar una hoja se va y al cerrar vuelve). */
    /** Las hojas del menú de la derecha, por adelantado, cuando nadie toca nada. */
    void prepareDrawer();
    QTimer* m_drawerTimer = nullptr;
    void slideDrawer(bool _in);
    void drawerSettled();
    QRect drawerRect() const;
    /** Oscurece (o aclara) el corcho detrás de la hoja abierta, con un fundido. */
    void dimCork(bool _on);
    bool drawerOpen() const;
    /** El ancho del cajón: se arrastra su orilla izquierda y se recuerda (`corcho/ancho-cajon`). */
    int drawerWidth() const;
    /** Cuánto tapa por la izquierda el panel de documentos (el corcho sigue debajo de él). */
    /** Los menús de la izquierda llegan hasta _edge; las barras se centran a la derecha de _center. */
    void setLeftInset(int _edge);
    /** Hasta dónde llegan hacia abajo las barras de arriba. */
    int barsBottom(int _left, int _right) const;
    /** Lo que se ve del corcho entre el panel izquierdo y el cajón: ahí se centra lo flotante. */
    QRect freeArea() const;
    void setDrawerWidth(int _width);
    void drawerWidthChosen();
    QWidget* drawer() const;
    /** De las primeras hojas del menú, cuántas siguen en blanco (para las pruebas). */
    int drawerBlanks() const;
    /** El documento que muestra el cajón y elegir otro ("" = lo abierto a la izquierda). */
    QString drawerDocument() const;
    void chooseDrawerDocument(const QString& _file);
    /** La hoja que se arrastra desde el cajón, a la escala del corcho, y dónde se toma. */
    QPair<QPixmap, QPoint> dragSheet(const QString& _file, int _page) const;
    bool toolbarExpanded() const { return m_moreOpen; }
    /** La hoja de un documento que se está editando sobre el corcho (nullptr si ninguna). */
    PageView* documentView() const;
    /** Vuelve a mirar si el marcatextos va en la barra (cambió un ajuste). */
    void applyMarker() { refreshMarker(); }
    /** Su archivo (vacío si no hay ninguna abierta). */
    QString documentFile() const;
    /** Añade los PDF al proyecto y devuelve sus archivos (lo pone el editor, que lleva la lista de documentos). */
    std::function<QStringList(const QStringList&)> importPdfs;
    /** Los añade y clava su primera página en _at (al salir de este evento: puede salir un aviso). */
    void pinPdfsSoon(const QStringList& _paths, const QPointF& _at);
    /** Subraya un tramo de una hoja clavada (en puntos de la hoja). */
    void highlight(CorkNote* _note, const QPointF& _from, const QPointF& _to);
    /** Fotos pedidas o leyéndose (para medir cuánto tardan en aparecer). */
    int photosPending() const { return int(m_photoRequests.size() + m_photoLoading.size()); }
    /** Papeles que esperan su imagen exacta (para las pruebas). */
    int papersPending() const;
    ComparePane* documentEditor() const;
    /** Deja de editar el documento (guarda). false si no se pudo guardar. */
    bool closeDocument();
    CorkDocuments* documents() const { return m_documents.get(); }

    /** Recortar una foto: se mueve dentro del marco y el marco cambia desde su esquina. */
    void setCropping(CorkNote* _note, bool _on);
    /** Abre el documento de una hoja encima del corcho, para escribir en él. */
    void editDocument(CorkNote* _note);

    // --- Conjuntos de fichas (el autor, 22-dic) ---
    /** Las fichas de su conjunto, en orden (ella sola si anda suelta). */
    QList<CorkNote*> deckOf(CorkNote* _note) const;
    /** Vuelve un conjunto las fichas elegidas: del color de la primera y numeradas como están acomodadas. */
    void makeDeck(const QList<CorkNote*>& _notes);
    void leaveDeck(const QList<CorkNote*>& _notes);
    /** Otra ficha después de _id, a su derecha y en su conjunto, lista para escribir. */
    void addCardAfter(const QString& _id);
    /** Acerca la ficha a la pantalla, con las de su conjunto, para escribir en ella. */
    void openDeck(CorkNote* _note, const QPointF& _local = QPointF(qQNaN(), qQNaN()));
    void closeDeck();
    bool deckOpen() const { return m_deckOpen; }
    CardDeck* deck() const { return m_deck; }
    /** Un texto que llega de fuera: post-it si cabe; si no, fichas, para no perder nada. */
    void addText(const QString& _text, const QPointF& _at = QPointF(qQNaN(), qQNaN()));

    /** Lo que se ve ahora (para pruebas): el corcho tal como se guardaría. */
    CorkBoard board() const;
    CorkView* view() const;

    /** Si alguien está tecleando en otra parte: lo que se adelanta con el corcho escondido, espera. */
    std::function<bool()> isBusy;
    bool texturesAreReady() const { return m_texturesReady; }

signals:
    /** Las texturas ya están hechas: el corcho del proyecto _path se puede preparar sin detener nada. */
    void texturesReady(const QString& _path);
    void errorOccurred(const QString& _message, const QString& _detail);
    void statusMessage(const QString& _message);
    /** Se guardó un documento desde el corcho (para que el editor vuelva a contar). */
    void documentSaved(const QString& _file);
    /** Se abrió o cerró un documento encima del corcho (los botones de la orilla cambian). */
    void documentEditorToggled();

protected:
    void resizeEvent(QResizeEvent* _event) override;
    void showEvent(QShowEvent* _event) override;
    void hideEvent(QHideEvent* _event) override;
    bool eventFilter(QObject* _watched, QEvent* _event) override;

private:
    friend class CorkView;
    friend class CorkNote;
    friend class CorkThread;
    friend class CorkNoteText;
    friend class CorkDrawer;
    friend class CardDeck;
    friend class TestCork; // las pruebas del parpadeo entregan fotos y miran el mapa

    void applyTheme();
    void buildToolbar();
    void textIsFull(CorkNote* _note);
    /** _edit ya no cabe en _note: en una ficha, sigue en la de su derecha; en lo demás, no entra. */
    void overflow(CorkNote* _note, const std::function<void(QTextCursor&)>& _edit);
    /** Donde se está escribiendo: en un papel del corcho o en una ficha ampliada. */
    CorkNote* writingNote() const;
    /** La ficha del corcho a la que corresponde (ella misma, si no es un reflejo). */
    CorkNote* realOf(CorkNote* _note) const;
    void startWriting(CorkNote* _note);
    /** Una ficha vacía como _after, a su derecha y siguiente en su conjunto (que se crea si no había). */
    CorkNote* newCardAfter(CorkNote* _after, bool _continued);
    /** Numera los conjuntos; el que se queda con una sola ficha deja de serlo. */
    void numberDecks();
    QList<CorkNote*> withDeckMates(const QList<CorkNote*>& _cards) const;
    void refreshDeck();
    void deckTyped(CorkNote* _mirror);
    void deckMoved();
    void writeInDeck(CorkNote* _mirror, const QPointF& _local);
    void closeDeckSoon();
    void ensureBackdrop();
    /** Hay algo abierto encima del corcho oscurecido (un documento o las fichas ampliadas). */
    bool overlayOpen() const { return documentEditorOpen() || m_deckOpen; }
    void requestDocumentPage(CorkNote* _note, int _width);
    void renderDocumentPages();
    /** Busca en la caché las páginas y credenciales pedidas, en otro hilo; lo que no esté se hace después. */
    void lookUpPages();
    /** Con qué se guarda la página de un documento, y cómo estaba (sirve de una sesión a otra; `sheetStamp`, no). */
    static QString pageKey(const QString& _project, const QString& _file, int _page, int _step);
    QString lastingStamp(const QString& _file) const;
    void warmTextures(const QString& _projectPath);
    void placeDocumentEditor();
    /**
     * La hoja vuela entre el corcho y el documento abierto (el autor, 21-dic): al abrir, del papel
     * clavado a su página en el documento; al cerrar, de vuelta. `_to` da, en cada cuadro, a
     * dónde va (al abrir la página se mueve mientras el panel izquierdo se pliega).
     */
    void flySheet(const QString& _noteId, const QPixmap& _start, const QImage& _end, const std::function<QRectF()>& _from,
                  const std::function<QRectF()>& _to, const std::function<void(qreal)>& _reveal);
    /** La cara exacta de un papel clavado, entero aunque se salga de la ventana. */
    QPixmap pinnedLook(const QString& _noteId) const;
    /** La página `_page` del documento abierto encima, entera, pintada por su editor. */
    QImage editorPageLook(int _page) const;
    /** Hay un documento abierto encima (no cuenta el que se va con su fundido). */
    bool documentEditorOpen() const;
    /** Dónde se ve el papel `_noteId` en la página (vacío si ya no está). */
    QRectF noteRectOnPage(const QString& _noteId) const;
    /** La página del documento, en crema y con su tinta, de `_width` píxeles. */
    QImage sheetImage(const QString& _file, int _page, int _width) const;
    void documentChanged(const QString& _file);
    /** La tinta de una página: del documento que se está editando encima, si es ese (sin guardar todavía); si no, del .md. */
    QImage sheetInk(const QString& _file, int _page, int _width, bool* _exact = nullptr);
    /** Lo que mide una hoja en el corcho. */
    QSizeF sheetSize(const QString& _file, int _page) const;
    /** Repinta juntas las hojas de _file que se ven; _edited: también la que se está editando. */
    void freshenSheets(const QString& _file, bool _edited = true);
    /** Se escribió en la hoja abierta: sus copias se ponen al día. */
    void sheetTyped();
    QString sheetStamp(const QString& _file) const;
    void watchSheet(const QString& _file);
    /** Con qué versión del archivo se pintaron sus hojas; desde aquí se vigila por si lo cambia otro programa. */
    void rememberSheet(const QString& _file, const QString& _stamp);
    QMenu* sizeMenu(const QList<CorkNote*>& _notes, QWidget* _parent);
    /** La barra muestra lo que se puede hacer con lo elegido; sin nada elegido, crear. */
    void refreshToolbar();
    /** Alto, márgenes, letra e iconos de las barras según el tamaño de la ventana (Widgets). */
    void styleToolbar();
    QList<CorkThread*> selectedThreads() const;
    void placeToolbar();
    void updateZoomLabel();
    void updateEmptyHint();

    /** Pone en el tablero _board (deshacer, cargar, cambios de fuera), conservando lo elegido. */
    void rebuild(const CorkBoard& _board);
    void scheduleSave();
    void checkDisk();
    void takeTheirs(const CorkBoard& _theirs);

    // Lo que piden los elementos.
    qreal nextZ();
    void noteGeometryChanged(CorkNote* _note);
    void scheduleEdit(CorkNote* _note, const QPointF& _local);
    void cancelScheduledEdit();
    /** Una letra tecleada con un solo papel elegido entra en él, sin doble clic. false si no es para escribir. */
    bool resumeWriting(QKeyEvent* _event);
    void finishEditing(CorkNote* _except = nullptr);
    void editingFinished(CorkNote* _note);
    void chooseColor(CorkNote* _note, const QPoint& _screenPos);
    void chooseThreadColor(CorkThread* _thread, const QPoint& _screenPos);
    void choosePinColor(CorkNote* _note, const QPoint& _screenPos);
    void addPinMenu(QMenu* _menu, const QList<CorkNote*>& _notes, CorkNote* _current);
    QList<CorkThread*> threadsToColor(CorkThread* _thread) const;
    /** Los colores con que nacen hilos y chinchetas: los últimos que se eligieron. */
    static QColor newThreadColor();
    static QColor newPinColor();
    static CorkBoard::PinStyle newPinStyle();
    void noteMenu(CorkNote* _note, const QPoint& _screenPos);
    void threadMenu(CorkThread* _thread, const QPoint& _screenPos);
    void boardMenu(const QPointF& _scenePos, const QPoint& _screenPos);
    void deleteSelection();
    void bringToFront(const QList<CorkNote*>& _notes);
    void sendToBack(const QList<CorkNote*>& _notes);
    QList<CorkNote*> selectedNotes() const;
    CorkNote* noteAt(const QPointF& _scenePos, CorkNote* _except = nullptr) const;
    CorkNote* note(const QString& _id) const;

    // Hilos
    void startThread(CorkNote* _from, const QPointF& _scenePos, const QColor& _color = {});
    void moveThread(const QPointF& _scenePos);
    void endThread(const QPointF& _scenePos);
public:
    /** Lleva a _offset de los originales una copia de lo elegido; la primera vez, la crea. */
    void dragCopies(const QPointF& _offset);
    /** Se soltaron las copias: se quedan ahí (un solo paso de ⌘Z). */
    void dropCopies();
    bool duplicating() const { return !m_copies.isEmpty(); }
    /** Se está tendiendo un hilo (desde una chincheta o desanclando uno). */
    bool threading() const { return m_dragThread != nullptr; }
    /** Desancla el extremo de _thread más cercano a _scenePos; el otro queda donde estaba. */
    void startRewire(CorkThread* _thread, const QPointF& _scenePos);
    /**
     * Mantener presionado: si el ratón sigue abajo en el mismo lugar después de un momento, _action.
     * trackPress lleva dónde está; releaseHold lo cancela.
     */
    void startHold(const QPointF& _scenePos, const std::function<void(const QPointF&)>& _action);
    void trackPress(const QPointF& _scenePos);
    void releaseHold();

    /** La chincheta elegida (su papel queda elegido; la barra muestra las opciones de la chincheta). */
    CorkNote* pinFocus() const { return m_pinFocus; }
    void setPinFocus(CorkNote* _note);

private:
    /** Toma la medida que tendrá aunque siga escondido: sin ella la primera vista sale mal ajustada. */
    void takeSize();
    bool m_measuring = false;
    /** «Conectar con…»: el siguiente clic en otro elemento tiende el hilo. */
    void connectNext(CorkNote* _from);
    bool connectingFrom(CorkNote* _target);
    void removeThread(CorkThread* _thread);
    /** Muestra la chincheta de los post-its que tienen hilo. */
    void refreshThreadedPins();

    // Fotos
    /** Pide en internet, en otro hilo, el nombre y la miniatura de los videos a los que les falten. */
    void fetchVideos();
    /** Llegaron. No es un paso de ⌘Z: también se ponen en los pasos guardados, así que deshacer y rehacer no los pierden. */
    void videoArrived(const QString& _link, const QString& _name, const QString& _file, const QSize& _source);
    void requestPhoto(CorkNote* _note, int _width);
    void loadPhotos();
    void photoLoaded(const QString& _id, const QImage& _image, const QSize& _shown, int _step);

    // Rendimiento: cada papel se pinta en su imagen (ver CorkNote::paint) y el zoom la escala.
    /** El tamaño (píxeles por unidad) al que conviene pintar ahora: escalones mientras el zoom se
     *  mueve, el exacto cuando se detiene. */
    qreal renderScale(qreal _deviceScale) const;
    void scheduleRender(CorkNote* _note);
    /** Pinta el papel en otro hilo; al terminar llama `CorkNote::rendered` con el número que regresa. */
    quint64 renderElsewhere(CorkNote* _note, const cork::NoteLook& _look, qreal _scale, int _halves, quint64 _key);
    bool wholeFrame() const { return m_wholeFrame; }
    /** Fundir cuesta pintar dos veces: si llegan muchos a la vez, solo los primeros. */
    bool mayFade();
    QString sketchKey(const QString& _noteId) const;
    /** Pinta lo pendiente sin pasar de unos milisegundos por vuelta (el zoom nunca espera). */
    void renderPending();
    /** Pide las fotos y las hojas que se van a ver, y sus papeles, sin que el corcho esté a la vista. */
    void prepareVisible();
    bool m_wholeFrame = false; //!< este cuadro va entero, cueste lo que cueste
    bool m_warming = false; //!< escondido y preparándose
    void forgetNote(CorkNote* _note);

    /** Terminó de pintarse un cuadro: lo que costó decide cuánto se adelanta entre este y el siguiente. */
    void frameDone() { m_lastFrame = m_frameClock.isValid() ? m_frameClock.nsecsElapsed() / 1e6 : 0; }

    // --- El mapa: el tablero de lejos (el autor, 20-dic: «al hacer zoom out la imagen podría perder
    // calidad con una especie de merge»; «eso aplica para todo»). Con la vista lejos, el corcho
    // entero se pinta en mosaicos de baja resolución y los papeles, hilos y fotos no se pintan
    // uno por uno ni se recargan nítidos. Un mosaico se rehace solo donde algo cambió.
    static constexpr qreal kMapScale = 0.125; //!< píxeles por unidad de los mosaicos
    static constexpr int kMapTile = 512; //!< lado de un mosaico, en píxeles
    /** ¿La vista está tan lejos que se pinta el mapa? (lo decide la vista en cada cuadro) */
    bool mapShowing() const { return m_mapShowing; }
    void setMapShowing(bool _showing);
    /** Un papel o hilo no se pinta solo si lo cubre el mapa (lo elegido sí: va encima). */
    bool coveredByMap() const { return m_mapShowing && !m_renderingMap; }
    bool renderingMap() const { return m_renderingMap; }
    /** En este cuadro los hilos ya se pintaron junto con el corcho (`CorkView::drawBackground`). */
    bool threadsArePainted() const { return m_threadsPainted; }
    void setThreadsPainted(bool _painted) { m_threadsPainted = _painted; }
    /** Y los papeles también; cada uno recuerda si fue de esos (`CorkNote::setPainted`). */
    bool papersArePainted() const { return m_threadsPainted; }
    /** Este papel se está fundiendo: hace falta otro cuadro. Uno para todos, no un aviso por papel. */
    void fadeOn(CorkNote* _note);
    /**
     * Los papeles que aún no tienen imagen nacen juntos: mientras se junta lo que lleva el cuadro, cada uno se apunta, y `bearAll`
     * los pinta en todos los núcleos. Uno por uno, abrir un corcho de cientos detenía la ventana un décimo de segundo.
     */
    bool gathering() const { return m_gathering; }
    /** Para comprobar que repartir no cambia lo que se ve: cada papel por su cuenta, como los pinta Qt. */
    bool m_oneByOne = false;
    void setGathering(bool _on) { m_gathering = _on; }
    /** false si ya no caben más en este cuadro (con _urgent siempre caben). */
    bool bear(CorkNote* _note, qreal _scale, bool _urgent);
    void bearAll();
    void rememberNote(CorkNote* _note);
    /** Hay muchos papeles elegidos: se marcan con su línea, sin levantarse (`CorkNote::isLifted`). */
    bool manyChosen() const { return m_chosen > 12; }
    int m_chosen = 0;
    /** Algo cambió en esta parte del tablero: sus mosaicos se rehacen. */
    void mapChanged(const QRectF& _sceneRect);
    void paintMap(QPainter* _painter, const QRectF& _sceneRect, qreal _deviceScale);
    void clearMap();
    int frame() const { return m_frame; }
    /** ¿Queda tiempo en este cuadro para rehacer la imagen de otro papel? (la primera, siempre) */
    bool renderBudgetLeft()
    {
        return m_wholeFrame || m_frameRenders++ == 0 || !m_frameClock.isValid() || m_frameClock.elapsed() < 6;
    }
    bool viewSettledNow() const;
    void nextFrame()
    {
        // En un recorrido largo la vista no se aquieta: cada tanto se suelta lo que quedó atrás.
        m_frameClock.start();
        m_frameRenders = 0;
        m_frameShared.store(m_frame + 1, std::memory_order_relaxed);
        if (++m_frame % 90 == 0) {
            QMetaObject::invokeMethod(this, [this] { trimCaches(); }, Qt::QueuedConnection);
        }
    }
    void viewSettled();
    /** Suelta las imágenes de lo que no se ve si ocupan demasiada memoria. */
    /** _spare: todo lo que no se ve. Dice si soltó algo. */
    bool trimCaches(bool _spare = false);
    QString photoPath(const QString& _relative) const;

    QPointF newItemPosition(const QSizeF& _size);
    void saveViewState();
    void restoreViewState();

    ProjectFolder m_project;
    CorkFile m_file;
    QHash<QString, QString> m_credentialStamps; //!< cómo estaba cada ficha al pintar su credencial
    CorkBoard m_committed; //!< el último paso de ⌘Z
    CorkBoard m_saved;     //!< lo último que se leyó o escribió en disco
    /** Un paso de ⌘Z: el tablero de antes o, si lo que se hizo fue subrayar una hoja, eso. */
    struct Step : CorkBoard {
        Step() = default;
        Step(const CorkBoard& _board) : CorkBoard(_board) {}
        Marks::Change marks;
    };
    QVector<Step> m_undo;
    qint64 m_undoItems = 0; //!< cuántos papeles suman, para no llenar la memoria
    QVector<Step> m_redo;
    bool m_rebuilding = false;
    /** Los hilos de cada papel, para moverlos sin recorrer todo el corcho (ver g_threadGeneration). */
    QHash<const QGraphicsItem*, QVector<QGraphicsItem*>> m_threadsOf;
    quint64 m_threadsOfGeneration = ~quint64(0);

    QGraphicsScene* m_scene = nullptr;
    CorkView* m_view = nullptr;
    QFrame* m_toolbar = nullptr;
    Motion::IconSwap* m_saveMark = nullptr;
    int m_savedShown = -1;
    void showSaved(bool _saved, const QString& _why = {});
    QFrame* m_moreBar = nullptr; //!< la letra y el tamaño, debajo, cuando no caben arriba
    bool m_moreOpen = false; //!< la barra ampliada (se lee de los ajustes al crear la página)
    QWidget* m_createGroup = nullptr;
    QWidget* m_selectionGroup = nullptr;
    QTimer* m_toolbarTimer = nullptr;
    QLabel* m_zoomLabel = nullptr;
    QToolButton* m_zoomButton = nullptr;
    /** Los iconos de crear: cómo se dibujan, cuánto miden en el tamaño mediano y cómo se apagan. */
    struct BarIcon {
        QString id;
        QToolButton* button = nullptr;
        std::function<QIcon()> icon;
        QSize size;
    };
    QList<BarIcon> m_barIcons;
    /** Lo que se toma de cada botón de crear, y cómo se suelta en el corcho. */
    struct BarPaper {
        CorkBoard::Kind kind = CorkBoard::Kind::PostIt;
        CorkBoard::Ruling ruling = CorkBoard::Ruling::Blank;
    };
    QHash<QObject*, BarPaper> m_barPapers;
    QPointer<QToolButton> m_pressedButton; //!< el botón de crear que se tiene apretado
    QPointF m_pressedAt; //!< dónde, en la pantalla
    QTimer* m_pickTimer = nullptr;
    QPointer<CarriedPaper> m_inHand;
    /** Mantener presionado (o arrastrar) un botón de crear: su papel queda en la mano (el autor, 23-dic). */
    void pickFromBar();
    void dropFromBar(const BarPaper& _paper, const QPointF& _mouse, const QPointF& _grip);
    QLabel* m_emptyHint = nullptr;
    QTimer* m_saveTimer = nullptr;
    QTimer* m_editTimer = nullptr;
    QTimer* m_diskTimer = nullptr;
    QTimer* m_photoTimer = nullptr;
    FileWatch* m_watcher = nullptr;
    CorkNote* m_pendingEdit = nullptr;
    QPointF m_pendingEditPos;
    CorkThread* m_dragThread = nullptr;
    QVector<QPair<CorkNote*, QPointF>> m_copies; //!< las copias que se arrastran y dónde está su original
    CorkNote* m_threadFrom = nullptr;
    CorkThread* m_rewiring = nullptr; //!< el hilo que se está desanclando (escondido mientras)
    CorkNote* m_pinFocus = nullptr;
    QTimer* m_holdTimer = nullptr;
    QPointF m_holdPos;
    std::function<void(const QPointF&)> m_holdAction;
    QPointer<class QVariantAnimation> m_toolbarAnimation;
    bool m_texturesReady = false, m_warmingTextures = false;
    CorkNote* m_connectFrom = nullptr;
    QHash<CorkNote*, int> m_photoRequests;
    QSet<QString> m_videoJobs; //!< los videos por los que ya se preguntó con este proyecto abierto
    QHash<QString, int> m_photoLoading; //!< id → escalón que se está leyendo en otro hilo
    QHash<QString, int> m_photoWanted; //!< el último tamaño pedido de cada foto (no se borra al llegar)
    Turns::Line m_reading { Turns::Turn::Soon, 8 }; //!< leen las fotos
    Turns::Line m_looks { Turns::Turn::Seen, 6 }; //!< traen de la caché páginas y credenciales (`lookUpPages`)
    QSet<QString> m_lookups; //!< las que se están buscando
    QSet<QString> m_unknown; //!< las que no estaban: hay que hacerlas
    bool m_arriving = false; //!< el corcho está por bajar: lo que falte se hace ya
    Turns::Line m_painting { Turns::Turn::Seen, 6 }; //!< pintan los papeles (`renderElsewhere`)
    QHash<quint64, CorkNote*> m_flying; //!< los que se están pintando
    quint64 m_flights = 0;
    QElapsedTimer m_fadeWindow;
    QElapsedTimer m_away; //!< desde cuándo está escondido
    int m_fades = 0;
    QTimer* m_renderTimer = nullptr;
    QList<CorkNote*> m_renderQueue;
    QSet<CorkNote*> m_queued;
    QHash<QPoint, QImage> m_mapTiles;
    QSet<QPoint> m_mapDirty;
    bool m_mapShowing = false;
    bool m_threadsPainted = false;
    QSet<CorkNote*> m_fading;
    bool m_gathering = false;
    struct Births; //!< los que van a nacer en este cuadro
    std::unique_ptr<Births> m_births;
    QHash<QString, CorkNote*> m_byId; //!< para no recorrer el corcho entero buscando uno
    bool m_renderingMap = false; //!< lo que ya está en la cola (buscar en la lista, con miles, trababa)
    std::unique_ptr<CorkDocuments> m_documents;
    QHash<CorkNote*, int> m_pageRequests;
    QToolButton* m_markerButton = nullptr;
    QToolButton* m_inkButton = nullptr;
    QPointer<Marks> m_marks;
    /** Que se vea (o no) el marcatextos en la barra: solo si hay hojas a las que sirva. */
    void refreshMarker(bool _measure = true);
    void rememberMarks(const Marks::Change& _change);
    /** Llegó la página de un PDF. */
    void pdfArrived(const QString& _file, int _page);
    /** Lo subrayado cambió: sus hojas y sus miniaturas. */
    void marksChanged(const QString& _file);
    QTimer* m_pageTimer = nullptr;
    QSet<QString> m_credentialJobs; //!< las credenciales que se están pintando en otro hilo
    QTimer* m_liveTimer = nullptr; //!< las copias de la hoja que se edita
    QHash<QString, QString> m_sheetStamps; //!< cómo estaba cada documento al pintar sus hojas
    CorkDrawer* m_drawer = nullptr;
    class GlassButton* m_drawerButton = nullptr;
    ComparePane* m_documentEditor = nullptr;
    bool m_editingSheet = false; // hay una hoja abierta encima (aunque el editor aún no se vea: la hoja vuela)
    QWidget* m_documentBackdrop = nullptr;
    QLabel* m_flight = nullptr;
    QWidget* m_slideCover = nullptr; //!< foto fija del corcho bajo el cajón mientras se desliza
    int m_drawerWidth = 196;
    int m_leftInset = 0; //!< la hoja que vuela al abrir o cerrar
    CorkNote* m_editedPage = nullptr;
    CardDeck* m_deck = nullptr;
    bool m_deckOpen = false;
    CorkNote* m_cropping = nullptr;
    QString m_currentDocument;
    qint64 m_lastFullNotice = 0;
    int m_frame = 0;
    QElapsedTimer m_frameClock;
    qreal m_lastFrame = 0; //!< lo que costó pintar el último cuadro, en ms
    std::atomic<int> m_frameShared{0}; //!< m_frame, para los hilos que leen fotos
    int m_frameRenders = 0;
    int m_photoOrder = 0; //!< las fotos pedidas al final se leen primero
    mutable QMutex m_wantedLock;
    QHash<QString, int> m_wantedShared; //!< el escalón pedido de cada foto, para los hilos
    qreal m_z = 0;
    int m_cascade = 0;
};
