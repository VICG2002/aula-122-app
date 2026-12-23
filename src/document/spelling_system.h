#pragma once

#include <QString>
#include <QStringList>

/**
 * El corrector de macOS (el de Pages, Notas y Mail), como segunda opinión: una palabra que
 * Hunspell no conoce pero macOS sí, está bien escrita. Su diccionario de español es más
 * grande y además conoce las palabras que se le enseñaron en cualquier app de la Mac.
 */
namespace SystemSpelling {
bool isAvailable(const QString& _language);
bool accepts(const QString& _word, const QString& _language);
/** Lo que macOS propone para una palabra mal escrita, lo más probable primero. */
QStringList guesses(const QString& _word, const QString& _language);

} // namespace SystemSpelling
