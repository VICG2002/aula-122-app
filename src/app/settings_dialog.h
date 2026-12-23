#pragma once

#include <QDialog>
#include <QHash>

#include <functional>

class QComboBox;
class QGridLayout;
class QLabel;
class QListWidget;
class QMenuBar;
class QLineEdit;
class QStackedWidget;
class QVBoxLayout;

/**
 * Los ajustes de Aula 122 (menú Aula 122 › Ajustes…, ⌘, la tuerca o el logo de la pantalla de
 * proyectos). Se ven a pantalla completa, sobre vidrio, como las demás pantallas. Secciones a la izquierda, como en STARC: General, Editor, Ortografía, Corrección,
 * Guardado y copias, Memoria, Exportar, Atajos y Carpetas.
 * Cada cambio se aplica al momento; no hay "Aceptar".
 */
class SettingsDialog : public QDialog
{
    Q_OBJECT

public:
    /** _sceneNumbers: "izquierda", "ambos" o "ninguno", el valor actual del editor. */
    explicit SettingsDialog(const QString& _sceneNumbers, const QString& _projectPath,
                            QWidget* _parent = nullptr, bool _dressLater = false);
    /**
     * Colores y letra, si faltan (`_dressLater`). Es lo que más cuesta, y mudarse de lugar lo repite: quien lo arma por
     * adelantado lo pone primero donde va a vivir.
     */
    void dressUp();

    /** Lo que pasó con «Hacer una copia ahora» (ruta de la copia, o el error). */
    void showBackupResult(const QString& _path, const QString& _error);
    /** La sección «Atajos»: todos los atajos de los menús de _menuBar, más las teclas del guion. */
    void addShortcuts(const QMenuBar* _menuBar);
    /** La sección «Carpetas»: los niveles de las carpetas de proyectos, con candado los que faltan. */
    void addFolderLevels();

signals:
    void sceneNumbersChanged(const QString& _where);
    void projectsFolderChanged(const QString& _folder);
    /** Cambió el color del tapete de la pantalla de proyectos. */
    void matColorChanged();
    /** Cambió el autor de las páginas de título (el anterior va en _previous). */
    void authorChanged(const QString& _author, const QString& _previous);
    /** Cambió algo de la memoria (fichas automáticas, conteo): el panel se vuelve a dibujar. */
    void memorySettingsChanged();
    /** Cambió la revisión, la corrección o una ayuda del editor: el editor las vuelve a leer. */
    void editorSettingsChanged();
    /** «Hacer una copia ahora». */
    void backupRequested();
    /** Volver a abrir la app ya, para que rija el tamaño de la interfaz. */
    void relaunchRequested();

protected:
    void resizeEvent(QResizeEvent* _event) override;

private:
    /** Una sección nueva: su renglón en la lista y su página. */
    QVBoxLayout* addSection(const char* _glyph, const QString& _title);
    /** Un ajuste: título, explicación en gris y el control a la derecha (o debajo). */
    void addRow(QVBoxLayout* _section, const QString& _title, const QString& _hint,
                QWidget* _control, bool _below = false);
    void chooseProjectsFolder();
    void chooseExportFolder();
    void applyTheme();
    /** Los iconos de la lista y la letra de lo que ya está. */
    void dress();
    /**
     * El contenido de la última sección agregada, para cuando se abra o se busque algo. Armar «Atajos» y
     * «Carpetas» de entrada retrasaba 80 ms la aparición de Ajustes, y casi nunca se ven.
     */
    void fillLater(std::function<void()> _fill);
    void fill(int _section);
    /** Acomoda la lista y los renglones al ancho que haya: si no cabe, el control pasa debajo de su texto. */
    void fit();
    void fillShortcuts(QVBoxLayout* _section, const QMenuBar* _menuBar);
    /** Deja a la vista solo los ajustes que dicen _text. */
    void search(const QString& _text);
    void fillCustomColors();
    void chooseBackupsFolder();
    void updateBackupsInfo();
    void editPersonalDictionary();
    /** Un renglón con una ruta, «Cambiar…» (si _change) y «Mostrar». */
    QWidget* pathRow(QLabel* _label, const QString& _path, std::function<void()> _change);

    QLineEdit* m_search = nullptr;
    QListWidget* m_sections = nullptr;
    QStackedWidget* m_pages = nullptr;
    QWidget* m_side = nullptr;
    QHash<int, std::function<void()>> m_pending; //!< lo que falta por armar, por sección
    QComboBox* m_theme = nullptr;
    QComboBox* m_sceneNumbers = nullptr;
    QLabel* m_folder = nullptr;
    QLabel* m_exportFolder = nullptr;
    QWidget* m_customColors = nullptr;
    QGridLayout* m_customGrid = nullptr;
    QLabel* m_backupsFolder = nullptr;
    QLabel* m_backupsInfo = nullptr;
    QLabel* m_personalInfo = nullptr;
    QString m_projectPath;
    bool m_dressed = false;
};
