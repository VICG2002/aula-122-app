#include "suggestions.h"

#include "storage/project_folder.h"
#include "theme/glass.h"
#include "theme/glass_menu.h"
#include "theme/theme.h"
#include "theme/widgets.h"

#include <QHash>
#include <QScreen>

#include <algorithm>

namespace Suggestions {

namespace {

/** Para comparar: sin acentos y en mayúsculas. */
QString plain(const QString& _text)
{
    return ProjectFolder::withoutAccents(_text).toUpper().simplified();
}

/** Ordena por cuántas veces se usa (más primero) y, a la par, por orden alfabético. */
QStringList ranked(const QStringList& _used, const QStringList& _extra, const QString& _prefix,
                   bool _alphabeticalTies)
{
    const QString prefix = plain(_prefix);
    QHash<QString, int> count;  // clave sin acentos → veces
    QHash<QString, QString> shown; // clave → como se escribe
    QStringList order;
    const auto add = [&](const QString& _text, int _times) {
        const QString text = _text.simplified();
        const QString key = plain(text);
        if (key.isEmpty() || !key.startsWith(prefix) || key == prefix) {
            return;
        }
        if (!shown.contains(key)) {
            shown.insert(key, text);
            order.append(key);
        }
        count[key] += _times;
    };
    for (const QString& text : _used) {
        add(text, 1);
    }
    for (const QString& text : _extra) {
        add(text, 0);
    }
    std::stable_sort(order.begin(), order.end(), [&](const QString& _a, const QString& _b) {
        if (count.value(_a) != count.value(_b)) {
            return count.value(_a) > count.value(_b);
        }
        return _alphabeticalTies && QString::localeAwareCompare(_a, _b) < 0;
    });
    QStringList result;
    for (const QString& key : std::as_const(order)) {
        result.append(shown.value(key));
    }
    return result;
}

} // namespace

QStringList defaultExtensions()
{
    return { "V.O.", "O.C.", "O.S.", "CONT.", "POR TELÉFONO" };
}

QStringList names(const QStringList& _used, const QStringList& _known, const QString& _prefix,
                  int _limit)
{
    QStringList upper;
    for (const QString& name : _known) {
        upper.append(name.toUpper());
    }
    return ranked(_used, upper, _prefix, true).mid(0, _limit);
}

QStringList extensions(const QStringList& _used, const QString& _prefix)
{
    return ranked(_used, defaultExtensions(), _prefix, false);
}

Popup::Popup()
    : QListWidget(nullptr)
{
    setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFocusPolicy(Qt::NoFocus);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setUniformItemSizes(true);
    setMouseTracking(true);
    setFrameShape(QFrame::NoFrame);
    viewport()->setAutoFillBackground(false);
    GlassMenu::prepare(this);
    connect(this, &QListWidget::itemClicked, this,
            [this](QListWidgetItem* _item) { emit chosen(_item->text()); });
}

void Popup::showItems(const QStringList& _items, const QPoint& _globalTopLeft, const QFont& _font, QWidget* _host)
{
    if (_items.isEmpty()) {
        hide();
        return;
    }
    // Vidrio, con la misma orilla y el mismo aire que los demás menús.
    setStyleSheet(QStringLiteral("QListWidget { background: transparent; color: %1; border: none; padding: 8px 0; outline: none; }"
                                 "QListWidget::item { padding: 6px 14px; margin: 1px 8px; border-radius: %2px; }"
                                 "QListWidget::item:selected { background: %3; color: %1; }"
                                 "QListWidget::item:hover:!selected { background: %4; }")
                      .arg(Glass::css(Glass::ink())).arg(Widgets::kItemRadius)
                      .arg(Glass::css(Glass::on()), Glass::css(Glass::hover())));
    setFont(_font);
    const QString previous = current();
    clear();
    addItems(_items);
    const auto found = findItems(previous, Qt::MatchExactly);
    setCurrentRow(found.isEmpty() ? 0 : row(found.first()));

    const QFontMetrics metrics(_font);
    int widest = 0;
    for (const QString& text : _items) {
        widest = qMax(widest, metrics.horizontalAdvance(text));
    }
    const int rows = qMin<int>(_items.size(), 8);
    const int rowHeight = qMax(sizeHintForRow(0), metrics.height() + 14);
    const QRect before = isVisible() ? geometry() : QRect();
    resize(qMax(180, widest + 64), rows * rowHeight + 20);
    QPoint position = _globalTopLeft;
    // Si no cabe abajo, va arriba del renglón.
    if (auto screen = QGuiApplication::screenAt(_globalTopLeft)) {
        const QRect area = screen->availableGeometry();
        if (position.y() + height() > area.bottom()) {
            position.ry() -= height() + metrics.height() + 8;
        }
        position.setX(qMin(position.x(), area.right() - width()));
    }
    move(position);
    if (geometry() != before) {
        GlassMenu::lookThrough(this, _host);
    }
    show();
    raise();
}

void Popup::moveSelection(int _delta)
{
    if (count() == 0) {
        return;
    }
    setCurrentRow((currentRow() + _delta + count()) % count());
}

QString Popup::current() const
{
    return currentItem() ? currentItem()->text() : QString();
}

} // namespace Suggestions
