#pragma once

#include <QWidget>

#include <QTreeWidget>

#include <functional>

class QBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;
class QTreeWidgetItem;

/** El árbol de la memoria: lo elegido es una sola píldora de orilla a orilla, no un pedazo por columna. */
class GlassTree : public QTreeWidget
{
public:
    using QTreeWidget::QTreeWidget;

protected:
    void drawRow(QPainter* _painter, const QStyleOptionViewItem& _option, const QModelIndex& _index) const override;
};

/**
 * La memoria a pantalla completa: a un lado la lista de personajes o de locaciones, con su
 * buscador; al otro, la ficha. La lista es el árbol del editor (que la llena y la cuenta) visto
 * desde una sola de sus carpetas.
 */
class MemoryPage : public QWidget
{
    Q_OBJECT

public:
    /** _tree es del editor; _ficha, la página de la ficha. Pasan a vivir aquí. */
    MemoryPage(QTreeWidget* _tree, QWidget* _ficha, QWidget* _parent = nullptr);

    /** Las carpetas que hay (personajes, locaciones), con su renglón del árbol. Al recargar el árbol. */
    void setFolders(const QList<QPair<QString, QTreeWidgetItem*>>& _folders);
    void setFolder(const QString& _folder);
    QString folder() const { return m_folder; }
    /** ¿Hay una ficha que mostrar? Si no, se invita a crear la primera. */
    void setHasFicha(bool _has);

signals:
    /** Se pidió ver la otra carpeta. */
    void folderChosen(const QString& _folder);
    void newEntryRequested(const QString& _folder);
    void menuRequested(const QPoint& _at);

protected:
    void resizeEvent(QResizeEvent* _event) override;

private:
    void applyTheme();
    void filter();

    QTreeWidget* m_tree;
    QWidget* m_ficha;
    QBoxLayout* m_layout = nullptr;
    QWidget* m_side = nullptr;
    QBoxLayout* m_top = nullptr; //!< las pestañas y la búsqueda: una sobre otra, o en un renglón
    QLineEdit* m_search = nullptr;
    QToolButton* m_add = nullptr;
    QToolButton* m_more = nullptr;
    QLabel* m_empty = nullptr;
    QList<QPushButton*> m_chips;
    QList<QPair<QString, QTreeWidgetItem*>> m_folders;
    QString m_folder;
};
