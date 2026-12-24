#include "cork_board.h"

#include "safe_write.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

namespace {

QString kindName(CorkBoard::Kind _kind)
{
    switch (_kind) {
    case CorkBoard::Kind::Card:
        return QStringLiteral("ficha");
    case CorkBoard::Kind::Photo:
        return QStringLiteral("foto");
    case CorkBoard::Kind::Page:
        return QStringLiteral("hoja");
    case CorkBoard::Kind::Credential:
        return QStringLiteral("credencial");
    case CorkBoard::Kind::Pin:
        return QStringLiteral("chincheta");
    case CorkBoard::Kind::PostIt:
        break;
    }
    return QStringLiteral("postit");
}

QString rulingName(CorkBoard::Ruling _ruling)
{
    switch (_ruling) {
    case CorkBoard::Ruling::Grid:
        return QStringLiteral("cuadricula");
    case CorkBoard::Ruling::Lines:
        return QStringLiteral("renglones");
    case CorkBoard::Ruling::Blank:
        break;
    }
    return QStringLiteral("blanco");
}

QJsonObject itemObject(const CorkBoard::Item& _item)
{
    QJsonObject object;
    object["id"] = _item.id;
    object["tipo"] = kindName(_item.kind);
    object["x"] = qRound(_item.rect.x() * 10) / 10.0;
    object["y"] = qRound(_item.rect.y() * 10) / 10.0;
    object["ancho"] = qRound(_item.rect.width() * 10) / 10.0;
    object["alto"] = qRound(_item.rect.height() * 10) / 10.0;
    if (_item.color.isValid()) {
        object["color"] = _item.color.name();
    }
    if (_item.kind == CorkBoard::Kind::Card) {
        object["rayado"] = rulingName(_item.ruling);
        if (!_item.deck.isEmpty()) {
            object["conjunto"] = _item.deck;
            object["orden"] = _item.order;
            if (_item.continued) {
                object["sigue"] = true;
            }
        }
    }
    if (_item.kind == CorkBoard::Kind::Photo || _item.kind == CorkBoard::Kind::Page
        || _item.kind == CorkBoard::Kind::Credential) {
        object["archivo"] = _item.file;
    }
    if (_item.caption) {
        object["pie"] = true;
    }
    if (!_item.link.isEmpty()) {
        object["vinculo"] = _item.link;
    }
    if (!_item.layout.isEmpty()) {
        object["plantilla"] = _item.layout;
    }
    if (_item.kind == CorkBoard::Kind::Page && _item.page > 0) {
        object["pagina"] = _item.page + 1;
    }
    if (_item.kind == CorkBoard::Kind::Photo && !_item.crop.isEmpty()) {
        const auto r = [](qreal _v) { return qRound(_v * 10000) / 10000.0; };
        object["recorte"] = QJsonArray{ r(_item.crop.x()), r(_item.crop.y()), r(_item.crop.width()),
                                        r(_item.crop.height()) };
    }
    if (!_item.font.isEmpty()) {
        object["letra"] = _item.font;
    }
    if (_item.fontSize > 0) {
        object["tamano_letra"] = qRound(_item.fontSize * 10) / 10.0;
    }
    if (_item.align != CorkBoard::HAlign::Left) {
        object["alineacion"] = _item.align == CorkBoard::HAlign::Center ? "centro" : "derecha";
    }
    if (_item.valign != CorkBoard::VAlign::Top) {
        object["vertical"] = _item.valign == CorkBoard::VAlign::Middle ? "medio" : "abajo";
    }
    if (!_item.spans.isEmpty()) {
        // [inicio, largo, estilo]: 1 negrita, 2 itálica, 4 subrayado (se suman).
        QJsonArray spans;
        for (const auto& span : _item.spans) {
            spans.append(QJsonArray{ span.start, span.length, span.style });
        }
        object["enfasis"] = spans;
    }
    if (_item.pin.isValid()) {
        object["chincheta"] = _item.pin.name();
    }
    if (_item.pinStyle != CorkBoard::PinStyle::Ball) {
        object["sujecion"] = CorkBoard::pinStyleName(_item.pinStyle);
    }
    if (!_item.text.isEmpty() || _item.kind != CorkBoard::Kind::Photo) {
        object["texto"] = _item.text;
    }
    return object;
}

} // namespace

bool CorkBoard::Item::operator==(const Item& _other) const
{
    return id == _other.id && kind == _other.kind && rect == _other.rect
        && color == _other.color && ruling == _other.ruling && text == _other.text
        && file == _other.file && caption == _other.caption && link == _other.link && layout == _other.layout
        && deck == _other.deck && order == _other.order && continued == _other.continued && pin == _other.pin && pinStyle == _other.pinStyle && page == _other.page
        && crop == _other.crop && spans == _other.spans && font == _other.font
        && qFuzzyCompare(fontSize + 1, _other.fontSize + 1) && align == _other.align && valign == _other.valign;
}

bool CorkBoard::Thread::operator==(const Thread& _other) const
{
    return from == _other.from && to == _other.to && color == _other.color;
}

bool CorkBoard::isEmpty() const
{
    return items.isEmpty() && threads.isEmpty();
}

bool CorkBoard::operator==(const CorkBoard& _other) const
{
    return items == _other.items && threads == _other.threads;
}

QByteArray CorkBoard::toJson() const
{
    QJsonArray itemArray;
    for (const auto& item : items) {
        itemArray.append(itemObject(item));
    }
    QJsonArray threadArray;
    for (const auto& thread : threads) {
        QJsonObject object;
        object["de"] = thread.from;
        object["a"] = thread.to;
        if (thread.color.isValid()) {
            object["color"] = thread.color.name();
        }
        threadArray.append(object);
    }
    QJsonObject root;
    root["version"] = 1;
    root["elementos"] = itemArray;
    root["hilos"] = threadArray;
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool CorkBoard::fromJson(const QByteArray& _json, CorkBoard* _board, QString* _error)
{
    if (_json.trimmed().isEmpty()) {
        *_board = {};
        return true;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(_json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (_error) {
            *_error = QObject::tr("El corcho no se pudo leer: %1").arg(parseError.errorString());
        }
        return false;
    }
    const auto root = document.object();
    CorkBoard board;
    QSet<QString> ids;
    for (const auto& value : root.value("elementos").toArray()) {
        const auto object = value.toObject();
        Item item;
        item.id = object.value("id").toString();
        if (item.id.isEmpty() || ids.contains(item.id)) {
            item.id = newId();
        }
        ids.insert(item.id);
        const QString kind = object.value("tipo").toString();
        item.kind = kind == QLatin1String("ficha") ? Kind::Card
            : kind == QLatin1String("foto")        ? Kind::Photo
            : kind == QLatin1String("hoja")        ? Kind::Page
            : kind == QLatin1String("credencial")  ? Kind::Credential
            : kind == QLatin1String("chincheta")   ? Kind::Pin
                                                   : Kind::PostIt;
        const QSizeF size = defaultSize(item.kind);
        item.rect = QRectF(object.value("x").toDouble(), object.value("y").toDouble(),
                           object.value("ancho").toDouble(size.width()),
                           object.value("alto").toDouble(size.height()));
        if (item.rect.width() < 20 || item.rect.height() < 20) {
            item.rect.setSize(size);
        }
        item.color = QColor(object.value("color").toString());
        const QString ruling = object.value("rayado").toString();
        item.ruling = ruling == QLatin1String("cuadricula") ? Ruling::Grid
            : ruling == QLatin1String("renglones")          ? Ruling::Lines
                                                            : Ruling::Blank;
        item.text = object.value("texto").toString();
        item.file = object.value("archivo").toString();
        item.caption = item.kind == Kind::Photo && object.value("pie").toBool();
        item.link = item.kind == Kind::Photo ? object.value("vinculo").toString() : QString();
        item.layout = object.value("plantilla").toString();
        if (item.kind == Kind::Card) {
            item.deck = object.value("conjunto").toString();
            item.order = item.deck.isEmpty() ? 0 : object.value("orden").toInt();
            item.continued = !item.deck.isEmpty() && object.value("sigue").toBool();
        }
        item.pin = QColor(object.value("chincheta").toString());
        item.pinStyle = pinStyleFromName(object.value("sujecion").toString());
        item.page = qMax(0, object.value("pagina").toInt(1) - 1);
        const auto crop = object.value("recorte").toArray();
        if (crop.size() == 4) {
            const QRectF rect(crop.at(0).toDouble(), crop.at(1).toDouble(), crop.at(2).toDouble(),
                              crop.at(3).toDouble());
            if (rect.width() > 0.001 && rect.height() > 0.001) {
                item.crop = rect.intersected(QRectF(0, 0, 1, 1));
            }
        }
        item.font = object.value("letra").toString();
        item.fontSize = qBound(0.0, object.value("tamano_letra").toDouble(), 400.0);
        const QString align = object.value("alineacion").toString();
        item.align = align == QLatin1String("centro") ? HAlign::Center
            : align == QLatin1String("derecha")       ? HAlign::Right
                                                      : HAlign::Left;
        const QString valign = object.value("vertical").toString();
        item.valign = valign == QLatin1String("medio") ? VAlign::Middle
            : valign == QLatin1String("abajo")         ? VAlign::Bottom
                                                       : VAlign::Top;
        for (const auto& value : object.value("enfasis").toArray()) {
            const auto span = value.toArray();
            Span piece{ span.at(0).toInt(), span.at(1).toInt(), span.at(2).toInt() & 7 };
            if (span.size() == 3 && piece.start >= 0 && piece.length > 0 && piece.style
                && piece.start + piece.length <= item.text.size()) {
                item.spans.append(piece);
            }
        }
        board.items.append(item);
    }
    for (const auto& value : root.value("hilos").toArray()) {
        const auto object = value.toObject();
        Thread thread;
        thread.from = object.value("de").toString();
        thread.to = object.value("a").toString();
        thread.color = QColor(object.value("color").toString());
        board.threads.append(thread);
    }
    *_board = board;
    return true;
}

QString CorkBoard::newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
}

QVector<QPair<QColor, QString>> CorkBoard::postItColors()
{
    return { { QColor("#FDF2A0"), QObject::tr("Amarillo") },
             { QColor("#F9C6D3"), QObject::tr("Rosa") },
             { QColor("#BEE0F5"), QObject::tr("Azul") },
             { QColor("#CBEABD"), QObject::tr("Verde") },
             { QColor("#DACDF2"), QObject::tr("Lila") },
             { QColor("#FBD5B0"), QObject::tr("Durazno") } };
}

QVector<QPair<QColor, QString>> CorkBoard::cardColors()
{
    return { { QColor("#FBFAF5"), QObject::tr("Blanco") },
             { QColor("#FDFBD4"), QObject::tr("Crema") },
             { QColor("#FFF6CC"), QObject::tr("Amarillo") },
             { QColor("#FCE2E9"), QObject::tr("Rosa") },
             { QColor("#E0EFF9"), QObject::tr("Azul") },
             { QColor("#E4F3DC"), QObject::tr("Verde") } };
}

QVector<QPair<QColor, QString>> CorkBoard::pinColors()
{
    return { { QColor("#C23B2E"), QObject::tr("Rojo") },
             { QColor("#2F62B0"), QObject::tr("Azul") },
             { QColor("#3E8F4F"), QObject::tr("Verde") },
             { QColor("#E2B528"), QObject::tr("Amarillo") },
             { QColor("#E9E6DF"), QObject::tr("Blanco") },
             { QColor("#2B2B2B"), QObject::tr("Negro") },
             { QColor("#A9AEB4"), QObject::tr("Metal") } };
}

QVector<QPair<CorkBoard::PinStyle, QString>> CorkBoard::pinStyles()
{
    return { { PinStyle::Ball, QObject::tr("Chincheta") },
             { PinStyle::Tack, QObject::tr("Tachuela") },
             { PinStyle::MapPin, QObject::tr("Alfiler") },
             { PinStyle::Tape, QObject::tr("Cinta") } };
}

QString CorkBoard::pinStyleName(PinStyle _style)
{
    switch (_style) {
    case PinStyle::Tack:
        return QStringLiteral("tachuela");
    case PinStyle::MapPin:
        return QStringLiteral("alfiler");
    case PinStyle::Tape:
        return QStringLiteral("cinta");
    case PinStyle::Ball:
        break;
    }
    return QStringLiteral("bola");
}

CorkBoard::PinStyle CorkBoard::pinStyleFromName(const QString& _name)
{
    for (const auto style : { PinStyle::Tack, PinStyle::MapPin, PinStyle::Tape }) {
        if (_name == pinStyleName(style)) {
            return style;
        }
    }
    return PinStyle::Ball; // vacío o desconocido: la de siempre
}

QVector<QPair<QColor, QString>> CorkBoard::threadColors()
{
    return { { QColor("#B8322A"), QObject::tr("Rojo") },
             { QColor("#262626"), QObject::tr("Negro") },
             { QColor("#F1EEE6"), QObject::tr("Blanco") },
             { QColor("#2D63A8"), QObject::tr("Azul") },
             { QColor("#3A8A4C"), QObject::tr("Verde") },
             { QColor("#E8B923"), QObject::tr("Amarillo") } };
}

QSizeF CorkBoard::defaultSize(Kind _kind)
{
    switch (_kind) {
    case Kind::Card:
        return { inches(5), inches(3) }; // la ficha de 5 × 3
    case Kind::Photo:
        return { inches(5), inches(3.5) }; // del tamaño de una ficha; se ajusta a la foto
    case Kind::Page:
        return { inches(8.5), inches(11) }; // carta
    case Kind::Credential:
        return { inches(3.37), inches(2.125) }; // una credencial de verdad: 8,6 × 5,4 cm
    case Kind::Pin:
        return { 28, 28 }; // lo que ocupa la cabeza de la chincheta (9 mm), con su sombra
    case Kind::PostIt:
        break;
    }
    return { inches(3), inches(3) }; // el post-it de 3 × 3
}

QVector<QPair<QSizeF, QString>> CorkBoard::sizePresets(Kind _kind)
{
    switch (_kind) {
    case Kind::Card:
        return { { { 5, 3 }, QObject::tr("Ficha 12,7 × 7,6 cm") },
                 { { 6, 4 }, QObject::tr("Ficha 15,2 × 10,2 cm") },
                 { { 8, 5 }, QObject::tr("Ficha 20,3 × 12,7 cm") } };
    case Kind::Photo:
        // El lado largo: la foto conserva su proporción.
        return { { { 3.5, 3.5 }, QObject::tr("Cartera (lado largo 8,9 cm)") },
                 { { 5, 5 }, QObject::tr("Ficha (lado largo 12,7 cm)") },
                 { { 6, 6 }, QObject::tr("Postal 10 × 15 cm") },
                 { { 7, 7 }, QObject::tr("13 × 18 cm") },
                 { { 10, 10 }, QObject::tr("20 × 25 cm") } };
    case Kind::Page:
        return { { { 4.25, 5.5 }, QObject::tr("Media (50 %)") },
                 { { 6.375, 8.25 }, QObject::tr("Tres cuartos (75 %)") },
                 { { 8.5, 11 }, QObject::tr("Carta (21,6 × 27,9 cm)") } };
    case Kind::Credential:
        return { { { 3.37, 2.125 }, QObject::tr("De verdad 8,6 × 5,4 cm") },
                 { { 5.055, 3.1875 }, QObject::tr("Grande 12,8 × 8,1 cm") },
                 { { 6.74, 4.25 }, QObject::tr("Al doble 17,1 × 10,8 cm") } };
    case Kind::Pin:
        return {}; // la de verdad, siempre
    case Kind::PostIt:
        break;
    }
    return { { { 1.5, 2 }, QObject::tr("Chico 3,8 × 5,1 cm") },
             { { 3, 3 }, QObject::tr("Clásico 7,6 × 7,6 cm") },
             { { 4, 4 }, QObject::tr("Grande 10,2 × 10,2 cm") },
             { { 5, 3 }, QObject::tr("Rectangular 12,7 × 7,6 cm") },
             { { 6, 4 }, QObject::tr("Rectangular 15,2 × 10,2 cm") } };
}

// --- En disco ---

bool CorkFile::open(const ProjectFolder& _project, CorkBoard* _board, QString* _error)
{
    const QString path = QDir(_project.path()).filePath(CorkBoard::kFile);
    QByteArray bytes;
    if (QFileInfo::exists(path)) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (_error) {
                *_error = file.errorString();
            }
            return false;
        }
        bytes = file.readAll();
    }
    CorkBoard board;
    if (!CorkBoard::fromJson(bytes, &board, _error)) {
        return false;
    }
    m_project = _project;
    m_onDisk = bytes;
    m_open = true;
    m_aside.clear();
    *_board = board;
    return true;
}

void CorkFile::close()
{
    m_project = ProjectFolder();
    m_onDisk.clear();
    m_open = false;
    m_aside.clear();
}

bool CorkFile::isOpen() const
{
    return m_open;
}

QString CorkFile::path() const
{
    return m_open ? QDir(m_project.path()).filePath(CorkBoard::kFile) : QString();
}

bool CorkFile::changedOnDisk(CorkBoard* _board) const
{
    if (!m_open) {
        return false;
    }
    QByteArray now;
    QFile file(path());
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) {
            return false; // ilegible por ahora: no es un cambio
        }
        now = file.readAll();
    }
    m_seen = now;
    if (now == m_onDisk) {
        return false;
    }
    CorkBoard board;
    if (!CorkBoard::fromJson(now, &board)) {
        return false; // a medio escribir: se verá en la siguiente
    }
    if (_board) {
        *_board = board;
    }
    return true;
}

void CorkFile::accept()
{
    // Lo que se vio, no lo que haya ahora: si cambió otra vez, falta mostrarlo.
    m_onDisk = m_seen;
}

CorkFile::Saved CorkFile::save(const CorkBoard& _board, QString* _error, CorkBoard* _theirs)
{
    if (!m_open) {
        return Saved::Nothing;
    }
    const QByteArray json = _board.toJson();
    if (json == m_onDisk || (_board.isEmpty() && m_onDisk.isEmpty())) {
        return Saved::Nothing;
    }
    const auto fail = [&](const QString& _why) {
        if (_error) {
            *_error = _why;
        }
        return Saved::Failed;
    };
    const QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd HH.mm.ss");
    // Si cambia en el instante entre mirarlo y escribirlo, se vuelve a mirar.
    for (int i = 0; i < 5; ++i) {
        // Antes de escribir, ¿alguien más lo cambió?
        std::optional<QByteArray> now;
        if (QFile file(path()); file.exists()) {
            if (!file.open(QIODevice::ReadOnly)) {
                return fail(file.errorString());
            }
            now = file.readAll();
            if (file.error() != QFileDevice::NoError) {
                return fail(file.errorString()); // una lectura a medias no es el corcho
            }
        }
        if (now.value_or(QByteArray()) == m_onDisk) {
            QDir(m_project.path()).mkpath(".aula");
            QString error;
            switch (SafeWrite::replace(path(), json, now, &error)) {
            case SafeWrite::Result::Written:
                m_onDisk = json;
                return Saved::Written;
            case SafeWrite::Result::Failed:
                return fail(error);
            case SafeWrite::Result::Changed:
                continue;
            }
        }
        CorkBoard theirs;
        if (!CorkBoard::fromJson(now.value_or(QByteArray()), &theirs)) {
            // Dañado o a medio escribir por otro programa: no se tira; queda aparte, entero.
            const QString damaged
                = QDir(m_project.path()).filePath(QString(".aula/corcho (dañado %1).json").arg(stamp));
            QString error;
            if (!SafeWrite::replaceKeeping(path(), json, damaged, &error)) {
                return fail(error);
            }
            qWarning("El corcho estaba dañado en el disco; quedó aparte en %s", qUtf8Printable(damaged));
            m_onDisk = json;
            if (_error) {
                *_error = QObject::tr("El archivo del corcho estaba dañado: se guardó lo de aquí y el dañado "
                                      "quedó en «%1».").arg(QFileInfo(damaged).fileName());
            }
            return Saved::Written;
        }
        const QString aside = QDir(m_project.path())
                                  .filePath(QString(".aula/corcho (conflicto %1).json").arg(stamp));
        QSaveFile file(aside);
        if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit()) {
            if (_error) {
                *_error = file.errorString();
            }
            return Saved::Failed;
        }
        m_aside = aside;
        m_onDisk = now.value_or(QByteArray());
        if (_theirs) {
            *_theirs = theirs;
        }
        return Saved::Aside;
    }
    return fail(QObject::tr("Otro programa está cambiando el corcho."));
}

QString CorkFile::asidePath() const
{
    return m_aside;
}

QString CorkFile::absolute(const QString& _relative) const
{
    return _relative.isEmpty() ? QString() : QDir(m_project.path()).filePath(_relative);
}

QString CorkFile::uniquePhotoPath(const QString& _name) const
{
    QDir dir(m_project.path());
    dir.mkpath(CorkBoard::kPhotosFolder);
    const QFileInfo info(_name);
    QString base = info.completeBaseName().simplified();
    if (base.isEmpty()) {
        base = QStringLiteral("foto");
    }
    const QString suffix = info.suffix().toLower();
    QString relative = QString("%1/%2.%3").arg(CorkBoard::kPhotosFolder, base, suffix);
    for (int n = 2; QFileInfo::exists(dir.filePath(relative)); ++n) {
        relative = QString("%1/%2 %3.%4").arg(CorkBoard::kPhotosFolder, base).arg(n).arg(suffix);
    }
    return relative;
}

QString CorkFile::addPhoto(const QString& _source, QString* _error) const
{
    if (!m_open) {
        return {};
    }
    // Solo la cabecera: leer la foto entera (una de cámara, 4000×3000) trababa la ventana al
    // clavar muchas a la vez.
    QImageReader probe(_source);
    if (!probe.canRead() || !probe.size().isValid()) {
        if (_error) {
            *_error = QObject::tr("«%1» no es una imagen que Aula sepa leer.")
                          .arg(QFileInfo(_source).fileName());
        }
        return {};
    }
    const QString relative = uniquePhotoPath(QFileInfo(_source).fileName());
    if (!QFile::copy(_source, absolute(relative))) {
        if (_error) {
            *_error = QObject::tr("No se pudo copiar «%1» al proyecto.")
                          .arg(QFileInfo(_source).fileName());
        }
        return {};
    }
    return relative;
}

QString CorkFile::addPhoto(const QImage& _image, QString* _error) const
{
    if (!m_open || _image.isNull()) {
        return {};
    }
    const QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd HH.mm.ss");
    const QString relative = uniquePhotoPath(QString("pegada %1.png").arg(stamp));
    QSaveFile file(absolute(relative));
    if (!file.open(QIODevice::WriteOnly) || !_image.save(&file, "PNG") || !file.commit()) {
        if (_error) {
            *_error = file.errorString();
        }
        return {};
    }
    return relative;
}

QString CorkFile::addPhoto(const QByteArray& _data, const QString& _name, QString* _error) const
{
    if (!m_open || _data.isEmpty()) {
        return {};
    }
    const QString relative = uniquePhotoPath(_name);
    QSaveFile file(absolute(relative));
    if (!file.open(QIODevice::WriteOnly) || file.write(_data) != _data.size() || !file.commit()) {
        if (_error) {
            *_error = file.errorString();
        }
        return {};
    }
    return relative;
}

void CorkFile::trash(const QVector<CorkBoard::Item>& _items) const
{
    if (!m_open || _items.isEmpty()) {
        return;
    }
    QDir dir(m_project.path());
    dir.mkpath(ProjectFolder::kTrashFolder);
    QFile file(dir.filePath(QString("%1/corcho.jsonl").arg(ProjectFolder::kTrashFolder)));
    if (!file.open(QIODevice::Append)) {
        return;
    }
    const QString when = QDateTime::currentDateTime().toString(Qt::ISODate);
    for (const auto& item : _items) {
        auto object = itemObject(item);
        object["quitado"] = when;
        file.write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
    }
}

void CorkFile::trashThread(const CorkBoard::Thread& _thread) const
{
    if (!m_open) {
        return;
    }
    QDir dir(m_project.path());
    dir.mkpath(ProjectFolder::kTrashFolder);
    QFile file(dir.filePath(QString("%1/corcho.jsonl").arg(ProjectFolder::kTrashFolder)));
    if (!file.open(QIODevice::Append)) {
        return;
    }
    QJsonObject object;
    object["hilo"] = QJsonObject{ { "de", _thread.from }, { "a", _thread.to }, { "color", _thread.color.name() } };
    object["quitado"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
}
