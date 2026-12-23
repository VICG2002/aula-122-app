#pragma once

#include "document/ficha.h"
#include "storage/project_folder.h"

/**
 * Ordenar la memoria con reglas, sin IA: lo que STARC deja al detectar personajes y locaciones
 * solo (duplicados por un acento o un guion, nombres sin letras, fichas que ningún guion usa).
 *
 * 1. Las fichas con el mismo nombre (ProjectFolder::nameKey: "ROLAN" = "ROLÁN",
 *    "MORELOS -PASILLOS" = "MORELOS - PASILLOS") se juntan en una. Se queda la que tiene datos;
 *    luego la que más aparece en el guion vigente; luego la escrita con acentos y espacios.
 *    Lo que traía la otra se le suma (un campo distinto va como sección propia).
 * 2. Una ficha vacía que no aparece en ninguna versión de ningún guion, o cuyo nombre no tiene
 *    letras ("-"), sale.
 *
 * Nada se borra: lo que sale va a la carpeta _papelera del proyecto. Una ficha con datos
 * nunca sale.
 */
namespace MemoryTidy {

struct Merge {
    QString keep;           //!< archivo que se queda ("personajes/ROLÁN.md")
    QStringList others;     //!< los que se le juntan
};

struct Plan {
    QVector<Merge> merges;
    QStringList discards;   //!< archivos que van a la papelera
    bool isEmpty() const { return merges.isEmpty() && discards.isEmpty(); }
};

/** ¿La ficha dice algo, o es un nombre nada más? */
bool hasData(const Ficha::Data& _data);

Plan plan(const ProjectFolder& _project);
/** Lo que hará el plan, en renglones para mostrarlo antes de aplicarlo. */
QStringList describe(const Plan& _plan);
/** Aplica el plan. Devuelve false (y llena _error) en el primer fallo. */
bool apply(const ProjectFolder& _project, const Plan& _plan, QString* _error = nullptr);

} // namespace MemoryTidy
