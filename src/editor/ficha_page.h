#pragma once

#include "document/ficha.h"
#include "storage/project_folder.h"

#include <QElapsedTimer>
#include <QHash>
#include <QMap>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QScrollArea;
class QVBoxLayout;
class QButtonGroup;
class QGridLayout;
class QPushButton;
class GlassField;

/**
 * La ficha de un personaje o una locación con la plantilla de STARC: la información básica
 * arriba (rol, edad, género, descripciones) y debajo las secciones de STARC, cada una con sus
 * campos. Un campo vacío no ocupa nada en el .md.
 *
 * No escribe en disco: avisa con changed() y el editor guarda como guarda cualquier documento
 * (con su vigilancia de cambios externos y su copia en caso de conflicto).
 */
class FichaPage : public QWidget
{
    Q_OBJECT

public:
    static constexpr int kCredentialWidth = 392;

    explicit FichaPage(QWidget* _parent = nullptr);

    /**
     * Carga la ficha. _subtitle va bajo el nombre ("Aparece en 12 escenas…"). _key dice de quién
     * es el historial de ⌘Z (el archivo); sin ella, el nombre.
     */
    void setFicha(Ficha::Type _type, const QString& _name, const QString& _markdown,
                  const QString& _subtitle = {}, const QString& _key = {});
    /** Hace ya los cuadros (unos 45 ms), vacíos: la primera ficha se abre sin esperarlos. */
    void prepare();
    /** Las escenas del guion vigente donde aparece: número y encabezado. Cada una lleva a ella. */
    void setScenes(const QVector<QPair<int, QString>>& _scenes);
    /** La foto de la ficha (ruta a la imagen, o vacía). */
    void setPhoto(const QString& _path);
    /** De dónde salen los datos de la credencial de un personaje. */
    void setProject(const ProjectFolder& _project, const QString& _file);
    /** Lo que se guardaría: el .md tal cual si nada se tocó. */
    QString markdown() const;
    bool isModified() const;
    void setModified(bool _modified);

    /**
     * ⌘Z de la ficha entera: textos, renglones y listas (rol, género), en el orden en que se
     * cambiaron. Cada ficha tiene su historial, que sobrevive al pasar a otra y volver.
     */
    void undo();
    void redo();
    bool canUndo() const;
    bool canRedo() const;
    /** Se cerró el proyecto: sus historiales ya no sirven. */
    void forgetHistory();

signals:
    void changed();
    /** Se pidió ir a la escena _number del guion vigente. */
    void sceneActivated(int _number);
    /** Se eligió una imagen para la foto (clic, o arrastrada al recuadro). */
    void photoChosen(const QString& _path);
    /** Se pidió quitar la foto. */
    void photoRemoved();
    /** Clic sostenido (o arrastre) sobre la credencial: se levanta para llevarla al corcho. */
    void credentialLifted(const QPixmap& _look, const QRect& _onScreen, const QPoint& _mouse);

protected:
    void resizeEvent(QResizeEvent* _event) override;
    void showEvent(QShowEvent* _event) override;
    /** ⌘Z en un cuadro es el de la ficha, no el propio del cuadro. */
    bool eventFilter(QObject* _watched, QEvent* _event) override;

private:
    friend class PhotoFrame;
    /** Lo que decía un campo antes y después. */
    struct Change {
        QString key;
        QString before;
        QString after;
    };
    using Step = QVector<Change>;
    struct History {
        QVector<Step> undo;
        QVector<Step> redo;
        Ficha::Data data; //!< la ficha como quedó al dejarla
    };
    /** Un campo cambió a mano: lo guarda en la ficha y lo anota en el historial. */
    void fieldEdited(const QString& _key, const QString& _text);
    void store(const QString& _key, const QString& _text);
    /** Deshace (o rehace) un paso: pone los textos y lleva el cursor a lo que cambió. */
    void travel(bool _back);
    void showText(const QString& _key, const QString& _text);
    /** Si la ficha cambió fuera mientras no se veía, ese cambio es un paso más. */
    void reconcile();
    /** El cuadro usa el historial de la ficha, también desde su menú. */
    void shareHistory(QWidget* _field);

    /** Termina ya el acomodo de la ficha, antes de que se pinte. */
    void settle();
    void build();
    void applyTheme();
    void fillScenes();
    /** Pone los datos de otra ficha del mismo tipo en los cuadros que ya están hechos. */
    void refill();
    /** Las secciones propias de esta ficha (las que no son de la plantilla). */
    void buildExtras();
    /** Muestra una sección y esconde las demás. */
    void showSection(int _index);
    /** Los campos cortos, de dos en dos si caben. */
    void arrange(int _width);
    QString valueOf(const QString& _key) const;
    void fillCombo(class QComboBox* _combo, const QString& _key);
    QPlainTextEdit* addTextField(QVBoxLayout* _layout, const QString& _label, const QString& _key);

    Ficha::Type m_type = Ficha::Type::Character;
    QString m_name;
    QString m_original;
    Ficha::Data m_data;
    Ficha::Type m_builtType = Ficha::Type::Character;
    QVBoxLayout* m_extras = nullptr;
    QStringList m_extraLabels;
    bool m_modified = false;
    bool m_loading = false;

    QHash<QString, History> m_histories;
    QString m_historyKey;
    QMap<QString, QString> m_shown; //!< clave → lo que se ve en el cuadro, sin recortar
    /** Lo tecleado de corrido se junta en un paso, como en las hojas. */
    struct {
        QString key;
        int cursor = -1;
        int letters = 0;
        bool typing = false;
        QElapsedTimer last;
    } m_group;

    QScrollArea* m_scroll = nullptr;
    QWidget* m_card = nullptr;
    QVBoxLayout* m_body = nullptr;
    class PhotoFrame* m_photo = nullptr;
    QString m_photoPath;
    ProjectFolder m_project;
    QString m_file;
    void refreshCredential();
    /** Lleva a donde se escribe ese dato: un clic en la credencial. */
    void editField(const QString& _key);
    void arrangeTop(int _width);
    class QHBoxLayout* m_top = nullptr;
    class QTimer* m_credentialTimer = nullptr;
    QLabel* m_heading = nullptr;
    QLabel* m_subtitle = nullptr;
    class QToolButton* m_scenesToggle = nullptr;
    QLabel* m_scenes = nullptr;
    QVector<QPair<int, QString>> m_sceneList;
    QMap<QString, QWidget*> m_fields; //!< clave → editor (QComboBox, QLineEdit, QPlainTextEdit)
    QList<GlassField*> m_boxes;
    struct Section {
        QWidget* page = nullptr;
        QGridLayout* grid = nullptr;
        QPushButton* chip = nullptr;
        QList<QPair<QWidget*, bool>> fields; //!< y si pide el renglón entero
    };
    QList<Section> m_sections;
    QButtonGroup* m_chips = nullptr;
    int m_section = 0;
    int m_columns = 0;
};
