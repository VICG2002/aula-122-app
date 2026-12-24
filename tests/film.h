#pragma once

#include <QApplication>
#include <QBackingStore>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QWidget>
#include <QtTest>
#include <qpa/qplatformbackingstore.h>

#include <algorithm>
#include <vector>

/**
 * Filma una ventana: mira cada cuadro justo después de que Qt lo pinta (lo que de verdad queda en
 * pantalla, no un repintado aparte) y mide cuánto trabajo costó.
 *
 *  - Trabajo por cuadro: todo lo que hizo el hilo principal desde el cuadro anterior, sin contar la
 *    espera. Si pasa de 16,7 ms, ese cuadro llega tarde a 60 por segundo. Una pausa larga cierra la cuenta: con la
 *    ventana quieta, preparar cosas de a poco no detiene a nadie y antes se sumaba como un solo cuadro de 46 ms (23-dic).
 *  - Destello: una mancha que cambia y al cuadro siguiente vuelve a como estaba. Un punto suelto no
 *    cuenta: la letra de una hoja que se recorre pasa por un lugar y lo deja como estaba.
 *  - Salto: un pedazo grande que cambia de golpe, sin fundido.
 */
class Film
{
public:
    struct Shot {
        qreal at = 0; //!< ms desde que empezó la toma
        qreal work = 0; //!< ms de trabajo de ese cuadro
        QImage look; //!< a un cuarto de la medida
        QImage piece; //!< AULA_PIEZA=<objectName>: esa pieza, a su tamaño (lo que a un cuarto no se ve)
    };
    struct Result {
        QString name;
        std::vector<Shot> shots;
        qreal median = 0, p95 = 0, worst = 0;
        qreal moving = 0; //!< el peor, sin contar los dos primeros cuadros
        int late = 0;
        int late120 = 0; //!< no alcanza a una pantalla de 120 (8,3 ms)
        qreal blink = 0; //!< la mayor parte de la ventana que destelló en un cuadro (0 a 1)
        int blinkAt = -1;
        qreal jump = 0; //!< la mayor parte que cambió de golpe
        int jumpAt = -1;
    };

    static Film& instance()
    {
        static Film film;
        return film;
    }

    /** Desde aquí se anota; _pictures: también se guarda cómo se ve cada cuadro. */
    void start(QWidget* _window, bool _pictures)
    {
        m_window = _window;
        m_pictures = _pictures;
        m_shots.clear();
        m_busy = 0;
        m_ended = 0;
        m_clock.start();
        if (_pictures) {
            m_shots.push_back({ 0, 0, look(), piece() });
        }
        m_rolling = true;
    }
    std::vector<Shot> stop()
    {
        m_rolling = false;
        return std::move(m_shots);
    }

    /** Lo llama la aplicación por cada evento de afuera. */
    void took(qreal _ms)
    {
        m_busy += m_rolling ? _ms : 0;
        m_ended = now();
    }
    /** Empieza un evento de afuera. Si la ventana estuvo libre más de lo que Qt espera para pintar (5 ms), un cuadro
     *  pendiente ya habría salido: lo de antes no lo retrasa. */
    void begins()
    {
        if (m_rolling && m_busy > 0 && now() - m_ended > 8) {
            m_busy = 0;
        }
    }
    bool rolling() const { return m_rolling; }
    qreal now() const { return m_clock.nsecsElapsed() / 1e6; }
    QWidget* window() const { return m_window; }
    /** Se acaba de pintar un cuadro. Da los ms que tomó retratarlo (no son trabajo de la app). */
    qreal painted(qreal _soFar)
    {
        QElapsedTimer own;
        own.start();
        Shot shot { m_clock.nsecsElapsed() / 1e6, m_busy + _soFar, {}, {} };
        m_busy = -_soFar;
        if (m_pictures) {
            shot.look = look();
            shot.piece = piece();
        }
        m_shots.push_back(std::move(shot));
        const qreal mine = own.nsecsElapsed() / 1e6;
        m_busy -= mine;
        return mine;
    }

    static Result judge(const QString& _name, const std::vector<Shot>& _times, const std::vector<Shot>& _pictures)
    {
        Result r;
        r.name = _name;
        std::vector<qreal> work;
        for (const auto& shot : _times) {
            work.push_back(shot.work);
            r.moving = work.size() > 2 ? std::max(r.moving, shot.work) : 0;
            r.late += shot.work > 16.7;
            r.late120 += shot.work > 8.3;
            if (shot.work > 12 && qEnvironmentVariableIsSet("AULA_CUADROS")) { // qué cuadros costaron, y cuándo
                qInfo().noquote() << QStringLiteral("   caro: cuadro %1, a los %2 ms: %3 ms").arg(work.size() - 1).arg(shot.at, 0, 'f', 0).arg(shot.work, 0, 'f', 0);
            }
        }
        if (!work.empty()) {
            std::sort(work.begin(), work.end());
            r.median = work[work.size() / 2];
            r.p95 = work[std::min(work.size() - 1, work.size() * 95 / 100)];
            r.worst = work.back();
        }
        r.shots = _pictures;
        std::vector<QImage> cells;
        for (const auto& shot : _pictures) {
            cells.push_back(shot.look.scaled(shot.look.width() / 6, shot.look.height() / 6, Qt::IgnoreAspectRatio,
                                             Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32));
        }
        const auto far = [](QRgb _a, QRgb _b) {
            return std::max({ std::abs(qRed(_a) - qRed(_b)), std::abs(qGreen(_a) - qGreen(_b)), std::abs(qBlue(_a) - qBlue(_b)) });
        };
        for (size_t i = 1; i < cells.size(); ++i) {
            if (cells[i].size() != cells[i - 1].size()) {
                continue;
            }
            int blinks = 0, jumps = 0;
            const int wide = cells[i].width(), high = cells[i].height(), all = wide * high;
            std::vector<char> back(size_t(all), 0);
            for (int y = 0; y < cells[i].height(); ++y) {
                const auto a = reinterpret_cast<const QRgb*>(cells[i - 1].constScanLine(y));
                const auto b = reinterpret_cast<const QRgb*>(cells[i].constScanLine(y));
                for (int x = 0; x < cells[i].width(); ++x) {
                    const int in = far(a[x], b[x]);
                    jumps += in > 36;
                    if (in < 10) {
                        continue;
                    }
                    // Vuelve a lo de antes en uno, dos o tres cuadros.
                    for (size_t k = i + 1; k < std::min(cells.size(), i + 4); ++k) {
                        const QRgb c = cells[k].pixel(x, y);
                        if (far(b[x], c) >= 10 && far(a[x], c) < in * 0.35) {
                            back[size_t(y * wide + x)] = 1;
                            break;
                        }
                    }
                }
            }
            for (int y = 1; y < high - 1; ++y) {
                for (int x = 1; x < wide - 1; ++x) {
                    int near = 0;
                    for (int k = 0; k < 9; ++k) {
                        near += back[size_t((y + k / 3 - 1) * wide + x + k % 3 - 1)];
                    }
                    blinks += near >= 8;
                }
            }
            if (qreal(blinks) / all > r.blink) {
                r.blink = qreal(blinks) / all;
                r.blinkAt = int(i);
            }
            if (qreal(jumps) / all > r.jump) {
                r.jump = qreal(jumps) / all;
                r.jumpAt = int(i);
            }
        }
        return r;
    }

    /** Una tira con los cuadros, para verlos. */
    static void save(const Result& _r, const QString& _folder)
    {
        if (_r.shots.empty()) {
            return;
        }
        const QSize one = _r.shots.front().look.size() * 0.75;
        const int columns = 6, n = std::min<int>(48, int(_r.shots.size()));
        QImage sheet(columns * (one.width() + 6), ((n + columns - 1) / columns) * (one.height() + 6), QImage::Format_RGB32);
        sheet.fill(Qt::black);
        QPainter p(&sheet);
        for (int i = 0; i < n; ++i) {
            const QPoint at((i % columns) * (one.width() + 6), (i / columns) * (one.height() + 6));
            p.drawImage(QRect(at, one), _r.shots[size_t(i)].look);
            p.setPen(i == _r.blinkAt ? Qt::red : i == _r.jumpAt ? Qt::yellow : Qt::green);
            p.drawText(at + QPoint(6, 14), QStringLiteral("%1 · %2 ms").arg(i).arg(_r.shots[size_t(i)].at, 0, 'f', 0));
        }
        p.end();
        QDir().mkpath(_folder);
        sheet.save(_folder + '/' + QString(_r.name).replace(' ', '-').replace('/', '-') + ".png");
        QSize most;
        for (const auto& shot : _r.shots) {
            most = most.expandedTo(shot.piece.size());
        }
        if (!most.isEmpty()) {
            QImage pieces((most.width() + 6) * int(_r.shots.size()), most.height() + 20, QImage::Format_RGB32);
            pieces.fill(Qt::black);
            QPainter q(&pieces);
            q.setPen(Qt::green);
            for (int i = 0; i < int(_r.shots.size()); ++i) {
                q.drawImage(i * (most.width() + 6), 20, _r.shots[size_t(i)].piece);
                q.drawText(i * (most.width() + 6) + 4, 14, QStringLiteral("%1·%2").arg(i).arg(_r.shots[size_t(i)].at, 0, 'f', 0));
            }
            q.end();
            pieces.save(_folder + '/' + QString(_r.name).replace(' ', '-').replace('/', '-') + "-pieza.png");
        }
    }

private:
    QImage piece() const
    {
        static const QString name = qEnvironmentVariable("AULA_PIEZA");
        auto store = m_window && !name.isEmpty() ? m_window->backingStore() : nullptr;
        const auto widget = store && store->handle() ? m_window->findChild<QWidget*>(name) : nullptr;
        if (!widget || !widget->isVisible()) {
            return {};
        }
        const QImage full = store->handle()->toImage();
        const qreal ratio = qreal(full.width()) / m_window->width();
        const QRect at(widget->mapTo(m_window, QPoint(-14, -14)), widget->size() + QSize(28, 28));
        return full.copy(QRectF(QPointF(at.topLeft()) * ratio, QSizeF(at.size()) * ratio).toRect());
    }
    QImage look() const
    {
        auto store = m_window ? m_window->backingStore() : nullptr;
        if (!store || !store->handle()) {
            return {};
        }
        const QImage full = store->handle()->toImage();
        const int step = std::max(1, qRound(full.width() / 720.0));
        const int w = full.width() / step, h = full.height() / step;
        QImage small(w, h, QImage::Format_RGB32);
        for (int y = 0; y < h; ++y) {
            auto out = reinterpret_cast<QRgb*>(small.scanLine(y));
            for (int x = 0; x < w; ++x) {
                int r = 0, g = 0, b = 0;
                for (int j = 0; j < step; ++j) {
                    const auto in = reinterpret_cast<const QRgb*>(full.constScanLine(y * step + j)) + x * step;
                    for (int i = 0; i < step; ++i) {
                        r += qRed(in[i]);
                        g += qGreen(in[i]);
                        b += qBlue(in[i]);
                    }
                }
                const int n = step * step;
                out[x] = qRgb(r / n, g / n, b / n);
            }
        }
        return small;
    }

    QPointer<QWidget> m_window;
    bool m_pictures = false;
    bool m_rolling = false;
    qreal m_busy = 0;
    qreal m_ended = 0; //!< cuándo terminó el último evento
    QElapsedTimer m_clock;
    std::vector<Shot> m_shots;
};

/** La aplicación de las pruebas: le cuenta a Film cada evento y cada cuadro. */
class FilmApplication : public QApplication
{
public:
    using QApplication::QApplication;
    bool notify(QObject* _receiver, QEvent* _event) override
    {
        auto& film = Film::instance();
        // Lo que pasa en otro hilo no detiene la ventana: el vigilante de archivos espera a macOS 160 ms y salía como tirón (23-dic).
        if (QThread::currentThread() != thread() || !film.rolling()) {
            return QApplication::notify(_receiver, _event);
        }
        const bool frame = _event->type() == QEvent::UpdateRequest && _receiver == film.window();
        if (m_depth == 0) {
            film.begins();
            m_outer.start();
            m_shooting = 0;
        }
        ++m_depth;
        // Con AULA_CUADROS también dice quién tardó (el nombre se toma antes: puede borrarse a sí mismo).
        static const bool tell = qEnvironmentVariableIsSet("AULA_CUADROS");
        QElapsedTimer own;
        QString who;
        if (tell) {
            own.start();
            who = QStringLiteral("%1 «%2», evento %3").arg(_receiver->metaObject()->className(), _receiver->objectName()).arg(_event->type());
            if (const auto timer = qobject_cast<QTimer*>(_receiver)) {
                who += QStringLiteral(", cada %1 ms").arg(timer->interval());
            }
            for (auto up = _receiver->parent(); up; up = up->parent()) {
                who += QStringLiteral(" < %1").arg(up->metaObject()->className());
            }
        }
        const bool done = QApplication::notify(_receiver, _event);
        if (tell && own.elapsed() > 9) {
            qInfo().noquote() << QStringLiteral("   tardó %1 ms, a los %4: %2 (nivel %3)").arg(own.elapsed()).arg(who).arg(m_depth).arg(film.now(), 0, 'f', 0);
        }
        if (frame && film.rolling()) {
            film.painted(m_outer.nsecsElapsed() / 1e6);
        }
        if (--m_depth == 0) {
            film.took(m_outer.nsecsElapsed() / 1e6);
        }
        return done;
    }

private:
    int m_depth = 0;
    qreal m_shooting = 0;
    QElapsedTimer m_outer;
};
