#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

/**
 * Los bocetos de toda la app (el autor, 22-dic: «cada que agregamos un nuevo elemento parece que iniciamos de cero»): lo último
 * que se vio de cada cosa que tarda en dibujarse, chico, en la caché de la Mac. Se ve borroso desde el primer cuadro y lo
 * nítido se funde encima.
 *
 * Antes cada cosa (la mesa, las carpetas, los pósters, las credenciales) traía el suyo, y a lo nuevo, como los PDF, se le
 * olvidaba. Lo que va en el corcho no tiene que hacer nada: el boceto es de la imagen terminada de cualquier `CorkNote`.
 * Lo que va en otra parte llama `keep` al terminar de dibujarse y `find` al aparecer.
 *
 * Nunca van en el proyecto ni en el repositorio (llevan texturas de Adobe). Borrarlos no pierde nada.
 *
 * Las **enteras** (`keepWhole`, `whole`) son lo mismo sin reducir, para lo que cuesta volver a hacer: la página de un documento
 * o de un PDF y la credencial con su foto. Así la primera vez que se abre el corcho ya bajan nítidas (el autor, 23-dic). Pesan:
 * se leen siempre en otro hilo.
 */
namespace Sketches {

/** De ancho, si no se pide otro. */
constexpr int kWidth = 256;

/**
 * El boceto de _key, o una imagen nula. Sale de la memoria o, si no, del disco (menos de un milisegundo: es chico y está en
 * la Mac, nunca en iCloud). En _stamp, lo que se dijo al guardarlo: sirve para saber si lo de ahora sigue siendo lo mismo.
 */
QImage find(const QString& _key, QString* _stamp = nullptr);
/** Los trae a la memoria en otro hilo, para que `find` no lea nada. */
void load(const QStringList& _keys);
/** Lo reduce y lo guarda, en otro hilo y sin prisa. Si ya está con ese _stamp, no hace nada. */
void keep(const QString& _key, const QString& _stamp, const QImage& _look, int _width = kWidth);

/** La entera de _key si sigue siendo la de _stamp; si no, nula. Nunca en el hilo de la interfaz: puede leer del disco. */
QImage whole(const QString& _key, const QString& _stamp);
/** La trae a la memoria para que `whole` ya no lea nada; regresa cuánto ocupa. También en otro hilo. */
qint64 loadWhole(const QString& _key);
/** La guarda tal cual, en otro hilo y sin prisa. */
void keepWhole(const QString& _key, const QString& _stamp, const QImage& _look);

/** El color en JPG y la transparencia en PNG: con el grano del papel, un PNG entero pesa ochenta veces más. */
QByteArray pack(const QImage& _look, int _quality = 93);
QImage unpack(const QByteArray& _data);

/** Las pruebas: espera a que se guarden los que faltan; suelta la memoria, como al volver a abrir la app; y olvida todo. */
void waitForDone();
void forgetMemory();
void clear();

} // namespace Sketches
