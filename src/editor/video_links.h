#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

/**
 * Los links de video que se clavan en el corcho como una foto (el autor, 23-dic): la miniatura y, abajo, el nombre del
 * video en azul, que es el vínculo. Aquí solo se reconocen y se averigua su nombre y su miniatura; clavarlos es de
 * `CorkPage::addVideos`.
 */
namespace VideoLinks {

/** De quién es el video («YouTube», «Vimeo»…); vacío si la dirección no es de un video. */
QString service(const QString& _url);

/** Los videos de un texto que no lleva otra cosa que links de video (completos, con https://). Si lleva algo más, ninguno. */
QStringList in(const QString& _text);

/** Cómo se llama mientras no se sabe su nombre: «Video de YouTube». */
QString placeholder(const QString& _url);

struct Found {
    QString name;
    QImage picture; //!< sin botón de reproducir y sin franjas negras
};
/** Pregunta en internet. Lo que no se pudo saber queda vacío. Espera: nunca en el hilo de la interfaz. */
Found look(const QString& _url);

} // namespace VideoLinks
