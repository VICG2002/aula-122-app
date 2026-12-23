#include "project_contents.h"

#include "document/manuscript.h"
#include "storage/cloud.h"
#include "storage/cork_board.h"
#include "storage/project_folder.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

namespace {

/** El nivel anotado; _known es falso si el archivo está pero no se entiende (y entonces no se pisa). */
int recordOf(const QString& _path, bool* _known)
{
    QFile file(QDir(_path).filePath(ProjectContents::kRecordFile));
    *_known = !file.exists();
    if (*_known || Cloud::isMissing(file.fileName()) || !file.open(QIODevice::ReadOnly)) {
        return 0;
    }
    const auto json = QJsonDocument::fromJson(file.readAll());
    *_known = json.isObject();
    return std::clamp(json.object().value("nivel").toInt(), 0, ProjectContents::kLevels);
}

} // namespace

int ProjectContents::needed(int _level)
{
    return kNeeded[std::clamp(_level, 0, kLevels)];
}

int ProjectContents::levelFor(int _points)
{
    int level = 0;
    while (level < kLevels && _points >= needed(level + 1)) {
        ++level;
    }
    return level;
}

int ProjectContents::level() const
{
    return std::max(record, levelFor(points.total()));
}

double ProjectContents::progress() const
{
    const int at = level();
    if (at >= kLevels) {
        return 1;
    }
    return std::clamp(double(points.total() - needed(at)) / (needed(at + 1) - needed(at)), 0.0, 1.0);
}

void ProjectContents::keepRecord() const
{
    bool known = false;
    if (!exists || level() <= recordOf(path, &known) || !known) {
        return;
    }
    const QString name = QDir(path).filePath(kRecordFile);
    QDir().mkpath(QFileInfo(name).path());
    QSaveFile file(name);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject { { "nivel", level() }, { "puntos", points.total() },
                                               { "fecha", QDate::currentDate().toString(Qt::ISODate) } }).toJson());
        file.commit(); // si no se pudo, se intenta la próxima vez
    }
}

ProjectContents ProjectContents::read(const QString& _path, const QString& _author, const QStringList& _all)
{
    ProjectContents made;
    made.path = _path;
    const ProjectFolder project(_path);
    const QFileInfo folder(_path);
    made.exists = project.isValid();
    made.title = made.exists ? project.title() : folder.fileName();
    const QDateTime born = folder.birthTime().isValid() ? folder.birthTime() : folder.lastModified();
    made.number = QStringLiteral("A122-") + born.toString(QStringLiteral("ddMMyyyy"));
    if (!made.exists) {
        return made;
    }
    made.kind = Manuscript::kindDisplayName(project.kind());
    made.summary = project.logline();
    if (made.summary.isEmpty()) {
        made.summary = project.tagline();
    }
    if (made.summary.isEmpty()) {
        made.summary = project.synopsis().simplified();
    }
    if (made.summary.isEmpty()) {
        made.summary = project.firstLine();
    }
    // Sin las marcas de negrita o itálica de la logline.
    made.summary = Manuscript::decodeInline(Manuscript::Kind::Novel, Manuscript::Block::Paragraph,
                                            made.summary).text;
    made.author = project.author().isEmpty() ? _author : project.author();
    made.modified = project.lastModified();
    made.cover = project.coverImagePath();
    if (!made.cover.isEmpty()) {
        made.coverModified = QFileInfo(made.cover).lastModified();
    }

    made.points = ProjectPoints::read(_path, _all);
    bool known = false;
    made.record = recordOf(_path, &known);
    const QDir dir(_path);
    QFile cork(dir.filePath(CorkBoard::kFile));
    CorkBoard board;
    if (!Cloud::isMissing(cork.fileName()) && cork.open(QIODevice::ReadOnly) && CorkBoard::fromJson(cork.readAll(), &board)) {
        for (const auto& item : std::as_const(board.items)) {
            switch (item.kind) {
            case CorkBoard::Kind::PostIt:
                if (made.postIts.size() < 3) {
                    made.postIts.append(item.color);
                }
                break;
            case CorkBoard::Kind::Card:
                ++made.corkCards;
                break;
            case CorkBoard::Kind::Photo:
                ++made.corkPhotos;
                break;
            default:
                break;
            }
        }
    }
    return made;
}
