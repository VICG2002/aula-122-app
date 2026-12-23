#pragma once

#include "document/manuscript.h"
#include "storage/open_document.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QWidget>

class FileWatch;
class QTimer;
class PageView;
class PaneBar;
struct WritingAids;

/**
 * La segunda hoja al comparar lado a lado: otro documento o versión del proyecto, abierto
 * junto al principal y editable igual que él. Guarda solo en su propio .md, con la misma
 * pausa que el editor, y si otro programa cambia su archivo lo recarga (o, si aquí hay
 * cambios sin guardar, los pone aparte en vez de pisar nada).
 */
class ComparePane : public QWidget
{
    Q_OBJECT

public:
    explicit ComparePane(QWidget* _parent = nullptr);

    /** Abre _file (guarda antes lo pendiente del anterior). */
    bool open(const ProjectFolder& _project, const QString& _file, const QString& _fontFamily,
              QString* _error = nullptr);
    /** Guarda lo pendiente y suelta el documento; si no se pudo guardar, no lo suelta. */
    bool close();
    /** Lo suelta sin guardar (al cerrar el proyecto, ya guardado). */
    void release();
    /** La copia del texto que no se pudo guardar (vacío si no hay). */
    QString rescuePath() const;
    bool saveNow();

    QString file() const;
    Manuscript::Kind kind() const;
    PageView* view() const;
    PaneBar* bar() const;

signals:
    /** Se guardó el documento (para que el editor vuelva a contar la memoria). */
    void saved(const QString& _file);
    void closeRequested();

private:
    void onTextChanged();
    void onFileChanged();
    void setStatus(const QString& _text, bool _isError);
    void watchFile();

    ProjectFolder m_project;
    QPointer<class Marks> m_marks; //!< lo subrayado del proyecto
    OpenDocument m_document;
    Manuscript::Kind m_kind = Manuscript::Kind::Novel;
    bool m_loading = false;
    int m_checks = 0; //!< veces seguidas que el archivo salió vacío o ilegible
    QElapsedTimer m_unsavedSince;

    PageView* m_view = nullptr;
    PaneBar* m_bar = nullptr;
    QTimer* m_saveTimer = nullptr;
    FileWatch* m_watcher = nullptr;
};
