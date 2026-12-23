#include "widgets.h"

#include <QCoreApplication>
#include <QSettings>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace Widgets {

namespace {

constexpr auto kHiddenKey = "widget/ocultos";
constexpr auto kSizeKey = "widget/tamano";

Step& current()
{
    static Step step = [] {
        const QString size = QSettings().value(kSizeKey).toString();
        return size == "chico" ? Step::Small : size == "grande" ? Step::Large : Step::Medium;
    }();
    return step;
}

QSet<QString>& hidden()
{
    static QSet<QString> ids = [] {
        const QStringList saved = QSettings().value(kHiddenKey).toStringList();
        return QSet<QString>(saved.cbegin(), saved.cend());
    }();
    return ids;
}

void save()
{
    QStringList ids(hidden().cbegin(), hidden().cend());
    ids.sort();
    QSettings().setValue(kHiddenKey, ids);
    emit Notifier::instance()->changed();
}

QString tr(const char* _text)
{
    return QCoreApplication::translate("Widgets", _text);
}

} // namespace

Notifier* Notifier::instance()
{
    static Notifier notifier;
    return &notifier;
}

Step step()
{
    return current();
}

void setStep(Step _step)
{
    if (_step == current()) {
        return;
    }
    current() = _step;
    QSettings().setValue(kSizeKey, _step == Step::Small ? "chico" : _step == Step::Large ? "grande" : "mediano");
    emit Notifier::instance()->changed();
}

qreal factor()
{
    return step() == Step::Small ? 0.84 : step() == Step::Large ? 1.2 : 1.0;
}

int px(int _medium)
{
    const qreal exact = _medium * factor();
    // Las medidas grandes, pares: una cápsula y lo que lleva centrado caen en puntos enteros.
    return _medium >= 24 ? int(std::lround(exact / 2)) * 2 : int(std::lround(exact));
}

QSize px(int _width, int _height)
{
    return { int(std::lround(_width * factor())), int(std::lround(_height * factor())) };
}

QFont font(Theme::FontRole _role)
{
    QFont font = Theme::font(_role);
    const qreal scale = factor(); // la letra, igual que la barra
    if (font.pixelSize() > 0) {
        font.setPixelSize(std::max(9, int(std::lround(font.pixelSize() * scale))));
    } else {
        font.setPointSizeF(font.pointSizeF() * scale);
    }
    return font;
}

qreal iconRatio()
{
    return 2 * std::max<qreal>(1, factor());
}

const QList<Group>& groups()
{
    static const QList<Group> all = {
        { tr("Hojas"),
          { { "hojas/buscar", tr("Buscar") },
            { "hojas/bloque", tr("Tipo de bloque") },
            { "hojas/letra", tr("Letra y alineación") },
            { "hojas/marcatextos", tr("Marcatextos") },
            { "hojas/guardado", tr("Disquete de guardado") } } },
        { tr("Corcho"),
          { { "corcho/postit", tr("Post-it") },
            { "corcho/ficha", tr("Ficha en blanco") },
            { "corcho/ficha-cuadricula", tr("Ficha con cuadrícula") },
            { "corcho/ficha-renglones", tr("Ficha con renglones") },
            { "corcho/foto", tr("Fotos") },
            { "corcho/chincheta", tr("Chincheta suelta") },
            { "corcho/marcatextos", tr("Marcatextos") },
            { "corcho/zoom", tr("Zoom") },
            { "corcho/guardado", tr("Disquete de guardado") } } },
        { tr("Corcho, con algo elegido"),
          { { "elegido/color", tr("Color") },
            { "elegido/tipo", tr("Rayado, y cambiar entre post-it y ficha") },
            { "elegido/tipografia", tr("Tipografía") },
            { "elegido/cuerpo", tr("Tamaño de la letra") },
            { "elegido/enfasis", tr("Negrita, itálica y subrayado") },
            { "elegido/alineacion", tr("Alineación") },
            { "elegido/recortar", tr("Recortar foto") },
            { "elegido/escribir", tr("Escribir debajo de la foto") },
            { "elegido/paginas", tr("Página de una hoja") },
            { "elegido/tamano", tr("Tamaño del papel") } } },
        { tr("Proyectos"),
          { { "proyectos/crear", tr("Crear proyecto") },
            { "proyectos/importar", tr("Importar") },
            { "proyectos/tapete", tr("Color del tapete") },
            { "proyectos/color", tr("Color de la carpeta") } } },
    };
    return all;
}

bool shown(const QString& _id)
{
    return !hidden().contains(_id);
}

void setShown(const QString& _id, bool _shown)
{
    if (shown(_id) == _shown) {
        return;
    }
    if (_shown) {
        hidden().remove(_id);
    } else {
        hidden().insert(_id);
    }
    save();
}

void showAll()
{
    if (!hidden().isEmpty()) {
        hidden().clear();
        save();
    }
}

} // namespace Widgets
