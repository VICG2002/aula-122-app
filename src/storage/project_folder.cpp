#include "project_folder.h"

#include <QDir>
#include <algorithm>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <QSaveFile>
#include <QJsonObject>
#include <QJsonDocument>
#include <QStringDecoder>

#include <functional>

namespace {

bool writeFileAtomically(const QString& _filePath, const QString& _content, QString* _error)
{
    QSaveFile file(_filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        if (_error) {
            *_error = QObject::tr("No se pudo abrir %1 para escribir: %2")
                          .arg(_filePath, file.errorString());
        }
        return false;
    }
    const QByteArray bytes = _content.toUtf8();
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        if (_error) {
            *_error = QObject::tr("No se pudo guardar %1: %2").arg(_filePath, file.errorString());
        }
        return false;
    }
    return true;
}

QString readFile(const QString& _filePath, QString* _error, std::optional<QByteArray>* _raw = nullptr)
{
    if (_raw) {
        _raw->reset();
    }
    QFile file(_filePath);
    if (!file.exists()) {
        return {};
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (_error) {
            *_error = QObject::tr("No se pudo leer %1: %2").arg(_filePath, file.errorString());
        }
        return {};
    }
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        // Una lectura a medias (iCloud sin bajar, disco que se fue) no es el texto.
        if (_error) {
            *_error = QObject::tr("No se pudo leer %1: %2").arg(_filePath, file.errorString());
        }
        return {};
    }
    if (_raw) {
        *_raw = bytes;
    }
    return ProjectFolder::decodeText(bytes);
}

/** Cuántas veces se vuelve a leer y a intentar si otro programa escribe justo a la vez. */
constexpr int kTries = 5;

QString keepsChanging(const QString& _filePath)
{
    return QObject::tr("Otro programa está cambiando %1: no se escribió nada encima.").arg(_filePath);
}

bool fail(QString* _error, const QString& _why)
{
    if (_error) {
        *_error = _why;
    }
    return false;
}

/** _proyecto.md, o falso si no se pudo leer o vino vacío: de ahí no se deduce nada. */
bool readCard(const QString& _filePath, QString* _card, QString* _error,
              std::optional<QByteArray>* _raw = nullptr)
{
    QString error;
    *_card = readFile(_filePath, &error, _raw);
    if (error.isEmpty() && _card->trimmed().isEmpty()) {
        error = QObject::tr("%1 no está o está vacío: no se escribe nada encima.").arg(_filePath);
    }
    return error.isEmpty() || fail(_error, error);
}

/** Un nombre de archivo que cabe en el disco (255 bytes, con sitio para fecha y extensión). */
QString shortened(QString _name)
{
    while (_name.toUtf8().size() > 180) {
        _name.chop(1);
    }
    return _name.trimmed();
}

/**
 * Cambia _proyecto.md. Si no se pudo leer o vino vacío, no se escribe nada: antes se escribía una
 * ficha casi en blanco y se perdía la lista de documentos.
 */
bool updateCard(const QString& _filePath, const std::function<QString(const QString&)>& _change,
                QString* _error)
{
    // Si otro programa la cambia a la vez, se vuelve a leer y el cambio se hace sobre lo suyo.
    for (int i = 0; i < kTries; ++i) {
        QString current;
        std::optional<QByteArray> raw;
        if (!readCard(_filePath, &current, _error, &raw)) {
            return false;
        }
        const QString changed = _change(current);
        if (changed == current) {
            return true;
        }
        const auto result = SafeWrite::replace(_filePath, changed.toUtf8(), raw, _error);
        if (result != SafeWrite::Result::Changed) {
            return result == SafeWrite::Result::Written;
        }
    }
    return fail(_error, keepsChanging(_filePath));
}

QString fileSafe(QString _name)
{
    // "AMIGO #2" queda "AMIGO 2": lo que estorba en un enlace de Obsidian se quita, lo que el
    // sistema de archivos rechaza se cambia por un guion.
    _name.remove(QRegularExpression(R"([#^\[\]]+)"));
    _name.replace(QRegularExpression(R"([/\\:*?"<>|]+)"), "-");
    _name = shortened(_name.simplified());
    while (_name.startsWith('.') || _name.startsWith('_')) {
        _name.remove(0, 1);
    }
    while (_name.endsWith('.') || _name.endsWith(' ')) {
        _name.chop(1);
    }
    return _name;
}

QString yamlQuoted(QString _value)
{
    _value.replace('\\', "\\\\").replace('"', "\\\"");
    return '"' + _value + '"';
}

} // namespace

ProjectFolder::ProjectFolder(const QString& _path)
    : m_path(_path.isEmpty() ? QString() : QDir::cleanPath(_path))
{
}

ProjectFolder ProjectFolder::create(const QString& _parentDir, const QString& _title,
                                    Manuscript::Kind _kind, QString* _error)
{
    const QString title = _title.trimmed();
    if (title.isEmpty()) {
        if (_error) {
            *_error = QObject::tr("El proyecto necesita un nombre.");
        }
        return ProjectFolder();
    }

    // El nombre de la carpeta es el título sin los caracteres que el sistema de archivos rechaza.
    QString folderName = title;
    folderName.replace(QRegularExpression(R"([/\\:*?"<>|])"), "-");
    while (folderName.startsWith('.')) {
        folderName.remove(0, 1);
    }
    folderName = shortened(folderName);
    if (folderName.isEmpty()) {
        folderName = "Proyecto"; // un título de puros puntos
    }

    QDir parent(_parentDir);
    if (!parent.exists() && !QDir().mkpath(_parentDir)) {
        if (_error) {
            *_error = QObject::tr("No se pudo crear la carpeta %1.").arg(_parentDir);
        }
        return ProjectFolder();
    }

    const QString projectPath = parent.filePath(folderName);
    QDir projectDir(projectPath);
    if (projectDir.exists() && !projectDir.isEmpty()) {
        if (_error) {
            *_error = QObject::tr("Ya existe una carpeta «%1» con contenido en %2.")
                          .arg(folderName, _parentDir);
        }
        return ProjectFolder();
    }
    if (!QDir().mkpath(projectPath)) {
        if (_error) {
            *_error = QObject::tr("No se pudo crear la carpeta %1.").arg(projectPath);
        }
        return ProjectFolder();
    }

    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    const QString projectFile = QString("---\n"
                                        "titulo: %1\n"
                                        "tipo: %3\n"
                                        "creado: %2\n"
                                        "---\n")
                                    .arg(yamlQuoted(title), now, Manuscript::kindToString(_kind));

    ProjectFolder project(projectPath);
    // Todo proyecto empieza con su portada y su texto.
    const QVector<Document> documents = {
        { kTitlePageFile, Manuscript::Kind::TitlePage,
          Manuscript::kindDisplayName(Manuscript::Kind::TitlePage), {} },
        { kTextFile, _kind, Manuscript::kindDisplayName(_kind), Manuscript::kFirstVersion },
    };
    const QString titlePage = Manuscript::write(Manuscript::Kind::TitlePage,
                                                Manuscript::titlePageTemplate(title, _kind));
    if (!writeFileAtomically(project.projectFilePath(), projectFile, _error)
        || !writeFileAtomically(project.documentPath(kTitlePageFile), titlePage, _error)
        || !writeFileAtomically(project.textFilePath(), QString(), _error)
        || !project.setDocuments(documents, _error)) {
        return ProjectFolder();
    }
    return project;
}

bool ProjectFolder::isProject(const QString& _path)
{
    return !_path.isEmpty() && QFileInfo(QDir(_path).filePath(kProjectFile)).isFile();
}

bool ProjectFolder::isValid() const
{
    return isProject(m_path);
}

QString ProjectFolder::path() const
{
    return m_path;
}

QString ProjectFolder::projectFilePath() const
{
    return QDir(m_path).filePath(kProjectFile);
}

QString ProjectFolder::textFilePath() const
{
    return documentPath(mainDocument().file);
}

QString ProjectFolder::decodeText(const QByteArray& _bytes)
{
    // Un archivo hecho en otro programa puede no estar en UTF-8: leerlo como si lo estuviera
    // cambiaría sus acentos por "�" y al guardar se perderían.
    if (_bytes.startsWith("\xFF\xFE") || _bytes.startsWith("\xFE\xFF")) {
        return QStringDecoder(QStringDecoder::Utf16)(_bytes); // la marca dice el orden
    }
    if (QByteArrayView(_bytes).isValidUtf8()) {
        return QString::fromUtf8(_bytes);
    }
    // Windows-1252: Latin-1 más las comillas, la raya y los puntos suspensivos de Word.
    static constexpr char16_t kWindows[32] = {
        0x20AC, 0x81,   0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
        0x2039, 0x0152, 0x8D,   0x017D, 0x8F,   0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
        0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D,   0x017E, 0x0178,
    };
    QString text = QString::fromLatin1(_bytes);
    for (QChar& c : text) {
        if (c.unicode() >= 0x80 && c.unicode() < 0xA0) {
            c = QChar(kWindows[c.unicode() - 0x80]);
        }
    }
    return text;
}

QVector<ProjectFolder::Document> ProjectFolder::documents(QString* _error) const
{
    QString card;
    if (!readCard(projectFilePath(), &card, _error) && _error) {
        // Quien va a cambiar la lista necesita la verdadera: con una inventada la pisaría.
        return {};
    }
    QVector<Document> result;
    for (const QString& entry : frontmatterList(card, "documentos")) {
        const QStringList parts = entry.split('|');
        Document document;
        document.file = parts.value(0).trimmed();
        if (document.file.isEmpty() || document.file.contains('/')
            || document.file.contains("..")) {
            continue;
        }
        document.kind = Manuscript::kindFromString(parts.value(1));
        QStringList titleParts = parts.mid(2);
        // La versión va al final, si la hay ("texto.md | guion | Guion | V.2.0"). Puede tener
        // cualquier nombre ("CONVOCATORIA V1.0", "Primer borrador"): al escribir la lista, ni el título
        // ni la versión llevan "|".
        if (titleParts.size() > 1) {
            document.version = titleParts.takeLast().trimmed();
        }
        document.title = titleParts.join('|').trimmed();
        if (document.title.isEmpty()) {
            document.title = QFileInfo(document.file).completeBaseName();
        }
        result.append(document);
    }
    if (result.isEmpty()) {
        // Proyecto de antes de los documentos: su texto, y la portada si alguien la puso.
        if (QFileInfo::exists(documentPath(kTitlePageFile))) {
            result.append({ kTitlePageFile, Manuscript::Kind::TitlePage,
                            Manuscript::kindDisplayName(Manuscript::Kind::TitlePage), {} });
        }
        const auto kind = this->kind();
        result.append({ kTextFile, kind, Manuscript::kindDisplayName(kind), {} });
    }
    for (auto& document : result) {
        if (document.kind == Manuscript::Kind::TitlePage) {
            // "Portada" era el nombre de antes; "Página de título" es más claro.
            document.version.clear();
            if (document.title == QLatin1String("Portada")) {
                document.title = Manuscript::kindDisplayName(Manuscript::Kind::TitlePage);
            }
        } else if (document.kind == Manuscript::Kind::Pdf || isPdf(document.file)) {
            // Un PDF es un PDF aunque alguien le cambie el tipo a mano en la ficha: nunca se lee como texto.
            document.kind = Manuscript::Kind::Pdf;
            document.version.clear();
        } else if (document.version.isEmpty()) {
            document.version = Manuscript::kFirstVersion;
        }
        if (document.kind == Manuscript::Kind::Novel && document.title == QLatin1String("Novela")) {
            document.title = Manuscript::kindDisplayName(Manuscript::Kind::Novel);
        }
    }
    return result;
}

bool ProjectFolder::setDocuments(const QVector<Document>& _documents, QString* _error) const
{
    QStringList entries;
    for (const auto& document : _documents) {
        QString title = document.title;
        title.replace('\n', ' ').replace('|', '/');
        QString entry = QString("%1 | %2 | %3")
                            .arg(document.file, Manuscript::kindToString(document.kind), title);
        if (!document.version.isEmpty() && document.kind != Manuscript::Kind::TitlePage) {
            entry += " | " + document.version.simplified().replace('|', '/');
        }
        entries.append(entry);
    }
    return updateCard(projectFilePath(), [&](const QString& _card) {
        return withFrontmatterList(_card, "documentos", entries);
    }, _error);
}

ProjectFolder::Document ProjectFolder::mainDocument() const
{
    const auto documents = this->documents();
    // El primero del tipo del proyecto (el guion de un proyecto de guion, aunque la sinopsis
    // vaya antes en la lista); si no hay, el primero que no es portada.
    const auto projectKind = kind();
    for (const auto& document : documents) {
        if (document.kind == projectKind && projectKind != Manuscript::Kind::TitlePage) {
            return document;
        }
    }
    for (const auto& document : documents) {
        if (document.kind != Manuscript::Kind::TitlePage && document.kind != Manuscript::Kind::Pdf) {
            return document;
        }
    }
    return documents.isEmpty() ? Document{ kTextFile, kind(), {}, {} } : documents.first();
}

ProjectFolder::Document ProjectFolder::addDocument(Manuscript::Kind _kind, const QString& _title,
                                                   const QString& _text, QString* _error) const
{
    QString title = _title.trimmed();
    if (title.isEmpty()) {
        title = Manuscript::kindDisplayName(_kind);
    }
    // Nombre de archivo: el título en minúsculas, sin lo que el sistema de archivos rechaza.
    QString base = title.toLower();
    base.replace(QRegularExpression(R"([/\\:*?"<>|#^\[\]]+)"), "-");
    base = shortened(base.simplified());
    while (base.startsWith('.') || base.startsWith('_')) {
        base.remove(0, 1);
    }
    // "PROPUESTA DE DIRECCIÓN." no puede dar "propuesta de dirección..md".
    while (base.endsWith('.') || base.endsWith(' ')) {
        base.chop(1);
    }
    if (base.isEmpty()) {
        base = "documento";
    }
    QString file = base + ".md";
    for (int i = 2; QFileInfo::exists(documentPath(file)) || file == kProjectFile; ++i) {
        file = QString("%1 %2.md").arg(base).arg(i);
    }

    Document document{ file, _kind, title,
                       _kind == Manuscript::Kind::TitlePage ? QString()
                                                            : QString(Manuscript::kFirstVersion) };
    QString readError;
    auto documents = this->documents(&readError);
    if (!readError.isEmpty()) {
        fail(_error, readError);
        return {};
    }
    documents.append(document);
    if (!writeFileAtomically(documentPath(file), _text, _error)
        || !setDocuments(documents, _error)) {
        return {};
    }
    return document;
}

bool ProjectFolder::isPdf(const QString& _file)
{
    return _file.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive);
}

ProjectFolder::Document ProjectFolder::addPdf(const QString& _sourcePath, QString* _error) const
{
    QFile source(_sourcePath);
    if (!source.open(QIODevice::ReadOnly)) {
        fail(_error, QObject::tr("No se pudo leer %1: %2").arg(_sourcePath, source.errorString()));
        return {};
    }
    // Algunos PDF traen basura antes de la cabecera: se busca en el primer kilobyte, como los demás lectores.
    if (!source.peek(1024).contains("%PDF-")) {
        fail(_error, QObject::tr("%1 no es un PDF.").arg(QFileInfo(_sourcePath).fileName()));
        return {};
    }
    QString readError;
    auto documents = this->documents(&readError);
    if (!readError.isEmpty()) {
        fail(_error, readError);
        return {};
    }
    const QString title = QFileInfo(_sourcePath).completeBaseName().simplified().replace('|', '/');
    QString base = fileSafe(title);
    if (base.isEmpty()) {
        base = "documento";
    }
    // Ni el nombre de otro archivo ni el de uno que se quitó: sus marcas lo esperan por si regresa (⌘Z).
    const QString marks = readFile(QDir(m_path).filePath(".aula/marcas.json"), nullptr);
    QString file = base + ".pdf";
    for (int i = 2; QFileInfo::exists(documentPath(file)) || marks.contains('"' + file + '"'); ++i) {
        file = QString("%1 %2.pdf").arg(base).arg(i);
    }
    QSaveFile copy(documentPath(file));
    bool good = copy.open(QIODevice::WriteOnly);
    while (good && !source.atEnd()) {
        const QByteArray piece = source.read(1 << 20);
        good = !piece.isEmpty() && copy.write(piece) == piece.size();
    }
    if (!good || source.error() != QFileDevice::NoError || !copy.commit()) {
        fail(_error, QObject::tr("No se pudo copiar %1 al proyecto: %2")
                         .arg(QFileInfo(_sourcePath).fileName(),
                              source.error() != QFileDevice::NoError ? source.errorString() : copy.errorString()));
        return {};
    }
    const Document document{ file, Manuscript::Kind::Pdf, title, {} };
    documents.append(document);
    if (!setDocuments(documents, _error)) {
        QFile::remove(documentPath(file)); // la copia recién hecha; el original sigue en su lugar
        return {};
    }
    return document;
}

bool ProjectFolder::renameDocument(const QString& _file, const QString& _title,
                                   QString* _error) const
{
    const QString title = _title.simplified();
    if (title.isEmpty()) {
        return true;
    }
    if (isMemoryFile(_file)) {
        // Una ficha de la memoria se llama como su archivo.
        QString name = title;
        name.replace(QRegularExpression(R"([/\\:*?"<>|#^\[\]]+)"), "-");
        const QString target = QFileInfo(_file).path() + '/' + name + ".md";
        if (target == _file) {
            return true;
        }
        // El disco no distingue mayúsculas: «Rolán» a «ROLÁN» es la misma ficha, no otra.
        if (QFileInfo::exists(documentPath(target))
            && target.compare(_file, Qt::CaseInsensitive) != 0) {
            if (_error) {
                *_error = QObject::tr("Ya hay una ficha llamada «%1».").arg(name);
            }
            return false;
        }
        const QString photo = memoryPhotoPath(_file);
        if (!QFile::rename(documentPath(_file), documentPath(target))) {
            if (_error) {
                *_error = QObject::tr("No se pudo cambiar el nombre de %1.").arg(_file);
            }
            return false;
        }
        // La foto sigue a su ficha.
        if (!photo.isEmpty()) {
            const QFileInfo moved(documentPath(target));
            QFile::rename(photo, moved.dir().filePath(moved.completeBaseName() + '.'
                                                      + QFileInfo(photo).suffix()));
        }
        return true;
    }
    // El nombre es de todo el documento: lo cambian todas sus versiones, y si estaba oculto
    // en el panel, sigue oculto con el nombre nuevo.
    QString readError;
    auto documents = this->documents(&readError);
    if (!readError.isEmpty()) {
        return fail(_error, readError);
    }
    const auto group = groupOf(_file);
    for (auto& document : documents) {
        if (document.kind == Manuscript::Kind::Pdf ? document.file == _file
                                                   : document.kind == group.kind && document.title == group.title) {
            document.title = title;
        }
    }
    if (hiddenItems().contains(group.title)) {
        setHidden(group.title, false, nullptr);
        setHidden(title, true, nullptr);
    }
    return setDocuments(documents, _error);
}

bool ProjectFolder::removeDocument(const QString& _file, QString* _error) const
{
    QString readError;
    const auto documents = this->documents(&readError);
    if (!readError.isEmpty() && !isMemoryFile(_file)) {
        return fail(_error, readError);
    }
    QVector<Document> kept;
    for (const auto& document : documents) {
        if (document.file != _file) {
            kept.append(document);
        }
    }
    if (kept.size() == documents.size() && !isMemoryFile(_file)) {
        return true;
    }
    // Un PDF no cuenta: hace falta algo donde escribir.
    const bool writable = std::any_of(kept.cbegin(), kept.cend(),
                                      [](const Document& _one) { return _one.kind != Manuscript::Kind::Pdf; });
    if (!writable && !isMemoryFile(_file)) {
        if (_error) {
            *_error = QObject::tr("Un proyecto necesita al menos un documento.");
        }
        return false;
    }
    const QString source = documentPath(_file);
    // La foto de una ficha también va a la papelera.
    if (isMemoryFile(_file) && !memoryPhotoPath(_file).isEmpty()
        && !setMemoryPhoto(_file, QString(), _error)) {
        return false;
    }
    if (QFileInfo::exists(source)) {
        QDir dir(m_path);
        dir.mkpath(kTrashFolder);
        const QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd HHmmss");
        // Dos con el mismo nombre en el mismo segundo ("-" de personajes y de locaciones) no
        // se pisan.
        const QString suffix = QFileInfo(_file).suffix();
        QString target = dir.filePath(QString("%1/%2 (%3).%4")
                                          .arg(kTrashFolder, QFileInfo(_file).completeBaseName(),
                                               stamp, suffix));
        for (int n = 2; QFileInfo::exists(target); ++n) {
            target = dir.filePath(QString("%1/%2 (%3 %4).%5")
                                      .arg(kTrashFolder, QFileInfo(_file).completeBaseName(), stamp,
                                           QString::number(n), suffix));
        }
        if (!QFile::rename(source, target)) {
            if (_error) {
                *_error = QObject::tr("No se pudo mover %1 a la papelera del proyecto.").arg(_file);
            }
            return false;
        }
    }
    if (isMemoryFile(_file)) {
        return true;
    }
    return setDocuments(kept, _error);
}

QString ProjectFolder::documentPath(const QString& _file) const
{
    return QDir(m_path).filePath(_file);
}

QString ProjectFolder::readDocument(const QString& _file, QString* _error,
                                    std::optional<QByteArray>* _raw) const
{
    if (_raw) {
        _raw->reset();
    }
    if (isPdf(_file)) {
        return {}; // no tiene texto que editar (y sus bytes no son texto)
    }
    return readFile(documentPath(_file), _error, _raw);
}

SafeWrite::Result ProjectFolder::replaceDocument(const QString& _file, const QString& _text,
                                                 const std::optional<QByteArray>& _seen,
                                                 QString* _error) const
{
    if (isPdf(_file)) {
        fail(_error, QObject::tr("Un PDF no se edita."));
        return SafeWrite::Result::Failed;
    }
    return SafeWrite::replace(documentPath(_file), _text.toUtf8(), _seen, _error);
}

bool ProjectFolder::writeDocument(const QString& _file, const QString& _text,
                                  QString* _error) const
{
    if (isPdf(_file)) {
        return fail(_error, QObject::tr("Un PDF no se edita.")); // pase lo que pase, nunca se escribe encima
    }
    return writeFileAtomically(documentPath(_file), _text, _error);
}

QString ProjectFolder::writeDocumentConflictCopy(const QString& _file, const QString& _text,
                                                 QString* _error) const
{
    const QString base = QFileInfo(_file).completeBaseName();
    const QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd HHmmss");
    QString filePath = QDir(m_path).filePath(QString("%1 (conflicto %2).md").arg(base, stamp));
    // Dos en el mismo segundo no se pisan.
    for (int n = 2; QFileInfo::exists(filePath); ++n) {
        filePath = QDir(m_path).filePath(QString("%1 (conflicto %2 %3).md").arg(base, stamp).arg(n));
    }
    return writeFileAtomically(filePath, _text, _error) ? filePath : QString();
}

namespace {
constexpr auto kCoverBaseName = "cubierta";
const QStringList kCoverSuffixes = { "jpg", "jpeg", "png", "webp", "heic", "tif", "tiff", "gif" };

/**
 * Pone _source como _base.<ext>. La imagen que había no se borra: va a _papelera. Primero se
 * copia la nueva y luego se quita la anterior, así un disco lleno no deja al proyecto sin
 * ninguna (y se puede elegir la misma que ya está puesta). Con _source vacío solo quita.
 */
bool replaceImage(const QDir& _project, const QString& _base, const QString& _source,
                  QString* _error)
{
    const QString target = _base + '.' + QFileInfo(_source).suffix().toLower();
    const QString arriving = _base + ".llegando";
    if (!_source.isEmpty()) {
        QFile::remove(arriving);
        if (!QFile::copy(_source, arriving)) {
            QFile::remove(arriving);
            return fail(_error, QObject::tr("No se pudo copiar la imagen al proyecto."));
        }
    }
    const QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd HHmmss");
    for (const auto& suffix : kCoverSuffixes) {
        const QString previous = _base + '.' + suffix;
        if (!QFileInfo::exists(previous)) {
            continue;
        }
        _project.mkpath(ProjectFolder::kTrashFolder);
        const QString name = QFileInfo(_base).fileName();
        QString trashed = _project.filePath(
            QString("%1/%2 (%3).%4").arg(ProjectFolder::kTrashFolder, name, stamp, suffix));
        for (int n = 2; QFileInfo::exists(trashed); ++n) {
            trashed = _project.filePath(QString("%1/%2 (%3 %4).%5")
                                            .arg(ProjectFolder::kTrashFolder, name, stamp)
                                            .arg(n)
                                            .arg(suffix));
        }
        if (!QFile::rename(previous, trashed)) {
            QFile::remove(arriving);
            return fail(_error,
                        QObject::tr("No se pudo mover la imagen anterior a la papelera."));
        }
    }
    return _source.isEmpty() || QFile::rename(arriving, target)
        || fail(_error, QObject::tr("No se pudo copiar la imagen al proyecto."));
}

/** Dónde termina el frontmatter (índice del renglón "---" de cierre), o -1. */
int frontmatterEnd(const QStringList& _lines)
{
    if (_lines.isEmpty() || _lines.first().trimmed() != "---") {
        return -1;
    }
    for (int i = 1; i < _lines.size(); ++i) {
        if (_lines.at(i).trimmed() == "---") {
            return i;
        }
    }
    return -1;
}
} // namespace

bool ProjectFolder::setTitle(const QString& _title, QString* _error) const
{
    const QString title = _title.simplified();
    if (title.isEmpty()) {
        if (_error) {
            *_error = QObject::tr("El título no puede quedar vacío.");
        }
        return false;
    }
    return updateCard(projectFilePath(), [&](const QString& _card) {
        return withFrontmatterValue(_card, "titulo", yamlQuoted(title));
    }, _error);
}

QString ProjectFolder::synopsis() const
{
    const QStringList lines = readFile(projectFilePath(), nullptr).split('\n');
    const int end = frontmatterEnd(lines);
    return lines.mid(end + 1).join('\n').trimmed();
}

bool ProjectFolder::setSynopsis(const QString& _synopsis, QString* _error) const
{
    return updateCard(projectFilePath(), [&](const QString& _card) {
        const QStringList lines = _card.split('\n');
        const int end = frontmatterEnd(lines);
        QString text = lines.mid(0, end + 1).join('\n') + '\n';
        const QString synopsis = _synopsis.trimmed();
        if (!synopsis.isEmpty()) {
            text += '\n' + synopsis + '\n';
        }
        return text;
    }, _error);
}

QString ProjectFolder::coverImagePath() const
{
    for (const auto& suffix : kCoverSuffixes) {
        const QString path = QDir(m_path).filePath(QString("%1.%2").arg(kCoverBaseName, suffix));
        if (QFileInfo::exists(path)) {
            return path;
        }
    }
    return {};
}

bool ProjectFolder::setCoverImage(const QString& _sourcePath, QString* _error) const
{
    QDir dir(m_path);
    const QString suffix = QFileInfo(_sourcePath).suffix().toLower();
    if (!_sourcePath.isEmpty() && !kCoverSuffixes.contains(suffix)) {
        if (_error) {
            *_error = QObject::tr("No es una imagen que se pueda usar de póster.");
        }
        return false;
    }
    return replaceImage(dir, dir.filePath(kCoverBaseName), _sourcePath, _error);
}

QString ProjectFolder::memoryPhotoPath(const QString& _file) const
{
    if (!isMemoryFile(_file)) {
        return {};
    }
    const QFileInfo info(documentPath(_file));
    for (const auto& suffix : kCoverSuffixes) {
        const QString path = info.dir().filePath(info.completeBaseName() + '.' + suffix);
        if (QFileInfo::exists(path)) {
            return path;
        }
    }
    return {};
}

bool ProjectFolder::setMemoryPhoto(const QString& _file, const QString& _sourcePath,
                                   QString* _error) const
{
    const QString suffix = QFileInfo(_sourcePath).suffix().toLower();
    if (!_sourcePath.isEmpty() && !kCoverSuffixes.contains(suffix)) {
        if (_error) {
            *_error = QObject::tr("No es una imagen que se pueda usar de foto.");
        }
        return false;
    }
    const QFileInfo info(documentPath(_file));
    return replaceImage(QDir(m_path), info.dir().filePath(info.completeBaseName()), _sourcePath,
                        _error);
}

QString ProjectFolder::title() const
{
    const QString value = frontmatterValue(readFile(projectFilePath(), nullptr), "titulo");
    return value.isEmpty() ? QFileInfo(m_path).fileName() : value;
}

Manuscript::Kind ProjectFolder::kind() const
{
    return Manuscript::kindFromString(
        frontmatterValue(readFile(projectFilePath(), nullptr), "tipo"));
}

ProjectFolder::Typography ProjectFolder::documentTypography(const QString& _file) const
{
    const QString text = readFile(QDir(m_path).filePath(".aula/letra.json"), nullptr);
    const auto entry = QJsonDocument::fromJson(text.toUtf8()).object().value(_file).toObject();
    return { entry.value("letra").toString(), entry.value("tamano").toDouble() };
}

bool ProjectFolder::setDocumentTypography(const QString& _file, const Typography& _typography,
                                          QString* _error) const
{
    const QString path = QDir(m_path).filePath(".aula/letra.json");
    QString readError;
    const QString text = readFile(path, &readError);
    if (!readError.isEmpty() && QFile::exists(path)) {
        if (_error) {
            *_error = readError;
        }
        return false; // no se pisa lo que no se pudo leer
    }
    QJsonParseError parse;
    QJsonObject all = text.trimmed().isEmpty() ? QJsonObject()
                                               : QJsonDocument::fromJson(text.toUtf8(), &parse).object();
    if (!text.trimmed().isEmpty() && parse.error != QJsonParseError::NoError) {
        if (_error) {
            *_error = QObject::tr("%1 no se pudo leer: no se cambia.").arg(path);
        }
        return false;
    }
    if (_typography.family.isEmpty() && _typography.size <= 0) {
        all.remove(_file);
    } else {
        QJsonObject entry;
        if (!_typography.family.isEmpty()) {
            entry.insert("letra", _typography.family);
        }
        if (_typography.size > 0) {
            entry.insert("tamano", _typography.size);
        }
        all.insert(_file, entry);
    }
    if (!QDir(m_path).mkpath(".aula")) {
        if (_error) {
            *_error = QObject::tr("No se pudo crear la carpeta .aula.");
        }
        return false;
    }
    return writeFileAtomically(path, QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Indented)), _error);
}

QString ProjectFolder::fontFamily() const
{
    return frontmatterValue(readFile(projectFilePath(), nullptr), "fuente");
}

bool ProjectFolder::setFontFamily(const QString& _family, QString* _error) const
{
    const QString value = _family.trimmed().isEmpty() ? QString() : yamlQuoted(_family.trimmed());
    return updateCard(projectFilePath(), [&](const QString& _card) {
        return withFrontmatterValue(_card, "fuente", value);
    }, _error);
}

QDateTime ProjectFolder::lastModified() const
{
    // La última vez que se guardó algo del proyecto: cualquier documento (no solo texto.md: las
    // otras versiones, la sinopsis), la ficha del proyecto, la memoria y el corcho. Antes solo
    // contaba texto.md y la tarjeta no cambiaba al trabajar en otra versión o en el corcho.
    QDateTime latest = QFileInfo(projectFilePath()).lastModified();
    const auto consider = [&latest](const QString& _path) {
        const QFileInfo info(_path);
        if (info.exists() && info.lastModified() > latest) {
            latest = info.lastModified();
        }
    };
    consider(textFilePath());
    for (const auto& document : documents()) {
        consider(documentPath(document.file));
    }
    const QDir dir(m_path);
    consider(dir.filePath(".aula/corcho.json"));
    consider(dir.filePath(".aula/marcas.json"));
    for (const char* folder : { kCharactersFolder, kLocationsFolder }) {
        const QDir memory(dir.filePath(folder));
        for (const QFileInfo& info : memory.entryInfoList({ "*.md" }, QDir::Files)) {
            if (info.lastModified() > latest) {
                latest = info.lastModified();
            }
        }
    }
    return latest;
}

QString ProjectFolder::firstLine(int _maxLength) const
{
    QFile file(textFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    // Basta con el principio del archivo: no hace falta leer una novela entera para una tarjeta.
    const QString head = QString::fromUtf8(file.read(16 * 1024));
    const auto lines = head.split('\n');
    for (const auto& line : lines) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty()) {
            return trimmed.left(_maxLength);
        }
    }
    return {};
}

QString ProjectFolder::readText(QString* _error) const
{
    return readFile(textFilePath(), _error);
}

bool ProjectFolder::writeText(const QString& _text, QString* _error) const
{
    return writeFileAtomically(textFilePath(), _text, _error);
}

QString ProjectFolder::writeConflictCopy(const QString& _text, QString* _error) const
{
    return writeDocumentConflictCopy(mainDocument().file, _text, _error);
}

QString ProjectFolder::frontmatterValue(const QString& _markdown, const QString& _key)
{
    if (!_markdown.startsWith("---")) {
        return {};
    }
    const auto lines = _markdown.split('\n');
    for (int i = 1; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (line == "---") {
            break;
        }
        const int colon = line.indexOf(':');
        if (colon <= 0 || line.left(colon).trimmed() != _key) {
            continue;
        }
        QString value = line.mid(colon + 1).trimmed();
        if (value.size() >= 2 && value.startsWith('"') && value.endsWith('"')) {
            value = value.mid(1, value.size() - 2);
            value.replace("\\\"", "\"").replace("\\\\", "\\");
        } else if (value.size() >= 2 && value.startsWith('\'') && value.endsWith('\'')) {
            value = value.mid(1, value.size() - 2).replace("''", "'");
        }
        return value;
    }
    return {};
}

QString ProjectFolder::withFrontmatterValue(const QString& _markdown, const QString& _key,
                                            const QString& _value)
{
    QStringList lines = _markdown.split('\n');
    int end = -1;
    if (!lines.isEmpty() && lines.first().trimmed() == "---") {
        for (int i = 1; i < lines.size(); ++i) {
            if (lines.at(i).trimmed() == "---") {
                end = i;
                break;
            }
        }
    }
    if (end < 0) {
        // Sin frontmatter: se crea uno arriba.
        if (_value.isEmpty()) {
            return _markdown;
        }
        return QString("---\n%1: %2\n---\n").arg(_key, _value) + _markdown;
    }
    for (int i = 1; i < end; ++i) {
        const QString line = lines.at(i).trimmed();
        const int colon = line.indexOf(':');
        if (colon > 0 && line.left(colon).trimmed() == _key) {
            if (_value.isEmpty()) {
                lines.removeAt(i);
            } else {
                lines[i] = QString("%1: %2").arg(_key, _value);
            }
            return lines.join('\n');
        }
    }
    if (!_value.isEmpty()) {
        lines.insert(end, QString("%1: %2").arg(_key, _value));
    }
    return lines.join('\n');
}

QStringList ProjectFolder::frontmatterList(const QString& _markdown, const QString& _key)
{
    QStringList result;
    if (!_markdown.startsWith("---")) {
        return result;
    }
    const auto lines = _markdown.split('\n');
    bool inList = false;
    for (int i = 1; i < lines.size(); ++i) {
        const QString raw = lines.at(i);
        const QString line = raw.trimmed();
        if (line == "---") {
            break;
        }
        if (inList) {
            if (line.startsWith("- ") || line == "-") {
                result.append(line.mid(1).trimmed());
                continue;
            }
            if (raw.startsWith(' ') || raw.startsWith('\t') || line.isEmpty()) {
                continue;
            }
            break;
        }
        const int colon = line.indexOf(':');
        if (colon > 0 && line.left(colon).trimmed() == _key && line.mid(colon + 1).trimmed().isEmpty()) {
            inList = true;
        }
    }
    return result;
}

QString ProjectFolder::withFrontmatterList(const QString& _markdown, const QString& _key,
                                           const QStringList& _values)
{
    QStringList block;
    if (!_values.isEmpty()) {
        block.append(_key + ":");
        for (const auto& value : _values) {
            block.append("  - " + value);
        }
    }

    QStringList lines = _markdown.split('\n');
    int end = -1;
    if (!lines.isEmpty() && lines.first().trimmed() == "---") {
        for (int i = 1; i < lines.size(); ++i) {
            if (lines.at(i).trimmed() == "---") {
                end = i;
                break;
            }
        }
    }
    if (end < 0) {
        if (block.isEmpty()) {
            return _markdown;
        }
        return "---\n" + block.join('\n') + "\n---\n" + _markdown;
    }
    // Quitar la lista anterior, si la hay.
    for (int i = 1; i < end; ++i) {
        const QString line = lines.at(i).trimmed();
        const int colon = line.indexOf(':');
        if (colon > 0 && line.left(colon).trimmed() == _key) {
            int last = i;
            while (last + 1 < end
                   && (lines.at(last + 1).startsWith(' ') || lines.at(last + 1).startsWith('\t')
                       || lines.at(last + 1).trimmed().startsWith("- "))) {
                ++last;
            }
            for (int k = last; k >= i; --k) {
                lines.removeAt(k);
            }
            end -= last - i + 1;
            break;
        }
    }
    for (int k = 0; k < block.size(); ++k) {
        lines.insert(end + k, block.at(k));
    }
    return lines.join('\n');
}

// --- Ficha: frase gancho, logline y lo que se despliega -----------------------------------------

namespace {
bool setCardValue(const ProjectFolder& _project, const QString& _key, const QString& _value,
                  QString* _error)
{
    const QString value = _value.simplified();
    return updateCard(_project.projectFilePath(), [&](const QString& _card) {
        return ProjectFolder::withFrontmatterValue(_card, _key,
                                                   value.isEmpty() ? QString() : yamlQuoted(value));
    }, _error);
}

} // namespace

QString ProjectFolder::tagline() const
{
    return frontmatterValue(readFile(projectFilePath(), nullptr), "tagline");
}

bool ProjectFolder::setTagline(const QString& _tagline, QString* _error) const
{
    return setCardValue(*this, "tagline", _tagline, _error);
}

QString ProjectFolder::author() const
{
    return frontmatterValue(readFile(projectFilePath(), nullptr), "autor");
}

bool ProjectFolder::setAuthor(const QString& _author, QString* _error) const
{
    return setCardValue(*this, "autor", _author, _error);
}

bool ProjectFolder::setTitlePageAuthor(const QString& _author, const QString& _previous,
                                       QString* _error, bool _replace) const
{
    if (_author.simplified().isEmpty()) {
        return true;
    }
    for (const auto& document : documents()) {
        if (document.kind != Manuscript::Kind::TitlePage) {
            continue;
        }
        for (int i = 0; i < kTries; ++i) {
            QString readError;
            std::optional<QByteArray> raw;
            const QString text = readDocument(document.file, &readError, &raw);
            if (!readError.isEmpty()) {
                if (_error) {
                    *_error = readError;
                }
                return false;
            }
            const auto page = Manuscript::parse(Manuscript::Kind::TitlePage, text);
            if (page.isEmpty()) {
                return true; // vacía: se llena con la plantilla (y el autor) al abrirla
            }
            const auto changed = Manuscript::withAuthor(
                page, _author, _replace ? Manuscript::authorOf(page) : _previous);
            if (changed == page) {
                return true;
            }
            const auto result = replaceDocument(document.file, Manuscript::write(Manuscript::Kind::TitlePage, changed),
                                                raw, _error);
            if (result != SafeWrite::Result::Changed) {
                return result == SafeWrite::Result::Written;
            }
        }
        return fail(_error, keepsChanging(document.file));
    }
    return true;
}

QString ProjectFolder::logline() const
{
    return frontmatterValue(readFile(projectFilePath(), nullptr), "logline");
}

bool ProjectFolder::setLogline(const QString& _logline, QString* _error) const
{
    return setCardValue(*this, "logline", _logline, _error);
}

QStringList ProjectFolder::hiddenItems() const
{
    return frontmatterList(readFile(projectFilePath(), nullptr), "ocultos");
}

bool ProjectFolder::setHidden(const QString& _item, bool _hidden, QString* _error) const
{
    QString card;
    if (!readCard(projectFilePath(), &card, _error)) {
        return false;
    }
    QStringList hidden = frontmatterList(card, "ocultos");
    if (hidden.contains(_item) == _hidden) {
        return true;
    }
    if (_hidden) {
        hidden.append(_item);
    } else {
        hidden.removeAll(_item);
    }
    return updateCard(projectFilePath(), [&](const QString& _card) {
        return withFrontmatterList(_card, "ocultos", hidden);
    }, _error);
}

QString ProjectFolder::memoryKey(const QString& _folder)
{
    return QString("memoria/") + _folder;
}

// --- Versiones -----------------------------------------------------------------------------------

QVector<ProjectFolder::DocumentGroup> ProjectFolder::documentGroups() const
{
    QVector<DocumentGroup> groups;
    for (const auto& document : documents()) {
        bool placed = false;
        if (document.kind != Manuscript::Kind::TitlePage && document.kind != Manuscript::Kind::Pdf) {
            for (auto& group : groups) {
                if (group.kind == document.kind && group.title == document.title) {
                    group.versions.append(document);
                    placed = true;
                    break;
                }
            }
        }
        if (!placed) {
            groups.append({ document.title, document.kind, { document } });
        }
    }
    return groups;
}

ProjectFolder::DocumentGroup ProjectFolder::groupOf(const QString& _file) const
{
    for (const auto& group : documentGroups()) {
        for (const auto& version : group.versions) {
            if (version.file == _file) {
                return group;
            }
        }
    }
    return {};
}

QString ProjectFolder::nextVersion(const QString& _file) const
{
    static const QRegularExpression number(R"(\d+)");
    int major = 0;
    for (const auto& version : groupOf(_file).versions) {
        const auto match = number.match(version.version);
        if (match.hasMatch()) {
            major = std::max(major, match.captured().toInt());
        }
    }
    return QString("V.%1.0").arg(major + 1);
}

QHash<QString, QString> ProjectFolder::documentColors() const
{
    QHash<QString, QString> colors;
    for (const QString& entry : frontmatterList(readFile(projectFilePath(), nullptr), "colores")) {
        const QString file = entry.section('|', 0, 0).trimmed();
        const QString color = entry.section('|', 1, 1).trimmed();
        if (!file.isEmpty() && !color.isEmpty()) {
            colors.insert(file, color);
        }
    }
    return colors;
}

QString ProjectFolder::documentColor(const QString& _file) const
{
    return documentColors().value(_file);
}

bool ProjectFolder::setDocumentColor(const QString& _file, const QString& _color,
                                     QString* _error) const
{
    QString readError;
    const auto documents = this->documents(&readError);
    if (!readError.isEmpty()) {
        return fail(_error, readError);
    }
    auto colors = documentColors();
    if (_color.trimmed().isEmpty()) {
        colors.remove(_file);
    } else {
        colors.insert(_file, _color.trimmed());
    }
    QStringList entries;
    for (const auto& document : documents) {
        if (colors.contains(document.file)) {
            entries.append(document.file + " | " + colors.value(document.file));
        }
    }
    return updateCard(projectFilePath(), [&](const QString& _card) {
        return withFrontmatterList(_card, "colores", entries);
    }, _error);
}

ProjectFolder::Document ProjectFolder::addVersion(const QString& _file, const QString& _version,
                                                  QString* _error, bool _copyText) const
{
    const auto group = groupOf(_file);
    const QString version = _version.simplified();
    if (group.versions.isEmpty() || group.kind == Manuscript::Kind::TitlePage
        || group.kind == Manuscript::Kind::Pdf) {
        if (_error) {
            *_error = QObject::tr("Ese documento no admite versiones.");
        }
        return {};
    }
    if (version.isEmpty()) {
        if (_error) {
            *_error = QObject::tr("La versión necesita un nombre.");
        }
        return {};
    }
    QString readError;
    const QString text = _copyText ? readDocument(_file, &readError) : QString();
    if (!readError.isEmpty()) {
        if (_error) {
            *_error = readError;
        }
        return {};
    }
    const QString base = QFileInfo(group.versions.first().file).completeBaseName() + ' '
        + fileSafe(version);
    QString file = base + ".md";
    for (int i = 2; QFileInfo::exists(documentPath(file)); ++i) {
        file = QString("%1 %2.md").arg(base).arg(i);
    }

    Document created{ file, group.kind, group.title, version };
    auto documents = this->documents(&readError);
    if (!readError.isEmpty()) {
        fail(_error, readError);
        return {};
    }
    int at = documents.size();
    for (int i = 0; i < documents.size(); ++i) {
        if (documents.at(i).kind == group.kind && documents.at(i).title == group.title) {
            at = i + 1;
        }
    }
    documents.insert(at, created);
    if (!writeFileAtomically(documentPath(file), text, _error)
        || !setDocuments(documents, _error)) {
        return {};
    }
    if (const auto typography = documentTypography(_file); !(typography == Typography{})) {
        setDocumentTypography(created.file, typography); // la versión nueva se ve igual que su origen
    }
    return created;
}

bool ProjectFolder::setVersion(const QString& _file, const QString& _version,
                               QString* _error) const
{
    const QString version = _version.simplified();
    if (version.isEmpty()) {
        return true;
    }
    QString readError;
    auto documents = this->documents(&readError);
    if (!readError.isEmpty()) {
        return fail(_error, readError);
    }
    for (auto& document : documents) {
        if (document.file == _file && document.kind != Manuscript::Kind::TitlePage
            && document.kind != Manuscript::Kind::Pdf) {
            document.version = version;
        }
    }
    return setDocuments(documents, _error);
}

bool ProjectFolder::setTitlePageVersion(const QString& _version, QString* _error) const
{
    if (_version.isEmpty()) {
        return true;
    }
    for (const auto& document : documents()) {
        if (document.kind != Manuscript::Kind::TitlePage) {
            continue;
        }
        for (int i = 0; i < kTries; ++i) {
            QString readError;
            std::optional<QByteArray> raw;
            const QString text = readDocument(document.file, &readError, &raw);
            if (!readError.isEmpty()) {
                if (_error) {
                    *_error = readError;
                }
                return false;
            }
            const auto page = Manuscript::parse(Manuscript::Kind::TitlePage, text);
            if (page.isEmpty() || Manuscript::versionIn(page) == _version) {
                return true; // vacía: se llena con la plantilla (y su versión) al abrirla
            }
            const auto changed = Manuscript::withVersion(page, _version);
            const auto result = replaceDocument(document.file, Manuscript::write(Manuscript::Kind::TitlePage, changed),
                                                raw, _error);
            if (result != SafeWrite::Result::Changed) {
                return result == SafeWrite::Result::Written;
            }
        }
        return fail(_error, keepsChanging(document.file));
    }
    return true;
}

void ProjectFolder::adoptTitlePageVersion() const
{
    const QString main = mainDocument().file;
    for (const QString& entry : frontmatterList(readFile(projectFilePath(), nullptr), "documentos")) {
        const QStringList parts = entry.split('|');
        if (parts.value(0).trimmed() == main) {
            if (parts.size() > 3 && Manuscript::isVersionLine(parts.last())) {
                return; // ya tiene versión propia
            }
            break;
        }
    }
    if (groupOf(main).versions.size() != 1) {
        return;
    }
    for (const auto& document : documents()) {
        if (document.kind == Manuscript::Kind::TitlePage) {
            const QString written = Manuscript::versionIn(
                Manuscript::parse(Manuscript::Kind::TitlePage, readDocument(document.file)));
            if (!written.isEmpty()) {
                setVersion(main, written);
            }
            return;
        }
    }
}

// --- Memoria -------------------------------------------------------------------------------------

bool ProjectFolder::isMemoryFile(const QString& _file)
{
    const QString folder = _file.section('/', 0, 0);
    return (folder == kCharactersFolder || folder == kLocationsFolder) && _file.count('/') == 1
        && !_file.contains("..") && _file.endsWith(".md");
}

QVector<ProjectFolder::Document> ProjectFolder::memoryEntries(const QString& _folder) const
{
    QVector<Document> entries;
    const QDir dir(QDir(m_path).filePath(_folder));
    for (const auto& info : dir.entryInfoList({ "*.md" }, QDir::Files)) {
        entries.append({ _folder + '/' + info.fileName(), Manuscript::Kind::Novel,
                         info.completeBaseName(), {} });
    }
    std::sort(entries.begin(), entries.end(), [](const Document& _a, const Document& _b) {
        return QString::localeAwareCompare(_a.title, _b.title) < 0;
    });
    return entries;
}

ProjectFolder::Document ProjectFolder::addMemoryEntry(const QString& _folder,
                                                      const QString& _name,
                                                      QString* _error) const
{
    const QString name = fileSafe(_name);
    if (name.isEmpty()) {
        if (_error) {
            *_error = QObject::tr("La ficha necesita un nombre.");
        }
        return {};
    }
    const QString file = _folder + '/' + name + ".md";
    if (QFileInfo::exists(documentPath(file))) {
        if (_error) {
            *_error = QObject::tr("Ya hay una ficha llamada «%1».").arg(name);
        }
        return {};
    }
    QDir(m_path).mkpath(_folder);
    if (!writeFileAtomically(documentPath(file), QString("# %1\n").arg(_name.simplified()),
                             _error)) {
        return {};
    }
    return { file, Manuscript::Kind::Novel, name, {} };
}

QString ProjectFolder::characterName(const QString& _cue)
{
    static const QRegularExpression parenthetical(R"(\([^)]*\))");
    static const QRegularExpression continued(R"(\b(CONT['’]?D|CONT\.|CONTINÚA|CONTINUA)\b)",
                                              QRegularExpression::CaseInsensitiveOption);
    QString name = _cue;
    name.remove(parenthetical).remove(continued);
    name = name.simplified();
    while (name.endsWith('.') || name.endsWith(',') || name.endsWith('-') || name.endsWith(':')) {
        name.chop(1);
        name = name.trimmed();
    }
    return name.toUpper();
}

QString ProjectFolder::locationName(const QString& _heading)
{
    static const QRegularExpression placePrefix(
        R"(^\s*(INT\.?\s*/\s*EXT\.?|EXT\.?\s*/\s*INT\.?|I\s*/\s*E\.?|INT\.|EXT\.|INT\b|EXT\b)\s*)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression dashes(R"(\s[-–—]\s)");
    QString name = _heading;
    name.remove(placePrefix);
    // "CASA DE ROLÁN - NOCHE": la locación es lo de antes del último guion.
    const int dash = name.lastIndexOf(dashes);
    if (dash > 0) {
        name = name.left(dash);
    }
    name = name.simplified();
    while (name.endsWith('.') || name.endsWith(',') || name.endsWith('-')) {
        name.chop(1);
        name = name.trimmed();
    }
    return name.toUpper();
}

QString ProjectFolder::withoutAccents(const QString& _text)
{
    if (std::all_of(_text.cbegin(), _text.cend(), [](QChar _c) { return _c.unicode() < 0x80; })) {
        return _text;
    }
    QString result;
    const QString decomposed = _text.normalized(QString::NormalizationForm_D);
    result.reserve(decomposed.size());
    for (const QChar c : decomposed) {
        if (c.category() != QChar::Mark_NonSpacing) {
            result.append(c);
        }
    }
    return result.normalized(QString::NormalizationForm_C);
}

QString ProjectFolder::nameKey(const QString& _name)
{
    QString key;
    for (const QChar c : withoutAccents(_name).toUpper()) {
        if (c.isLetterOrNumber()) {
            key.append(c);
        }
    }
    return key;
}

bool ProjectFolder::isScreenplayTerm(const QString& _name)
{
    static const QSet<QString> terms = {
        "FIN", "THEEND", "CONTINUARA", "CORTEA", "CORTE", "CORTEANEGRO", "FUNDIDO",
        "FUNDIDOANEGRO", "FUNDIDOENNEGRO", "FUNDIDODEENTRADA", "FUNDIDODESALIDA",
        "ABREDENEGRO", "NEGRO", "INSERTO", "INSERT", "SUPER", "TITULO", "TITULOS",
        "CREDITOS", "CREDITOSINICIALES", "CREDITOSFINALES", "FADEIN", "FADEOUT",
        "CUTTO", "DISOLVENCIAA", "DISOLVENCIA", "FLASHBACK", "FINDELFLASHBACK",
        "MONTAJE", "FINDELMONTAJE", "CONTINUO", "VO", "OS", "OFF",
    };
    return terms.contains(nameKey(_name));
}

bool ProjectFolder::ensureMemoryEntry(const QString& _folder, const QString& _name,
                                      QString* _error) const
{
    // "ROLAN" no crea otra ficha si ya está "ROLÁN"; un nombre sin letras ("-"), ninguna.
    const QString wanted = nameKey(fileSafe(_name.simplified()));
    if (wanted.isEmpty() || isScreenplayTerm(_name)) {
        return false;
    }
    for (const auto& entry : memoryEntries(_folder)) {
        if (nameKey(entry.title) == wanted) {
            return false;
        }
    }
    return !addMemoryEntry(_folder, _name.simplified(), _error).file.isEmpty();
}

QString ProjectFolder::currentScreenplayFile() const
{
    for (const auto& group : documentGroups()) {
        if (group.kind == Manuscript::Kind::Screenplay && !group.versions.isEmpty()) {
            return group.versions.last().file;
        }
    }
    return {};
}

QHash<QString, ProjectFolder::Appearances> ProjectFolder::countAppearances(
    const QVector<Manuscript::Paragraph>& _screenplay, const QString& _folder,
    const QStringList& _names)
{
    using Manuscript::Block;
    QHash<QString, Appearances> result;
    QStringList names;
    // Se reconoce por la identidad del nombre: "ROLAN" en el guion cuenta para la ficha "ROLÁN".
    QHash<QString, QString> byKey;
    for (const QString& name : _names) {
        const QString key = name.simplified().toUpper();
        if (!key.isEmpty() && !names.contains(key)) {
            names.append(key);
            result.insert(key, {});
            const QString identity = nameKey(key);
            if (!identity.isEmpty() && !byKey.contains(identity)) {
                byKey.insert(identity, key);
            }
        }
    }
    if (names.isEmpty()) {
        return result;
    }

    if (_folder == QLatin1String(kLocationsFolder)) {
        int scene = 0;
        for (const auto& paragraph : _screenplay) {
            if (paragraph.type != Block::SceneHeading) {
                continue;
            }
            ++scene;
            const QString place = byKey.value(nameKey(locationName(paragraph.text)));
            if (!place.isEmpty()) {
                ++result[place].scenes;
                result[place].sceneNumbers.append(scene);
            }
        }
        return result;
    }

    // Personajes: el nombre como palabra completa (sin letras pegadas a los lados) y sin que
    // importen los acentos.
    struct Wanted {
        QString name;
        QString plain;
    };
    QVector<Wanted> wanted;
    for (const QString& name : std::as_const(names)) {
        // Un nombre sin letras ("-") no se busca en la acción: daría con cada guion. Y si dos
        // fichas son el mismo nombre, cuenta solo la primera.
        const QString identity = nameKey(name);
        if (!identity.isEmpty() && byKey.value(identity) == name) {
            wanted.append({ name, withoutAccents(name).toCaseFolded() });
        }
    }
    const auto containsWord = [](const QString& _text, const QString& _word) {
        for (qsizetype at = _text.indexOf(_word); at >= 0; at = _text.indexOf(_word, at + 1)) {
            const qsizetype end = at + _word.size();
            if ((at == 0 || !_text.at(at - 1).isLetterOrNumber())
                && (end == _text.size() || !_text.at(end).isLetterOrNumber())) {
                return true;
            }
        }
        return false;
    };
    QSet<QString> inScene;
    int scene = 0; // la escena en curso; 0 antes del primer encabezado
    auto closeScene = [&] {
        for (const QString& name : std::as_const(inScene)) {
            ++result[name].scenes;
            result[name].sceneNumbers.append(scene);
        }
        inScene.clear();
    };
    for (const auto& paragraph : _screenplay) {
        switch (paragraph.type) {
        case Block::SceneHeading:
            closeScene();
            ++scene;
            break;
        case Block::Character: {
            const QString name = byKey.value(nameKey(characterName(paragraph.text)));
            if (!name.isEmpty()) {
                ++result[name].dialogues;
                inScene.insert(name);
            }
            break;
        }
        case Block::Action: {
            const QString plain = withoutAccents(paragraph.text).toCaseFolded();
            for (const auto& one : std::as_const(wanted)) {
                if (containsWord(plain, one.plain)) {
                    ++result[one.name].actions;
                    inScene.insert(one.name);
                }
            }
            break;
        }
        default:
            break;
        }
    }
    closeScene();
    return result;
}

int ProjectFolder::fillMemoryFromScreenplay(const QString& _folder, QString* _error) const
{
    const QString source = currentScreenplayFile();
    if (source.isEmpty()) {
        if (_error) {
            *_error = QObject::tr("El proyecto no tiene guion.");
        }
        return 0;
    }

    int created = 0;
    QString readError;
    const QString text = readDocument(source, &readError);
    if (!readError.isEmpty()) {
        fail(_error, readError);
        return 0;
    }
    const auto paragraphs = Manuscript::parse(Manuscript::Kind::Screenplay, text);
    for (const auto& paragraph : paragraphs) {
        QString name;
        if (_folder == QLatin1String(kCharactersFolder)
            && paragraph.type == Manuscript::Block::Character) {
            name = characterName(paragraph.text);
        } else if (_folder == QLatin1String(kLocationsFolder)
                   && paragraph.type == Manuscript::Block::SceneHeading) {
            name = locationName(paragraph.text);
        }
        if (name.isEmpty()) {
            continue;
        }
        QString error;
        if (ensureMemoryEntry(_folder, name, &error)) {
            ++created;
        } else if (!error.isEmpty()) {
            if (_error) {
                *_error = error;
            }
            return created;
        }
    }
    return created;
}

ProjectFolder::Document ProjectFolder::findDocument(const QString& _file) const
{
    for (const auto& document : documents()) {
        if (document.file == _file) {
            return document;
        }
    }
    if (isMemoryFile(_file) && QFileInfo::exists(documentPath(_file))) {
        return { _file, Manuscript::Kind::Novel, QFileInfo(_file).completeBaseName(), {} };
    }
    return {};
}
