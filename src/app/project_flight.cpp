#include "project_flight.h"

#include "storage/cloud.h"
#include "theme/glass.h"
#include "theme/scratch.h"
#include "theme/motion.h"
#include "theme/parallel.h"
#include "theme/theme.h"

#include <QCoreApplication>
#include <QPointer>
#include <QThreadPool>

#include <QElapsedTimer>
#include <QEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTransform>

#include <algorithm>
#include <cmath>

namespace {

constexpr double kInset = 0.035; // lo que la hoja deja ver del cartón a su alrededor
const QColor kPaper(0xFD, 0xFB, 0xD4);

double ramp(double _a, double _b, double _x)
{
    const double t = std::clamp((_x - _a) / (_b - _a), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

/** _size metido en _in, sin deformarse. */
QRectF fitted(const QSizeF& _size, const QRectF& _in)
{
    const QSizeF size = _size.scaled(_in.size(), Qt::KeepAspectRatio);
    return QRectF(_in.center() - QPointF(size.width() / 2, size.height() / 2), size);
}

/** Si la carpeta lleva este rato (en segundos) esperando arriba, se cambia por una nítida. */
constexpr double kLongWait = 1.0;

/** Lo que se le da al retrato en cada cuadro, en milisegundos: con lo que cuesta pintar la carpeta, cabe en 16,7. */
constexpr int kPhotoTime = 4;

QRectF grown(const QRectF& _r, double _part)
{
    return _r.adjusted(-_r.width() * _part, -_r.height() * _part, _r.width() * _part, _r.height() * _part);
}

/** El color del cartón: un pedazo junto al lomo, donde no hay foto, tarjeta ni letras. */
QColor cardboardOf(const QPixmap& _look, const QRectF& _part)
{
    const QRectF clean(_part.x() + _part.width() * 0.09, _part.y() + _part.height() * 0.5, _part.width() * 0.08, _part.height() * 0.2);
    const QColor c = _look.copy(clean.toRect()).toImage().scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).pixelColor(0, 0);
    return QColor(c.red(), c.green(), c.blue());
}

} // namespace

ProjectFlight::ProjectFlight(QWidget* _host, const QPixmap& _scene)
    : QWidget(_host)
    , m_scene(_scene)
    , m_ticker(new Ticker(this, [this](double _dt) { step(_dt); }))
{
    setObjectName("pasoDeProyecto");
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::NoFocus);
    setGeometry(_host->rect());
    _host->installEventFilter(this);
    show();
    raise();
}

void ProjectFlight::setFolder(const QPixmap& _look, const QRectF& _at, const QRectF& _body)
{
    m_folder = _look;
    m_folder.setDevicePixelRatio(1);
    if (m_folder.isNull() || _body.isEmpty()) {
        m_folder = {};
        return;
    }
    m_home = _body;
    m_margins = QRectF((_at.x() - _body.x()) / _body.width(), (_at.y() - _body.y()) / _body.height(),
                       _at.width() / _body.width(), _at.height() / _body.height());
    const QSizeF pixels(m_folder.size());
    m_inside = cardboardOf(m_folder, QRectF(-m_margins.x() / m_margins.width() * pixels.width(), -m_margins.y() / m_margins.height() * pixels.height(),
                                         pixels.width() / m_margins.width(), pixels.height() / m_margins.height()));
    place(_body);
    update();
}

QRectF ProjectFlight::body() const
{
    return QRectF(m_x.value - m_w.value / 2, m_y.value - m_h.value / 2, m_w.value, m_h.value);
}

void ProjectFlight::aim(const QRectF& _body)
{
    m_x.target = _body.center().x();
    m_y.target = _body.center().y();
    m_w.target = _body.width();
    m_h.target = _body.height();
}

void ProjectFlight::place(const QRectF& _body)
{
    m_x.jump(_body.center().x());
    m_y.jump(_body.center().y());
    m_w.jump(_body.width());
    m_h.jump(_body.height());
}

void ProjectFlight::go(Phase _phase)
{
    m_phase = _phase;
    m_time = 0;
    if (m_ticker->state() != QAbstractAnimation::Running) {
        m_ticker->start();
    }
    update();
}

void ProjectFlight::lift(const std::function<void()>& _then)
{
    if (m_folder.isNull()) {
        _then();
        return;
    }
    m_then = _then;
    // Se despega y crece antes de llegar: de lado y de alto no van al mismo ritmo, y el camino sale en arco.
    m_x.response = 0.40;
    m_y.response = 0.46;
    m_w.response = m_h.response = 0.44;
    m_x.damping = m_y.damping = 0.9;
    m_w.damping = m_h.damping = 0.86;
    const QRectF whole(rect());
    aim(fitted(m_home.size(), QRectF(whole.width() * 0.2, whole.height() * 0.13, whole.width() * 0.6, whole.height() * 0.74)));
    go(Phase::Lift);
}

void ProjectFlight::openInto(const QPixmap& _scene, const QRectF& _page)
{
    m_next = _scene;
    m_page = _page;
    m_hasPage = !m_folder.isNull() && !_page.isEmpty();
    m_x.response = m_y.response = 0.46;
    m_w.response = m_h.response = 0.50;
    m_x.damping = m_y.damping = m_w.damping = m_h.damping = 1;
    m_mix.response = 0.34;
    m_cover.response = 0.62;
    m_paper.response = 0.42;
    if (m_hasPage) {
        aim(_page);
        m_cover.target = 1;
    } else {
        m_mix.target = 1;
        if (!m_folder.isNull()) {
            aim(grown(body(), 0.12));
        }
    }
    go(Phase::Open);
}

void ProjectFlight::openInto(QWidget* _next, const std::function<QRectF()>& _page)
{
    m_subject = _next;
    m_subjectPage = _page;
    m_photo = QPixmap(_next->size() * _next->devicePixelRatioF());
    m_photo.setDevicePixelRatio(_next->devicePixelRatioF());
    m_photo.fill(Qt::transparent);
    m_photoRow = 0;
    if (m_ticker->state() != QAbstractAnimation::Running) {
        m_ticker->start();
    }
}

bool ProjectFlight::photograph()
{
    if (!m_subject) {
        return true;
    }
    QElapsedTimer clock;
    clock.start();
    if (m_photoRow == 0) {
        m_glassParts = GlassSkin::areas(m_subject);
    }
    const int height = m_subject->height(), strip = std::max(40, height / 10);
    while (m_photoRow < height && clock.elapsed() < kPhotoTime) {
        const QRect part(0, m_photoRow, m_subject->width(), std::min(strip, height - m_photoRow));
        // Lo que tiene vidrio encima, no: a medias, el vidrio difumina en la costura lo último que tuvo debajo (el corcho de
        // antes), y salían rayas naranjas bajo los iconos de la cápsula (el autor, 23-dic).
        QRegion rest(part);
        for (const QRect& glass : std::as_const(m_glassParts)) {
            rest -= glass;
        }
        if (!rest.isEmpty()) {
            m_subject->render(&m_photo, rest.boundingRect().topLeft(), rest);
        }
        m_photoRow += part.height();
    }
    // Y cada vidrio, entero de una vez.
    while (m_photoRow >= height && !m_glassParts.isEmpty() && clock.elapsed() < kPhotoTime) {
        const QRect part = m_glassParts.takeFirst();
        m_subject->render(&m_photo, part.topLeft(), part);
    }
    return m_photoRow >= height && m_glassParts.isEmpty();
}

void ProjectFlight::closeInto(const QPixmap& _scene, const QRectF& _page)
{
    m_next = _scene;
    m_page = _page;
    m_hasPage = !m_folder.isNull() && !_page.isEmpty();
    m_x.response = 0.50;
    m_y.response = 0.46;
    m_w.response = m_h.response = 0.46;
    m_x.damping = m_y.damping = m_w.damping = m_h.damping = 0.94;
    m_mix.response = 0.36;
    m_cover.response = 0.44;
    m_paper.response = 0.30;
    if (m_hasPage) {
        place(_page);
        // La hoja se va de su lugar: ahí ya se ve el tapete, no la misma hoja otra vez.
        m_leaving = m_scene;
        const QRectF hole = _page & QRectF(rect());
        const qreal ratio = _scene.devicePixelRatio();
        QPainter p(&m_scene);
        p.drawPixmap(hole, _scene, QRectF(hole.topLeft() * ratio, hole.size() * ratio));
        p.end();
        m_cover.jump(1);
        m_paper.jump(1);
        m_paper.target = 0;
        aim(m_home);
    } else if (!m_folder.isNull()) {
        place(grown(m_home, 0.12));
        aim(m_home);
    }
    m_mix.target = 1;
    setAttribute(Qt::WA_TransparentForMouseEvents); // ya se puede picar otra carpeta
    go(Phase::Close);
}

void ProjectFlight::setSharper(qreal _cm, const std::function<QImage(qreal)>& _draw)
{
    m_cm = _cm;
    m_draw = _cm > 0 ? _draw : nullptr;
}

void ProjectFlight::sharpen()
{
    const auto draw = std::exchange(m_draw, nullptr); // una vez
    // Con algo de sobra: se sigue acercando.
    const qreal scale = m_w.target * 1.08 * devicePixelRatioF() / m_cm;
    if (m_folder.width() / (m_margins.width() * m_cm) > scale * 0.85) {
        m_sharpMix = 1; // la que hay ya alcanza
        return;
    }
    Cloud::pool()->start([self = QPointer<ProjectFlight>(this), draw, scale] {
        QImage look = draw(scale);
        QMetaObject::invokeMethod(qApp, [self, look = std::move(look)]() mutable {
            if (self && !look.isNull() && self->m_phase == Phase::Lift) {
                look.setDevicePixelRatio(1);
                self->m_sharp = QPixmap::fromImage(std::move(look));
                self->m_sharpMix = 0;
            }
        }, Qt::QueuedConnection);
    }, 20);
}

void ProjectFlight::setNote(const QString& _note)
{
    if (m_note != _note) {
        m_note = _note;
        update();
    }
}

void ProjectFlight::cancel()
{
    m_then = nullptr;
    m_subject = nullptr;
    m_subjectPage = nullptr;
    aim(m_home);
    m_cover.target = m_paper.target = m_mix.target = 0;
    go(Phase::Cancel);
}

void ProjectFlight::step(double _dt)
{
    m_time += _dt;
    if (m_phase == Phase::Lift && m_time > 0.42) {
        // Mientras el proyecto se prepara, no se detiene: se sigue acercando muy despacio.
        m_w.target += m_w.target * 0.022 * _dt;
        m_h.target += m_h.target * 0.022 * _dt;
        if (m_time > kLongWait && m_draw) {
            sharpen();
        }
    }
    if (!m_sharp.isNull()) {
        m_sharpMix = std::min(1.0, m_sharpMix + _dt / 0.3);
        if (m_sharpMix >= 1) {
            m_folder = std::exchange(m_sharp, {});
        }
    }
    for (Spring* s : { &m_x, &m_y, &m_w, &m_h, &m_cover, &m_paper, &m_mix }) {
        s->step(_dt);
    }
    // Se inclina hacia donde va, como algo que se lleva en la mano, y se endereza al llegar.
    const bool flying = m_phase == Phase::Lift || m_phase == Phase::Cancel || (m_phase == Phase::Close && m_paper.value < 0.4);
    m_tilt.response = 0.30;
    m_tilt.target = flying ? std::clamp(m_x.velocity * 0.0016, -3.2, 3.2) : 0;
    m_tilt.step(_dt);

    if (m_phase == Phase::Open && m_hasPage) {
        if (m_cover.value > 0.16) {
            m_paper.target = 1; // la hoja sale cuando la tapa ya le dio lugar
        }
        if (m_paper.value > 0.5) {
            m_mix.target = 1; // y el escritorio llega cuando la hoja ya casi es el documento
        }
    }
    if (m_phase == Phase::Close && m_hasPage && m_paper.value < 0.55) {
        m_cover.target = 0;
    }
    update();

    if (m_subjectPage) {
        if (photograph()) {
            const auto page = std::exchange(m_subjectPage, nullptr);
            m_subject = nullptr;
            openInto(std::exchange(m_photo, {}), page());
        }
        return;
    }
    if (m_phase == Phase::Lift) {
        // Casi quieta: ahí se carga el proyecto, que ocupa a la ventana un momento.
        if (m_then && m_time > 0.3 && std::abs(m_w.target - m_w.value) < m_w.target * 0.012) {
            std::exchange(m_then, nullptr)();
        }
        return;
    }
    const bool there = m_folder.isNull()
        || (m_x.resting(0.3) && m_y.resting(0.3) && m_w.resting(0.4) && m_h.resting(0.4) && m_cover.resting(0.004) && m_paper.resting(0.004));
    if ((there && m_mix.resting(0.004) && std::abs(m_tilt.value) < 0.03) || m_time > 2) {
        finish();
    }
}

void ProjectFlight::finish()
{
    m_ticker->stop();
    hide();
    deleteLater();
}

bool ProjectFlight::eventFilter(QObject* _watched, QEvent* _event)
{
    if (_watched == parent() && _event->type() == QEvent::Resize) {
        finish(); // las fotos ya no miden lo que la ventana
    }
    return false;
}

void ProjectFlight::paintEvent(QPaintEvent* _event)
{
    paintFlight(_event);
    if (m_note.isEmpty()) {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(Theme::font(Theme::FontRole::Body1));
    const QSizeF text = painter.fontMetrics().size(Qt::TextSingleLine, m_note);
    QRectF pill(0, 0, std::min<qreal>(width() - 40, text.width() + 44), text.height() + 22);
    pill.moveCenter(QPointF(width() / 2.0, height() - 62));
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(18, 20, 24, 225));
    painter.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
    painter.setPen(QColor(244, 242, 232));
    painter.drawText(pill, Qt::AlignCenter, m_note);
}

void ProjectFlight::paintFlight(QPaintEvent* _event)
{
    // La hoja se estira hasta medir lo que la ventana y la tapa gira en perspectiva: en un solo núcleo eran 12 a 17 ms por
    // cuadro a 2×, y en una M1 no llegaba a 60 (23-dic). Por franjas, entre núcleos.
    const Looks looks { m_scene.toImage(), m_next.toImage(), m_leaving.toImage(), m_folder.toImage(), m_sharp.toImage() };
    const qreal ratio = devicePixelRatioF();
    const QSize size = (QSizeF(this->size()) * ratio).toSize();
    static Scratch scratch; // se reusa: pedir una ventana entera en cada cuadro también cuesta
    QImage& whole = scratch.at(size, QImage::Format_RGB32);
    uchar* const bits = whole.bits();
    const auto line = whole.bytesPerLine();
    const QRegion region = _event->region();
    Parallel::rows(size.height(), 96, [&](int _from, int _to) {
        QImage band(bits + _from * line, size.width(), _to - _from, line, QImage::Format_RGB32);
        band.setDevicePixelRatio(ratio);
        QPainter p(&band);
        p.translate(0, -_from / ratio);
        const int top = int(std::floor(_from / ratio)), bottom = int(std::ceil(_to / ratio));
        paintLayers(p, region & QRect(0, top, width(), bottom - top), looks);
    });
    QImage shown(bits, size.width(), size.height(), line, QImage::Format_RGB32);
    shown.setDevicePixelRatio(ratio);
    QPainter painter(this);
    painter.setRenderHint(Motion::kExactCopy);
    painter.drawImage(QPointF(), shown);
}

void ProjectFlight::paintLayers(QPainter& painter, const QRegion& _region, const Looks& _looks) const
{
    painter.setRenderHint(Motion::kExactCopy);
    const QRectF board = body();
    const double open = std::clamp(m_cover.value, 0.0, 1.0);
    const double mix = std::clamp(m_mix.value, 0.0, 1.0);
    // La hoja va dentro del cartón y, conforme sale, lo cubre entero.
    const double out = std::clamp(m_paper.value, 0.0, 1.0);
    const QRectF paper = grown(board, -kInset * (1 - out));
    const bool showPaper = m_hasPage && open > 0.001;

    QRegion around = _region;
    if (showPaper) {
        around -= paper.toAlignedRect().adjusted(1, 1, -1, -1); // lo que la hoja tapa no se pinta dos veces
    }
    const auto scene = [&](const QImage& _picture) {
        const qreal ratio = _picture.devicePixelRatio();
        for (const QRect& part : around) {
            painter.drawImage(QRectF(part), _picture, QRectF(QPointF(part.topLeft()) * ratio, QSizeF(part.size()) * ratio));
        }
    };
    // La que llega, entera; encima, la que se va desvaneciéndose: nunca dos a medias.
    if (!_looks.next.isNull() && mix > 0) {
        scene(_looks.next);
    }
    if (mix < 1) {
        painter.setOpacity(1 - mix);
        scene(_looks.scene);
        painter.setOpacity(1);
    }
    if (_looks.folder.isNull()) {
        return;
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setRenderHint(QPainter::Antialiasing);
    if (std::abs(m_tilt.value) > 0.01) {
        painter.translate(board.center());
        painter.rotate(m_tilt.value);
        painter.translate(-board.center());
    }
    const QRectF look(board.x() + m_margins.x() * board.width(), board.y() + m_margins.y() * board.height(),
                      m_margins.width() * board.width(), m_margins.height() * board.height());
    if (!m_hasPage || open <= 0.001) {
        painter.setOpacity(m_hasPage || m_phase == Phase::Lift || m_phase == Phase::Cancel || m_phase == Phase::Still ? 1
                               : m_phase == Phase::Open                                                               ? 1 - mix
                                                                                                                      : mix);
        painter.drawImage(look, _looks.folder, QRectF(_looks.folder.rect()));
        if (!_looks.sharp.isNull()) {
            painter.setOpacity(painter.opacity() * m_sharpMix);
            painter.drawImage(look, _looks.sharp, QRectF(_looks.sharp.rect()));
        }
        return;
    }

    // La sombra y el cartón de atrás; se van con la hoja afuera.
    const double back = (1 - ramp(0.7, 1, out)) * ramp(0.01, 0.2, open);
    if (back > 0) {
        painter.setPen(Qt::NoPen);
        for (int i = 4; i >= 1; --i) {
            const double g = i * board.width() * 0.006;
            painter.setBrush(QColor(0, 0, 0, int(20 * back)));
            painter.drawRoundedRect(board.adjusted(-g, -g * 0.5, g, g * 1.4), g + 4, g + 4);
        }
        QColor cardboard = m_inside.darker(118);
        cardboard.setAlphaF(float(back));
        painter.setBrush(cardboard);
        painter.drawRoundedRect(board, 5, 5);
    }

    // La hoja: del documento que llega (o del que se va), justo lo que de ella se ve en la ventana.
    const QImage& picture = m_phase == Phase::Close ? _looks.leaving : _looks.next;
    const QRectF seen = m_page & QRectF(rect());
    painter.fillRect(paper, kPaper);
    if (!seen.isEmpty() && !picture.isNull()) {
        const qreal ratio = picture.devicePixelRatio();
        const double sx = paper.width() / m_page.width(), sy = paper.height() / m_page.height();
        const QRectF to(paper.x() + (seen.x() - m_page.x()) * sx, paper.y() + (seen.y() - m_page.y()) * sy, seen.width() * sx, seen.height() * sy);
        painter.drawImage(to, picture, QRectF(seen.topLeft() * ratio, seen.size() * ratio));
    }

    // La tapa, que gira sobre su orilla izquierda vista de frente.
    const double turn = open * 168 * M_PI / 180;
    const double fade = 1 - ramp(0.55, 0.95, open);
    if (fade <= 0) {
        return;
    }
    const double far = board.width() * 2.6;
    const double middle = board.center().y();
    const auto turned = [&](QPointF _p) {
        const double along = _p.x() - board.left();
        const double near = far / (far - along * std::sin(turn));
        return QPointF(board.left() + along * std::cos(turn) * near, middle + (_p.y() - middle) * near);
    };
    const auto quad = [&](const QRectF& _r) {
        return QPolygonF({ turned(_r.topLeft()), turned(_r.topRight()), turned(_r.bottomRight()), turned(_r.bottomLeft()) });
    };
    // Lo que la tapa le quita de luz a la hoja, junto a la bisagra.
    const double shade = std::sin(std::min(turn, M_PI)) * fade * 0.34;
    QLinearGradient dark(board.left(), 0, board.left() + board.width() * 0.7, 0);
    dark.setColorAt(0, QColor(0, 0, 0, int(255 * shade)));
    dark.setColorAt(1, QColor(0, 0, 0, 0));
    painter.fillRect(paper, dark);

    painter.setOpacity(fade);
    if (turn < M_PI / 2) {
        QTransform transform;
        const QRectF pixels(_looks.folder.rect());
        if (QTransform::quadToQuad(QPolygonF({ pixels.topLeft(), pixels.topRight(), pixels.bottomRight(), pixels.bottomLeft() }), quad(look), transform)) {
            painter.save();
            painter.setTransform(transform, true);
            // En perspectiva, suavizar cuesta el triple por punto (17 ms a 2×) y dura un parpadeo: sin suavizar.
            painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
            painter.drawImage(0, 0, _looks.folder);
            painter.restore();
        }
    } else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_inside.darker(int(108 + 30 * std::sin(turn))));
        painter.drawPolygon(quad(board));
    }
}
