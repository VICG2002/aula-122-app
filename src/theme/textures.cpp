#include "textures.h"
#include "memory.h"

#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QStandardPaths>

#include <memory>

namespace Textures {
namespace {
Memory::Shelf& shelf()
{
    static auto kept = new Memory::Shelf(QStringLiteral("texturas")); // vive lo que la app
    return *kept;
}
/** Un candado por textura: con uno solo, leer la del tapete hacía esperar a las de las carpetas. */
QMutex s_mutex;
QHash<QString, std::shared_ptr<QMutex>> s_reading;
} // namespace

QString folder()
{
    const QString forced = qEnvironmentVariable("AULA_TEXTURAS");
    if (!forced.isEmpty()) {
        return forced;
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/texturas";
}

QImage image(const QString& _name)
{
    std::shared_ptr<QMutex> reading;
    {
        QMutexLocker lock(&s_mutex);
        auto& known = s_reading[_name];
        if (!known) {
            known = std::make_shared<QMutex>();
        }
        reading = known;
    }
    QMutexLocker lock(reading.get());
    return shelf().get(_name, [&] { return QImage(folder() + "/" + _name + ".png"); });
}

int count(const QString& _prefix)
{
    int n = 0;
    while (!image(_prefix + QString::number(n)).isNull()) {
        ++n;
    }
    return n;
}

} // namespace Textures
