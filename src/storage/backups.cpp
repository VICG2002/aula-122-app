#include "backups.h"

#include "cloud.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QRegularExpression>
#include <QSet>

namespace Backups {

namespace {

constexpr auto kStampFormat = "yyyy-MM-dd HH.mm.ss";
constexpr auto kFingerprintFile = ".huella";
/** En la carpeta de copias de cada proyecto: de qué carpeta son. */
constexpr auto kOriginFile = ".proyecto";
/** Además de las más nuevas: la última de cada día y, más atrás, la última de cada mes. */
constexpr int kDailyCopies = 30;
constexpr int kMonthlyCopies = 12;

/** Una huella del contenido: nombres, tamaños y fechas de todos los archivos. */
QByteArray fingerprint(const QString& _dir)
{
    QStringList entries;
    QDirIterator it(_dir, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        if (info.fileName() == kFingerprintFile || info.fileName() == ".DS_Store") {
            continue;
        }
        // El reloj de trabajo cambia cada minuto: por sí solo no merece una copia (llenaba las
        // siete con puras iguales y sacaba las buenas).
        if (QDir(_dir).relativeFilePath(info.filePath()) == QLatin1String(".aula/tiempo.json")) {
            continue;
        }
        entries << QString("%1|%2|%3")
                       .arg(QDir(_dir).relativeFilePath(info.filePath()))
                       .arg(info.size())
                       .arg(info.lastModified().toMSecsSinceEpoch());
    }
    entries.sort();
    return QCryptographicHash::hash(entries.join('\n').toUtf8(), QCryptographicHash::Sha1).toHex();
}

/**
 * De dónde copiar un archivo que solo está en iCloud: de la copia anterior, si es el mismo (tamaño y fecha). Bajar
 * otra vez cientos de megas de fotos que no cambiaron detenía la copia, y con ella la apertura del proyecto.
 */
QString sourceOf(const QFileInfo& _file, const QString& _previous)
{
    if (!_previous.isEmpty() && Cloud::isMissing(_file.filePath())) {
        const QFileInfo before(_previous + '/' + _file.fileName());
        if (before.isFile() && before.size() == _file.size() && before.lastModified() == _file.lastModified()
            && !Cloud::isMissing(before.filePath())) {
            return before.filePath();
        }
    }
    return _file.filePath();
}

/** _previous: la misma carpeta en la copia anterior, o vacío. */
bool copyTree(const QString& _from, const QString& _to, const QString& _previous, QString* _error)
{
    if (!QDir().mkpath(_to)) {
        *_error = QString("No se pudo crear %1.").arg(_to);
        return false;
    }
    const auto entries = QDir(_from).entryInfoList(QDir::Files | QDir::Dirs | QDir::Hidden
                                                   | QDir::NoDotAndDotDot);
    for (const QFileInfo& entry : entries) {
        const QString target = _to + "/" + entry.fileName();
        if (entry.isSymLink() || entry.fileName() == ".DS_Store") {
            continue;
        }
        if (entry.isDir()) {
            if (!copyTree(entry.filePath(), target, _previous.isEmpty() ? QString() : _previous + '/' + entry.fileName(), _error)) {
                return false;
            }
        } else if (!QFile::copy(sourceOf(entry, _previous), target)) {
            *_error = QString("No se pudo copiar %1.").arg(entry.fileName());
            return false;
        }
        // La copia conserva la fecha del original: así la huella dice lo mismo.
        if (entry.isFile()) {
            QFile copy(target);
            if (copy.open(QIODevice::ReadWrite)) {
                copy.setFileTime(entry.lastModified(), QFileDevice::FileModificationTime);
            }
        }
    }
    return true;
}

} // namespace

QString folderFor(const QString& _projectDir, const QString& _backupsFolder)
{
    const QString project = QFileInfo(_projectDir).absoluteFilePath();
    const QString base = QDir(_backupsFolder).filePath(QFileInfo(_projectDir).fileName());
    QString folder = base;
    // Dos proyectos con el mismo nombre de carpeta no comparten copias: unas sacarían a otras.
    for (int n = 2; n < 100; ++n) {
        QFile file(folder + '/' + kOriginFile);
        const QString origin
            = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
        if (origin.isEmpty() || origin == project || !QFileInfo(origin).isDir()) {
            break; // libre, la suya, o de un proyecto que se movió de lugar
        }
        folder = QString("%1 (%2)").arg(base).arg(n);
    }
    return folder;
}

QVector<Copy> list(const QString& _projectDir, const QString& _backupsFolder)
{
    QVector<Copy> copies;
    static const QRegularExpression stamp(R"(^\d{4}-\d\d-\d\d \d\d\.\d\d\.\d\d$)");
    const QDir folder(folderFor(_projectDir, _backupsFolder));
    const auto entries = folder.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (const QFileInfo& entry : entries) {
        if (stamp.match(entry.fileName()).hasMatch()) {
            copies.append({ entry.filePath(), QDateTime::fromString(entry.fileName(), kStampFormat) });
        }
    }
    return copies;
}

QString make(const QString& _projectDir, const QString& _backupsFolder, int _keep, QString* _error)
{
    // La copia de cada 20 minutos va en segundo plano; que dos no se crucen.
    static QMutex mutex;
    const QMutexLocker lock(&mutex);
    QString error;
    auto fail = [&](const QString& _why) {
        if (_error) {
            *_error = _why;
        }
        return QString();
    };
    if (!QFileInfo(_projectDir).isDir()) {
        return fail(QString("No está la carpeta del proyecto."));
    }
    const QString projectPath = QFileInfo(_projectDir).canonicalFilePath();
    const QString backupsPath = QDir(_backupsFolder).absolutePath();
    if (backupsPath.startsWith(projectPath + "/") || backupsPath == projectPath) {
        return fail(QString("La carpeta de copias no puede estar dentro del proyecto."));
    }

    const QByteArray print = fingerprint(_projectDir);
    const auto existing = list(_projectDir, _backupsFolder);
    if (!existing.isEmpty()) {
        QFile last(existing.first().path + "/" + kFingerprintFile);
        if (last.open(QIODevice::ReadOnly) && last.readAll().trimmed() == print) {
            return existing.first().path; // nada cambió
        }
    }

    const QString target = QDir(folderFor(_projectDir, _backupsFolder))
                               .filePath(QDateTime::currentDateTime().toString(kStampFormat));
    if (QFileInfo::exists(target)) {
        return target;
    }
    if (!copyTree(_projectDir, target, existing.isEmpty() ? QString() : existing.first().path, &error)) {
        QDir(target).removeRecursively(); // una copia a medias no sirve
        return fail(error);
    }
    QFile file(target + "/" + kFingerprintFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(print);
    }

    QFile origin(folderFor(_projectDir, _backupsFolder) + '/' + kOriginFile);
    if (origin.open(QIODevice::WriteOnly)) {
        origin.write(QFileInfo(_projectDir).absoluteFilePath().toUtf8());
    }

    // Se quedan las _keep más nuevas, la última de cada día (30 días con copias) y la última de
    // cada mes (12): un día de mucho trabajo no saca las de los días anteriores.
    const auto copies = list(_projectDir, _backupsFolder);
    QSet<QString> days;
    QSet<QString> months;
    for (int i = 0; i < copies.size(); ++i) {
        const QString day = copies.at(i).when.toString("yyyy-MM-dd");
        const QString month = copies.at(i).when.toString("yyyy-MM");
        const bool lastOfDay = !days.contains(day) && days.size() < kDailyCopies;
        const bool lastOfMonth = !months.contains(month) && months.size() < kMonthlyCopies;
        days.insert(day);
        months.insert(month);
        if (i >= std::max(1, _keep) && !lastOfDay && !lastOfMonth) {
            QDir(copies.at(i).path).removeRecursively();
        }
    }
    return target;
}

} // namespace Backups
