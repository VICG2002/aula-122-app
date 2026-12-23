#include "storage/file_watch.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QPointer>
#include <QThread>

namespace {

QThread* s_thread = nullptr;

/** El hilo de todos los vigilantes. Se cierra con la app. */
QThread* thread()
{
    if (!s_thread) {
        s_thread = new QThread;
        s_thread->setObjectName("vigilante");
        s_thread->start();
        qAddPostRoutine([] {
            s_thread->quit();
            s_thread->wait();
            delete s_thread; // lo que quedaba en él ya se borró al terminar
            s_thread = nullptr;
        });
    }
    return s_thread;
}

QString stampOf(const QString& _path)
{
    const QFileInfo info(_path);
    return info.exists() ? QStringLiteral("%1 %2").arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size()) : QString();
}

} // namespace

/** Lo que vive en el otro hilo: el QFileSystemWatcher de verdad. */
class FileWatch::Guard : public QObject
{
public:
    explicit Guard(FileWatch* _owner)
        : m_owner(_owner)
    {
    }

    void add(const QString& _path, int _request, bool _directory, const QString& _stamp)
    {
        m_requests[_path] = _request;
        if (!m_watcher) {
            m_watcher = new QFileSystemWatcher(this);
            connect(m_watcher, &QFileSystemWatcher::fileChanged, this,
                    [this](const QString& _file) { tell(_file, false, m_watcher->files().contains(_file), true); });
            connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
                    [this](const QString& _folder) { tell(_folder, true, m_watcher->directories().contains(_folder), true); });
        }
        m_watcher->addPath(_path);
        const bool still = (_directory ? m_watcher->directories() : m_watcher->files()).contains(_path);
        const bool changed = !_directory && stampOf(_path) != _stamp;
        if (!still || changed) {
            tell(_path, _directory, still, changed);
        }
    }

    void remove(const QStringList& _paths)
    {
        if (m_watcher && !_paths.isEmpty()) {
            m_watcher->removePaths(_paths);
        }
    }

private:
    void tell(const QString& _path, bool _directory, bool _still, bool _changed)
    {
        QMetaObject::invokeMethod(qApp, [owner = m_owner, _path, request = m_requests.value(_path), _directory, _still, _changed] {
            if (owner) {
                owner->heard(_path, request, _directory, _still, _changed);
            }
        }, Qt::QueuedConnection);
    }

    const QPointer<FileWatch> m_owner; // solo se mira en el hilo de la interfaz
    QFileSystemWatcher* m_watcher = nullptr;
    QHash<QString, int> m_requests;
};

FileWatch::FileWatch(QObject* _parent)
    : QObject(_parent)
    , m_guard(new Guard(this))
{
    m_guard->moveToThread(::thread());
}

FileWatch::~FileWatch()
{
    if (s_thread) { // sin él, ya se fue con el hilo
        m_guard->deleteLater();
    }
}

void FileWatch::addPath(const QString& _path)
{
    const QFileInfo info(_path);
    if (_path.isEmpty() || !info.exists()) {
        return;
    }
    const bool directory = info.isDir();
    auto& known = directory ? m_directories : m_files;
    if (known.contains(_path)) {
        return;
    }
    const int request = ++m_last;
    known.insert(_path, request);
    QMetaObject::invokeMethod(m_guard, [guard = m_guard, _path, request, directory, stamp = stampOf(_path)] { guard->add(_path, request, directory, stamp); },
                              Qt::QueuedConnection);
}

void FileWatch::removePaths(const QStringList& _paths)
{
    for (const QString& path : _paths) {
        m_files.remove(path);
        m_directories.remove(path);
    }
    QMetaObject::invokeMethod(m_guard, [guard = m_guard, _paths] { guard->remove(_paths); }, Qt::QueuedConnection);
}

void FileWatch::heard(const QString& _path, int _request, bool _directory, bool _still, bool _changed)
{
    auto& known = _directory ? m_directories : m_files;
    if (known.value(_path) != _request) {
        return; // ya se había dejado de vigilar, o se volvió a pedir
    }
    if (!_still) {
        known.remove(_path);
    }
    if (_changed) {
        _directory ? emit directoryChanged(_path) : emit fileChanged(_path);
    }
}
