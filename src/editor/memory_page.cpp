#include "memory_page.h"

#include "storage/project_folder.h"
#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/theme.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace {
constexpr auto kIconDots = u8"\U000f01d8";
constexpr int kSide = 272;
constexpr int kSideTight = 238;
/** Con menos ancho la lista se angosta; con menos todavía, pasa arriba de la ficha. */
constexpr int kTight = 900;
constexpr int kStacked = 700;
} // namespace

void GlassTree::drawRow(QPainter* _painter, const QStyleOptionViewItem& _option, const QModelIndex& _index) const
{
    const bool selected = selectionModel() && selectionModel()->isSelected(_index);
    const QPoint mouse = viewport()->mapFromGlobal(QCursor::pos());
    const QRect row(0, _option.rect.top(), viewport()->width(), _option.rect.height());
    if (selected || (viewport()->underMouse() && row.contains(mouse))) {
        _painter->save();
        _painter->setRenderHint(QPainter::Antialiasing);
        _painter->setPen(Qt::NoPen);
        _painter->setBrush(selected ? Glass::on() : Glass::hover());
        _painter->drawRoundedRect(QRectF(row).adjusted(8, 1, -6, -1), 14, 14);
        _painter->restore();
    }
    QStyleOptionViewItem plain = _option;
    plain.showDecorationSelected = false;
    plain.palette.setColor(QPalette::Highlight, Qt::transparent);
    QTreeWidget::drawRow(_painter, plain, _index);
}

MemoryPage::MemoryPage(QTreeWidget* _tree, QWidget* _ficha, QWidget* _parent)
    : QWidget(_parent)
    , m_tree(_tree)
    , m_ficha(_ficha)
{
    m_side = new QWidget;
    auto side = new QVBoxLayout(m_side);
    side->setContentsMargins(0, 0, 0, 0);
    side->setSpacing(0);
    auto chips = new QHBoxLayout;
    chips->setContentsMargins(12, 0, 0, 0);
    chips->setSpacing(6);
    auto group = new QButtonGroup(this);
    const QList<QPair<QString, QString>> names = {
        { ProjectFolder::kCharactersFolder, tr("Personajes") },
        { ProjectFolder::kLocationsFolder, tr("Locaciones") },
    };
    for (const auto& [folder, name] : names) {
        auto chip = new QPushButton(name);
        chip->setObjectName("chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
        chip->setProperty("carpeta", folder);
        group->addButton(chip);
        chips->addWidget(chip);
        m_chips.append(chip);
        connect(chip, &QPushButton::clicked, this, [this, folder = folder] {
            m_search->clear();
            emit folderChosen(folder);
        });
    }
    chips->addStretch();
    m_top = new QBoxLayout(QBoxLayout::TopToBottom);
    m_top->setSpacing(18);
    m_top->addLayout(chips);
    side->addLayout(m_top);

    auto tools = new QHBoxLayout;
    tools->setContentsMargins(12, 0, 0, 0);
    tools->setSpacing(2);
    m_search = new QLineEdit;
    m_search->setObjectName("buscarFicha");
    m_search->setPlaceholderText(tr("Buscar"));
    m_search->setMinimumHeight(40);
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, &MemoryPage::filter);
    m_add = new QToolButton;
    m_add->setObjectName("nuevaFicha");
    m_add->setText(QString::fromUtf8(Theme::kIconCreate));
    m_more = new QToolButton;
    m_more->setText(QString::fromUtf8(kIconDots));
    m_more->setToolTip(tr("Más"));
    for (auto button : { m_add, m_more }) {
        button->setFixedSize(38, 38);
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
    }
    connect(m_add, &QToolButton::clicked, this, [this] { emit newEntryRequested(m_folder); });
    connect(m_more, &QToolButton::clicked, this,
            [this] { emit menuRequested(m_more->mapToGlobal(QPoint(0, m_more->height() + 4))); });
    tools->addWidget(m_search, 1);
    tools->addWidget(m_add);
    tools->addWidget(m_more);
    m_top->addLayout(tools, 1);
    side->addSpacing(12);
    m_tree->setParent(m_side);
    side->addWidget(m_tree, 1);

    m_empty = new QLabel(tr("Aquí van las fichas de tus personajes y locaciones.\nCrea la primera con el botón de más."));
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    m_empty->hide();

    m_layout = new QBoxLayout(QBoxLayout::LeftToRight, this);
    m_layout->setContentsMargins(30, 12, 0, 20);
    m_layout->setSpacing(0);
    m_layout->addWidget(m_side);
    m_layout->addWidget(m_ficha, 1);
    m_layout->addWidget(m_empty, 1);
    m_ficha->show();
    m_tree->show();
    PageSheet::setIdealSize(this, 1360, 960);
    connect(Theme::instance(), &Theme::changed, this, &MemoryPage::applyTheme);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &MemoryPage::applyTheme);
    applyTheme();
}

void MemoryPage::applyTheme()
{
    m_side->setStyleSheet(Glass::styleSheet());
    QFont font = Theme::formFieldFont();
    font.setPixelSize(14);
    for (auto chip : std::as_const(m_chips)) {
        chip->setFont(font);
    }
    m_search->setFont(font);
    m_tree->setFont(font);
    for (auto button : { m_add, m_more }) {
        button->setFont(Theme::iconFont(21));
        button->setStyleSheet("QToolButton { border-radius: 19px; padding: 0; }");
    }
    m_empty->setFont(Theme::formFieldFont());
    m_empty->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(Glass::css(Glass::mute())));
    m_tree->setStyleSheet(
        QStringLiteral("QTreeWidget { background: transparent; color: %1; outline: none; border: none;"
                       " selection-background-color: transparent; show-decoration-selected: 0; }"
                       "QTreeWidget::item { padding: 11px 6px; border: none; border-radius: 14px; }"
                       "QTreeWidget::item:hover, QTreeWidget::item:selected { background: transparent; color: %1; }"
                       "QTreeWidget::branch, QTreeWidget::branch:selected, QTreeWidget::branch:hover { background: transparent; }")
            .arg(Glass::css(Glass::ink())));
    m_tree->viewport()->setAutoFillBackground(false);
}

void MemoryPage::setFolders(const QList<QPair<QString, QTreeWidgetItem*>>& _folders)
{
    m_folders = _folders;
    for (auto chip : std::as_const(m_chips)) {
        const QString folder = chip->property("carpeta").toString();
        const bool there = std::any_of(m_folders.cbegin(), m_folders.cend(),
                                       [&](const auto& _f) { return _f.first == folder; });
        chip->setVisible(there && m_folders.size() > 1);
    }
    setFolder(m_folder);
}

void MemoryPage::setFolder(const QString& _folder)
{
    QTreeWidgetItem* root = nullptr;
    for (const auto& [folder, item] : std::as_const(m_folders)) {
        if (!root || folder == _folder) {
            root = item;
            m_folder = folder;
        }
    }
    m_tree->setRootIndex(root ? m_tree->indexFromItem(root) : QModelIndex());
    for (auto chip : std::as_const(m_chips)) {
        chip->setChecked(chip->property("carpeta").toString() == m_folder);
    }
    m_add->setToolTip(m_folder == QLatin1String(ProjectFolder::kLocationsFolder) ? tr("Nueva locación")
                                                                                 : tr("Nuevo personaje"));
    filter();
}

void MemoryPage::setHasFicha(bool _has)
{
    m_ficha->setVisible(_has);
    m_empty->setVisible(!_has);
}

void MemoryPage::filter()
{
    const QString needle = ProjectFolder::nameKey(m_search->text());
    // Se ve lo que coincide y lo que lo contiene; sin nada escrito, todo.
    const std::function<bool(QTreeWidgetItem*)> show = [&](QTreeWidgetItem* _item) {
        bool any = needle.isEmpty() || ProjectFolder::nameKey(_item->text(0)).contains(needle);
        if (_item->childCount() > 0) {
            bool inside = false;
            for (int i = 0; i < _item->childCount(); ++i) {
                inside = show(_item->child(i)) || inside;
            }
            any = any || inside;
            if (inside && !needle.isEmpty()) {
                const bool blocked = m_tree->blockSignals(true); // no es algo que se recuerde
                _item->setExpanded(true);
                m_tree->blockSignals(blocked);
            }
        }
        _item->setHidden(!any);
        return any;
    };
    for (const auto& [folder, item] : std::as_const(m_folders)) {
        if (folder == m_folder) {
            for (int i = 0; i < item->childCount(); ++i) {
                show(item->child(i));
            }
        }
    }
}

void MemoryPage::resizeEvent(QResizeEvent* _event)
{
    QWidget::resizeEvent(_event);
    const bool stacked = width() < kStacked;
    m_layout->setDirection(stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    m_top->setDirection(stacked ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    m_layout->setContentsMargins(stacked ? 16 : 30, 12, 0, 20);
    if (stacked) {
        m_side->setMinimumWidth(0);
        m_side->setMaximumWidth(QWIDGETSIZE_MAX);
        m_side->setFixedHeight(std::min(232, height() * 9 / 20)); // cuatro fichas enteras
        m_layout->setSpacing(10);
    } else {
        m_layout->setSpacing(0);
        m_side->setMinimumHeight(0);
        m_side->setMaximumHeight(QWIDGETSIZE_MAX);
        m_side->setFixedWidth(width() < kTight ? kSideTight : kSide);
    }
}
