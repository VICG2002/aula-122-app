#include "sketches.h"
#include "memory.h"
#include "turns.h"

#include <QBuffer>
#include <QCache>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <atomic>

namespace Sketches {
namespace {

/** Si cambia cómo se guardan, sube: los de antes no se leen. */
constexpr int kVersion = 1;

struct Known {
    QImage look;
    QString stamp;
};

/** Los bocetos y las enteras: lo mismo, con otro lugar y otro tope. */
struct Store {
    const char* folder;
    const char* suffix;
    qint64 mostOnDisk;
    QCache<QString, Known> known; // en KB
    std::atomic<int> kept { 0 };
    Store(const char* _folder, const char* _suffix, int _memoryMb, int _diskMb)
        : folder(_folder)
        , suffix(_suffix)
        , mostOnDisk(qint64(_diskMb) * 1024 * 1024)
        , known(Memory::share(_memoryMb) / 1024)
    {
    }
};

QMutex s_lock;
Store s_sketches("bocetos", ".boceto", 32, 64);
Store s_wholes("enteras", ".entera", 96, 400);

/** De uno en uno y al final: comprimir no le quita cuadros a la pantalla. */
Turns::Line& quiet()
{
    static auto line = new Turns::Line(Turns::Turn::Quiet, 1); // vive lo que la app
    return *line;
}

QString folder(const Store& _store)
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + '/' + QString::fromLatin1(_store.folder);
}

QString place(const Store& _store, const QString& _key)
{
    return folder(_store) + '/' + QString::fromLatin1(QCryptographicHash::hash(_key.toUtf8(), QCryptographicHash::Md5).toHex())
        + QString::fromLatin1(_store.suffix);
}

void remember(Store& _store, const QString& _key, const QImage& _look, const QString& _stamp)
{
    QMutexLocker lock(&s_lock);
    _store.known.insert(_key, new Known { _look, _stamp }, std::max<qsizetype>(1, _look.sizeInBytes() / 1024));
}

Known read(const Store& _store, const QString& _key)
{
    QFile file(place(_store, _key));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QDataStream in(&file);
    int version = 0;
    Known known;
    QByteArray data;
    in >> version;
    if (version != kVersion) {
        return {};
    }
    in >> known.stamp >> data;
    known.look = in.status() == QDataStream::Ok ? unpack(data) : QImage();
    return known;
}

/** Pasado el tope se van los más viejos. */
void trim(const Store& _store)
{
    qint64 total = 0;
    for (const auto& one : QDir(folder(_store)).entryInfoList({ '*' + QString::fromLatin1(_store.suffix) }, QDir::Files, QDir::Time)) {
        total += one.size();
        if (total > _store.mostOnDisk) {
            QFile::remove(one.filePath());
        }
    }
}

Known known(Store& _store, const QString& _key)
{
    {
        QMutexLocker lock(&s_lock);
        if (const Known* one = _store.known.object(_key)) {
            return *one;
        }
    }
    const Known one = read(_store, _key);
    // Lo que no hay también se recuerda: si no, un corcho sin bocetos volvería a buscarlos en cada cuadro.
    remember(_store, _key, one.look, one.stamp);
    return one;
}

void write(Store& _store, const QString& _key, const QString& _stamp, const QImage& _look, int _quality)
{
    const QByteArray data = pack(_look, _quality);
    QDir().mkpath(folder(_store));
    QSaveFile out(place(_store, _key));
    if (data.isEmpty() || !out.open(QIODevice::WriteOnly)) {
        return; // sin caché se dibuja otra vez, nada más
    }
    QDataStream stream(&out);
    stream << kVersion << _stamp << data;
    if (stream.status() == QDataStream::Ok) {
        out.commit();
    }
    if (_store.kept++ % 64 == 0) {
        trim(_store);
    }
}

} // namespace

QImage find(const QString& _key, QString* _stamp)
{
    const Known one = known(s_sketches, _key);
    if (_stamp) {
        *_stamp = one.stamp;
    }
    return one.look;
}

QImage whole(const QString& _key, const QString& _stamp)
{
    const Known one = known(s_wholes, _key);
    return one.stamp == _stamp ? one.look : QImage();
}

qint64 loadWhole(const QString& _key)
{
    return known(s_wholes, _key).look.sizeInBytes();
}

void keepWhole(const QString& _key, const QString& _stamp, const QImage& _look)
{
    if (_look.isNull()) {
        return;
    }
    remember(s_wholes, _key, _look, _stamp); // desde ya: guardar en disco espera a que la pantalla esté quieta
    quiet().start([_key, _stamp, _look] { write(s_wholes, _key, _stamp, _look, 95); });
}

void load(const QStringList& _keys)
{
    Turns::line(Turns::Turn::Seen).start([_keys] {
        for (const auto& key : _keys) {
            find(key);
        }
    });
}

void keep(const QString& _key, const QString& _stamp, const QImage& _look, int _width)
{
    if (_look.isNull() || _look.width() < _width / 2) {
        return; // más chico que un boceto: el que haya sirve más
    }
    quiet().start([_key, _stamp, _look, _width] {
        QString known;
        if (const QImage now = find(_key, &known); !now.isNull() && known == _stamp && now.width() >= std::min(_width, _look.width())) {
            return;
        }
        QImage small = _look.width() > _width ? _look.scaledToWidth(_width, Qt::SmoothTransformation) : _look;
        small = small.convertToFormat(small.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32);
        remember(s_sketches, _key, small, _stamp);
        write(s_sketches, _key, _stamp, small, 86);
    });
}

QByteArray pack(const QImage& _look, int _quality)
{
    const QImage look = _look.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage color(look.constBits(), look.width(), look.height(), look.bytesPerLine(), QImage::Format_RGB32);
    QByteArray colorData;
    QByteArray alphaData;
    QBuffer colorOut(&colorData);
    if (!color.save(&colorOut, "JPG", _quality)) {
        return {};
    }
    if (_look.hasAlphaChannel()) {
        QImage alpha = look.convertToFormat(QImage::Format_Alpha8);
        alpha.reinterpretAsFormat(QImage::Format_Grayscale8);
        QBuffer alphaOut(&alphaData);
        if (!alpha.save(&alphaOut, "PNG", 40)) {
            return {};
        }
    }
    QByteArray all;
    QDataStream out(&all, QIODevice::WriteOnly);
    out << colorData << alphaData;
    return all;
}

QImage unpack(const QByteArray& _data)
{
    QDataStream in(_data);
    QByteArray colorData;
    QByteArray alphaData;
    in >> colorData >> alphaData;
    if (in.status() != QDataStream::Ok) {
        return {};
    }
    QImage look = QImage::fromData(colorData, "JPG").convertToFormat(QImage::Format_RGB32);
    if (alphaData.isEmpty()) {
        return look; // opaca
    }
    const QImage alpha = QImage::fromData(alphaData, "PNG").convertToFormat(QImage::Format_Grayscale8);
    if (look.isNull() || look.size() != alpha.size()) {
        return {};
    }
    look.reinterpretAsFormat(QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < look.height(); ++y) {
        auto line = reinterpret_cast<QRgb*>(look.scanLine(y));
        const uchar* clear = alpha.constScanLine(y);
        for (int x = 0; x < look.width(); ++x) {
            const int a = clear[x]; // con la transparencia ya multiplicada, ningún color la pasa
            line[x] = qRgba(std::min(qRed(line[x]), a), std::min(qGreen(line[x]), a), std::min(qBlue(line[x]), a), a);
        }
    }
    return look;
}

void waitForDone()
{
    quiet().waitForDone(5000);
}

void forgetMemory()
{
    waitForDone();
    QMutexLocker lock(&s_lock);
    s_sketches.known.clear();
    s_wholes.known.clear();
}

void clear()
{
    forgetMemory();
    for (const Store* store : { &s_sketches, &s_wholes }) {
        QDir(folder(*store)).removeRecursively();
    }
}

} // namespace Sketches
