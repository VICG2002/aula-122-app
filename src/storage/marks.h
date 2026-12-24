#pragma once

#include <optional>

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QVector>

#include <functional>

/**
 * Lo subrayado con marcatextos (el autor, 22-dic). Va aparte de los documentos, en .aula/marcas.json: ni el PDF
 * ni el .md cambian. Las mismas marcas se ven en la hoja, al comparar y en el corcho, y avisan al cambiar.
 *
 * Como todo lo del proyecto: antes de escribir se vuelve a leer, lo que otro haya puesto se conserva y un
 * archivo que no se pudo leer no se pisa.
 */
struct Mark {
    QString id;
    QString color;   //!< "#rrggbb"
    int page = 0;    //!< en un PDF, la página; en un .md, el párrafo (desde 0)
    int start = 0;
    int length = 0;  //!< 0 en un PDF escaneado: no hay texto debajo, solo la banda
    QString text;    //!< lo subrayado: sirve para volver a encontrarlo si el .md cambió fuera
    QVector<QRectF> strokes; //!< en un PDF, dónde, en puntos de su página

    int end() const { return start + length; }
    bool operator==(const Mark& _other) const
    {
        return id == _other.id && color == _other.color && page == _other.page && start == _other.start
            && length == _other.length && text == _other.text && strokes == _other.strokes;
    }
};

class Marks : public QObject
{
    Q_OBJECT

public:
    static constexpr auto kFile = ".aula/marcas.json";

    /** Las del proyecto (las mismas para todas las vistas) hasta que se suelten. */
    static Marks* of(const QString& _projectPath);
    /** Guarda y suelta las del proyecto que se cierra. */
    static void drop(const QString& _projectPath);

    QVector<Mark> marks(const QString& _file) const { return m_files.value(_file); }
    /** Cambia cada vez que cambia algo de _file: para saber si una imagen con marcas quedó vieja. */
    int version(const QString& _file) const { return m_versions.value(_file); }

    /** Un paso de ⌘Z: lo que se quitó y lo que se puso. */
    struct Change {
        QString file;
        QVector<Mark> removed;
        QVector<Mark> added;
        bool isEmpty() const { return removed.isEmpty() && added.isEmpty(); }
    };
    /** El texto y las bandas de un tramo de la página (para rehacer lo que queda de una marca cortada). */
    using Shape = std::function<Mark(int _page, int _start, int _length)>;
    /**
     * Pasa el marcatextos por _stroke. Donde ya estaba de otro color, lo cambia; si todo estaba ya de ese
     * color, lo quita. Con texto, por letras; en un escaneado, por bandas.
     */
    Change paint(const QString& _file, const Mark& _stroke, const Shape& _shape);
    /** Quita una marca entera. */
    Change erase(const QString& _file, const QString& _id);

    bool canUndo(const QString& _file) const { return !m_undo.value(_file).isEmpty(); }
    bool undo(const QString& _file);
    bool redo(const QString& _file);
    /** Aplica un paso (o lo regresa). Falso si ya estaba así: se deshizo desde otra vista. */
    bool apply(const Change& _change, bool _back);

    /** Las de un .md, que llegan del documento (su ⌘Z es el del texto). Devuelve qué cambió, para el ⌘Z del corcho. */
    Change setMarks(const QString& _file, const QVector<Mark>& _marks);

    /** Escribe lo pendiente; falso si no se pudo (se sigue intentando). */
    bool save(QString* _error = nullptr);

signals:
    void changed(const QString& _file);
    void failed(const QString& _why);

private:
    explicit Marks(const QString& _projectPath);
    bool read(QHash<QString, QVector<Mark>>* _files, QJsonObject* _rest, QString* _error,
              std::optional<QByteArray>* _raw = nullptr) const;
    void touched(const QString& _file);
    void remember(const Change& _change);

    QString m_path;
    QHash<QString, QVector<Mark>> m_files;
    QHash<QString, QVector<Mark>> m_onDisk; //!< lo último que se leyó o se escribió
    QHash<QString, int> m_versions;
    QHash<QString, QVector<Change>> m_undo, m_redo;
    QSet<QString> m_dirty;
};
