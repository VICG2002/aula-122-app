#pragma once

#include "storage/action_history.h"
#include <functional>
#include <QImage>
#include <QPointF>
#include <QVariant>
#include <QColor>
#include <QList>
#include <QPointF>
#include <QPointer>
#include <QBasicTimer>
#include <QElapsedTimer>
#include <QWidget>

class QGraphicsScene;
class QLabel;
class QToolButton;
class FlatButton;
class LogoButton;
class MatPaper;
class MatView;
class ProjectFolderItem;
class QuoteNote;

/**
 * La ventana de inicio: el tapete de corte, sin fin, con la frase en una ficha y los proyectos como
 * carpetas de papel (el autor, 21-dic). Es la misma mesa del corcho (`BoardView`, `BoardTexture`), con
 * la escena en centímetros del tapete: dos dedos pasean, el pellizco (o ⌘ + rueda) acerca y aleja,
 * los papeles se arrastran y se quedan donde se sueltan (se recuerda dónde); un clic elige, doble
 * clic abre el proyecto. Lo que nunca se ha movido se acomoda solo, en tantas hileras como pida el
 * ancho. Abajo a la derecha, el logo de Aula 122, que abre Ajustes.
 *
 * Nada pesado corre en el hilo de la interfaz: el tapete se lee ya hecho de la caché de la Mac, y
 * cada proyecto se lee y se dibuja en otro hilo (`MatPaper`).
 */
class ProjectsView : public QWidget
{
    Q_OBJECT

public:
    explicit ProjectsView(QWidget* _parent = nullptr);

    /** Vuelve a leer la lista de proyectos; las carpetas que ya estaban se quedan. */
    void reload();
    /** Vuelve a pintar el tapete con el color de Ajustes. */
    void refreshMat();
    /** Donde se pinta el tapete. */
    QWidget* surface() const;
    QuoteNote* quoteNote() const { return m_quote; }
    QList<ProjectFolderItem*> folders() const { return m_folders; }
    /** Dónde está un papel (sin su sombra) en la pantalla. */
    QRect screenRect(const MatPaper* _paper) const;

    /** La carpeta de un proyecto y dónde se ve (con su sombra); vacía si no está o aún no se dibuja. */
    struct FolderLook
    {
        QPixmap look;
        QRectF at;
        QRectF body; //!< el puro cartón, sin la sombra ni lo que asoma
        qreal cm = 0; //!< lo que mide de ancho el cartón
        std::function<QImage(qreal)> draw; //!< la misma carpeta a tantos píxeles por cm; para otro hilo
    };
    FolderLook folderLook(const QString& _path) const;
    /** La carpeta que va volando no se ve en su lugar. */
    void setFolderHidden(const QString& _path, bool _hidden);

    /** Desplaza la vista (en píxeles de pantalla, como los dos dedos del trackpad). */
    void panBy(const QPointF& _delta);
    /** Acerca o aleja alrededor de un punto de la vista (`_factor` > 1 acerca). */
    void zoomBy(qreal _factor, const QPointF& _anchor);
    qreal zoom() const;
    /** El punto del tapete (en cm) en la esquina de arriba a la izquierda. */
    QPointF offset() const;
    /** Si algo de lo que se ve todavía no está a su medida, y qué (para las pruebas). */
    bool settling() const;
    QString settlingWhy() const;

    /** Píxeles por centímetro de la vista ahora (el tapete a escala por el zoom). */
    qreal viewCm() const;

    /** ⌘Z (o ⇧⌘Z) de la pantalla de proyectos. */
    void travel(bool _back);

signals:
    void createProjectPressed();
    void importPressed();
    /** Se cambió el color del tapete desde el widget (Ajustes lo muestra). */
    void matColorChanged();
    void projectOpenRequested(const QString& _path);
    void settingsPressed();

protected:
    void resizeEvent(QResizeEvent* _event) override;
    void showEvent(QShowEvent* _event) override;
    void timerEvent(QTimerEvent* _event) override;
    void hideEvent(QHideEvent* _event) override;

private:
    friend class MatView;

    void applyTheme();
    void placeToolbar();
    void placeLogo();
    /** Acomoda lo que nunca se movió, en hileras, sin encimarse con lo que sí. */
    void arrange();
    /** El zoom con que cabe _bounds (en cm) en la ventana, y el de todo lo que hay. Nunca más del 100 %. */
    qreal zoomFor(const QRectF& _bounds) const;
    qreal fitZoom() const;
    /** Pone la vista en todo lo que hay: así abre la pantalla, porque las carpetas miden lo real. */
    void showAll();
    /** Hasta dónde se puede pasear. */
    void updateSceneRect();
    /** Pide la imagen de cada papel a la medida de ahora, primero lo que se ve. */
    void preparePapers();
    /** Lee las imágenes del tapete en otro hilo. */
    void loadMat();
    void watch(MatPaper* _paper);
    bool inView(const MatPaper* _paper) const;
    QList<MatPaper*> papers() const;
    /** Elige solo este (o nada). */
    void select(MatPaper* _paper);
    void selectAll(const QList<MatPaper*>& _papers);
    QList<MatPaper*> chosen() const;
    QList<ProjectFolderItem*> chosenFolders() const;
    void showSelectionTools();
    /** Pregunta y manda la carpeta del proyecto a la Papelera de macOS. */
    void moveToTrash(const QString& _path);
    /** La esquina de la cuadrícula del tapete, en cm. */
    QPointF gridOriginCm() const;
    static QColor matSwatch(const QString& _id);
    /** El círculo del desplegable del tapete, del color de ahora. */
    void updateMatButton();

    QGraphicsScene* m_scene = nullptr;
    MatView* m_view = nullptr;
    QWidget* m_emptyPage = nullptr;
    QLabel* m_emptyLabel = nullptr;
    FlatButton* m_emptyCreate = nullptr;
    QWidget* m_toolbar = nullptr;
    QWidget* m_createGroup = nullptr;
    QWidget* m_selectionGroup = nullptr;
    QToolButton* m_colorButton = nullptr;
    QToolButton* m_matButton = nullptr; //!< el color del tapete, con nada elegido
    QList<QToolButton*> m_toolbarButtons;
    QuoteNote* m_quote = nullptr;
    LogoButton* m_logo = nullptr;
    QElapsedTimer m_away; //!< desde cuándo está escondida
    mutable QString m_opened; //!< la última carpeta que voló: la del proyecto abierto
    QBasicTimer m_patience; //!< lo que se espera a que se lean todas las carpetas
    bool m_impatient = false;
    QList<ProjectFolderItem*> m_folders;
    QList<QPointer<MatPaper>> m_selected; //!< cada uno se vacía solo si la carpeta se borra (al recargar)
    int m_fitted = -1; //!< la `generation()` de la vista cuando se puso en todo
    bool putPaper(const QString& _key, const QPointF& _at, bool _placed);
    bool paintFolder(const QString& _path, const QVariant& _color);
    ActionHistory m_history; //!< ⌘Z del tapete: mover, colores, quitar y tirar
    struct Grabbed {
        QPointer<MatPaper> paper;
        QPointF from;
        bool placed = false;
    };
    QList<Grabbed> m_grabbed; //!< lo que se lleva el ratón: el papel tomado y los demás elegidos
    qreal m_top = 0; //!< la altura del último papel tocado
};
