#pragma once

#include <QLayout>
#include <QWidget>

/** Pone una cosa tras otra y baja de renglón cuando ya no cabe (los chips). */
class FlowLayout : public QLayout
{
public:
    explicit FlowLayout(int _gap = 8, QWidget* _parent = nullptr)
        : QLayout(_parent)
        , m_gap(_gap)
    {
        setContentsMargins({});
    }
    ~FlowLayout() override
    {
        qDeleteAll(m_items);
    }
    void addItem(QLayoutItem* _item) override { m_items.append(_item); }
    int count() const override { return int(m_items.size()); }
    QLayoutItem* itemAt(int _index) const override { return m_items.value(_index); }
    QLayoutItem* takeAt(int _index) override
    {
        return _index >= 0 && _index < m_items.size() ? m_items.takeAt(_index) : nullptr;
    }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int _width) const override { return arrange(QRect(0, 0, _width, 0), true); }
    void setGeometry(const QRect& _rect) override
    {
        QLayout::setGeometry(_rect);
        arrange(_rect, false);
    }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override
    {
        QSize size;
        for (auto item : m_items) {
            size = size.expandedTo(item->minimumSize());
        }
        return size;
    }

private:
    int arrange(const QRect& _rect, bool _measure) const
    {
        int x = _rect.x(), y = _rect.y(), row = 0;
        for (auto item : m_items) {
            if (item->isEmpty()) {
                continue; // escondido
            }
            const QSize size = item->sizeHint();
            if (x > _rect.x() && x + size.width() > _rect.x() + _rect.width()) {
                x = _rect.x();
                y += row + m_gap;
                row = 0;
            }
            if (!_measure) {
                item->setGeometry(QRect(QPoint(x, y), size));
            }
            x += size.width() + m_gap;
            row = std::max(row, size.height());
        }
        return y + row - _rect.y();
    }

    QList<QLayoutItem*> m_items;
    int m_gap;
};
