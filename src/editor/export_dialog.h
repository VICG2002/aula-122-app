#pragma once

#include "editor/exporter.h"
#include "storage/project_folder.h"

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QRadioButton;
class QVBoxLayout;

/**
 * Qué exportar: el formato, qué documentos (cada uno con la versión que se elija), la página
 * de título, las fichas de personajes y locaciones, y si todo va en un solo archivo o en uno
 * por documento. Lo abierto viene marcado; lo demás se elige a mano.
 */
class ExportDialog : public QDialog
{
    Q_OBJECT

public:
    struct Selection {
        Exporter::Format format = Exporter::Format::Pdf;
        bool titlePage = false;
        QVector<ProjectFolder::Document> documents; //!< en el orden del proyecto
        bool characters = false;
        bool locations = false;
        bool oneFile = true;
    };

    ExportDialog(const ProjectFolder& _project, const QString& _currentFile,
                 Exporter::Format _format, QWidget* _parent = nullptr);

    Selection selection() const;

    /** El alto que pide con todo a la vista. */
    int idealHeight() const { return m_idealHeight; }

private:
    void style();
    int m_idealHeight = 0;

    struct Row {
        QCheckBox* check = nullptr;
        QComboBox* version = nullptr; //!< nulo si el documento tiene una sola versión
        ProjectFolder::DocumentGroup group;
    };

    void updateState();

    QComboBox* m_format = nullptr;
    QCheckBox* m_titlePage = nullptr;
    QVector<Row> m_rows;
    QCheckBox* m_characters = nullptr;
    QCheckBox* m_locations = nullptr;
    QRadioButton* m_oneFile = nullptr;
    QRadioButton* m_manyFiles = nullptr;
    QPushButton* m_accept = nullptr;
};
