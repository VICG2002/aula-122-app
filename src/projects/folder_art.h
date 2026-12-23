#pragma once

#include "project_contents.h"

#include <QVector>
#include <QImage>
#include <QPainterPath>
#include <QPair>
#include <QRectF>

/**
 * El dibujo de un proyecto como una carpeta de verdad (el autor, 21-dic, con dos fotos de modelo: una
 * manila y una crema, llenas de papeles): la tapa de atrás con su pestaña y su número, las hojas que
 * asoman, la tapa de adelante con el nombre del proyecto en un sello, el póster como foto sujeta con
 * un clip y la descripción en una tarjeta (la credencial de antes, con otra distribución).
 *
 * Mientras más hay en el proyecto (`ProjectContents::level`, de 0 a 10) más hojas asoman y más gastada está:
 * orillas raspadas, dobleces, mugre; luego una esquina doblada, un aro de café, un pasador negro que
 * la cierra, desgarres, manchas y cinta. En el nivel 6 se muda a un binder cerrado, que se llena y se
 * rompe hasta el 9; el 10 es un libro antiguo, cosido a mano. Todo sale de un azar fijo por proyecto: lo que ya se maltrató
 * sigue en su lugar y solo se le suma.
 *
 * Todo mide lo que su objeto de verdad, a la escala del post-it de 7,6 cm, como en el corcho (el autor,
 * 21-dic: «partimos de la escala de un post-it y usamos las equivalencias de los objetos reales»):
 * carpeta para hojas carta (24,1 cm de ancho; 30,8 de alto con su pestaña), hojas de 21,6 × 27,9,
 * tarjeta de 15,2 × 10,2, foto de 8,9 × 12,9, clip de 5, pasador de 5,1, taza de 8. Son funciones
 * puras: se llaman desde otro hilo.
 */
namespace FolderArt {

constexpr qreal kWidthCm = 24.1;
constexpr qreal kHeightCm = 30.8;

/** Los cartones, con su nombre: manila y crema primero, luego los pasteles de las credenciales. */
QVector<QPair<QColor, QString>> colors();
/** Lo que abarca la imagen (la carpeta va de 0,0 a 24,1 × 30,8 cm; alrededor, la sombra y lo que asoma). */
QRectF lookRect();
/** En qué va el proyecto: carpeta; desde el nivel 6, binder; en el 10, un libro antiguo. */
enum class Body { Folder, Binder, Book };
constexpr int kBinderLevel = 6;
constexpr int kBookLevel = 10;
Body bodyOf(int _level);
Body bodyOf(const ProjectContents& _contents);
/** El color de un proyecto al que no se le ha elegido: manila o crema, según la ruta; el binder, azul; el libro, cuero. */
QColor defaultColor(const QString& _path, Body _body);
/** Carpeta, 24,1 × 30,8 cm; binder, tapa de 26,7 × 29,2, más lomo y pestañas; libro, 24,6 × 30,2 y su lomo. */
QSizeF size(Body _body);
/** La silueta: para elegirla, para el clic y para lo que se ve mientras carga. */
QPainterPath outline(Body _body);
/** Los tres puntos del menú. */
QRectF menuRect(Body _body);

/** La carpeta entera, con su sombra, a _scale píxeles por cm. */
QImage paint(const ProjectContents& _contents, const QColor& _color, qreal _scale);

/** Lo que se supo de un proyecto la última vez: con eso su carpeta sale al momento, sin leerlo antes. */
ProjectContents recall(const QString& _path);
void remember(const ProjectContents& _contents);
/**
 * Lo mismo, pero si ya se dibujó igual en otra sesión sale de la caché de la Mac (`~/Library/Caches/
 * …/carpetas`, nunca en el proyecto): leerla cuesta una fracción de dibujarla. La clave lleva todo lo
 * que cambia el dibujo; quien cambie cómo se ve una carpeta sube `kArtVersion`.
 */
constexpr int kArtVersion = 7;
QImage cached(const ProjectContents& _contents, const QColor& _color, qreal _scale);
/** La guardada a esa escala; vacía si no está. No dibuja nada. */
QImage saved(const ProjectContents& _contents, const QColor& _color, qreal _scale);
/**
 * Las deja dibujadas en la caché, sin prisa y con la prioridad más baja: así, al acercarse, salen de ahí en vez de
 * dibujarse (un binder de cerca cuesta un cuarto de segundo).
 */
void ahead(const ProjectContents& _contents, const QColor& _color, const QVector<qreal>& _scales);
/** La carpeta en chiquito, tan ligera que se lee antes del primer cuadro: se ve al instante y la nítida se funde encima. */
QImage sketch(const QString& _path, qreal* _scale);
/**
 * La última imagen que se guardó de un proyecto, aunque ya no sea la exacta (otro tamaño de ventana, otra página
 * escrita): con ella la carpeta aparece con su textura al abrir la app, y la exacta la releva. _scale: la suya.
 */
QImage lastLook(const QString& _path, qreal* _scale);
/** Espera a que se guarde lo pendiente (pruebas). */
void waitForCache();

} // namespace FolderArt
