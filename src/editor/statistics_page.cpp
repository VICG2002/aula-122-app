#include "statistics_page.h"

#include <QLocale>

#include "film_view.h"
#include "theme/fit_text.h"
#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/theme.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QResizeEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

constexpr int kCardWidth = 1040;

QTableWidgetItem* cell(const QString& _text, bool _number = false)
{
    auto item = new QTableWidgetItem(_text);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    if (_number) {
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    return item;
}

/** Celda numérica que se ordena como número. */
QTableWidgetItem* number(double _value, const QString& _text = {})
{
    auto item = cell(_text.isEmpty() ? QString::number(_value) : _text, true);
    item->setData(Qt::UserRole, _value);
    return item;
}

/** Los colores de las gráficas (la misma paleta validada de la película). */
QColor seriesBlue()
{
    return (!Glass::settings().light) ? QColor("#338ced") : QColor("#257de0");
}

void roundedBar(QPainter& _painter, const QRectF& _rect, const QColor& _color)
{
    if (_rect.width() <= 0.5) {
        return;
    }
    QPainterPath path;
    const qreal radius = std::min<qreal>({ 3.0, _rect.width() / 2, _rect.height() / 2 });
    path.addRoundedRect(_rect, radius, radius);
    _painter.fillPath(path, _color);
}

/**
 * Una barra junto al número, del largo de su valor frente al más grande de la columna: la tabla
 * se lee de un vistazo (qué escena dura más, quién habla más) sin perder la cifra exacta.
 */
class BarDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QHash<int, double> maximum; //!< columna → valor más grande
    QHash<int, int> digits;     //!< columna → lo que mide su cifra más larga: todas las barras miden lo mismo
    static constexpr int kLeastBar = 40; //!< más corta no dice nada

    void paint(QPainter* _painter, const QStyleOptionViewItem& _option, const QModelIndex& _index) const override
    {
        QStyledItemDelegate::paint(_painter, _option, _index);
        const double max = maximum.value(_index.column(), 0);
        const QVariant value = _index.data(Qt::UserRole);
        if (max <= 0 || !value.isValid()) {
            return;
        }
        const int textWidth = digits.value(_index.column());
        const QRectF area = QRectF(_option.rect).adjusted(12, 0, -(textWidth + 22), 0);
        if (area.width() < kLeastBar) {
            return;
        }
        const qreal width = area.width() * std::clamp(value.toDouble() / max, 0.0, 1.0);
        _painter->save();
        _painter->setRenderHint(QPainter::Antialiasing);
        const QColor blue = seriesBlue();
        QColor track = _option.palette.color(QPalette::Text);
        track.setAlphaF(0.08);
        const QRectF bar(area.left(), area.center().y() - 4, area.width(), 8);
        roundedBar(*_painter, bar, track);
        roundedBar(*_painter, QRectF(bar.left(), bar.top(), std::max<qreal>(width, 2), bar.height()), blue);
        _painter->restore();
    }
};

/** Cuántas palabras tiene el guion. Lo demás (duración, escenas, momentos…) ya se ve en Película: aquí no se repite. */
class WordCount : public QWidget
{
public:
    explicit WordCount(QWidget* _parent = nullptr)
        : QWidget(_parent)
    {
        setFixedHeight(48);
    }
    void setWords(int _words)
    {
        m_words = _words;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const auto& c = Glass::palette();
        QFont big = Theme::font(Theme::FontRole::Body1);
        big.setPixelSize(28);
        const QString text = QLocale().toString(m_words);
        const int base = 34;
        p.setFont(big);
        p.setPen(c.onBackground);
        p.drawText(QPointF(0, base), text);
        const int x = p.fontMetrics().horizontalAdvance(text) + 10;
        p.setFont(Theme::font(Theme::FontRole::Body2));
        p.setPen(Theme::between(c.onBackground, c.background));
        p.drawText(QPointF(x, base), QObject::tr("palabras"));
    }

private:
    int m_words = 0;
};

/**
 * Reparte el ancho de una tabla para que no se pierda ningún dato: los números piden lo que miden; el texto, lo que
 * mide o lo que quede, y entonces pasa a otro renglón; las barras solo toman lo que sobra. Si ni así cabe, los
 * títulos de las columnas se abrevian (el completo queda en su globo).
 */
void fitColumns(QTableWidget* _table)
{
    const int room = _table->viewport()->width();
    const int columns = _table->columnCount();
    if (room < 50 || _table->rowCount() == 0) {
        return;
    }
    constexpr int kPad = 28;      // el aire de la hoja de estilo y el del estilo
    constexpr int kLeastText = 190;
    constexpr int kBarRoom = BarDelegate::kLeastBar + 6;
    const QStringList full = _table->property("titulos").toStringList();
    const QStringList brief = _table->property("abreviados").toStringList();
    auto delegate = static_cast<BarDelegate*>(_table->itemDelegate());
    const auto bars = delegate->maximum.keys();
    const QFontMetrics metrics(_table->font());
    QVector<int> content(columns), width(columns), word(columns); // word: la palabra más larga, que no se parte
    QVector<bool> text(columns);
    for (int c = 0; c < columns; ++c) {
        text[c] = !_table->item(0, c)->data(Qt::UserRole).isValid();
        for (int row = 0; row < _table->rowCount(); ++row) {
            content[c] = std::max(content[c], metrics.horizontalAdvance(_table->item(row, c)->text()) + kPad);
            if (text[c]) {
                for (const auto& part : _table->item(row, c)->text().split(' ')) {
                    word[c] = std::max(word[c], metrics.horizontalAdvance(part) + kPad);
                }
            }
        }
        delegate->digits.insert(c, content[c] - kPad);
    }
    QFont font = Theme::font(Theme::FontRole::Overline);
    int numbers = 0, texts = 0;
    const auto measure = [&](const QStringList& _titles, int _pad) {
        const QFontMetrics titles(font);
        numbers = texts = 0;
        int least = 0;
        for (int c = 0; c < columns; ++c) {
            width[c] = std::max(content[c], titles.horizontalAdvance(_titles.at(c)) + _pad);
            (text[c] ? texts : numbers) += width[c];
            least += text[c] ? std::min(width[c], std::max(word[c], kLeastText)) : 0;
        }
        return numbers + least <= room;
    };
    const bool roomy = measure(full, 26);
    if (!roomy) {
        font.setLetterSpacing(QFont::AbsoluteSpacing, 0);
        measure(brief, 21);
    }

    int wanted = room >= 700 && roomy && !bars.isEmpty() ? std::min<int>(130, room / 10) * int(bars.size()) : 0;
    if (text.count(true) == 1) {
        wanted = std::clamp(room - numbers - texts, 0, wanted); // un nombre no se parte por alargar una barra
    }
    int left = room - numbers - wanted;
    if (texts > left) {
        // No cabe entero: cada texto cede en proporción, pero al que pide poco no se le quita.
        QVector<int> pending;
        for (int c = 0; c < columns; ++c) {
            if (text[c]) {
                pending.append(c);
            }
        }
        // El primero (el encabezado, el nombre) manda: se lleva hasta seis décimas partes.
        while (!pending.isEmpty()) {
            const int c = pending.takeLast();
            const int most = pending.isEmpty() ? left : left - std::min(width[pending.first()], std::max(word[pending.first()], left * 6 / 10));
            width[c] = std::max(word[c], std::min(width[c], most));
            left -= width[c];
        }
    } else {
        left -= texts;
    }
    left = std::max(0, left + wanted);
    if (!bars.isEmpty() && left / bars.size() >= kBarRoom) {
        const int each = std::min<int>(320, left / int(bars.size()));
        for (int c : bars) {
            width[c] += each;
            left -= each;
        }
    }
    width[int(text.indexOf(true))] += left;

    for (int c = 0; c < columns; ++c) {
        auto title = _table->horizontalHeaderItem(c);
        title->setText(roomy ? full.at(c) : brief.at(c));
        title->setFont(font);
        title->setToolTip(roomy ? QString() : full.at(c));
        const bool bar = bars.contains(c) && width[c] >= content[c] + kBarRoom;
        title->setTextAlignment((text[c] || bar ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter);
        _table->setColumnWidth(c, width[c]);
    }
    int height = 0;
    for (int row = 0; row < _table->rowCount(); ++row) {
        int tall = 0;
        for (int c = 0; c < columns; ++c) {
            if (text[c]) {
                tall = std::max(tall, metrics.boundingRect(QRect(0, 0, width[c] - kPad, 4000), Qt::TextWordWrap,
                                                           _table->item(row, c)->text()).height());
            }
        }
        _table->setRowHeight(row, std::max(42, tall + 20));
        height += _table->rowHeight(row);
    }
    if (_table->property("entera").toBool()) {
        _table->setFixedHeight(_table->horizontalHeader()->sizeHint().height() + height + 4);
    }
}

QString percent(int _part, int _whole)
{
    return _whole == 0 ? QString("0 %") : QString("%1 %").arg(qRound(100.0 * _part / _whole));
}

} // namespace

StatisticsPage::StatisticsPage(QWidget* _parent)
    : QWidget(_parent)
    , m_card(new QWidget)
    , m_heading(new QLabel(QString()))
    , m_version(new QComboBox)
    , m_tabGroup(new QButtonGroup(this))
    , m_stack(new QStackedWidget)
    , m_summary(new QLabel)
{
    m_version->setCursor(Qt::PointingHandCursor);
    m_version->setToolTip(tr("La versión del guion"));

    m_heading->hide(); // el título va en la hoja
    m_heading->setParent(this);
    auto tabs = new QHBoxLayout;
    tabs->setSpacing(6);
    const QStringList names = { tr("Película"), tr("Escenas"), tr("Locaciones"), tr("Reparto"),
                                tr("Texto"), tr("Tiempo") };
    for (int i = 0; i < names.size(); ++i) {
        auto button = new QPushButton(names.at(i));
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
        m_tabGroup->addButton(button, i);
        tabs->addWidget(button);
        m_tabs.append(button);
    }
    tabs->addStretch();
    m_header = new QBoxLayout(QBoxLayout::LeftToRight);
    m_header->setSpacing(12);
    m_header->addLayout(tabs, 1);
    m_header->addWidget(m_version);
    PageSheet::setIdealSize(this, 1560);
    m_tabGroup->button(0)->setChecked(true);

    // Texto: cuántas palabras y, debajo, por tipo de párrafo.
    auto summary = new QWidget;
    auto summaryLayout = new QVBoxLayout(summary);
    summaryLayout->setContentsMargins(0, Theme::px8, 0, 0);
    summaryLayout->setSpacing(Theme::px16);
    m_figures = new WordCount;
    summaryLayout->addWidget(m_figures);
    // El resumen en texto ya no se ve (lo dicen las tarjetas), pero sigue para copiarlo y probarlo.
    m_summary->setParent(this);
    m_summary->hide();
    m_blocks = makeTable({ tr("Párrafo"), tr("Palabras"), tr("Veces"), tr("%") });
    m_blocks->setProperty("entera", true); // se ve completa: se desplaza la pestaña, no la tabla
    m_blocks->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    summaryLayout->addWidget(m_blocks);
    summaryLayout->addStretch();
    // Todo junto se desplaza: con la ventana baja, la tabla se encimaba en las barras (22-dic).
    auto summaryScroll = new QScrollArea;
    summaryScroll->setWidget(summary);
    summaryScroll->setWidgetResizable(true);
    summaryScroll->setFrameShape(QFrame::NoFrame);
    summaryScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    summaryScroll->viewport()->setAutoFillBackground(false);
    summary->setAutoFillBackground(false);

    m_scenes = makeTable({ tr("#"), tr("Encabezado"), tr("Página"), tr("Personajes"),
                           tr("Duración") },
                         { tr("#"), tr("Encabezado"), tr("Pág."), tr("Personajes"), tr("Dura") });
    m_locations = makeTable({ tr("Locación"), tr("Escenas"), tr("Primera página"),
                              tr("Duración") },
                            { tr("Locación"), tr("Escenas"), tr("1.ª pág."), tr("Dura") });
    m_cast = makeTable({ tr("Personaje"), tr("Menciones"), tr("Palabras"), tr("Diálogos"),
                         tr("Escenas habladas"), tr("Escenas sin hablar"), tr("Escenas") },
                       { tr("Personaje"), tr("Menc."), tr("Palabras"), tr("Diál."), tr("Habla"), tr("Calla"), tr("Escenas") });
    // La película a la vista, con su propio desplazamiento.
    m_film = new FilmView;
    auto filmScroll = new QScrollArea;
    filmScroll->setWidget(m_film);
    filmScroll->setWidgetResizable(true);
    filmScroll->setFrameShape(QFrame::NoFrame);
    filmScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    filmScroll->viewport()->setAutoFillBackground(false);
    m_film->setAutoFillBackground(false);
    connect(m_film, &FilmView::sceneClicked, this,
            [this](int _number) { emit sceneActivated(m_file, _number); });
    m_stack->addWidget(filmScroll);
    m_stack->addWidget(m_scenes);
    m_stack->addWidget(m_locations);
    m_stack->addWidget(m_cast);
    m_stack->addWidget(summaryScroll);
    // El tiempo de trabajo: escribiendo y pensando, por día y por lugar (de todo el proyecto).
    m_time = new TimeView;
    auto timeScroll = new QScrollArea;
    timeScroll->setWidget(m_time);
    timeScroll->setWidgetResizable(true);
    timeScroll->setFrameShape(QFrame::NoFrame);
    timeScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    timeScroll->viewport()->setAutoFillBackground(false);
    m_time->setAutoFillBackground(false);
    m_stack->addWidget(timeScroll);
    connect(m_tabGroup, &QButtonGroup::idClicked, m_stack, [this](int _tab) {
        m_stack->setCurrentIndex(_tab);
        GlassPanel::settleLayouts(m_stack);
    });

    connect(m_scenes, &QTableWidget::cellDoubleClicked, this, [this](int _row, int) {
        emit sceneActivated(m_file, m_scenes->item(_row, 0)->data(Qt::UserRole).toInt());
    });

    auto card = new QVBoxLayout(m_card);
    card->setContentsMargins({});
    card->setSpacing(24);
    card->addLayout(m_header);
    card->addWidget(m_stack, 1);
    m_card->setObjectName("estadisticas");

    auto layout = new QHBoxLayout(this);
    layout->setContentsMargins(42, 12, 42, 34);
    layout->addWidget(m_card, 1);

    connect(m_version, &QComboBox::currentIndexChanged, this, [this](int _index) {
        if (_index < 0 || _index >= m_versions.size()) {
            return;
        }
        m_file = m_versions.at(_index).file;
        refresh();
    });
    connect(Theme::instance(), &Theme::changed, this, &StatisticsPage::applyTheme);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &StatisticsPage::applyTheme);
    applyTheme();
}

void StatisticsPage::resizeEvent(QResizeEvent* _event)
{
    QWidget::resizeEvent(_event);
    const bool narrow = width() < 760; // las seis pestañas y la versión ya no caben en un renglón
    m_header->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    m_header->setAlignment(m_version, narrow ? Qt::AlignLeft : Qt::Alignment());
    const int side = PageSheet::sideMargin(width());
    layout()->setContentsMargins(side, 12, side, narrow ? 20 : 34);
}

bool StatisticsPage::eventFilter(QObject* _object, QEvent* _event)
{
    if (_event->type() == QEvent::Resize) {
        for (auto table : { m_blocks, m_scenes, m_locations, m_cast }) {
            if (table && table->viewport() == _object
                && static_cast<QResizeEvent*>(_event)->size().width() != static_cast<QResizeEvent*>(_event)->oldSize().width()) {
                fitColumns(table);
            }
        }
    }
    return QWidget::eventFilter(_object, _event);
}

QTableWidget* StatisticsPage::makeTable(const QStringList& _headers, const QStringList& _brief)
{
    auto table = new QTableWidget(0, int(_headers.size()));
    table->setHorizontalHeaderLabels(_headers);
    table->setProperty("titulos", _headers);
    table->setProperty("abreviados", _brief.isEmpty() ? _headers : _brief);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table->horizontalHeader()->setMinimumSectionSize(20);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->viewport()->installEventFilter(this);
    table->verticalHeader()->hide();
    table->setShowGrid(false);
    table->setAlternatingRowColors(true);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setFrameShape(QFrame::NoFrame);
    table->setWordWrap(true);
    table->verticalHeader()->setDefaultSectionSize(42);
    table->horizontalHeader()->setHighlightSections(false);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->setFocusPolicy(Qt::NoFocus);
    table->setItemDelegate(new BarDelegate(table));
    return table;
}

void StatisticsPage::setVersions(const QVector<Version>& _versions, const QString& _current,
                                 const Compute& _compute)
{
    m_versions = _versions;
    m_compute = _compute;
    const QSignalBlocker blocker(m_version);
    m_version->clear();
    int current = int(_versions.size()) - 1;
    for (int i = 0; i < _versions.size(); ++i) {
        m_version->addItem(_versions.at(i).label);
        if (_versions.at(i).file == _current) {
            current = i;
        }
    }
    m_version->setVisible(_versions.size() > 1);
    m_version->setCurrentIndex(current);
    m_file = current >= 0 ? _versions.at(current).file : QString();
    refresh();
}

void StatisticsPage::refresh()
{
    if (!m_compute || m_file.isEmpty()) {
        show(Statistics::Report());
        return;
    }
    show(m_compute(m_file));
}

void StatisticsPage::show(const Statistics::Report& _report)
{
    using Manuscript::Block;
    const auto& c = Glass::palette();
    const QString muted = Theme::between(c.onBackground, c.background).name();
    auto line = [&](const QString& _label, const QString& _value) {
        return QString("<tr><td style='color:%1; padding: 3px 24px 3px 0;'>%2</td>"
                       "<td style='padding: 3px 0;'>%3</td></tr>")
            .arg(muted, _label.toHtmlEscaped(), _value.toHtmlEscaped());
    };
    auto join = [](const QMap<QString, int>& _counts) {
        QStringList parts;
        // De más a menos.
        QList<QPair<int, QString>> sorted;
        for (auto it = _counts.cbegin(); it != _counts.cend(); ++it) {
            sorted.append({ it.value(), it.key() });
        }
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const auto& _a, const auto& _b) { return _a.first > _b.first; });
        for (const auto& [count, name] : std::as_const(sorted)) {
            parts.append(QString("%1 %2").arg(name).arg(count));
        }
        return parts.isEmpty() ? QString("—") : parts.join("  ·  ");
    };
    QString html = "<table>";
    html += line(tr("Duración"), Statistics::duration(_report.pages));
    html += line(tr("Páginas"), QString::number(_report.pages, 'f', 1));
    html += line(tr("Palabras"), QString::number(_report.words));
    html += line(tr("Escenas"), QString::number(_report.scenes.size()));
    html += line(tr("Locaciones"), QString::number(_report.locations.size()));
    html += line(tr("Personajes"),
                 tr("%1 con diálogo, %2 sin diálogo")
                     .arg(_report.speakingCharacters())
                     .arg(_report.nonspeakingCharacters()));
    html += line(tr("Interior / exterior"), join(_report.intros));
    html += line(tr("Momento del día"), join(_report.times));
    html += "</table>";
    m_summary->setText(html);
    static_cast<WordCount*>(m_figures)->setWords(_report.words);
    m_film->setReport(_report);

    m_blocks->setSortingEnabled(false);
    m_blocks->setRowCount(int(_report.blocks.size()));
    for (int i = 0; i < _report.blocks.size(); ++i) {
        const auto& block = _report.blocks.at(i);
        m_blocks->setItem(i, 0, cell(Manuscript::blockDisplayName(block.type)));
        m_blocks->setItem(i, 1, number(block.words));
        m_blocks->setItem(i, 2, number(block.paragraphs));
        m_blocks->setItem(i, 3, number(block.words, percent(block.words, _report.words)));
    }
    m_scenes->setSortingEnabled(false);
    m_scenes->setRowCount(int(_report.scenes.size()));
    for (int i = 0; i < _report.scenes.size(); ++i) {
        const auto& scene = _report.scenes.at(i);
        auto numberCell = number(scene.number);
        numberCell->setData(Qt::UserRole, scene.number);
        m_scenes->setItem(i, 0, numberCell);
        m_scenes->setItem(i, 1, cell(scene.heading));
        m_scenes->setItem(i, 2, number(scene.page));
        m_scenes->setItem(i, 3, cell(scene.characters.join(", ")));
        m_scenes->setItem(i, 4, number(scene.length, Statistics::duration(scene.length)));
    }

    m_locations->setRowCount(int(_report.locations.size()));
    for (int i = 0; i < _report.locations.size(); ++i) {
        const auto& location = _report.locations.at(i);
        m_locations->setItem(i, 0, cell(location.name));
        m_locations->setItem(i, 1, number(location.scenes));
        m_locations->setItem(i, 2, number(location.firstPage));
        m_locations->setItem(i, 3, number(location.length, Statistics::duration(location.length)));
    }

    m_cast->setRowCount(int(_report.characters.size()));
    for (int i = 0; i < _report.characters.size(); ++i) {
        const auto& character = _report.characters.at(i);
        m_cast->setItem(i, 0, cell(character.name));
        m_cast->setItem(i, 1, number(character.mentions));
        m_cast->setItem(i, 2, number(character.words));
        m_cast->setItem(i, 3, number(character.dialogues));
        m_cast->setItem(i, 4, number(character.speakingScenes));
        m_cast->setItem(i, 5, number(character.nonspeakingScenes));
        m_cast->setItem(i, 6, number(character.totalScenes()));
    }

    // Las barras: cada columna contra su valor más grande.
    const auto bars = [](QTableWidget* _table, const QList<int>& _columns) {
        auto delegate = static_cast<BarDelegate*>(_table->itemDelegate());
        delegate->maximum.clear();
        for (int column : _columns) {
            double max = 0;
            for (int row = 0; row < _table->rowCount(); ++row) {
                if (auto item = _table->item(row, column)) {
                    max = std::max(max, item->data(Qt::UserRole).toDouble());
                }
            }
            delegate->maximum.insert(column, max);
        }
    };
    bars(m_scenes, { 4 });
    bars(m_locations, { 1, 3 });
    bars(m_cast, { 2, 3, 6 });
    bars(m_blocks, { 3 });
    for (auto table : { m_blocks, m_scenes, m_locations, m_cast }) {
        fitColumns(table);
    }
}

void StatisticsPage::applyTheme()
{
    const auto& c = Glass::palette();
    const QString muted = Theme::between(c.onBackground, c.background).name();
    m_summary->setFont(Theme::font(Theme::FontRole::Body1));
    QFont chip = Theme::formFieldFont();
    chip.setPixelSize(14);
    m_version->setFont(chip);
    m_version->setStyleSheet(Glass::fieldStyleSheet());
    for (auto button : std::as_const(m_tabs)) {
        button->setObjectName("chip");
        button->setFont(chip);
        button->setStyleSheet(Glass::styleSheet());
    }
    const QString table
        = QStringLiteral("QTableWidget { background: transparent; alternate-background-color: %1; color: %2;"
                         " selection-background-color: %3; selection-color: %4; border: none; }"
                         "QTableWidget::item { padding: 0 10px; }"
                         "QHeaderView { background: transparent; border: none; }"
                         "QHeaderView::section { background: transparent; color: %5; border: none;"
                         " border-bottom: 1px solid %6; padding: 8px 10px; }")
              .arg(Glass::settings().light ? "rgba(20, 30, 50, 12)" : "rgba(0, 0, 0, 30)", c.onBackground.name(),
                   c.accent.name(), c.onAccent.name(), muted, Glass::css(Glass::line()));
    for (auto widget : { m_blocks, m_scenes, m_locations, m_cast }) {
        widget->setStyleSheet(table);
        widget->setFont(Theme::font(Theme::FontRole::Body2));
        widget->horizontalHeader()->setFont(Theme::font(Theme::FontRole::Overline));
        fitColumns(widget);
    }
}

void StatisticsPage::setHabits(const WorkTime::Habits& _habits)
{
    m_time->setHabits(_habits);
}

void StatisticsPage::setWorkTime(const QVector<WorkTime::Day>& _days, int _sessionWriting, int _sessionThinking,
                                 const QMap<QString, WorkTime::Time>& _sessionPlaces,
                                 const QMap<QString, Place>& _names)
{
    m_time->setData(_days, { _sessionWriting, _sessionThinking }, _sessionPlaces, _names);
}
