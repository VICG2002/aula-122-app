#pragma once

#include "app/updates.h"
#include "storage/cloud.h"
#include <QMainWindow>
#include <QElapsedTimer>
#include <QPointer>

class QAction;
class QMenu;
class QSplitter;
class QStackedWidget;
class PageEditor;
class QTimer;
class PageSheet;
class ProjectFlight;
class ProjectsView;
class SettingsDialog;

/** La ventana única: la pantalla de proyectos o el editor. */
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* _parent = nullptr);

    void showProjects();
    /** Los ajustes a pantalla completa, sobre el proyecto o sobre el tapete; si ya están, los cierra. */
    void showSettings();
    void closeSettings();
    void closeCreate();
    /** El aviso de versión nueva, en la hoja de vidrio de lo que se esté viendo. */
    void showUpdate(const Updates::Release& _release);
    void closeUpdate();
    /** Revisa si hay una; a mano, contesta siempre. */
    void checkUpdates(bool _asked);
    /** Los cierres inesperados: preguntar la primera vez, mandar si dijo que sí o solo avisar. */
    void watchFaults();
    void askAboutFaults(const QString& _what);
    /** Revisa al abrir y cada día. Lo llama `main`: las pruebas no salen a internet. */
    void watchUpdates();
    /** Guarda, cierra y vuelve a abrir la app en el mismo proyecto. */
    void relaunch();
    /** ⌘Z (o ⇧⌘Z) en lo que se vea: la hoja, el corcho, una pantalla, Ajustes o los proyectos. */
    void travel(bool _back);

    ~MainWindow() override;
    /** Para las pruebas: cuánto se espera a iCloud sin que llegue nada. */
    static void setPatience(int _ms) { s_patienceMs = _ms; }

    /** Abre un proyecto por su carpeta. Ya, en este hilo: solo si sus archivos están en la Mac (uno recién creado). Lo demás, con openFolder. */
    bool openProject(const QString& _path, bool _backedUp = false);
    /** Lo mismo, bajando antes lo que solo esté en iCloud (Cloud). Desde el tapete, primero la carpeta se levanta y, ya quieta, se carga. */
    void openFolder(const QString& _path);

protected:
    void closeEvent(QCloseEvent* _event) override;
    bool eventFilter(QObject* _watched, QEvent* _event) override;
    void showEvent(QShowEvent* _event) override;
    void changeEvent(QEvent* _event) override;

private:
    /** Guarda todo; si algo no se pudo, dice dónde quedó y pregunta si se sigue. */
    bool readyToLeave();
    /** La foto de una pantalla con la carpeta de _path quitada. */
    QPixmap projectsLook(const QString& _path);
    void buildMenus();
    void createProject();
    void chooseProjectToOpen();
    void updateTitle();
    void updateActions();
    void importFile();
    void fillRecentMenu();
    void revealInFinder();

    QStackedWidget* m_stack = nullptr;
    ProjectsView* m_projects = nullptr;
    PageEditor* m_editor = nullptr;
    /** Deja de abrir el proyecto que venía en camino: la carpeta regresa a su lugar. */
    void stopOpening();
    /** Lo mismo, y dice por qué. */
    void failOpening(const QString& _why);
    QTimer* m_patience = nullptr; //!< cuánto se espera a iCloud sin que llegue nada
    static inline int s_patienceMs = 20000;
    QPointer<Cloud::Fetch> m_fetch;
    QString m_opening; //!< el proyecto que se está preparando mientras su carpeta sube
    QPointer<ProjectFlight> m_flight; //!< el paso de los proyectos a un proyecto y de vuelta
    PageSheet* m_sheet = nullptr; //!< la de la pantalla de proyectos
    QPointer<SettingsDialog> m_settings;
    /** Ajustes ya armado, para que abra sin esperar; `m_spareKey` dice con qué ajustes se armó. */
    QPointer<SettingsDialog> m_spareSettings;
    QString m_spareKey;
    int m_spareStep = 0; //!< armado, en su lugar, vestido, dibujado
    QTimer* m_spareTimer = nullptr;
    QElapsedTimer m_sinceInput;
    SettingsDialog* makeSettings();
    void prepareSettings();
    void dropSpareSettings();
    QString settingsKey() const;
    bool settingsInEditor() const;
    QPointer<class CreateProjectDialog> m_create;
    QPointer<QWidget> m_update; //!< el aviso de versión o la pregunta de los fallos
    void showNotice(QWidget* _notice, const QString& _title);
    Updates::Host updatesHost();

    QMenu* m_recentMenu = nullptr;
    QList<QAction*> m_projectActions;    //!< solo con un proyecto abierto
    QList<QAction*> m_screenplayActions; //!< solo en un documento de guion
    QList<QAction*> m_titlePageActions;  //!< solo en la portada
    QAction* m_toggleDocuments = nullptr;
    QList<QAction*> m_sceneNumberActions; //!< para marcar el elegido también desde Ajustes
};
