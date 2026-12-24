#include "memory_tidy.h"

#include "document/ficha.h"

#include <QFileInfo>
#include <QObject>

#include <algorithm>

namespace MemoryTidy {

namespace {

Ficha::Type typeOf(const QString& _folder)
{
    return _folder == QLatin1String(ProjectFolder::kCharactersFolder) ? Ficha::Type::Character
                                                                      : Ficha::Type::Location;
}

int accented(const QString& _name)
{
    return int(std::count_if(_name.begin(), _name.end(),
                             [](QChar _c) { return _c.unicode() > 127 || _c == ' '; }));
}

QString titleOf(const QString& _file)
{
    return QFileInfo(_file).completeBaseName();
}

} // namespace

bool hasData(const Ficha::Data& _data)
{
    if (!_data.values.isEmpty() || !_data.preamble.trimmed().isEmpty()) {
        return true;
    }
    for (const auto& [label, text] : _data.extra) {
        if (!text.trimmed().isEmpty()) {
            return true;
        }
    }
    return false;
}

Plan plan(const ProjectFolder& _project)
{
    Plan result;
    // Todas las versiones de todos los guiones; la vigente aparte.
    QVector<QVector<Manuscript::Paragraph>> screenplays;
    QVector<Manuscript::Paragraph> current;
    const QString currentFile = _project.currentScreenplayFile();
    bool allRead = true; // un guion que no se pudo leer no prueba que una ficha sobre
    for (const auto& group : _project.documentGroups()) {
        if (group.kind != Manuscript::Kind::Screenplay) {
            continue;
        }
        for (const auto& version : group.versions) {
            QString error;
            screenplays.append(Manuscript::parse(Manuscript::Kind::Screenplay,
                                                 _project.readDocument(version.file, &error)));
            allRead = allRead && error.isEmpty();
            if (version.file == currentFile) {
                current = screenplays.last();
            }
        }
    }

    for (const QString& folder : { QString(ProjectFolder::kCharactersFolder),
                                   QString(ProjectFolder::kLocationsFolder) }) {
        const auto entries = _project.memoryEntries(folder);
        QStringList names;
        for (const auto& entry : entries) {
            names.append(entry.title);
        }
        // Cuánto aparece cada nombre: en el vigente y en todas las versiones. Se cuenta cada
        // nombre por separado para saber cuál de los duplicados usa el guion.
        QHash<QString, int> inCurrent;
        QHash<QString, int> inAny;
        for (const QString& name : std::as_const(names)) {
            const QString key = name.simplified().toUpper();
            auto add = [&](const QVector<Manuscript::Paragraph>& _screenplay, QHash<QString, int>& _into) {
                const auto counts = ProjectFolder::countAppearances(_screenplay, folder, { name });
                const auto count = counts.value(key);
                _into[name] += count.total() + count.scenes;
            };
            add(current, inCurrent);
            for (const auto& screenplay : std::as_const(screenplays)) {
                add(screenplay, inAny);
            }
        }

        QHash<QString, QVector<ProjectFolder::Document>> byKey;
        QStringList order;
        for (const auto& entry : entries) {
            const QString key = ProjectFolder::nameKey(entry.title);
            if (!byKey.contains(key)) {
                order.append(key);
            }
            byKey[key].append(entry);
        }
        for (const QString& key : std::as_const(order)) {
            auto group = byKey.value(key);
            QHash<QString, bool> data;
            for (const auto& entry : group) {
                // Una foto también es un dato. Y una ficha que no se pudo leer no está vacía.
                QString error;
                const QString text = _project.readDocument(entry.file, &error);
                data.insert(entry.file,
                            !error.isEmpty() || !_project.memoryPhotoPath(entry.file).isEmpty()
                                || hasData(Ficha::parse(typeOf(folder), text)));
            }
            if (key.isEmpty() || ProjectFolder::isScreenplayTerm(group.first().title)) {
                // Sin letras, o una palabra del oficio (FIN, CORTE A): sale lo que esté vacío.
                for (const auto& entry : group) {
                    if (!data.value(entry.file)) {
                        result.discards.append(entry.file);
                    }
                }
                continue;
            }
            std::stable_sort(group.begin(), group.end(),
                             [&](const ProjectFolder::Document& _a, const ProjectFolder::Document& _b) {
                                 auto score = [&](const ProjectFolder::Document& _d) {
                                     return std::make_tuple(data.value(_d.file),
                                                            inCurrent.value(_d.title),
                                                            inAny.value(_d.title),
                                                            accented(_d.title));
                                 };
                                 return score(_a) > score(_b);
                             });
            const auto& keep = group.first();
            bool anyData = false;
            int anyUse = 0;
            for (const auto& entry : group) {
                anyData = anyData || data.value(entry.file);
                anyUse += inAny.value(entry.title);
            }
            if (!anyData && anyUse == 0 && allRead) {
                for (const auto& entry : group) {
                    result.discards.append(entry.file);
                }
                continue;
            }
            if (group.size() > 1) {
                Merge merge{ keep.file, {} };
                for (int i = 1; i < group.size(); ++i) {
                    merge.others.append(group.at(i).file);
                }
                result.merges.append(merge);
            }
        }
    }
    return result;
}

QStringList describe(const Plan& _plan)
{
    QStringList lines;
    for (const auto& merge : _plan.merges) {
        QStringList others;
        for (const QString& file : merge.others) {
            others.append("«" + titleOf(file) + "»");
        }
        lines.append(QObject::tr("Juntar %1 en «%2»").arg(others.join(", "), titleOf(merge.keep)));
    }
    for (const QString& file : _plan.discards) {
        lines.append(QObject::tr("A la papelera: «%1» (vacía y en ningún guion)").arg(titleOf(file)));
    }
    return lines;
}

bool apply(const ProjectFolder& _project, const Plan& _plan, QString* _error)
{
    for (const auto& merge : _plan.merges) {
        const QString folder = merge.keep.section('/', 0, 0);
        const auto type = typeOf(folder);
        // Si alguna no se pudo leer, no se toca ninguna: escribir ahora borraría lo que dice.
        QString error;
        const QString original = _project.readDocument(merge.keep, &error);
        QHash<QString, QString> texts;
        for (const QString& file : merge.others) {
            if (error.isEmpty()) {
                texts.insert(file, _project.readDocument(file, &error));
            }
        }
        if (!error.isEmpty()) {
            if (_error) {
                *_error = error;
            }
            return false;
        }
        auto data = Ficha::parse(type, original);
        // Las etiquetas de los campos, para nombrar un valor distinto que llega de la otra.
        QHash<QString, QString> labels;
        for (const auto& section : Ficha::sections(type)) {
            for (const auto& field : section.fields) {
                labels.insert(field.key, field.label);
            }
        }
        bool changed = false;
        for (const QString& file : merge.others) {
            const auto other = Ficha::parse(type, texts.value(file));
            const QString from = titleOf(file);
            for (auto it = other.values.cbegin(); it != other.values.cend(); ++it) {
                const QString mine = data.values.value(it.key());
                if (mine.isEmpty()) {
                    data.values.insert(it.key(), it.value());
                    changed = true;
                } else if (mine != it.value()) {
                    data.extra.append({ QObject::tr("%1 (de %2)").arg(labels.value(it.key()), from),
                                        it.value() });
                    changed = true;
                }
            }
            if (!other.preamble.isEmpty()) {
                data.preamble = data.preamble.isEmpty() ? other.preamble
                                                        : data.preamble + "\n\n" + other.preamble;
                changed = true;
            }
            for (const auto& extra : other.extra) {
                data.extra.append(extra);
                changed = true;
            }
        }
        if (changed) {
            std::optional<QByteArray> seen;
            const bool same = _project.readDocument(merge.keep, nullptr, &seen) == original;
            const auto result = same
                ? _project.replaceDocument(merge.keep, Ficha::write(type, titleOf(merge.keep), data, original),
                                           seen, _error)
                : SafeWrite::Result::Changed;
            if (result == SafeWrite::Result::Changed && _error) {
                *_error = QObject::tr("La ficha «%1» cambió mientras se ordenaba: no se tocó.")
                              .arg(titleOf(merge.keep));
            }
            if (result != SafeWrite::Result::Written) {
                return false;
            }
        }
        for (const QString& file : merge.others) {
            // La foto se queda con la ficha que sigue, si esa no tiene.
            const QString photo = _project.memoryPhotoPath(file);
            if (!photo.isEmpty() && _project.memoryPhotoPath(merge.keep).isEmpty()
                && !_project.setMemoryPhoto(merge.keep, photo, _error)) {
                return false;
            }
            if (!_project.removeDocument(file, _error)) {
                return false;
            }
        }
    }
    for (const QString& file : _plan.discards) {
        if (!_project.removeDocument(file, _error)) {
            return false;
        }
    }
    return true;
}

} // namespace MemoryTidy
