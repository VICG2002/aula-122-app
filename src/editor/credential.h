#pragma once

#include <QStringList>
#include <QColor>
#include <QImage>
#include <QPair>
#include <QRectF>
#include <QString>
#include <QVector>

class ProjectFolder;

/**
 * La credencial de un personaje: su ficha de la memoria vista como una identificación (el autor, 21-dic). Se
 * acomoda como una credencial de elector, pero es de Aula y lo dice arriba («Registro de personajes»): sin escudos, sin nombres de
 * instituciones y sin ningún elemento de seguridad de las de verdad.
 *
 * Hay una lista de plantillas (`layouts`): la idea es que cada proyecto pueda tener las suyas. Quien
 * agregue una pone su nombre ahí y su dibujo en `render`; el corcho guarda la de cada credencial.
 *
 * Los materiales (el autor, 22-dic): papel con fibras, tinta con poro en lo impreso y de pluma en la firma, la
 * foto impresa en la tarjeta (tonos apagados y grano) y encima el plastificado, con su reflejo, sus rayones y
 * la orilla sellada. Las texturas son las de `Textures`; sin ellas, de código.
 *
 * No escribe nada: todo sale de la ficha (`personajes/X.md`) y de su foto.
 */
namespace Credential {

/** De alto por ancho, y el radio de las esquinas por ancho: 85,6 × 54 mm con 3,2 mm. */
constexpr qreal kRatio = 2.125 / 3.37;
constexpr qreal kCorner = 0.037;

struct Data {
    QString name;
    QString address;
    QString birth;
    QString birthPlace;
    QString gender;
    QString age;
    QString job;
    QString role;
    QString project;
    QString photoPath;
    QString country = QStringLiteral("Estados Unidos Mexicanos"); //!< la franja de abajo (el autor, 22-dic)
    QString signature; //!< vacía, el nombre
    bool operator==(const Data& _o) const
    {
        const auto all = [](const Data& _d) {
            return QStringList { _d.name, _d.address, _d.birth, _d.birthPlace, _d.gender, _d.age, _d.job, _d.role, _d.project, _d.photoPath, _d.country, _d.signature };
        };
        return all(*this) == all(_o);
    }
};

/**
 * Lo que dice la credencial, en su orden: de qué campo de la ficha sale, cómo se llama en ella y dónde va (de 0 a 1). La ficha
 * los junta en su sección «Credencial» (el autor, 22-dic: «se deberían de poder llenar»), así que **un dato nuevo de la
 * credencial se agrega aquí** y ya tiene dónde escribirse.
 */
struct Field {
    QString key;
    QString label;
    QRectF area;
};
QVector<Field> fields(const QString& _layout = {});

/** Las plantillas: clave (la que se guarda) y nombre. La primera, con clave vacía, es la de inicio. */
QVector<QPair<QString, QString>> layouts();

/** Los datos de una ficha del proyecto (con lo que diga _markdown, si se da: lo que aún no se guarda). */
Data of(const ProjectFolder& _project, const QString& _file);
Data of(const ProjectFolder& _project, const QString& _file, const QString& _markdown);
/** Cambia si cambian la ficha o su foto. */
QString stamp(const ProjectFolder& _project, const QString& _file);

/** La credencial, de _width píxeles de ancho, con las esquinas transparentes. */
QImage render(const Data& _data, int _width, const QString& _layout = {});
/** Lee en otro hilo las fotos de los personajes: la ficha abre sin esperarlas. */
void warm(const QStringList& _photos);
/**
 * La última que se pintó de esa ficha, chica (`kSketchWidth`), guardada en la caché de la Mac: se ve borrosa desde el primer
 * cuadro mientras se pinta la nítida. En _stamp, cómo estaba la ficha entonces. Nula si nunca se ha pintado.
 */
QImage sketch(const ProjectFolder& _project, const QString& _file, const QString& _layout, QString* _stamp = nullptr);
/** La nítida de ese ancho que se guardó, si la ficha sigue igual; `loadKept` la adelanta. Las dos, en otro hilo. */
QImage kept(const ProjectFolder& _project, const QString& _file, const QString& _layout, int _width, const QString& _stamp);
qint64 loadKept(const ProjectFolder& _project, const QString& _file, const QString& _layout, int _width);
/** Guarda la que se acaba de pintar, nítida y como boceto. */
void keep(const QImage& _card, const ProjectFolder& _project, const QString& _file, const QString& _layout, const QString& _stamp);
constexpr int kSketchWidth = 256;
/** Su color liso, para verla de lejos. */
QColor paper(const QString& _layout = {});
/** Dónde va la foto, de 0 a 1 del ancho y del alto. */
QRectF photoArea(const QString& _layout = {});

} // namespace Credential
