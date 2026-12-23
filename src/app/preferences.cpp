#include "preferences.h"

#include <QFileInfo>
#include <QProcess>

#include <algorithm>
#include <QSettings>
#include <QStandardPaths>

namespace {
constexpr auto kAuthorKey = "autor/nombre";
constexpr auto kCharactersKey = "memoria/personajes-al-dialogar";
constexpr auto kLocationsKey = "memoria/locaciones-al-encabezar";
constexpr auto kAppearancesKey = "memoria/contar-apariciones";
constexpr auto kExportFolderKey = "exportar/ubicacion";
constexpr auto kExportTitlePageKey = "exportar/con-pagina-de-titulo";

QString accountFullName()
{
    static const QString name = [] {
        QProcess process;
        process.start("/usr/bin/id", { "-F" });
        if (!process.waitForFinished(1000)) {
            process.kill();
            return QString();
        }
        return QString::fromUtf8(process.readAllStandardOutput()).simplified();
    }();
    return name;
}
} // namespace

namespace Preferences {

QString authorName()
{
    const QSettings settings;
    return settings.contains(kAuthorKey) ? settings.value(kAuthorKey).toString()
                                         : accountFullName();
}

void setAuthorName(const QString& _name)
{
    QSettings().setValue(kAuthorKey, _name.simplified());
}

bool createCharactersOnDialogue()
{
    return QSettings().value(kCharactersKey, true).toBool();
}

void setCreateCharactersOnDialogue(bool _on)
{
    QSettings().setValue(kCharactersKey, _on);
}

bool createLocationsOnHeading()
{
    return QSettings().value(kLocationsKey, true).toBool();
}

void setCreateLocationsOnHeading(bool _on)
{
    QSettings().setValue(kLocationsKey, _on);
}

bool showAppearances()
{
    return QSettings().value(kAppearancesKey, true).toBool();
}

void setShowAppearances(bool _on)
{
    QSettings().setValue(kAppearancesKey, _on);
}

int folderLevel()
{
    return QSettings().value("proyectos/nivel-mas-alto", 0).toInt();
}

void noteFolderLevel(int _level)
{
    if (_level > folderLevel()) {
        QSettings().setValue("proyectos/nivel-mas-alto", _level);
    }
}

QString exportFolder()
{
    // Si la elegida no está (un disco sin conectar, una carpeta borrada), el Escritorio; lo elegido
    // sigue guardado y vuelve a valer cuando la carpeta regrese.
    const QString chosen = QSettings().value(kExportFolderKey).toString();
    return !chosen.isEmpty() && QFileInfo(chosen).isDir()
        ? chosen
        : QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
}

void setExportFolder(const QString& _folder)
{
    QSettings().setValue(kExportFolderKey, _folder);
}

bool exportWithTitlePage()
{
    return QSettings().value(kExportTitlePageKey, true).toBool();
}

void setExportWithTitlePage(bool _on)
{
    QSettings().setValue(kExportTitlePageKey, _on);
}

QString exportFormat()
{
    return QSettings().value("exportar/formato", "pdf").toString();
}

void setExportFormat(const QString& _format)
{
    QSettings().setValue("exportar/formato", _format);
}

QString exportSceneNumbers()
{
    return QSettings().value("exportar/numeros-de-escena", "editor").toString();
}

void setExportSceneNumbers(const QString& _where)
{
    QSettings().setValue("exportar/numeros-de-escena", _where);
}

bool exportOneFile()
{
    return QSettings().value("exportar/un-archivo", true).toBool();
}

void setExportOneFile(bool _on)
{
    QSettings().setValue("exportar/un-archivo", _on);
}

QString matColor()
{
    const QString color = QSettings().value("proyectos/tapete", "azul").toString();
    return color == "verde" ? color : QStringLiteral("azul");
}

void setMatColor(const QString& _color)
{
    QSettings().setValue("proyectos/tapete", _color == "verde" ? "verde" : "azul");
}

bool exportReveal()
{
    return QSettings().value("exportar/mostrar-en-finder", true).toBool();
}

void setExportReveal(bool _on)
{
    QSettings().setValue("exportar/mostrar-en-finder", _on);
}

namespace {
struct FlagInfo {
    const char* key;
    bool fallback;
};
FlagInfo info(Flag _flag)
{
    switch (_flag) {
    case Flag::SpellCheck: return { "revision/ortografia", true };
    case Flag::PunctuationCheck: return { "revision/puntuacion", true };
    case Flag::SkipUppercase: return { "revision/ignorar-mayusculas", true };
    case Flag::AvoidDoubleSpaces: return { "correccion/espacios-dobles", true };
    case Flag::Ellipsis: return { "correccion/puntos-suspensivos", false };
    case Flag::EmDash: return { "correccion/raya", false };
    case Flag::DoubleCapitals: return { "correccion/doble-mayuscula", true };
    case Flag::HighlightLine: return { "editor/resaltar-linea", false };
    case Flag::Typewriter: return { "editor/maquina-de-escribir", false };
    case Flag::Marker: return { "editor/marcatextos", false };
    case Flag::Backups: return { "copias/activadas", true };
    case Flag::Updates: return { "actualizaciones/avisar", true };
    }
    return { "", false };
}
} // namespace

bool flag(Flag _flag)
{
    const auto i = info(_flag);
    return QSettings().value(i.key, i.fallback).toBool();
}

void setFlag(Flag _flag, bool _on)
{
    QSettings().setValue(info(_flag).key, _on);
}

QString dictionary()
{
    return QSettings().value("revision/diccionario", "es-MX").toString();
}

void setDictionary(const QString& _code)
{
    QSettings().setValue("revision/diccionario", _code);
}

QString quotes()
{
    return QSettings().value("correccion/comillas", "rectas").toString();
}

void setQuotes(const QString& _kind)
{
    QSettings().setValue("correccion/comillas", _kind);
}

QString backupsFolder()
{
    return QSettings()
        .value("copias/ubicacion",
               QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                   + "/Aula 122 - Copias de seguridad")
        .toString();
}

void setBackupsFolder(const QString& _folder)
{
    QSettings().setValue("copias/ubicacion", _folder);
}

int backupsCount()
{
    return std::clamp(QSettings().value("copias/cuantas", 7).toInt(), 1, 100);
}

void setBackupsCount(int _count)
{
    QSettings().setValue("copias/cuantas", _count);
}

int secondsPerPage()
{
    return std::clamp(QSettings().value("estadisticas/segundos-por-pagina", 60).toInt(), 10, 300);
}

void setSecondsPerPage(int _seconds)
{
    QSettings().setValue("estadisticas/segundos-por-pagina", _seconds);
}

double interfaceScale()
{
    return std::clamp(QSettings().value("apariencia/escala", 1.0).toDouble(), 0.75, 1.5);
}

void setInterfaceScale(double _scale)
{
    QSettings().setValue("apariencia/escala", _scale);
}

} // namespace Preferences
