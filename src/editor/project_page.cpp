#include "project_page.h"

#include "storage/project_undo.h"
#include "editor/emphasis.h"
#include "growing_edit.h"
#include "proofing.h"

#include "app/preferences.h"
#include "theme/flow_layout.h"
#include "theme/fit_text.h"
#include "theme/glass.h"
#include "theme/motion.h"
#include "theme/still.h"
#include "theme/glass_panel.h"
#include "theme/glass_field.h"
#include "theme/theme.h"

#include <QKeyEvent>
#include <QCheckBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

namespace {
constexpr int kContentWidth = 1060;
/** Con menos ancho, el póster pasa arriba de los textos. */
constexpr int kNarrow = 480;
const QSize kSmallPoster(140, 207);
constexpr int kSaveDelayMs = 800;
constexpr int kLoglineWords = 30; // la recomendación de STARC
const QSize kPosterSize(200, 296); // proporción de un póster de cine (27 × 40)
constexpr auto kItemProperty = "elemento";

int wordCount(const QString& _text)
{
    return _text.split(QRegularExpression(R"(\s+)"), Qt::SkipEmptyParts).size();
}
} // namespace

ProjectPage::ProjectPage(QWidget* _parent)
    : QWidget(_parent)
    , m_title(new QLineEdit)
    , m_tagline(new QLineEdit)
    , m_author(new QLineEdit)
    , m_logline(new GrowingEdit(3))
    , m_loglineHint(new QLabel)
    , m_poster(new QLabel)
    , m_choosePoster(new QPushButton(tr("Elegir el póster")))
    , m_removePoster(new QPushButton(tr("Quitar")))
    , m_checksLabel(new QLabel(tr("Se despliega en el menú")))
    , m_checks(new FlowLayout(8))
    , m_loglineTimer(new QTimer(this))
{
    m_title->setPlaceholderText(tr("El título del proyecto"));
    m_tagline->setPlaceholderText(tr("Una frase que venda la película"));
    m_logline->setPlaceholderText(tr("Quién, qué quiere, qué se lo impide."));
    m_logline->setTabChangesFocus(true);
    m_title->setAccessibleName(tr("Título"));
    m_tagline->setAccessibleName(tr("Frase gancho"));
    // La ortografía, igual que en el guion. El autor no: es un nombre.
    Proofing::Field::attach(m_logline);
    Proofing::Field::attach(m_title);
    Proofing::Field::attach(m_tagline, true);
    m_posterSize = kPosterSize;
    m_poster->setFixedSize(m_posterSize);
    m_poster->setAlignment(Qt::AlignCenter);
    m_poster->setCursor(Qt::PointingHandCursor);
    m_poster->setToolTip(tr("Elegir el póster"));
    m_poster->installEventFilter(this);
    m_logline->installEventFilter(this);
    m_loglineTimer->setSingleShot(true);
    m_loglineTimer->setInterval(kSaveDelayMs);

    // El póster a un lado; al otro, los textos y lo que se despliega en el menú.
    auto fields = new QVBoxLayout;
    fields->setSpacing(0);
    fields->addWidget(m_title);
    fields->addSpacing(2);
    fields->addWidget(m_tagline);
    fields->addSpacing(28);
    m_loglineField = new GlassField(tr("Logline"), m_logline);
    fields->addWidget(m_loglineField);
    // La cuenta solo se ve al escribirla, pero su renglón ya está reservado: nada brinca.
    fields->addWidget(m_loglineHint);
    fields->addSpacing(8);
    m_authorField = new GlassField(tr("Autor"), m_author);
    m_authorField->setMaximumWidth(360);
    fields->addWidget(m_authorField);
    fields->addSpacing(36);
    fields->addWidget(m_checksLabel);
    fields->addSpacing(14);
    fields->addLayout(m_checks);
    fields->addStretch();

    auto posterButtons = new QHBoxLayout;
    posterButtons->setSpacing(4);
    posterButtons->addWidget(m_choosePoster);
    posterButtons->addWidget(m_removePoster);
    posterButtons->addStretch();
    auto poster = new QVBoxLayout;
    poster->setSpacing(14);
    poster->addWidget(m_poster);
    poster->addLayout(posterButtons);
    poster->addStretch();

    auto content = new QWidget;
    m_columns = new QBoxLayout(QBoxLayout::LeftToRight, content);
    m_columns->setContentsMargins(42, 20, 42, 70);
    m_columns->setSpacing(52);
    m_columns->addLayout(poster);
    m_columns->addLayout(fields, 1);
    content->setMaximumWidth(kContentWidth);
    auto scroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    content->setAutoFillBackground(false);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->addWidget(scroll);

    connect(m_title, &QLineEdit::editingFinished, this, &ProjectPage::commitTitle);
    connect(m_title, &QLineEdit::textChanged, this, [this] { textEdited(Text::Title); });
    connect(m_tagline, &QLineEdit::textChanged, this, [this] { textEdited(Text::Tagline); });
    connect(m_author, &QLineEdit::textChanged, this, [this] { textEdited(Text::Author); });
    connect(m_logline, &QPlainTextEdit::textChanged, this, [this] { textEdited(Text::Logline); });
    // El historial es el de la página: el propio de los cuadros se perdía al cambiar de campo.
    m_logline->setUndoRedoEnabled(false);
    for (QWidget* edit : { static_cast<QWidget*>(m_title), static_cast<QWidget*>(m_tagline),
                           static_cast<QWidget*>(m_author) }) {
        edit->installEventFilter(this);
    }
    for (QWidget* edit : { static_cast<QWidget*>(m_title), static_cast<QWidget*>(m_tagline),
                           static_cast<QWidget*>(m_logline) }) {
        if (auto proof = Proofing::Field::of(edit)) {
            proof->setHistory([this](bool _back) { travel(_back); }, [this](bool _back) { return m_history.can(_back); });
        }
    }
    connect(m_title, &QLineEdit::textChanged, this, &ProjectPage::fitTitles);
    connect(m_tagline, &QLineEdit::textChanged, this, &ProjectPage::fitTitles);
    PageSheet::setIdealSize(this, 1160, 720);
    connect(m_tagline, &QLineEdit::editingFinished, this, &ProjectPage::saveNow);
    connect(m_author, &QLineEdit::editingFinished, this, &ProjectPage::commitAuthor);
    connect(m_logline, &QPlainTextEdit::textChanged, this, [this] {
        updateLoglineHint();
        if (!m_loading) {
            m_loglineTimer->start();
        }
    });
    connect(m_loglineTimer, &QTimer::timeout, this, &ProjectPage::saveNow);
    connect(m_choosePoster, &QPushButton::clicked, this, &ProjectPage::choosePoster);
    connect(m_removePoster, &QPushButton::clicked, this, [this] { changePoster({}); });
    connect(Theme::instance(), &Theme::changed, this, &ProjectPage::applyTheme);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &ProjectPage::applyTheme);
    applyTheme();
}

void ProjectPage::commitTitle()
{
    if (m_loading || !m_project.isValid() || m_title->text().simplified() == m_project.title()) {
        return;
    }
    QString error;
    if (!m_project.setTitle(m_title->text(), &error)) {
        m_loading = true;
        m_title->setText(m_project.title());
        m_loading = false;
        m_was[int(Text::Title)] = m_title->text();
        emit errorOccurred(tr("No se pudo cambiar el título"), error);
        return;
    }
    emit titleChanged(m_project.title());
}

void ProjectPage::commitAuthor()
{
    if (m_loading || !m_project.isValid()) {
        return;
    }
    const QString previous = m_project.author().isEmpty() ? Preferences::authorName() : m_project.author();
    // Si escribe el mismo de Ajustes, no se anota: el proyecto sigue al de Ajustes.
    QString wanted = m_author->text().simplified();
    if (wanted == Preferences::authorName()) {
        wanted.clear();
    }
    if (wanted == m_project.author()) {
        return;
    }
    QString error;
    if (!m_project.setAuthor(wanted, &error)) {
        emit errorOccurred(tr("No se pudo guardar el autor"), error);
        return;
    }
    emit authorChanged(wanted.isEmpty() ? Preferences::authorName() : wanted, previous);
}

QWidget* ProjectPage::field(Text _which) const
{
    switch (_which) {
    case Text::Title:
        return m_title;
    case Text::Tagline:
        return m_tagline;
    case Text::Author:
        return m_author;
    case Text::Logline:
        break;
    }
    return m_logline;
}

QString ProjectPage::text(Text _which) const
{
    auto line = qobject_cast<QLineEdit*>(field(_which));
    return line ? line->text() : Emphasis::markdown(m_logline);
}

void ProjectPage::textEdited(Text _which)
{
    const QString now = text(_which);
    if (m_loading || !m_project.isValid() || now == m_was.value(int(_which))) {
        return;
    }
    const QString before = m_was.value(int(_which));
    m_was[int(_which)] = now;
    const qsizetype grown = now.size() - before.size();
    const bool letter = std::abs(grown) == 1, typing = grown > 0;
    if (letter && m_group.which == int(_which) && m_group.typing == typing && m_group.after && m_history.can(true)
        && !m_history.can(false) && m_group.last.elapsed() < 3000 && m_group.letters < 30) {
        *m_group.after = now;
        ++m_group.letters;
        m_group.last.restart();
        return;
    }
    auto after = std::make_shared<QString>(now);
    m_history.add(tr("lo escrito"), [this, _which, before](QString*) { setText(_which, before); return true; },
                  [this, _which, after](QString*) { setText(_which, *after); return true; });
    m_group.which = letter ? int(_which) : -1;
    m_group.letters = 1;
    m_group.typing = typing;
    m_group.after = after;
    m_group.last.start();
}

void ProjectPage::setText(Text _which, const QString& _text)
{
    m_loading = true;
    if (auto line = qobject_cast<QLineEdit*>(field(_which))) {
        line->setText(_text);
    } else {
        Emphasis::setMarkdown(m_logline, _text);
        m_logline->moveCursor(QTextCursor::End);
        updateLoglineHint();
    }
    m_loading = false;
    m_was[int(_which)] = text(_which);
    field(_which)->setFocus();
    if (_which == Text::Title && !_text.simplified().isEmpty()) { // vacío, a medio deshacer: no se guarda
        commitTitle();
    } else if (_which == Text::Author) {
        commitAuthor();
    } else {
        saveNow();
    }
}

void ProjectPage::travel(bool _back)
{
    QString label, error;
    m_group.which = -1; // lo que se escriba después es otro paso
    if (m_history.can(_back) && !m_history.travel(_back, &label, &error)) {
        emit errorOccurred(_back ? tr("No se pudo deshacer") : tr("No se pudo rehacer"), error);
    }
}

void ProjectPage::undo()
{
    travel(true);
}

void ProjectPage::redo()
{
    travel(false);
}

void ProjectPage::setProject(const ProjectFolder& _project)
{
    saveNow();
    const bool same = m_project.isValid() && m_project.path() == _project.path();
    const auto was = m_was;
    m_project = _project;
    const bool valid = _project.isValid();
    m_loading = true;
    m_title->setText(valid ? _project.title() : QString());
    m_tagline->setText(valid ? _project.tagline() : QString());
    m_author->setText(valid ? _project.author() : QString());
    // Que se vea el principio de lo escrito, no el final.
    for (auto edit : { m_title, m_tagline, m_author }) {
        edit->setCursorPosition(0);
    }
    m_author->setPlaceholderText(Preferences::authorName().isEmpty()
                                     ? tr("Quién lo escribe")
                                     : Preferences::authorName());
    Emphasis::setMarkdown(m_logline, valid ? _project.logline() : QString());
    m_shownTagline = m_tagline->text().simplified();
    m_shownLogline = Emphasis::markdown(m_logline).simplified();
    m_loading = false;
    for (auto which : { Text::Title, Text::Tagline, Text::Logline, Text::Author }) {
        m_was[int(which)] = text(which);
    }
    m_group.which = -1;
    if (!same || was != m_was) { // otro proyecto, o cambió por fuera: lo de antes ya no aplica
        m_history.clear();
    }
    updateLoglineHint();
    showPoster();
    fillChecks();
}

void ProjectPage::saveNow()
{
    m_loglineTimer->stop();
    if (!m_project.isValid() || m_loading) {
        return;
    }
    // Contra lo que se mostró, no contra el disco: si al abrir no se pudo leer la ficha, o si
    // alguien la cambió por fuera, un campo que aquí no se tocó no la pisa.
    QString error;
    const QString tagline = m_tagline->text().simplified();
    if (tagline != m_shownTagline) {
        if (m_project.setTagline(tagline, &error)) {
            m_shownTagline = tagline;
        } else {
            emit errorOccurred(tr("No se pudo guardar la frase gancho"), error);
        }
    }
    const QString logline = Emphasis::markdown(m_logline).simplified();
    if (logline != m_shownLogline) {
        if (m_project.setLogline(logline, &error)) {
            m_shownLogline = logline;
        } else {
            emit errorOccurred(tr("No se pudo guardar la logline"), error);
        }
    }
}

void ProjectPage::updateLoglineHint()
{
    const int words = wordCount(m_logline->toPlainText());
    m_loglineHint->setText(m_logline->hasFocus()
                               ? tr("%1 palabras; lo recomendado son %2").arg(words).arg(kLoglineWords)
                               : QString());
}

void ProjectPage::fillChecks()
{
    qDeleteAll(m_checkBoxes);
    m_checkBoxes.clear();
    if (!m_project.isValid()) {
        return;
    }
    // Una casilla por documento (con todas sus versiones) y una por cada parte de la memoria.
    QList<QPair<QString, QString>> items; // nombre visible, clave en "ocultos"
    for (const auto& group : m_project.documentGroups()) {
        items.append({ group.title, group.title });
    }
    // La memoria: una casilla para toda y, debajo, una por parte, que solo valen si la de
    // arriba está prendida.
    const QString memory = ProjectFolder::kMemoryKey;
    items.append({ tr("Corcho"), QStringLiteral("corcho") });
    items.append({ tr("Memoria"), memory });
    items.append({ tr("Personajes"), ProjectFolder::memoryKey(ProjectFolder::kCharactersFolder) });
    items.append({ tr("Locaciones"), ProjectFolder::memoryKey(ProjectFolder::kLocationsFolder) });
    if (!m_project.currentScreenplayFile().isEmpty()) {
        items.append({ tr("Estadísticas"), QStringLiteral("estadisticas") });
    }

    const QStringList hidden = m_project.hiddenItems();
    QCheckBox* memoryCheck = nullptr;
    QList<QCheckBox*> memoryParts;
    for (const auto& item : items) {
        auto check = new QCheckBox(item.first, this);
        if (item.second == memory) {
            memoryCheck = check;
        } else if (item.second.startsWith(memory + '/')) {
            memoryParts.append(check);
        }
        check->setProperty(kItemProperty, item.second);
        check->setChecked(!hidden.contains(item.second));
        check->setCursor(Qt::PointingHandCursor);
        check->setFocusPolicy(Qt::NoFocus);
        connect(check, &QCheckBox::toggled, this, [this, check](bool _checked) {
            QString error;
            if (!m_project.setHidden(check->property(kItemProperty).toString(), !_checked,
                                     &error)) {
                emit errorOccurred(tr("No se pudo guardar qué se despliega"), error);
                return;
            }
            emit visibleItemsChanged();
            // El orden del proyecto pudo rehacer las casillas: se busca la suya.
            const auto put = [this, key = check->property(kItemProperty).toString()](bool _on) {
                for (auto box : std::as_const(m_checkBoxes)) {
                    if (box->property(kItemProperty).toString() == key) {
                        box->setChecked(_on);
                        return true;
                    }
                }
                return false;
            };
            m_history.add(tr("qué se despliega"), [put, _checked](QString*) { return put(!_checked); },
                          [put, _checked](QString*) { return put(_checked); });
        });
        m_checks->addWidget(check);
        m_checkBoxes.append(check);
    }
    if (memoryCheck) {
        const auto enableParts = [memoryParts](bool _on) {
            for (auto part : memoryParts) {
                part->setEnabled(_on);
            }
        };
        enableParts(memoryCheck->isChecked());
        connect(memoryCheck, &QCheckBox::toggled, this, enableParts);
    }
    applyTheme();
}

void ProjectPage::showPoster()
{
    const QString path = m_project.isValid() ? m_project.coverImagePath() : QString();
    const qreal ratio = devicePixelRatioF();
    // Siempre se lee a la medida grande y de ahí sale la chica: cambiar de una a otra nunca espera al disco. Antes
    // cada medida se leía aparte y, mientras, se veía la otra dentro de su hueco (el autor, 22-dic: «se reescala»).
    const QSize cover = kPosterSize * ratio, target = m_posterSize * ratio;
    QImage image = path.isEmpty() ? QImage() : Still::ready(path, cover);
    const bool waiting = image.isNull() && !path.isEmpty() && m_posterFailed != path;
    if (waiting) {
        // Se lee en otro hilo; mientras, su boceto a la misma medida, y la nítida se funde encima.
        image = Still::sketch(path);
        if (image.isNull()) {
            m_poster->setPixmap({});
            m_poster->setText({});
        }
        m_removePoster->show();
        m_choosePoster->setText(tr("Cambiar"));
        Still::read(path, cover, this, [this, path](const QImage& _image) {
            if (path != (m_project.isValid() ? m_project.coverImagePath() : QString())) {
                return; // ya es otro
            }
            m_posterFailed = _image.isNull() ? path : QString();
            if (m_poster->isVisible() && !_image.isNull() && !m_poster->pixmap().isNull()) {
                Motion::fadeOutCopy(m_poster, m_poster->parentWidget());
            }
            showPoster();
        });
        if (image.isNull()) {
            return;
        }
    } else {
        m_posterFailed.clear();
    }
    if (image.isNull()) {
        m_poster->setPixmap({});
        m_poster->setText(tr("Poner póster"));
        m_removePoster->hide();
        m_choosePoster->setText(tr("Elegir el póster"));
        return;
    }
    // Llena el hueco sea del tamaño que sea la imagen, recortada al centro, como un póster.
    if (const QSize fill = image.size().scaled(target, Qt::KeepAspectRatioByExpanding); fill != image.size()) {
        image = image.scaled(fill, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap = pixmap.copy((pixmap.width() - target.width()) / 2,
                         (pixmap.height() - target.height()) / 2, target.width(), target.height());
    // Con las esquinas redondas del resto.
    QPixmap round(target);
    round.fill(Qt::transparent);
    {
        QPainter p(&round);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(pixmap);
        p.drawRoundedRect(QRectF(QPointF(), target), 14 * ratio, 14 * ratio);
    }
    pixmap = round;
    pixmap.setDevicePixelRatio(ratio);
    m_poster->setText({});
    m_poster->setPixmap(pixmap);
    m_removePoster->show();
    m_choosePoster->setText(tr("Cambiar"));
}

void ProjectPage::choosePoster()
{
    if (!m_project.isValid()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Póster del proyecto"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
        tr("Imágenes (*.jpg *.jpeg *.png *.webp *.heic *.tif *.tiff *.gif)"));
    if (path.isEmpty()) {
        return;
    }
    changePoster(path);
}

void ProjectPage::changePoster(const QString& _path)
{
    const auto before = ProjectUndo::readImage(m_project.coverImagePath());
    QString error;
    if (!m_project.setCoverImage(_path, &error)) {
        emit errorOccurred(_path.isEmpty() ? tr("No se pudo quitar el póster") : tr("No se pudo poner el póster"), error);
        showPoster();
        return;
    }
    showPoster();
    const auto after = ProjectUndo::readImage(m_project.coverImagePath());
    const auto put = [this](const ProjectUndo::Image& _image, QString* _error) {
        const bool done = ProjectUndo::putPoster(m_project, _image, _error);
        showPoster();
        return done;
    };
    m_history.add(tr("el póster"), [put, before](QString* _error) { return put(before, _error); },
                  [put, after](QString* _error) { return put(after, _error); });
}

bool ProjectPage::eventFilter(QObject* _watched, QEvent* _event)
{
    if (_event->type() == QEvent::ShortcutOverride || _event->type() == QEvent::KeyPress) {
        auto key = static_cast<QKeyEvent*>(_event);
        const bool back = key->matches(QKeySequence::Undo);
        if (_watched != m_poster && (back || key->matches(QKeySequence::Redo))) {
            if (_event->type() == QEvent::ShortcutOverride) {
                _event->ignore(); // que lo atienda el menú Edición
            } else {
                travel(back);
            }
            return true;
        }
    }
    // Picarle a la imagen también la cambia.
    if (_watched == m_poster && _event->type() == QEvent::MouseButtonRelease) {
        choosePoster();
        return true;
    }
    if (_watched == m_logline && (_event->type() == QEvent::FocusIn || _event->type() == QEvent::FocusOut)) {
        QMetaObject::invokeMethod(this, &ProjectPage::updateLoglineHint, Qt::QueuedConnection);
    }
    return QWidget::eventFilter(_watched, _event);
}

void ProjectPage::resizeEvent(QResizeEvent* _event)
{
    QWidget::resizeEvent(_event);
    // El póster se achica antes de pasar arriba: arriba dejaba un hueco del ancho de la página a su lado.
    const bool narrow = width() < kNarrow, small = width() < 860;
    m_columns->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    m_columns->setSpacing(narrow ? 30 : small ? 28 : 52);
    const int side = PageSheet::sideMargin(width());
    m_columns->setContentsMargins(side, 20, side, 70);
    if (const QSize size = small ? kSmallPoster : kPosterSize; size != m_posterSize) {
        m_posterSize = size;
        m_poster->setFixedSize(size);
        showPoster();
    }
    QMetaObject::invokeMethod(this, &ProjectPage::fitTitles, Qt::QueuedConnection); // ya acomodados
}

void ProjectPage::fitTitles()
{
    QFont title = Theme::formTitleFont();
    title.setPixelSize(30);
    QFont tagline = Theme::formFieldFont();
    tagline.setPixelSize(17);
    m_title->setFont(fittedFont(title, m_title->text(), m_title->width() - 12, 19));
    m_tagline->setFont(fittedFont(tagline, m_tagline->text(), m_tagline->width() - 12, 12));
    m_tagline->setToolTip(m_tagline->text()); // si ni así cabe
}

void ProjectPage::applyTheme()
{
    const QString ink = Glass::css(Glass::ink()), muted = Glass::css(Glass::mute());
    const QString line = QStringLiteral("QLineEdit { background: transparent; border: none; color: %1; padding: 4px 0;"
                                        " selection-background-color: #2f6df0; selection-color: white; }");
    QFont title = Theme::formTitleFont();
    title.setPixelSize(30);
    m_title->setFont(title);
    fitTitles();
    m_title->setMinimumHeight(48);
    m_title->setStyleSheet(line.arg(ink));
    QFont tagline = Theme::formFieldFont();
    tagline.setPixelSize(17);
    m_tagline->setFont(tagline);
    m_tagline->setMinimumHeight(32);
    m_tagline->setStyleSheet(line.arg(muted));
    m_loglineField->applyTheme();
    m_authorField->applyTheme();
    static_cast<GrowingEdit*>(m_logline)->fit();
    m_loglineHint->setFont(Theme::font(Theme::FontRole::Body2));
    m_loglineHint->setMinimumHeight(28);
    m_loglineHint->setIndent(16);
    m_loglineHint->setStyleSheet(QStringLiteral("color: %1;").arg(muted));
    m_checksLabel->setFont(Theme::formSectionFont());
    m_checksLabel->setStyleSheet(QStringLiteral("color: %1;").arg(ink));
    const QString well = Glass::settings().light ? "rgba(20, 30, 50, 22)" : "rgba(0, 0, 0, 46)";
    m_poster->setFont(Theme::font(Theme::FontRole::Body2));
    m_poster->setStyleSheet(QStringLiteral("QLabel { background: %1; color: %2; border-radius: 14px; }")
                                .arg(m_poster->pixmap().isNull() ? well : QStringLiteral("transparent"), muted));
    for (auto widget : { m_choosePoster, m_removePoster }) {
        widget->setFont(Theme::font(Theme::FontRole::Body2));
        widget->setCursor(Qt::PointingHandCursor);
        widget->setStyleSheet(QStringLiteral("QPushButton { background: transparent; border: none; color: %1;"
                                             " border-radius: 15px; padding: 7px 14px; }"
                                             "QPushButton:hover { background: %2; }")
                                  .arg(ink, Glass::css(Glass::hover())));
    }
    // Un chip por cada cosa: con palomita y claro, se despliega; apagado, no.
    for (auto check : std::as_const(m_checkBoxes)) {
        check->setFont(Theme::formFieldFont());
        check->setStyleSheet(QStringLiteral(
                                 "QCheckBox { background: %3; color: %2; spacing: 8px; border-radius: 17px;"
                                 " padding: 8px 17px 8px 13px; }"
                                 "QCheckBox:checked { background: %4; color: %1; }"
                                 "QCheckBox:hover { background: %5; }"
                                 "QCheckBox:disabled { background: transparent; color: %2; }"
                                 "QCheckBox::indicator { width: 14px; height: 14px; border: 1.5px solid %2; border-radius: 7px; }"
                                 "QCheckBox::indicator:checked { background: #3176fb; border-color: #3176fb;"
                                 " image: url(:/images/palomita.png); }"
                                 "QCheckBox::indicator:checked:disabled { background: %2; border-color: %2; }")
                                 .arg(ink, muted, well, Glass::css(Glass::on()), Glass::css(Glass::hover())));
    }
}
