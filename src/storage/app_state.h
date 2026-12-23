#pragma once

#include <QJsonObject>
#include <QString>

/**
 * Qué tiene abierto Aula 122 en este momento, para quien trabaja con los mismos archivos
 * desde fuera (la CLI, Claude). La app lo escribe al abrir, cambiar, guardar y cerrar; la CLI
 * solo lo lee. Es un aviso, no un candado: el archivo .md sigue siendo la verdad.
 *
 *   ~/Library/Application Support/Diez50/Aula122/estado.json
 *   { "pid": 123, "proyecto": "/…/La casa del faro", "documento": "texto V.5.1.md",
 *     "sin_guardar": false, "comparando": "texto V.5.0.md", "actualizado": "2026-12-07T23:40:00" }
 */
namespace AppState {

QString filePath();
/** Escribe el estado (pid y hora se agregan aquí). Solo escribe si cambió. */
void publish(const QJsonObject& _state);
/** El último estado escrito; vacío si no hay o si la app que lo escribió ya no corre. */
QJsonObject read();

} // namespace AppState
