#pragma once

#include <QImage>
#include <QSize>

/**
 * La calcomanía (el autor, 22-dic: «la textura de una calcomanía»): vinil troquelado con su orilla blanca, pegado (la
 * sombra casi no se separa), con grano, brillo y rayoncitos. Abajo a la derecha se despega (el autor, 23-dic, como la caja del instalador): el vinil
 * se enrolla hacia arriba y enseña el reverso, sin tapar las letras.
 * _pad: lo que se deja alrededor para la sombra. _peel: cuánto se despegó, en radios; al pasar el ratón, un poco más.
 */
QImage logoSticker(const QSize& _size, int _pad, qreal _dpr, qreal _peel);
