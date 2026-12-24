#pragma once

#include <QByteArray>
#include <QString>

#include <functional>

/**
 * Lo único de Aula que sale a internet (el autor, 23-dic: «el programa debe ser 100 % local»): traer el nombre y la
 * miniatura de un video cuyo link se pegó en el corcho, y leer cuál es la última versión publicada (`app/updates`).
 * No manda nada más que esa petición: sin galletas ni caché. Lo único que se manda son los cierres inesperados, y solo si la
 * persona dijo que sí (`app/fault_sender`).
 */
namespace Web {

/** Lo que hay en _url, o vacío (sin conexión, error o más de _most bytes). Espera: nunca en el hilo de la interfaz. */
QByteArray get(const QString& _url, qint64 _most = 12 * 1024 * 1024);

/** Manda _json a _url y devuelve lo que conteste, o vacío. Solo para los fallos, con permiso (`app/fault_sender`). Espera, como `get`. */
QByteArray post(const QString& _url, const QByteArray& _json);

/** Para las pruebas: quién recibe y quién contesta. Vacías, internet. */
void pretendToReceive(const std::function<QByteArray(const QString&, const QByteArray&)>& _receiver);
void pretend(const std::function<QByteArray(const QString&)>& _answer);

} // namespace Web
