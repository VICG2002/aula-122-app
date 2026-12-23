#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

class QThreadPool;

/**
 * Los proyectos viven en iCloud, y con el disco lleno macOS deja allá los archivos que no se han usado: siguen en la
 * carpeta, con su tamaño y su fecha, pero leerlos detiene a quien los lee hasta que bajan. El 22-dic eso congeló la
 * app 34 segundos. Regla: antes de abrir un proyecto se baja lo suyo, y nunca en el hilo de la interfaz.
 */
namespace Cloud {

/** ¿El archivo está solo en iCloud? Preguntarlo no lo baja. */
bool isMissing(const QString& _file);

/** Lo que la interfaz lee de un proyecto y no está en la Mac: todo menos las fotos del corcho y la papelera. */
QStringList missing(const QString& _projectDir);

/** Una bajada en curso; al soltarla con cancel(), lo que falta ya no se pide y no se avisa nada. */
class Fetch : public QObject
{
public:
    using QObject::QObject;
    std::function<void(int _ready, int _total)> progress;
    /** _failed: los que no se pudieron bajar (sin internet, por ejemplo). */
    std::function<void(const QStringList& _failed)> done;
    void cancel();

private:
    friend Fetch* fetch(const QString&, QObject*);
    void begin(const QStringList& _files);
    void finish();
    std::shared_ptr<std::atomic_bool> m_stopped = std::make_shared<std::atomic_bool>(false);
    QStringList m_failed;
    int m_ready = 0;
    int m_total = 0;
};

/** Baja lo que falte del proyecto, varios a la vez y en otros hilos. Avisa en el hilo de _parent y se borra solo. */
Fetch* fetch(const QString& _projectDir, QObject* _parent);

/** Hilos para leer carpetas que pueden estar en iCloud: si se quedan esperando, no detienen a los de dibujar. */
QThreadPool* pool();

/** Para las pruebas: quién dice que falta y cómo se baja. Vacías, lo de verdad. */
void pretend(const std::function<bool(const QString&)>& _missing, const std::function<bool(const QString&)>& _read);

} // namespace Cloud
