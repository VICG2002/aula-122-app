#include "recent_projects.h"

#include "storage/project_folder.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace {
constexpr auto kKey = "proyectos/recientes";
constexpr auto kHiddenKey = "proyectos/quitados";
constexpr int kMaxProjects = 100;
constexpr auto kFolderKey = "proyectos/ubicacion";
} // namespace

QStringList RecentProjects::paths()
{
    return QSettings().value(kKey).toStringList();
}

void RecentProjects::touch(const QString& _path)
{
    const QString path = QDir::cleanPath(_path);
    auto list = paths();
    list.removeAll(path);
    list.prepend(path);
    QStringList hidden = QSettings().value(kHiddenKey).toStringList();
    hidden.removeAll(path);
    QSettings().setValue(kHiddenKey, hidden);
    while (list.size() > kMaxProjects) {
        list.removeLast();
    }
    QSettings settings;
    settings.setValue(kKey, list);
    settings.sync();
}

void RecentProjects::remove(const QString& _path)
{
    auto list = paths();
    list.removeAll(QDir::cleanPath(_path));
    QSettings settings;
    settings.setValue(kKey, list);
    // Que no regrese por estar en la carpeta de proyectos.
    QStringList hidden = settings.value(kHiddenKey).toStringList();
    if (!hidden.contains(QDir::cleanPath(_path))) {
        hidden.append(QDir::cleanPath(_path));
    }
    settings.setValue(kHiddenKey, hidden);
    settings.sync();
}

QStringList RecentProjects::withProjectsIn(const QString& _folder)
{
    QStringList result;
    for (const auto& path : paths()) {
        if (ProjectFolder::isProject(path)) {
            result.append(path);
        }
    }
    const QStringList hidden = QSettings().value(kHiddenKey).toStringList();
    if (_folder.isEmpty()) {
        return result;
    }
    const auto entries = QDir(_folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    for (const auto& entry : entries) {
        const QString path = QDir::cleanPath(entry.absoluteFilePath());
        if (!result.contains(path) && !hidden.contains(path) && ProjectFolder::isProject(path)) {
            result.append(path);
        }
    }
    return result;
}

QString RecentProjects::defaultFolder()
{
    // Solo donde existe la memoria creativa: «Mobile Documents» está en cualquier Mac, y en otra
    // computadora la carpeta de Obsidian se inventaba dentro de iCloud.
    const QString memory = QDir::home().filePath(
        "Library/Mobile Documents/iCloud~md~obsidian/Documents/memoria creativa");
    if (QFileInfo(memory).isDir()) {
        return QDir(memory).filePath("Aula 122");
    }
    return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
        .filePath("Aula 122");
}

QString RecentProjects::folder()
{
    return QSettings().value(kFolderKey, defaultFolder()).toString();
}

void RecentProjects::setFolder(const QString& _folder)
{
    QSettings().setValue(kFolderKey, QDir::cleanPath(_folder));
}

QStringList RecentProjects::all()
{
    return withProjectsIn(folder());
}
