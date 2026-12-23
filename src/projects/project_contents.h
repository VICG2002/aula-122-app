#pragma once

#include "project_points.h"

#include <QColor>
#include <QDateTime>
#include <QString>
#include <QVector>

/**
 * Lo que la carpeta de la pantalla de proyectos dice de un proyecto, y qué tan llena y gastada va
 * (el autor, 21-dic: «que la carpeta se vaya llenando y deteriorando conforme más documentos y cosas
 * hay en el proyecto y en el corcho»). Se lee en otro hilo: solo mira el disco, no escribe nada.
 */
struct ProjectContents {
    QString path;
    bool exists = false;
    QString title;
    QString kind;
    QString summary; //!< la logline; si no hay, la tagline, la sinopsis o el arranque del texto
    QString author;
    QString number; //!< «A122-07122026»: el día en que nació la carpeta
    QDateTime modified;
    QString cover; //!< el póster (vacío si no hay)
    QDateTime coverModified;

    QVector<QColor> postIts; //!< el color de hasta tres post-its del corcho
    int corkCards = 0;
    int corkPhotos = 0;

    ProjectPoints points; //!< lo que vale su trabajo
    int record = 0; //!< el nivel más alto que alcanzó: la carpeta nunca retrocede

    /**
     * El nivel, de 0 (vacía) a 10 (el autor, 23-dic). El 6 parte de una película con treinta argumentos, que ese día sumaba 11 599
     * puntos; el 10, de la wiki de Warhammer 40k de Fandom (7336 artículos), unas 17 películas como esa. En medio y hacia
     * abajo, cada uno pide el doble que el de antes. Cambiar los puntos obliga a volver a medir estos números.
     */
    static constexpr int kLevels = 10;
    static constexpr int kNeeded[kLevels + 1] = { 0, 360, 720, 1440, 2875, 5750, 11500, 23500, 48000, 98000, 200000 };
    /** Cuántos puntos pide un nivel. */
    static int needed(int _level);
    static int levelFor(int _points);
    int level() const;
    /** Qué parte del camino al siguiente nivel lleva, de 0 a 1 (1 en el último). */
    double progress() const;

    /** Anota en el proyecto (`.aula/nivel.json`) el nivel, solo si es más alto que el que tenía. Escribe: no en el hilo de la interfaz. */
    void keepRecord() const;
    static constexpr auto kRecordFile = ".aula/nivel.json";

    bool operator==(const ProjectContents&) const = default;

    /** _author: el de Ajustes, para los proyectos sin autor propio. _all: los demás proyectos (ver `ProjectPoints::read`). */
    static ProjectContents read(const QString& _path, const QString& _author, const QStringList& _all = {});
};
