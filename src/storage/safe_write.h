#pragma once

#include <QByteArray>
#include <QString>

#include <functional>
#include <optional>

/**
 * Escribir un archivo sin pisar lo que otro programa acaba de poner.
 *
 * Mirar el archivo y luego escribirlo deja un instante en medio. Aquí no se reemplaza: el archivo nuevo, ya
 * completo, se intercambia con el que está (un solo paso del sistema) y se mira lo que salió. Si no era lo
 * que se había visto, se regresa a su lugar y quien llama decide. Donde el disco no sabe intercambiar
 * (exFAT, algunas unidades de red) se vuelve a mirar justo antes de reemplazar.
 */
namespace SafeWrite {

enum class Result { Written, Changed, Failed };

/** _seen: los bytes que se vieron en el disco; sin valor, que el archivo no estaba. Con Changed no se tocó. */
Result replace(const QString& _path, const QByteArray& _bytes, const std::optional<QByteArray>& _seen,
               QString* _error = nullptr);

/** Escribe _bytes haya lo que haya, y lo que había queda entero en _keepAs (que no debe existir). */
bool replaceKeeping(const QString& _path, const QByteArray& _bytes, const QString& _keepAs,
                    QString* _error = nullptr);

/** Para las pruebas: algo que pasa justo en el instante entre mirar y escribir. Se usa una vez. */
void beforeNextReplace(std::function<void()> _what);

} // namespace SafeWrite
