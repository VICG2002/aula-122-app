#pragma once

#include <QString>

/**
 * Los ajustes del programa que leen varias partes (editor, exportar, Ajustes). Viven en
 * QSettings (com.diez50-app.Aula122.plist) y cada lectura es al momento: cambiar un ajuste
 * rige desde la siguiente vez que se usa, sin reiniciar.
 */
namespace Preferences {

/** El nombre del autor para las páginas de título. Por defecto, el nombre completo de la cuenta de macOS. */
QString authorName();
void setAuthorName(const QString& _name);

/** El color del tapete de la pantalla de proyectos: "azul" (por defecto) o "verde". */
QString matColor();
void setMatColor(const QString& _color);

/** Crear la ficha de un personaje en cuanto tiene su primer diálogo. */
bool createCharactersOnDialogue();
void setCreateCharactersOnDialogue(bool _on);
/** Crear la ficha de una locación al terminar de escribir su encabezado de escena. */
bool createLocationsOnHeading();
void setCreateLocationsOnHeading(bool _on);
/** Mostrar en el menú lateral cuántas veces aparece cada personaje y locación. */
bool showAppearances();
void setShowAppearances(bool _on);

/** El nivel de carpeta más alto que ha tenido un proyecto (0 a 10): lo que ya se ve en Ajustes › Carpetas. */
int folderLevel();
/** Anota un nivel; solo cuenta si es más alto que el de antes. */
void noteFolderLevel(int _level);

/** Dónde se proponen los archivos exportados. Por defecto, el Escritorio. */
QString exportFolder();
void setExportFolder(const QString& _folder);
/** Poner la página de título antes del documento al exportar a PDF, Word o Fountain. */
bool exportWithTitlePage();
void setExportWithTitlePage(bool _on);
/** El formato que propone Exportar (⇧⌘E): "pdf", "word", "fountain" o "markdown". Se recuerda el último. */
QString exportFormat();
void setExportFormat(const QString& _format);
/** Los números de escena en lo exportado: "editor" (como se ven al escribir), "izquierda", "ambos" o "ninguno". */
QString exportSceneNumbers();
void setExportSceneNumbers(const QString& _where);
/** Varios documentos van a un solo archivo (si no, uno por documento). Se recuerda lo último. */
bool exportOneFile();
void setExportOneFile(bool _on);
/** Al terminar, mostrar lo exportado en Finder. */
bool exportReveal();
void setExportReveal(bool _on);

/** Los ajustes de sí o no del editor, la revisión y las copias. */
enum class Flag {
    SpellCheck,        ///< subrayar en rojo lo mal escrito
    PunctuationCheck,  ///< subrayar en azul la puntuación
    SkipUppercase,     ///< no revisar la ortografía de lo que va en MAYÚSCULAS
    AvoidDoubleSpaces, ///< un espacio basta
    Ellipsis,          ///< "..." → "…"
    EmDash,            ///< "--" → "—"
    DoubleCapitals,    ///< "DOble" → "Doble"
    HighlightLine,     ///< marcar la línea donde se escribe
    Typewriter,        ///< la línea que se escribe, a media pantalla
    Marker,            ///< el marcatextos también en lo que se escribe
    Backups,           ///< hacer copias de seguridad
    Updates,           ///< avisar cuando haya una versión nueva
};
bool flag(Flag _flag);
void setFlag(Flag _flag, bool _on);

/** El diccionario de la ortografía ("es-MX"). */
QString dictionary();
void setDictionary(const QString& _code);
/** Las comillas al escribir: "rectas" (se dejan), "inglesas" (“ ”) o "latinas" (« »). */
QString quotes();
void setQuotes(const QString& _kind);

/** Dónde van las copias de seguridad. Por defecto, Documentos/Aula 122/Copias de seguridad. */
QString backupsFolder();
void setBackupsFolder(const QString& _folder);
/** Cuántas copias se guardan de cada proyecto (las más viejas se tiran). */
int backupsCount();
void setBackupsCount(int _count);

/** Cuántos segundos de película es una página (para la duración en Estadísticas). */
int secondsPerPage();
void setSecondsPerPage(int _seconds);

/** El tamaño de toda la interfaz (1.0 = normal). Rige al volver a abrir Aula. */
double interfaceScale();
void setInterfaceScale(double _scale);

} // namespace Preferences
