#pragma once

#include <QImage>
#include <QString>

/**
 * Texturas de fotos que no pueden ir en el repositorio (las de Adobe Stock del autor, 21-dic: su
 * licencia no deja redistribuirlas, y Aula es GPL). `scripts/texturas-adobe.py` las prepara en la
 * carpeta de datos de la app; si no están, quien las pide dibuja lo suyo en código, como antes.
 *
 * Carpeta: `$AULA_TEXTURAS` si está puesta (capturas y pruebas), si no
 * `~/Library/Application Support/Diez50/Aula122/texturas`. Las pruebas tienen otra carpeta de
 * datos, así que corren sin ellas.
 */
namespace Textures {

QString folder();

/** La imagen `<nombre>.png` de la carpeta, o una vacía. Se lee una vez (con candado: sirve desde
 *  cualquier hilo). */
QImage image(const QString& _name);

/** Cuántas `<prefijo>0.png`, `<prefijo>1.png`… hay seguidas (las tiras de cinta). */
int count(const QString& _prefix);

} // namespace Textures
