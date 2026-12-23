#include "turns.h"
#include "memory.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QMutex>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QWaitCondition>

#include <algorithm>
#include <map>
#include <vector>

struct Turns::Line::Data {
    Turn turn;
    int most;
    std::multimap<int, std::function<void()>, std::greater<>> waiting; // a igual prioridad, en orden de llegada
    int running = 0;
};

namespace {

using Turns::Turn;
using Data = Turns::Line::Data;

constexpr int kWhileMoving = 4;
constexpr int kKeptForSeen = 1; //!< en movimiento, siempre queda un lugar para lo que se ve
/** Preparar por adelantado: de dos en dos, y con poca memoria de uno en uno (dibujar una carpeta de cerca ocupa 100 MB). */
int quietAtOnce()
{
    static const int most = Memory::machine() < (qint64(12) << 30) ? 1 : 2;
    return most;
}
constexpr int kStillAfterMs = 120;
constexpr int kInARowMs = 60;

struct Office {
    QThreadPool threads; //!< aparte del de Qt: nadie más le hace cola, y Qt no lo espera al irse
    QMutex lock;
    QWaitCondition finished;
    std::vector<std::shared_ptr<Data>> lines;
    int running = 0, soon = 0, quiet = 0;
    int waited = 0; //!< cuántos esperan parados a que algo termine
    bool moving = false;
    bool closing = false;
};

void close();

Office& office()
{
    static Office* one = [] {
        // Con la app todavía en pie: lo que ya empezó usa letras e imágenes que Qt desarma al irse.
        if (qApp) {
            QObject::connect(qApp, &QCoreApplication::aboutToQuit, [] { close(); });
        }
        qAddPostRoutine([] { close(); }); // las pruebas se van sin `aboutToQuit`
        auto made = new Office; // nunca se borra: un hilo puede terminar cuando la app ya se va
        made->threads.setMaxThreadCount(std::max(2, QThread::idealThreadCount())); // cuántos trabajan lo dice `limit`
        return made;
    }();
    return *one;
}

/** Al salir: lo que no ha empezado se suelta y se espera a lo que sí. Ya no entra nada más. */
void close()
{
    std::vector<std::multimap<int, std::function<void()>, std::greater<>>> gone; // se borra sin el candado
    auto& o = office();
    QMutexLocker lock(&o.lock);
    o.closing = true;
    for (const auto& line : o.lines) {
        gone.emplace_back().swap(line->waiting);
    }
    while (o.running > 0) {
        o.finished.wait(&o.lock);
    }
    o.finished.wakeAll();
    lock.unlock();
}

int limit(const Office& _o)
{
    const int all = std::max(2, QThread::idealThreadCount() - 2);
    return _o.moving && _o.waited == 0 ? std::min(kWhileMoving, all) : all;
}

/** A quién le toca (con el candado puesto). */
std::shared_ptr<Data> next(const Office& _o)
{
    std::shared_ptr<Data> best;
    for (const auto& line : _o.lines) {
        if (line->waiting.empty() || (line->most > 0 && line->running >= line->most)) {
            continue;
        }
        if (line->turn == Turn::Quiet && (_o.quiet >= quietAtOnce() || (_o.moving && _o.waited == 0))) {
            continue;
        }
        if (line->turn == Turn::Soon && _o.moving && _o.waited == 0 && _o.soon >= kWhileMoving - kKeptForSeen) {
            continue;
        }
        // Entre iguales, a quien menos tiene andando: nadie acapara.
        if (!best || line->turn < best->turn || (line->turn == best->turn && line->running < best->running)) {
            best = line;
        }
    }
    return best;
}

void hand(Office& _o);

void run(const std::shared_ptr<Data>& _line, std::function<void()> _work)
{
    auto thread = QThread::currentThread();
    const auto as = _line->turn == Turn::Seen ? QThread::NormalPriority : _line->turn == Turn::Soon ? QThread::LowPriority : QThread::IdlePriority;
    if (thread->priority() != as) {
        thread->setPriority(as);
    }
    _work();
    _work = nullptr; // lo que guardaba se suelta antes de avisar que terminó
    auto& o = office();
    QMutexLocker lock(&o.lock);
    --o.running;
    --_line->running;
    o.soon -= _line->turn == Turn::Soon;
    o.quiet -= _line->turn == Turn::Quiet;
    hand(o);
    o.finished.wakeAll();
}

/** Reparte mientras haya lugar (con el candado puesto). */
void hand(Office& _o)
{
    while (_o.running < limit(_o)) {
        const auto line = next(_o);
        if (!line) {
            return;
        }
        auto first = line->waiting.begin();
        auto work = std::move(first->second);
        line->waiting.erase(first);
        ++_o.running;
        ++line->running;
        _o.soon += line->turn == Turn::Soon;
        _o.quiet += line->turn == Turn::Quiet;
        _o.threads.start([line, work = std::move(work)]() mutable { run(line, std::move(work)); });
    }
}

} // namespace

namespace Turns {

Line::Line(Turn _turn, int _most)
    : m_data(std::make_shared<Data>())
{
    m_data->turn = _turn;
    m_data->most = _most;
    auto& o = office();
    QMutexLocker lock(&o.lock);
    o.lines.push_back(m_data);
}

Line::~Line()
{
    clear();
    waitForDone();
    auto& o = office();
    QMutexLocker lock(&o.lock);
    o.lines.erase(std::remove(o.lines.begin(), o.lines.end(), m_data), o.lines.end());
}

void Line::start(std::function<void()> _work, int _priority)
{
    auto& o = office();
    QMutexLocker lock(&o.lock);
    if (o.closing) {
        return;
    }
    m_data->waiting.emplace(_priority, std::move(_work));
    hand(o);
}

void Line::clear()
{
    decltype(m_data->waiting) gone; // se borra sin el candado: puede soltar cosas grandes
    auto& o = office();
    QMutexLocker lock(&o.lock);
    gone.swap(m_data->waiting);
    lock.unlock();
}

bool Line::waitForDone(int _ms)
{
    auto& o = office();
    QMutexLocker lock(&o.lock);
    ++o.waited;
    hand(o);
    const QDeadlineTimer until(_ms);
    bool done = true;
    while (m_data->running > 0 || !m_data->waiting.empty()) {
        if (!o.finished.wait(&o.lock, until)) {
            done = m_data->running == 0 && m_data->waiting.empty();
            break;
        }
    }
    --o.waited;
    return done;
}

Line& line(Turn _turn)
{
    static Line* lines[] = { new Line(Turn::Seen), new Line(Turn::Soon), new Line(Turn::Quiet) }; // viven lo que la app
    return *lines[int(_turn)];
}

namespace {
QObject* mailbox()
{
    static QObject* one = [] {
        auto made = new QObject; // vive lo que la app
        made->moveToThread(qApp->thread());
        return made;
    }();
    return one;
}
} // namespace

void toScreen(std::function<void()> _work)
{
    if (qApp) {
        QMetaObject::invokeMethod(mailbox(), std::move(_work), Qt::QueuedConnection);
    }
}

void deliver()
{
    if (qApp) {
        QCoreApplication::sendPostedEvents(mailbox(), QEvent::MetaCall);
    }
}

void moving()
{
    if (!qApp || QThread::currentThread() != qApp->thread()) {
        return;
    }
    static QElapsedTimer last;
    const bool inARow = last.isValid() && last.elapsed() < kInARowMs;
    last.start();
    if (!inARow) {
        return;
    }
    static QTimer* still = [] {
        auto timer = new QTimer(qApp);
        timer->setSingleShot(true);
        QObject::connect(timer, &QTimer::timeout, timer, [] {
            auto& o = office();
            QMutexLocker lock(&o.lock);
            o.moving = false;
            hand(o);
        });
        return timer;
    }();
    still->start(kStillAfterMs);
    auto& o = office();
    QMutexLocker lock(&o.lock);
    o.moving = true;
}

bool yielding()
{
    auto& o = office();
    QMutexLocker lock(&o.lock);
    return o.moving;
}

} // namespace Turns
