#include "level_gallery.h"
#include "theme/turns.h"

#include "storage/cloud.h"
#include "app/preferences.h"
#include "folder_art.h"
#include "recent_projects.h"
#include "theme/theme.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPointer>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace {

constexpr int kColumns = 3;
constexpr int kCardWidth = 150;
constexpr int kLookHeight = 188; // el alto de la carpeta en su tarjeta
constexpr int kTextHeight = 88;

QString number(int _value)
{
    return QLocale(QLocale::Spanish, QLocale::Mexico).toString(_value);
}

/** Qué cambia en cada nivel. Solo se dice de los que ya se ven. */
QString describe(int _level)
{
    const QString texts[] = {
        LevelGallery::tr("Vacía, recién sacada del paquete."),
        LevelGallery::tr("Asoman las primeras hojas."),
        LevelGallery::tr("Se dobla una esquina y aparece una banderita."),
        LevelGallery::tr("Alguien dejó una taza de café encima."),
        LevelGallery::tr("Ya no cierra: pasador, cinta y desgarres."),
        LevelGallery::tr("Deshecha. No le cabe una hoja más."),
        LevelGallery::tr("Se muda a un binder nuevo."),
        LevelGallery::tr("Separadores, hojas de fuera y el primer remiendo."),
        LevelGallery::tr("El vinil se raja, la bisagra se abre y llega la cinta."),
        LevelGallery::tr("Reventado. Se sostiene a pura cinta de ducto."),
        LevelGallery::tr("Ya es un libro antiguo, cosido a mano."),
    };
    return texts[_level];
}

/** El candado, cerrado, de _size de alto y centrado en _at. */
void padlock(QPainter& _painter, const QPointF& _at, qreal _size, const QColor& _color, const QColor& _hole)
{
    _painter.save();
    _painter.translate(_at);
    _painter.scale(_size, _size);
    QPainterPath shackle(QPointF(-0.21, 0.02));
    shackle.lineTo(-0.21, -0.22);
    shackle.arcTo(QRectF(-0.21, -0.43, 0.42, 0.42), 180, -180);
    shackle.lineTo(0.21, 0.02);
    _painter.setBrush(Qt::NoBrush);
    _painter.setPen(QPen(_color, 0.105, Qt::SolidLine, Qt::FlatCap));
    _painter.drawPath(shackle);
    _painter.setPen(Qt::NoPen);
    _painter.setBrush(_color);
    _painter.drawRoundedRect(QRectF(-0.36, -0.03, 0.72, 0.53), 0.08, 0.08);
    _painter.setBrush(_hole);
    _painter.drawEllipse(QPointF(0, 0.18), 0.07, 0.07);
    _painter.drawRoundedRect(QRectF(-0.032, 0.18, 0.064, 0.18), 0.03, 0.03);
    _painter.restore();
}

/** Las jornadas de la tabla, en horas al día. Hasta 8: es el tope que da puntos. */
constexpr std::array kWorkdays { 1, 2, 4, 8 };

/** La carpeta de ejemplo de un nivel, dibujada en otro hilo con el mismo dibujo del tapete. */
void drawSample(int _level, qreal _scale, std::function<void(const QImage&)> _done)
{
    ProjectContents sample;
    sample.path = QStringLiteral("/prueba/uno"); // el azar del maltrato: siempre la misma carpeta
    sample.exists = true;
    sample.title = LevelGallery::tr("Nivel %1").arg(_level);
    sample.kind = LevelGallery::tr("Guion");
    sample.summary = describe(_level);
    sample.author = Preferences::authorName();
    sample.number = QStringLiteral("A122-%1").arg(_level, 2, 10, QLatin1Char('0'));
    sample.modified = QDateTime::currentDateTime();
    sample.record = _level;
    Turns::line(Turns::Turn::Seen).start([sample, _scale, done = std::move(_done)] {
        const auto body = FolderArt::bodyOf(sample);
        QImage look = FolderArt::paint(sample, body == FolderArt::Body::Folder ? FolderArt::colors().first().first
                                                                               : FolderArt::defaultColor(sample.path, body), _scale);
        QMetaObject::invokeMethod(qApp, [done, look = std::move(look)] { done(look); }, Qt::QueuedConnection);
    });
}

/** Una carpeta con candado: su pura silueta, centrada en _at. */
void lockedFolder(QPainter& _painter, int _level, const QPointF& _at, qreal _scale, qreal _lock, const QColor& _ink, const QColor& _shape)
{
    const QPainterPath outline = FolderArt::outline(FolderArt::bodyOf(_level));
    _painter.save();
    _painter.translate(_at);
    _painter.scale(_scale, _scale);
    _painter.translate(-outline.boundingRect().center());
    _painter.setPen(Qt::NoPen);
    _painter.setBrush(_shape);
    _painter.drawPath(outline);
    _painter.restore();
    padlock(_painter, _at, _lock, _ink, _shape);
}

} // namespace

/**
 * El camino al siguiente nivel (el autor, 23-dic): la carpeta de hoy, la barra y la silueta de la que sigue. De qué salen los
 * puntos, solo al posarse.
 */
class LevelProgress : public QWidget
{
public:
    LevelProgress()
    {
        setObjectName("progresoNivel");
        setFixedHeight(112);
        setAttribute(Qt::WA_Hover);
    }

    void setContents(const ProjectContents& _contents)
    {
        m_known = _contents.exists;
        m_share = _contents.progress();
        setProperty("avance", m_share);
        setToolTip(_contents.points.breakdown().join('\n'));
        if (const int level = _contents.level(); level != m_level) {
            m_level = level;
            m_look = {};
            QPointer<LevelProgress> self(this);
            drawSample(level, kScale * devicePixelRatioF(), [self, level](const QImage& _look) {
                if (self && self->m_level == level) {
                    self->m_look = _look;
                    self->update();
                }
            });
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (!m_known) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const auto& c = Theme::color();
        const QColor quiet = Theme::between(Theme::between(c.onSurface, c.surface), c.surface);
        const qreal middle = height() / 2.0;
        const bool last = m_level >= ProjectContents::kLevels;
        if (!m_look.isNull()) {
            const QRectF all = FolderArt::lookRect();
            const QPointF center = FolderArt::outline(FolderArt::bodyOf(m_level)).boundingRect().center();
            painter.drawImage(QRectF(QPointF(kSide / 2, middle) + (all.topLeft() - center) * kScale, all.size() * kScale), m_look);
        }
        if (!last) {
            lockedFolder(painter, m_level + 1, { width() - kSide / 2, middle }, kScale, 26, c.onSurface, quiet);
        }
        const QRectF bar(kSide + 10, middle - 6, width() - (last ? 1 : 2) * (kSide + 10), 12);
        painter.setPen(Qt::NoPen);
        painter.setBrush(quiet);
        painter.drawRoundedRect(bar, 6, 6);
        if (m_share > 0) {
            QPainterPath whole;
            whole.addRoundedRect(bar, 6, 6);
            painter.setClipPath(whole);
            painter.setBrush(c.accent);
            painter.drawRoundedRect(QRectF(bar.topLeft(), QSizeF(std::max(12.0, bar.width() * m_share), 12)), 6, 6);
        }
    }

private:
    static constexpr qreal kScale = 3.0; // píxeles por centímetro
    static constexpr qreal kSide = 92; // lo que ocupa cada carpeta
    int m_level = -1;
    qreal m_share = 0;
    bool m_known = false;
    QImage m_look;
};

/** Cuánto falta para cada nivel, en su tarjeta: un renglón por nivel, una columna por jornada (el autor, 23-dic). */
class TimesCard : public QWidget
{
public:
    TimesCard() { setObjectName("tiemposNivel"); }

    /** El primer renglón es el de los títulos. */
    void setRows(const QVector<QStringList>& _rows)
    {
        m_rows = _rows;
        setVisible(_rows.size() > 1);
        setFixedHeight(kTitleRow + kRow * std::max(0, int(_rows.size()) - 1) + 2 * kMargin);
        QStringList all;
        for (const auto& row : _rows) {
            all.append(row.join(", "));
        }
        setAccessibleName(all.join(". "));
        setProperty("renglones", all);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto& c = Theme::color();
        const QColor quiet = Theme::between(c.onSurface, c.surface);
        painter.setPen(Qt::NoPen);
        painter.setBrush(c.surface);
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 10, 10);
        QFont font = Theme::formFieldFont();
        qreal top = kMargin;
        for (int r = 0; r < m_rows.size(); ++r) {
            const qreal high = r == 0 ? kTitleRow : kRow;
            if (r > 0) {
                painter.fillRect(QRectF(kSide, top, width() - 2 * kSide, 1), Theme::between(quiet, c.surface));
            }
            const auto& row = m_rows.at(r);
            const qreal first = 72; // «Nivel 10»
            const qreal wide = (width() - 2 * kSide - first) / std::max(1, int(row.size()) - 1);
            for (int k = 0; k < row.size(); ++k) {
                font.setPixelSize(r == 0 ? 12 : 14);
                font.setWeight(r > 0 && k == 0 ? QFont::DemiBold : QFont::Normal);
                painter.setFont(font);
                painter.setPen(r == 0 ? quiet : c.onSurface);
                const QRectF cell = k == 0 ? QRectF(kSide, top, first, high) : QRectF(kSide + first + (k - 1) * wide, top, wide, high);
                painter.drawText(cell, (k == 0 ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter, row.at(k));
            }
            top += high;
        }
    }

private:
    static constexpr int kTitleRow = 32;
    static constexpr int kRow = 40;
    static constexpr int kMargin = 8;
    static constexpr int kSide = 18;
    QVector<QStringList> m_rows;
};

/** Un nivel: su carpeta (o su silueta con candado), su nombre y lo que pide. */
class LevelCard : public QWidget
{
public:
    explicit LevelCard(int _level)
        : m_level(_level)
    {
        setObjectName(QStringLiteral("nivel-%1").arg(_level));
        setFixedHeight(kLookHeight + kTextHeight);
        setMinimumWidth(kCardWidth);
        setProperty("bloqueado", true);
    }

    void setState(bool _unlocked, bool _reached)
    {
        m_reached = _reached;
        setProperty("bloqueado", !_unlocked);
        const QString needs = m_level == 0 ? tr("Menos de %1 puntos").arg(number(ProjectContents::needed(1)))
                                           : tr("Desde %1 puntos").arg(number(ProjectContents::needed(m_level)));
        setAccessibleName(tr("Nivel %1").arg(m_level) + ". " + needs + ". " + (_unlocked ? describe(m_level) : tr("Bloqueado")));
        if (_unlocked && m_look.isNull() && !m_asked) {
            m_asked = true;
            draw();
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const auto& c = Theme::color();
        const bool locked = property("bloqueado").toBool();
        painter.setPen(m_reached ? QPen(c.accent, 2) : QPen(Qt::NoPen));
        painter.setBrush(c.surface);
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 10, 10);

        const QRectF all = FolderArt::lookRect();
        const qreal scale = pixelsPerCm();
        const QPainterPath outline = FolderArt::outline(FolderArt::bodyOf(m_level));
        const QPointF middle = outline.boundingRect().center();
        const QPointF at(width() / 2.0, kLookHeight / 2.0 + 6);
        const QColor quiet = Theme::between(c.onSurface, c.surface);
        if (locked) {
            lockedFolder(painter, m_level, at, scale, 46, c.onSurface, Theme::between(quiet, c.surface));
        } else if (!m_look.isNull()) {
            painter.drawImage(QRectF(at + (all.topLeft() - middle) * scale, all.size() * scale), m_look);
        }

        QRectF text(12, kLookHeight + 8, width() - 24, 20);
        QFont name = Theme::formFieldFont();
        name.setPixelSize(14);
        name.setWeight(QFont::DemiBold);
        painter.setFont(name);
        painter.setPen(locked ? quiet : c.onSurface);
        painter.drawText(text, Qt::AlignHCenter | Qt::AlignVCenter, tr("Nivel %1").arg(m_level));
        QFont small = name;
        small.setPixelSize(12);
        small.setWeight(QFont::Normal);
        painter.setFont(small);
        painter.setPen(quiet);
        text = QRectF(12, text.bottom(), width() - 24, 17);
        painter.drawText(text, Qt::AlignHCenter | Qt::AlignVCenter,
                         m_level == 0 ? tr("Menos de %1").arg(number(ProjectContents::needed(1)))
                                      : tr("Desde %1").arg(number(ProjectContents::needed(m_level))));
        if (!locked) {
            painter.setPen(c.onSurface);
            painter.drawText(QRectF(10, text.bottom() + 1, width() - 20, 34), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                             describe(m_level));
        }
    }

private:
    static QString tr(const char* _text) { return LevelGallery::tr(_text); }
    static qreal pixelsPerCm() { return (kLookHeight - 20) / FolderArt::kHeightCm; }

    void draw()
    {
        QPointer<LevelCard> self(this);
        drawSample(m_level, pixelsPerCm() * devicePixelRatioF(), [self](const QImage& _look) {
            if (self) {
                self->m_look = _look;
                self->update();
            }
        });
    }

    int m_level = 0;
    bool m_reached = false;
    bool m_asked = false;
    QImage m_look;
};

LevelGallery::LevelGallery(QWidget* _parent)
    : QWidget(_parent)
    , m_progress(new QLabel)
{
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->setSpacing(Theme::px16);
    auto intro = new QLabel(tr("Cada proyecto es una carpeta que sube de nivel con el trabajo. Dan puntos el texto nuevo (copiar "
                               "no cuenta), los documentos, las fichas, el corcho y el tiempo que le dedicas. Ninguna carpeta "
                               "retrocede. Las que tienen candado se descubren al llegar."));
    intro->setObjectName("pista");
    intro->setWordWrap(true);
    layout->addWidget(intro);
    m_choice = new QComboBox;
    m_choice->setObjectName("proyectoNivel");
    m_choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_choice->setMinimumContentsLength(24);
    m_choice->setAccessibleName(tr("De qué proyecto"));
    connect(m_choice, &QComboBox::activated, this, &LevelGallery::choose);
    layout->addWidget(m_choice, 0, Qt::AlignLeft);
    m_bar = new LevelProgress;
    layout->addWidget(m_bar);
    m_progress->setObjectName("nombre");
    m_progress->setWordWrap(true);
    m_progress->setMinimumHeight(m_progress->fontMetrics().lineSpacing() * 2 + 6); // se llena al leer los proyectos: no empuja
    layout->addWidget(m_progress);
    m_grid = new QGridLayout;
    m_grid->setSpacing(Theme::px12);
    for (int level = 0; level <= ProjectContents::kLevels; ++level) {
        auto card = new LevelCard(level);
        card->setState(level <= Preferences::folderLevel(), false);
        m_cards.append(card);
    }
    layout->addLayout(m_grid);

    layout->addSpacing(Theme::px16);
    m_timesTitle = new QLabel(tr("Cuánto falta para cada nivel"));
    m_timesTitle->setObjectName("nombre");
    m_timesTitle->setWordWrap(true);
    layout->addWidget(m_timesTitle);
    m_times = new TimesCard;
    layout->addWidget(m_times);
    auto note = new QLabel(tr("Es una idea, no un plazo: supone 5 días a la semana y una hoja nueva de guion por hora, una cuartilla de "
                              "prosa cada hora y media o una hoja de poema cada cuatro. Los fines de semana también dan puntos."));
    note->setObjectName("pista");
    note->setWordWrap(true);
    layout->addWidget(note);
    m_columns = kColumns;
    place();
    fillTimes({});
    readProjects();
}

void LevelGallery::place()
{
    for (int i = 0; i < m_cards.size(); ++i) {
        m_grid->addWidget(m_cards.at(i), i / m_columns, i % m_columns); // lo mueve si ya estaba
    }
}

void LevelGallery::setRoom(int _width)
{
    const int gap = m_grid->spacing();
    const int columns = std::clamp((_width + gap) / (kCardWidth + gap), 1, kColumns);
    if (columns != m_columns) {
        m_columns = columns;
        place();
    }
}

void LevelGallery::readProjects()
{
    QPointer<LevelGallery> self(this);
    Cloud::pool()->start([self, paths = RecentProjects::all()] {
        QVector<ProjectContents> projects;
        for (const QString& path : paths) {
            if (const auto one = ProjectContents::read(path, QString(), paths); one.exists) {
                one.keepRecord();
                projects.append(one);
            }
        }
        // El que va más adelante, primero.
        std::stable_sort(projects.begin(), projects.end(), [](const ProjectContents& _a, const ProjectContents& _b) {
            return std::pair(_a.level(), _a.points.total()) > std::pair(_b.level(), _b.points.total());
        });
        QMetaObject::invokeMethod(qApp, [self, projects] {
            if (self) {
                self->show(projects);
            }
        }, Qt::QueuedConnection);
    });
}

void LevelGallery::show(const QVector<ProjectContents>& _projects)
{
    m_projects = _projects;
    m_choice->clear();
    for (const auto& project : _projects) {
        m_choice->addItem(project.title);
    }
    m_choice->setEnabled(!_projects.isEmpty());
    if (!_projects.isEmpty()) {
        Preferences::noteFolderLevel(_projects.first().level());
    }
    choose(0);
}

void LevelGallery::choose(int _index)
{
    const ProjectContents project = m_projects.value(_index);
    const int level = project.level();
    for (int i = 0; i < m_cards.size(); ++i) {
        m_cards.at(i)->setState(i <= Preferences::folderLevel(), project.exists && i == level);
    }
    m_bar->setContents(project);
    fillTimes(project);
    if (!project.exists) {
        m_progress->setText(tr("Todavía no hay proyectos."));
        return;
    }
    const int points = project.points.total();
    m_progress->setText(level < ProjectContents::kLevels
                            ? tr("Nivel %1, con %2 puntos. Te faltan %3 para el nivel %4.")
                                  .arg(QString::number(level), number(points), number(ProjectContents::needed(level + 1) - points),
                                       QString::number(level + 1))
                            : tr("Nivel %1, con %2 puntos. No hay carpeta más alta.").arg(QString::number(level), number(points)));
}

QString LevelGallery::timeFor(int _points, int _hours)
{
    const int days = std::max(1, int(std::ceil(double(_points) / (kPointsPerHour * _hours))));
    const auto say = [](double _value, const QString& _one, const QString& _many) {
        const double shown = _value < 10 ? std::round(_value * 10) / 10 : std::round(_value);
        return shown == 1 ? _one : _many.arg(QLocale(QLocale::Spanish, QLocale::Mexico).toString(shown, 'g', 4));
    };
    if (days < 5) {
        return say(days, tr("1 día"), tr("%1 días"));
    }
    if (days < 22) {
        return say(std::round(days / 5.0), tr("1 semana"), tr("%1 semanas"));
    }
    if (days < 260) {
        const double months = days * 12 / 260.0;
        return say(months < 3 ? months : std::min(11.0, std::round(months)), tr("1 mes"), tr("%1 meses"));
    }
    return say(days / 260.0, tr("1 año"), tr("%1 años"));
}

void LevelGallery::fillTimes(const ProjectContents& _project)
{
    // Mientras se leen los proyectos, el lugar del que va más adelante: al llegar los datos nada se mueve.
    const int at = _project.exists ? _project.level() : m_projects.isEmpty() ? Preferences::folderLevel() : 0;
    const bool last = at >= ProjectContents::kLevels;
    m_timesTitle->setVisible(!last);
    QStringList titles { tr("Al día") };
    for (const int hours : kWorkdays) {
        titles.append(hours == 1 ? tr("1 hora") : tr("%1 horas").arg(hours));
    }
    QVector<QStringList> rows { titles };
    for (int level = at + 1; level <= ProjectContents::kLevels; ++level) { // solo los que faltan
        QStringList row { tr("Nivel %1").arg(level) };
        for (const int hours : kWorkdays) {
            row.append(_project.exists ? timeFor(ProjectContents::needed(level) - _project.points.total(), hours) : QStringLiteral("–"));
        }
        rows.append(row);
    }
    m_times->setRows(rows);
}
