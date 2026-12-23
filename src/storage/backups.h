#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

/**
 * Copias de seguridad de un proyecto, como en STARC: una carpeta por proyecto dentro de la
 * carpeta de copias, y dentro una copia completa por fecha («2026-12-07 21.40.05»). Se
 * guardan las N más nuevas, la última de cada día (30) y la última de cada mes (12); las demás
 * se tiran (solo copias hechas aquí: nada más se toca). Una copia es una carpeta de proyecto normal: se abre con «Abrir proyecto».
 */
namespace Backups {

struct Copy {
    QString path;
    QDateTime when;
};

/**
 * Copia el proyecto. Si nada cambió desde la última copia, no hace otra (devuelve la ruta
 * de la última). Vacío si no se pudo, con el motivo en _error.
 */
QString make(const QString& _projectDir, const QString& _backupsFolder, int _keep,
             QString* _error = nullptr);

/** Las copias de un proyecto, de la más nueva a la más vieja. */
QVector<Copy> list(const QString& _projectDir, const QString& _backupsFolder);

/** La carpeta donde van las copias de este proyecto. */
QString folderFor(const QString& _projectDir, const QString& _backupsFolder);

} // namespace Backups
