#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QString>
#include <QVector>

#include <functional>

class QObject;

/**
 * La memoria de toda la app (el autor, 23-dic: «que pueda durar mucho tiempo usándose sin trabarse», con 8 GB de RAM). Cada
 * quien guarda sus imágenes, pero aquí se apunta: cuánto ocupa y cómo se suelta. Así una sesión de horas no crece.
 *
 *  - Cada pocos segundos se pregunta a todos (`Want::Unused`): quien tenga algo sin usar desde hace `quietMs` lo suelta. Se
 *    vuelve a leer de la caché del disco, primero lo borroso y luego lo nítido, como la primera vez.
 *  - Si a la computadora le falta memoria (lo avisa el sistema), se suelta ya todo lo que no está a la vista (`Want::Unseen`).
 *  - Los topes de cada caché se achican en una máquina chica: `share`.
 *
 * Una caché de imágenes nueva se apunta aquí con `watch`; la prueba `longSession` da la lista de lo que ocupa cada una.
 */
namespace Memory {

/** Lo que lleva este rato sin usarse, sobra: 20 s (las pruebas lo acortan con AULA_QUIETO_MS). */
int quietMs();

enum class Want {
    Unused, //!< lo que lleva un rato sin usarse
    Unseen, //!< todo lo que no está a la vista, aunque se acabe de usar
};

/** _bytes y _release corren en el hilo de la interfaz; _release dice si soltó algo. Deja de contar cuando _owner se va. */
void watch(QObject* _owner, const QString& _name, std::function<qint64()> _bytes, std::function<bool(Want)> _release);
/** Pregunta ya a todos y devuelve al sistema lo que quede libre. */
void release(Want _want);

struct Holder {
    QString name;
    qint64 bytes = 0;
};
/** Quién ocupa cuánto, del mayor al menor. */
QVector<Holder> holders();

/** Lo que ocupa el programa, como lo dice el Monitor de Actividad. 0 si no se sabe. */
qint64 footprint();
/** La memoria de la computadora. */
qint64 machine();
/** Un tope pensado para 16 GB o más, ajustado a esta máquina: con 8 GB, la mitad. En bytes. */
qint64 share(int _megabytes);

/**
 * Imágenes que se usan de vez en cuando, por nombre: la que lleva un rato sin pedirse se suelta y se vuelve a hacer. Desde
 * cualquier hilo; hacer una no detiene a quien pide otra. Vive lo que la app (`static`).
 */
class Shelf
{
public:
    explicit Shelf(const QString& _name)
        : m_name(_name)
    {
    }
    QImage get(const QString& _key, const std::function<QImage()>& _make);

private:
    struct Kept {
        QImage image;
        QElapsedTimer used;
    };
    QString m_name;
    QMutex m_lock;
    QHash<QString, Kept> m_images;
    bool m_known = false;
};

} // namespace Memory
