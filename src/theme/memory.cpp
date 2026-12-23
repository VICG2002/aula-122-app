#include "memory.h"
#include "turns.h"

#include <QCoreApplication>
#include <QPointer>
#include <QThread>
#include <QTimer>

#include <algorithm>

#if defined(Q_OS_MACOS)
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <sys/sysctl.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#include <psapi.h>
#else
#include <malloc.h>
#include <unistd.h>
#endif

namespace {

struct One {
    QPointer<QObject> owner;
    QString name;
    std::function<qint64()> bytes;
    std::function<bool(Memory::Want)> release;
};

QVector<One>& all()
{
    static auto list = new QVector<One>; // solo el hilo de la interfaz
    return *list;
}

/** Lo que ya se soltó sigue contando para el sistema hasta que se le devuelve. */
void giveBack()
{
    Turns::line(Turns::Turn::Quiet).start([] {
#if defined(Q_OS_MACOS)
        malloc_zone_pressure_relief(nullptr, 0);
#elif defined(Q_OS_WIN)
        HeapCompact(GetProcessHeap(), 0);
#elif defined(__GLIBC__)
        malloc_trim(0);
#endif
    });
}

void listen()
{
    static bool listening = false;
    if (std::exchange(listening, true) || !qApp) {
        return;
    }
    auto timer = new QTimer(qApp);
    QObject::connect(timer, &QTimer::timeout, timer, [] {
        if (Turns::yielding()) {
            return; // algo se mueve: en la próxima
        }
#if defined(Q_OS_WIN)
        MEMORYSTATUSEX status { sizeof(status) };
        const bool low = GlobalMemoryStatusEx(&status) && status.dwMemoryLoad >= 92;
        Memory::release(low ? Memory::Want::Unseen : Memory::Want::Unused);
#else
        Memory::release(Memory::Want::Unused);
#endif
    });
    timer->start(Memory::quietMs() / 4);
#if defined(Q_OS_MACOS)
    static dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
                                                             DISPATCH_MEMORYPRESSURE_WARN | DISPATCH_MEMORYPRESSURE_CRITICAL,
                                                             dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
    if (source) {
        dispatch_source_set_event_handler(source, ^{
            Turns::toScreen([] {
                qInfo("A la Mac le falta memoria: Aula suelta lo que no se ve (%lld MB)", Memory::footprint() >> 20);
                Memory::release(Memory::Want::Unseen);
            });
        });
        dispatch_resume(source);
    }
#endif
}

} // namespace

int Memory::quietMs()
{
    static const int forced = qEnvironmentVariableIntValue("AULA_QUIETO_MS");
    return forced > 0 ? forced : 20000;
}

void Memory::watch(QObject* _owner, const QString& _name, std::function<qint64()> _bytes, std::function<bool(Want)> _release)
{
    all().append({ _owner, _name, std::move(_bytes), std::move(_release) });
    listen();
}

void Memory::release(Want _want)
{
    auto& list = all();
    list.erase(std::remove_if(list.begin(), list.end(), [](const One& _one) { return !_one.owner; }), list.end());
    bool any = false;
    const auto now = list; // soltar algo puede apuntar o quitar a alguien
    for (const auto& one : now) {
        any = (one.owner && one.release(_want)) || any;
    }
    if (any || _want == Want::Unseen) {
        giveBack();
    }
}

QVector<Memory::Holder> Memory::holders()
{
    QVector<Holder> found;
    for (const auto& one : std::as_const(all())) {
        if (!one.owner) {
            continue;
        }
        const auto same = std::find_if(found.begin(), found.end(), [&](const Holder& _h) { return _h.name == one.name; });
        same == found.end() ? found.append({ one.name, one.bytes() }) : void(same->bytes += one.bytes());
    }
    std::sort(found.begin(), found.end(), [](const Holder& _a, const Holder& _b) { return _a.bytes > _b.bytes; });
    return found;
}

qint64 Memory::footprint()
{
#if defined(Q_OS_MACOS)
    task_vm_info_data_t info {};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    const auto result = task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count);
    return result == KERN_SUCCESS ? qint64(info.phys_footprint) : 0;
#elif defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS_EX info {};
    const bool known = GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info), sizeof(info));
    return known ? qint64(info.PrivateUsage) : 0;
#else
    return 0;
#endif
}

qint64 Memory::machine()
{
    static const qint64 bytes = []() -> qint64 {
        if (const int gb = qEnvironmentVariableIntValue("AULA_RAM_GB")) { // las pruebas: como si fuera otra máquina
            return qint64(gb) << 30;
        }
#if defined(Q_OS_MACOS)
        int64_t size = 0;
        size_t length = sizeof(size);
        return sysctlbyname("hw.memsize", &size, &length, nullptr, 0) == 0 ? qint64(size) : qint64(8) << 30;
#elif defined(Q_OS_WIN)
        MEMORYSTATUSEX status { sizeof(status) };
        return GlobalMemoryStatusEx(&status) ? qint64(status.ullTotalPhys) : qint64(4) << 30;
#else
        return qint64(sysconf(_SC_PHYS_PAGES)) * sysconf(_SC_PAGE_SIZE);
#endif
    }();
    return bytes;
}

qint64 Memory::share(int _megabytes)
{
    const double part = std::clamp(double(machine()) / (qint64(16) << 30), 0.125, 1.0);
    return qint64(_megabytes * part * 1024 * 1024);
}

QImage Memory::Shelf::get(const QString& _key, const std::function<QImage()>& _make)
{
    {
        QMutexLocker lock(&m_lock);
        if (!m_known && qApp) {
            m_known = true;
            Turns::toScreen([this] { // `watch` es del hilo de la interfaz
                watch(qApp, m_name,
                      [this] {
                          QMutexLocker lock(&m_lock);
                          qint64 bytes = 0;
                          for (const auto& kept : std::as_const(m_images)) {
                              bytes += kept.image.sizeInBytes();
                          }
                          return bytes;
                      },
                      [this](Want _want) {
                          QMutexLocker lock(&m_lock);
                          return m_images.removeIf([_want](const std::pair<const QString&, Kept&>& _one) {
                              return !_one.second.image.isNull()
                                  && (_want == Want::Unseen || _one.second.used.elapsed() > quietMs());
                          }) > 0;
                      });
            });
        }
        if (auto found = m_images.find(_key); found != m_images.end()) {
            found->used.start();
            return found->image;
        }
    }
    const QImage image = _make();
    QMutexLocker lock(&m_lock);
    auto& kept = m_images[_key];
    kept.image = image;
    kept.used.start();
    return image;
}
