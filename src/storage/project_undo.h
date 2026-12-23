#pragma once

#include "storage/project_folder.h"

#include <QByteArray>
#include <QMap>

/**
 * Lo que hace falta para deshacer lo que se le hace a un proyecto fuera del texto. Nada se borra: lo que
 * sale va a _papelera, y lo que regresa se escribe con QSaveFile y nunca encima de otra cosa.
 */
namespace ProjectUndo {

/** Una imagen del proyecto (el póster, la foto de una ficha), entera; vacía si no hay. */
struct Image {
    QString suffix;
    QByteArray bytes;
    bool readable = true; //!< falso si la hay y no se pudo leer (iCloud sin bajar): no es «no hay»
};
Image readImage(const QString& _path);
bool putPoster(const ProjectFolder& _project, const Image& _image, QString* _error);
bool putPhoto(const ProjectFolder& _project, const QString& _file, const Image& _image, QString* _error);

/** Un documento o una ficha que salió del proyecto, con lo necesario para regresarlo a su lugar. */
struct Taken {
    ProjectFolder::Document document;
    int place = -1; //!< en la lista de documentos
    QByteArray text;
    QString color;
    Image photo;
};
bool takeOut(const ProjectFolder& _project, const QString& _file, Taken* _taken, QString* _error);
bool putBack(const ProjectFolder& _project, const Taken& _taken, QString* _error);

/** Pone los documentos en el orden de _files (los que no estén, al final). */
bool putInOrder(const ProjectFolder& _project, const QStringList& _files, QString* _error);

/** La memoria entera (fichas y fotos), byte por byte. Lo que no se pudo leer queda anotado y no se mueve. */
using Memory = QMap<QString, QByteArray>;
Memory readMemory(const ProjectFolder& _project);
/**
 * Lleva la memoria de _from a _to. Lo que cambió después (no está como en _from) se queda como está y se
 * cuenta en _left: lo escrito luego nunca se pisa.
 */
bool moveMemory(const ProjectFolder& _project, const Memory& _from, const Memory& _to, int* _left, QString* _error);

} // namespace ProjectUndo
