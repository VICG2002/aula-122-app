#pragma once

#include <QStringList>

/**
 * La lista de proyectos que muestra la ventana de inicio, del más reciente al más viejo.
 * Vive en QSettings. Solo guarda rutas: el título y las fechas se leen de cada carpeta,
 * así que nunca se desfasan de lo que hay en disco.
 */
class RecentProjects
{
public:
    static QStringList paths();
    /** Pone la ruta al principio de la lista (la agrega si no estaba). */
    static void touch(const QString& _path);
    /** Quita la ruta de la lista. No toca la carpeta. */
    static void remove(const QString& _path);

    /**
     * Los recientes y, después, los proyectos que haya en la carpeta de proyectos aunque nunca se
     * hayan abierto aquí (del más nuevo al más viejo). Así el historial no depende solo de los
     * ajustes: si la lista se pierde, los proyectos siguen a la vista.
     */
    static QStringList withProjectsIn(const QString& _folder);

    /**
     * La carpeta donde se crean los proyectos nuevos (Ajustes, «Proyectos»). Por defecto, dentro de
     * la memoria creativa en Obsidian de iCloud Drive (iCloud~md~obsidian/Documents/memoria creativa/
     * Aula 122): así todo el trabajo vive en una sola carpeta y los .md se abren en el teléfono con
     * Obsidian. Sin iCloud Drive, Documentos/Aula 122.
     */
    static QString folder();
    static QString defaultFolder();
    static void setFolder(const QString& _folder);
    /** Los recientes y los de la carpeta de proyectos: todos los que Aula conoce. */
    static QStringList all();
};
