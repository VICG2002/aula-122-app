#include "side_menus.h"
#include "theme/steady_animation.h"

#include "document/manuscript.h"
#include "editor/exporter.h"
#include "theme/desk.h"
#include "theme/glass.h"
#include "theme/theme.h"
#include "theme/widgets.h"

#include <QButtonGroup>
#include <QColorDialog>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLineF>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QToolTip>
#include <QVariantAnimation>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr auto kIconChevron = u8"\U000f0142";
constexpr auto kIconChevronLeft = u8"\U000f0141";
constexpr auto kIconDotsLine = u8"\U000f01d8";
constexpr auto kIconCompare = u8"\U000f0bcc"; // dos páginas
constexpr auto kIconFile = u8"\U000f0219";

// La cápsula, en las medidas del tamaño mediano (Widgets::px las lleva al de ahora).
int railButton() { return Widgets::px(44); }
int railPad() { return (Widgets::px(SideRail::kWidth) - railButton()) / 2; }
int railGap() { return Widgets::px(4); }
int railLine() { return Widgets::px(15); } //!< lo que ocupa la raya que separa

QFont sized(int _pixels, QFont::Weight _weight = QFont::Normal)
{
    QFont font = Theme::font(Theme::FontRole::Body1);
    font.setPixelSize(_pixels);
    font.setWeight(_weight);
    font.setLetterSpacing(QFont::AbsoluteSpacing, 0);
    return font;
}

const char* glyphOf(Manuscript::Kind _kind)
{
    switch (_kind) {
    case Manuscript::Kind::Screenplay:
        return Theme::kIconScreenplay;
    case Manuscript::Kind::Poem:
        return Theme::kIconPoem;
    case Manuscript::Kind::TitlePage:
        return Theme::kIconTitlePage;
    case Manuscript::Kind::Pdf:
        return Theme::kIconPdf;
    default:
        return Theme::kIconNovel;
    }
}

QLabel* label(const QString& _text, int _pixels, bool _muted = false, QFont::Weight _weight = QFont::Normal)
{
    auto l = new QLabel(_text);
    l->setFont(sized(_pixels, _weight));
    l->setStyleSheet(QStringLiteral("background: transparent; color: %1;")
                         .arg(Glass::css(_muted ? Glass::mute() : Glass::ink())));
    return l;
}

QPushButton* pushButton(const QString& _text, const char* _kind, int _pixels = Widgets::px(14))
{
    auto b = new QPushButton(_text);
    b->setObjectName(_kind);
    b->setFont(sized(_pixels));
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

QToolButton* glyphButton(const char* _glyph, int _size, const QString& _toolTip)
{
    auto b = new QToolButton;
    b->setText(QString::fromUtf8(_glyph));
    b->setFont(Theme::iconFont(Widgets::px(_size)));
    b->setToolTip(_toolTip);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);
    const int side = Widgets::px(38);
    b->setFixedSize(side, side);
    b->setStyleSheet(QStringLiteral("QToolButton { border-radius: %1px; padding: 0; }").arg(side / 2));
    return b;
}

/** La cabecera de una tarjeta: título y, si hay a dónde volver, la flecha. */
QHBoxLayout* cardHeader(const QString& _title, QToolButton* _back, QWidget* _extra = nullptr)
{
    auto row = new QHBoxLayout;
    row->setContentsMargins(_back ? 4 : 12, 2, 4, 10);
    row->setSpacing(6);
    if (_back) {
        row->addWidget(_back);
    }
    auto title = label(_title, Widgets::px(19), false, QFont::Medium);
    title->setMinimumHeight(Widgets::px(38));
    row->addWidget(title, 1);
    if (_extra) {
        row->addWidget(_extra);
    }
    return row;
}

} // namespace

// ---------------------------------------------------------------- La cápsula

class SideRail::Pill : public QWidget
{
public:
    explicit Pill(QWidget* _parent)
        : QWidget(_parent)
        , m_move(new SteadyAnimation(this))
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        m_move->setDuration(Menus::kSlideMs);
        m_move->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_move, &QVariantAnimation::valueChanged, this,
                [this](const QVariant& _y) { move(x(), qRound(_y.toReal())); });
    }
    void slide(int _y, bool _animate)
    {
        m_move->stop();
        if (!_animate || isHidden()) {
            move(x(), _y);
        } else {
            m_move->setStartValue(qreal(y()));
            m_move->setEndValue(qreal(_y));
            m_move->start();
        }
        show();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(Glass::on());
        p.drawEllipse(QRectF(rect()));
    }

private:
    QVariantAnimation* m_move;
};

SideRail::SideRail(QWidget* _parent)
    : GlassPanel(_parent, Widgets::kPanelRadius)
{
    setObjectName("capsula");
    setRole(Menus::Role::Rail, {});
    GlassSkin::of(this)->setVivid(true);
    m_pill = new Pill(content());
    m_pill->setFixedSize(railButton(), railButton());
    m_pill->move(railPad(), railPad());
    m_pill->hide();
    const struct {
        Item item;
        const char* glyph;
        QString name;
        const char* id;
    } items[] = {
        { Projects, Theme::kIconOpen, tr("Proyectos"), "proyectos" },
        { Project, Theme::kIconProject, tr("El proyecto"), "proyecto" },
        { Documents, kIconFile, tr("Documentos"), "documentos" },
        { Cork, Theme::kIconCorkBoard, tr("Corcho"), "corcho" },
        { Memory, Theme::kIconMemory, tr("Memoria"), "memoria" },
        { Statistics, Theme::kIconStatistics, tr("Estadísticas"), "estadisticas" },
        { Export, Theme::kIconExport, tr("Exportar"), "exportar" },
    };
    for (const auto& item : items) {
        auto b = new QToolButton(content());
        b->setObjectName(QStringLiteral("capsula-") + item.id);
        b->setText(QString::fromUtf8(item.glyph));
        b->setToolTip(item.name);
        b->setAccessibleName(item.name);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedSize(railButton(), railButton());
        connect(b, &QToolButton::clicked, this, [this, which = item.item] { emit pressed(which); });
        m_buttons.insert(item.item, b);
        m_shown.insert(item.item, true);
    }
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &SideRail::style);
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, [this] {
        style();
        relayout();
    });
    style();
    relayout();
}

void SideRail::style()
{
    for (auto b : std::as_const(m_buttons)) {
        b->setFixedSize(railButton(), railButton());
        b->setFont(Theme::iconFont(Widgets::px(22)));
        b->setStyleSheet(QStringLiteral("QToolButton { border: none; background: transparent; color: %1; border-radius: %3px; }"
                                        "QToolButton:hover { background: %2; }")
                             .arg(Glass::css(Glass::ink()), Glass::css(Glass::hover())).arg(railButton() / 2));
    }
    m_pill->setFixedSize(railButton(), railButton());
    GlassSkin::of(this)->setRadius(widthNow() / 2.0);
    m_pill->update();
}

int SideRail::widthNow()
{
    return Widgets::px(kWidth);
}

QSize SideRail::wanted() const
{
    int h = 2 * railPad();
    bool first = true;
    for (auto it = m_buttons.cbegin(); it != m_buttons.cend(); ++it) {
        if (!m_shown.value(it.key())) {
            continue;
        }
        h += railButton() + (first ? 0 : it.key() == Project || it.key() == Export ? railLine() : railGap());
        first = false;
    }
    return { widthNow(), h };
}

void SideRail::relayout()
{
    int y = railPad();
    bool first = true;
    for (auto it = m_buttons.cbegin(); it != m_buttons.cend(); ++it) {
        const bool shown = m_shown.value(it.key());
        it.value()->setVisible(shown);
        if (!shown) {
            continue;
        }
        y += first ? 0 : it.key() == Project || it.key() == Export ? railLine() : railGap();
        it.value()->move(railPad(), y);
        y += railButton();
        first = false;
    }
    if (m_current >= 0 && m_shown.value(m_current)) {
        m_pill->slide(m_buttons.value(m_current)->y(), false);
    }
}

void SideRail::setShown(Item _item, bool _shown)
{
    if (m_shown.value(_item) != _shown) {
        m_shown[_item] = _shown;
        relayout();
    }
}

void SideRail::setCurrent(int _item)
{
    if (m_current == _item) {
        return;
    }
    m_current = _item;
    if (_item < 0 || !m_buttons.contains(_item)) {
        m_pill->hide();
        return;
    }
    m_pill->slide(m_buttons.value(_item)->y(), true);
}

// ---------------------------------------------------------------- Un renglón

MenuRow::MenuRow(const QString& _title, QWidget* _parent)
    : QAbstractButton(_parent)
{
    setText(_title);
    setAccessibleName(_title);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

void MenuRow::setSubtitle(const QString& _text)
{
    m_subtitle = _text;
    updateGeometry();
}

void MenuRow::setGlyph(const char* _glyph)
{
    m_glyph = _glyph;
}

void MenuRow::setDot(const QColor& _color, bool _above, bool _below)
{
    m_hasDot = true;
    m_dot = _color;
    m_above = _above;
    m_below = _below;
}

void MenuRow::setTrailing(const QString& _text)
{
    m_trailing = _text;
}

void MenuRow::setCurrent(bool _current)
{
    m_current = _current;
}

QToolButton* MenuRow::addTool(const char* _glyph, const QString& _toolTip, bool _always)
{
    const bool arrow = _always; // la flecha de las versiones: grande (el autor, 21-dic), sin agrandar el renglón
    auto b = glyphButton(_glyph, arrow ? 34 : 20, _toolTip);
    if (arrow) {
        const int side = Widgets::px(48);
        b->setFixedSize(side, side);
        b->setStyleSheet(QStringLiteral("QToolButton { border-radius: %1px; padding: 0; }").arg(side / 2));
    }
    b->setParent(this);
    b->setVisible(_always);
    m_tools.append({ b, _always });
    return b;
}

QSize MenuRow::sizeHint() const
{
    return { 200, Widgets::px(!m_subtitle.isEmpty() ? 66 : m_hasDot ? 50 : 48) };
}

void MenuRow::resizeEvent(QResizeEvent*)
{
    int x = width() - 8;
    for (auto it = m_tools.crbegin(); it != m_tools.crend(); ++it) {
        x -= it->first->width();
        it->first->move(x, (height() - it->first->height()) / 2);
    }
}

void MenuRow::showTools(bool _shown)
{
    for (const auto& [tool, always] : std::as_const(m_tools)) {
        tool->setVisible(always || _shown);
    }
    update();
}

void MenuRow::enterEvent(QEnterEvent*)
{
    showTools(true);
}

void MenuRow::leaveEvent(QEvent*)
{
    showTools(false);
}

void MenuRow::contextMenuEvent(QContextMenuEvent* _event)
{
    if (onMenu) {
        onMenu(_event->globalPos());
    }
}

void MenuRow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool hover = underMouse();
    if (hover || m_current) {
        p.setPen(Qt::NoPen);
        p.setBrush(m_current ? Glass::on() : Glass::hover());
        p.drawRoundedRect(QRectF(rect()).adjusted(0, 1, 0, -1), Widgets::kFieldRadius, Widgets::kFieldRadius);
    }
    const auto z = [](int _medium) { return Widgets::px(_medium); };
    const qreal f = Widgets::factor();
    int x = z(16);
    if (m_hasDot) {
        const QPointF c(24 * f, height() / 2.0);
        p.setPen(QPen(Glass::line(), 2));
        if (m_above) {
            p.drawLine(QPointF(c.x(), 0), QPointF(c.x(), c.y() - 9 * f));
        }
        if (m_below) {
            p.drawLine(QPointF(c.x(), c.y() + 9 * f), QPointF(c.x(), height()));
        }
        if (m_dot.isValid()) {
            p.setPen(Qt::NoPen);
            p.setBrush(m_dot);
            p.drawEllipse(c, 5.5 * f, 5.5 * f);
        } else {
            p.setPen(QPen(Glass::mute(), 1.8));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(c, 4.6 * f, 4.6 * f);
        }
        x = z(46);
    } else if (m_glyph) {
        p.setFont(Theme::iconFont(z(21)));
        p.setPen(Glass::mute());
        p.drawText(QRect(z(14), 0, z(24), height()), Qt::AlignCenter, QString::fromUtf8(m_glyph));
        x = z(52);
    }
    int right = width() - z(14);
    for (const auto& [tool, always] : std::as_const(m_tools)) {
        if (!tool->isHidden()) {
            right = std::min(right, tool->x() - 4);
        }
    }
    const bool toolsOver = std::any_of(m_tools.cbegin(), m_tools.cend(),
                                       [](const auto& _t) { return !_t.second && !_t.first->isHidden(); });
    if (!m_trailing.isEmpty() && !toolsOver) {
        p.setFont(sized(z(13)));
        p.setPen(Glass::accent());
        const int w = p.fontMetrics().horizontalAdvance(m_trailing);
        p.drawText(QRect(right - w, 0, w + 2, height()), Qt::AlignVCenter | Qt::AlignLeft, m_trailing);
        right -= w + z(10);
    }
    const auto line = [&](const QString& _text, const QFont& _font, const QColor& _color, const QRect& _at) {
        p.setFont(_font);
        p.setPen(_color);
        p.drawText(_at, Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(_text, Qt::ElideRight, _at.width()));
    };
    const int w = std::max(10, right - x);
    if (m_subtitle.isEmpty()) {
        line(text(), sized(z(15)), Glass::ink(), QRect(x, 0, w, height()));
    } else {
        line(text(), sized(z(15)), Glass::ink(), QRect(x, z(11), w, z(24)));
        line(m_subtitle, sized(z(13)), Glass::mute(), QRect(x, z(34), w, z(20)));
    }
}

// ---------------------------------------------------------------- FitScroll

FitScroll::FitScroll(QWidget* _parent)
    : QScrollArea(_parent)
{
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setAutoFillBackground(false);
    setFocusPolicy(Qt::NoFocus);
}

QSize FitScroll::sizeHint() const
{
    return widget() ? QSize(200, widget()->sizeHint().height()) : QSize(200, 60);
}

// ---------------------------------------------------------------- Documentos

DocumentsCard::DocumentsCard(QWidget* _parent)
    : GlassCard(_parent)
{
    setObjectName("tarjetaDocumentos");
    m_layout = new QVBoxLayout(content());
    m_layout->setContentsMargins(14, 16, 14, 16);
    const auto again = [this] {
        if (m_project.isValid()) {
            fill();
        }
    };
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, again);
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, again);
}

void DocumentsCard::refresh(const ProjectFolder& _project, const QString& _open, const QString& _beside,
                            bool _canCompare)
{
    m_project = _project;
    m_open = _open;
    m_beside = _beside;
    m_canCompare = _canCompare;
    if (!m_project.isValid()) {
        return;
    }
    if (m_level != Level::List && group().versions.isEmpty()) {
        m_level = Level::List;
    }
    if (m_level != Level::New) { // lo que se está escribiendo ahí no se pierde
        fill();
    }
}

void DocumentsCard::reset()
{
    m_level = Level::List;
    if (m_project.isValid()) {
        fill();
    }
}

void DocumentsCard::showVersions(const QString& _file)
{
    m_file = _file;
    go(Level::Versions);
}

int DocumentsCard::preferredWidth(int _full) const
{
    return m_level == Level::Versions ? qRound(_full * 0.8) : _full;
}

ProjectFolder::DocumentGroup DocumentsCard::group() const
{
    return m_project.groupOf(m_file);
}

void DocumentsCard::go(Level _level)
{
    const QPixmap before = isOpen() ? photo() : QPixmap();
    m_level = _level;
    fill();
    emit resized(before);
}

void DocumentsCard::fill()
{
    int scrolled = 0;
    if (m_inside) {
        if (auto area = m_inside->findChild<QScrollArea*>()) {
            scrolled = area->verticalScrollBar()->value();
        }
        // Se está atendiendo un clic de adentro: se suelta después.
        m_inside->hide();
        m_layout->removeWidget(m_inside);
        m_inside->setParent(nullptr);
        m_inside->deleteLater();
    }
    m_inside = new QWidget;
    m_inside->setStyleSheet(Glass::styleSheet());
    switch (m_level) {
    case Level::List:
        fillList();
        break;
    case Level::Versions:
        fillVersions();
        break;
    case Level::New:
        fillNew();
        break;
    }
    m_layout->addWidget(m_inside);
    m_inside->show();
    if (scrolled > 0) {
        if (auto area = m_inside->findChild<QScrollArea*>()) {
            QTimer::singleShot(0, area, [area, scrolled] { area->verticalScrollBar()->setValue(scrolled); });
        }
    }
}

void DocumentsCard::fillList()
{
    auto layout = new QVBoxLayout(m_inside);
    layout->setContentsMargins({});
    layout->setSpacing(0);
    auto add = glyphButton(Theme::kIconCreate, 22, tr("Añadir documento"));
    add->setObjectName("anadirDocumento");
    connect(add, &QToolButton::clicked, this, [this, add] {
        QMenu menu(add);
        menu.addAction(tr("Documento nuevo…"), this, [this] {
            if (newDocument) {
                newDocument();
            }
        });
        menu.addAction(tr("PDF…"), this, [this] {
            if (importPdf) {
                importPdf();
            }
        });
        menu.exec(add->mapToGlobal(QPoint(0, add->height() + 4)));
    });
    layout->addLayout(cardHeader(tr("Documentos"), nullptr, add));
    auto rows = new QWidget;
    auto list = new QVBoxLayout(rows);
    list->setContentsMargins({});
    list->setSpacing(4);
    const QStringList hidden = m_project.hiddenItems();
    for (const auto& group : m_project.documentGroups()) {
        if (hidden.contains(group.title) || group.versions.isEmpty()) {
            continue;
        }
        const QString file = group.versions.last().file;
        const bool open = std::any_of(group.versions.cbegin(), group.versions.cend(),
                                      [this](const auto& _v) { return _v.file == m_open; });
        auto row = new MenuRow(group.title);
        row->setObjectName("renglonDocumento");
        row->setProperty("archivo", file);
        row->setGlyph(glyphOf(group.kind));
        row->setCurrent(open);
        const bool versions = group.kind != Manuscript::Kind::TitlePage && group.kind != Manuscript::Kind::Pdf;
        if (versions) {
            row->setSubtitle(group.versions.last().version);
            auto arrow = row->addTool(kIconChevron, tr("Versiones"), true);
            arrow->setObjectName("verVersiones");
            connect(arrow, &QToolButton::clicked, this, [this, file] { showVersions(file); });
        }
        connect(row, &QAbstractButton::clicked, this, [this, file] {
            if (openFile) {
                openFile(file);
            }
        });
        row->onMenu = [this, file](const QPoint& _at) {
            if (showMenu) {
                showMenu(file, false, _at);
            }
        };
        list->addWidget(row);
    }
    list->addStretch();
    auto area = new FitScroll;
    area->setWidget(rows);
    rows->setAutoFillBackground(false);
    layout->addWidget(area, 1);
}

void DocumentsCard::fillVersions()
{
    const auto group = this->group();
    auto layout = new QVBoxLayout(m_inside);
    layout->setContentsMargins({});
    layout->setSpacing(0);
    auto back = glyphButton(kIconChevronLeft, 32, tr("Todos los documentos"));
    connect(back, &QToolButton::clicked, this, [this] { go(Level::List); });
    auto more = glyphButton(kIconDotsLine, 22, tr("Más"));
    const QString last = group.versions.isEmpty() ? QString() : group.versions.last().file;
    connect(more, &QToolButton::clicked, this, [this, more, last] {
        if (showMenu) {
            showMenu(last, false, more->mapToGlobal(QPoint(0, more->height() + 4)));
        }
    });
    layout->addLayout(cardHeader(group.title, back, more));
    auto rows = new QWidget;
    auto list = new QVBoxLayout(rows);
    list->setContentsMargins({});
    list->setSpacing(0);
    const auto colors = m_project.documentColors();
    const int count = int(group.versions.size());
    for (int i = count - 1; i >= 0; --i) { // la más reciente, arriba
        const auto& version = group.versions.at(i);
        const QString file = version.file;
        auto row = new MenuRow(version.version);
        row->setObjectName("renglonVersion");
        row->setProperty("archivo", file);
        const QString color = colors.value(file);
        row->setDot(QColor::isValidColorName(color) ? QColor(color) : QColor(), i < count - 1, i > 0);
        row->setCurrent(file == m_open);
        row->setTrailing(file == m_open ? tr("Abierta") : file == m_beside ? tr("Al lado") : QString());
        if (m_canCompare && file != m_open && file != m_beside) {
            auto compare = row->addTool(kIconCompare, tr("Comparar lado a lado"));
            connect(compare, &QToolButton::clicked, this, [this, file] {
                if (compareFile) {
                    compareFile(file);
                }
            });
        }
        auto dots = row->addTool(kIconDotsLine, tr("Más"));
        const auto menu = [this, file](const QPoint& _at) {
            if (showMenu) {
                showMenu(file, true, _at);
            }
        };
        connect(dots, &QToolButton::clicked, this,
                [dots, menu] { menu(dots->mapToGlobal(QPoint(0, dots->height() + 4))); });
        row->onMenu = menu;
        connect(row, &QAbstractButton::clicked, this, [this, file] {
            if (openFile) {
                openFile(file);
            }
        });
        list->addWidget(row);
    }
    list->addStretch();
    auto area = new FitScroll;
    area->setWidget(rows);
    rows->setAutoFillBackground(false);
    layout->addWidget(area, 1);
    layout->addSpacing(12);
    auto create = pushButton(tr("Nueva versión"), "contorno");
    create->setMinimumHeight(Widgets::px(40));
    connect(create, &QPushButton::clicked, this, [this] { go(Level::New); });
    layout->addWidget(create);
}

void DocumentsCard::fillNew()
{
    const auto group = this->group();
    // Se copia la que está abierta, si es de este documento; si no, la más reciente.
    QString source = group.versions.isEmpty() ? QString() : group.versions.last().file;
    QString sourceName = group.versions.isEmpty() ? QString() : group.versions.last().version;
    for (const auto& version : group.versions) {
        if (version.file == m_open) {
            source = version.file;
            sourceName = version.version;
        }
    }
    auto layout = new QVBoxLayout(m_inside);
    layout->setContentsMargins({});
    layout->setSpacing(0);
    auto back = glyphButton(kIconChevronLeft, 32, tr("Versiones"));
    connect(back, &QToolButton::clicked, this, [this] { go(Level::Versions); });
    layout->addLayout(cardHeader(tr("Nueva versión"), back));
    auto box = new QVBoxLayout;
    box->setContentsMargins(12, 6, 12, 4);
    box->setSpacing(0);
    auto name = new QLineEdit(m_project.nextVersion(source));
    name->setObjectName("nombreVersion");
    name->setFont(sized(Widgets::px(16)));
    name->setMinimumHeight(Widgets::px(48));
    name->setPlaceholderText(tr("Nombre de la versión"));
    box->addWidget(name);
    box->addSpacing(16);
    auto kinds = new QHBoxLayout;
    kinds->setSpacing(8);
    auto copy = pushButton(tr("Copia de %1").arg(sourceName), "chip");
    auto blank = pushButton(tr("En blanco"), "chip");
    auto choice = new QButtonGroup(m_inside);
    for (auto b : { copy, blank }) {
        b->setCheckable(true);
        choice->addButton(b);
        kinds->addWidget(b);
    }
    kinds->addStretch();
    copy->setChecked(true);
    box->addLayout(kinds);
    auto error = label({}, Widgets::px(13));
    error->setWordWrap(true);
    error->hide();
    box->addSpacing(8);
    box->addWidget(error);
    box->addSpacing(20);
    auto actions = new QHBoxLayout;
    actions->setSpacing(8);
    actions->addStretch();
    auto cancel = pushButton(tr("Cancelar"), "suave");
    auto create = pushButton(tr("Crear"), "lleno");
    create->setObjectName("lleno");
    actions->addWidget(cancel);
    actions->addWidget(create);
    box->addLayout(actions);
    layout->addLayout(box);
    connect(cancel, &QPushButton::clicked, this, [this] { go(Level::Versions); });
    const auto accept = [this, name, blank, source, error] {
        if (!createVersion || name->text().simplified().isEmpty()) {
            return;
        }
        // Al crearla se vuelve a la lista de versiones, ya con la nueva.
        const QString text = name->text();
        m_level = Level::Versions;
        const QString problem = createVersion(source, text, blank->isChecked());
        if (!problem.isEmpty()) {
            m_level = Level::New;
            error->setText(problem);
            error->show();
            emit resized(photo());
        }
    };
    connect(create, &QPushButton::clicked, this, accept);
    connect(name, &QLineEdit::returnPressed, this, accept);
    connect(name, &QLineEdit::textChanged, create,
            [create](const QString& _text) { create->setEnabled(!_text.simplified().isEmpty()); });
    QTimer::singleShot(isMoving() || isOpen() ? 380 : 0, name, [name] {
        name->setFocus();
        name->selectAll();
    });
}

// ---------------------------------------------------------------- Exportar

ExportCard::ExportCard(QWidget* _parent)
    : GlassCard(_parent)
{
    setObjectName("tarjetaExportar");
    auto layout = new QVBoxLayout(content());
    layout->setContentsMargins(14, 16, 14, 16);
    layout->setSpacing(4);
    const auto build = [this, layout] {
        while (auto item = layout->takeAt(0)) {
            if (item->layout()) {
                while (auto inner = item->layout()->takeAt(0)) {
                    delete inner->widget();
                    delete inner;
                }
            }
            delete item->widget();
            delete item;
        }
        layout->addLayout(cardHeader(tr("Exportar"), nullptr));
        const QList<QPair<Exporter::Format, QString>> formats = {
            { Exporter::Format::Pdf, tr("PDF") },
            { Exporter::Format::Word, tr("Word") },
            { Exporter::Format::Fountain, tr("Fountain") },
            { Exporter::Format::Markdown, tr("Markdown") },
        };
        for (const auto& [format, name] : formats) {
            auto row = new MenuRow(name);
            row->setObjectName("renglonExportar");
            connect(row, &QAbstractButton::clicked, this, [this, f = int(format)] {
                dismiss();
                QTimer::singleShot(0, this, [this, f] { emit chosen(f); });
            });
            layout->addWidget(row);
        }
    };
    build();
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, build);
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, build);
}

// ---------------------------------------------------------------- Muestras

SwatchRow::SwatchRow(const QList<Choice>& _choices, int _side, QWidget* _parent)
    : QWidget(_parent)
    , m_choices(_choices)
    , m_side(_side)
{
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void SwatchRow::setCurrent(const QString& _key)
{
    m_current = _key;
    update();
}

void SwatchRow::setChoices(const QList<Choice>& _choices)
{
    m_choices = _choices;
    updateGeometry();
    update();
}

QSize SwatchRow::sizeHint() const
{
    return { int(m_choices.size()) * (m_side + 10), m_side + 8 };
}

QRectF SwatchRow::place(int _index) const
{
    const qreal step = std::min<qreal>(m_side + 14, (width() - m_side - 8.0) / std::max(1, int(m_choices.size()) - 1));
    return QRectF(4 + _index * step, 4, m_side, m_side);
}

int SwatchRow::at(const QPoint& _pos) const
{
    // El más cercano: en una fila apretada las orillas se enciman y ganaba siempre el de la izquierda.
    int best = -1;
    qreal nearest = m_side / 2.0 + 6;
    for (int i = 0; i < m_choices.size(); ++i) {
        const qreal far = QLineF(place(i).center(), QPointF(_pos)).length();
        if (far < nearest) {
            nearest = far;
            best = i;
        }
    }
    return best;
}

void SwatchRow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < m_choices.size(); ++i) {
        const QRectF r = place(i);
        const bool current = m_choices.at(i).key.compare(m_current, Qt::CaseInsensitive) == 0;
        p.setPen(QPen(QColor(255, 255, 255, 60), 1));
        p.setBrush(m_choices.at(i).brush);
        p.setBrushOrigin(r.topLeft());
        p.drawEllipse(r);
        if (m_choices.at(i).key == QLatin1String("otro")) {
            p.setPen(Glass::ink());
            p.setFont(Theme::iconFont(m_side / 2));
            p.drawText(r, Qt::AlignCenter, QString::fromUtf8(Theme::kIconCreate));
        }
        if (current || i == m_hover) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(current ? Glass::accent() : Glass::mute(), current ? 2.4 : 1.4));
            p.drawEllipse(r.adjusted(-2.6, -2.6, 2.6, 2.6));
        }
    }
}

void SwatchRow::mousePressEvent(QMouseEvent* _event)
{
    if (const int i = at(_event->pos()); i >= 0 && chosen) {
        chosen(m_choices.at(i).key);
    }
}

void SwatchRow::mouseMoveEvent(QMouseEvent* _event)
{
    if (const int i = at(_event->pos()); i != m_hover) {
        m_hover = i;
        update();
    }
}

void SwatchRow::leaveEvent(QEvent*)
{
    m_hover = -1;
    update();
}

bool SwatchRow::event(QEvent* _event)
{
    if (_event->type() == QEvent::ToolTip) {
        auto help = static_cast<QHelpEvent*>(_event);
        if (const int i = at(help->pos()); i >= 0) {
            QToolTip::showText(help->globalPos(), m_choices.at(i).name, this);
        }
        return true;
    }
    return QWidget::event(_event);
}

// ---------------------------------------------------------------- Mesa y vidrio

DeskControls::DeskControls(bool _full, QWidget* _parent)
    : QWidget(_parent)
{
    setObjectName("mesaYVidrio");
    // En la tarjeta de la tuerca crece con los widgets; dentro de Ajustes, mide como lo demás de ahí.
    const auto z = [_full](int _medium) { return _full ? _medium : Widgets::px(_medium); };
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->setSpacing(0);
    const auto caption = [this, layout, z](const QString& _text) {
        auto l = label(_text, z(13), true);
        layout->addWidget(l);
        layout->addSpacing(8);
        connect(Glass::Notifier::instance(), &Glass::Notifier::changed, l, [l] {
            l->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(Glass::css(Glass::mute())));
        });
        return l;
    };
    const auto slider = [this, layout](int _low, int _high) {
        auto s = new QSlider(Qt::Horizontal);
        s->setRange(_low, _high);
        s->setFocusPolicy(Qt::NoFocus);
        s->setMinimumHeight(26);
        layout->addWidget(s);
        layout->addSpacing(20);
        return s;
    };

    caption(tr("Mesa"));
    // El corcho y los tapetes, con su color y un poco de su dibujo.
    QPixmap cork = QPixmap::fromImage(QImage(":/images/corcho.jpg").copy(600, 600, 400, 400)).scaled(44, 44, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const auto mat = [](const QColor& _color) {
        QPixmap picture(44, 44);
        picture.fill(_color);
        QPainter p(&picture);
        p.setPen(QColor(255, 255, 255, 110));
        for (int i = 7; i < 44; i += 11) {
            p.drawLine(i, 0, i, 44);
            p.drawLine(0, i, 44, i);
        }
        return QBrush(picture);
    };
    m_kind = new SwatchRow({ { "vinil", tr("Vinil"), QColor(Desk::vinylColors().first().first) },
                             { "corcho", tr("Corcho"), QBrush(cork) },
                             { "azul", tr("Tapete azul"), mat(QColor(66, 148, 204)) },
                             { "verde", tr("Tapete verde"), mat(QColor(31, 106, 71)) } },
                           z(44));
    m_kind->setObjectName("mesas");
    m_kind->chosen = [this](const QString& _key) {
        const bool changes = (_key == QLatin1String("vinil")) == m_vinylBox->isHidden();
        if (changes) {
            emit aboutToResize();
        }
        Desk::instance()->setKind(_key);
        sync();
        if (changes) {
            emit resized();
        }
    };
    layout->addWidget(m_kind);
    layout->addSpacing(18);

    m_vinylBox = new QWidget;
    auto vinyl = new QVBoxLayout(m_vinylBox);
    vinyl->setContentsMargins(0, 0, 0, 18);
    vinyl->setSpacing(8);
    auto vinylLabel = label(tr("Color del vinil"), z(13), true);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, vinylLabel, [vinylLabel] {
        vinylLabel->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(Glass::css(Glass::mute())));
    });
    vinyl->addWidget(vinylLabel);
    m_vinyl = new SwatchRow({}, z(22));
    m_vinyl->setObjectName("coloresVinil");
    m_vinyl->chosen = [this](const QString& _key) {
        if (_key == QLatin1String("otro")) {
            // Fuera del clic: el panel de colores de macOS no se abre a media pulsación.
            QTimer::singleShot(0, this, &DeskControls::chooseOtherVinyl);
            return;
        }
        Desk::instance()->setVinyl(QColor(QString(_key)));
        sync();
    };
    vinyl->addWidget(m_vinyl);
    layout->addWidget(m_vinylBox);

    caption(tr("Oscuridad de la mesa"));
    m_dark = slider(0, 85);
    m_dark->setObjectName("oscuridad");
    connect(m_dark, &QSlider::valueChanged, this, [this](int _value) {
        if (!m_syncing) {
            Desk::instance()->setDarkness(_value / 100.0);
        }
    });

    caption(tr("Vidrio"));
    auto glass = new QHBoxLayout;
    glass->setSpacing(8);
    m_smoked = pushButton(tr("Ahumado"), "chip", z(14));
    m_clear = pushButton(tr("Claro"), "chip", z(14));
    auto group = new QButtonGroup(this);
    for (auto b : { m_smoked, m_clear }) {
        b->setCheckable(true);
        group->addButton(b);
        glass->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, light = b == m_clear] {
            auto s = Glass::settings();
            if (s.light != light) {
                s.light = light;
                // El botón que se está atendiendo no cambia de estilo a media pulsación.
                QTimer::singleShot(0, this, [s] { Glass::setSettings(s); });
            }
        });
    }
    glass->addStretch();
    layout->addLayout(glass);
    layout->addSpacing(18);
    caption(tr("Color del vidrio"));
    QList<SwatchRow::Choice> tones;
    for (const auto& tone : Glass::tones()) {
        QLinearGradient fill(0, 0, 0, 26);
        fill.setColorAt(0, tone.top.isValid() ? tone.top : QColor(120, 124, 132));
        fill.setColorAt(1, tone.bottom.isValid() ? tone.bottom : QColor(62, 65, 72));
        tones.append({ tone.key, tone.name, QBrush(fill) });
    }
    m_tone = new SwatchRow(tones, z(26));
    m_tone->setObjectName("coloresVidrio");
    m_tone->chosen = [](const QString& _key) {
        auto s = Glass::settings();
        if (s.tone != _key) {
            s.tone = _key;
            Glass::setSettings(s);
        }
    };
    layout->addWidget(m_tone);
    layout->addSpacing(_full ? 0 : 4);
    if (_full) {
        layout->addSpacing(20);
        const auto tune = [this](qreal Glass::Settings::* _what, qreal _scale) {
            return [this, _what, _scale](int _value) {
                if (!m_syncing) {
                    auto s = Glass::settings();
                    s.*_what = _value / _scale;
                    Glass::setSettings(s);
                }
            };
        };
        caption(tr("Cuánto color"));
        m_colour = slider(0, 100);
        connect(m_colour, &QSlider::valueChanged, this, tune(&Glass::Settings::colour, 100));
        caption(tr("Esmerilado"));
        m_frost = slider(0, 100);
        connect(m_frost, &QSlider::valueChanged, this, tune(&Glass::Settings::frost, 100));
        caption(tr("Refracción de la orilla"));
        m_refraction = slider(0, 60);
        connect(m_refraction, &QSlider::valueChanged, this, tune(&Glass::Settings::refraction, 1));
        caption(tr("Brillo del canto"));
        m_shine = slider(0, 150);
        connect(m_shine, &QSlider::valueChanged, this, tune(&Glass::Settings::shine, 100));
    }
    const auto style = [this] { setStyleSheet(Glass::styleSheet()); };
    style();
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, [this, light = Glass::settings().light, style]() mutable {
        if (light != Glass::settings().light) {
            light = Glass::settings().light;
            style();
        }
        sync();
    });
    connect(Desk::instance(), &Desk::changed, this, &DeskControls::sync);
    sync();
}

void DeskControls::chooseOtherVinyl()
{
    auto open = findChild<QColorDialog*>();
    if (open) {
        open->raise();
        open->activateWindow();
        return;
    }
    // Se ve en la mesa mientras se elige; al cancelar, vuelve la de antes.
    const QColor before = Desk::instance()->vinyl();
    auto dialog = new QColorDialog(before, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Color del vinil"));
    connect(dialog, &QColorDialog::currentColorChanged, this, [](const QColor& _color) { Desk::instance()->previewVinyl(_color); });
    connect(dialog, &QDialog::finished, this, [this, before](int _result) {
        if (_result != QDialog::Accepted) {
            Desk::instance()->previewVinyl(before);
        }
        sync();
    });
    dialog->open();
}

void DeskControls::sync()
{
    m_syncing = true;
    auto desk = Desk::instance();
    m_kind->setCurrent(desk->kind());
    m_vinylBox->setVisible(desk->kind() == QLatin1String("vinil"));
    QList<SwatchRow::Choice> colors;
    bool known = false;
    for (const auto& [hex, name] : Desk::vinylColors()) {
        colors.append({ hex, name, QColor(hex) });
        known = known || QColor(hex) == desk->vinyl();
    }
    colors.append({ "otro", tr("Otro color…"), known ? QBrush(QColor(255, 255, 255, 30)) : QBrush(desk->vinyl()) });
    m_vinyl->setChoices(colors);
    m_vinyl->setCurrent(known ? desk->vinyl().name() : QStringLiteral("otro"));
    if (!m_dark->isSliderDown()) {
        m_dark->setValue(qRound(desk->darkness() * 100));
    }
    const auto& s = Glass::settings();
    (s.light ? m_clear : m_smoked)->setChecked(true);
    const auto put = [](QSlider* _slider, qreal _value) {
        if (_slider && !_slider->isSliderDown()) {
            _slider->setValue(qRound(_value));
        }
    };
    put(m_frost, s.frost * 100);
    put(m_refraction, s.refraction);
    put(m_shine, s.shine * 100);
    put(m_colour, s.colour * 100);
    m_tone->setCurrent(Glass::tone().key);
    m_syncing = false;
}

DeskCard::DeskCard(QWidget* _parent)
    : GlassCard(_parent)
{
    setObjectName("tarjetaMesa");
    auto layout = new QVBoxLayout(content());
    layout->setContentsMargins({});
    const auto style = [this] { content()->setStyleSheet(Glass::styleSheet()); };
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, style);
    style();
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, &DeskCard::build);
    build();
}

void DeskCard::build()
{
    delete m_inside;
    m_inside = new QWidget;
    content()->layout()->addWidget(m_inside);
    auto layout = new QVBoxLayout(m_inside);
    layout->setContentsMargins(26, 24, 26, 14);
    layout->setSpacing(0);
    auto controls = new DeskControls(false);
    layout->addWidget(controls);
    connect(controls, &DeskControls::aboutToResize, this, [this] { m_look = isOpen() ? photo() : QPixmap(); });
    connect(controls, &DeskControls::resized, this, [this] {
        emit resized(m_look);
        m_look = {};
    });
    layout->addSpacing(18);
    auto all = new MenuRow(tr("Todos los ajustes"));
    all->setObjectName("todosLosAjustes");
    auto arrow = all->addTool(kIconChevron, tr("Todos los ajustes"), true);
    connect(arrow, &QToolButton::clicked, all, &QAbstractButton::click);
    connect(all, &QAbstractButton::clicked, this, &DeskCard::allSettings);
    auto row = new QHBoxLayout;
    row->setContentsMargins(-14, 0, -14, 0);
    row->addWidget(all);
    layout->addLayout(row);
    layout->addStretch();
}
