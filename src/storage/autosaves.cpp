#include "autosaves.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

namespace Autosaves {
namespace {

constexpr auto kStamp = "yyyy-MM-dd HH.mm.ss";
constexpr qint64 kEverySeconds = 5 * 60;
// Por turnos, como DaVinci (en la Mac del autor: 8 recientes, 2 por hora y 2 por día). El texto casi no pesa: aquí, más.
constexpr int kRecent = 12;
constexpr int kHourly = 12;
constexpr int kDaily = 14;

QString s_folder;

QDateTime whenOf(const QString& _path)
{
    return QDateTime::fromString(QFileInfo(_path).completeBaseName(), kStamp);
}

QString documentFolder(const QString& _projectDir, const QString& _file)
{
    return folderFor(_projectDir) + '/' + QString(_file).replace('/', QLatin1String(" - "));
}

} // namespace

void setFolder(const QString& _folder)
{
    s_folder = _folder;
}

QString folder()
{
    return s_folder;
}

QString folderFor(const QString& _projectDir)
{
    // La clave sale de la ruta: dos proyectos con el mismo nombre no se mezclan.
    const QString path = QFileInfo(_projectDir).absoluteFilePath();
    const QString key = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Md5).toHex().left(6);
    return QString("%1/%2 (%3)").arg(s_folder, QFileInfo(path).fileName(), key);
}

QStringList list(const QString& _projectDir, const QString& _file)
{
    static const QRegularExpression stamp(R"(^\d{4}-\d\d-\d\d \d\d\.\d\d\.\d\d\.md$)");
    QStringList paths;
    if (s_folder.isEmpty()) {
        return paths;
    }
    const auto entries = QDir(documentFolder(_projectDir, _file)).entryInfoList(QDir::Files, QDir::Name | QDir::Reversed);
    for (const QFileInfo& entry : entries) {
        if (stamp.match(entry.fileName()).hasMatch()) {
            paths << entry.filePath();
        }
    }
    return paths;
}

void keep(const QString& _projectDir, const QString& _file, const QString& _text, const QDateTime& _now)
{
    if (s_folder.isEmpty() || _file.isEmpty() || _text.trimmed().isEmpty()) {
        return;
    }
    QStringList copies = list(_projectDir, _file);
    if (!copies.isEmpty()) {
        const qint64 age = whenOf(copies.first()).secsTo(_now);
        if (age >= 0 && age < kEverySeconds) {
            return;
        }
    }
    const QString dir = documentFolder(_projectDir, _file);
    const QString path = dir + '/' + _now.toString(kStamp) + ".md";
    QDir().mkpath(dir);
    QSaveFile file(path);
    const QByteArray bytes = _text.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        qWarning("No se pudo hacer el autoguardado de %s", qUtf8Printable(_file));
        return; // sin copia nueva no se tira ninguna
    }
    copies = list(_projectDir, _file);
    QSet<QString> hours;
    QSet<QString> days;
    for (int i = 0; i < copies.size(); ++i) {
        const QDateTime when = whenOf(copies.at(i));
        const QString hour = when.toString("yyyy-MM-dd HH");
        const QString day = when.toString("yyyy-MM-dd");
        const bool lastOfHour = !hours.contains(hour) && hours.size() < kHourly;
        const bool lastOfDay = !days.contains(day) && days.size() < kDaily;
        hours.insert(hour);
        days.insert(day);
        if (i >= kRecent && !lastOfHour && !lastOfDay) {
            QFile::remove(copies.at(i));
        }
    }
}

} // namespace Autosaves
