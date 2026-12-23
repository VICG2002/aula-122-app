#include "credential.h"

#include "document/ficha.h"
#include "storage/project_folder.h"
#include "theme/memory.h"
#include "theme/ink_wear.h"
#include "theme/sketches.h"
#include "theme/textures.h"

#include "storage/cloud.h"

#include <QMutex>
#include <QThreadPool>
#include <QCache>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QObject>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QtMath>

#include <algorithm>

namespace {

// Se dibuja en una hoja de 1000 de ancho.
constexpr qreal kWide = 1000;
constexpr qreal kHigh = kWide * Credential::kRatio;
const QRectF kPhoto(46, 152, 244, 312);
const QColor kInk(38, 36, 44);
const QColor kLabel(150, 40, 84);

QFont face(qreal _size, bool _bold = false, qreal _spacing = 0)
{
    QFont font(QStringLiteral("Helvetica Neue"));
    font.setPixelSize(std::max(1, qRound(_size)));
    font.setBold(_bold);
    font.setLetterSpacing(QFont::AbsoluteSpacing, _spacing);
    font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}

QString oneLine(const QString& _text)
{
    return _text.simplified();
}

/** La foto, reducida y guardada: la misma se pide al ver la ficha, al levantarla y en el corcho. */
QImage photoAt(const QString& _path)
{
    if (_path.isEmpty()) {
        return {};
    }
    static auto photos = new Memory::Shelf(QStringLiteral("fotos de credenciales")); // también desde otro hilo (`warm`)
    const QString key = _path + '|' + QString::number(QFileInfo(_path).lastModified().toMSecsSinceEpoch());
    return photos->get(key, [&] {
    QImageReader reader(_path);
    reader.setAutoTransform(true);
    if (const QSize size = reader.size(); size.isValid()) {
        const QSize target = size.scaled(QSize(760, 760), Qt::KeepAspectRatioByExpanding);
        if (target.width() < size.width()) {
            reader.setScaledSize(target);
        }
    }
    QImage image = reader.read().convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) { // un poco menos de color, como toda foto impresa en plástico
        auto line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb c = line[x];
            const int gray = qGray(c);
            line[x] = qRgb((qRed(c) * 78 + gray * 22) / 100, (qGreen(c) * 78 + gray * 22) / 100, (qBlue(c) * 78 + gray * 22) / 100);
        }
    }
    return image;
    });
}

enum class Grain {
    Multiply, //!< papel: solo oscurece
    Relief, //!< gris medio = nada; más claro, brillo; más oscuro, sombra
    Light, //!< solo lo claro (rayones)
};

/** Una textura en gris hecha capa, de _side píxeles por lado. */
QImage grainLayer(const QImage& _gray, Grain _grain, qreal _strength, int _side)
{
    const QImage gray = _gray.convertToFormat(QImage::Format_Grayscale8)
                            .scaled(_side, _side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage layer(_side, _side, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < _side; ++y) {
        const uchar* in = gray.constScanLine(y);
        auto out = reinterpret_cast<QRgb*>(layer.scanLine(y));
        for (int x = 0; x < _side; ++x) {
            const int v = in[x];
            const int light = _grain == Grain::Multiply ? 0 : _grain == Grain::Light ? 255 : v > 128 ? 255 : 0;
            const qreal alpha = _grain == Grain::Multiply ? 255 - v : _grain == Grain::Light ? v : std::abs(v - 128) * 2;
            out[x] = qPremultiply(qRgba(light, light, light, std::clamp(int(alpha * _strength), 0, 255)));
        }
    }
    return layer;
}

/** Grano al azar, siempre el mismo: el de impresión de la foto, y el del papel si no hay texturas. */
QImage noise(int _side, int _spread, uint _seed)
{
    QImage image(_side, _side, QImage::Format_Grayscale8);
    QRandomGenerator random(_seed);
    for (int y = 0; y < _side; ++y) {
        uchar* line = image.scanLine(y);
        for (int x = 0; x < _side; ++x) {
            // La suma de tres: casi todo cerca del gris medio, como el grano de verdad.
            const int sum = random.bounded(_spread) + random.bounded(_spread) + random.bounded(_spread);
            line[x] = uchar(std::clamp(128 + sum - 3 * _spread / 2, 0, 255));
        }
    }
    return image;
}

/** Repite _tile sobre _area, a _side unidades de la credencial por mosaico. */
void spread(QPainter& _painter, const QRectF& _area, const QImage& _tile, qreal _side)
{
    QBrush brush(_tile);
    brush.setTransform(QTransform::fromScale(_side / _tile.width(), _side / _tile.height()));
    _painter.fillRect(_area, brush);
}

/** La foto queda impresa en la tarjeta, no pegada encima: tonos apagados y grano de impresión. */
void printPhoto(QPainter& _painter, const QRectF& _in)
{
    static const QImage grain = grainLayer(noise(256, 74, 41), Grain::Relief, 0.27, 256);
    _painter.fillRect(_in, QColor(236, 222, 214, 34)); // el negro de imprenta nunca es negro
    spread(_painter, _in, grain, 400); // un grano, unidad y media: se ve en la ficha y de lejos se funde
}

void drawPhoto(QPainter& _painter, const QImage& _photo, const QRectF& _in)
{
    const QSizeF part = _in.size().scaled(QSizeF(_photo.size()), Qt::KeepAspectRatio);
    // En un retrato la cara va arriba del centro: se recorta más de abajo.
    const QPointF at((_photo.width() - part.width()) / 2, (_photo.height() - part.height()) * 0.3);
    _painter.drawImage(_in, _photo, QRectF(at, part));
}

/** El fondo: rosa que se va al verde, con ondas finas. */
void drawGround(QPainter& _painter)
{
    const QRectF all(0, 0, kWide, kHigh);
    QLinearGradient tint(0, 0, kWide, kHigh);
    tint.setColorAt(0, QColor("#F6E6EC"));
    tint.setColorAt(0.5, QColor("#F4F0EA"));
    tint.setColorAt(1, QColor("#DDECE2"));
    _painter.fillRect(all, tint);
    for (int family = 0; family < 2; ++family) {
        _painter.setPen(QPen(family ? QColor(70, 140, 110, 44) : QColor(196, 80, 128, 44), 1.1));
        for (int i = 0; i < 30; ++i) {
            QPolygonF wave;
            for (int x = -10; x <= 1010; x += 10) {
                const qreal t = x / kWide;
                wave.append(QPointF(x, i * 24 - 30 + (family ? 26 : -26) * qSin(t * 9.4 + i * 0.21) + 40 * qSin(t * 3.1 + i * 0.12 + family)));
            }
            _painter.drawPolyline(wave);
        }
    }
    _painter.fillRect(QRectF(0, 0, kWide, 104), QColor(255, 255, 255, 150)); // donde va el título
    // El papel: fibras de cartulina.
    const QImage fibres = [] {
        const QImage photo = Textures::image(QStringLiteral("corcho-ficha"));
        return photo.isNull() ? grainLayer(noise(256, 60, 7), Grain::Relief, 0.16, 256) : grainLayer(photo, Grain::Multiply, 0.75, 512);
    }();
    spread(_painter, all, fibres, 380);
}

/** El plastificado, encima de todo: reflejo, piel, rayones finos y la orilla sellada. */
void drawFilm(QPainter& _painter)
{
    const QRectF all(0, 0, kWide, kHigh);
    const QImage skin = Textures::image(QStringLiteral("tapete-piel"));
    if (!skin.isNull()) {
        const QImage relief = grainLayer(skin, Grain::Relief, 0.07, 1024);
        spread(_painter, all, relief, 900);
    }
    const QImage scratches = Textures::image(QStringLiteral("tapete-rayones"));
    if (!scratches.isNull()) {
        const QImage light = grainLayer(scratches, Grain::Light, 0.5, 2048);
        spread(_painter, all, light, 1300);
    }
    // Unos cuantos rayones propios: claros, con su sombra, casi todos en la misma dirección (la cartera).
    QRandomGenerator random(122);
    for (int i = 0; i < 26; ++i) {
        const QPointF from(random.bounded(kWide), random.bounded(kHigh));
        const qreal angle = qDegreesToRadians(-24.0 + random.bounded(34.0));
        const qreal length = 40 + random.bounded(210.0);
        const QPointF to = from + QPointF(qCos(angle), qSin(angle)) * length;
        const QPointF bend = (from + to) / 2 + QPointF(0, random.bounded(10.0) - 5);
        QPainterPath line(from);
        line.quadTo(bend, to);
        const int alpha = 26 + random.bounded(50);
        _painter.setBrush(Qt::NoBrush);
        _painter.setPen(QPen(QColor(60, 50, 60, alpha / 3), 1.2));
        _painter.drawPath(line.translated(0.9, 1.1));
        _painter.setPen(QPen(QColor(255, 255, 255, alpha * 2), 1.1));
        _painter.drawPath(line);
    }
    // El reflejo, en diagonal.
    QLinearGradient shine(0, 0, kWide * 0.86, kHigh * 1.1);
    shine.setColorAt(0, QColor(255, 255, 255, 74));
    shine.setColorAt(0.26, QColor(255, 255, 255, 14));
    shine.setColorAt(0.36, QColor(255, 255, 255, 20));
    shine.setColorAt(0.37, QColor(255, 255, 255, 52));
    shine.setColorAt(0.47, QColor(255, 255, 255, 38));
    shine.setColorAt(0.48, QColor(255, 255, 255, 8));
    shine.setColorAt(0.8, QColor(255, 255, 255, 0));
    shine.setColorAt(1, QColor(255, 255, 255, 34));
    _painter.fillRect(all, shine);
    // La orilla sellada: el plástico pasa un poco del papel y ahí es más claro, con su filo de luz.
    const qreal round = kWide * Credential::kCorner;
    const auto edge = [&](qreal _in) { return all.adjusted(_in, _in, -_in, -_in); };
    QPainterPath rim;
    rim.setFillRule(Qt::OddEvenFill);
    rim.addRoundedRect(all, round, round);
    rim.addRoundedRect(edge(15), round - 12, round - 12);
    _painter.fillPath(rim, QColor(250, 250, 252, 150));
    _painter.setBrush(Qt::NoBrush);
    _painter.setPen(QPen(QColor(50, 40, 54, 56), 1.6));
    _painter.drawRoundedRect(edge(15), round - 12, round - 12);
    _painter.setPen(QPen(QColor(255, 255, 255, 190), 2.4));
    _painter.drawRoundedRect(edge(3.6), round - 3, round - 3);
}

void drawClassic(QPainter& _painter, const Credential::Data& _data)
{
    // Arriba: qué es. Al centro queda libre, que ahí va la chincheta.
    _painter.fillRect(QRectF(0, 104, kWide, 5), QColor("#C2437C"));
    _painter.fillRect(QRectF(0, 109, kWide, 3), QColor("#3F8F6C"));
    _painter.setPen(kInk);
    _painter.setFont(face(35, true, 2));
    _painter.drawText(QRectF(46, 18, 420, 42), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("AULA 122"));
    _painter.setFont(face(19, false, 1));
    _painter.drawText(QRectF(46, 60, 420, 26), Qt::AlignLeft | Qt::AlignVCenter, QObject::tr("REGISTRO DE PERSONAJES"));
    _painter.setFont(face(25, true, 1));
    _painter.drawText(QRectF(560, 20, 394, 36), Qt::AlignRight | Qt::AlignVCenter, QObject::tr("CREDENCIAL DE PERSONAJE"));
    const QFont small = face(19, false, 0.5);
    _painter.setFont(small);
    _painter.drawText(QRectF(560, 60, 394, 26), Qt::AlignRight | Qt::AlignVCenter,
                      QFontMetricsF(small).elidedText(_data.project.toUpper(), Qt::ElideRight, 392));

    if (_data.photoPath.isEmpty() || photoAt(_data.photoPath).isNull()) {
        _painter.fillRect(kPhoto, QColor(255, 255, 255, 150));
        _painter.setPen(Qt::NoPen);
        _painter.setBrush(QColor(120, 110, 122, 90));
        _painter.save();
        _painter.setClipRect(kPhoto);
        _painter.drawEllipse(QPointF(kPhoto.center().x(), kPhoto.top() + 122), 54, 64);
        _painter.drawEllipse(QPointF(kPhoto.center().x(), kPhoto.bottom() + 24), 108, 118);
        _painter.restore();
    }
    _painter.setBrush(Qt::NoBrush);
    _painter.setPen(QPen(QColor(0, 0, 0, 60), 1.5));
    _painter.drawRect(kPhoto);

    const auto field = [&](const QRectF& _at, const QString& _label, const QString& _value, qreal _size, int _lines = 1) {
        _painter.setPen(kLabel);
        _painter.setFont(face(17, true, 0.6));
        _painter.drawText(QPointF(_at.left(), _at.top() + 16), _label);
        const QFont font = face(_size, true);
        const QFontMetricsF metrics(font);
        _painter.setFont(font);
        _painter.setPen(_value.isEmpty() ? QColor(38, 36, 44, 90) : kInk);
        // Por palabras; lo que no cabe en el último renglón acaba en puntos suspensivos.
        QStringList words = _value.isEmpty() ? QStringList { QStringLiteral("—") } : _value.toUpper().split(' ', Qt::SkipEmptyParts);
        for (int line = 0; line < _lines && !words.isEmpty(); ++line) {
            QString text = words.takeFirst();
            while (!words.isEmpty() && line < _lines - 1 && metrics.horizontalAdvance(text + ' ' + words.first()) <= _at.width()) {
                text += ' ' + words.takeFirst();
            }
            if (line == _lines - 1) {
                text = (QStringList { text } + words).join(' ');
            }
            _painter.drawText(QPointF(_at.left(), _at.top() + 24 + _size * (0.86 + line * 1.12)),
                              metrics.elidedText(text, Qt::ElideRight, _at.width()));
        }
    };
    const auto put = [&](const char* _key, const QString& _value, qreal _size, int _lines = 1) {
        const auto known = Credential::fields();
        const auto at = std::find_if(known.cbegin(), known.cend(), [&](const auto& _field) { return _field.key == QLatin1String(_key); });
        field(QRectF(at->area.x() * kWide, at->area.y() * kHigh, at->area.width() * kWide, 0), at->label.toUpper(), _value, _size, _lines);
    };
    put("nombre_real", _data.name, 36, 3);
    put("genero", _data.gender, 25);
    put("edad", _data.age, 25);
    put("residencia", _data.address, 24, 2);
    put("trabajo", _data.job, 24);
    put("nacimiento_fecha", _data.birth, 24);
    put("nacimiento_lugar", _data.birthPlace, 24);
    put("rol", _data.role, 25);

    _painter.fillRect(QRectF(0, kHigh - 74, kWide, 74), QColor("#C2437C"));
    _painter.setPen(Qt::white);
    _painter.setFont(face(23, true, 4));
    _painter.drawText(QRectF(0, kHigh - 74, kWide, 74), Qt::AlignCenter, _data.country.toUpper());
}

/** La firma, bajo la foto: con pluma, no de imprenta. */
void drawSignature(QPainter& _painter, const Credential::Data& _data)
{
    QFont hand(QStringLiteral("Bradley Hand"));
    hand.setBold(true);
    hand.setPixelSize(38);
    const QString text = _data.signature.isEmpty() ? _data.name : _data.signature;
    while (hand.pixelSize() > 16 && QFontMetricsF(hand).horizontalAdvance(text) > kPhoto.width()) {
        hand.setPixelSize(hand.pixelSize() - 1);
    }
    _painter.setFont(hand);
    _painter.setPen(QColor(32, 40, 96));
    _painter.drawText(QRectF(kPhoto.left(), 470, kPhoto.width(), 60), Qt::AlignCenter,
                      QFontMetricsF(hand).elidedText(text, Qt::ElideRight, kPhoto.width()));
}

/** Una capa de la credencial, del tamaño de _image, pintada con _draw. */
template <typename Draw>
QImage layerOf(const QImage& _image, const Draw& _draw)
{
    QImage layer(_image.size(), QImage::Format_ARGB32_Premultiplied);
    layer.fill(Qt::transparent);
    QPainter painter(&layer);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    painter.scale(_image.width() / kWide, _image.height() / kHigh);
    _draw(painter);
    return layer;
}

} // namespace

QVector<QPair<QString, QString>> Credential::layouts()
{
    return { { QString(), QObject::tr("De personaje") } };
}

QVector<Credential::Field> Credential::fields(const QString&)
{
    const auto at = [](qreal _x, qreal _y, qreal _w, qreal _h) { return QRectF(_x / kWide, _y / kHigh, _w / kWide, _h / kHigh); };
    return {
        { "nombre_real", QObject::tr("Nombre"), at(326, 140, 420, 150) },
        { "genero", QObject::tr("Sexo"), at(772, 140, 182, 62) },
        { "edad", QObject::tr("Edad"), at(772, 208, 182, 62) },
        { "rol", QObject::tr("Rol"), at(772, 276, 182, 62) },
        { "residencia", QObject::tr("Domicilio"), at(326, 304, 480, 84) },
        { "trabajo", QObject::tr("Ocupación"), at(326, 394, 480, 62) },
        { "nacimiento_fecha", QObject::tr("Fecha de nacimiento"), at(326, 462, 236, 62) },
        { "nacimiento_lugar", QObject::tr("Lugar"), at(582, 462, 230, 62) },
        { "firma", QObject::tr("Firma"), at(kPhoto.left(), 470, kPhoto.width(), 60) },
        { "pais", QObject::tr("País"), at(0, kHigh - 74, kWide, 74) },
    };
}

Credential::Data Credential::of(const ProjectFolder& _project, const QString& _file)
{
    if (!QFileInfo::exists(_project.documentPath(_file))) {
        return {};
    }
    return of(_project, _file, _project.readDocument(_file));
}

Credential::Data Credential::of(const ProjectFolder& _project, const QString& _file, const QString& _markdown)
{
    const auto values = Ficha::parse(Ficha::Type::Character, _markdown).values;
    const auto value = [&](const char* _key) { return oneLine(values.value(QLatin1String(_key))); };
    Data data;
    data.name = value("nombre_real");
    if (data.name.isEmpty()) {
        data.name = QFileInfo(_file).completeBaseName();
    }
    data.address = value("residencia");
    data.birth = value("nacimiento_fecha");
    data.birthPlace = value("nacimiento_lugar");
    data.gender = value("genero");
    data.age = value("edad");
    data.job = value("trabajo");
    data.role = value("rol");
    if (const QString country = value("pais"); !country.isEmpty()) {
        data.country = country;
    }
    data.signature = value("firma");
    data.project = _project.title();
    data.photoPath = _project.memoryPhotoPath(_file);
    return data;
}

QString Credential::stamp(const ProjectFolder& _project, const QString& _file)
{
    const QFileInfo ficha(_project.documentPath(_file));
    const QFileInfo photo(_project.memoryPhotoPath(_file));
    return QStringLiteral("%1|%2|%3|%4").arg(ficha.lastModified().toMSecsSinceEpoch()).arg(ficha.size())
        .arg(photo.filePath()).arg(photo.lastModified().toMSecsSinceEpoch());
}

QImage Credential::render(const Data& _data, int _width, const QString&)
{
    if (_data.name.isEmpty() || _width < 1) {
        return {};
    }
    QImage image(_width, std::max(1, qRound(_width * kRatio)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    painter.scale(_width / kWide, image.height() / kHigh);
    QPainterPath card;
    card.addRoundedRect(QRectF(0, 0, kWide, kHigh), kWide * kCorner, kWide * kCorner);
    // El papel y el plastificado son iguales en todas: cada uno se pinta una vez por medida.
    // (Con candado, para que dos credenciales a la vez no hagan lo mismo: el corcho las adelanta en otro hilo.)
    const auto [ground, film] = [&]() -> QPair<QImage, QImage> {
        static QMutex mutex;
        static auto sheets = new Memory::Shelf(QStringLiteral("papel de credenciales"));
        QMutexLocker lock(&mutex);
        const QString width = QString::number(_width);
        return { sheets->get(width + "|papel", [&] { return layerOf(image, drawGround); }),
                 sheets->get(width + "|mica", [&] { return layerOf(image, drawFilm); }) };
    }();
    const QRectF all(0, 0, kWide, kHigh);
    painter.setClipPath(card);
    painter.drawImage(all, ground);
    if (const QImage photo = photoAt(_data.photoPath); !photo.isNull()) {
        drawPhoto(painter, photo, kPhoto);
        printPhoto(painter, kPhoto);
        // La misma, chica y tenue, a la derecha: impresa sobre el papel, que se ve debajo.
        const QRectF small(836, 360, 118, 151);
        painter.setOpacity(0.34);
        drawPhoto(painter, photo, small);
        painter.setOpacity(0.7);
        printPhoto(painter, small);
        painter.setOpacity(1);
    }
    // Lo impreso y la firma, cada uno con su tinta. La letra es chica: poco poro, que se lea; y en las
    // imágenes chicas (la credencial de lejos), casi nada.
    const qreal perCm = _width / 8.56;
    const QRectF pixels(QPointF(0, 0), QSizeF(image.size()));
    const uint seed = qHash(_data.name, 122u);
    const qreal wear = std::clamp((_width - 240) / 700.0, 0.0, 1.0);
    QImage print = layerOf(image, [&](QPainter& _p) { drawClassic(_p, _data); });
    InkWear::apply(&print, pixels, perCm, InkWear::Kind::Print, seed, 0.62 * wear);
    QImage pen = layerOf(image, [&](QPainter& _p) { drawSignature(_p, _data); });
    InkWear::apply(&pen, pixels, perCm, InkWear::Kind::Pen, seed * 7 + 3, wear);
    painter.drawImage(all, print);
    painter.drawImage(all, pen);
    painter.drawImage(all, film);
    painter.setClipping(false);
    painter.setPen(QPen(QColor(0, 0, 0, 50), 2));
    painter.drawRoundedRect(QRectF(1, 1, kWide - 2, kHigh - 2), kWide * kCorner, kWide * kCorner);
    return image;
}

namespace {
/** Quien cambie cómo se ve la credencial lo sube: los bocetos de antes dejan de valer. */
constexpr int kLook = 2;

QString sketchKey(const ProjectFolder& _project, const QString& _file, const QString& _layout)
{
    return QStringLiteral("credencial|%1|%2|%3|%4").arg(kLook).arg(_project.path(), _file, _layout);
}
} // namespace

QImage Credential::sketch(const ProjectFolder& _project, const QString& _file, const QString& _layout, QString* _stamp)
{
    return Sketches::find(sketchKey(_project, _file, _layout), _stamp);
}

namespace {
QString wholeKey(const ProjectFolder& _project, const QString& _file, const QString& _layout, int _width)
{
    return sketchKey(_project, _file, _layout) + QLatin1Char('|') + QString::number(_width);
}
} // namespace

QImage Credential::kept(const ProjectFolder& _project, const QString& _file, const QString& _layout, int _width, const QString& _stamp)
{
    return Sketches::whole(wholeKey(_project, _file, _layout, _width), _stamp);
}

qint64 Credential::loadKept(const ProjectFolder& _project, const QString& _file, const QString& _layout, int _width)
{
    return Sketches::loadWhole(wholeKey(_project, _file, _layout, _width));
}

void Credential::keep(const QImage& _card, const ProjectFolder& _project, const QString& _file, const QString& _layout, const QString& _stamp)
{
    Sketches::keepWhole(wholeKey(_project, _file, _layout, _card.width()), _stamp, _card);
    Sketches::keep(sketchKey(_project, _file, _layout), _stamp, _card, kSketchWidth);
}

QColor Credential::paper(const QString&)
{
    return QColor("#F1EAE8");
}

void Credential::warm(const QStringList& _photos)
{
    Cloud::pool()->start([_photos] {
        for (const auto& photo : _photos) {
            photoAt(photo);
        }
    });
}

QRectF Credential::photoArea(const QString&)
{
    return QRectF(kPhoto.left() / kWide, kPhoto.top() / kHigh, kPhoto.width() / kWide, kPhoto.height() / kHigh);
}
