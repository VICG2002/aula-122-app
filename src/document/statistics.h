#pragma once

#include "document/manuscript.h"

#include <QMap>
#include <QStringList>
#include <QVector>

/**
 * Las estadísticas del guion, como los informes de STARC: resumen, escenas, locaciones y
 * reparto. Solo cuentan; no deciden nada.
 *
 * La duración sale de la página: una página es un minuto (la regla de la industria). Para
 * eso hace falta saber dónde empieza cada párrafo en la hoja; la vista se lo da ya compuesto
 * (PageView::blockPages). Sin esa información se calcula con renglones del formato estándar,
 * que es una aproximación.
 */
namespace Statistics {

struct BlockCount {
    Manuscript::Block type;
    int paragraphs = 0;
    int words = 0;
};

/**
 * El momento del día de una escena (el autor, 22-dic). «CONTINUO», «MÁS TARDE» o un encabezado sin hora
 * siguen en el de la escena anterior. Unknown: todavía no se ha dicho ninguno.
 */
enum class Moment { Unknown, Morning, Day, Afternoon, Dusk, Night, Dawn };
inline constexpr int kMoments = 7;
/** «Mañana», «Día»… */
QString momentName(Moment _moment);
/** El que dice un texto como «NOCHE (MINI DV)»; Unknown si no dice ninguno (CONTINUO, MÁS TARDE…). */
Moment momentOf(const QString& _time);

struct Scene {
    int number = 0;
    QString heading;
    QString location;
    int page = 1;        //!< página donde empieza, desde 1
    qreal length = 0;    //!< en páginas (= minutos)
    QStringList characters; //!< los que hablan, en orden de aparición
    QStringList mentioned;  //!< los que se nombran en la acción sin hablar
    QString intro;          //!< "INT.", "EXT.", "INT./EXT." (vacío si no tiene)
    QString time;           //!< "DÍA", "NOCHE"... sin lo que va entre paréntesis
    int words = 0;
    Moment moment = Moment::Unknown; //!< el suyo o el heredado
    bool inherited = false;          //!< lo toma de la escena anterior
    QString transition;     //!< la que la separa de la escena anterior («CORTE A:»); vacía si no hay
};

struct Location {
    QString name;
    int scenes = 0;
    int firstPage = 1;
    qreal length = 0;
};

struct Character {
    QString name;
    int mentions = 0;     //!< veces que se le nombra en la acción
    int words = 0;        //!< palabras que dice
    int dialogues = 0;
    int speakingScenes = 0;
    int nonspeakingScenes = 0; //!< escenas donde se le nombra sin que hable
    int totalScenes() const { return speakingScenes + nonspeakingScenes; }
};

struct Report {
    qreal pages = 0;
    int words = 0;
    QVector<BlockCount> blocks;
    /** "DÍA", "NOCHE"... → escenas. Lo de después del último guion del encabezado. */
    QMap<QString, int> times;
    /** "INT.", "EXT.", "INT./EXT." → escenas. */
    QMap<QString, int> intros;
    QVector<Scene> scenes;
    QVector<Location> locations; //!< por número de escenas, de más a menos
    QVector<Character> characters; //!< por diálogos, de más a menos
    int speakingCharacters() const;
    int nonspeakingCharacters() const;
};

/**
 * _blockPages: dónde empieza cada párrafo, en páginas desde 0 (2.5 = a la mitad de la
 * tercera hoja), más un último valor con el final del texto. Vacío para estimarlo.
 * _knownNames: personajes de la memoria; se buscan en la acción aunque todavía no hablen.
 */
Report compute(const QVector<Manuscript::Paragraph>& _paragraphs,
               const QVector<qreal>& _blockPages = {}, const QStringList& _knownNames = {});

/** La estimación por renglones que se usa cuando no hay vista. */
QVector<qreal> estimatePages(const QVector<Manuscript::Paragraph>& _paragraphs);

int wordCount(const QString& _text);
/** "1:05" para 1.08 páginas. */
QString duration(qreal _pages);
/** Cuántos segundos dura una página (60 por omisión: una página, un minuto). */
int secondsPerPage();
void setSecondsPerPage(int _seconds);

} // namespace Statistics
