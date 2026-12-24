#include "safe_write.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QUuid>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace {

std::function<void()> s_before;

SafeWrite::Result failed(QString* _error, const QString& _path, int _code)
{
    if (_error) {
        *_error = QObject::tr("No se pudo guardar %1: %2").arg(_path, QString::fromLocal8Bit(std::strerror(_code)));
    }
    return SafeWrite::Result::Failed;
}

/** El archivo nuevo, completo y ya en el disco, junto al que va a sustituir. Vacío si no se pudo. */
QString writeBeside(const QString& _path, const QByteArray& _bytes, int* _code)
{
    // Un archivo protegido no se cambia, aunque la carpeta sí lo permita.
    if (QFileInfo::exists(_path) && ::access(QFile::encodeName(_path).constData(), W_OK) != 0) {
        *_code = errno;
        return {};
    }
    const QString beside = QFileInfo(_path).dir().filePath(
        ".guardando-" + QUuid::createUuid().toString(QUuid::Id128).left(12));
    const QByteArray name = QFile::encodeName(beside);
    const int file = ::open(name.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (file < 0) {
        *_code = errno;
        return {};
    }
    struct stat there;
    bool ok = ::stat(QFile::encodeName(_path).constData(), &there) != 0
        || ::fchmod(file, there.st_mode & 0777) == 0;
    qsizetype done = 0;
    while (ok && done < _bytes.size()) {
        const auto wrote = ::write(file, _bytes.constData() + done, size_t(_bytes.size() - done));
        if (wrote < 0 && errno == EINTR) {
            continue;
        }
        ok = wrote > 0;
        done += ok ? wrote : 0;
    }
    ok = ok && ::fsync(file) == 0;
    *_code = ok ? 0 : (errno ? errno : EIO);
    if (::close(file) != 0 && ok) {
        *_code = errno;
        ok = false;
    }
    if (!ok) {
        ::unlink(name.constData());
        return {};
    }
    return beside;
}

bool move(const QString& _from, const QString& _to, unsigned _how)
{
    return ::renamex_np(QFile::encodeName(_from).constData(), QFile::encodeName(_to).constData(), _how) == 0;
}

std::optional<QByteArray> bytesOf(const QString& _path)
{
    QFile file(_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray bytes = file.readAll();
    return file.error() == QFileDevice::NoError ? std::optional(bytes) : std::nullopt;
}

/** Lo que quedó aparte y no es nuestro nunca se tira: pasa a ser una copia con nombre. */
void keepAside(const QString& _file, const QString& _path)
{
    const QFileInfo info(_path);
    const QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd HHmmss");
    for (int n = 1; n < 100; ++n) {
        const QString copy = info.dir().filePath(QString("%1 (conflicto %2%3).%4")
                                                     .arg(info.completeBaseName(), stamp,
                                                          n > 1 ? QString(" %1").arg(n) : QString(), info.suffix()));
        if (move(_file, copy, RENAME_EXCL) || (errno == ENOTSUP && !QFileInfo::exists(copy) && move(_file, copy, 0))) {
            qWarning("Otro programa escribió a la vez: su versión quedó en %s", qUtf8Printable(copy));
            return;
        }
        if (errno != EEXIST) {
            break;
        }
    }
    qWarning("Otro programa escribió a la vez: su versión quedó en %s", qUtf8Printable(_file));
}

/** El destino de verdad si _path es un enlace: se cambia lo enlazado, no el enlace. */
QString target(const QString& _path)
{
    const QString real = QFileInfo(_path).canonicalFilePath();
    return real.isEmpty() ? _path : real;
}

void meanwhile()
{
    if (s_before) {
        const auto what = std::exchange(s_before, {});
        what();
    }
}

} // namespace

namespace SafeWrite {

Result replace(const QString& _path, const QByteArray& _bytes, const std::optional<QByteArray>& _seen,
               QString* _error)
{
    const QString path = target(_path);
    int code = 0;
    const QString beside = writeBeside(path, _bytes, &code);
    if (beside.isEmpty()) {
        return failed(_error, path, code);
    }
    meanwhile();
    const auto drop = [&] { ::unlink(QFile::encodeName(beside).constData()); };

    if (!_seen) {
        if (move(beside, path, RENAME_EXCL)) {
            return Result::Written;
        }
        code = errno;
        if (code == ENOTSUP && !QFileInfo::exists(path)) {
            if (move(beside, path, 0)) {
                return Result::Written;
            }
            code = errno;
        } else if (code == ENOTSUP) {
            code = EEXIST;
        }
        drop();
        return code == EEXIST ? Result::Changed : failed(_error, path, code);
    }

    if (!move(beside, path, RENAME_SWAP)) {
        code = errno;
        if (code == ENOTSUP) {
            const auto now = bytesOf(path);
            if (now == _seen && move(beside, path, 0)) {
                return Result::Written;
            }
            code = now == _seen ? errno : 0;
        }
        drop();
        // Sin archivo (lo quitaron en ese instante) o con otro contenido: cambió.
        return code == 0 || code == ENOENT ? Result::Changed : failed(_error, path, code);
    }
    // Lo nuevo ya está en su lugar y aquí al lado quedó lo que había.
    const auto was = bytesOf(beside);
    if (was == _seen) {
        drop();
        return Result::Written;
    }
    if (!move(beside, path, RENAME_SWAP)) {
        keepAside(beside, path); // no se pudo regresar: lo de aquí se queda y lo ajeno, en su copia
        return Result::Written;
    }
    if (bytesOf(beside) == _bytes) {
        drop();
    } else {
        keepAside(beside, path); // todavía otro cambio, entre un intercambio y el otro
    }
    return Result::Changed;
}

bool replaceKeeping(const QString& _path, const QByteArray& _bytes, const QString& _keepAs, QString* _error)
{
    const QString path = target(_path);
    int code = 0;
    const QString beside = writeBeside(path, _bytes, &code);
    if (beside.isEmpty()) {
        failed(_error, path, code);
        return false;
    }
    meanwhile();
    if (move(beside, path, RENAME_SWAP)) {
        if (!move(beside, _keepAs, RENAME_EXCL)) {
            keepAside(beside, path);
        }
        return true;
    }
    code = errno;
    // Sin intercambio: primero se aparta lo que hay y luego se pone lo nuevo.
    if (code == ENOTSUP && !QFileInfo::exists(_keepAs) && move(path, _keepAs, 0)) {
        if (move(beside, path, 0)) {
            return true;
        }
        code = errno;
        move(_keepAs, path, 0);
    } else if (code == ENOENT && move(beside, path, RENAME_EXCL)) {
        return true;
    }
    ::unlink(QFile::encodeName(beside).constData());
    failed(_error, path, code);
    return false;
}

void beforeNextReplace(std::function<void()> _what)
{
    s_before = std::move(_what);
}

} // namespace SafeWrite
