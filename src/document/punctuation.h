#pragma once

#include "document/spelling.h"

/**
 * La puntuación del español revisada con reglas fijas (nada de modelos): lo que se puede
 * afirmar sin entender la frase. Cada hallazgo dice qué pasa y, cuando el arreglo es seguro,
 * trae el texto que lo corrige. Se subraya en azul, como en Word.
 *
 * Reglas:
 *  - espacios de más entre palabras;
 *  - espacio antes de , . ; : ? ! ) y después de ¿ ¡ (;
 *  - falta de espacio después de , ; : ? ! y del punto entre palabras;
 *  - falta de espacio antes de ¿ ¡ (;
 *  - signos dobles (,, ;; ..) y más de tres puntos;
 *  - «?.» y «!.» (el signo de cierre ya cierra la oración);
 *  - ¿ sin ? y ? sin ¿ (lo mismo con ¡ !), dentro de cada oración;
 *  - paréntesis, comillas latinas e inglesas sin pareja;
 *  - minúscula después de punto (salvo abreviaturas) y al empezar el párrafo;
 *  - palabra repetida («el el»);
 *  - coma delante de «pero» y después de conectores al empezar la oración («Sin embargo,»).
 */
namespace Punctuation {

struct Options {
    /** El párrafo empieza oración (acción, diálogo, prosa). Las acotaciones, no. */
    bool sentenceStart = true;
    /** Avisar de palabras repetidas. En el diálogo no: ahí se repite a propósito
     *  («luego luego», «no no»). */
    bool repeatedWords = true;
};

QVector<TextIssue> check(const QString& _text, const Options& _options = {});

} // namespace Punctuation
