#pragma once

#include "storage/action_history.h"
#include "storage/project_undo.h"
#include "document/work_time.h"

#include "document/manuscript.h"
#include "document/statistics.h"
#include "editor/export_dialog.h"
#include "editor/exporter.h"
#include "storage/open_document.h"
#include "storage/project_folder.h"

#include <QSet>
#include <QElapsedTimer>
#include <QPointer>
#include <QWidget>

#include <functional>

class FileWatch;
class QLabel;
class QToolButton;
class QComboBox;
class QTreeWidget;
class QTreeWidgetItem;
class QTimer;
class QFrame;
class QLineEdit;
class QVariantAnimation;
class FlatButton;
class GlassButton;
class GlassCard;
class SideRail;
class DocumentsCard;
class ExportCard;
class DeskCard;
class PageSheet;
class MemoryPage;
class PageView;
class PaneBar;
class ComparePane;
class QSplitter;

/**
 * El editor de un proyecto: a la izquierda sus documentos (portada, guion, notas...), a la
 * derecha las hojas carta del documento abierto con el formato de su tipo. Cada documento se
 * guarda solo en su .md. Si otro programa (Obsidian, Claude) cambia el archivo abierto, lo
 * recarga; si además hay cambios sin guardar aquí, pregunta en vez de pisar nada.
 */
class PageEditor : public QWidget
{
    Q_OBJECT

public:
    explicit PageEditor(QWidget* _parent = nullptr);

    /** Abre el proyecto en su último documento. Devuelve false (y llena _error) si falla. */
    /** _backedUp: quien llama ya hizo la copia de seguridad (en otro hilo). */
    bool open(const ProjectFolder& _project, QString* _error = nullptr, bool _backedUp = false);
    /**
     * El proyecto está por abrirse (su carpeta va subiendo): el guion que se va a ver se compone desde ahora, a
     * pedacitos. Solo lee, y solo cuando sus archivos ya están en la Mac.
     */
    void prepareToOpen(const ProjectFolder& _project);
    void dropPrepared();

    /** Guarda ya lo que haya pendiente. Devuelve false si no se pudo escribir. */
    bool saveNow();
    /** Guarda todo lo pendiente: las dos hojas, la pestaña del proyecto y el tiempo. */
    bool saveAll();
    /** La copia del texto que no se pudo guardar en el proyecto (vacío si no hay). */
    QStringList rescued() const;

    /** Guarda y suelta el proyecto. */
    /** Guarda, copia y cierra. _backupLater: la copia, en otro hilo (al cerrar la app, aquí mismo). */
    void closeProject(bool _backupLater = false);

    ProjectFolder project() const;
    bool hasProject() const;
    /** El tipo del documento abierto. */
    Manuscript::Kind documentKind() const;
    void focusWriter();

    // Documentos
    /** Abre otro documento del proyecto (guarda antes el actual). */
    bool openDocument(const QString& _file);
    void newDocument();
    /**
     * Añade PDF al proyecto (el autor, 22-dic): se copian a su carpeta, el original no se toca y no se editan. Sin
     * _paths, se eligen. Devuelve los archivos que entraron; con _open, se abre el último.
     */
    QStringList importPdf(QStringList _paths = {}, bool _open = true);
    void renameCurrentDocument();
    /** Lo mismo ya con el nombre; devuelve por qué no se pudo. */
    QString renameDocument(const QString& _file, const QString& _title);
    void removeCurrentDocument();
    /** Lo quita sin preguntar (va a _papelera); se puede deshacer. */
    QString removeDocument(const QString& _file);
    /**
     * Nueva versión del documento abierto (o del de _file): copia su texto, o en blanco con
     * _blank (el "+" del panel).
     */
    void addVersion(const QString& _file = {}, bool _blank = false);
    /** Crea la versión _name a partir de _source y la abre; devuelve el porqué si no se pudo. */
    QString createVersion(const QString& _source, const QString& _name, bool _blank);
    /** El color de la versión o documento abierto (vacío: sin color). */
    void setCurrentColor(const QString& _color, const QString& _file = {});
    void renameCurrentVersion();
    /** Sube (-1) o baja (+1) el documento abierto, con todas sus versiones. */
    void moveCurrentDocument(int _delta, const QString& _file = {});
    /** Nueva ficha de personaje o locación. */
    void newMemoryEntry(const QString& _folder);
    /** Crea las fichas que falten a partir del guion. */
    void fillMemoryFromScreenplay(const QString& _folder);
    void nextDocument();
    void previousDocument();
    /** La cápsula de la izquierda, desplegada o recogida en el logo. */
    void setDocumentsVisible(bool _visible);
    bool documentsVisible() const;

    // Edición
    /** ⌘B, ⌘I, ⌘U: en el cuadro con el foco o en la hoja activa. */
    void toggleEmphasis(Manuscript::Style _style);
    void undo();
    void redo();
    void cut();
    void copy();
    void paste();
    void selectAll();

    // Zoom
    void zoomIn();
    void zoomOut();
    void zoomActualSize();
    void zoomToWidth();

    /** La pestaña del proyecto: título, tagline, logline, póster y qué se despliega. */
    void showProjectPage();
    /** El panel de estadísticas del guion (resumen, escenas, locaciones, reparto). */
    void showStatistics();
    /** La memoria: la última ficha que se vio, o la primera. */
    void showMemory();
    /** Cierra la pantalla completa abierta y vuelve al documento o al corcho de donde se vino. */
    void closeScreen();
    /** Dónde se ve la hoja abierta (para la animación con que se entra y se sale de un proyecto). */
    QRectF pageRect() const;
    /**
     * Muestra una página de otro (Ajustes) a pantalla completa, como las de aquí. Al dejarla avisa
     * con pageLeft; la página sigue siendo de quien la dio.
     */
    /** Arma por adelantado una página de afuera, para que abra sin esperar. */
    void warmPage(QWidget* _page);
    void adoptPage(QWidget* _page); //!< `PageSheet::adopt`
    /** Alguien escribe, o hay un menú o una pantalla abiertos o recién movidos: nada caro ahora. */
    bool isBusy() const;
    /** ¿Hay una pantalla completa abierta? */
    bool isScreenOpen() const;
    void showPage(QWidget* _page, const QString& _title);
    /** El corcho de las ideas del proyecto (post-its, fichas, fotos e hilos). */
    void showCork();
    /**
     * Abre _file junto al documento abierto, lado a lado: las dos hojas se editan a la vez y
     * cada una guarda en su archivo.
     */
    void compareWith(const QString& _file);
    void closeCompare();
    bool comparing() const;

    /** Abre _file y lleva el cursor al encabezado de la escena _number (desde 1). */
    void goToScene(const QString& _file, int _number);

    /** La lupa: abre el campo de búsqueda (⌘F) y salta entre coincidencias (⌘G, ⇧⌘G). */
    void startSearch();
    void closeSearch();
    void findText(bool _backward, bool _fromSelectionStart = false);

    /** Número de escena: "izquierda" (el del autor), "ambos" (como STARC) o "ninguno". */
    QString sceneNumbers() const;
    void setSceneNumbers(const QString& _where);

    /** Cambia el tipo del bloque actual, si es de la misma familia que el documento. */
    void setBlockType(Manuscript::Block _type);

    /** Pregunta y aplica la tipografía del proyecto. */
    void chooseFont();

    /** Exporta el documento abierto (con la página de título delante, según Ajustes). */
    void exportDocument(Exporter::Format _format);
    /** Lo que se eligió en la hoja de exportar: pregunta dónde y lo escribe. */
    void exportChosen(const ExportDialog::Selection& chosen);
    /** Exportar… (⇧⌘E): el diálogo con el último formato usado. */
    void exportWithLastFormat();
    /** El menú del botón de exportar, junto a él. */
    void showExportMenu();
    /** El autor del proyecto, o el de Ajustes si el proyecto no tiene uno propio. */
    QString effectiveAuthor() const;
    /** Pone el autor nuevo en la página de título (si estaba vacía o decía _previous). */
    void applyAuthor(const QString& _author, const QString& _previous);
    /** Vuelve a leer los ajustes de la memoria y redibuja el panel. */
    void refreshMemory();
    /** Vuelve a leer de Ajustes la revisión, la corrección y las ayudas de la vista. */
    void applyPreferences();
    /** Hace una copia de seguridad del proyecto ya (si cambió algo desde la última).
     *  Devuelve la ruta de la copia, o vacío. */
    QString backupNow(QString* _error = nullptr);
    /** Lo mismo, sin detener la pantalla: la copia de cada 20 minutos. */
    void backupInBackground();
    /** Lo que no se pueda guardar en su lugar va a la carpeta de copias de ahora. */
    void applyRescueFolder();
    /** Junta fichas repetidas y saca las vacías que ningún guion usa (pregunta antes). */
    void tidyMemory();

signals:
    /** Las pantallas del proyecto ya están preparadas; sigue lo de afuera (Ajustes). */
    void screensPrepared();
    void backRequested();
    /** «Todos los ajustes», en la tarjeta de la tuerca. */
    void settingsRequested();
    void pageLeft(QWidget* _page);
    /** Se desplegó o se recogió la cápsula (para el menú Ver). */
    void documentsVisibilityChanged(bool _visible);
    /** Cambió el documento abierto (para que la ventana ajuste menús y título). */
    void documentChanged();

protected:
    void paintEvent(QPaintEvent* _event) override;
    void resizeEvent(QResizeEvent* _event) override;
    bool eventFilter(QObject* _watched, QEvent* _event) override;

private:
    /** Avisa a la CLI qué está abierto (storage/app_state.h). */
    void publishState();
    void applyTheme();
    void onTextChanged();
    void onFileChanged();
    /** Entra en conflicto: la copia aparte y el aviso para elegir. */
    void showConflict(const QString& _why);
    void applyExternalText(const QString& _text);
    QString currentMarkdown() const;
    bool hasLocalChanges() const;
    void watchFile();
    void setStatus(const QString& _text, bool _isError = false);
    void updateWordCount();
    void updateBlockLabel();
    void reloadDocumentList();
    void selectCurrentDocumentInList();
    void showTreeMenu(const QPoint& _pos);
    /** El menú de un documento, una versión o una ficha (_type es un ItemType). */
    void showItemMenu(int _type, const QString& _target, const QString& _folder, const QPoint& _at);
    void onRailPressed(int _item);
    /** Abre una tarjeta junto a la cápsula, o la cierra si ya estaba abierta. */
    void toggleCard(GlassCard* _card, QWidget* _anchor);
    QRect cardRect(GlassCard* _card) const;
    void refreshDocumentsCard();
    /** Lo que se ve detrás de una pantalla completa: la mesa con las hojas, o el corcho. */
    QPixmap lookBehind();
    /** Lo que hay detrás de la pantalla completa abierta, con su medida y su color de ahora. */
    QPixmap behindScreen();
    /** Cambió la mesa: se ve en las hojas o detrás de la pantalla abierta. */
    void deskChanged();
    /** De _before a lo que se ve ahora en las hojas o en el corcho, con un fundido debajo de los flotantes. */
    /** Clic sostenido en la credencial de un personaje: se lleva al corcho en la mano. */
    void carryCredential(const QPixmap& _look, const QRect& _onScreen, const QPoint& _mouse);
    QPointer<class CarriedCard> m_carried;
    void dissolveFrom(const QPixmap& _before, int _ms = 240);
    QRect railRect() const;
    /** Los documentos y fichas del panel, en el orden en que se ven. */
    QStringList openableFiles() const;
    /** Si _document es una versión del documento principal, la escribe en la página de título. */
    void syncTitlePageVersion(const ProjectFolder::Document& _document);
    void fillBlockChooser();
    /** El cursor cambió de bloque en el guion: crea las fichas que falten del que dejó. */
    void onCursorMoved();
    void createMemoryFromBlock(int _blockNumber, bool _headingsToo);
    /** Las apariciones de cada personaje y locación, a la derecha de su ficha. */
    void updateMemoryCounts();
    /** El guion con el que se hicieron las cuentas que se ven. */
    QString m_countedFile;
    bool m_openingProject = false; //!< las cuentas se ponen una vez, ya con el documento abierto
    QHash<QString, QHash<QString, ProjectFolder::Appearances>> m_openingCounts; //!< por carpeta, las que se hicieron al armar la lista
    QString m_openingCountsOf; //!< de qué guion son
    /** Guarda lo plegado del panel lateral de este proyecto. */
    void saveCollapsed();
    /** ¿Los atajos de Edición van al guion? Solo si es lo que se ve. */
    bool writerHasTheText() const;
    bool fichaHasTheText() const;
    /** ¿Los atajos de Edición y de zoom van al corcho? Solo si es lo que se ve. */
    bool corkHasTheKeys() const;
    void placeFloating();
    /** Las hojas donde se está escribiendo: la principal o, al comparar, la de la derecha. */
    /** Lo subrayado del proyecto abierto. */
    class Marks* marks();
    QPointer<class Marks> m_marks;
    /** El PDF que se está viendo (para copiar y ⌘Z); nulo si lo activo no es un PDF. */
    PageView* pdfWithTheKeys() const;
    PageView* activeView() const;
    PaneBar* activeBar() const;
    Manuscript::Kind activeKind() const;
    /** Al comparar, la hoja de la derecha es la activa: se ve su widget y no el de la otra. */
    void setCompareActive(bool _active);
    /** El nombre del documento abierto en su widget, solo al comparar. */
    void updatePaneNames();
    /**
     * Lo elegido en el panel: al comparar, se abre en la hoja donde se estuvo escribiendo al
     * último (la izquierda o la derecha); si no, como siempre.
     */
    void openFromList(const QString& _file);
    /** La tipografía de un documento: la suya (novela y poema), la del proyecto o la de su tipo. */
    QString fontFor(Manuscript::Kind _kind, const QString& _file = {}) const;
    /** Su tamaño de letra, en puntos. */
    qreal sizeFor(const QString& _file) const;
    QString currentFilePath() const;
    /** ¿Está abierta una ficha de la memoria (en la vista de ficha, no en hojas)? */
    bool fichaOpen() const;
    /** Muestra una sola de las páginas: las hojas o el corcho, o una pantalla completa encima. */
    void showOnly(QWidget* _page);
    void loadFicha(const QString& _text);
    Statistics::Report computeStatistics(const QString& _file);

    ProjectFolder m_project;
    QString m_file;
    Manuscript::Kind m_kind = Manuscript::Kind::Novel;
    /** El archivo abierto: guarda, compara con el disco y aparta copias (nunca pisa a ciegas). */
    OpenDocument m_document;
    bool m_loading = false;
    int m_checks = 0; //!< veces seguidas que el archivo salió vacío o ilegible
    QElapsedTimer m_unsavedSince;

    QWidget* m_topBar = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_blockType = nullptr;
    QLabel* m_pages = nullptr;
    QLabel* m_words = nullptr;
    QLabel* m_zoom = nullptr;
    QLabel* m_status = nullptr;

    QTreeWidget* m_tree = nullptr;
    /** Lo plegado en el panel (por nombre), para que siga plegado al recargarlo. */
    QSet<QString> m_collapsed;

    SideRail* m_rail = nullptr;          //!< la cápsula de iconos
    GlassButton* m_aulaButton = nullptr; //!< el logo: recoge y despliega la cápsula
    GlassButton* m_gearButton = nullptr;
    GlassButton* m_centerButton = nullptr; //!< en el corcho: volver a donde están las cosas
    DocumentsCard* m_documentsCard = nullptr;
    ExportCard* m_exportCard = nullptr;
    DeskCard* m_deskCard = nullptr;
    PageSheet* m_sheet = nullptr;
    QPixmap m_deskLook; //!< las hojas con la mesa de antes, para fundirla con la nueva
    MemoryPage* m_memoryPage = nullptr;
    QWidget* m_screen = nullptr;    //!< lo que se ve: las hojas, el corcho o una pantalla
    QWidget* m_extraPage = nullptr; //!< la pantalla de otro (Ajustes)
    QString m_extraTitle;
    QPixmap m_behind;
    bool m_corkBehind = false;      //!< detrás de la pantalla está el corcho
    bool m_returnToCork = false;
    /** Anota en los ajustes en qué parte del documento abierto se está (nunca en el proyecto). */
    void rememberPlace();
    QTimer* m_placeTimer = nullptr;
    QString m_lastPlace; //!< el documento al que pertenecen m_lastScroll y m_lastCursor
    QList<class GlassCard*> m_cards; //!< las que salen de la cápsula y de la tuerca
    int m_lastScroll = 0;
    int m_lastCursor = 0;
    QString m_lastDocument;         //!< el último que no es una ficha
    QMap<QString, QString> m_lastFicha; //!< carpeta → la última ficha que se vio
    bool m_railClosedForSheet = false;
    /** El bloque donde estaba el cursor (para saber cuál dejó). */
    int m_lastBlock = -1;
    PaneBar* m_bar = nullptr;
    ComparePane* m_compare = nullptr;
    QSplitter* m_split = nullptr;
    bool m_compareActive = false;
    /** El zoom de la hoja antes de comparar: al cerrar la comparación vuelve a él. */
    qreal m_zoomBeforeCompare = 0;

    QWidget* m_banner = nullptr;
    QLabel* m_bannerText = nullptr;

    PageView* m_view = nullptr;
    QTimer* m_backupTimer = nullptr;
    // El tiempo de trabajo (Estadísticas › Tiempo): un reloj de un segundo.
    void tickWorkTime();
    void flushWorkTime();
    void showWorkTime();
    QTimer* m_workClock = nullptr;
    QElapsedTimer m_sinceWriting;  //!< desde el último cambio del texto
    QElapsedTimer m_sinceActivity; //!< desde lo último que se hizo (teclear, cursor, abrir)
    QString m_workProject;         //!< a qué proyecto pertenece lo que falta guardar
    int m_pendingWriting = 0;
    int m_pendingThinking = 0;
    int m_sessionWriting = 0;
    int m_sessionThinking = 0;
    QMap<QString, WorkTime::Time> m_pendingPlaces; //!< lo que falta guardar, por lugar
    QMap<int, WorkTime::Time> m_pendingHours; //!< y a qué hora
    QVector<WorkTime::Day> m_otherDays; //!< los de los demás proyectos, para la racha
    void loadOtherDays();
    void prepareCork(); //!< el corcho, listo por si se abre; en cuanto no pase nada más
    bool m_corkWaiting = false;
    /** Las pantallas, acomodadas y pintadas una vez antes de pedirlas; de una en una, sin nadie esperando. */
    void prepareScreens();
    int m_screensReady = 0;
    QPointer<QObject> m_keepingHere; //!< lo que se está volviendo a bajar de iCloud
    QElapsedTimer m_sinceMenu; //!< desde que se abrió o cerró la última tarjeta o pantalla
    QMap<QString, WorkTime::Time> m_sessionPlaces;
    /** Dónde se está trabajando: el archivo a la vista, o corcho, proyecto, estadísticas. */
    QString workPlace() const;
    class ProjectPage* m_projectPage = nullptr;
    class FichaPage* m_fichaPage = nullptr;
    class StatisticsPage* m_statisticsPage = nullptr;
    class CorkPage* m_corkPage = nullptr;
    QTimer* m_saveTimer = nullptr;
    QTimer* m_countTimer = nullptr;
    FileWatch* m_watcher = nullptr;

    // ⌘Z de lo que se le hace al proyecto fuera del texto: quitar, crear, renombrar, ordenar, colores.
    struct FileHistory {
        ActionHistory steps;
        bool last = false; //!< fue lo último que se hizo: ⌘Z es para esto y no para el texto
    };
    FileHistory m_documentSteps, m_memorySteps;
    FileHistory& stepsFor(const QString& _file);
    FileHistory* activeSteps();
    void remember(FileHistory& _history, const QString& _label, std::function<bool(QString*)> _undo,
                  std::function<bool(QString*)> _redo);
    bool travelFiles(FileHistory& _history, bool _back);
    void travel(bool _back);
    bool takeOut(const QString& _file, ProjectUndo::Taken* _taken, QString* _error, const QString& _then = {});
    bool putBack(const ProjectUndo::Taken& _taken, QString* _error);
    /** Anota que _file se creó (un documento, una versión, una ficha). */
    void rememberCreated(const QString& _file, const QString& _label, const QString& _before);
    bool applyRename(const QString& _file, const QString& _title, QString* _now, QString* _error);
    void applyTypography(const QString& _file, const ProjectFolder::Typography& _typography);
    void rememberMemory(const ProjectUndo::Memory& _before, const QString& _label);
};
