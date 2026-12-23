#include "storage/project_undo.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryDir>

#include <algorithm>

namespace ProjectUndo {
namespace {

QString tr(const char* _text)
{
    return QCoreApplication::translate("ProjectUndo", _text);
}

bool fail(QString* _error, const QString& _why)
{
    if (_error) {
        *_error = _why;
    }
    return false;
}

bool read(const QString& _path, QByteArray* _bytes)
{
    QFile file(_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    *_bytes = file.readAll();
    return file.error() == QFileDevice::NoError;
}

/** Lo que se anota de un archivo que está y no se pudo leer. */
QByteArray unread()
{
    return QByteArrayLiteral("\0sin leer\0");
}

/** Escribe un archivo que no existe. */
bool writeNew(const QString& _path, const QByteArray& _bytes, QString* _error)
{
    if (QFileInfo::exists(_path)) {
        return fail(_error, tr("Ya hay otro archivo llamado «%1».").arg(QFileInfo(_path).fileName()));
    }
    QDir().mkpath(QFileInfo(_path).path());
    QSaveFile file(_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(_bytes) != _bytes.size() || !file.commit()) {
        return fail(_error, tr("No se pudo escribir «%1»: %2").arg(QFileInfo(_path).fileName(), file.errorString()));
    }
    return true;
}

bool toTrash(const ProjectFolder& _project, const QString& _file, QString* _error)
{
    QDir dir(_project.path());
    dir.mkpath(ProjectFolder::kTrashFolder);
    const QFileInfo info(_file);
    const QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd HHmmss");
    QString target;
    for (int n = 1; n == 1 || QFileInfo::exists(target); ++n) {
        target = dir.filePath(QStringLiteral("%1/%2 (%3%4).%5")
                                  .arg(ProjectFolder::kTrashFolder, info.completeBaseName(), stamp,
                                       n == 1 ? QString() : ' ' + QString::number(n), info.suffix()));
    }
    return QFile::rename(_project.documentPath(_file), target)
        || fail(_error, tr("No se pudo mover «%1» a la papelera del proyecto.").arg(info.fileName()));
}

/** La imagen en un archivo suelto, para ponerla por el mismo camino que una elegida a mano. */
template <typename Put> bool withFile(const Image& _image, Put _put, QString* _error)
{
    if (!_image.readable) {
        return fail(_error, tr("La imagen anterior no se pudo leer: está en la papelera del proyecto."));
    }
    if (_image.bytes.isEmpty()) {
        return _put(QString());
    }
    QTemporaryDir folder;
    const QString path = folder.filePath("imagen." + _image.suffix);
    return folder.isValid() && writeNew(path, _image.bytes, _error) && _put(path);
}

} // namespace

Image readImage(const QString& _path)
{
    Image image;
    if (!_path.isEmpty() && QFileInfo::exists(_path)) {
        image.readable = read(_path, &image.bytes) && !image.bytes.isEmpty();
        image.suffix = QFileInfo(_path).suffix().toLower();
    }
    return image;
}

bool putPoster(const ProjectFolder& _project, const Image& _image, QString* _error)
{
    return withFile(_image, [&](const QString& _path) { return _project.setCoverImage(_path, _error); }, _error);
}

bool putPhoto(const ProjectFolder& _project, const QString& _file, const Image& _image, QString* _error)
{
    return withFile(_image, [&](const QString& _path) { return _project.setMemoryPhoto(_file, _path, _error); }, _error);
}

bool takeOut(const ProjectFolder& _project, const QString& _file, Taken* _taken, QString* _error)
{
    Taken taken;
    taken.document = _project.findDocument(_file);
    if (taken.document.file.isEmpty()) {
        return fail(_error, tr("«%1» ya no está en el proyecto.").arg(_file));
    }
    // Sin su texto a salvo no se quita: no se podría regresar.
    if (!read(_project.documentPath(_file), &taken.text)) {
        return fail(_error, tr("No se pudo leer «%1».").arg(_file));
    }
    if (ProjectFolder::isMemoryFile(_file)) {
        taken.photo = readImage(_project.memoryPhotoPath(_file));
        if (!taken.photo.readable) {
            return fail(_error, tr("No se pudo leer la foto de «%1».").arg(_file));
        }
    } else {
        QString error;
        const auto documents = _project.documents(&error);
        if (!error.isEmpty()) {
            return fail(_error, error);
        }
        for (int i = 0; i < documents.size(); ++i) {
            if (documents.at(i).file == _file) {
                taken.place = i;
            }
        }
        taken.color = _project.documentColor(_file);
    }
    if (!_project.removeDocument(_file, _error)) {
        return false;
    }
    *_taken = taken;
    return true;
}

bool putBack(const ProjectFolder& _project, const Taken& _taken, QString* _error)
{
    const QString file = _taken.document.file;
    if (!ProjectFolder::isMemoryFile(file)) {
        QString error;
        auto documents = _project.documents(&error); // la lista de verdad, antes de escribir nada
        if (!error.isEmpty()) {
            return fail(_error, error);
        }
        if (!writeNew(_project.documentPath(file), _taken.text, _error)) {
            return false;
        }
        documents.insert(std::clamp(_taken.place, 0, int(documents.size())), _taken.document);
        if (!_project.setDocuments(documents, _error)) {
            QFile::remove(_project.documentPath(file)); // la copia recién escrita; la otra sigue en la papelera
            return false;
        }
        if (!_taken.color.isEmpty()) {
            _project.setDocumentColor(file, _taken.color);
        }
        return true;
    }
    return writeNew(_project.documentPath(file), _taken.text, _error)
        && (_taken.photo.bytes.isEmpty() || putPhoto(_project, file, _taken.photo, _error));
}

bool putInOrder(const ProjectFolder& _project, const QStringList& _files, QString* _error)
{
    QString error;
    auto documents = _project.documents(&error);
    if (!error.isEmpty()) {
        return fail(_error, error);
    }
    const auto place = [&_files](const ProjectFolder::Document& _document) {
        const qsizetype at = _files.indexOf(_document.file);
        return at < 0 ? _files.size() : at;
    };
    std::stable_sort(documents.begin(), documents.end(),
                     [&place](const auto& _a, const auto& _b) { return place(_a) < place(_b); });
    return _project.setDocuments(documents, _error);
}

Memory readMemory(const ProjectFolder& _project)
{
    Memory memory;
    for (const char* folder : { ProjectFolder::kCharactersFolder, ProjectFolder::kLocationsFolder }) {
        const QDir dir(_project.documentPath(folder));
        for (const QString& name : dir.entryList(QDir::Files)) {
            QByteArray bytes;
            // Sin anotarlo, al deshacer parecería que sobra y se iría a la papelera.
            memory.insert(QString::fromLatin1(folder) + '/' + name, read(dir.filePath(name), &bytes) ? bytes : unread());
        }
    }
    return memory;
}

bool moveMemory(const ProjectFolder& _project, const Memory& _from, const Memory& _to, int* _left, QString* _error)
{
    int left = 0;
    QStringList files = _from.keys();
    for (const QString& file : _to.keys()) {
        if (!_from.contains(file)) {
            files.append(file);
        }
    }
    bool good = true;
    for (const QString& file : std::as_const(files)) {
        const bool was = _from.contains(file), will = _to.contains(file);
        if (was && will && _from.value(file) == _to.value(file)) {
            continue;
        }
        if (_from.value(file) == unread() || _to.value(file) == unread()) {
            ++left; // no se sabe cómo estaba: se queda
            continue;
        }
        const QString path = _project.documentPath(file);
        QByteArray now;
        const bool exists = QFileInfo::exists(path);
        if (exists && !read(path, &now)) {
            ++left;
            continue;
        }
        if (exists && will && now == _to.value(file)) {
            continue; // ya está como debe
        }
        if (exists != was || (exists && now != _from.value(file))) {
            ++left; // cambió después: se queda
            continue;
        }
        if (exists && !toTrash(_project, file, _error)) {
            good = false;
            continue;
        }
        if (will && !writeNew(path, _to.value(file), _error)) {
            good = false;
        }
    }
    if (_left) {
        *_left = left;
    }
    return good;
}

} // namespace ProjectUndo
