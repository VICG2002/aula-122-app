#include "project_folder_item.h"

#include "storage/cloud.h"
#include "app/preferences.h"
#include "folder_art.h"
#include "recent_projects.h"

#include <QGraphicsScene>
#include <QGraphicsView>
#include <QTimer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QFileInfo>
#include <QGraphicsSceneContextMenuEvent>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QThreadPool>
#include <QUrl>

#include <cmath>

namespace {

QString placeKey(const QString& _path)
{
    // Aparte de los lugares de las credenciales («proyectos/lugares»): la carpeta mide otra cosa.
    return QStringLiteral("proyectos/carpetas/")
        + QString::fromLatin1(QCryptographicHash::hash(_path.toUtf8(), QCryptographicHash::Md5).toHex());
}

} // namespace

ProjectFolderItem::ProjectFolderItem(const QString& _path)
    : MatPaper(placeKey(_path))
    , m_path(_path)
{
    // Como estaba la última vez, enseguida; luego se lee de verdad y, si algo cambió, se rehace.
    m_contents = FolderArt::recall(_path);
    m_loaded = !m_contents.path.isEmpty();
    m_contents.path = _path;
    setCursor(Qt::OpenHandCursor);
    setToolTip(_path);
    qreal scale = 0;
    if (const QImage small = FolderArt::sketch(_path, &scale); !small.isNull()) {
        setSketch(small, scale);
    }
    standIn([_path](qreal* _scale) { return FolderArt::lastLook(_path, _scale); });
    refresh();
    // Sin nada que hacer, las medidas de más cerca, que son las que se piden al hacer zoom (`BoardView::renderScale`).
    auto idle = new QTimer(this);
    idle->setSingleShot(true);
    idle->setInterval(2500);
    connect(this, &MatPaper::rendered, idle, qOverload<>(&QTimer::start));
    connect(idle, &QTimer::timeout, this, [this] {
        const auto view = scene() && !scene()->views().isEmpty() ? scene()->views().first() : nullptr;
        if (!view || !view->isVisible() || !m_loaded || !m_contents.exists || lookScale() <= 0
            || (m_aheadOf == m_contents && m_aheadColor == color())) {
            return;
        }
        m_aheadOf = m_contents;
        m_aheadColor = color();
        QVector<qreal> steps;
        for (int step = int(std::ceil(std::log2(lookScale()) * 2 + 0.1)); std::exp2(step / 2.0) < 91; ++step) {
            steps.append(std::exp2(step / 2.0));
        }
        FolderArt::ahead(m_contents, color(), steps);
    });
}

QSizeF ProjectFolderItem::sizeCm() const
{
    return FolderArt::size(FolderArt::bodyOf(m_contents));
}

void ProjectFolderItem::refresh()
{
    if (m_reading) {
        return;
    }
    m_reading = true;
    QPointer<ProjectFolderItem> self(this);
    Cloud::pool()->start([self, path = m_path, author = Preferences::authorName()] {
        ProjectContents read = ProjectContents::read(path, author, RecentProjects::all());
        if (read.exists) {
            FolderArt::remember(read);
            read.keepRecord();
        }
        QMetaObject::invokeMethod(
            qApp,
            [self, read = std::move(read)] {
                if (!self) {
                    return;
                }
                self->m_reading = false;
                self->m_loaded = true;
                Preferences::noteFolderLevel(read.level());
                if (read.level() == self->m_contents.level()) {
                    self->m_contents.points = read.points; // sumar puntos sin subir de nivel no cambia el dibujo
                    self->m_contents.record = read.record;
                }
                if (!(read == self->m_contents)) {
                    const QSizeF before = self->sizeCm();
                    self->prepareGeometryChange();
                    self->m_contents = read;
                    self->invalidate();
                    if (self->sizeCm() != before) {
                        emit self->resized();
                    }
                }
                emit self->rendered();
            },
            Qt::QueuedConnection);
    }, 5);
}

void ProjectFolderItem::setColor(const QColor& _color)
{
    if (_color != m_color) {
        m_color = _color;
        invalidate();
    }
}

QColor ProjectFolderItem::color() const
{
    return m_color.isValid() ? m_color : FolderArt::defaultColor(m_path, FolderArt::bodyOf(m_contents));
}

MatPaper::Renderer ProjectFolderItem::renderer(qreal _scale) const
{
    return [contents = m_contents, color = color(), _scale] { return FolderArt::cached(contents, color, _scale); };
}

MatPaper::StandIn ProjectFolderItem::nearby(qreal _scale) const
{
    // Los mismos escalones de √2 que se dejan dibujados por adelantado.
    const qreal step = std::exp2(std::ceil(std::log2(_scale) * 2 - 1e-6) / 2.0);
    return [contents = m_contents, color = color(), step](qreal* _at) {
        *_at = step;
        return FolderArt::saved(contents, color, step);
    };
}

QRectF ProjectFolderItem::lookRect() const
{
    return FolderArt::lookRect();
}

QPainterPath ProjectFolderItem::outline() const
{
    return FolderArt::outline(FolderArt::bodyOf(m_contents));
}

void ProjectFolderItem::paintOver(QPainter* _painter)
{
    if (!hovered() || dragged()) {
        return;
    }
    const QRectF area = FolderArt::menuRect(FolderArt::bodyOf(m_contents));
    _painter->setRenderHint(QPainter::Antialiasing);
    _painter->setPen(Qt::NoPen);
    _painter->setBrush(QColor(30, 28, 32, 150));
    _painter->drawRoundedRect(area, area.height() / 2, area.height() / 2);
    _painter->setBrush(QColor(255, 252, 244));
    for (int i = -1; i <= 1; ++i) {
        _painter->drawEllipse(area.center() + QPointF(i * 0.5, 0), 0.14, 0.14);
    }
}

void ProjectFolderItem::hoverEnterEvent(QGraphicsSceneHoverEvent* _event)
{
    refresh(); // por si otro programa cambió algo
    MatPaper::hoverEnterEvent(_event);
}

void ProjectFolderItem::mouseReleaseEvent(QGraphicsSceneMouseEvent* _event)
{
    const bool click = !dragged();
    MatPaper::mouseReleaseEvent(_event);
    if (click && _event->button() == Qt::LeftButton && FolderArt::menuRect(FolderArt::bodyOf(m_contents)).contains(_event->pos())) {
        showMenu(_event->screenPos());
    }
}

void ProjectFolderItem::contextMenuEvent(QGraphicsSceneContextMenuEvent* _event)
{
    showMenu(_event->screenPos());
}

void ProjectFolderItem::showMenu(const QPoint& _globalPos)
{
    const bool there = QFileInfo::exists(m_path);
    QMenu menu;
    auto open = menu.addAction(tr("Abrir"));
    open->setEnabled(there);
    auto reveal = menu.addAction(tr("Mostrar en Finder"));
    reveal->setEnabled(there);
    menu.addSeparator();
    auto remove = menu.addAction(tr("Quitar de la lista"));
    auto trash = menu.addAction(tr("Mover a la papelera"));
    trash->setEnabled(there);
    // Mientras el menú está abierto la lista se puede recargar y esta carpeta desaparecer.
    QPointer<ProjectFolderItem> self(this);
    const QString path = m_path;
    const QAction* chosen = menu.exec(_globalPos);
    if (!self || !chosen) {
        return;
    }
    if (chosen == open) {
        emit openRequested(path);
    } else if (chosen == reveal) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    } else if (chosen == remove) {
        emit removeRequested(path);
    } else if (chosen == trash) {
        emit trashRequested(path);
    }
}
