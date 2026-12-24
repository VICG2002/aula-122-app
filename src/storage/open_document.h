#pragma once

#include "project_folder.h"

#include <QString>

/**
 * Un documento abierto en una hoja y su archivo en disco. Aquí vive la regla que cuida el
 * texto: nunca se escribe encima de algo que no se ha visto, y lo que no se puede guardar en su
 * lugar se guarda en otro. La usan la hoja principal y la de comparar.
 *
 *  - Antes de escribir se vuelve a leer el archivo, y se escribe intercambiándolo (`safe_write`): si
 *    cambió fuera, aunque sea en ese instante, no se pisa; lo de aquí va a
 *    «<documento> (conflicto <fecha>).md», una sola copia que se sigue poniendo al día.
 *  - Sin cambios no se escribe, aunque el archivo esté escrito con otro estilo.
 *  - Si no se puede escribir, el texto queda en la carpeta de rescate.
 */
class OpenDocument
{
public:
    enum class Saved { Nothing, Written, Aside, Failed };
    enum class Disk { Same, Changed, Missing, Emptied, Unreadable };

    /** Dónde poner el texto que no se pudo guardar en el proyecto. */
    static void setRescueFolder(const QString& _folder);

    /** Lee el archivo y lo toma como abierto. Si no se puede leer, no cambia nada. */
    bool open(const ProjectFolder& _project, const QString& _file, QString* _text,
              QString* _error = nullptr);
    void close();
    QString file() const;
    /** El archivo se llama distinto (se renombró la ficha). */
    void setFile(const QString& _file);

    /** Cómo escribe Aula lo que se acaba de abrir: mientras no cambie, no hay qué guardar. */
    void setClean(const QString& _canonical);

    Saved save(const QString& _text, QString* _error = nullptr);

    /** Qué pasó con el archivo en disco; con Changed, _text es lo que dice ahora. */
    Disk check(QString* _text = nullptr) const;
    /** Se tomó lo que hay en disco (_text), que Aula escribiría como _canonical. */
    void accept(const QString& _text, const QString& _canonical);

    bool inConflict() const;
    void startConflict();
    /** Se queda lo de aquí; lo que había en disco queda en una copia aparte. */
    bool keepMine(const QString& _text, QString* _error = nullptr);
    /** Se queda lo del disco; lo de aquí queda en una copia aparte. */
    bool takeTheirs(const QString& _mine, QString* _theirs, QString* _error = nullptr);

    /** La copia del conflicto, o la de rescate tras una falla (vacío si no hay). */
    QString asidePath() const;
    QString rescuePath() const;

private:
    bool writeAside(const QString& _text, QString* _error);
    void rescue(const QString& _text);
    void clearRescue();

    ProjectFolder m_project;
    QString m_file;
    QString m_onDisk; //!< lo último que se leyó o se escribió
    QString m_clean;  //!< lo mismo, como lo escribe Aula
    bool m_conflict = false;
    QString m_aside;
    QString m_asideText;
    QString m_rescue;
};
