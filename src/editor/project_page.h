#pragma once

#include "storage/action_history.h"
#include "storage/project_folder.h"

#include <QElapsedTimer>
#include <QHash>
#include <QWidget>

#include <memory>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTimer;
class QBoxLayout;
class FlowLayout;
class GlassField;

/**
 * La pestaña del proyecto, que junta las dos de STARC (la información del proyecto y la de
 * sus documentos): título, frase gancho, logline, póster y qué se despliega en el menú lateral.
 * Guarda sola: título y frase gancho al terminar de editarlos, la logline un momento después
 * de dejar de escribir, el póster y las casillas en cuanto se cambian.
 */
class ProjectPage : public QWidget
{
    Q_OBJECT

public:
    explicit ProjectPage(QWidget* _parent = nullptr);

    /** Carga el proyecto (y vuelve a leer sus documentos para las casillas). */
    void setProject(const ProjectFolder& _project);
    /** Escribe lo pendiente (antes de cambiar de página o cerrar). */
    void saveNow();

    /** Su propio ⌘Z: textos, póster y casillas, en el orden en que se cambiaron. */
    void undo();
    void redo();
    bool canUndo() const { return m_history.can(true); }
    bool canRedo() const { return m_history.can(false); }

signals:
    void titleChanged(const QString& _title);
    /** Cambió el autor del proyecto (vacío: el de Ajustes). */
    void authorChanged(const QString& _author, const QString& _previous);
    /** Se marcó o desmarcó algo que se despliega en el menú lateral. */
    void visibleItemsChanged();
    void errorOccurred(const QString& _message, const QString& _detail);

protected:
    void resizeEvent(QResizeEvent* _event) override;
    bool eventFilter(QObject* _watched, QEvent* _event) override;

private:
    void applyTheme();
    void showPoster();
    void choosePoster();
    void fillChecks();
    void updateLoglineHint();

    enum class Text { Title, Tagline, Logline, Author };
    QWidget* field(Text _which) const;
    QString text(Text _which) const;
    /** Lo tecleado en un campo, en el historial: letra tras letra es el mismo paso. */
    void textEdited(Text _which);
    void setText(Text _which, const QString& _text);
    void commitTitle();
    void commitAuthor();
    /** Pone o quita el póster y lo anota. */
    void changePoster(const QString& _path);
    void travel(bool _back);

    ProjectFolder m_project;
    ActionHistory m_history;
    QHash<int, QString> m_was; //!< lo que decía cada campo antes de la última letra
    struct {
        int which = -1;
        int letters = 0;
        bool typing = false;
        std::shared_ptr<QString> after;
        QElapsedTimer last;
    } m_group;
    QLineEdit* m_title = nullptr;
    QLineEdit* m_tagline = nullptr;
    QLineEdit* m_author = nullptr;
    QPlainTextEdit* m_logline = nullptr;
    QLabel* m_loglineHint = nullptr;
    QLabel* m_poster = nullptr;
    QPushButton* m_choosePoster = nullptr;
    QPushButton* m_removePoster = nullptr;
    QLabel* m_checksLabel = nullptr;
    FlowLayout* m_checks = nullptr;
    QBoxLayout* m_columns = nullptr;
    /** El título y la frase, a la letra más grande que quepa. */
    void fitTitles();
    QSize m_posterSize;
    QString m_posterFailed; //!< no se pudo leer: no se vuelve a intentar sin fin
    GlassField* m_loglineField = nullptr;
    GlassField* m_authorField = nullptr;
    QList<QCheckBox*> m_checkBoxes;
    QTimer* m_loglineTimer = nullptr;
    bool m_loading = false;
    /** Lo que se mostró al abrir: solo se escribe lo que cambió aquí. */
    QString m_shownTagline;
    QString m_shownLogline;
};
