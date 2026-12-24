#pragma once

#include <QDateTime>
#include <QImage>
#include <QString>

class QWidget;

/**
 * Los fallos, para poder entenderlos también en otra computadora (el autor, 22-dic). Este reporte no se manda solo (lo que sí, con permiso, en
 * `fault_sender`): es un
 * .zip en el Escritorio que la persona ve y envía si quiere. Lleva la bitácora, los informes de cierre que hace macOS y
 * qué Mac es; nunca los textos de los proyectos.
 */
namespace FaultReport {

/** Al arrancar: deja la marca de que Aula está abierta. La quita `ended`; si sigue ahí la próxima vez, no terminó bien. */
void started();
void ended();

/** ¿La vez pasada se cerró de golpe? (hay un informe de macOS de entonces). Tarda en aparecer: preguntar unos segundos después. */
bool crashedLastTime();

/** Cuándo se abrió la vez que no terminó bien (nulo: terminó bien). */
QDateTime unfinishedSince();
/** Los informes de cierre posteriores a _since, del más nuevo al más viejo. */
QStringList crashesSince(const QDateTime& _since);
int memoryGigabytes();

/** Arma el .zip en _folder. Devuelve su ruta, o vacío con el motivo en _error. */
QString make(const QString& _folder, const QString& _note, const QImage& _window, QString* _error);

/** Pregunta qué pasó y arma el reporte. */
void ask(QWidget* _parent);

// Para las pruebas: otras carpetas en lugar de las de la Mac.
void setFolders(const QString& _logs, const QString& _crashes, const QString& _marker);

} // namespace FaultReport
