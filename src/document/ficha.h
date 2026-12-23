#pragma once

#include <QMap>
#include <QString>
#include <QVector>

/**
 * Las fichas de la memoria (personajes y locaciones) con la plantilla de STARC: los mismos
 * campos y secciones que su vista de personaje y de locación (CharacterModel y LocationModel en
 * el fork), en español.
 *
 * Una ficha es un .md legible en Obsidian:
 *
 *   ---
 *   rol: principal
 *   edad: 18
 *   genero: masculino
 *   ---
 *   # ROLÁN
 *
 *   ## Descripción en una frase
 *   Un chico de 18 años que vive en su cabeza...
 *
 *   ## Nombre real
 *   Rolán Rangel
 *
 * Los campos cortos de arriba van en el frontmatter; los de texto, como secciones "## Campo".
 * Lo que no es de la plantilla (otras claves, secciones propias, texto antes de la primera
 * sección) se conserva tal cual al guardar. Un campo vacío no se escribe.
 */
namespace Ficha {

enum class Type { Character, Location };

struct Field {
    QString key;   //!< clave estable (la de STARC, en español): "descripcion_breve"
    QString label; //!< como se ve y como va en la sección: "Descripción en una frase"
    bool inFrontmatter = false;
    bool multiline = true;
};

struct Section {
    QString title;
    QVector<Field> fields;
};

/** La plantilla, en el orden de STARC. La primera sección es la información básica. */
QVector<Section> sections(Type _type);
/** Opciones de los campos de lista (rol, género); vacía si el campo es libre. */
QStringList options(Type _type, const QString& _key);

struct Data {
    QMap<QString, QString> values;              //!< clave → texto
    QString preamble;                           //!< texto entre el título y la primera sección
    QVector<QPair<QString, QString>> extra;     //!< secciones que no son de la plantilla
};

Data parse(Type _type, const QString& _markdown);
/**
 * Escribe la ficha. _original es el .md de antes: de él se conservan las claves del frontmatter
 * que no son de la plantilla.
 */
QString write(Type _type, const QString& _name, const Data& _data, const QString& _original = {});

} // namespace Ficha
