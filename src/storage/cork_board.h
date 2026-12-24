#pragma once

#include "project_folder.h"

#include <QColor>
#include <QRectF>
#include <QString>
#include <QVector>

/**
 * El corcho de un proyecto: post-its, fichas y fotos clavados en un tablero, unidos con hilos.
 * Vive en «.aula/corcho.json» (como los demás metadatos, fuera de los .md); las fotos se copian a
 * «corcho/» dentro del proyecto, para que se vean también en Obsidian. El original nunca se toca.
 *
 * Reglas del guardado, las mismas del texto:
 *  - Se escribe de un golpe (QSaveFile).
 *  - Antes de escribir se vuelve a leer el disco: si otro programa lo cambió, no se pisa; lo de
 *    aquí va a «.aula/corcho (conflicto <fecha>).json» y se avisa.
 *  - Un archivo que no se puede leer no es un corcho vacío: no se escribe encima. Si se daña mientras el
 *    corcho está abierto, se guarda lo de aquí y el dañado queda en «.aula/corcho (dañado <fecha>).json».
 *  - Lo que se quita del corcho se anota en «_papelera/corcho.jsonl» (nunca se pierde).
 */
class CorkBoard
{
public:
    /** Page: una hoja de un documento del proyecto (tamaño carta), que se ve y se edita ahí. */
    /** Credential: la credencial de un personaje de la memoria (`editor/credential`); se pinta de su ficha. */
    /** Pin: una chincheta suelta, clavada en el corcho sin papel, para tender hilos (el autor, 23-dic). */
    enum class Kind { PostIt, Card, Photo, Page, Credential, Pin };
    /** Dónde va el texto de un post-it o una ficha. */
    enum class HAlign { Left, Center, Right };
    enum class VAlign { Top, Middle, Bottom };
    /** Un tramo con negrita, itálica o subrayado (Manuscript::Style) dentro del texto. */
    struct Span {
        int start = 0;
        int length = 0;
        int style = 0;
        bool operator==(const Span& _other) const
        {
            return start == _other.start && length == _other.length && style == _other.style;
        }
    };
    /** Cómo va rayada una ficha. */
    enum class Ruling { Blank, Grid, Lines };
    /** Con qué va clavado: chincheta de bola, tachuela plana, alfiler de mapa o un trozo de cinta. */
    enum class PinStyle { Ball, Tack, MapPin, Tape };

    struct Item {
        QString id;
        Kind kind = Kind::PostIt;
        QRectF rect; //!< en unidades del corcho (1 unidad = 1 punto con zoom 100 %)
        QColor color;
        Ruling ruling = Ruling::Blank;
        QString text;
        /** La foto, relativa al proyecto (corcho/…); en una hoja, su documento; en una credencial, su ficha. */
        QString file;
        QColor pin; //!< el color de su chincheta; inválido = el de inicio
        PinStyle pinStyle = PinStyle::Ball;
        int page = 0; //!< la hoja: qué página del documento se ve (0 = la primera)
        /** La foto: qué parte de la imagen se ve (0 a 1). Vacío = llena el marco desde el centro. */
        QRectF crop;
        QVector<Span> spans; //!< el énfasis del texto
        QString font; //!< vacío = la de su tipo
        qreal fontSize = 0; //!< en unidades del corcho; 0 = la de su tipo
        HAlign align = HAlign::Left;
        VAlign valign = VAlign::Top;
        /** La foto lleva abajo un espacio blanco para escribir, como una polaroid. */
        bool caption = false;
        /**
         * La foto de un video (el autor, 23-dic): su dirección. Se abre con un clic en lo escrito abajo, que es su nombre; sin
         * nada escrito es una foto como las demás. La miniatura es `file`, vacío mientras no se haya podido bajar.
         */
        QString link;
        QString layout; //!< la plantilla de la credencial (vacío = la de inicio)
        /** Conjunto de fichas (el autor, 22-dic): van numeradas y comparten color; cada una con su rayado. */
        QString deck; //!< el conjunto (vacío = ficha suelta)
        int order = 0; //!< su lugar en el conjunto, desde 1
        bool continued = false; //!< nació de lo que ya no cabía en la anterior: lo que siga desbordándose entra aquí
        bool operator==(const Item& _other) const;
    };
    struct Thread {
        QString from, to;
        QColor color;
        bool operator==(const Thread& _other) const;
    };

    QVector<Item> items; //!< de atrás hacia adelante
    QVector<Thread> threads;

    bool isEmpty() const;
    bool operator==(const CorkBoard& _other) const;
    bool operator!=(const CorkBoard& _other) const { return !(*this == _other); }

    QByteArray toJson() const;
    /** false si _json no es un corcho (y entonces no se toca nada). Vacío = corcho vacío. */
    static bool fromJson(const QByteArray& _json, CorkBoard* _board, QString* _error = nullptr);

    static constexpr auto kFile = ".aula/corcho.json";
    static constexpr auto kPhotosFolder = "corcho";

    static QString newId();
    /** Los colores pastel de los post-its y los de las fichas (el primero es el de inicio). */
    static QVector<QPair<QColor, QString>> postItColors();
    static QVector<QPair<QColor, QString>> cardColors();
    static QVector<QPair<QColor, QString>> threadColors();
    static QVector<QPair<QColor, QString>> pinColors();
    static QVector<QPair<PinStyle, QString>> pinStyles();
    static QString pinStyleName(PinStyle _style); //!< en el JSON
    static PinStyle pinStyleFromName(const QString& _name);
    /** Tamaños de inicio, en unidades del corcho. */
    static QSizeF defaultSize(Kind _kind);

    /**
     * Las medidas son las de los objetos de verdad (el autor, 20-dic): el post-it de 3×3 pulgadas
     * mide 200 unidades, así que una pulgada son 200/3. Ficha de 5×3, foto del tamaño de una
     * ficha (su lado largo, 5"), hoja carta de 8½×11.
     */
    static constexpr qreal kUnitsPerInch = 200.0 / 3.0;
    static constexpr qreal inches(qreal _inches) { return _inches * kUnitsPerInch; }
    /** Los tamaños de verdad que se ofrecen para cada tipo (en pulgadas, ancho × alto). */
    static QVector<QPair<QSizeF, QString>> sizePresets(Kind _kind);
};

/**
 * El corcho en disco de un proyecto: leer, guardar sin pisar cambios de fuera y copiar fotos.
 */
class CorkFile
{
public:
    enum class Saved { Nothing, Written, Aside, Failed };

    /** Lee el corcho. Sin archivo: corcho vacío. false (y nada cambia) si no se pudo leer. */
    bool open(const ProjectFolder& _project, CorkBoard* _board, QString* _error = nullptr);
    void close();
    bool isOpen() const;
    QString path() const;

    /**
     * Guarda _board. Si el disco cambió desde la última lectura, no lo pisa: escribe lo de aquí en
     * una copia de conflicto (devuelve Aside y _theirs, si se pide, trae lo del disco).
     */
    Saved save(const CorkBoard& _board, QString* _error = nullptr, CorkBoard* _theirs = nullptr);
    /** ¿El archivo cambió fuera desde lo último que se leyó o escribió? Con true, _board lo trae. */
    bool changedOnDisk(CorkBoard* _board = nullptr) const;
    /** Se tomó lo del disco. */
    void accept();
    /** La copia de conflicto más reciente (vacío si no hubo). */
    QString asidePath() const;

    /** Copia la imagen a corcho/ del proyecto. Devuelve la ruta relativa, o vacío si falló. */
    QString addPhoto(const QString& _source, QString* _error = nullptr) const;
    /** Guarda una imagen (pegada) en corcho/. */
    QString addPhoto(const QImage& _image, QString* _error = nullptr) const;
    /** Guarda una imagen que ya viene en su formato (la miniatura de un video). */
    QString addPhoto(const QByteArray& _data, const QString& _name, QString* _error = nullptr) const;
    QString absolute(const QString& _relative) const;
    /** Anota lo que se quitó en _papelera/corcho.jsonl. */
    void trash(const QVector<CorkBoard::Item>& _items) const;
    /** Anota un hilo quitado (se soltó en el corcho vacío). */
    void trashThread(const CorkBoard::Thread& _thread) const;

private:
    QString uniquePhotoPath(const QString& _name) const;
    ProjectFolder m_project;
    mutable QByteArray m_seen; //!< lo que leyó changedOnDisk: es lo que accept da por visto
    QByteArray m_onDisk; //!< lo último que se leyó o escribió (vacío: no había archivo)
    bool m_open = false;
    QString m_aside;
};
