#include "storage/marks.h"

#include "storage/safe_write.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>

#include <algorithm>

namespace {

QHash<QString, Marks*>& open()
{
    static QHash<QString, Marks*> all;
    return all;
}

QString newId()
{
    return QUuid::createUuid().toString(QUuid::Id128).left(12);
}

Mark fromJson(const QJsonObject& _object)
{
    Mark mark;
    mark.id = _object.value("id").toString();
    mark.color = _object.value("color").toString();
    mark.page = _object.value("pagina").toInt(_object.value("parrafo").toInt());
    mark.start = std::max(0, _object.value("inicio").toInt());
    mark.length = std::max(0, _object.value("largo").toInt());
    mark.text = _object.value("texto").toString();
    for (const auto& value : _object.value("trazos").toArray()) {
        const auto r = value.toArray();
        mark.strokes.append(QRectF(r.at(0).toDouble(), r.at(1).toDouble(), r.at(2).toDouble(), r.at(3).toDouble()));
    }
    return mark;
}

QJsonObject toJson(const Mark& _mark, bool _pdf)
{
    QJsonObject object { { "id", _mark.id }, { "color", _mark.color }, { _pdf ? "pagina" : "parrafo", _mark.page } };
    if (_mark.length > 0) {
        object.insert("inicio", _mark.start);
        object.insert("largo", _mark.length);
        object.insert("texto", _mark.text);
    }
    if (!_mark.strokes.isEmpty()) {
        const auto short2 = [](qreal _v) { return qRound(_v * 100) / 100.0; };
        QJsonArray strokes;
        for (const QRectF& r : _mark.strokes) {
            strokes.append(QJsonArray { short2(r.x()), short2(r.y()), short2(r.width()), short2(r.height()) });
        }
        object.insert("trazos", strokes);
    }
    return object;
}

int indexOf(const QVector<Mark>& _marks, const QString& _id)
{
    for (int i = 0; i < _marks.size(); ++i) {
        if (_marks.at(i).id == _id) {
            return i;
        }
    }
    return -1;
}

qreal area(const QVector<QRectF>& _rects)
{
    qreal sum = 0;
    for (const QRectF& r : _rects) {
        sum += r.width() * r.height();
    }
    return sum;
}

/** Cuánto de _part queda dentro de _whole, de 0 a 1. */
qreal covered(const QVector<QRectF>& _part, const QVector<QRectF>& _whole)
{
    qreal inside = 0;
    for (const QRectF& a : _part) {
        for (const QRectF& b : _whole) {
            const QRectF both = a & b;
            inside += both.width() * both.height();
        }
    }
    const qreal all = area(_part);
    return all > 0 ? inside / all : 0;
}

} // namespace

Marks* Marks::of(const QString& _projectPath)
{
    const QString key = QDir::cleanPath(_projectPath);
    if (auto found = open().value(key)) {
        return found;
    }
    auto marks = new Marks(key);
    open().insert(key, marks);
    return marks;
}

void Marks::drop(const QString& _projectPath)
{
    if (auto found = open().take(QDir::cleanPath(_projectPath))) {
        QString error;
        if (!found->save(&error)) {
            qWarning("Marcas sin guardar: %s", qUtf8Printable(error));
        }
        found->deleteLater();
    }
}

Marks::Marks(const QString& _projectPath)
    : m_path(QDir(_projectPath).filePath(kFile))
{
    QString error;
    if (read(&m_files, nullptr, &error)) {
        m_onDisk = m_files;
    } else {
        qWarning("%s", qUtf8Printable(error)); // no se pisa: save() vuelve a mirar
    }
}

bool Marks::read(QHash<QString, QVector<Mark>>* _files, QJsonObject* _rest, QString* _error,
                 std::optional<QByteArray>* _raw) const
{
    QFile file(m_path);
    if (!file.exists()) {
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        *_error = QCoreApplication::translate("Marks", "No se pudo leer %1: %2").arg(m_path, file.errorString());
        return false;
    }
    QJsonParseError parse;
    const QByteArray bytes = file.readAll();
    if (_raw) {
        *_raw = bytes;
    }
    const auto document = QJsonDocument::fromJson(bytes, &parse);
    if (file.error() != QFileDevice::NoError || parse.error != QJsonParseError::NoError || !document.isObject()) {
        *_error = QCoreApplication::translate("Marks", "%1 está dañado: no se cambia.").arg(m_path);
        return false;
    }
    const QJsonObject all = document.object().value("archivos").toObject();
    for (auto it = all.begin(); it != all.end(); ++it) {
        QVector<Mark> marks;
        for (const auto& value : it.value().toArray()) {
            Mark mark = fromJson(value.toObject());
            if (mark.id.isEmpty()) {
                mark.id = newId();
            }
            marks.append(mark);
        }
        _files->insert(it.key(), marks);
    }
    if (_rest) {
        *_rest = document.object();
    }
    return true;
}

bool Marks::save(QString* _error)
{
    if (m_dirty.isEmpty()) {
        return true;
    }
    QString error;
    const auto fail = [&] {
        if (_error) {
            *_error = error;
        }
        emit failed(error);
        return false;
    };
    QStringList news;
    // Si otro programa las cambia a la vez, se vuelven a leer y se suman otra vez.
    auto result = SafeWrite::Result::Changed;
    for (int i = 0; i < 5 && result == SafeWrite::Result::Changed; ++i) {
        QHash<QString, QVector<Mark>> disk;
        QJsonObject whole;
        std::optional<QByteArray> seen;
        if (!read(&disk, &whole, &error, &seen)) {
            return fail();
        }
        for (auto it = disk.begin(); it != disk.end(); ++it) {
            const auto known = m_onDisk.value(it.key());
            if (it.value() == known) {
                continue;
            }
            if (!m_dirty.contains(it.key())) {
                m_files.insert(it.key(), it.value());
                news.append(it.key());
                continue;
            }
            // Cambió aquí y fuera: a lo de aquí se le suma lo que otro puso. Nunca se pierde una marca.
            for (const Mark& mark : it.value()) {
                if (indexOf(known, mark.id) < 0 && indexOf(m_files.value(it.key()), mark.id) < 0) {
                    m_files[it.key()].append(mark);
                    news.append(it.key());
                }
            }
        }
        QJsonObject files;
        for (auto it = m_files.cbegin(); it != m_files.cend(); ++it) {
            if (it.value().isEmpty()) {
                continue;
            }
            QJsonArray marks;
            for (const Mark& mark : it.value()) {
                marks.append(toJson(mark, it.key().endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive)));
            }
            files.insert(it.key(), marks);
        }
        whole.insert("archivos", files);
        QDir().mkpath(QFileInfo(m_path).path());
        result = SafeWrite::replace(m_path, QJsonDocument(whole).toJson(), seen, &error);
    }
    if (result != SafeWrite::Result::Written) {
        error = tr("No se pudo guardar lo subrayado: %1").arg(error);
        return fail();
    }
    m_onDisk = m_files;
    m_dirty.clear();
    news.removeDuplicates();
    for (const QString& file : std::as_const(news)) {
        ++m_versions[file];
        emit changed(file);
    }
    return true;
}

void Marks::touched(const QString& _file)
{
    m_dirty.insert(_file);
    ++m_versions[_file];
    save();
    emit changed(_file);
}

void Marks::remember(const Change& _change)
{
    m_undo[_change.file].append(_change);
    m_redo.remove(_change.file);
}

Marks::Change Marks::paint(const QString& _file, const Mark& _stroke, const Shape& _shape)
{
    Change change { _file, {}, {} };
    const auto now = marks(_file);
    if (_stroke.length <= 0) {
        if (area(_stroke.strokes) <= 0) {
            return change;
        }
        bool same = false;
        for (const Mark& mark : now) {
            if (mark.page != _stroke.page || mark.length > 0) {
                continue;
            }
            const bool again = mark.color == _stroke.color && covered(_stroke.strokes, mark.strokes) > 0.7;
            if (again || covered(mark.strokes, _stroke.strokes) > 0.7) {
                change.removed.append(mark);
                same = same || again;
            }
        }
        if (!same) {
            change.added.append(_stroke);
        }
    } else {
        // ¿Todo el tramo está ya de este color? Entonces se quita.
        QVector<bool> already(_stroke.length, false);
        for (const Mark& mark : now) {
            if (mark.page == _stroke.page && mark.color == _stroke.color) {
                for (int i = std::max(mark.start, _stroke.start); i < std::min(mark.end(), _stroke.end()); ++i) {
                    already[i - _stroke.start] = true;
                }
            }
        }
        const bool clear = !already.contains(false);
        int from = _stroke.start, to = _stroke.end();
        for (const Mark& mark : now) {
            if (mark.page != _stroke.page || mark.length <= 0) {
                continue;
            }
            const bool joins = !clear && mark.color == _stroke.color && mark.start <= _stroke.end() && mark.end() >= _stroke.start;
            const bool cut = mark.start < _stroke.end() && mark.end() > _stroke.start;
            if (!joins && !cut) {
                continue;
            }
            change.removed.append(mark);
            if (joins) {
                from = std::min(from, mark.start); // del mismo color y juntas: una sola
                to = std::max(to, mark.end());
                continue;
            }
            for (const auto& [a, b] : { std::pair { mark.start, _stroke.start }, { _stroke.end(), mark.end() } }) {
                if (a < b) {
                    Mark rest = _shape(mark.page, a, b - a);
                    rest.color = mark.color;
                    change.added.append(rest);
                }
            }
        }
        if (!clear) {
            Mark whole = from == _stroke.start && to == _stroke.end() ? _stroke : _shape(_stroke.page, from, to - from);
            whole.color = _stroke.color;
            change.added.append(whole);
        }
    }
    for (Mark& mark : change.added) {
        mark.id = newId();
    }
    if (!change.isEmpty()) {
        apply(change, false);
        remember(change);
    }
    return change;
}

Marks::Change Marks::erase(const QString& _file, const QString& _id)
{
    Change change { _file, {}, {} };
    const auto now = marks(_file);
    if (const int at = indexOf(now, _id); at >= 0) {
        change.removed.append(now.at(at));
        apply(change, false);
        remember(change);
    }
    return change;
}

bool Marks::apply(const Change& _change, bool _back)
{
    const auto& out = _back ? _change.added : _change.removed;
    const auto& in = _back ? _change.removed : _change.added;
    auto now = marks(_change.file);
    bool any = false;
    for (const Mark& mark : out) {
        if (const int at = indexOf(now, mark.id); at >= 0) {
            now.removeAt(at);
            any = true;
        }
    }
    for (const Mark& mark : in) {
        if (indexOf(now, mark.id) < 0) {
            now.append(mark);
            any = true;
        }
    }
    if (any) {
        m_files.insert(_change.file, now);
        touched(_change.file);
    }
    return any;
}

bool Marks::undo(const QString& _file)
{
    // Lo que ya se deshizo desde el corcho no cuenta: se sigue con el paso anterior.
    while (!m_undo.value(_file).isEmpty()) {
        const Change step = m_undo[_file].takeLast();
        m_redo[_file].append(step);
        if (apply(step, true)) {
            return true;
        }
    }
    return false;
}

bool Marks::redo(const QString& _file)
{
    while (!m_redo.value(_file).isEmpty()) {
        const Change step = m_redo[_file].takeLast();
        m_undo[_file].append(step);
        if (apply(step, false)) {
            return true;
        }
    }
    return false;
}

Marks::Change Marks::setMarks(const QString& _file, const QVector<Mark>& _marks)
{
    auto fresh = _marks;
    const auto before = marks(_file);
    const auto same = [](const Mark& _a, const Mark& _b) {
        return _a.page == _b.page && _a.start == _b.start && _a.length == _b.length && _a.color == _b.color && _a.text == _b.text;
    };
    bool equal = fresh.size() == before.size();
    for (int i = 0; i < fresh.size(); ++i) {
        // La misma marca conserva su nombre aunque se haya corrido de lugar.
        for (const Mark& mark : before) {
            if (same(mark, fresh.at(i))) {
                fresh[i].id = mark.id;
                break;
            }
        }
        if (fresh.at(i).id.isEmpty()) {
            fresh[i].id = newId();
        }
        equal = equal && same(fresh.at(i), before.at(i));
    }
    Change change { _file, {}, {} };
    if (equal) {
        return change;
    }
    for (const Mark& mark : before) {
        if (indexOf(fresh, mark.id) < 0) {
            change.removed.append(mark);
        }
    }
    for (const Mark& mark : std::as_const(fresh)) {
        if (indexOf(before, mark.id) < 0) {
            change.added.append(mark);
        }
    }
    m_files.insert(_file, fresh);
    touched(_file);
    return change;
}
