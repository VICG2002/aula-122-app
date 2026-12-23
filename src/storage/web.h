#pragma once

#include <QByteArray>
#include <QString>

#include <functional>

/**
 * Lo único de Aula que sale a internet (el autor, 23-dic: «el programa debe ser 100 % local»): traer el nombre y la
 * miniatura de un video cuyo link se pegó en el corcho, y leer cuál es la última versión publicada (`app/updates`).
 * No manda nada más que esa petición: sin galletas ni caché.
 */
namespace Web {

/** Lo que hay en _url, o vacío (sin conexión, error o más de _most bytes). Espera: nunca en el hilo de la interfaz. */
QByteArray get(const QString& _url, qint64 _most = 12 * 1024 * 1024);

/** Para las pruebas: quién contesta. Vacía, internet. */
void pretend(const std::function<QByteArray(const QString&)>& _answer);

} // namespace Web
