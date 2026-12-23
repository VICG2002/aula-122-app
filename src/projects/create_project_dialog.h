#pragma once

#include "document/manuscript.h"

#include <QWidget>

class QButtonGroup;
class QLabel;
class QLineEdit;
class QPushButton;

/** «Nuevo proyecto»: lo que va dentro de la hoja de vidrio de la pantalla de proyectos (`PageSheet`). */
class CreateProjectDialog : public QWidget
{
    Q_OBJECT

public:
    explicit CreateProjectDialog(QWidget* _parent);

    /** Deja el cursor en el nombre. */
    void begin();

signals:
    void projectCreated(const QString& _path);
    void cancelled();

private:
    void style();
    void chooseLocation();
    void create();

    QLineEdit* m_name = nullptr;
    QLineEdit* m_location = nullptr;
    QButtonGroup* m_kinds = nullptr;
    QLabel* m_error = nullptr;
};
