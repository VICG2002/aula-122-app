#include "still.h"

#include "storage/cloud.h"
#include "theme/memory.h"
#include "theme/sketches.h"

#include <QCache>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QImageReader>
#include <QMutex>
#include <QPointer>
#include <QThreadPool>

namespace {

QMutex s_lock;
QCache<QString, QImage> s_known(Memory::share(96) / 1024); // en KB

QString keyOf(const QString& _path, const QSize& _cover)
{
    // Ver la fecha no baja el archivo: iCloud la sabe aunque no esté en la Mac.
    const QFileInfo info(_path);
    return QStringLiteral("%1|%2|%3|%4x%5").arg(_path).arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size())
        .arg(_cover.width()).arg(_cover.height());
}

QString sketchKey(const QString& _path)
{
    return QStringLiteral("imagen|") + keyOf(_path, {});
}

} // namespace

QImage Still::sketch(const QString& _path)
{
    return Sketches::find(sketchKey(_path));
}

QImage Still::ready(const QString& _path, const QSize& _cover)
{
    const QString key = keyOf(_path, _cover);
    QMutexLocker lock(&s_lock);
    const QImage* known = s_known.object(key);
    return known ? *known : QImage();
}

void Still::read(const QString& _path, const QSize& _cover, QObject* _owner, std::function<void(const QImage&)> _then)
{
    Cloud::pool()->start([_path, _cover, owner = QPointer<QObject>(_owner), then = std::move(_then)] {
        QImage image = ready(_path, _cover);
        if (image.isNull()) {
            const QString key = keyOf(_path, _cover);
            QImageReader reader(_path);
            reader.setAutoTransform(true);
            const QSize size = reader.size();
            const bool turned = reader.transformation() & QImageIOHandler::TransformationRotate90;
            const QSize target = size.scaled(turned ? _cover.transposed() : _cover, Qt::KeepAspectRatioByExpanding);
            // Se reduce al doble al leer (un JPG así sale mucho más rápido) y luego, con suavidad, a su medida.
            if (size.isValid() && size.width() > target.width() * 2) {
                reader.setScaledSize(target * 2);
            }
            image = reader.read();
            if (!image.isNull() && image.width() > _cover.width() && image.height() > _cover.height()) {
                image = image.scaled(_cover, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            }
            if (!image.isNull()) {
                Sketches::keep(sketchKey(_path), {}, image);
                QMutexLocker lock(&s_lock);
                s_known.insert(key, new QImage(image), std::max<qsizetype>(1, image.sizeInBytes() / 1024));
            }
        }
        if (then && qApp) {
            QMetaObject::invokeMethod(qApp, [owner, then, image] {
                if (owner) {
                    then(image);
                }
            }, Qt::QueuedConnection);
        }
    });
}
