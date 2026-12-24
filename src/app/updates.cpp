#include "updates.h"

#include "preferences.h"
#include "storage/cloud.h"
#include "projects/logo_sticker.h"
#include "storage/web.h"
#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/motion.h"
#include "theme/theme.h"

#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QOperatingSystemVersion>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTextBrowser>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVersionNumber>

#include <algorithm>
#include <cmath>
#include <memory>

namespace Updates {

const char* const kRepository = "VICG2002/aula-122-app";

namespace {

constexpr auto kLastCheck = "actualizaciones/revisado";
constexpr auto kSkipped = "actualizaciones/saltada";
constexpr qint64 kDay = 24 * 60 * 60;
constexpr int kQuietMs = 4000; //!< sin teclas ni ratón antes de poner una ventana enfrente

/** Cuándo se tocó algo por última vez: el aviso no le quita la hoja a quien está escribiendo. */
class Quiet : public QObject
{
public:
    explicit Quiet(QObject* _parent) : QObject(_parent)
    {
        m_since.start();
        qApp->installEventFilter(this);
    }
    bool isQuiet() const
    {
        return m_since.elapsed() > kQuietMs && !QApplication::activeModalWidget() && !QApplication::activePopupWidget();
    }

protected:
    bool eventFilter(QObject*, QEvent* _event) override
    {
        switch (_event->type()) {
        case QEvent::KeyPress:
        case QEvent::InputMethod:
        case QEvent::MouseButtonPress:
        case QEvent::MouseMove:
        case QEvent::Wheel:
        case QEvent::NativeGesture:
            m_since.restart();
            break;
        default:
            break;
        }
        return false;
    }

private:
    QElapsedTimer m_since;
};

} // namespace

void whenQuiet(QWidget* _window, const char* _name, const std::function<bool()>& _isFree, const std::function<void()>& _act)
{
    if (_window->findChild<QObject*>(_name, Qt::FindDirectChildrenOnly)) {
        return; // ya hay uno esperando
    }
    auto timer = new QTimer(_window);
    timer->setObjectName(_name);
    auto quiet = new Quiet(timer);
    QObject::connect(timer, &QTimer::timeout, _window, [=] {
        if (quiet->isQuiet() && _window->isVisible() && !_window->isMinimized() && _isFree()) {
            timer->stop();
            timer->setObjectName({});
            timer->deleteLater();
            _act();
        }
    });
    timer->start(500);
}

std::optional<Release> parse(const QByteArray& _json)
{
    const QJsonObject all = QJsonDocument::fromJson(_json).object();
    if (all["draft"].toBool() || all["prerelease"].toBool()) {
        return {};
    }
    static const QRegularExpression number("^v?(\\d+\\.\\d+\\.\\d+)$");
    const auto tag = number.match(all["tag_name"].toString());
    // Solo se abren enlaces de este repositorio, diga lo que diga la respuesta.
    const QString home = QStringLiteral("https://github.com/%1/releases/").arg(kRepository);
    Release release;
    release.page = all["html_url"].toString();
    if (!tag.hasMatch() || !release.page.startsWith(home)) {
        return {};
    }
    release.version = tag.captured(1);
    release.notes = all["body"].toString().left(20000).trimmed();
    static const QRegularExpression system("\\bmacOS (\\d+(?:\\.\\d+)?)");
    release.system = system.match(release.notes).captured(1);
#ifdef Q_OS_WIN
    const QStringList endings { ".exe", ".msi" };
#else
    const QStringList endings { ".dmg" };
#endif
    const QJsonArray assets = all["assets"].toArray();
    for (const QJsonValue& one : assets) {
        const QJsonObject value = one.toObject();
        const QString name = value["name"].toString(), url = value["browser_download_url"].toString();
        for (const auto& ending : endings) {
            if (release.file.isEmpty() && name.endsWith(ending, Qt::CaseInsensitive) && url.startsWith(home)) {
                release.file = url;
            }
        }
    }
    return release;
}

bool isNewer(const QString& _one, const QString& _other)
{
    return QVersionNumber::fromString(_one) > QVersionNumber::fromString(_other);
}

bool isDue()
{
    const qint64 last = QSettings().value(kLastCheck).toLongLong(), now = QDateTime::currentSecsSinceEpoch();
    return Preferences::flag(Preferences::Flag::Updates) && (last > now || now - last >= kDay);
}

void check(QWidget* _window, const Host& _host, bool _asked)
{
    QPointer<QWidget> window(_window);
    Cloud::pool()->start([window, _host, _asked] {
        const auto release = parse(Web::get(QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(kRepository), 1024 * 1024));
        QMetaObject::invokeMethod(qApp, [window, _host, _asked, release] {
            if (!window) {
                return;
            }
            if (release) { // sin internet no cuenta: se vuelve a intentar en una hora
                QSettings().setValue(kLastCheck, QDateTime::currentSecsSinceEpoch());
            }
            const QString own = QApplication::applicationVersion();
            const bool isNew = release && isNewer(release->version, own);
            if (_asked) {
                if (isNew) {
                    _host.show(*release);
                } else if (release) {
                    Motion::toast(window, QObject::tr("Tienes la última versión: %1").arg(own));
                } else {
                    Motion::toast(window, QObject::tr("No se pudo revisar si hay una versión nueva. Comprueba tu conexión a internet."), true);
                }
                return;
            }
            // Sin instalador para este sistema no hay nada que ofrecer; a mano sí se enseña.
            if (isNew && !release->file.isEmpty() && QSettings().value(kSkipped).toString() != release->version) {
                whenQuiet(window, "esperaAviso", _host.isFree, [show = _host.show, release = *release] { show(release); });
            }
        });
    });
}

void watch(QWidget* _window, const Host& _host)
{
    const auto look = [_window, _host] {
        if (isDue()) {
            check(_window, _host, false);
        }
    };
    QTimer::singleShot(6000, _window, look); // después de lo que se prepara al abrir
    auto timer = new QTimer(_window);
    QObject::connect(timer, &QTimer::timeout, _window, look);
    timer->start(60 * 60 * 1000);
}

} // namespace Updates

UpdateNotice::UpdateNotice(QWidget* _parent, const Updates::Release& _release)
    : QWidget(_parent)
{
    setObjectName("avisoVersion");
    const auto text = [](const QString& _text, const char* _name) {
        auto made = new QLabel(_text);
        made->setObjectName(_name);
        made->setWordWrap(true);
        return made;
    };
    const auto push = [](const QString& _text, const char* _name) {
        auto made = new QPushButton(_text);
        made->setObjectName(_name);
        made->setAutoDefault(false);
        made->setCursor(Qt::PointingHandCursor);
        return made;
    };
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(PageSheet::kNarrowMargin, 4, PageSheet::kNarrowMargin, 28);
    layout->setSpacing(10);
    // El logo, como la calcomanía de la pantalla de proyectos, y junto a él la versión en grande.
    constexpr int kLogo = 132, kPad = 12;
    auto logo = new QLabel;
    logo->setObjectName("logoAviso");
    logo->setFixedSize(kLogo, kLogo);
    logo->setPixmap(QPixmap::fromImage(logoSticker(logo->size(), kPad, devicePixelRatioF(), 0.40)));
    auto words = new QVBoxLayout;
    words->setSpacing(2);
    words->addStretch();
    words->addWidget(text(QStringLiteral("Aula 122"), "nombre"));
    words->addWidget(text(_release.version, "version"));
    words->addSpacing(4);
    words->addWidget(text(tr("Tienes la %1").arg(QApplication::applicationVersion()), "pista"));
    words->addStretch();
    auto top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(18);
    top->addWidget(logo);
    top->addLayout(words, 1);
    layout->addLayout(top);
    layout->addSpacing(12);
    int notesHeight = 0; // la hoja mide lo que pidan las notas, hasta un tope
    if (!_release.notes.isEmpty()) {
        auto label = text(tr("Qué cambió"), "rotulo");
        Theme::setLabelFont(label, Theme::FontRole::Overline);
        layout->addWidget(label);
        auto notes = new QTextBrowser;
        notes->setObjectName("queCambio");
        notes->setFrameShape(QFrame::NoFrame);
        notes->setMinimumHeight(70); // en una ventana baja se achica esto, no los botones
        notes->viewport()->setAutoFillBackground(false);
        notes->setOpenLinks(false); // son letras de afuera: se leen, no llevan a ningún lado
        notes->document()->setDocumentMargin(16);
        // El rótulo ya dice «Qué cambió»: el título con que empiecen las notas sobra.
        static const QRegularExpression title("^\\s*#+ [^\\n]*\\n+");
        notes->document()->setMarkdown(QString(_release.notes).remove(title), QTextDocument::MarkdownNoHTML);
        QFont letter = font();
        letter.setPixelSize(14);
        const std::unique_ptr<QTextDocument> measured(notes->document()->clone());
        measured->setDefaultFont(letter);
        measured->setTextWidth(490);
        notesHeight = std::clamp(int(std::ceil(measured->size().height())) + 8, 90, 320);
        layout->addWidget(notes, 1);
        notesHeight -= notes->sizeHint().height();
    } else {
        layout->addStretch(1);
    }
#ifdef Q_OS_MACOS
    const auto here = QOperatingSystemVersion::current().version();
    const auto needs = QVersionNumber::fromString(_release.system);
    if (!needs.isNull() && here.normalized() < needs.normalized()) {
        layout->addWidget(text(tr("Pide macOS %1 y esta Mac tiene %2: primero hay que actualizar macOS.").arg(_release.system, here.toString()), "pideSistema"));
    }
#endif
    auto skip = push(tr("Saltar esta versión"), "contorno");
    auto later = push(tr("Ahora no"), "contorno");
    auto download = push(_release.file.isEmpty() ? tr("Ver la página") : tr("Descargar"), "lleno");
    auto buttons = new QHBoxLayout;
    buttons->setSpacing(10);
    buttons->addWidget(skip);
    buttons->addStretch();
    buttons->addWidget(later);
    buttons->addWidget(download);
    layout->addWidget(text(tr("Tus proyectos no se tocan al cambiar de versión."), "pista"));
    layout->addSpacing(12);
    layout->addLayout(buttons);
    connect(skip, &QPushButton::clicked, this, [this, version = _release.version] {
        QSettings().setValue(Updates::kSkipped, version);
        emit left();
    });
    connect(later, &QPushButton::clicked, this, &UpdateNotice::left);
    connect(download, &QPushButton::clicked, this, [this, url = _release.file.isEmpty() ? _release.page : _release.file] {
        QDesktopServices::openUrl(QUrl(url));
        emit left();
    });
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &UpdateNotice::style);
    style();
    PageSheet::setIdealSize(this, 560, 84 + layout->sizeHint().height() + notesHeight);
}

void UpdateNotice::style()
{
    setStyleSheet(Glass::styleSheet() + Glass::fieldStyleSheet()
                  + QStringLiteral("QLabel#nombre { color: %1; font-size: 17px; font-weight: 500; }"
                                   "QLabel#version { color: %1; font-size: 46px; font-weight: 600; }"
                                   "QLabel#pista, QLabel#rotulo { color: %2; }"
                                   "QLabel#pideSistema { color: %3; }"
                                   "QTextBrowser#queCambio { background: %4; border: none; border-radius: 16px; color: %1; font-size: 14px; }")
                        .arg(Glass::css(Glass::ink()), Glass::css(Glass::mute()), Glass::palette().error.name(), Glass::css(Glass::hover())));
}
