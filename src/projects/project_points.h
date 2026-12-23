#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

/**
 * Los puntos de un proyecto (el autor, 23-dic): valen el trabajo, no las copias. Reglas fijas:
 *
 *  - Lo escrito se paga por lo que tiene de nuevo contra todo lo anterior del proyecto, en escalones de 5 %. Guion, 50 la
 *    hoja (cambiarlo entero da 3000, desde 60 hojas); prosa, 75; poema, 200: un
 *    poemario de 60 hojas llega al nivel 6, como una película (el autor, 23-dic). La hoja se mide en letras: ni la tipografía ni los
 *    márgenes dan puntos.
 *  - Documento con texto propio, 50; personaje con datos, 15; locación, 10; papel del corcho, 3; hilo, 1; PDF, 10.
 *    Vacíos y repetidos no cuentan. El corcho no pasa de la quinta parte del total (500 siempre se permiten, para quien empieza ahí).
 *  - Tiempo: 60 por hora escribiendo, 15 pensando, hasta 8 horas al día entre todos los proyectos. Lo escrito
 *    ocupa primero la jornada; lo pensado, lo que sobre.
 */
struct ProjectPoints {
    int script = 0;
    int prose = 0; //!< novela, ensayo, tratamiento, sinopsis
    int poem = 0;
    int documents = 0;
    int characters = 0;
    int locations = 0;
    int cork = 0;
    int pdfs = 0;
    int time = 0;

    int total() const { return script + prose + poem + documents + characters + locations + cork + pdfs + time; }
    /** De qué salen, en renglones («Guion: 8 550»); solo lo que tiene algo. */
    QStringList breakdown() const;
    bool operator==(const ProjectPoints&) const = default;

    /**
     * Lee el proyecto; nunca en el hilo de la interfaz. Lo escrito y las fichas se vuelven a leer solo si cambiaron, y lo que está
     * solo en iCloud no se baja: vale lo último que se supo. _all: los demás proyectos, para el tope diario.
     */
    static ProjectPoints read(const QString& _path, const QStringList& _all = {});

    static constexpr int kStep = 5; //!< los escalones del cambio, en %
    static constexpr int kDailySeconds = 8 * 3600;
    static constexpr int kFreeCork = 500;
};
