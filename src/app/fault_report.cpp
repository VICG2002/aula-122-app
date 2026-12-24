#include "fault_report.h"

#include "theme/widgets.h"

#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QVBoxLayout>

#include <csignal>
#include <sys/sysctl.h>
#include <unistd.h>

namespace FaultReport {
namespace {

constexpr int kCrashes = 5;
constexpr int kCrashDays = 30;

QString s_logs;
QString s_crashes;
QString s_marker;
bool s_mine = false;
/** Cuándo se abrió la vez que no terminó bien (nulo: terminó bien). */
QDateTime s_unfinished;

QString logs() { return s_logs.isEmpty() ? QDir::home().filePath("Library/Logs/Aula 122") : s_logs; }
QString crashes() { return s_crashes.isEmpty() ? QDir::home().filePath("Library/Logs/DiagnosticReports") : s_crashes; }
QString marker()
{
    return s_marker.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/abierta" : s_marker;
}

/** Los informes de cierre de Aula que hizo macOS, del más nuevo al más viejo. */
QFileInfoList crashFiles(const QDateTime& _since)
{
    QFileInfoList files = QDir(crashes()).entryInfoList({ "Aula122*.ips", "Aula122*.crash", "Aula122*.hang" }, QDir::Files, QDir::Time);
    files.removeIf([&](const QFileInfo& _file) { return _file.lastModified() < _since; });
    return files;
}

QString machine()
{
    char model[128] = {};
    size_t size = sizeof(model) - 1;
    sysctlbyname("hw.model", model, &size, nullptr, 0);
    return QString("%1, %2 GB de memoria, %3").arg(QString::fromLatin1(model)).arg(memoryGigabytes()).arg(QSysInfo::currentCpuArchitecture());
}

/** Copia un texto sin el nombre de la cuenta: la carpeta personal queda como «~». */
bool copyClean(const QString& _from, const QString& _to)
{
    QFile in(_from);
    QFile out(_to);
    if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly)) {
        return false;
    }
    QByteArray bytes = in.readAll();
    const QByteArray home = QDir::homePath().toUtf8();
    bytes.replace(home, "~");
    bytes.replace(QByteArray(home).replace('/', "\\/"), "~"); // así van las rutas en un .ips
    return out.write(bytes) == bytes.size();
}

} // namespace

void setFolders(const QString& _logs, const QString& _crashes, const QString& _marker)
{
    s_logs = _logs;
    s_crashes = _crashes;
    s_marker = _marker;
}

void started()
{
    s_unfinished = {};
    s_mine = false;
    QFile file(marker());
    if (file.open(QIODevice::ReadOnly)) {
        const qint64 pid = file.readAll().trimmed().toLongLong();
        file.close();
        if (pid > 0 && pid != getpid() && kill(pid_t(pid), 0) == 0) {
            return; // otra Aula abierta: la marca es suya
        }
        s_unfinished = QFileInfo(file).lastModified();
        qWarning("La vez pasada (abierta %s) Aula no terminó de cerrarse", qPrintable(s_unfinished.toString(Qt::ISODate)));
    }
    QDir().mkpath(QFileInfo(marker()).absolutePath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QByteArray::number(qint64(getpid())));
        s_mine = true;
    }
}

void ended()
{
    if (s_mine) {
        QFile::remove(marker());
        s_mine = false;
    }
}

bool crashedLastTime()
{
    return s_unfinished.isValid() && !crashFiles(s_unfinished).isEmpty();
}

QDateTime unfinishedSince()
{
    return s_unfinished;
}

QStringList crashesSince(const QDateTime& _since)
{
    QStringList paths;
    const auto files = crashFiles(_since);
    for (const QFileInfo& file : files) {
        if (file.suffix() == "ips" && file.lastModified() > _since) {
            paths << file.filePath();
        }
    }
    return paths;
}

int memoryGigabytes()
{
    qint64 memory = 0;
    size_t size = sizeof(memory);
    sysctlbyname("hw.memsize", &memory, &size, nullptr, 0);
    return int(memory >> 30);
}

QString make(const QString& _folder, const QString& _note, const QImage& _window, QString* _error)
{
    const auto fail = [&](const QString& _why) {
        if (_error) {
            *_error = _why;
        }
        return QString();
    };
    const QDateTime now = QDateTime::currentDateTime();
    const QString name = "Aula 122 - reporte " + now.toString("yyyy-MM-dd HH.mm.ss");
    QTemporaryDir work;
    const QString dir = work.filePath(name);
    if (!work.isValid() || !QDir().mkpath(dir)) {
        return fail(QObject::tr("No se pudo preparar el reporte."));
    }
    QStringList text;
    text << "Aula 122 " + QApplication::applicationVersion() << now.toString(Qt::ISODate)
         << QSysInfo::prettyProductName() + " (" + QSysInfo::kernelVersion() + ")" << machine();
    for (const QScreen* screen : QGuiApplication::screens()) {
        text << QString("Pantalla %1 × %2 a %3×, %4 Hz").arg(screen->size().width()).arg(screen->size().height())
                    .arg(screen->devicePixelRatio()).arg(qRound(screen->refreshRate()));
    }
    text << QString("Libre en el disco: %1 GB").arg(QStorageInfo(QDir::homePath()).bytesAvailable() / 1000000000);
    text << QString() << "Qué pasó:" << (_note.trimmed().isEmpty() ? QString("(sin nota)") : _note.trimmed()) << QString();
    QFile summary(dir + "/reporte.txt");
    if (!summary.open(QIODevice::WriteOnly) || summary.write(text.join('\n').toUtf8()) < 0) {
        return fail(QObject::tr("No se pudo escribir el reporte."));
    }
    summary.close();
    for (const QString& log : { QStringLiteral("aula.log"), QStringLiteral("aula.log.1") }) {
        if (QFileInfo::exists(logs() + '/' + log)) {
            copyClean(logs() + '/' + log, dir + '/' + log);
        }
    }
    const QFileInfoList files = crashFiles(now.addDays(-kCrashDays));
    for (int i = 0; i < std::min<int>(kCrashes, files.size()); ++i) {
        copyClean(files.at(i).filePath(), dir + '/' + files.at(i).fileName());
    }
    if (!_window.isNull()) {
        _window.save(dir + "/ventana.png");
    }
    const QString target = QDir(_folder).filePath(name + ".zip");
    QProcess zip;
    zip.start("/usr/bin/ditto", { "-c", "-k", "--norsrc", "--keepParent", dir, target });
    if (!zip.waitForFinished(20000) || zip.exitCode() != 0 || !QFileInfo::exists(target)) {
        return fail(QObject::tr("No se pudo guardar el reporte en %1.").arg(QDir::toNativeSeparators(_folder)));
    }
    return target;
}

void ask(QWidget* _parent)
{
    // La ventana se retrata antes de taparla con la pregunta.
    const QImage window = _parent ? _parent->window()->grab().toImage() : QImage();
    QDialog dialog(_parent);
    dialog.setWindowTitle(QObject::tr("Reportar un fallo"));
    auto layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 22, 24, 20);
    layout->setSpacing(14);
    auto question = new QLabel(QObject::tr("¿Qué estabas haciendo y qué pasó?"));
    auto note = new QPlainTextEdit;
    note->setObjectName("notaFallo");
    note->setMinimumSize(420, 110);
    auto picture = new QCheckBox(QObject::tr("Incluir una imagen de la ventana (se lee lo que haya en ella)"));
    auto what = new QLabel(QObject::tr("Se guarda un .zip en el Escritorio con la bitácora, los cierres inesperados de los últimos "
                                       "30 días y qué Mac es. La bitácora puede traer nombres de proyectos y documentos, nunca lo "
                                       "que escribiste. Aula no lo manda a ningún lado: lo envías tú."));
    what->setWordWrap(true);
    auto buttons = new QDialogButtonBox;
    buttons->addButton(QObject::tr("Guardar el reporte"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QObject::tr("Cancelar"), QDialogButtonBox::RejectRole);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(question);
    layout->addWidget(note);
    layout->addWidget(picture);
    layout->addWidget(what);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QString error;
    const QString path = make(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation), note->toPlainText(),
                              picture->isChecked() ? window : QImage(), &error);
    if (path.isEmpty()) {
        QMessageBox::warning(_parent, QObject::tr("Reportar un fallo"), error);
        return;
    }
    QProcess::startDetached("/usr/bin/open", { "-R", path });
}

} // namespace FaultReport
