#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>

/**
 * Autoguardados de cada documento, como las copias de línea de tiempo de DaVinci Resolve (el autor, 22-dic): el proyecto
 * vive en un lado y estas copias en otro, con los archivos de la app. Son del texto solo, no del proyecto entero (eso
 * lo hacen las copias de seguridad, `Backups`): <carpeta>/<proyecto> (<clave>)/<documento>/<fecha>.md
 */
namespace Autosaves {

/** Dónde van. Vacía (de inicio): no se hace ninguna. */
void setFolder(const QString& _folder);
QString folder();

/** Anota lo que se acaba de guardar, si la última tiene más de cinco minutos. Nunca estorba: si falla, solo avisa en la bitácora. */
void keep(const QString& _projectDir, const QString& _file, const QString& _text,
          const QDateTime& _now = QDateTime::currentDateTime());

/** Los de un documento, del más nuevo al más viejo. */
QStringList list(const QString& _projectDir, const QString& _file);

/** La carpeta de un proyecto. */
QString folderFor(const QString& _projectDir);

} // namespace Autosaves
