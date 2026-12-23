#include "project_points.h"

#include "document/ficha.h"
#include "document/manuscript.h"
#include "document/work_time.h"
#include "storage/cloud.h"
#include "storage/cork_board.h"
#include "storage/memory_tidy.h"
#include "storage/project_folder.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

namespace {

/** Quien cambie cómo se cuenta lo escrito o las fichas sube el número. */
constexpr int kRulesVersion = 2;
constexpr int kPhrase = 6; //!< palabras seguidas que tienen que coincidir para que algo sea repetido
constexpr int kRepeats = 3; //!< cuántas veces cuenta la misma frase dentro de un documento
constexpr int kLeastLetters = 100; //!< lo mínimo para que un documento cuente como tal

/** Qué parte de _text no estaba en _known (0 a 1), y lo agrega. Compara palabras: ni signos ni mayúsculas hacen algo nuevo. */
qreal freshShare(const QString& _text, QSet<quint64>& _known)
{
    QVector<quint64> words;
    quint64 word = 0;
    for (const QChar c : _text) {
        if (c.isLetterOrNumber()) {
            word = (word ? word : 1469598103934665603ULL) ^ c.toLower().unicode();
            word *= 1099511628211ULL;
        } else if (word) {
            words.append(word);
            word = 0;
        }
    }
    if (word) {
        words.append(word);
    }
    if (words.isEmpty()) {
        return 0;
    }
    // Una palabra es repetida si alguna de las frases que la contienen ya estaba.
    QVector<bool> old(words.size(), false);
    QHash<quint64, int> here;
    const int length = int(std::min<qsizetype>(kPhrase, words.size()));
    for (qsizetype i = 0; i + length <= words.size(); ++i) {
        quint64 phrase = 0;
        for (int k = 0; k < length; ++k) {
            phrase = (phrase ^ words.at(i + k)) * 0x9E3779B97F4A7C15ULL;
            phrase ^= phrase >> 29;
        }
        if (_known.contains(phrase) || ++here[phrase] > kRepeats) {
            std::fill_n(old.begin() + i, length, true);
        }
    }
    for (auto it = here.cbegin(); it != here.cend(); ++it) {
        _known.insert(it.key());
    }
    return qreal(old.count(false)) / words.size();
}

QString cacheFile(const QString& _path)
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/puntos/")
        + QString::fromLatin1(QCryptographicHash::hash(_path.toUtf8(), QCryptographicHash::Md5).toHex());
}

/** Lo escrito, los documentos y las fichas: lo que cuesta leer. */
struct Written {
    QByteArray stamp;
    ProjectPoints points;
};

Written recall(const QString& _path)
{
    Written w;
    QFile file(cacheFile(_path));
    if (file.open(QIODevice::ReadOnly)) {
        QDataStream in(&file);
        auto& p = w.points;
        in >> w.stamp >> p.script >> p.prose >> p.poem >> p.documents >> p.characters >> p.locations;
        if (in.status() != QDataStream::Ok) {
            return {};
        }
    }
    return w;
}

void remember(const QString& _path, const Written& _w)
{
    QDir().mkpath(QFileInfo(cacheFile(_path)).path());
    QSaveFile file(cacheFile(_path));
    if (file.open(QIODevice::WriteOnly)) {
        QDataStream out(&file);
        const auto& p = _w.points;
        out << _w.stamp << p.script << p.prose << p.poem << p.documents << p.characters << p.locations;
        file.commit(); // sin caché se vuelve a contar, nada más
    }
}

ProjectPoints written(const ProjectFolder& _project)
{
    const QDir dir(_project.path());
    const auto documents = _project.documents();
    QStringList sheets;
    for (const char* folder : { ProjectFolder::kCharactersFolder, ProjectFolder::kLocationsFolder }) {
        for (const auto& name : QDir(dir.filePath(folder)).entryList({ "*.md" }, QDir::Files, QDir::Name)) {
            sheets.append(QLatin1String(folder) + '/' + name);
        }
    }
    QByteArray list;
    QDataStream out(&list, QIODevice::WriteOnly);
    out << kRulesVersion;
    bool complete = true;
    const auto note = [&](const QString& _file) {
        const QFileInfo info(_file);
        out << _file << info.size() << info.lastModified();
        return !Cloud::isMissing(_file);
    };
    for (const auto& document : documents) {
        out << int(document.kind) << document.title;
        note(_project.documentPath(document.file));
    }
    for (const auto& sheet : std::as_const(sheets)) {
        note(dir.filePath(sheet));
    }
    const Written before = recall(_project.path());
    Written now;
    now.stamp = QCryptographicHash::hash(list, QCryptographicHash::Md5);
    if (now.stamp == before.stamp) {
        return before.points;
    }

    ProjectPoints& p = now.points;
    QSet<quint64> known;
    QSet<QString> counted;
    for (const auto& document : documents) {
        if (document.kind == Manuscript::Kind::TitlePage || document.kind == Manuscript::Kind::Pdf) {
            continue;
        }
        QString error;
        const QString path = _project.documentPath(document.file);
        const QString text = Cloud::isMissing(path) ? QString() : _project.readDocument(document.file, &error);
        if (Cloud::isMissing(path) || !error.isEmpty()) {
            complete = false;
            continue;
        }
        const int percent = int(freshShare(text, known) * 100 + 1e-6) / ProjectPoints::kStep * ProjectPoints::kStep;
        const qreal letters = text.trimmed().size();
        switch (document.kind) {
        case Manuscript::Kind::Screenplay:
            p.script += qRound(std::min(60.0, letters / 1130) * 50 * percent / 100);
            break;
        case Manuscript::Kind::Poem:
            p.poem += qRound(letters / 700 * 200 * percent / 100);
            break;
        default:
            p.prose += qRound(letters / 1700 * 75 * percent / 100);
            break;
        }
        const QString group = QString::number(int(document.kind)) + '|' + document.title.trimmed();
        if (percent > 0 && letters >= kLeastLetters && !counted.contains(group)) {
            counted.insert(group);
            p.documents += 50;
        }
    }
    for (const auto& sheet : std::as_const(sheets)) {
        const bool person = sheet.startsWith(QLatin1String(ProjectFolder::kCharactersFolder));
        QFile file(dir.filePath(sheet));
        if (Cloud::isMissing(file.fileName()) || !file.open(QIODevice::ReadOnly)) {
            complete = false;
            continue;
        }
        const auto data = Ficha::parse(person ? Ficha::Type::Character : Ficha::Type::Location,
                                       ProjectFolder::decodeText(file.readAll()));
        if (MemoryTidy::hasData(data)) {
            (person ? p.characters : p.locations) += person ? 15 : 10;
        }
    }
    if (!complete) {
        return before.points.total() > p.total() ? before.points : p; // cuando baje de iCloud se cuenta entero
    }
    remember(_project.path(), now);
    return p;
}

/**
 * La jornada de cada día, entre todos los proyectos: primero se llena con lo escrito y lo pensado ocupa lo que sobre (el autor,
 * 23-dic). Así, escribir después de 8 horas de pensar cambia esas horas por las escritas, que valen más.
 */
int timePoints(const QString& _path, const QStringList& _all)
{
    const auto days = [](const QString& _project) {
        return Cloud::isMissing(WorkTime::filePath(_project)) ? QVector<WorkTime::Day>() : WorkTime::load(_project);
    };
    const auto own = days(_path);
    QVector<QVector<WorkTime::Day>> everyone { own };
    for (const auto& other : _all) {
        if (QDir::cleanPath(other) != QDir::cleanPath(_path)) {
            everyone.append(days(other));
        }
    }
    QHash<QDate, WorkTime::Time> total;
    for (const auto& day : WorkTime::merge(everyone)) {
        total[day.date] = { day.writing, day.thinking };
    }
    qreal points = 0;
    for (const auto& day : own) {
        const auto all = total.value(day.date);
        const int writing = std::min(all.writing, ProjectPoints::kDailySeconds);
        const int thinking = std::min(all.thinking, ProjectPoints::kDailySeconds - writing);
        // Si entre varios proyectos se pasa del tope, a cada uno le toca su parte.
        points += day.writing / 60.0 * writing / std::max(1, all.writing);
        points += day.thinking / 240.0 * thinking / std::max(1, all.thinking);
    }
    return int(points + 1e-6);
}

int corkPoints(const QString& _path)
{
    QFile file(QDir(_path).filePath(CorkBoard::kFile));
    CorkBoard board;
    if (Cloud::isMissing(file.fileName()) || !file.open(QIODevice::ReadOnly) || !CorkBoard::fromJson(file.readAll(), &board)) {
        return 0;
    }
    QSet<QString> papers;
    for (const auto& item : std::as_const(board.items)) {
        const QString inside = item.text.simplified() + item.file;
        if (!inside.isEmpty()) {
            papers.insert(QStringLiteral("%1|%2|%3").arg(int(item.kind)).arg(item.page).arg(inside));
        }
    }
    QSet<QString> threads;
    for (const auto& thread : std::as_const(board.threads)) {
        threads.insert(std::min(thread.from, thread.to) + '|' + std::max(thread.from, thread.to));
    }
    return int(papers.size()) * 3 + int(threads.size());
}

} // namespace

ProjectPoints ProjectPoints::read(const QString& _path, const QStringList& _all)
{
    const ProjectFolder project(_path);
    ProjectPoints p = written(project);
    QSet<QString> pdfs;
    for (const auto& document : project.documents()) {
        if (document.kind == Manuscript::Kind::Pdf) {
            pdfs.insert(document.file);
        }
    }
    p.pdfs = int(pdfs.size()) * 10;
    p.time = timePoints(_path, _all);
    p.cork = 0;
    p.cork = std::min(corkPoints(_path), std::max(kFreeCork, p.total() / 4)); // un cuarto de lo demás = un quinto del total
    return p;
}

QStringList ProjectPoints::breakdown() const
{
    const auto tr = [](const char* _text) { return QCoreApplication::translate("ProjectPoints", _text); };
    const QLocale locale(QLocale::Spanish, QLocale::Mexico);
    QStringList lines;
    for (const auto& [name, points] : { std::pair { tr("Guion"), script }, { tr("Prosa"), prose }, { tr("Poema"), poem },
                                        { tr("Documentos"), documents }, { tr("Personajes"), characters },
                                        { tr("Locaciones"), locations }, { tr("Corcho"), cork }, { tr("PDF"), pdfs },
                                        { tr("Tiempo"), time } }) {
        if (points > 0) {
            lines.append(name + ": " + locale.toString(points));
        }
    }
    return lines;
}
