#include "pane_bar.h"
#include "marker.h"
#include "theme/glass.h"
#include "theme/motion.h"
#include "page_view.h"
#include "pdf_pages.h"

#include "theme/theme.h"
#include "theme/widgets.h"

#include <QComboBox>
#include <QGraphicsDropShadowEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolButton>
#include <QTimer>
#include <QFontDatabase>
#include <QMenu>
#include <QSettings>

namespace {

constexpr int kFloatingMargin = Menus::kBarTop;
constexpr auto kIconMagnify = u8"\U000f0349";
constexpr auto kIconClose = u8"\U000f0156";


/** El atajo de STARC de cada bloque, para mostrarlo junto a su nombre. */
QString shortcutText(Manuscript::Block _block)
{
    using Manuscript::Block;
    int key = 0;
    switch (_block) {
    case Block::SceneHeading: key = Qt::Key_1; break;
    case Block::Action: key = Qt::Key_3; break;
    case Block::Character: key = Qt::Key_4; break;
    case Block::Parenthetical: key = Qt::Key_5; break;
    case Block::Dialogue: key = Qt::Key_6; break;
    case Block::Shot: key = Qt::Key_8; break;
    case Block::Transition: key = Qt::Key_9; break;
    case Block::TitleMain: key = Qt::SHIFT | Qt::Key_U; break;
    case Block::TitleLeft: key = Qt::Key_L; break;
    case Block::TitleCenter: key = Qt::Key_E; break;
    case Block::TitleRight: key = Qt::Key_R; break;
    default: return {};
    }
    return QKeySequence(Qt::CTRL | key).toString(QKeySequence::NativeText);
}

/** Los bloques que se pueden elegir en cada tipo de documento, en el orden de STARC. */

} // namespace

/**
 * El disquete de guardar: verde si todo está guardado, rojo si hay cambios sin guardar.
 * Cuerpo con la esquina superior derecha cortada, la ventanilla metálica arriba (con su
 * corredera) y la etiqueta blanca abajo.
 */
QPixmap PaneBar::saveMark(bool _saved, const QSize& _size, qreal _ratio)
{
    QPixmap pixmap(_size * _ratio);
    pixmap.setDevicePixelRatio(_ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor color = _saved ? QColor("#3DBE6A") : QColor("#E5484D");
    const QRectF r = QRectF(QPointF(0, 0), QSizeF(_size)).adjusted(1.5, 1.5, -1.5, -1.5);
    const qreal w = r.width();
    const qreal h = r.height();
    const qreal radius = w * 0.1;
    const qreal cut = w * 0.22;

    // Cuerpo: rectángulo redondeado con la esquina superior derecha en chaflán.
    QPainterPath body;
    body.moveTo(r.left() + radius, r.top());
    body.lineTo(r.right() - cut, r.top());
    body.lineTo(r.right(), r.top() + cut);
    body.lineTo(r.right(), r.bottom() - radius);
    body.quadTo(r.bottomRight(), QPointF(r.right() - radius, r.bottom()));
    body.lineTo(r.left() + radius, r.bottom());
    body.quadTo(r.bottomLeft(), QPointF(r.left(), r.bottom() - radius));
    body.lineTo(r.left(), r.top() + radius);
    body.quadTo(r.topLeft(), QPointF(r.left() + radius, r.top()));
    body.closeSubpath();
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPath(body);

    // Ventanilla metálica arriba, con su corredera.
    const QRectF shutter(r.left() + w * 0.24, r.top(), w * 0.46, h * 0.32);
    painter.setBrush(color.darker(150));
    painter.drawRect(shutter);
    painter.setBrush(color.lighter(135));
    painter.drawRect(QRectF(shutter.left() + shutter.width() * 0.62, shutter.top() + h * 0.05,
                            shutter.width() * 0.2, shutter.height() - h * 0.1));

    // Etiqueta blanca abajo, con dos renglones.
    const QRectF label(r.left() + w * 0.16, r.top() + h * 0.5, w * 0.68, h * 0.42);
    painter.setBrush(QColor("#FDFBD4"));
    painter.drawRoundedRect(label, w * 0.05, w * 0.05);
    QPen line(color.darker(120), qMax<qreal>(1.0, w * 0.06), Qt::SolidLine, Qt::RoundCap);
    painter.setPen(line);
    for (const qreal y : { 0.36, 0.66 }) {
        const qreal ly = label.top() + label.height() * y;
        painter.drawLine(QPointF(label.left() + label.width() * 0.18, ly),
                         QPointF(label.right() - label.width() * 0.18, ly));
    }
    return pixmap;
}


namespace {

constexpr auto kTextToolsKey = "hojas/letra-abierta";

/** Tipografías de libro y de máquina para novela y poema: solo las instaladas. */
QStringList bookFonts()
{
    static QStringList fonts;
    if (fonts.isEmpty()) {
        const QStringList wanted = { "Times New Roman", "Georgia", "Baskerville", "Garamond", "EB Garamond",
                                     "Palatino", "Hoefler Text", "Iowan Old Style", "Charter", "Didot",
                                     "Helvetica Neue", "Avenir Next", "Gill Sans", "Courier New",
                                     "American Typewriter" };
        const QStringList installed = QFontDatabase::families();
        for (const QString& family : wanted) {
            if (installed.contains(family)) {
                fonts.append(family);
            }
        }
    }
    return fonts;
}

const QList<int> kDocumentSizes = { 10, 11, 12, 13, 14, 16, 18, 20, 24 };

/** Tres puntos (más opciones) o los renglones de una alineación, pintados en el color del texto. */
QIcon drawnIcon(int _which, const QColor& _color)
{
    constexpr int kSide = 18;
    QPixmap pixmap((QSizeF(kSide, kSide) * Widgets::iconRatio()).toSize());
    pixmap.setDevicePixelRatio(Widgets::iconRatio());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    if (_which == 0) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(_color);
        for (int i = 0; i < 3; ++i) {
            painter.drawEllipse(QPointF(4.5 + i * 4.5, kSide / 2.0), 1.6, 1.6);
        }
        return QIcon(pixmap);
    }
    painter.setPen(QPen(_color, 1.5, Qt::SolidLine, Qt::RoundCap));
    const qreal widths[] = { 12, 8, 12, 9 };
    for (int i = 0; i < 4; ++i) {
        const qreal w = widths[i];
        const qreal x = _which == 1 ? 3 : _which == 2 ? (kSide - w) / 2 : kSide - 3 - w;
        const qreal y = 4.5 + i * 3;
        painter.drawLine(QPointF(x, y), QPointF(x + w, y));
    }
    return QIcon(pixmap);
}

} // namespace

PaneBar::PaneBar(PageView* _view)
    : QFrame(_view)
    , m_view(_view)
    , m_searchButton(new QToolButton(this))
    , m_searchField(new QLineEdit(this))
    , m_searchCount(new QLabel(this))
    , m_name(new QLabel(this))
    , m_blockChooser(new QComboBox(this))
    , m_saveMark(new Motion::IconSwap(this))
    , m_close(new QToolButton(this))
{
    setObjectName("widgetFlotante");
    m_searchButton->setText(QString::fromUtf8(kIconMagnify));
    m_searchButton->setToolTip(tr("Buscar (⌘F)"));
    m_searchButton->setCursor(Qt::PointingHandCursor);
    m_searchButton->setFocusPolicy(Qt::NoFocus);
    m_searchField->setPlaceholderText(tr("Buscar"));
    m_searchField->setClearButtonEnabled(true);
    m_searchField->setFixedWidth(180);
    m_searchField->hide();
    m_searchCount->hide();
    m_name->hide();
    m_name->setMaximumWidth(220);
    m_close->setText(QString::fromUtf8(kIconClose));
    m_close->setToolTip(tr("Cerrar la comparación"));
    m_close->setCursor(Qt::PointingHandCursor);
    m_close->setFocusPolicy(Qt::NoFocus);
    m_close->hide();
    m_blockChooser->setFocusPolicy(Qt::NoFocus);
    m_blockChooser->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_blockChooser->setToolTip(tr("Tipo de bloque"));
    m_blockChooser->setCursor(Qt::PointingHandCursor);

    auto layout = new QHBoxLayout(this);
    layout->addWidget(m_searchButton);
    layout->addWidget(m_searchField);
    layout->addWidget(m_searchCount);
    layout->addWidget(m_name);
    layout->addWidget(m_blockChooser);
    m_moreButton = new QToolButton(this);
    m_moreButton->setObjectName("botonMasHoja");
    m_moreButton->setCursor(Qt::PointingHandCursor);
    m_moreButton->setFocusPolicy(Qt::NoFocus);
    m_moreButton->setCheckable(true);
    m_moreButton->hide();
    connect(m_moreButton, &QToolButton::clicked, this, [this] { setTextToolsOpen(!m_textOpen); });
    layout->addWidget(m_moreButton);
    m_markerButton = new QToolButton(this);
    m_markerButton->setObjectName("marcatextos");
    m_markerButton->setCheckable(true);
    m_markerButton->setToolTip(tr("Marcatextos: clic y arrastrar sobre el texto (Esc lo deja)"));
    connect(m_markerButton, &QToolButton::clicked, Marker::instance(), &Marker::toggle);
    m_inkButton = new QToolButton(this);
    m_inkButton->setObjectName("tintaMarcatextos");
    m_inkButton->setToolTip(tr("Color del marcatextos"));
    m_inkButton->setPopupMode(QToolButton::InstantPopup);
    auto inks = new QMenu(m_inkButton);
    connect(inks, &QMenu::aboutToShow, this, [inks] { Marker::instance()->fillInks(inks); });
    m_inkButton->setMenu(inks);
    for (auto button : { m_markerButton, m_inkButton }) {
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
        button->hide();
        layout->addWidget(button);
    }
    connect(Marker::instance(), &Marker::changed, this, [this] {
        refreshMarker();
        place();
    });
    layout->addSpacing(Theme::px4);
    layout->addWidget(m_saveMark);
    layout->addWidget(m_close);

    GlassSkin::install(this, Widgets::barRadius()); // de vidrio, con su sombra
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &PaneBar::applyTheme);
    // Otro tamaño de ventana, o se prendió o apagó un icono (menú Widget).
    connect(Widgets::Notifier::instance(), &Widgets::Notifier::changed, this, [this] {
        applyTheme();
        place();
    });

    connect(m_searchButton, &QToolButton::clicked, this,
            [this] { searching() ? closeSearch() : startSearch(); });
    connect(m_searchField, &QLineEdit::textChanged, this, [this] { find(false, true); });
    connect(m_searchField, &QLineEdit::returnPressed, this, [this] {
        find(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier);
    });
    connect(m_blockChooser, &QComboBox::activated, this, [this](int _index) {
        emit blockChosen(Manuscript::Block(m_blockChooser->itemData(_index).toInt()));
    });
    connect(m_close, &QToolButton::clicked, this, &PaneBar::closeRequested);
    // Un PDF se lee poco a poco: al terminar, la cuenta de lo buscado ya es la de todo el documento.
    connect(m_view, &PageView::pdfTextReady, this, [this] {
        if (searching() && !m_searchField->text().isEmpty()) {
            find(false, true);
        }
    });
    m_searchField->installEventFilter(this);
    m_textOpen = QSettings().value(kTextToolsKey, false).toBool();
    buildTextTools();
    setSaved(true, {});
    applyTheme();
}

void PaneBar::fillBlocks(Manuscript::Kind _kind)
{
    const QSignalBlocker blocker(m_blockChooser);
    m_blockChooser->clear();
    for (const auto block : Manuscript::blocksOf(_kind)) {
        const QString shortcut = shortcutText(block);
        const QString full = shortcut.isEmpty() ? Manuscript::blockDisplayName(block)
                                                : Manuscript::blockDisplayName(block) + "   " + shortcut;
        m_blockChooser->addItem(full, int(block));
        // Para cuando la hoja es angosta: sin el atajo (que sigue en el globo).
        const int index = m_blockChooser->count() - 1;
        m_blockChooser->setItemData(index, full, Qt::UserRole + 1);
        m_blockChooser->setItemData(index, Manuscript::blockDisplayName(block), Qt::UserRole + 2);
        m_blockChooser->setItemData(index, full, Qt::ToolTipRole);
    }
    m_blockChooser->adjustSize();
    place();
}

void PaneBar::showBlock(Manuscript::Block _block)
{
    const QSignalBlocker blocker(m_blockChooser);
    m_blockChooser->setCurrentIndex(m_blockChooser->findData(int(_block)));
    refreshText();
}

void PaneBar::setSaved(bool _saved, const QString& _toolTip)
{
    m_saved = _saved;
    m_saveMark->setPixmap(saveMark(_saved, m_saveMark->size(), devicePixelRatioF()));
    m_saveMark->setToolTip(_toolTip);
}

void PaneBar::setName(const QString& _name, bool _closable)
{
    m_name->setText(_name);
    m_name->setToolTip(_name);
    m_name->setVisible(!_name.isEmpty());
    m_close->setVisible(_closable);
    place();
}

bool PaneBar::searching() const
{
    return m_searchField->isVisible();
}

void PaneBar::startSearch()
{
    // Lo seleccionado es lo que se quiere buscar, como en STARC.
    if (m_view->isPdf()) {
        if (const QString picked = m_view->pickedText().simplified(); !picked.isEmpty() && picked.size() < 80) {
            m_searchField->setText(picked);
        }
    } else if (auto writer = m_view->writer(); writer && writer->textCursor().hasSelection()) {
        const QString selected = writer->textCursor().selectedText();
        if (!selected.contains(QChar::ParagraphSeparator)) {
            m_searchField->setText(selected);
        }
    }
    m_searchField->show();
    m_searchCount->show();
    place();
    m_searchField->setFocus();
    m_searchField->selectAll();
    find(false, true);
}

void PaneBar::closeSearch()
{
    m_searchField->hide();
    m_searchCount->hide();
    if (m_view->isPdf()) {
        m_view->findInPdf({}, false, false);
    }
    place();
    m_view->focusWriter();
}

void PaneBar::find(bool _backward, bool _fromSelectionStart)
{
    auto writer = m_view->writer();
    const QString needle = m_searchField->text();
    if (!writer || needle.isEmpty()) {
        m_searchCount->clear();
        if (m_view->isPdf()) {
            m_view->findInPdf({}, false, false);
        }
        place();
        return;
    }
    if (m_view->isPdf()) {
        const auto [at, all] = m_view->findInPdf(needle, _backward, !_fromSelectionStart);
        if (all == 0 && !m_view->pdf()->textIsReady()) {
            m_searchCount->setText(QStringLiteral("…")); // todavía se está leyendo
            place();
            return;
        }
        if (all == 0 && m_lastCount != 0) {
            Motion::shake(m_searchField);
        }
        m_lastCount = all;
        m_searchField->setStyleSheet(all == 0 ? QString("color: %1;").arg(Theme::color().error.name()) : QString());
        m_searchCount->setText(all == 0 ? tr("0") : QString("%1/%2").arg(at).arg(all));
        place();
        return;
    }
    auto document = writer->document();
    // Cuántas hay y en cuál vamos.
    QVector<int> starts;
    for (QTextCursor found = document->find(needle); !found.isNull();
         found = document->find(needle, found)) {
        starts.append(found.selectionStart());
    }
    if (starts.isEmpty()) {
        if (m_lastCount != 0) {
            Motion::shake(m_searchField); // no está: un «no» con la cabeza, no solo en rojo
        }
        m_lastCount = 0;
        m_searchCount->setText(tr("0"));
        m_searchField->setStyleSheet(QString("color: %1;").arg(Theme::color().error.name()));
        place();
        return;
    }
    m_searchField->setStyleSheet({});
    m_lastCount = starts.size();

    QTextCursor from = writer->textCursor();
    if (_fromSelectionStart) {
        from.setPosition(from.selectionStart());
    }
    QTextDocument::FindFlags flags;
    if (_backward) {
        flags |= QTextDocument::FindBackward;
        from.setPosition(from.selectionStart());
    }
    QTextCursor match = document->find(needle, from, flags);
    if (match.isNull()) { // dar la vuelta
        QTextCursor edge(document);
        edge.movePosition(_backward ? QTextCursor::End : QTextCursor::Start);
        match = document->find(needle, edge, flags);
    }
    writer->setTextCursor(match);
    m_view->revealCursor();
    m_searchCount->setText(
        QString("%1/%2").arg(starts.indexOf(match.selectionStart()) + 1).arg(starts.size()));
    place();
}

static int leftEdge(const QWidget* _over)
{
    const int x = _over->mapTo(_over->window(), QPoint()).x();
    return std::max(kFloatingMargin, PaneBar::kWindowButtons - x);
}

int PaneBar::leftFor(const QWidget* _over, int _width)
{
    return std::max(leftEdge(_over), std::min((_over->width() - _width) / 2, _over->width() - kFloatingMargin - _width));
}

int PaneBar::roomOver(const QWidget* _over)
{
    return _over->width() - leftEdge(_over) - kFloatingMargin;
}

int PaneBar::bottomEdge() const
{
    return (m_textBar && !m_textBar->isHidden() ? m_textBar->geometry() : geometry()).bottom() + 1;
}

void PaneBar::place()
{
    // Se simplifica si no cabe en la hoja (el autor, 20-dic): primero los bloques sin su atajo,
    // luego el nombre del documento y la búsqueda más corta. Con espacio vuelve a estar completo.
    const QWidget* over = m_view->viewport();
    const int room = roomOver(over);
    m_searchButton->setVisible(Widgets::shown("hojas/buscar"));
    m_blockChooser->setVisible(Widgets::shown("hojas/bloque") && m_kind != Manuscript::Kind::Pdf);
    const bool marker = m_view->takesMarker() && Widgets::shown("hojas/marcatextos");
    m_markerButton->setVisible(marker);
    m_inkButton->setVisible(marker && Marker::instance()->isOn());
    m_saveMark->setVisible(Widgets::shown("hojas/guardado"));
    const bool textKind = (m_kind == Manuscript::Kind::Novel || m_kind == Manuscript::Kind::Poem)
        && Widgets::shown("hojas/letra");
    m_moreButton->setVisible(textKind);
    for (int level = 0; level <= 3; ++level) {
        const QSignalBlocker blocker(m_blockChooser);
        for (int i = 0; i < m_blockChooser->count(); ++i) {
            m_blockChooser->setItemText(i, m_blockChooser->itemData(i, Qt::UserRole + (level >= 1 ? 2 : 1)).toString());
        }
        m_name->setMaximumWidth(Widgets::px(level >= 1 ? 120 : 220));
        m_name->setVisible(!m_name->text().isEmpty() && level < 2);
        setToolTip(level >= 2 ? m_name->text() : QString());
        m_searchField->setFixedWidth(Widgets::px(level >= 2 ? 110 : 180));
        // Lo último: el tipo de bloque se recorta («Encabezado…»; entero en la lista y el globo).
        m_blockChooser->setSizeAdjustPolicy(level >= 3 ? QComboBox::AdjustToMinimumContentsLengthWithIcon
                                                        : QComboBox::AdjustToContents);
        m_blockChooser->setMinimumContentsLength(level >= 3 ? 8 : 0);
        m_blockChooser->setMinimumWidth(0);
        m_blockChooser->setMaximumWidth(level >= 3 ? Widgets::px(120) : QWIDGETSIZE_MAX);
        m_blockChooser->updateGeometry();
        layout()->invalidate();
        layout()->activate();
        adjustSize();
        if (width() <= room) {
            break;
        }
    }
    // Con todos los iconos apagados no queda una cápsula vacía flotando.
    bool empty = true;
    for (QWidget* piece : std::initializer_list<QWidget*>{ m_searchButton, m_searchField, m_name, m_blockChooser,
                                                           m_markerButton, m_moreButton, m_saveMark, m_close }) {
        empty = empty && piece->isHidden();
    }
    GlassSkin::of(this)->setOpacity(empty ? 0 : 1);
    move(leftFor(over, width()), kFloatingMargin);
    raise();
    // La segunda barra, debajo y centrada; si no cabe, la tipografía se vuelve «Aa».
    m_textBar->setVisible(textKind && m_textOpen && isVisible());
    if (m_textBar->isVisible()) {
        for (bool narrow : { false, true }) {
            const QString family = m_familyButton->property("familia").toString();
            m_familyButton->setText(narrow ? QStringLiteral("Aa") : family);
            m_textBar->layout()->invalidate();
            m_textBar->layout()->activate();
            m_textBar->adjustSize();
            if (m_textBar->width() <= room) {
                break;
            }
        }
        m_textBar->move(leftFor(over, m_textBar->width()), y() + height() + Theme::px8);
        m_textBar->raise();
    }
}

bool PaneBar::eventFilter(QObject* _watched, QEvent* _event)
{
    if (_watched == m_searchField && _event->type() == QEvent::KeyPress
        && static_cast<QKeyEvent*>(_event)->key() == Qt::Key_Escape) {
        closeSearch();
        return true;
    }
    return QFrame::eventFilter(_watched, _event);
}

void PaneBar::showEvent(QShowEvent* _event)
{
    QFrame::showEvent(_event);
    QTimer::singleShot(0, this, &PaneBar::place); // la segunda barra aparece con ella
}

void PaneBar::hideEvent(QHideEvent* _event)
{
    QFrame::hideEvent(_event);
    if (m_textBar) {
        m_textBar->hide(); // al comparar, solo se ve la de la hoja activa
    }
}

void PaneBar::applyTheme()
{
    // Todas las medidas, del tamaño que toca a la ventana.
    using Widgets::px;
    const int button = px(34);
    const int edge = (Widgets::barHeight() - button) / 2;
    setFixedHeight(Widgets::barHeight());
    GlassSkin::of(this)->setRadius(Widgets::barRadius());
    layout()->setContentsMargins(edge, edge, px(16), edge);
    layout()->setSpacing(px(6));
    m_saveMark->setFixedSize(px(18, 18));
    const QString sheet = Glass::styleSheet()
        + QStringLiteral("QFrame { background: transparent; border: none; }"
                         "QToolButton { border-radius: %1px; padding: 0 %2px; min-height: %3px; min-width: %4px; }")
              .arg(button / 2).arg(px(8)).arg(button).arg(px(18));
    setStyleSheet(sheet);
    m_searchButton->setFont(Theme::iconFont(px(20)));
    m_close->setFont(Theme::iconFont(px(18)));
    m_searchField->setFont(Widgets::font(Theme::FontRole::Body2));
    m_searchCount->setFont(Widgets::font(Theme::FontRole::Caption));
    m_name->setFont(Widgets::font(Theme::FontRole::Body2));
    m_blockChooser->setFont(Widgets::font(Theme::FontRole::Body2));
    m_moreButton->setIconSize(px(18, 18));
    refreshMarker();
    m_blockChooser->setStyleSheet(
        QString("QComboBox { background: transparent; color: %1; border: none; border-radius: %3px;"
                " padding: 0 %4px 0 %5px; min-height: %6px; min-width: %7px; combobox-popup: 0; }"
                "QComboBox:hover { background: %2; }"
                "QComboBox::drop-down { subcontrol-origin: padding; subcontrol-position: center right;"
                " border: none; width: 28px; }"
                "QComboBox::down-arrow { image: url(@flecha); width: 12px;"
                " height: 12px; }"
                "QComboBox QAbstractItemView { background: transparent; color: %1; border: none; outline: none; padding: 7px; }"
                "QComboBox QAbstractItemView::item { min-height: 34px; padding: 0 14px; border-radius: 11px; }"
                "QComboBox QAbstractItemView::item:selected { background: %8; color: %1; }")
            .arg(Glass::css(Glass::ink()), Glass::css(Glass::hover()))
            .arg(button / 2).arg(px(30)).arg(px(14)).arg(button).arg(px(150))
            .arg(Glass::css(Glass::on()))
            .replace(QLatin1String("@flecha"), Glass::arrowImage()));
    setSaved(m_saved, m_saveMark->toolTip());
    if (m_textBar) {
        m_textBar->setStyleSheet(sheet);
        m_textBar->setFixedHeight(Widgets::barHeight());
        GlassSkin::of(m_textBar)->setRadius(Widgets::barRadius());
        m_textBar->layout()->setContentsMargins(edge, edge, edge, edge);
        m_textBar->layout()->setSpacing(px(4));
        for (auto letter : std::as_const(m_emphasisButtons)) {
            QFont look = letter->font();
            look.setPixelSize(px(14));
            letter->setFont(look);
            letter->setFixedWidth(px(34));
        }
        for (auto align : std::as_const(m_alignButtons)) {
            align->setIconSize(px(18, 18));
        }
        refreshText();
    }
}

void PaneBar::buildTextTools()
{
    // Hermana de la barra (no hija): flota debajo de ella sobre la hoja.
    m_textBar = new QFrame(m_view);
    m_textBar->setObjectName("widgetFlotanteLetra");
    m_textBar->hide();
    GlassSkin::install(m_textBar, Widgets::barRadius());
    auto layout = new QHBoxLayout(m_textBar);
    const auto tool = [this, layout](const QString& _tip) {
        auto button = new QToolButton(m_textBar);
        button->setToolTip(_tip);
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
        layout->addWidget(button);
        return button;
    };
    m_familyButton = tool(tr("Tipografía del documento"));
    m_familyButton->setObjectName("letraHoja");
    m_familyButton->setPopupMode(QToolButton::InstantPopup);
    m_sizeButton = tool(tr("Tamaño de la letra del documento"));
    m_sizeButton->setObjectName("tamanoHoja");
    m_sizeButton->setPopupMode(QToolButton::InstantPopup);
    // Los menús se llenan al abrirse, con lo de ahora marcado (nunca se rehacen mientras se usan).
    auto families = new QMenu(m_familyButton);
    connect(families, &QMenu::aboutToShow, this, [this, families] {
        families->clear();
        const QString family = m_view->writer() ? m_view->writer()->fontFamily() : QString();
        QStringList offered = bookFonts();
        if (!family.isEmpty() && !offered.contains(family)) {
            offered.prepend(family);
        }
        for (const QString& name : offered) {
            auto action = families->addAction(name);
            QFont font(name);
            font.setPixelSize(15);
            action->setFont(font);
            action->setCheckable(true);
            action->setChecked(name == family);
            connect(action, &QAction::triggered, this, [this, name] {
                QTimer::singleShot(0, this, [this, name] {
                    chooseTypography(name, m_view->writer() ? m_view->writer()->fontSize() : 12);
                });
            });
        }
    });
    m_familyButton->setMenu(families);
    auto sizes = new QMenu(m_sizeButton);
    connect(sizes, &QMenu::aboutToShow, this, [this, sizes] {
        sizes->clear();
        const qreal current = m_view->writer() ? m_view->writer()->fontSize() : 12;
        for (int points : kDocumentSizes) {
            auto action = sizes->addAction(QString::number(points));
            action->setCheckable(true);
            action->setChecked(qRound(current) == points);
            connect(action, &QAction::triggered, this, [this, points] {
                QTimer::singleShot(0, this, [this, points] {
                    if (auto w = m_view->writer()) {
                        chooseTypography(w->fontFamily(), points);
                    }
                });
            });
        }
    });
    m_sizeButton->setMenu(sizes);
    layout->addSpacing(Theme::px4);
    const QList<QPair<Manuscript::Style, QString>> styles
        = { { Manuscript::Bold, tr("Negrita (⌘B)") }, { Manuscript::Italic, tr("Itálica (⌘I)") },
            { Manuscript::Underline, tr("Subrayado (⌘U)") } };
    for (const auto& [style, tip] : styles) {
        auto button = tool(tip);
        button->setText(style == Manuscript::Bold ? "B" : style == Manuscript::Italic ? "I" : "U");
        QFont look = Theme::font(Theme::FontRole::Body2);
        look.setBold(style == Manuscript::Bold);
        look.setItalic(style == Manuscript::Italic);
        look.setUnderline(style == Manuscript::Underline);
        button->setFont(look);
        button->setCheckable(true);
        button->setProperty("estilo", int(style));
        connect(button, &QToolButton::clicked, this, [this, style = style] {
            if (auto writer = m_view->writer()) {
                writer->toggleEmphasis(style);
                m_view->focusWriter();
            }
            refreshText();
        });
        m_emphasisButtons.append(button);
    }
    layout->addSpacing(Theme::px4);
    const QList<QPair<Manuscript::Align, QString>> aligns
        = { { Manuscript::Align::Left, tr("A la izquierda") }, { Manuscript::Align::Center, tr("Al centro") },
            { Manuscript::Align::Right, tr("A la derecha") } };
    for (const auto& [align, tip] : aligns) {
        auto button = tool(tip);
        button->setCheckable(true);
        button->setProperty("alineacion", int(align));
        connect(button, &QToolButton::clicked, this, [this, align = align] {
            if (auto writer = m_view->writer()) {
                writer->setCurrentAlign(align);
                m_view->focusWriter();
            }
            refreshText();
        });
        m_alignButtons.append(button);
    }
}

void PaneBar::refreshMarker()
{
    const bool on = Marker::instance()->isOn();
    m_markerButton->setChecked(on);
    m_markerButton->setIconSize(Widgets::px(20, 20));
    m_markerButton->setIcon(Marker::icon(Glass::ink(), on, 20));
    m_inkButton->setIconSize(Widgets::px(18, 18));
    m_inkButton->setIcon(Marker::swatch(Marker::instance()->color(), 18));
}

void PaneBar::setDocument(const ProjectFolder& _project, const QString& _file, Manuscript::Kind _kind)
{
    m_project = _project;
    m_file = _file;
    m_kind = _kind;
    refreshText();
    place();
}

void PaneBar::setTextToolsOpen(bool _open)
{
    m_textOpen = _open;
    QSettings().setValue(kTextToolsKey, _open);
    refreshText();
    place();
}

void PaneBar::chooseTypography(const QString& _family, qreal _size)
{
    auto writer = m_view->writer();
    if (!writer) {
        return;
    }
    if (_family != writer->fontFamily()) {
        const bool modified = writer->document()->isModified();
        writer->setFontFamily(_family);
        writer->document()->setModified(modified); // la letra se guarda aparte, no es un cambio del texto
    }
    writer->setFontSize(_size);
    if (m_project.isValid() && !m_file.isEmpty()) {
        const QString projectFamily = m_kind == m_project.kind() && !m_project.fontFamily().isEmpty()
            ? m_project.fontFamily()
            : Manuscript::defaultFontFamily(m_kind);
        const auto before = m_project.documentTypography(m_file);
        const ProjectFolder::Typography after{ _family == projectFamily ? QString() : _family,
                                               qFuzzyCompare(_size, 12.0) ? 0.0 : _size };
        if (m_project.setDocumentTypography(m_file, after) && !(before == after)) {
            emit typographyChosen(m_file, before, after);
        }
    }
    refreshText();
    place();
}

void PaneBar::refreshText()
{
    if (!m_textBar) {
        return;
    }
    const auto& c = Theme::color();
    const QColor muted = Theme::between(c.onBackground, c.background);
    m_moreButton->setIcon(drawnIcon(0, m_textOpen ? c.accent : muted));
    m_moreButton->setChecked(m_textOpen);
    m_moreButton->setToolTip(m_textOpen ? tr("Menos opciones") : tr("Letra y alineación"));
    auto writer = m_view->writer();
    if (!writer || !m_textOpen) {
        return;
    }
    const QString family = writer->fontFamily();
    m_familyButton->setProperty("familia", family);
    m_familyButton->setText(family);
    QFont shown(family);
    shown.setPixelSize(Widgets::px(13));
    m_familyButton->setFont(shown);
    m_sizeButton->setText(QString::number(writer->fontSize()));
    m_sizeButton->setFont(Widgets::font(Theme::FontRole::Body2));
    const int style = writer->currentEmphasis();
    for (auto button : m_emphasisButtons) {
        button->setChecked(style & button->property("estilo").toInt());
    }
    const auto align = writer->currentAlign();
    for (auto button : m_alignButtons) {
        const auto mine = Manuscript::Align(button->property("alineacion").toInt());
        button->setChecked(mine == align);
        button->setIcon(drawnIcon(mine == Manuscript::Align::Left ? 1 : mine == Manuscript::Align::Center ? 2 : 3,
                                  mine == align ? c.accent : muted));
    }
}
