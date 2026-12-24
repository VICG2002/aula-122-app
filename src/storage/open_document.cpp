#include "open_document.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include "autosaves.h"

#include <QSaveFile>

namespace {
QString s_rescueFolder;
}

void OpenDocument::setRescueFolder(const QString& _folder)
{
    s_rescueFolder = _folder;
}

bool OpenDocument::open(const ProjectFolder& _project, const QString& _file, QString* _text,
                        QString* _error)
{
    QString error;
    const QString text = _project.readDocument(_file, &error);
    if (!error.isEmpty()) {
        if (_error) {
            *_error = error;
        }
        return false;
    }
    close();
    m_project = _project;
    m_file = _file;
    m_onDisk = text;
    m_clean = text;
    *_text = text;
    return true;
}

void OpenDocument::close()
{
    *this = OpenDocument();
}

QString OpenDocument::file() const
{
    return m_file;
}

void OpenDocument::setFile(const QString& _file)
{
    m_file = _file;
}

void OpenDocument::setClean(const QString& _canonical)
{
    m_clean = _canonical;
}

OpenDocument::Saved OpenDocument::save(const QString& _text, QString* _error)
{
    if (m_file.isEmpty() || ProjectFolder::isPdf(m_file)) {
        return Saved::Nothing;
    }
    QString error;
    const auto failed = [&] {
        rescue(_text);
        if (_error) {
            *_error = error;
        }
        return Saved::Failed;
    };
    if (m_conflict) {
        return writeAside(_text, &error) ? Saved::Aside : failed();
    }
    std::optional<QByteArray> seen; // lo que hay en el disco, tal cual; sin valor, no está
    if (QFileInfo::exists(m_project.documentPath(m_file))) {
        if (_text == m_clean) {
            clearRescue();
            return Saved::Nothing;
        }
        const QString now = m_project.readDocument(m_file, &error, &seen);
        if (!error.isEmpty()) {
            return failed();
        }
        if (now == _text) {
            accept(_text, _text);
            return Saved::Nothing;
        }
        if (now != m_onDisk) {
            // Cambió fuera y el aviso del sistema no había llegado.
            startConflict();
            return writeAside(_text, &error) ? Saved::Aside : failed();
        }
    }
    switch (m_project.replaceDocument(m_file, _text, seen, &error)) {
    case SafeWrite::Result::Written:
        break;
    case SafeWrite::Result::Changed:
        // Cambió en el instante entre mirarlo y escribirlo: sigue ahí, sin tocar.
        startConflict();
        return writeAside(_text, &error) ? Saved::Aside : failed();
    case SafeWrite::Result::Failed:
        return failed();
    }
    accept(_text, _text);
    Autosaves::keep(m_project.path(), m_file, _text);
    return Saved::Written;
}

OpenDocument::Disk OpenDocument::check(QString* _text) const
{
    if (ProjectFolder::isPdf(m_file)) {
        return Disk::Same;
    }
    if (!QFileInfo::exists(m_project.documentPath(m_file))) {
        return Disk::Missing;
    }
    QString error;
    const QString now = m_project.readDocument(m_file, &error);
    if (!error.isEmpty()) {
        return Disk::Unreadable;
    }
    if (_text) {
        *_text = now;
    }
    if (now == m_onDisk) {
        return Disk::Same;
    }
    return now.trimmed().isEmpty() && !m_onDisk.trimmed().isEmpty() ? Disk::Emptied : Disk::Changed;
}

void OpenDocument::accept(const QString& _text, const QString& _canonical)
{
    m_onDisk = _text;
    m_clean = _canonical;
    m_conflict = false;
    m_aside.clear();
    m_asideText.clear();
    clearRescue();
}

bool OpenDocument::inConflict() const
{
    return m_conflict;
}

void OpenDocument::startConflict()
{
    if (!m_conflict) {
        m_conflict = true;
        m_aside.clear();
        m_asideText.clear();
        qWarning("Conflicto: %s cambió en disco con cambios sin guardar aquí",
                 qUtf8Printable(m_file));
    }
}

bool OpenDocument::keepMine(const QString& _text, QString* _error)
{
    QString error;
    auto result = SafeWrite::Result::Changed;
    // Si vuelve a cambiar mientras se guarda, esa versión también se lleva su copia.
    for (int i = 0; i < 5 && result == SafeWrite::Result::Changed; ++i) {
        std::optional<QByteArray> seen;
        const QString theirs = m_project.readDocument(m_file, &error, &seen);
        const bool differs = seen && theirs != _text && !theirs.trimmed().isEmpty();
        result = !error.isEmpty()
                || (differs && m_project.writeDocumentConflictCopy(m_file, theirs, &error).isEmpty())
            ? SafeWrite::Result::Failed
            : m_project.replaceDocument(m_file, _text, seen, &error);
    }
    if (result != SafeWrite::Result::Written) {
        if (error.isEmpty()) {
            error = QObject::tr("Otro programa está cambiando %1.").arg(m_file);
        }
        rescue(_text);
        if (_error) {
            *_error = error;
        }
        return false;
    }
    accept(_text, _text);
    return true;
}

bool OpenDocument::takeTheirs(const QString& _mine, QString* _theirs, QString* _error)
{
    QString error;
    const QString theirs = m_project.readDocument(m_file, &error);
    if (!error.isEmpty() || (_mine != theirs && !writeAside(_mine, &error))) {
        if (_error) {
            *_error = error;
        }
        return false;
    }
    *_theirs = theirs;
    return true;
}

QString OpenDocument::asidePath() const
{
    return m_aside;
}

QString OpenDocument::rescuePath() const
{
    return m_rescue;
}

bool OpenDocument::writeAside(const QString& _text, QString* _error)
{
    if (!m_aside.isEmpty() && m_asideText == _text && QFileInfo::exists(m_aside)) {
        return true;
    }
    if (m_aside.isEmpty()) {
        m_aside = m_project.writeDocumentConflictCopy(m_file, _text, _error);
        if (m_aside.isEmpty()) {
            return false;
        }
    } else if (!m_project.writeDocument(QFileInfo(m_aside).fileName(), _text, _error)) {
        return false;
    }
    m_asideText = _text;
    clearRescue();
    return true;
}

void OpenDocument::rescue(const QString& _text)
{
    if (s_rescueFolder.isEmpty()) {
        return;
    }
    QDir().mkpath(s_rescueFolder);
    QString path = m_rescue;
    if (path.isEmpty()) {
        const QString name = QFileInfo(m_project.path()).fileName() + " - "
            + QString(m_file).replace('/', " - ").chopped(m_file.endsWith(".md") ? 3 : 0);
        const QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd HHmmss");
        path = QDir(s_rescueFolder).filePath(QString("%1 (%2).md").arg(name, stamp));
        for (int n = 2; QFileInfo::exists(path); ++n) {
            path = QDir(s_rescueFolder).filePath(QString("%1 (%2 %3).md").arg(name, stamp).arg(n));
        }
    }
    QSaveFile file(path);
    const QByteArray bytes = _text.toUtf8();
    if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit()) {
        m_rescue = path;
        qWarning("Texto de %s rescatado en %s", qUtf8Printable(m_file), qUtf8Printable(path));
    } else {
        qWarning("Tampoco se pudo rescatar el texto de %s", qUtf8Printable(m_file));
    }
}

void OpenDocument::clearRescue()
{
    // Ya está guardado en su lugar: la copia de rescate, hecha aquí mismo, sobra.
    if (!m_rescue.isEmpty()) {
        QFile::remove(m_rescue);
        m_rescue.clear();
    }
}
