#pragma once

#include "theme/menu_rules.h"
#include "theme/motion.h"
#include "document/manuscript.h"
#include "storage/project_folder.h"

#include <QFrame>

class QComboBox;
class QLabel;
class QLineEdit;
class QToolButton;
class PageView;

/**
 * El widget que flota arriba al centro de unas hojas: la lupa (y su campo de búsqueda), el
 * tipo de bloque, la marca de guardado y, al comparar dos documentos, el nombre del documento
 * y la equis para cerrar. Cada hoja tiene el suyo: al comparar lado a lado se ve el de la hoja
 * donde se está escribiendo.
 */
class PaneBar : public QFrame
{
    Q_OBJECT

public:
    explicit PaneBar(PageView* _view);

    /** Los bloques que se pueden elegir en este tipo de documento. */
    void fillBlocks(Manuscript::Kind _kind);
    void showBlock(Manuscript::Block _block);
    /** Disquete verde (guardado) o rojo (sin guardar); _toolTip dice por qué. */
    void setSaved(bool _saved, const QString& _toolTip);
    /**
     * El documento de la hoja. En novela y poema aparece «⋯», que abre debajo una segunda barra
     * con la letra (tipografía y tamaño del documento), negrita, itálica, subrayado y la
     * alineación del párrafo (el autor, 21-dic). Cerrada de inicio; se recuerda si se deja abierta.
     */
    void setDocument(const ProjectFolder& _project, const QString& _file, Manuscript::Kind _kind);
    bool textToolsOpen() const { return m_textOpen; }
    void setTextToolsOpen(bool _open);
    /** La segunda barra (para las pruebas). */
    QFrame* textTools() const { return m_textBar; }
    /** Los botones de la segunda barra muestran lo del párrafo del cursor. */
    void refreshText();

    /** El nombre del documento (solo al comparar; vacío lo oculta) y la equis para cerrar. */
    void setName(const QString& _name, bool _closable);

    bool searching() const;
    void startSearch();
    void closeSearch();
    /** Salta a la siguiente coincidencia (o a la anterior), dando la vuelta al llegar al final. */
    void find(bool _backward, bool _fromSelectionStart = false);

    /** El disquete: verde guardado, rojo sin guardar (también lo usa el corcho). */
    static QPixmap saveMark(bool _saved, const QSize& _size, qreal _ratio);

    /** Arriba al centro de las hojas. */
    void place();
    /**
     * Dónde va una barra de ancho _width arriba de _over: siempre al centro. No se mueve porque se abra
     * un menú (el autor, 21-dic); solo cede ante la orilla y los tres botones de la ventana.
     */
    static int leftFor(const QWidget* _over, int _width);
    /** Lo más ancha que puede ser ahí. */
    static int roomOver(const QWidget* _over);
    /** Hasta dónde llegan hacia abajo esta barra y la de la letra. */
    int bottomEdge() const;
    /** El ancho más chico al que se puede plegar. */
    static constexpr int kLeastWidth = 280;
    /** Lo que ocupan los botones rojo, amarillo y verde, que van sobre lo que haya abierto. */
    static constexpr int kWindowButtons = Menus::kWindowButtons;
    void applyTheme();

signals:
    void blockChosen(Manuscript::Block _block);
    /** Se eligió otra tipografía u otro tamaño para el documento. */
    void typographyChosen(const QString& _file, const ProjectFolder::Typography& _before,
                          const ProjectFolder::Typography& _after);
    void closeRequested();

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override;
    void showEvent(QShowEvent* _event) override;
    void hideEvent(QHideEvent* _event) override;

private:
    PageView* m_view = nullptr;
    QToolButton* m_searchButton = nullptr;
    QLineEdit* m_searchField = nullptr;
    QLabel* m_searchCount = nullptr;
    QLabel* m_name = nullptr;
    QComboBox* m_blockChooser = nullptr;
    Motion::IconSwap* m_saveMark = nullptr;
    int m_lastCount = -1; //!< resultados de la búsqueda anterior (para sacudir al llegar a cero)
    QToolButton* m_close = nullptr;
    bool m_saved = true;

    void buildTextTools();
    void chooseTypography(const QString& _family, qreal _size);
    ProjectFolder m_project;
    QString m_file;
    Manuscript::Kind m_kind = Manuscript::Kind::Screenplay;
    QToolButton* m_markerButton = nullptr; //!< toma y deja el marcatextos
    QToolButton* m_inkButton = nullptr;    //!< de qué color, a su derecha, solo mientras se tiene
    void refreshMarker();
    QToolButton* m_moreButton = nullptr;
    QFrame* m_textBar = nullptr;
    QToolButton* m_familyButton = nullptr;
    QToolButton* m_sizeButton = nullptr;
    QList<QToolButton*> m_emphasisButtons;
    QList<QToolButton*> m_alignButtons;
    bool m_textOpen = false;
};
