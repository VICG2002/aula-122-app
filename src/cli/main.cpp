// aula122: la línea de comandos de Aula 122. Solo lee; nunca escribe en un proyecto.
//
// Usa el mismo código que la app (ProjectFolder, Manuscript, Statistics, Ficha), así que lo que
// cuenta es lo mismo que ve el autor en pantalla. Responde en JSON para que lo lea otro programa
// (o Claude). `aula122 ayuda` lista los comandos.
#include "document/ficha.h"
#include "document/manuscript.h"
#include "document/statistics.h"
#include "projects/recent_projects.h"
#include "storage/app_state.h"
#include "storage/project_folder.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>

#include <cstdio>

namespace {

constexpr auto kUsage = R"(aula122 — lee proyectos de Aula 122 y responde en JSON. No escribe nada.

  aula122 estado                       qué tiene abierto la app (y si hay cambios sin guardar)
  aula122 proyectos                    los proyectos de la carpeta de Aula 122
  aula122 documentos  [-p PROYECTO]    documentos y versiones; cuál es el guion vigente
  aula122 escenas     [-p PROYECTO] [-g GUION]   escenas numeradas como en la app
  aula122 censo       [-p PROYECTO] [-g GUION]   cada ficha con sus escenas; lo que no tiene ficha
  aula122 ficha NOMBRE [-p PROYECTO] [-g GUION]  una ficha de personaje o locación, campo por campo

PROYECTO: la ruta de la carpeta o parte de su nombre ("encuentro"). Sin -p, el que está
abierto en la app. GUION: el archivo de la versión ("texto V.5.0.md"); sin -g, el vigente.
)";

int print(const QJsonValue& _value)
{
    const QJsonDocument doc = _value.isArray() ? QJsonDocument(_value.toArray())
                                               : QJsonDocument(_value.toObject());
    std::fputs(doc.toJson(QJsonDocument::Indented).constData(), stdout);
    return 0;
}

int fail(const QString& _message, int _code = 1)
{
    QJsonObject error{ { "error", _message } };
    std::fputs(QJsonDocument(error).toJson(QJsonDocument::Indented).constData(), stderr);
    return _code;
}

QString projectsFolder()
{
    return RecentProjects::folder();
}

/** La carpeta del proyecto, o vacía con _error explicando por qué. */
QString resolveProject(const QString& _wanted, QString* _error)
{
    if (_wanted.isEmpty()) {
        const QString open = AppState::read().value("proyecto").toString();
        if (!open.isEmpty()) {
            return open;
        }
        *_error = "La app no tiene un proyecto abierto: indica uno con -p.";
        return {};
    }
    const QFileInfo info(_wanted);
    if (info.isDir() && ProjectFolder::isProject(info.absoluteFilePath())) {
        return QDir::cleanPath(info.absoluteFilePath());
    }
    const QString key = ProjectFolder::nameKey(_wanted);
    QStringList partial;
    for (const QString& path : RecentProjects::withProjectsIn(projectsFolder())) {
        const ProjectFolder project(path);
        const QString byFolder = ProjectFolder::nameKey(QFileInfo(path).fileName());
        const QString byTitle = ProjectFolder::nameKey(project.title());
        if (byFolder == key || byTitle == key) {
            return path;
        }
        if (byFolder.contains(key) || byTitle.contains(key)) {
            partial << path;
        }
    }
    if (partial.size() == 1) {
        return partial.first();
    }
    *_error = partial.isEmpty() ? QString("No encuentro el proyecto «%1».").arg(_wanted)
                                : QString("«%1» coincide con varios: %2")
                                      .arg(_wanted, partial.join(", "));
    return {};
}

QString kindName(Manuscript::Kind _kind)
{
    return Manuscript::kindToString(_kind);
}

QJsonArray toArray(const QStringList& _list)
{
    return QJsonArray::fromStringList(_list);
}

QJsonArray toArray(const QVector<int>& _list)
{
    QJsonArray array;
    for (int n : _list) {
        array.append(n);
    }
    return array;
}

QJsonObject projectSummary(const ProjectFolder& _project)
{
    return { { "carpeta", _project.path() },
             { "titulo", _project.title() },
             { "tipo", kindName(_project.kind()) },
             { "logline", _project.logline() },
             { "guion_vigente", _project.currentScreenplayFile() } };
}

struct Screenplay {
    QString file;
    QVector<Manuscript::Paragraph> paragraphs;
};

Screenplay loadScreenplay(const ProjectFolder& _project, const QString& _wanted, QString* _error)
{
    Screenplay result;
    result.file = _wanted.isEmpty() ? _project.currentScreenplayFile() : _wanted;
    if (result.file.isEmpty()) {
        *_error = "El proyecto no tiene guion.";
        return {};
    }
    if (_project.findDocument(result.file).file.isEmpty()) {
        *_error = QString("No hay un documento «%1» en el proyecto.").arg(result.file);
        return {};
    }
    QString error;
    const QString text = _project.readDocument(result.file, &error);
    if (!error.isEmpty()) {
        *_error = error;
        return {};
    }
    result.paragraphs = Manuscript::parse(Manuscript::Kind::Screenplay, text);
    return result;
}

QStringList entryNames(const ProjectFolder& _project, const QString& _folder)
{
    QStringList names;
    for (const auto& entry : _project.memoryEntries(_folder)) {
        names << entry.title;
    }
    return names;
}

int cmdEstado()
{
    QJsonObject state = AppState::read();
    state["abierta"] = !state.isEmpty();
    state["archivo_de_estado"] = AppState::filePath();
    return print(state);
}

int cmdProyectos()
{
    QJsonArray list;
    for (const QString& path : RecentProjects::withProjectsIn(projectsFolder())) {
        list.append(projectSummary(ProjectFolder(path)));
    }
    return print(QJsonObject{ { "carpeta_de_proyectos", projectsFolder() }, { "proyectos", list } });
}

int cmdDocumentos(const ProjectFolder& _project)
{
    const auto colors = _project.documentColors();
    QJsonArray groups;
    for (const auto& group : _project.documentGroups()) {
        QJsonArray versions;
        for (const auto& doc : group.versions) {
            QJsonObject version{ { "archivo", doc.file }, { "version", doc.version } };
            if (colors.contains(doc.file)) {
                version["color"] = colors.value(doc.file);
            }
            versions.append(version);
        }
        groups.append(QJsonObject{ { "titulo", group.title },
                                   { "tipo", kindName(group.kind) },
                                   { "versiones", versions } });
    }
    QJsonObject result = projectSummary(_project);
    result["documentos"] = groups;
    for (const QString& folder : QStringList { ProjectFolder::kCharactersFolder, ProjectFolder::kLocationsFolder }) {
        result[folder] = toArray(entryNames(_project, folder));
    }
    return print(result);
}

int cmdEscenas(const ProjectFolder& _project, const Screenplay& _screenplay)
{
    const auto report = Statistics::compute(
        _screenplay.paragraphs, {}, entryNames(_project, ProjectFolder::kCharactersFolder));
    QJsonArray scenes;
    for (const auto& scene : report.scenes) {
        scenes.append(QJsonObject{ { "numero", scene.number },
                                   { "encabezado", scene.heading },
                                   { "locacion", scene.location },
                                   { "int_ext", scene.intro },
                                   { "momento", scene.time },
                                   { "pagina", scene.page },
                                   { "paginas", qRound(scene.length * 100) / 100.0 },
                                   { "hablan", toArray(scene.characters) },
                                   { "se_nombran", toArray(scene.mentioned) },
                                   { "palabras", scene.words } });
    }
    return print(QJsonObject{ { "guion", _screenplay.file },
                              { "paginas_estimadas", qRound(report.pages * 10) / 10.0 },
                              { "escenas", scenes } });
}

QJsonArray countFolder(const ProjectFolder& _project, const Screenplay& _screenplay,
                       const QString& _folder, QSet<QString>* _keys)
{
    const QStringList names = entryNames(_project, _folder);
    const auto counts = ProjectFolder::countAppearances(_screenplay.paragraphs, _folder, names);
    QJsonArray list;
    for (const QString& name : names) {
        const auto c = counts.value(name.simplified().toUpper());
        _keys->insert(ProjectFolder::nameKey(name));
        QJsonObject entry{ { "nombre", name }, { "escenas", c.scenes }, { "numeros", toArray(c.sceneNumbers) } };
        if (_folder == ProjectFolder::kCharactersFolder) {
            entry["replicas"] = c.dialogues;
            entry["en_accion"] = c.actions;
        }
        list.append(entry);
    }
    return list;
}

int cmdCenso(const ProjectFolder& _project, const Screenplay& _screenplay)
{
    QSet<QString> characterKeys;
    QSet<QString> locationKeys;
    const auto characters = countFolder(_project, _screenplay, ProjectFolder::kCharactersFolder,
                                        &characterKeys);
    const auto locations = countFolder(_project, _screenplay, ProjectFolder::kLocationsFolder,
                                       &locationKeys);

    // Lo que el guion tiene y la memoria no: quien habla sin ficha, locación sin ficha.
    const auto report = Statistics::compute(_screenplay.paragraphs);
    QStringList characterGaps;
    for (const auto& character : report.characters) {
        if (character.dialogues > 0 && !characterKeys.contains(ProjectFolder::nameKey(character.name))) {
            characterGaps << character.name;
        }
    }
    // Solo lo que tiene INT./EXT.: un montaje o un documental no es una locación.
    QSet<QString> placed;
    for (const auto& scene : report.scenes) {
        if (!scene.intro.isEmpty()) {
            placed.insert(scene.location);
        }
    }
    QStringList locationGaps;
    for (const auto& location : report.locations) {
        if (placed.contains(location.name)
            && !locationKeys.contains(ProjectFolder::nameKey(location.name))) {
            locationGaps << location.name;
        }
    }
    return print(QJsonObject{
        { "guion", _screenplay.file },
        { "escenas_del_guion", report.scenes.size() },
        { "personajes", characters },
        { "locaciones", locations },
        { "hablan_sin_ficha", toArray(characterGaps) },
        { "locaciones_sin_ficha", toArray(locationGaps) },
    });
}

int cmdFicha(const ProjectFolder& _project, const Screenplay& _screenplay, const QString& _name)
{
    const QString key = ProjectFolder::nameKey(_name);
    for (const QString& folder : QStringList { ProjectFolder::kCharactersFolder, ProjectFolder::kLocationsFolder }) {
        for (const auto& entry : _project.memoryEntries(folder)) {
            if (ProjectFolder::nameKey(entry.title) != key) {
                continue;
            }
            const auto type = folder == ProjectFolder::kCharactersFolder ? Ficha::Type::Character
                                                                         : Ficha::Type::Location;
            QString error;
            const QString markdown = _project.readDocument(entry.file, &error);
            if (!error.isEmpty()) {
                return fail(error);
            }
            const auto data = Ficha::parse(type, markdown);
            QJsonArray fields;
            for (const auto& section : Ficha::sections(type)) {
                for (const auto& field : section.fields) {
                    const QString value = data.values.value(field.key).trimmed();
                    if (!value.isEmpty()) {
                        fields.append(QJsonObject{ { "campo", field.label },
                                                   { "clave", field.key },
                                                   { "valor", value } });
                    }
                }
            }
            for (const auto& extra : data.extra) {
                fields.append(QJsonObject{ { "campo", extra.first }, { "valor", extra.second.trimmed() } });
            }
            QJsonObject result{ { "nombre", entry.title },
                                { "tipo", folder },
                                { "archivo", _project.documentPath(entry.file) },
                                { "campos", fields } };
            if (!_screenplay.file.isEmpty()) {
                const auto c = ProjectFolder::countAppearances(_screenplay.paragraphs, folder,
                                                               { entry.title })
                                   .value(entry.title.simplified().toUpper());
                result["guion"] = _screenplay.file;
                result["escenas"] = toArray(c.sceneNumbers);
            }
            return print(result);
        }
    }
    return fail(QString("No hay ficha de «%1».").arg(_name));
}

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    // Los mismos ajustes que la app (carpeta de proyectos, recientes). Solo se leen.
    QCoreApplication::setOrganizationName("Diez50");
    QCoreApplication::setOrganizationDomain("diez50.app");
    QCoreApplication::setApplicationName("Aula122");

    QStringList args = app.arguments().mid(1);
    QString projectArg;
    QString screenplayArg;
    QStringList positional;
    for (int i = 0; i < args.size(); ++i) {
        const QString& a = args.at(i);
        if ((a == "-p" || a == "--proyecto") && i + 1 < args.size()) {
            projectArg = args.at(++i);
        } else if ((a == "-g" || a == "--guion") && i + 1 < args.size()) {
            screenplayArg = args.at(++i);
        } else {
            positional << a;
        }
    }
    const QString command = positional.value(0);
    if (command.isEmpty() || command == "ayuda" || command == "-h" || command == "--help") {
        std::fputs(kUsage, stdout);
        return command.isEmpty() ? 2 : 0;
    }
    if (command == "estado") {
        return cmdEstado();
    }
    if (command == "proyectos") {
        return cmdProyectos();
    }

    static const QStringList projectCommands{ "documentos", "escenas", "censo", "ficha" };
    if (!projectCommands.contains(command)) {
        std::fputs(kUsage, stderr);
        return fail(QString("No conozco el comando «%1».").arg(command), 2);
    }
    QString error;
    const QString path = resolveProject(projectArg, &error);
    if (path.isEmpty()) {
        return fail(error);
    }
    const ProjectFolder project(path);
    if (!project.isValid()) {
        return fail(QString("«%1» no es un proyecto de Aula 122.").arg(path));
    }
    if (command == "documentos") {
        return cmdDocumentos(project);
    }
    if (command == "ficha") {
        const QString name = positional.mid(1).join(' ');
        if (name.isEmpty()) {
            return fail("Falta el nombre: aula122 ficha ROLÁN", 2);
        }
        QString ignored; // una ficha se lee aunque el proyecto no tenga guion
        return cmdFicha(project, loadScreenplay(project, screenplayArg, &ignored), name);
    }
    const auto screenplay = loadScreenplay(project, screenplayArg, &error);
    if (screenplay.file.isEmpty() || !error.isEmpty()) {
        return fail(error);
    }
    return command == "escenas" ? cmdEscenas(project, screenplay) : cmdCenso(project, screenplay);
}
