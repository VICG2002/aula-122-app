#include "cloud.h"

#include "project_folder.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QThreadPool>

#include <utility>

#include <sys/stat.h>

namespace Cloud {

namespace {

std::function<bool(const QString&)> s_missing;
std::function<bool(const QString&)> s_read;

/** Leerlo entero es lo que lo baja. */
bool bring(const QString& _path)
{
    if (s_read) {
        return s_read(_path);
    }
    QFile file(_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return !file.exists(); // si ya no está, no hay nada que esperar
    }
    char part[64 * 1024];
    qint64 got = 0;
    while ((got = file.read(part, sizeof part)) > 0) { }
    return got == 0;
}

QThreadPool* made(int _threads)
{
    auto threads = new QThreadPool; // nunca se borra: al salir no se espera a iCloud
    threads->setMaxThreadCount(_threads);
    return threads;
}

QThreadPool* downloads()
{
    static QThreadPool* threads = made(8);
    return threads;
}

} // namespace

bool isMissing(const QString& _file)
{
    if (s_missing) {
        return s_missing(_file);
    }
    struct stat info;
    return ::stat(QFile::encodeName(_file).constData(), &info) == 0 && (info.st_flags & SF_DATALESS);
}

QStringList missing(const QString& _projectDir)
{
    const QDir dir(_projectDir);
    const QString trash = dir.filePath(ProjectFolder::kTrashFolder) + '/';
    const QString photos = dir.filePath("corcho") + '/'; // el corcho las lee en otros hilos
    QStringList files;
    QDirIterator it(_projectDir, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        if (!file.startsWith(trash) && !file.startsWith(photos) && isMissing(file)) {
            files << file;
        }
    }
    return files;
}

void Fetch::cancel()
{
    m_stopped->store(true);
    progress = {};
    done = {};
    deleteLater();
}

void Fetch::finish()
{
    // Quien recibe el aviso puede llamar a cancel(), que lo borra: se saca antes de llamarlo.
    const auto tell = std::exchange(done, nullptr);
    deleteLater();
    if (tell) {
        tell(m_failed);
    }
}

void Fetch::begin(const QStringList& _files)
{
    m_total = int(_files.size());
    if (progress && m_total > 0) {
        progress(0, m_total);
    }
    if (m_total == 0) {
        finish();
        return;
    }
    for (const QString& file : _files) {
        downloads()->start([self = QPointer<Fetch>(this), stopped = m_stopped, file] {
            if (*stopped) {
                return;
            }
            const bool ok = bring(file);
            QMetaObject::invokeMethod(qApp, [self, stopped, file, ok] {
                if (*stopped || !self) {
                    return;
                }
                if (!ok) {
                    self->m_failed << file;
                }
                ++self->m_ready;
                if (self->progress) {
                    self->progress(self->m_ready, self->m_total);
                }
                if (self->m_ready == self->m_total) {
                    self->finish();
                }
            }, Qt::QueuedConnection);
        });
    }
}

Fetch* fetch(const QString& _projectDir, QObject* _parent)
{
    auto made = new Fetch(_parent);
    // Recorrer la carpeta también puede esperar a iCloud: en otro hilo.
    pool()->start([self = QPointer<Fetch>(made), stopped = made->m_stopped, _projectDir] {
        const QStringList files = missing(_projectDir);
        QMetaObject::invokeMethod(qApp, [self, stopped, files] {
            if (self && !*stopped) {
                self->begin(files);
            }
        }, Qt::QueuedConnection);
    }, 10);
    return made;
}

QThreadPool* pool()
{
    static QThreadPool* threads = made(6);
    return threads;
}

void pretend(const std::function<bool(const QString&)>& _missing, const std::function<bool(const QString&)>& _read)
{
    s_missing = _missing;
    s_read = _read;
}

} // namespace Cloud
