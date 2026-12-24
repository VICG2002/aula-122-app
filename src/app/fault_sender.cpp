#include "fault_sender.h"

#include "fault_report.h"
#include "storage/cloud.h"
#include "storage/web.h"
#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/theme.h"
#include "updates.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMutex>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>

#include <optional>

namespace FaultSender {
namespace {

/**
 * La hoja «Fallos de Aula 122» del autor (el código que recibe, en `scripts/recibir-fallos.gs`). Es pública: con ella se entrega un
 * reporte, no se lee la hoja. Vacía, no sale ni se pregunta nada.
 */
constexpr auto kAddress = "https://script.google.com/macros/s/AKfycbwXsZyQTZgQL25TMvcNZxAxkTjWf-0pf-RFwP_oybwibv1jbeoez097fwA6jwkOWxtu/exec";

constexpr auto kAnswer = "fallos/mandar";
constexpr auto kSeen = "fallos/visto";
constexpr int kSteps = 40;       //!< pasos del código que se mandan
constexpr int kMost = 10;        //!< reportes que esperan, a lo más
constexpr int kDays = 30;        //!< un reporte más viejo ya no sirve
constexpr int kLargest = 64 * 1024;

QMutex s_lock;    //!< lo que cambian las pruebas
QMutex s_sending; //!< uno a la vez
std::optional<QString> s_address;
QString s_folder;

QString folder()
{
    QMutexLocker lock(&s_lock);
    return s_folder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/fallos" : s_folder;
}

QFileInfoList queue()
{
    return QDir(folder()).entryInfoList({ "*.json" }, QDir::Files, QDir::Time | QDir::Reversed); // del más viejo al más nuevo
}

/** Un dato corto que debe tener cierta forma; con otra, no se manda. */
QString shaped(const QJsonValue& _value, const char* _shape)
{
    const QString text = _value.toString();
    return QRegularExpression(QRegularExpression::anchoredPattern(QLatin1String(_shape))).match(text).hasMatch() ? text : QString();
}

QJsonArray steps(const QJsonArray& _frames, const QJsonArray& _images)
{
    QJsonArray all;
    for (const QJsonValue& value : _frames) {
        if (all.size() == kSteps) {
            break;
        }
        const QJsonObject frame = value.toObject();
        const QJsonObject image = _images.at(frame["imageIndex"].toInt(-1)).toObject();
        const QString path = image["path"].toString();
        // Solo lo de Aula y lo de macOS: el nombre de otro programa metido ahí no es asunto nuestro.
        const bool known = path.contains(".app/Contents/MacOS/Aula122") || path.contains("Aula 122.app/Contents/Frameworks/")
            || path.contains("Aula 122.app/Contents/PlugIns/") || path.startsWith("/System/") || path.startsWith("/usr/lib/");
        QJsonObject step { { "parte", known ? QFileInfo(path).fileName().left(80) : QStringLiteral("otra") } };
        if (known) {
            step["lugar"] = frame["imageOffset"].toInteger();
            if (const QString name = frame["symbol"].toString().left(300); !name.isEmpty()) {
                step["funcion"] = name;
            }
        }
        all.append(step);
    }
    return all;
}

bool store(const QByteArray& _report)
{
    const QString id = QJsonDocument::fromJson(_report).object()["reporte"].toString();
    QDir().mkpath(folder());
    QSaveFile file(folder() + '/' + id + ".json");
    return file.open(QIODevice::WriteOnly) && file.write(_report) == _report.size() && file.commit();
}

/** Desde cuándo un cierre es nuevo. La primera vez, solo cuenta el de la vez pasada, no los de hace semanas. */
QDateTime seen()
{
    const qint64 last = QSettings().value(kSeen).toLongLong();
    if (last > 0) {
        return QDateTime::fromMSecsSinceEpoch(last);
    }
    const QDateTime unfinished = FaultReport::unfinishedSince();
    return unfinished.isValid() ? unfinished : QDateTime::currentDateTime();
}

void markSeen()
{
    QDateTime newest = seen();
    const auto files = FaultReport::crashesSince(newest);
    for (const QString& file : files) {
        newest = std::max(newest, QFileInfo(file).lastModified());
    }
    QSettings().setValue(kSeen, newest.toMSecsSinceEpoch());
}

} // namespace

QString published()
{
    return QString::fromLatin1(kAddress);
}

QString address()
{
    QMutexLocker lock(&s_lock);
    // Las pruebas nunca mandan nada a la hoja de verdad, salvo la que lo pide.
    return s_address ? *s_address : QStandardPaths::isTestModeEnabled() ? QString() : QString::fromLatin1(kAddress);
}

void setAddress(const QString& _address)
{
    QMutexLocker lock(&s_lock);
    s_address = _address;
}

void setFolder(const QString& _queue)
{
    QMutexLocker lock(&s_lock);
    s_folder = _queue;
}

Answer answer()
{
    const QVariant value = QSettings().value(kAnswer);
    return !value.isValid() ? Answer::NotAsked : value.toBool() ? Answer::Yes : Answer::No;
}

void setAnswer(bool _yes, bool _past)
{
    if (!_past || !_yes) {
        markSeen();
    }
    QSettings().setValue(kAnswer, _yes);
    if (!_yes) { // lo que esperaba ya no sale
        for (const QFileInfo& file : queue()) {
            QFile::remove(file.filePath());
        }
    }
}

QByteArray distill(const QByteArray& _ips)
{
    // Un .ips son dos JSON: un renglón de resumen y el informe.
    const qsizetype cut = _ips.indexOf('\n');
    const QJsonObject head = QJsonDocument::fromJson(_ips.left(std::max<qsizetype>(cut, 0))).object();
    const QJsonObject all = QJsonDocument::fromJson(_ips.mid(cut + 1)).object();
    const QJsonArray threads = all["threads"].toArray(), images = all["usedImages"].toArray();
    const QJsonObject thread = threads.at(all["faultingThread"].toInt(-1)).toObject();
    if (cut < 0 || head["bundleID"].toString() != "app.diez50.aula" || head["bug_type"].toString() != "309" || thread.isEmpty()) {
        return {};
    }
    const QJsonObject exception = all["exception"].toObject(), end = all["termination"].toObject(), system = all["osVersion"].toObject();
    constexpr auto kDate = "yyyy-MM-dd HH:mm:ss";
    const auto when = [&](const char* _key) { return QDateTime::fromString(all[QLatin1String(_key)].toString().left(19), kDate); };
    const QDateTime opened = when("procLaunch"), closed = when("captureTime");
    QJsonObject report {
        { "formato", 1 },
        { "reporte", QUuid::createUuid().toString(QUuid::WithoutBraces) }, // al azar: no dice de quién es
        { "aula", shaped(head["app_version"], "[0-9.]{1,20}") },
        { "macos", shaped(system["train"], "macOS [0-9.]{1,12}") },
        { "mac", shaped(all["modelCode"], "[A-Za-z]{1,20}[0-9]{1,3},[0-9]{1,3}") },
        { "memoria_gb", FaultReport::memoryGigabytes() },
        { "fallo", shaped(exception["type"], "[A-Z_]{1,40}") },
        { "senal", shaped(exception["signal"], "[A-Z0-9_]{1,20}") },
        { "motivo", shaped(end["indicator"], "[A-Za-z0-9 :_-]{1,80}") },
        { "hilo_principal", all["faultingThread"].toInt() == 0 },
        { "compilacion", shaped(head["slice_uuid"], "[0-9a-f-]{36}") },
        { "pasos", steps(thread["frames"].toArray(), images) },
    };
    if (closed.isValid()) {
        report["dia"] = closed.toString("yyyy-MM-dd"); // el día basta; la hora diría a qué hora escribe
        if (opened.isValid()) {
            report["segundos_abierta"] = opened.secsTo(closed);
        }
    }
    if (const auto thrown = all["lastExceptionBacktrace"].toArray(); !thrown.isEmpty()) {
        report["pasos_excepcion"] = steps(thrown, images);
    }
    return QJsonDocument(report).toJson(QJsonDocument::Compact);
}

QString readable(const QByteArray& _report)
{
    const QJsonObject all = QJsonDocument::fromJson(_report).object();
    const auto one = [&all](const char* _key) { return all[QLatin1String(_key)].toString(); };
    QStringList text;
    text << QObject::tr("Aula %1").arg(one("aula"))
         << QObject::tr("%1, %2, %3 GB de memoria").arg(one("macos"), one("mac")).arg(all["memoria_gb"].toInt())
         << QObject::tr("El %1, con Aula abierta %2 s").arg(one("dia")).arg(all["segundos_abierta"].toInteger())
         << QObject::tr("Fallo: %1 %2 (%3)").arg(one("fallo"), one("senal"), one("motivo"))
         << QObject::tr("Compilación %1").arg(one("compilacion"))
         << QObject::tr("Reporte %1 (número al azar)").arg(one("reporte"));
    for (const auto& [key, title] : { std::pair { "pasos", QObject::tr("Por dónde iba el código:") },
                                      std::pair { "pasos_excepcion", QObject::tr("Dónde empezó el error:") } }) {
        const QJsonArray list = all[QLatin1String(key)].toArray();
        if (list.isEmpty()) {
            continue;
        }
        text << QString() << title;
        for (const QJsonValue& value : list) {
            const QJsonObject step = value.toObject();
            text << QStringLiteral("%1 · %2 %3").arg(step["parte"].toString(), step["funcion"].toString()).arg(step["lugar"].toInteger()).simplified();
        }
    }
    return text.join('\n');
}

QList<QByteArray> fresh()
{
    QList<QByteArray> all;
    const auto files = FaultReport::crashesSince(seen());
    for (const QString& path : files) {
        QFile file(path);
        if (all.size() < kMost && file.size() < 20 * 1024 * 1024 && file.open(QIODevice::ReadOnly)) {
            if (const QByteArray report = distill(file.readAll()); !report.isEmpty()) {
                all.append(report);
            }
        }
    }
    return all;
}

void collect()
{
    if (answer() == Answer::Yes && !address().isEmpty()) {
        const auto reports = fresh();
        for (const QByteArray& report : reports) {
            if (!store(report)) {
                qWarning("No se pudo guardar un reporte de fallo para mandarlo");
                return; // sin darlo por visto: se intenta la próxima vez
            }
        }
        const auto files = queue();
        for (int i = 0; i < files.size() - kMost; ++i) {
            QFile::remove(files.at(i).filePath());
        }
    }
    markSeen();
}

void send()
{
    if (answer() != Answer::Yes || address().isEmpty() || queue().isEmpty()) {
        return;
    }
    Cloud::pool()->start([] {
        if (!s_sending.tryLock()) {
            return;
        }
        for (const QFileInfo& info : queue()) {
            QFile file(info.filePath());
            const QString where = address();
            if (answer() != Answer::Yes || where.isEmpty()) {
                break; // cambió de opinión mientras tanto
            }
            if (info.lastModified().daysTo(QDateTime::currentDateTime()) > kDays || info.size() > kLargest) {
                file.remove();
                continue;
            }
            if (!file.open(QIODevice::ReadOnly)) {
                continue;
            }
            const QByteArray report = file.readAll();
            file.close();
            // Solo cuenta si quien recibe lo dice: una página de error también contesta.
            if (Web::post(where, report).trimmed() != "recibido") {
                break; // sin internet o caído: en una hora se vuelve a intentar
            }
            file.remove();
        }
        s_sending.unlock();
    });
}

int waiting()
{
    return int(queue().size());
}

bool watch(QWidget* _window, const std::function<bool()>& _isFree, const std::function<void(const QString&)>& _ask)
{
    if (address().isEmpty()) {
        return false;
    }
    auto timer = new QTimer(_window);
    QObject::connect(timer, &QTimer::timeout, _window, [] { send(); });
    timer->start(60 * 60 * 1000);
    if (answer() == Answer::NotAsked) {
        const auto reports = fresh();
        if (reports.isEmpty()) {
            markSeen();
            return false;
        }
        Updates::whenQuiet(_window, "esperaFallo", _isFree, [_ask, what = readable(reports.first())] { _ask(what); });
        return true;
    }
    collect();
    send();
    return answer() == Answer::Yes;
}

} // namespace FaultSender

FaultQuestion::FaultQuestion(QWidget* _parent, const QString& _what)
    : QWidget(_parent)
{
    setObjectName("preguntaFallos");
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
    layout->addWidget(text(tr("¿Mandar los fallos a Diez50?"), "titulo"));
    layout->addWidget(text(tr("La vez pasada Aula se cerró de golpe. Si dices que sí, este cierre y los que vengan se mandan solos, para "
                              "poder arreglarlos. Nunca lleva lo que escribes ni los nombres de tus proyectos."), "cuerpo"));
    layout->addSpacing(8);
    auto label = text(tr("Esto es todo lo que se manda"), "rotulo");
    Theme::setLabelFont(label, Theme::FontRole::Overline);
    layout->addWidget(label);
    auto what = new QPlainTextEdit(_what);
    what->setObjectName("queSeManda");
    what->setReadOnly(true);
    what->setFrameShape(QFrame::NoFrame);
    what->setMinimumHeight(70);
    what->viewport()->setAutoFillBackground(false);
    what->document()->setDocumentMargin(16);
    layout->addWidget(what, 1);
    layout->addWidget(text(tr("Se cambia cuando quieras en Ajustes › General."), "pista"));
    layout->addSpacing(12);
    auto no = push(tr("No mandar"), "contorno");
    auto yes = push(tr("Mandar los fallos"), "lleno");
    auto buttons = new QHBoxLayout;
    buttons->setSpacing(10);
    buttons->addStretch();
    buttons->addWidget(no);
    buttons->addWidget(yes);
    layout->addLayout(buttons);
    connect(no, &QPushButton::clicked, this, [this] {
        FaultSender::setAnswer(false, true);
        emit left();
    });
    connect(yes, &QPushButton::clicked, this, [this] {
        FaultSender::setAnswer(true, true);
        FaultSender::collect();
        FaultSender::send();
        emit left();
    });
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &FaultQuestion::style);
    style();
    PageSheet::setIdealSize(this, 560, 600);
}

void FaultQuestion::style()
{
    setStyleSheet(Glass::styleSheet() + Glass::fieldStyleSheet()
                  + QStringLiteral("QLabel#titulo { color: %1; font-size: 28px; font-weight: 600; }"
                                   "QLabel#cuerpo { color: %1; font-size: 14px; }"
                                   "QLabel#pista, QLabel#rotulo { color: %2; }"
                                   "QPlainTextEdit#queSeManda { background: %3; border: none; border-radius: 16px; color: %1; font-size: 12px; }")
                        .arg(Glass::css(Glass::ink()), Glass::css(Glass::mute()), Glass::css(Glass::hover())));
}
