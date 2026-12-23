#pragma once

#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>

#include <functional>

/**
 * Imágenes de la interfaz (póster, foto de una locación), leídas y reducidas en otro hilo y recordadas. La ventana nunca espera
 * a que se lea un archivo: un PNG grande tarda 50 ms y, si está solo en iCloud, segundos (el autor, 22-dic: «que los menús
 * jamás se traben»).
 */
namespace Still {

/** La imagen, tan grande que cubra _cover (en píxeles), si ya se leyó. */
QImage ready(const QString& _path, const QSize& _cover);

/**
 * La lee en otro hilo y la entrega en este (nula si no se pudo). Si _owner desaparece antes, no se entrega. Sin _then, solo
 * queda lista para cuando se pida.
 */
void read(const QString& _path, const QSize& _cover, QObject* _owner = nullptr, std::function<void(const QImage&)> _then = {});

/** La misma, muy chica: se lee en un milisegundo y se ve mientras llega la nítida. Nula si nunca se ha leído. */
QImage sketch(const QString& _path);

} // namespace Still
