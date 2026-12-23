#pragma once

#include <QImage>
#include <QSize>
#include <QString>

/**
 * Las fotos del corcho, a sus tamaños. La primera vez que se lee una se guardan en la caché de la Mac todos sus
 * escalones (64 a 2048 píxeles): los fotogramas del autor son PNG de 25 MB y leerlos enteros en cada
 * acercamiento era lo que tardaba. Nada de esto toca el original ni el proyecto. Se usa desde otros hilos.
 */
namespace CorkPhotos {

/** Dónde van en la caché los escalones de una foto (sin el escalón). Cambia si la foto cambia. */
QString place(const QString& _path);
/** Un escalón guardado; o, si falta, sacado de uno más grande. Vacía si no hay. _shown: lo que mide el original. */
QImage cached(const QString& _place, int _step, QSize* _shown);
/** Leída del original, reducida a _step de ancho. */
QImage original(const QString& _path, int _step, QSize* _shown);
/** Guarda el escalón que se acaba de leer, si de verdad se redujo. */
void keep(const QImage& _image, const QString& _place, int _step, const QSize& _shown);
/** Guarda los escalones que falten, en un solo hilo de prioridad mínima. */
void keepAllSizes(const QString& _path, const QString& _place);
/** Espera a que termine lo pendiente (pruebas). */
void waitForCache();

} // namespace CorkPhotos
