#pragma once

#include "storage/project_folder.h"
#include "theme/glass_panel.h"

#include <QPointer>
#include <QAbstractButton>
#include <QScrollArea>

#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QVBoxLayout;
class QVariantAnimation;

/** La cápsula de iconos de la izquierda. */
class SideRail : public GlassPanel
{
    Q_OBJECT

public:
    enum Item { Projects, Project, Documents, Cork, Memory, Statistics, Export };

    explicit SideRail(QWidget* _parent);
    QToolButton* button(Item _item) const { return m_buttons.value(_item); }
    void setShown(Item _item, bool _shown);
    /** La sección donde se está: su marca se desliza hasta ella. -1 = ninguna. */
    void setCurrent(int _item);
    int current() const { return m_current; }
    QSize wanted() const;
    static constexpr int kWidth = 62; //!< en el tamaño mediano
    static int widthNow();

signals:
    void pressed(int _item);

private:
    class Pill;
    void relayout();
    void style();
    QMap<int, QToolButton*> m_buttons;
    QMap<int, bool> m_shown;
    Pill* m_pill = nullptr;
    int m_current = -1;
};

/** Un renglón de una tarjeta: icono o color, nombre, algo en gris y, al pasar el ratón, sus botones. */
class MenuRow : public QAbstractButton
{
public:
    explicit MenuRow(const QString& _title, QWidget* _parent = nullptr);
    void setSubtitle(const QString& _text);
    void setGlyph(const char* _glyph);
    /** Un punto de color, unido con una línea a los de arriba y abajo (las versiones). */
    void setDot(const QColor& _color, bool _above, bool _below);
    void setTrailing(const QString& _text);
    void setCurrent(bool _current);
    QToolButton* addTool(const char* _glyph, const QString& _toolTip, bool _always = false);
    QSize sizeHint() const override;
    std::function<void(const QPoint&)> onMenu;

protected:
    void paintEvent(QPaintEvent* _event) override;
    void resizeEvent(QResizeEvent* _event) override;
    void enterEvent(QEnterEvent* _event) override;
    void leaveEvent(QEvent* _event) override;
    void contextMenuEvent(QContextMenuEvent* _event) override;

private:
    void showTools(bool _shown);
    QString m_subtitle, m_trailing;
    const char* m_glyph = nullptr;
    QColor m_dot;
    bool m_hasDot = false, m_above = false, m_below = false, m_current = false;
    QList<QPair<QToolButton*, bool>> m_tools;
};

/** Un área que mide lo que mide lo de adentro, hasta donde quepa. */
class FitScroll : public QScrollArea
{
public:
    explicit FitScroll(QWidget* _parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return { 0, 60 }; }
};

/** Documentos: la lista sencilla y, dentro de cada uno, sus versiones. */
class DocumentsCard : public GlassCard
{
    Q_OBJECT

public:
    explicit DocumentsCard(QWidget* _parent);
    /** Vuelve a leer el proyecto; _open es lo abierto y _beside lo de al lado. */
    void refresh(const ProjectFolder& _project, const QString& _open, const QString& _beside, bool _canCompare);
    /** Empieza en la lista de documentos. */
    void reset();
    void showVersions(const QString& _file);
    /** La lista de versiones es un 20 % más angosta que los demás menús (el autor, 22-dic). */
    int preferredWidth(int _full) const;

    std::function<void(const QString&)> openFile;
    std::function<void(const QString&)> compareFile;
    /** El menú de «⋯» de un documento o de una versión. */
    std::function<void(const QString& _file, bool _version, const QPoint& _at)> showMenu;
    std::function<void()> newDocument;
    /** Elegir un PDF y añadirlo al proyecto. */
    std::function<void()> importPdf;
    /** Crea la versión; vacío si salió bien, o el porqué. */
    std::function<QString(const QString& _source, const QString& _name, bool _blank)> createVersion;

signals:
    /** Cambió de alto (otro nivel): hay que volver a acomodarla. */
    void resized(const QPixmap& _before);

private:
    enum class Level { List, Versions, New };
    void go(Level _level);
    void fill();
    void fillList();
    void fillVersions();
    void fillNew();
    ProjectFolder::DocumentGroup group() const;

    ProjectFolder m_project;
    QString m_open, m_beside, m_file;
    bool m_canCompare = false;
    Level m_level = Level::List;
    QVBoxLayout* m_layout = nullptr;
    QWidget* m_inside = nullptr;
};

/** Exportar: a qué formato. */
class ExportCard : public GlassCard
{
    Q_OBJECT

public:
    explicit ExportCard(QWidget* _parent);
signals:
    void chosen(int _format);
};

/** Muestras de color o de material para elegir una. */
class SwatchRow : public QWidget
{
public:
    struct Choice {
        QString key, name;
        QBrush brush;
    };
    SwatchRow(const QList<Choice>& _choices, int _side, QWidget* _parent = nullptr);
    void setCurrent(const QString& _key);
    void setChoices(const QList<Choice>& _choices);
    std::function<void(const QString&)> chosen;
    int count() const { return int(m_choices.size()); }
    QPoint center(int _index) const { return place(_index).center().toPoint(); }
    QString key(int _index) const { return m_choices.at(_index).key; }
    QString current() const { return m_current; }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* _event) override;
    void mousePressEvent(QMouseEvent* _event) override;
    void mouseMoveEvent(QMouseEvent* _event) override;
    void leaveEvent(QEvent* _event) override;
    bool event(QEvent* _event) override;

private:
    QRectF place(int _index) const;
    int at(const QPoint& _pos) const;
    QList<Choice> m_choices;
    QString m_current;
    int m_side;
    int m_hover = -1;
};

/** La mesa y el vidrio: en la tarjeta de la tuerca, lo justo; en Ajustes, todo. */
class DeskControls : public QWidget
{
    Q_OBJECT

public:
    explicit DeskControls(bool _full, QWidget* _parent = nullptr);

signals:
    /** Los colores del vinil aparecen o se van: cambia de alto. */
    void aboutToResize();
    void resized();

private:
    void chooseOtherVinyl();
    void sync();
    SwatchRow* m_kind = nullptr;
    SwatchRow* m_vinyl = nullptr;
    QWidget* m_vinylBox = nullptr;
    QSlider* m_dark = nullptr;
    QSlider* m_frost = nullptr;
    QSlider* m_refraction = nullptr;
    QSlider* m_shine = nullptr;
    QSlider* m_colour = nullptr;
    SwatchRow* m_tone = nullptr;
    QPushButton* m_smoked = nullptr;
    QPushButton* m_clear = nullptr;
    bool m_syncing = false;
};

/** La tarjeta de la tuerca. */
class DeskCard : public GlassCard
{
    Q_OBJECT

public:
    explicit DeskCard(QWidget* _parent);
signals:
    void allSettings();
    /** Cambió de alto: hay que volver a acomodarla (con cómo se veía). */
    void resized(const QPixmap& _before);

private:
    void build();
    QPointer<QWidget> m_inside;
    QPixmap m_look;
};
