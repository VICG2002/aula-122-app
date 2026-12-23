#include "cork_photos.h"
#include "theme/turns.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

namespace CorkPhotos {

namespace {

constexpr int kSteps[] = { 2048, 1024, 512, 256, 128, 64 };
constexpr qint64 kMost = 600 * 1024 * 1024; // entre todas

Turns::Line& quiet()
{
    static auto line = new Turns::Line(Turns::Turn::Quiet, 1); // vive lo que la app
    return *line;
}

QString fileOf(const QString& _place, int _step)
{
    return QStringLiteral("%1-%2.jpg").arg(_place).arg(_step);
}

QImage read(const QString& _file, QSize* _shown)
{
    QImageReader reader(_file);
    const QString size = reader.canRead() ? reader.text(QStringLiteral("original")) : QString();
    if (!size.contains('x')) {
        return {};
    }
    *_shown = QSize(size.section('x', 0, 0).toInt(), size.section('x', 1, 1).toInt());
    return _shown->isEmpty() ? QImage() : reader.read();
}

void write(const QString& _file, QImage _image, const QSize& _shown)
{
    _image.setText(QStringLiteral("original"), QStringLiteral("%1x%2").arg(_shown.width()).arg(_shown.height()));
    QSaveFile out(_file);
    if (out.open(QIODevice::WriteOnly) && _image.save(&out, "JPG", 90)) {
        out.commit();
    }
}

} // namespace

QString place(const QString& _path)
{
    const QFileInfo info(_path);
    return QStringLiteral("%1/corcho/%2")
        .arg(QStandardPaths::writableLocation(QStandardPaths::CacheLocation),
             QString::fromLatin1(QCryptographicHash::hash((info.absoluteFilePath() + QString::number(info.size())
                                                           + info.lastModified().toString(Qt::ISODateWithMs)).toUtf8(),
                                                          QCryptographicHash::Md5).toHex()));
}

QImage cached(const QString& _place, int _step, QSize* _shown)
{
    if (const QImage exact = read(fileOf(_place, _step), _shown); !exact.isNull()) {
        return exact;
    }
    for (int i = int(std::size(kSteps)) - 1; i >= 0; --i) { // el más chico que alcance
        if (kSteps[i] > _step) {
            if (const QImage bigger = read(fileOf(_place, kSteps[i]), _shown); !bigger.isNull()) {
                return bigger.scaledToWidth(_step, Qt::SmoothTransformation);
            }
        }
    }
    return {};
}

QImage original(const QString& _path, int _step, QSize* _shown)
{
    QImageReader reader(_path);
    reader.setAutoTransform(true);
    const QSize source = reader.size();
    if (!source.isValid()) {
        return {};
    }
    const bool rotated = reader.transformation() & QImageIOHandler::TransformationRotate90;
    *_shown = rotated ? source.transposed() : source;
    const int width = qMin(_step, _shown->width());
    const QSize target(width, qMax(1, qRound(qreal(width) * _shown->height() / _shown->width())));
    reader.setScaledSize(rotated ? target.transposed() : target);
    return reader.read();
}

void keep(const QImage& _image, const QString& _place, int _step, const QSize& _shown)
{
    if (!_image.isNull() && !_image.hasAlphaChannel() && _shown.width() > _step * 1.5) {
        QDir().mkpath(QFileInfo(_place).absolutePath());
        write(fileOf(_place, _step), _image, _shown);
    }
}

void keepAllSizes(const QString& _path, const QString& _place)
{
    quiet().start([_path, _place] {
        // Solo lo que de verdad reduce: una foto chica se lee igual de rápido del original.
        QImageReader head(_path);
        const QSize source = head.size();
        const bool rotated = head.transformation() & QImageIOHandler::TransformationRotate90;
        const int width = rotated ? source.height() : source.width();
        int largest = 0;
        for (int step : kSteps) {
            if (width > step * 1.5) {
                largest = step;
                break;
            }
        }
        const bool complete = std::all_of(std::begin(kSteps), std::end(kSteps),
                                          [&](int _s) { return _s > largest || QFileInfo::exists(fileOf(_place, _s)); });
        if (complete) {
            return;
        }
        QSize shown;
        QImage image = original(_path, largest, &shown);
        if (image.isNull() || image.hasAlphaChannel()) {
            return;
        }
        QDir().mkpath(QFileInfo(_place).absolutePath());
        for (int step : kSteps) {
            if (step <= largest) {
                if (step < image.width()) {
                    image = image.scaledToWidth(step, Qt::SmoothTransformation);
                }
                write(fileOf(_place, step), image, shown);
            }
        }
        // Una vez por sesión: si entre todas pasan del tope, se van las más viejas (se rehacen solas).
        static bool checked = false;
        if (!std::exchange(checked, true)) {
            qint64 total = 0;
            for (const auto& one : QDir(QFileInfo(_place).absolutePath()).entryInfoList({ QStringLiteral("*.jpg") }, QDir::Files, QDir::Time)) {
                total += one.size();
                if (total > kMost) {
                    QFile::remove(one.filePath());
                }
            }
        }
    });
}

void waitForCache()
{
    quiet().waitForDone(60000);
}

} // namespace CorkPhotos
