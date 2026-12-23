#include "ficha.h"

#include "storage/project_folder.h"

#include <QObject>
#include <QStringList>

namespace Ficha {

namespace {

Field shortField(const QString& _key, const QString& _label)
{
    return { _key, _label, true, false };
}

Field text(const QString& _key, const QString& _label)
{
    return { _key, _label, false, true };
}

QString normalized(const QString& _label)
{
    return _label.simplified().toLower();
}

} // namespace

QVector<Section> sections(Type _type)
{
    if (_type == Type::Location) {
        return {
            { QObject::tr("Información básica"),
              { shortField("rol", QObject::tr("Rol en la historia")),
                text("descripcion_breve", QObject::tr("Descripción en una frase")),
                text("descripcion", QObject::tr("Descripción larga")) } },
            { QObject::tr("Información sobre los sentidos"),
              { text("vista", QObject::tr("Vista")), text("olor", QObject::tr("Olor")),
                text("sonido", QObject::tr("Sonido")), text("sabor", QObject::tr("Sabor")),
                text("tacto", QObject::tr("Tacto")) } },
            { QObject::tr("Información geográfica"),
              { text("ubicacion", QObject::tr("Localización")), text("clima", QObject::tr("Clima")),
                text("referencia", QObject::tr("Punto de referencia")),
                text("cercanos", QObject::tr("Lugares cercanos")) } },
            { QObject::tr("Información de contexto"), { text("historia", QObject::tr("Historia")) } },
        };
    }
    return {
        { QObject::tr("Información básica"),
          { shortField("rol", QObject::tr("Rol en la historia")),
            shortField("edad", QObject::tr("Edad")), shortField("genero", QObject::tr("Género")),
            text("descripcion_breve", QObject::tr("Descripción en una frase")),
            text("descripcion", QObject::tr("Descripción larga")),
            text("reparto_sonado", QObject::tr("Reparto soñado")) } },
        { QObject::tr("Información de la historia"),
          { text("meta_corto", QObject::tr("Meta a corto plazo")),
            text("meta_largo", QObject::tr("Meta a largo plazo")),
            text("creencias_iniciales", QObject::tr("Creencias iniciales")),
            text("creencias_cambiadas", QObject::tr("Creencias cambiadas")),
            text("que_lo_cambia", QObject::tr("¿Qué lo lleva a cambiar?")),
            text("primera_aparicion", QObject::tr("Primera aparición")),
            text("participacion", QObject::tr("Participación en la trama")),
            text("conflicto", QObject::tr("Conflicto")),
            text("momento_decisivo", QObject::tr("Momento más decisivo")) } },
        { QObject::tr("Información personal"),
          { text("nombre_real", QObject::tr("Nombre real")),
            text("nacimiento_fecha", QObject::tr("Fecha de nacimiento")),
            text("nacimiento_lugar", QObject::tr("Lugar de nacimiento")),
            text("pais", QObject::tr("País")), text("firma", QObject::tr("Firma")),
            text("etnia", QObject::tr("Etnia/raza")), text("familia", QObject::tr("Familia")) } },
        { QObject::tr("Información física"),
          { text("altura", QObject::tr("Altura")), text("peso", QObject::tr("Peso")),
            text("cuerpo", QObject::tr("Cuerpo")), text("piel", QObject::tr("Color de piel")),
            text("cabello_estilo", QObject::tr("Estilo de cabello")),
            text("cabello_color", QObject::tr("Color de cabello")),
            text("ojos_forma", QObject::tr("Forma de los ojos")),
            text("ojos_color", QObject::tr("Color de ojos")),
            text("rostro", QObject::tr("Forma del rostro")),
            text("rasgo_distintivo", QObject::tr("Característica distintiva")),
            text("otros_rasgos", QObject::tr("Otras características faciales")),
            text("postura", QObject::tr("Postura")),
            text("otra_apariencia", QObject::tr("Otra apariencia física")) } },
        { QObject::tr("Información sobre la vida"),
          { text("habilidades", QObject::tr("Habilidades")),
            text("como_las_desarrollo", QObject::tr("¿Cómo se desarrollaron las habilidades?")),
            text("incompetencia", QObject::tr("Incompetencia")),
            text("fortaleza", QObject::tr("Fortaleza/talento")),
            text("debilidades", QObject::tr("Debilidades")), text("hobbies", QObject::tr("Hobbies")),
            text("habitos", QObject::tr("Hábitos")), text("salud", QObject::tr("Salud")),
            text("forma_de_hablar", QObject::tr("Forma de hablar")),
            text("mascota", QObject::tr("Mascota")), text("vestimenta", QObject::tr("Vestimenta")),
            text("siempre_carga", QObject::tr("Algo que siempre carga consigo/armas/herramientas")),
            text("accesorios", QObject::tr("Accesorios")),
            text("residencia", QObject::tr("Zona de residencia/entorno")),
            text("hogar", QObject::tr("Descripción del hogar")),
            text("vecindario", QObject::tr("Vecindario")),
            text("organizacion", QObject::tr("Organización implicada")),
            text("ingresos", QObject::tr("Ingresos")),
            text("trabajo", QObject::tr("Trabajo/ocupación")),
            text("puesto", QObject::tr("Rango/puesto de trabajo")),
            text("satisfaccion_laboral", QObject::tr("Satisfacción con el empleo")) } },
        { QObject::tr("Actitudes"),
          { text("personalidad", QObject::tr("Personalidad")), text("moral", QObject::tr("Moral")),
            text("motivacion", QObject::tr("Motivación")),
            text("desalientos", QObject::tr("Desalientos")),
            text("filosofia", QObject::tr("Filosofía")),
            text("mayor_miedo", QObject::tr("Mayor miedo")),
            text("autocontrol", QObject::tr("Autocontrol")),
            text("inteligencia", QObject::tr("Nivel de inteligencia")),
            text("confianza", QObject::tr("Nivel de confianza")) } },
        { QObject::tr("Biografía"),
          { text("infancia", QObject::tr("Infancia")),
            text("evento_pasado", QObject::tr("Evento pasado importante")),
            text("mejor_logro", QObject::tr("Mejor logro")),
            text("otros_logros", QObject::tr("Otros logros")),
            text("peor_momento", QObject::tr("Peor momento")), text("fallas", QObject::tr("Fallas")),
            text("secretos", QObject::tr("Secretos")),
            text("mejores_memorias", QObject::tr("Mejores memorias")),
            text("peores_memorias", QObject::tr("Peores memorias")) } },
        { QObject::tr("Relaciones"), { text("relaciones", QObject::tr("Relaciones")) } },
    };
}

QStringList options(Type _type, const QString& _key)
{
    if (_key == QLatin1String("rol")) {
        return _type == Type::Character
            ? QStringList{ QObject::tr("principal"), QObject::tr("secundario"),
                           QObject::tr("terciario"), QObject::tr("sin definir") }
            : QStringList{ QObject::tr("principal"), QObject::tr("secundaria"),
                           QObject::tr("terciaria"), QObject::tr("sin definir") };
    }
    if (_key == QLatin1String("genero") && _type == Type::Character) {
        return { QObject::tr("masculino"), QObject::tr("femenino"), QObject::tr("otro"),
                 QObject::tr("sin definir") };
    }
    return {};
}

Data parse(Type _type, const QString& _markdown)
{
    Data data;
    QMap<QString, QString> byLabel; // etiqueta normalizada → clave
    for (const auto& section : sections(_type)) {
        for (const auto& field : section.fields) {
            if (field.inFrontmatter) {
                const QString value = ProjectFolder::frontmatterValue(_markdown, field.key);
                if (!value.isEmpty()) {
                    data.values.insert(field.key, value);
                }
            } else {
                byLabel.insert(normalized(field.label), field.key);
            }
        }
    }

    // El cuerpo, sin frontmatter.
    QStringList lines = _markdown.split('\n');
    if (!lines.isEmpty() && lines.first().trimmed() == QLatin1String("---")) {
        int end = 1;
        while (end < lines.size() && lines.at(end).trimmed() != QLatin1String("---")) {
            ++end;
        }
        lines = lines.mid(end + 1);
    }
    QString currentLabel;
    QStringList current;
    QStringList preamble;
    bool titleSeen = false;
    auto flush = [&] {
        if (currentLabel.isNull()) {
            return;
        }
        QString text = current.join('\n').trimmed();
        const QString key = byLabel.value(normalized(currentLabel));
        if (!key.isEmpty()) {
            if (!text.isEmpty()) {
                data.values.insert(key, text);
            }
        } else {
            data.extra.append({ currentLabel, text });
        }
        current.clear();
    };
    for (const QString& line : std::as_const(lines)) {
        if (line.startsWith(QLatin1String("## "))) {
            flush();
            currentLabel = line.mid(3).trimmed();
            continue;
        }
        if (currentLabel.isNull()) {
            if (!titleSeen && line.startsWith(QLatin1String("# "))) {
                titleSeen = true;
                continue;
            }
            preamble.append(line);
        } else {
            current.append(line);
        }
    }
    flush();
    data.preamble = preamble.join('\n').trimmed();
    return data;
}

QString write(Type _type, const QString& _name, const Data& _data, const QString& _original)
{
    // Frontmatter: lo que había, con los campos cortos de la plantilla puestos o quitados.
    QString header = _original;
    if (!header.trimmed().startsWith(QLatin1String("---"))) {
        header.clear();
    }
    QString out = header.isEmpty() ? QString() : header;
    QStringList body;
    for (const auto& section : sections(_type)) {
        for (const auto& field : section.fields) {
            const QString value = _data.values.value(field.key).trimmed();
            if (field.inFrontmatter) {
                out = ProjectFolder::withFrontmatterValue(out, field.key, value.simplified());
            } else if (!value.isEmpty()) {
                body.append("## " + field.label + "\n" + value);
            }
        }
    }
    for (const auto& [label, text] : _data.extra) {
        body.append("## " + label + (text.isEmpty() ? QString() : "\n" + text));
    }

    // Solo el frontmatter de lo que había (el cuerpo se reescribe entero).
    QString frontmatter;
    if (out.startsWith(QLatin1String("---"))) {
        const int end = out.indexOf(QLatin1String("\n---"), 3);
        if (end > 0) {
            // Sin ningún dato dentro, no se deja un encabezado vacío.
            if (!out.mid(3, end - 3).trimmed().isEmpty()) {
                frontmatter = out.left(end + 4).trimmed() + "\n";
            }
        }
    }
    QString result = frontmatter + "# " + _name.simplified() + "\n";
    if (!_data.preamble.isEmpty()) {
        result += "\n" + _data.preamble + "\n";
    }
    for (const QString& part : std::as_const(body)) {
        result += "\n" + part + "\n";
    }
    return result;
}

} // namespace Ficha
