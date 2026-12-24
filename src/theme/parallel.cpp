#include "parallel.h"

#include <QSemaphore>
#include <QThread>
#include <QThreadPool>

#include <algorithm>
#include <atomic>
#include <memory>

namespace {

constexpr int kMostHelpers = 5;
bool g_alone = false;

QThreadPool* pool()
{
    static QThreadPool* made = [] {
        auto threads = new QThreadPool; // vive lo que la app: nadie lo espera al cerrar
        threads->setMaxThreadCount(std::clamp(QThread::idealThreadCount() - 1, 1, kMostHelpers));
        threads->setExpiryTimeout(-1); // despertar un hilo cuesta menos que hacerlo
        threads->setServiceLevel(QThread::QualityOfService::High);
        return threads;
    }();
    return made;
}

struct Job {
    std::function<void(int, int)> work;
    int count = 0, size = 1, parts = 0;
    std::atomic<int> next { 0 };
    QSemaphore done;

    void help()
    {
        for (int part = next++; part < parts; part = next++) {
            work(part * size, std::min(count, (part + 1) * size));
            done.release();
        }
    }
};

} // namespace

void Parallel::rows(int _count, int _least, const std::function<void(int, int)>& _work)
{
    if (_count <= 0) {
        return;
    }
    const int helpers = std::min(pool()->maxThreadCount(), _count / std::max(1, _least) - 1);
    if (g_alone || helpers < 1) {
        _work(0, _count);
        return;
    }
    // Compartido: un hilo que llega tarde encuentra todo hecho y se va, aunque quien llamó ya no esté.
    auto job = std::make_shared<Job>();
    job->work = _work;
    job->count = _count;
    // Muchos más tramos que hilos: unos núcleos son lentos y otros están ocupados, y quien llama espera al último tramo. Con
    // dos por hilo, esa espera era un tercio de cada cuadro del corcho (23-dic).
    const int parts = helpers * 5 + 1;
    job->size = std::max(_least, (_count + parts - 1) / parts);
    job->parts = (_count + job->size - 1) / job->size;
    for (int i = 0; i < helpers; ++i) {
        pool()->start([job] { job->help(); });
    }
    job->help();
    job->done.acquire(job->parts);
}

void Parallel::setAlone(bool _alone)
{
    g_alone = _alone;
}
