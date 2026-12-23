#include "folder_art.h"
#include "theme/turns.h"

#include "theme/sketches.h"
#include "theme/textures.h"

#include <functional>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>

namespace FolderArt {

namespace {

constexpr int kKeep = 8; // imágenes por proyecto: las de los últimos tamaños
constexpr qint64 kMost = 96 * 1024 * 1024; // y todas juntas, nunca más que esto

/** De una en una y al final: comprimir varias imágenes a la vez le quitaba cuadros a la pantalla al asentarse el zoom. */
Turns::Line& quiet()
{
    static auto line = new Turns::Line(Turns::Turn::Quiet, 1); // vive lo que la app
    return *line;
}

QByteArray digest(const QByteArray& _data)
{
    return QCryptographicHash::hash(_data, QCryptographicHash::Md5).toHex();
}

/** Todo lo que cambia el dibujo. */
QByteArray keyOf(const ProjectContents& _c, const QColor& _color, qreal _scale)
{
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out << kArtVersion << _c.path << _c.exists << _c.title << _c.kind << _c.summary << _c.author << _c.number
        << _c.modified << _c.cover << _c.coverModified << _c.level()
        << _c.postIts << _c.corkCards << _c.corkPhotos << _color.rgba() << qRound(_scale * 1000)
        << QFileInfo(Textures::folder()).lastModified();
    return digest(data);
}

/** Lo último que se supo de un proyecto. Si cambia lo que se guarda, sube el número. */
constexpr int kContentsVersion = 2;

QString cacheFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/carpetas");
}

QString contentsFile(const QString& _path)
{
    return cacheFolder() + '/' + QString::fromLatin1(digest(_path.toUtf8())) + QStringLiteral(".contenido");
}

} // namespace

ProjectContents recall(const QString& _path)
{
    QFile file(contentsFile(_path));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QDataStream in(&file);
    int version = 0;
    ProjectContents c;
    in >> version;
    if (version != kContentsVersion) {
        return {};
    }
    in >> c.path >> c.exists >> c.title >> c.kind >> c.summary >> c.author >> c.number >> c.modified >> c.cover >> c.coverModified
        >> c.record >> c.postIts >> c.corkCards >> c.corkPhotos;
    return in.status() == QDataStream::Ok && c.path == _path ? c : ProjectContents();
}

void remember(const ProjectContents& _c)
{
    QDir().mkpath(cacheFolder());
    QSaveFile file(contentsFile(_c.path));
    if (!file.open(QIODevice::WriteOnly)) {
        return; // sin esto se vuelve a leer el proyecto, nada más
    }
    QDataStream out(&file);
    out << kContentsVersion << _c.path << _c.exists << _c.title << _c.kind << _c.summary << _c.author << _c.number << _c.modified
        << _c.cover << _c.coverModified << _c.level() << _c.postIts << _c.corkCards
        << _c.corkPhotos;
    file.commit();
}

QImage lastLook(const QString& _path, qreal* _scale)
{
    const QString project = QString::fromLatin1(digest(_path.toUtf8()));
    const auto saved = QDir(cacheFolder()).entryInfoList({ project + QStringLiteral("-*.carpeta") }, QDir::Files, QDir::Time);
    for (const auto& one : saved) {
        QFile file(one.filePath());
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        if (QImage look = Sketches::unpack(file.readAll()); !look.isNull()) {
            *_scale = look.width() / lookRect().width();
            return look;
        }
    }
    return {};
}

namespace {
QString sketchKey(const QString& _path)
{
    return QStringLiteral("carpeta|%1").arg(_path);
}
} // namespace

QImage sketch(const QString& _path, qreal* _scale)
{
    const QImage look = Sketches::find(sketchKey(_path));
    *_scale = look.isNull() ? 0 : look.width() / lookRect().width();
    return look;
}

void waitForCache()
{
    quiet().waitForDone(60000); // solo en pruebas: dibujar por adelantado las medidas de cerca tarda unos segundos
}

QImage saved(const ProjectContents& _contents, const QColor& _color, qreal _scale)
{
    QFile file(QStringLiteral("%1/%2-%3.carpeta")
                   .arg(cacheFolder(), QString::fromLatin1(digest(_contents.path.toUtf8())),
                        QString::fromLatin1(keyOf(_contents, _color, _scale))));
    return file.open(QIODevice::ReadOnly) ? Sketches::unpack(file.readAll()) : QImage();
}

QImage cached(const ProjectContents& _contents, const QColor& _color, qreal _scale)
{
    const QString folder = cacheFolder();
    const QString project = QString::fromLatin1(digest(_contents.path.toUtf8()));
    const QString file = QStringLiteral("%1/%2-%3.carpeta")
                             .arg(folder, project, QString::fromLatin1(keyOf(_contents, _color, _scale)));
    QImage look;
    if (QFile saved(file); saved.open(QIODevice::ReadOnly)) {
        look = Sketches::unpack(saved.readAll());
        if (!look.isNull()) {
            Sketches::keep(sketchKey(_contents.path), QString::fromLatin1(keyOf(_contents, _color, 1)), look); // el mismo a cualquier zoom
            return look;
        }
    }
    look = paint(_contents, _color, _scale);
    Sketches::keep(sketchKey(_contents.path), QString::fromLatin1(keyOf(_contents, _color, 1)), look);
    // Guardarla no hace esperar a nadie: va aparte y al final.
    quiet().start([look, folder, project, file] {
        QDir().mkpath(folder);
        QSaveFile out(file);
        const QByteArray data = Sketches::pack(look);
        if (data.isEmpty() || !out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit()) {
            return; // sin caché se dibuja otra vez, nada más
        }
        const auto old = QDir(folder).entryInfoList({ project + QStringLiteral("-*.carpeta") }, QDir::Files, QDir::Time);
        for (int i = kKeep; i < old.size(); ++i) {
            QFile::remove(old.at(i).filePath());
        }
        // Las de antes de la 0.32 (PNG de 25 MB) y, si entre todas pasan del tope, las más viejas.
        for (const auto& png : QDir(folder).entryInfoList({ QStringLiteral("*.png") }, QDir::Files)) {
            QFile::remove(png.filePath());
        }
        qint64 total = 0;
        for (const auto& one : QDir(folder).entryInfoList({ QStringLiteral("*.carpeta") }, QDir::Files, QDir::Time)) {
            total += one.size();
            if (total > kMost) {
                QFile::remove(one.filePath());
            }
        }
    });
    return look;
}

void ahead(const ProjectContents& _contents, const QColor& _color, const QVector<qreal>& _scales)
{
    QVector<qreal> scales = _scales;
    std::sort(scales.begin(), scales.end(), std::greater<>()); // la más chica al final: es la que `lastLook` lee al abrir
    for (const qreal scale : std::as_const(scales)) {
        quiet().start([_contents, _color, scale] {
            const QString file = QStringLiteral("%1/%2-%3.carpeta")
                                     .arg(cacheFolder(), QString::fromLatin1(digest(_contents.path.toUtf8())),
                                          QString::fromLatin1(keyOf(_contents, _color, scale)));
            if (!QFileInfo::exists(file)) {
                cached(_contents, _color, scale);
            }
        });
    }
}

} // namespace FolderArt
