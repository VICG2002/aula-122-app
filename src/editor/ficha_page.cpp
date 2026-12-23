#include "ficha_page.h"

#include "credential.h"
#include "theme/motion.h"
#include "theme/still.h"

#include "editor/emphasis.h"
#include "growing_edit.h"
#include "proofing.h"

#include "theme/flow_layout.h"
#include "theme/glass.h"
#include "theme/glass_field.h"
#include "theme/theme.h"
#include "theme/widgets.h"

#include <functional>
#include "storage/cloud.h"
#include <QDateTime>
#include <QThreadPool>
#include <QPointer>
#include <QElapsedTimer>
#include <QApplication>
#include <QButtonGroup>
#include <QGridLayout>
#include <QPushButton>
#include <QResizeEvent>
#include <QSet>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QMenu>
#include <QMimeData>
#include <QPainterPath>
#include <QProcess>
#include <QStandardPaths>
#include <QApplication>
#include <QTimer>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QToolButton>
#include <QTextBlock>
#include <QVBoxLayout>

namespace {

constexpr int kCardWidth = 900;
/** Desde este ancho los campos cortos van de dos en dos. */
constexpr int kTwoColumns = 620;
/** El aire a los lados de la ficha, y entre la credencial y lo de su derecha. */
constexpr int kSideMargin = 42;
constexpr int kTopGap = 24;
/** Lo mínimo para la columna de rol, edad y género, y lo más chica que se hace la credencial por darle lugar. */
constexpr int kShortColumn = 176;
constexpr int kSmallCredential = 210;
/** Un campo corto no necesita más: «protagonista» cabe de sobra. */
constexpr int kShortMaximum = 300;
constexpr auto kExtraPrefix = "extra:";
constexpr auto kPreambleKey = "notas";
/** Los pasos de ⌘Z miden lo mismo que en las hojas (WriterItem::typeText). */
constexpr int kGroupLetters = 30;
constexpr int kGroupPauseMs = 3000;
constexpr int kMaximumSteps = 5000;
/** Si la lista de escenas de la ficha se deja abierta (vale para todas las fichas). */
constexpr auto kScenesOpenKey = "ficha/escenas-abiertas";

/** Los campos que piden un renglón entero: lo que se cuenta, no lo que se apunta. */
bool isWide(const QString& _key)
{
    static const QSet<QString> wide = {
        "descripcion_breve", "descripcion", "participacion", "conflicto", "momento_decisivo", "familia",
        "otra_apariencia", "habilidades", "forma_de_hablar", "residencia", "personalidad", "motivacion",
        "nombre_real", "filosofia", "infancia", "evento_pasado", "relaciones", "vista", "historia", kPreambleKey,
    };
    return wide.contains(_key) || _key.startsWith(QLatin1String(kExtraPrefix));
}

} // namespace

/**
 * El recuadro de la foto, a la izquierda del nombre. Vacío, invita a poner una; un clic elige
 * la imagen, también se puede arrastrar una desde Finder; con clic derecho se cambia o se quita.
 */
class PhotoFrame : public QWidget
{
public:
    explicit PhotoFrame(FichaPage* _page)
        : QWidget(_page)
        , m_page(_page)
    {
        setFixedSize(132, 164);
        m_hold.setSingleShot(true);
        m_hold.setInterval(320);
        QObject::connect(&m_hold, &QTimer::timeout, this, [this] { lift(); });
        setCursor(Qt::PointingHandCursor);
        setAcceptDrops(true);
        setToolTip(QObject::tr("Clic para elegir una foto. También puedes arrastrar una imagen."));
    }

    /** La ficha de un personaje se ve como su credencial (el autor, 21-dic); una locación, solo la foto. */
    void setCredential(const Credential::Data& _data, const ProjectFolder& _project, const QString& _file)
    {
        const QString who = _project.path() + '|' + _file;
        const QDateTime photo = _data.photoPath.isEmpty() ? QDateTime() : QFileInfo(_data.photoPath).lastModified();
        if (who != m_who) {
            // Otro personaje: su boceto, borroso, y la nítida se le funde encima (el autor, 22-dic: «sigue tardando en
            // cargar cuando abres la aplicación»: la foto, un PNG 4K, se leía aquí mismo).
            m_who = who;
            m_look = QPixmap::fromImage(Credential::sketch(_project, _file, {}));
            if (m_look.isNull()) {
                // La primera vez de todas, como en el corcho: sus datos sin la foto, que es lo que tarda.
                auto early = _data;
                early.photoPath.clear();
                m_look = QPixmap::fromImage(Credential::render(early, Credential::kSketchWidth));
            }
            m_before = {};
            m_isSketch = true;
            const QString stamp = Credential::stamp(_project, _file);
            m_keep = [_project, _file, stamp](const QImage& _card) { Credential::keep(_card, _project, _file, {}, stamp); };
        } else if (_data == m_card && photo == m_photoTime) {
            return;
        }
        ++m_turn; // la que viniera en camino ya no es
        m_asked = 0;
        m_card = _data;
        m_photoTime = photo; // otra foto con el mismo nombre
        m_isCard = true;
        setObjectName("credencial");
        setCardLimit(m_limit);
        setToolTip(QObject::tr("Un clic en un dato lleva a donde se escribe; en la foto, la cambia. Mantén presionado para llevarla al corcho."));
        setMouseTracking(true);
        update();
    }

    /** Nunca más ancha que la ficha. */
    void setCardLimit(int _width)
    {
        m_limit = _width;
        if (m_isCard) {
            const int wide = std::clamp(m_limit, 180, kCredentialWidth);
            setFixedSize(wide, qRound(wide * Credential::kRatio));
        }
    }

    void setPath(const QString& _path)
    {
        m_path = _path;
        if (m_isCard) {
            return; // la foto va dentro de la credencial
        }
        m_image = QImage();
        if (!_path.isEmpty()) {
            const QSize cover = QSize(width(), height()) * devicePixelRatioF() * 2;
            m_image = Still::ready(_path, cover);
            if (m_image.isNull()) {
                m_image = Still::sketch(_path);
                Still::read(_path, cover, this, [this, _path](const QImage& _image) {
                    if (m_path == _path && !m_isCard) {
                        if (isVisible() && !m_image.isNull()) {
                            Motion::fadeOutCopy(this, parentWidget());
                        }
                        m_image = _image;
                        update();
                    }
                });
            }
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const auto& c = Glass::palette();
        if (m_isCard) {
            askForLook();
            const qreal in = m_fade.isValid() ? std::min(1.0, m_fade.elapsed() / 160.0) : 1.0;
            if (in < 1 && !m_before.isNull()) {
                painter.drawPixmap(rect(), m_before);
                painter.setOpacity(in);
                QTimer::singleShot(12, this, [this] { update(); });
            } else {
                m_before = {};
            }
            if (!m_look.isNull()) {
                painter.drawPixmap(rect(), m_look);
            } else { // la primera vez de todas: el plástico liso
                const qreal round = width() * Credential::kCorner;
                painter.setPen(Qt::NoPen);
                painter.setBrush(Credential::paper());
                painter.drawRoundedRect(rect(), round, round);
            }
            painter.setOpacity(1);
            const QRectF photo = photoRect();
            if (m_dragging || (m_hover && m_overPhoto)) {
                painter.setPen(QPen(c.accent, 2));
                painter.drawRect(photo);
            }
            return;
        }
        QPainterPath frame;
        frame.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), Widgets::kFieldRadius, Widgets::kFieldRadius);
        if (!m_image.isNull()) {
            painter.setClipPath(frame);
            // Llena el recuadro, recortando lo que sobra (centrada).
            const QSizeF scaled
                = QSizeF(m_image.size()).scaled(QSizeF(size()), Qt::KeepAspectRatioByExpanding);
            const QRectF target((width() - scaled.width()) / 2, (height() - scaled.height()) / 2,
                                scaled.width(), scaled.height());
            painter.drawImage(target, m_image);
            return;
        }
        QColor border = Theme::between(c.onBackground, c.background);
        if (m_hover || m_dragging) {
            border = c.accent;
        }
        painter.setPen(QPen(border, 1.5, Qt::DashLine));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(frame);
        painter.setPen(border);
        painter.setFont(Theme::font(Theme::FontRole::Body2));
        painter.drawText(rect(), Qt::AlignCenter, QObject::tr("Poner foto"));
    }
    void enterEvent(QEnterEvent*) override
    {
        m_hover = true;
        update();
    }
    void leaveEvent(QEvent*) override
    {
        m_hover = false;
        update();
    }
    void mousePressEvent(QMouseEvent* _event) override
    {
        m_pressed = _event->button() == Qt::LeftButton;
        m_from = _event->pos();
        if (m_pressed && m_isCard) {
            m_hold.start();
        }
    }
    void mouseMoveEvent(QMouseEvent* _event) override
    {
        if (!m_isCard) {
            return;
        }
        if (m_pressed && (_event->pos() - m_from).manhattanLength() > QApplication::startDragDistance()) {
            m_from = _event->pos();
            lift();
            return;
        }
        const bool over = photoRect().contains(_event->position());
        setCursor(over ? Qt::PointingHandCursor : fieldAt(_event->position()).isEmpty() ? Qt::OpenHandCursor : Qt::IBeamCursor);
        if (over != m_overPhoto) {
            m_overPhoto = over;
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent* _event) override
    {
        m_hold.stop();
        const bool click = std::exchange(m_pressed, false);
        if (click && _event->button() == Qt::LeftButton
            && (m_isCard ? photoRect().contains(_event->position()) : rect().contains(_event->pos()))) {
            choose();
        } else if (click && _event->button() == Qt::LeftButton && m_isCard) {
            if (const QString key = fieldAt(_event->position()); !key.isEmpty()) {
                m_page->editField(key);
            }
        }
    }
    void contextMenuEvent(QContextMenuEvent* _event) override
    {
        QMenu menu(this);
        menu.addAction(m_path.isEmpty() ? QObject::tr("Poner una foto…")
                                        : QObject::tr("Cambiar la foto…"),
                       this, [this] { choose(); });
        if (!m_path.isEmpty()) {
            menu.addAction(QObject::tr("Mostrar en Finder"), this, [this] {
                QProcess::startDetached("/usr/bin/open", { "-R", m_path });
            });
            menu.addSeparator();
            menu.addAction(QObject::tr("Quitar la foto"), this,
                           [this] { emit m_page->photoRemoved(); });
        }
        menu.exec(_event->globalPos());
    }
    void dragEnterEvent(QDragEnterEvent* _event) override
    {
        if (!imageFrom(_event->mimeData()).isEmpty()) {
            m_dragging = true;
            update();
            _event->acceptProposedAction();
        }
    }
    void dragLeaveEvent(QDragLeaveEvent*) override
    {
        m_dragging = false;
        update();
    }
    void dropEvent(QDropEvent* _event) override
    {
        m_dragging = false;
        const QString path = imageFrom(_event->mimeData());
        if (!path.isEmpty()) {
            _event->acceptProposedAction();
            emit m_page->photoChosen(path);
        }
        update();
    }

private:
    static QString imageFrom(const QMimeData* _data)
    {
        if (!_data || !_data->hasUrls()) {
            return {};
        }
        for (const auto& url : _data->urls()) {
            if (url.isLocalFile() && !QImageReader::imageFormat(url.toLocalFile()).isEmpty()) {
                return url.toLocalFile();
            }
        }
        return {};
    }

    QRectF photoRect() const
    {
        const QRectF part = Credential::photoArea();
        return QRectF(part.x() * width(), part.y() * height(), part.width() * width(), part.height() * height());
    }
    /** El dato de la credencial que hay en ese punto (su clave en la ficha); vacío, ninguno. */
    QString fieldAt(const QPointF& _at) const
    {
        for (const auto& field : Credential::fields()) {
            if (field.area.contains(_at.x() / width(), _at.y() / height())) {
                return field.key;
            }
        }
        return {};
    }
    /** La pide a otro hilo si la que hay no es de este tamaño o de estos datos; mientras, se queda la que se ve. */
    void askForLook()
    {
        const int wide = qRound(width() * devicePixelRatioF());
        if (m_asked == wide) {
            return;
        }
        m_asked = wide;
        const int turn = ++m_turn;
        Cloud::pool()->start([self = QPointer<PhotoFrame>(this), card = m_card, wide, turn, keep = std::exchange(m_keep, {})] {
            const QImage look = Credential::render(card, wide);
            if (keep) {
                keep(look);
            }
            QMetaObject::invokeMethod(qApp, [self, look, turn] {
                if (!self || turn != self->m_turn) {
                    return;
                }
                if (std::exchange(self->m_isSketch, false)) { // lo que se escribe se ve al momento, sin fundido
                    self->m_before = self->m_look;
                    self->m_fade.start();
                }
                self->m_look = QPixmap::fromImage(look);
                self->update();
            }, Qt::QueuedConnection);
        });
    }
    void lift()
    {
        m_hold.stop();
        if (!std::exchange(m_pressed, false)) {
            return;
        }
        if (m_look.isNull()) {
            m_look = QPixmap::fromImage(Credential::render(m_card, qRound(width() * devicePixelRatioF())));
        }
        emit m_page->credentialLifted(m_look, QRect(mapToGlobal(QPoint()), size()), mapToGlobal(m_from));
    }

    static constexpr int kCredentialWidth = FichaPage::kCredentialWidth;
    Credential::Data m_card;
    bool m_isCard = false;
    int m_limit = kCredentialWidth;
    bool m_pressed = false;
    bool m_overPhoto = false;
    QPoint m_from;
    QTimer m_hold;
    QPixmap m_look;
    QPixmap m_before; //!< la borrosa, mientras la nítida entra
    QElapsedTimer m_fade;
    QString m_who;
    QDateTime m_photoTime;
    bool m_isSketch = false;
    int m_turn = 0;
    int m_asked = 0; //!< de qué ancho se pidió la última
    std::function<void(const QImage&)> m_keep;

    void choose()
    {
        const QString start = m_path.isEmpty()
            ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)
            : QFileInfo(m_path).absolutePath();
        const QString path = QFileDialog::getOpenFileName(
            this, QObject::tr("Foto"), start,
            QObject::tr("Imágenes (*.jpg *.jpeg *.png *.heic *.webp *.tif *.tiff *.gif)"));
        if (!path.isEmpty()) {
            emit m_page->photoChosen(path);
        }
    }

    FichaPage* m_page = nullptr;
    QString m_path;
    QImage m_image;
    bool m_hover = false;
    bool m_dragging = false;
};

void FichaPage::setPhoto(const QString& _path)
{
    m_photoPath = _path;
    if (m_photo) {
        m_photo->setPath(_path);
        refreshCredential();
    }
}

FichaPage::FichaPage(QWidget* _parent)
    : QWidget(_parent)
    , m_scroll(new QScrollArea(this))
{
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->viewport()->setAutoFillBackground(false);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->addWidget(m_scroll);
    connect(Theme::instance(), &Theme::changed, this, &FichaPage::applyTheme);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &FichaPage::applyTheme);
}

void FichaPage::setFicha(Ficha::Type _type, const QString& _name, const QString& _markdown,
                         const QString& _subtitle, const QString& _key)
{
    if (m_card) {
        m_histories[m_historyKey].data = m_data;
    }
    m_historyKey = _key.isEmpty() ? QString::number(int(_type)) + '/' + _name : _key;
    m_group.key.clear();
    m_type = _type;
    m_name = _name;
    m_original = _markdown;
    m_data = Ficha::parse(_type, _markdown);
    m_shown.clear();
    reconcile();
    m_modified = false;
    m_loading = true;
    // Hacer los cuadros es lo caro (unos 45 ms): de un personaje a otro solo cambia lo que dicen.
    if (m_card && m_builtType == _type) {
        refill();
    } else {
        build();
    }
    m_subtitle->setText(_subtitle);
    m_subtitle->setVisible(!_subtitle.isEmpty());
    m_loading = false;
    m_scroll->verticalScrollBar()->setValue(0);
}

void FichaPage::prepare()
{
    if (!m_card) {
        m_loading = true;
        m_data = Ficha::parse(m_type, {});
        build();
        m_loading = false;
    }
}

void FichaPage::setScenes(const QVector<QPair<int, QString>>& _scenes)
{
    m_sceneList = _scenes;
    fillScenes();
    settle();
}

/**
 * Los cuadros de texto se miden al mostrarse y cambian de alto; Qt deja el acomodo que sigue
 * para la próxima vuelta de eventos. Si la pantalla se refresca antes, la ficha se ve un
 * instante con los campos encimados. Aquí se atiende ese acomodo hasta que nada se mueve.
 */
void FichaPage::settle()
{
    if (!isVisible() || !m_card) {
        return;
    }
    const auto places = [this] {
        QVector<QRect> result{ m_card->geometry() };
        const auto widgets = m_card->findChildren<QWidget*>();
        for (const auto widget : widgets) {
            result.append(widget->geometry());
        }
        return result;
    };
    constexpr int kMaximumPasses = 10;
    auto before = places();
    for (int pass = 0; pass < kMaximumPasses; ++pass) {
        // Solo el acomodo pendiente: no pinta ni atiende teclas o clics.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        const auto after = places();
        if (after == before) {
            break;
        }
        before = after;
    }
}

void FichaPage::showEvent(QShowEvent* _event)
{
    QWidget::showEvent(_event);
    settle();
}

void FichaPage::fillScenes()
{
    if (!m_scenes) {
        return;
    }
    const auto& c = Glass::palette();
    const QString muted = Theme::between(c.onBackground, c.background).name();
    // En columnas: el número a la derecha de la suya, los encabezados alineados.
    QString html = "<table cellspacing='0' cellpadding='0'>";
    for (const auto& [number, heading] : std::as_const(m_sceneList)) {
        html += QString("<tr><td align='right' style='padding:0 12px 3px 0; color:%3;'>"
                        "<a href='%1' style='color:%3; text-decoration:none;'>%1</a></td>"
                        "<td style='padding-bottom:3px;'><a href='%1' style='color:%2;"
                        " text-decoration:none;'>%4</a></td></tr>")
                    .arg(number)
                    .arg(c.onBackground.name(), muted, heading.toHtmlEscaped());
    }
    html += "</table>";
    m_scenes->setText(html);
    const bool open = m_scenesToggle->isChecked();
    const int count = int(m_sceneList.size());
    m_scenesToggle->setText(open ? tr("Ocultar sus escenas")
                                 : count == 1 ? tr("Sale en 1 escena") : tr("Sale en %1 escenas").arg(count));
    m_scenesToggle->setStyleSheet(
        QString("QToolButton { border: none; background: transparent; color: %1; padding: 4px 0; }"
                "QToolButton:hover { color: %2; }")
            .arg(c.accent.name(), c.onBackground.name()));
    m_scenesToggle->setFont(Theme::font(Theme::FontRole::Body2));
    m_scenesToggle->setVisible(!m_sceneList.isEmpty());
    m_scenes->setVisible(open && !m_sceneList.isEmpty());
}

QString FichaPage::markdown() const
{
    return m_modified ? Ficha::write(m_type, m_name, m_data, m_original) : m_original;
}

bool FichaPage::isModified() const
{
    return m_modified;
}

void FichaPage::setModified(bool _modified)
{
    // Los datos siguen siendo los de los cuadros. No se vuelven a leer del texto escrito: un
    // «## » tecleado dentro de un campo se leería como otra sección y se guardaría dos veces.
    if (!_modified) {
        m_original = markdown();
    }
    m_modified = _modified;
}

QPlainTextEdit* FichaPage::addTextField(QVBoxLayout* _layout, const QString& _label,
                                        const QString& _key)
{
    auto edit = new GrowingEdit;
    auto box = new GlassField(_label, edit);
    m_boxes.append(box);
    if (_layout) {
        _layout->addWidget(box);
    } else {
        m_sections.last().fields.append({ box, isWide(_key) });
    }
    m_fields.insert(_key, edit);

    Emphasis::setMarkdown(edit, valueOf(_key));
    Proofing::Field::attach(edit);
    connect(edit, &QPlainTextEdit::textChanged, this, [this, edit, _key] {
        if (!m_loading) {
            fieldEdited(_key, Emphasis::markdown(edit));
        }
    });
    edit->setUndoRedoEnabled(false); // el historial es el de la ficha
    shareHistory(edit);
    return edit;
}

void FichaPage::store(const QString& _key, const QString& _text)
{
    const QString text = _text.trimmed();
    if (_key == QLatin1String(kPreambleKey)) {
        m_data.preamble = text;
    } else if (_key.startsWith(QLatin1String(kExtraPrefix))) {
        const int index = _key.mid(int(strlen(kExtraPrefix))).toInt();
        if (index < m_data.extra.size()) {
            m_data.extra[index].second = text;
        }
    } else if (text.isEmpty()) {
        m_data.values.remove(_key);
    } else {
        m_data.values.insert(_key, text);
    }
    if (!m_credentialTimer) {
        m_credentialTimer = new QTimer(this);
        m_credentialTimer->setSingleShot(true);
        connect(m_credentialTimer, &QTimer::timeout, this, &FichaPage::refreshCredential);
    }
    m_credentialTimer->start(250); // la credencial, en cuanto se deja de teclear
    m_shown.insert(_key, _text);
}

void FichaPage::fieldEdited(const QString& _key, const QString& _text)
{
    const QString before = m_shown.contains(_key) ? m_shown.value(_key) : valueOf(_key);
    if (before == _text) {
        return; // el acento que espera su letra, por ejemplo
    }
    store(_key, _text);

    // Letra tras letra en el mismo lugar es el mismo paso, hasta unas 30 o una pausa.
    int cursor = -1;
    QString plain;
    if (auto edit = qobject_cast<QPlainTextEdit*>(m_fields.value(_key))) {
        cursor = edit->textCursor().position();
        plain = edit->toPlainText();
    } else if (auto line = qobject_cast<QLineEdit*>(m_fields.value(_key))) {
        cursor = line->cursorPosition();
        plain = line->text();
    }
    const qsizetype grown = _text.size() - before.size();
    const bool typing = grown == 1 && cursor >= 0;
    const bool erasing = grown == -1 && cursor >= 0;
    const bool newWord = typing && cursor >= 2 && cursor <= plain.size()
        && plain.at(cursor - 2).isSpace();
    auto& history = m_histories[m_historyKey];
    const bool joins = (typing || erasing) && m_group.key == _key && m_group.typing == typing
        && m_group.last.isValid() && m_group.last.elapsed() < kGroupPauseMs
        && !history.undo.isEmpty()
        && (typing ? cursor == m_group.cursor + 1
                   : cursor == m_group.cursor || cursor == m_group.cursor - 1)
        && !(m_group.letters >= kGroupLetters && (newWord || erasing));
    if (joins) {
        history.undo.last().last().after = _text;
        ++m_group.letters;
    } else {
        history.undo.append(Step{ { _key, before, _text } });
        if (history.undo.size() > kMaximumSteps) {
            history.undo.removeFirst();
        }
        m_group.letters = 1;
    }
    m_group.key = typing || erasing ? _key : QString();
    m_group.typing = typing;
    m_group.cursor = cursor;
    m_group.last.start();
    history.redo.clear();

    m_modified = true;
    emit changed();
}

void FichaPage::reconcile()
{
    const auto found = m_histories.find(m_historyKey);
    if (found == m_histories.end()) {
        return;
    }
    const auto& old = found->data;
    bool sameSections = old.extra.size() == m_data.extra.size();
    for (int i = 0; sameSections && i < old.extra.size(); ++i) {
        sameSections = old.extra.at(i).first == m_data.extra.at(i).first;
    }
    if (!sameSections) {
        // Cambiaron las secciones propias: los pasos viejos caerían en la que no es.
        m_histories.erase(found);
        return;
    }
    Step step;
    const auto compare = [&step](const QString& _key, const QString& _before, const QString& _after) {
        if (_before != _after) {
            step.append({ _key, _before, _after });
        }
    };
    compare(kPreambleKey, old.preamble, m_data.preamble);
    for (int i = 0; i < old.extra.size(); ++i) {
        compare(kExtraPrefix + QString::number(i), old.extra.at(i).second, m_data.extra.at(i).second);
    }
    for (const auto& section : Ficha::sections(m_type)) {
        for (const auto& field : section.fields) {
            compare(field.key, old.values.value(field.key), m_data.values.value(field.key));
        }
    }
    if (!step.isEmpty()) {
        found->undo.append(step);
        found->redo.clear();
    }
}

bool FichaPage::canUndo() const
{
    const auto found = m_histories.constFind(m_historyKey);
    return found != m_histories.cend() && !found->undo.isEmpty();
}

bool FichaPage::canRedo() const
{
    const auto found = m_histories.constFind(m_historyKey);
    return found != m_histories.cend() && !found->redo.isEmpty();
}

void FichaPage::undo()
{
    if (canUndo()) {
        travel(true);
    }
}

void FichaPage::redo()
{
    if (canRedo()) {
        travel(false);
    }
}

void FichaPage::forgetHistory()
{
    m_histories.clear();
    m_group.key.clear();
}

void FichaPage::travel(bool _back)
{
    auto& history = m_histories[m_historyKey];
    const Step step = _back ? history.undo.takeLast() : history.redo.takeLast();
    (_back ? history.redo : history.undo).append(step);
    m_group.key.clear();
    for (const auto& change : step) {
        const QString& text = _back ? change.before : change.after;
        store(change.key, text);
        showText(change.key, text);
    }
    m_modified = true;
    // Que se vea qué cambió: primero su sección, si es otra.
    for (int i = 0; i < m_sections.size(); ++i) {
        if (auto widget = m_fields.value(step.first().key); widget && m_sections.at(i).page->isAncestorOf(widget)) {
            showSection(i);
        }
    }
    settle();
    if (auto widget = m_fields.value(step.first().key)) {
        const QPoint corner = widget->mapTo(m_scroll->widget(), QPoint());
        QRect place(corner, widget->size());
        if (auto edit = qobject_cast<QPlainTextEdit*>(widget)) {
            place = edit->cursorRect().translated(corner);
        }
        m_scroll->ensureVisible(place.center().x(), place.center().y(), 0, 80);
        if (!qobject_cast<QComboBox*>(widget)) {
            widget->setFocus();
        }
    }
    emit changed();
}

void FichaPage::showText(const QString& _key, const QString& _text)
{
    // El cursor, al final de lo que cambió.
    const auto changeEnd = [](const QString& _before, const QString& _after) {
        const qsizetype shorter = std::min(_before.size(), _after.size());
        qsizetype head = 0;
        while (head < shorter && _before.at(head) == _after.at(head)) {
            ++head;
        }
        qsizetype tail = 0;
        while (tail < shorter - head
               && _before.at(_before.size() - 1 - tail) == _after.at(_after.size() - 1 - tail)) {
            ++tail;
        }
        return int(_after.size() - tail);
    };
    m_loading = true;
    auto widget = m_fields.value(_key);
    if (auto combo = qobject_cast<QComboBox*>(widget)) {
        fillCombo(combo, _key);
    } else if (auto line = qobject_cast<QLineEdit*>(widget)) {
        const QString before = line->text();
        line->setText(_text);
        line->setCursorPosition(changeEnd(before, _text));
    } else if (auto edit = qobject_cast<QPlainTextEdit*>(widget)) {
        const QString before = edit->toPlainText();
        Emphasis::setMarkdown(edit, _text);
        auto cursor = edit->textCursor();
        cursor.setPosition(changeEnd(before, edit->toPlainText()));
        edit->setTextCursor(cursor);
    }
    m_loading = false;
}

void FichaPage::shareHistory(QWidget* _field)
{
    _field->installEventFilter(this);
    if (auto field = Proofing::Field::of(_field)) {
        field->setHistory([this](bool _back) { _back ? undo() : redo(); },
                          [this](bool _back) { return _back ? canUndo() : canRedo(); });
    }
}

bool FichaPage::eventFilter(QObject* _watched, QEvent* _event)
{
    if (_event->type() == QEvent::ShortcutOverride || _event->type() == QEvent::KeyPress) {
        auto key = static_cast<QKeyEvent*>(_event);
        const bool back = key->matches(QKeySequence::Undo);
        if (back || key->matches(QKeySequence::Redo)) {
            if (_event->type() == QEvent::ShortcutOverride) {
                _event->ignore(); // que lo atienda el menú Edición
            } else {
                back ? undo() : redo();
            }
            return true;
        }
    }
    return QWidget::eventFilter(_watched, _event);
}

QString FichaPage::valueOf(const QString& _key) const
{
    if (_key == QLatin1String(kPreambleKey)) {
        return m_data.preamble;
    }
    if (_key.startsWith(QLatin1String(kExtraPrefix))) {
        return m_data.extra.value(_key.mid(int(strlen(kExtraPrefix))).toInt()).second;
    }
    return m_data.values.value(_key);
}

void FichaPage::fillCombo(QComboBox* _combo, const QString& _key)
{
    const QString value = m_data.values.value(_key);
    _combo->clear();
    _combo->addItem(QString());
    _combo->addItems(Ficha::options(m_type, _key));
    // Un valor escrito a mano que no está en la lista se respeta.
    if (!value.isEmpty() && _combo->findText(value, Qt::MatchFixedString) < 0) {
        _combo->addItem(value);
    }
    _combo->setCurrentIndex(value.isEmpty() ? 0 : _combo->findText(value, Qt::MatchFixedString));
}

void FichaPage::refill()
{
    // Lo que se tecleaba en la ficha anterior no puede seguir cayendo en esta.
    if (QWidget* focus = QApplication::focusWidget(); focus && m_card->isAncestorOf(focus)) {
        focus->clearFocus();
    }
    m_heading->setText(m_name);
    m_photo->setPath(m_photoPath);
    refreshCredential();
    QStringList labels;
    for (const auto& extra : std::as_const(m_data.extra)) {
        labels.append(extra.first);
    }
    if (labels != m_extraLabels) {
        buildExtras();
    }
    for (auto it = m_fields.cbegin(); it != m_fields.cend(); ++it) {
        if (auto combo = qobject_cast<QComboBox*>(it.value())) {
            fillCombo(combo, it.key());
        } else if (auto line = qobject_cast<QLineEdit*>(it.value())) {
            line->setText(valueOf(it.key()));
            line->setCursorPosition(0);
        } else if (auto plain = qobject_cast<QPlainTextEdit*>(it.value())) {
            Emphasis::setMarkdown(plain, valueOf(it.key()));
        }
    }
}

void FichaPage::buildExtras()
{
    for (auto it = m_fields.begin(); it != m_fields.end();) {
        it = it.key().startsWith(QLatin1String(kExtraPrefix)) ? m_fields.erase(it) : std::next(it);
    }
    while (auto item = m_extras->takeAt(0)) {
        m_boxes.removeAll(static_cast<GlassField*>(item->widget()));
        delete item->widget();
        delete item;
    }
    m_extraLabels.clear();
    for (int i = 0; i < m_data.extra.size(); ++i) {
        m_extraLabels.append(m_data.extra.at(i).first);
        addTextField(m_extras, m_data.extra.at(i).first, kExtraPrefix + QString::number(i));
    }
}

void FichaPage::setProject(const ProjectFolder& _project, const QString& _file)
{
    m_project = _project;
    m_file = _file;
}

void FichaPage::arrangeTop(int _width)
{
    // El nombre, dónde sale y los campos cortos van a la derecha de la credencial (el autor, 22-dic). En una
    // ventana angosta se achica la credencial; solo si ni así caben, van debajo.
    if (m_top) {
        const int room = _width - 2 * kSideMargin - 12; // sin la barra de desplazamiento
        const bool narrow = m_type == Ficha::Type::Character && room < kSmallCredential + kTopGap + kShortColumn;
        m_top->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        m_top->setSpacing(narrow ? 16 : kTopGap);
        m_photo->setCardLimit(narrow ? room : std::max(kSmallCredential, room - kTopGap - kShortColumn));
    }
}

void FichaPage::refreshCredential()
{
    if (m_photo && m_type == Ficha::Type::Character && !m_file.isEmpty()) {
        m_photo->setCredential(Credential::of(m_project, m_file, Ficha::write(m_type, m_name, m_data, m_original)), m_project, m_file);
        // Lo que la credencial pone sola se ve en gris donde se puede cambiar.
        const auto hint = [this](const char* _key, const QString& _text) {
            if (auto edit = qobject_cast<QPlainTextEdit*>(m_fields.value(_key))) {
                edit->setPlaceholderText(_text);
            }
        };
        const QString name = m_data.values.value("nombre_real").simplified();
        hint("nombre_real", m_name);
        hint("firma", name.isEmpty() ? m_name : name);
        hint("pais", Credential::Data().country);
    }
}

void FichaPage::editField(const QString& _key)
{
    auto widget = m_fields.value(_key);
    if (!widget) {
        return;
    }
    for (int i = 0; i < m_sections.size(); ++i) {
        if (m_sections.at(i).page->isAncestorOf(widget)) {
            showSection(i);
        }
    }
    settle();
    m_scroll->ensureWidgetVisible(widget, 0, 80);
    widget->setFocus();
    if (auto edit = qobject_cast<QPlainTextEdit*>(widget)) {
        edit->moveCursor(QTextCursor::End);
    } else if (auto line = qobject_cast<QLineEdit*>(widget)) {
        line->selectAll();
    } else if (auto combo = qobject_cast<QComboBox*>(widget)) {
        combo->showPopup();
    }
}

void FichaPage::build()
{
    m_builtType = m_type;
    m_fields.clear();
    m_boxes.clear();
    m_sections.clear();
    m_columns = 0;

    auto content = new QWidget;
    content->setAutoFillBackground(false);
    m_card = new QWidget;
    m_card->setObjectName("fichaDeMemoria");
    m_card->setMaximumWidth(kCardWidth);
    m_body = new QVBoxLayout(m_card);
    m_body->setContentsMargins({});
    m_body->setSpacing(0);

    m_heading = new QLabel(m_name);
    m_heading->setWordWrap(true);
    m_subtitle = new QLabel;
    m_subtitle->setWordWrap(true);
    // Dónde aparece: la lista de escenas, plegable; cada una lleva a ella en el guion.
    m_scenesToggle = new QToolButton;
    m_scenesToggle->setObjectName("escenasDeFicha");
    m_scenesToggle->setCheckable(true);
    m_scenesToggle->setChecked(QSettings().value(kScenesOpenKey, false).toBool());
    m_scenesToggle->setCursor(Qt::PointingHandCursor);
    m_scenesToggle->setFocusPolicy(Qt::NoFocus);
    m_scenesToggle->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connect(m_scenesToggle, &QToolButton::toggled, this, [this](bool _open) {
        QSettings().setValue(kScenesOpenKey, _open);
        fillScenes();
    });
    // La foto a la izquierda; el nombre y dónde aparece, a su lado.
    m_photo = new PhotoFrame(this);
    m_photo->setPath(m_photoPath);
    refreshCredential();
    auto top = new QHBoxLayout;
    m_top = top;
    top->setSpacing(kTopGap);
    top->addWidget(m_photo, 0, Qt::AlignTop);
    auto names = new QVBoxLayout;
    names->setSpacing(4);
    names->addWidget(m_heading);
    names->addWidget(m_subtitle);
    // Pegados a eso, los campos cortos (rol, edad, género), uno encima de otro.
    const auto sections = Ficha::sections(m_type);
    for (const auto& section : sections) {
        auto shortFields = new QWidget;
        shortFields->setMaximumWidth(kShortMaximum);
        auto shortColumn = new QVBoxLayout(shortFields);
        shortColumn->setContentsMargins({});
        shortColumn->setSpacing(8);
        bool hasShort = false;
        for (const auto& field : section.fields) {
            if (!field.inFrontmatter) {
                continue;
            }
            hasShort = true;
            GlassField* box = nullptr;
            const QString value = m_data.values.value(field.key);
            const QStringList options = Ficha::options(m_type, field.key);
            if (!options.isEmpty()) {
                auto combo = new QComboBox;
                // Puede encogerse: en una ventana angosta no debe empujar la ficha.
                combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
                combo->setMinimumContentsLength(4);
                fillCombo(combo, field.key);
                const QString key = field.key;
                connect(combo, &QComboBox::currentTextChanged, this,
                        [this, key](const QString& _text) {
                            if (!m_loading) {
                                fieldEdited(key, _text);
                            }
                        });
                combo->setCursor(Qt::PointingHandCursor);
                box = new GlassField(field.label, combo);
                m_fields.insert(field.key, combo);
            } else {
                auto edit = new QLineEdit(value);
                edit->setMinimumWidth(52); // «50s» y «60s» caben enteros
                edit->setCursorPosition(0);
                Proofing::Field::attach(edit);
                const QString key = field.key;
                connect(edit, &QLineEdit::textEdited, this,
                        [this, key](const QString& _text) { fieldEdited(key, _text); });
                shareHistory(edit);
                box = new GlassField(field.label, edit);
                m_fields.insert(field.key, edit);
            }
            m_boxes.append(box);
            shortColumn->addWidget(box);
        }
        if (hasShort) {
            names->addWidget(m_scenesToggle, 0, Qt::AlignLeft);
            names->addSpacing(8);
            auto row = new QHBoxLayout; // al ras de la izquierda, aunque sobre ancho
            row->addWidget(shortFields, 1);
            row->addStretch();
            names->addLayout(row);
            names->addStretch();
        } else {
            delete shortFields;
        }
    }
    top->addLayout(names, 1);
    m_body->addLayout(top);

    m_scenes = new QLabel;
    m_scenes->setWordWrap(true);
    m_scenes->setTextFormat(Qt::RichText);
    m_scenes->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    m_scenes->setCursor(Qt::PointingHandCursor);
    connect(m_scenes, &QLabel::linkActivated, this,
            [this](const QString& _link) { emit sceneActivated(_link.toInt()); });
    m_body->addSpacing(18);
    m_body->addWidget(m_scenes);
    m_scenesToggle->hide();
    m_scenes->hide();
    m_body->addSpacing(18);

    // Una sección a la vez, por sus chips.
    auto chips = new FlowLayout(8);
    m_chips = new QButtonGroup(m_card);
    m_body->addLayout(chips);
    m_body->addSpacing(28);
    const auto newSection = [&](const QString& _title) {
        Section section;
        section.page = new QWidget;
        section.grid = new QGridLayout(section.page);
        section.grid->setContentsMargins({});
        section.grid->setSpacing(12);
        // En el chip, lo que distingue a cada una: «Información física» es «Física».
        QString name = _title;
        for (const QString& start : { tr("Información sobre "), tr("Información de "), tr("Información ") }) {
            if (name.startsWith(start) && name != tr("Información básica")) {
                name = name.mid(start.size());
                name[0] = name[0].toUpper();
                break;
            }
        }
        section.chip = new QPushButton(name);
        section.chip->setToolTip(name == _title ? QString() : _title);
        section.chip->setCheckable(true);
        section.chip->setCursor(Qt::PointingHandCursor);
        section.chip->setFocusPolicy(Qt::NoFocus);
        chips->addWidget(section.chip);
        m_chips->addButton(section.chip, int(m_sections.size()));
        m_body->addWidget(section.page);
        m_sections.append(section);
    };
    // Lo que dice la credencial se llena junto, con los nombres que lleva en ella (el autor, 22-dic): antes estaba repartido
    // en tres secciones. En el .md cada dato sigue en su lugar de siempre.
    QSet<QString> onCard;
    if (m_type == Ficha::Type::Character) {
        newSection(tr("Credencial"));
        for (const auto& shown : Credential::fields()) {
            for (const auto& section : sections) {
                for (const auto& field : section.fields) {
                    if (field.key == shown.key && !field.inFrontmatter) {
                        addTextField(nullptr, field.label.startsWith(shown.label) ? field.label : shown.label, field.key);
                        onCard.insert(field.key);
                    }
                }
            }
        }
    }
    for (const auto& section : sections) {
        newSection(section.title);
        for (const auto& field : section.fields) {
            if (!field.inFrontmatter && !onCard.contains(field.key)) {
                addTextField(nullptr, field.label, field.key);
            }
        }
    }
    // Lo que no es de la plantilla también se ve y se edita: las notas sueltas y las secciones
    // propias.
    newSection(tr("Notas"));
    addTextField(nullptr, tr("Notas libres"), kPreambleKey);
    auto own = new QWidget;
    m_extras = new QVBoxLayout(own);
    m_extras->setContentsMargins({});
    m_extras->setSpacing(12);
    m_sections.last().fields.append({ own, true });
    m_body->addStretch();
    connect(m_chips, &QButtonGroup::idClicked, this, [this](int _index) {
        showSection(_index);
        settle();
    });

    auto centered = new QHBoxLayout(content);
    centered->setContentsMargins(kSideMargin, 16, kSideMargin, 80);
    centered->addWidget(m_card, 1, Qt::AlignTop);
    delete m_scroll->takeWidget();
    m_scroll->setWidget(content);
    content->setAutoFillBackground(false); // setWidget la pone en true: el fondo es el de la página
    buildExtras();
    arrange(m_scroll->viewport()->width());
    showSection(std::clamp(m_section, 0, int(m_sections.size()) - 1));
    refreshCredential(); // ya hay dónde poner lo que va en gris
    applyTheme();
}

void FichaPage::showSection(int _index)
{
    m_section = _index;
    for (int i = 0; i < m_sections.size(); ++i) {
        m_sections.at(i).page->setVisible(i == _index);
    }
    m_sections.at(_index).chip->setChecked(true);
}

void FichaPage::arrange(int _width)
{
    arrangeTop(_width);
    const int columns = _width >= kTwoColumns ? 2 : 1;
    if (columns == m_columns) {
        return;
    }
    m_columns = columns;
    for (const auto& section : std::as_const(m_sections)) {
        while (auto item = section.grid->takeAt(0)) {
            delete item;
        }
        int row = 0, column = 0;
        for (const auto& [box, wide] : section.fields) {
            if (wide || columns == 1) {
                row += column > 0;
                section.grid->addWidget(box, row++, 0, 1, columns);
                column = 0;
            } else {
                section.grid->addWidget(box, row, column, Qt::AlignTop);
                row += column;
                column = 1 - column;
            }
        }
        section.grid->setColumnStretch(0, 1);
        section.grid->setColumnStretch(1, columns == 2 ? 1 : 0);
    }
}

void FichaPage::resizeEvent(QResizeEvent* _event)
{
    QWidget::resizeEvent(_event);
    if (m_card) {
        arrange(width());
    }
}

void FichaPage::applyTheme()
{
    if (!m_card) {
        return;
    }
    const auto& c = Glass::palette();
    const QString muted = Theme::between(c.onBackground, c.background).name();
    QFont title = Theme::formTitleFont();
    title.setPixelSize(28);
    m_heading->setFont(title);
    // El acento de una mayúscula («ROLÁN») sube más que la letra: aire arriba, o se corta.
    m_heading->setContentsMargins(0, QFontMetrics(title).height() / 5, 0, 0);
    m_heading->setStyleSheet(QString("color: %1;").arg(c.onBackground.name()));
    m_subtitle->setFont(Theme::font(Theme::FontRole::Body2));
    m_subtitle->setStyleSheet(QString("color: %1;").arg(muted));
    m_scenes->setFont(Theme::font(Theme::FontRole::Body2));
    fillScenes(); // los colores van dentro del texto
    QFont chip = Theme::formFieldFont();
    chip.setPixelSize(14);
    for (const auto& section : std::as_const(m_sections)) {
        section.chip->setObjectName("chip");
        section.chip->setFont(chip);
        section.chip->setStyleSheet(Glass::styleSheet());
    }
    for (auto box : std::as_const(m_boxes)) {
        box->applyTheme();
    }
    for (auto widget : std::as_const(m_fields)) {
        if (auto growing = dynamic_cast<GrowingEdit*>(widget)) {
            growing->fit();
        }
    }
    m_photo->update();
}
