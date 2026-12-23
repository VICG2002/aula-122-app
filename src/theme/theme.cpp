#include "theme.h"

#include "glass.h"

#include <QWidget>
#include <QMenu>
#include <QAction>

#include <QPainter>
#include <QPixmap>

#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHash>
#include <QSettings>
#include <QStyleHints>

namespace {

Theme::Palette paletteFor(Theme::Mode _mode)
{
    Theme::Palette p;
    if (_mode == Theme::Mode::Dark) {
        p.primary = QColor("#323740");
        p.accent = QColor("#5796ff");
        p.background = QColor("#272b34");
        p.surface = QColor("#22262e");
        p.error = QColor("#ff4e4e");
        p.shadow = QColor(0, 0, 0, int(0.68 * 255));
        p.onPrimary = QColor("#ffffff");
        p.onAccent = QColor("#f8f8f2");
        p.onBackground = QColor("#f8f8f2");
        p.onSurface = QColor("#f8f8f2");
    } else {
        p.primary = QColor("#e4e4e4");
        p.accent = QColor("#448aff");
        p.background = QColor("#ffffff");
        p.surface = QColor("#f3f3f3");
        p.error = QColor("#ec3740");
        p.shadow = QColor(0, 0, 0, int(0.36 * 255));
        p.onPrimary = QColor("#38393a");
        p.onAccent = QColor("#ffffff");
        p.onBackground = QColor("#000000");
        p.onSurface = QColor("#000000");
    }
    return p;
}

constexpr auto kModeKey = "apariencia/tema";
constexpr auto kCustomKey = "apariencia/personalizada";

Theme::Mode s_mode = Theme::Mode::Dark;
Theme::Palette s_palette = paletteFor(Theme::Mode::Dark);

Theme::Palette paletteForMode(Theme::Mode _mode)
{
    return _mode == Theme::Mode::Custom ? Theme::customPalette() : paletteFor(_mode);
}

void applyColorScheme()
{
    // Lo que dibuja macOS (barra de título, diálogos, menús) sigue al tema.
    if (auto hints = QGuiApplication::styleHints()) {
        hints->setColorScheme(Theme::isDark() ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    }
}

QFont makeFont(QFont::Weight _weight, int _pixelSize, qreal _letterSpacing,
               QFont::Capitalization _caps = QFont::MixedCase)
{
    QFont font;
    // Sin «Apple Color Emoji» en la lista: con ella macOS dibuja a veces «Ó» o «Ñ» sin el
    // acento. Los emojis igual se ven: el sistema los busca solo.
    font.setFamilies({ "Helvetica", "Helvetica Neue" });
    font.setWeight(_weight);
    font.setPixelSize(_pixelSize);
    font.setLetterSpacing(QFont::AbsoluteSpacing, _letterSpacing);
    font.setCapitalization(_caps);
    return font;
}

} // namespace

Theme* Theme::instance()
{
    static Theme theme;
    return &theme;
}

void Theme::loadFonts()
{
    // La interfaz usa Helvetica y los textos usan las tipografías del sistema (Courier New,
    // Times New Roman). Solo los íconos vienen dentro de la app.
    QFontDatabase::addApplicationFont(":/fonts/materialdesignicons.ttf");

    // La apariencia que se eligió la última vez (oscura si nunca se eligió).
    const QString saved = QSettings().value(kModeKey, "oscuro").toString();
    s_mode = saved == QLatin1String("claro")           ? Mode::Light
        : saved == QLatin1String("personalizado") ? Mode::Custom
                                                       : Mode::Dark;
    s_palette = paletteForMode(s_mode);
    applyColorScheme();
}

const Theme::Palette& Theme::color()
{
    return s_palette;
}

QFont Theme::font(FontRole _role)
{
    // Los mismos tamaños que DesignSystem::Font en STARC (Material Design), a escala 1.
    switch (_role) {
    case FontRole::H4:
        return makeFont(QFont::Normal, 34, 0.25);
    case FontRole::H5:
        return makeFont(QFont::Normal, 24, 0.0);
    case FontRole::H6:
        return makeFont(QFont::Medium, 20, 0.15);
    case FontRole::Subtitle1:
        return makeFont(QFont::Normal, 16, 0.15);
    case FontRole::Subtitle2:
        return makeFont(QFont::Medium, 14, 0.1);
    case FontRole::Body1:
        return makeFont(QFont::Normal, 16, 0.5);
    case FontRole::Body2:
        return makeFont(QFont::Normal, 14, 0.25);
    case FontRole::Button:
        return makeFont(QFont::Medium, 14, 1.25, QFont::AllUppercase);
    case FontRole::Caption:
        return makeFont(QFont::Normal, 12, 0.4);
    case FontRole::Overline:
        return makeFont(QFont::Normal, 11, 1.2, QFont::AllUppercase);
    }
    return makeFont(QFont::Normal, 14, 0.25);
}

void Theme::setLabelFont(QWidget* _label, FontRole _role)
{
    const QFont labelFont = font(_role);
    _label->setFont(labelFont);
    const QFontMetrics metrics(labelFont);
    // El acento de una mayúscula («É») sube más que la letra: aire arriba para que no se corte.
    const int air = std::max(3, metrics.height() / 3);
    _label->setContentsMargins(0, air, 0, 0);
    _label->setMinimumHeight(metrics.height() + air + 1);
}

QFont Theme::formFieldFont()
{
    return makeFont(QFont::Normal, 15, 0.0);
}

QFont Theme::formTitleFont()
{
    return makeFont(QFont::Medium, 24, 0.0);
}

QFont Theme::formSectionFont()
{
    return makeFont(QFont::Medium, 17, 0.1);
}

QString Theme::formFieldStyleSheet()
{
    const auto& c = s_palette;
    const QString box = QString("background: %1; color: %2; border: 1px solid %3;"
                                " border-radius: 14px; padding: 7px 12px;"
                                " selection-background-color: %4;")
                            .arg(c.surface.name(), c.onBackground.name(), nearby(c.surface).name(),
                                 c.accent.name());
    return QString("QLineEdit, QPlainTextEdit, QComboBox { %1 }"
                   "QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus { border-color: %2; }"
                   "QComboBox { padding-right: 28px; }"
                   "QComboBox::drop-down { border: none; width: 26px; }"
                   "QComboBox::down-arrow { image: url(:/images/flecha-abajo.png); width: 12px;"
                   " height: 12px; margin-right: 10px; }"
                   "QComboBox QAbstractItemView { background: transparent; color: %3; border: none; outline: none;"
                   " selection-background-color: %4; selection-color: %3; }")
        .arg(box, c.accent.name(), Glass::css(Glass::ink()), Glass::css(Glass::on()));
}

void Theme::tidyMenu(QMenu* _menu)
{
    for (auto action : _menu->actions()) {
        action->setIcon(QIcon());
        action->setIconVisibleInMenu(false);
        if (action->menu()) {
            tidyMenu(action->menu());
        }
    }
}

QFont Theme::iconFont(int _pixelSize)
{
    QFont font("Material Design Icons");
    font.setPixelSize(_pixelSize);
    return font;
}

QIcon Theme::glyphIcon(const char* _glyph, const QColor& _color, int _size)
{
    // El panel pide los mismos una y otra vez: se dibujan una sola.
    static auto& drawn = *new QHash<QString, QIcon>; // vive hasta que la app termina
    const QString key = QString("%1 %2 %3").arg(QString::fromUtf8(_glyph), _color.name(QColor::HexArgb))
                            .arg(_size);
    if (const auto found = drawn.constFind(key); found != drawn.cend()) {
        return found.value();
    }
    if (drawn.size() > 500) {
        drawn.clear(); // muchos cambios de color del tema
    }
    QIcon icon;
    for (const qreal ratio : { 1.0, 2.0 }) {
        QPixmap pixmap(QSize(_size, _size) * ratio);
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::TextAntialiasing);
        painter.setFont(iconFont(_size));
        painter.setPen(_color);
        painter.drawText(QRect(0, 0, _size, _size), Qt::AlignCenter, QString::fromUtf8(_glyph));
        painter.end();
        icon.addPixmap(pixmap, QIcon::Normal);
        icon.addPixmap(pixmap, QIcon::Selected);
        icon.addPixmap(pixmap, QIcon::Active);
    }
    drawn.insert(key, icon);
    return icon;
}

Theme::Mode Theme::mode()
{
    return s_mode;
}

void Theme::setMode(Mode _mode)
{
    if (_mode == s_mode) {
        return;
    }
    s_mode = _mode;
    s_palette = paletteForMode(_mode);
    QSettings().setValue(kModeKey, _mode == Mode::Light ? "claro"
                                       : _mode == Mode::Custom ? "personalizado"
                                                               : "oscuro");
    applyColorScheme();
    emit instance()->changed();
}

bool Theme::isDark()
{
    return s_palette.background.lightness() < 128;
}

QString Theme::paletteToString(const Palette& _palette)
{
    const QColor onError("#ffffff");
    const QColor onShadow("#ffffff");
    QString result;
    for (const QColor& color : { _palette.primary, _palette.onPrimary, _palette.accent, _palette.onAccent,
                                 _palette.background, _palette.onBackground, _palette.surface,
                                 _palette.onSurface, _palette.error, onError, QColor(_palette.shadow.rgb()),
                                 onShadow }) {
        result += color.name().mid(1);
    }
    return result;
}

Theme::Palette Theme::paletteFromString(const QString& _colors)
{
    Palette p = paletteFor(Mode::Dark);
    auto at = [&](int _index, QColor& _color) {
        const QString hex = _colors.mid(_index * 6, 6);
        const QColor color("#" + hex);
        if (hex.size() == 6 && color.isValid()) {
            _color = color;
        }
    };
    at(0, p.primary);
    at(1, p.onPrimary);
    at(2, p.accent);
    at(3, p.onAccent);
    at(4, p.background);
    at(5, p.onBackground);
    at(6, p.surface);
    at(7, p.onSurface);
    at(8, p.error);
    QColor shadow = p.shadow;
    at(10, shadow);
    p.shadow = QColor(shadow.red(), shadow.green(), shadow.blue(),
                      p.background.lightness() < 128 ? int(0.68 * 255) : int(0.36 * 255));
    return p;
}

Theme::Palette Theme::customPalette()
{
    const QString saved = QSettings().value(kCustomKey).toString();
    if (!saved.isEmpty()) {
        return paletteFromString(saved);
    }
    const QString starc = starcCustomTheme();
    return starc.isEmpty() ? paletteFor(Mode::Light) : paletteFromString(starc);
}

void Theme::setCustomPalette(const Palette& _palette)
{
    QSettings().setValue(kCustomKey, paletteToString(_palette));
    if (s_mode == Mode::Custom) {
        s_palette = customPalette();
        applyColorScheme();
        emit instance()->changed();
    }
}

QString Theme::starcCustomTheme()
{
    // STARC guarda sus ajustes con las claves en hexadecimal ("application/custom-theme").
    const QByteArray wanted = QByteArray("application/custom-theme").toHex();
    for (const QString& file : { "com.diez50-local.Diez50.plist", "com.storyapps-dev.Story Architect.plist",
                                 "dev.storyapps.starc.plist" }) {
        QSettings starc(QDir::homePath() + "/Library/Preferences/" + file, QSettings::NativeFormat);
        for (const QString& key : starc.allKeys()) {
            if (key.toLatin1() == wanted || key == QLatin1String("application/custom-theme")) {
                const QString colors = starc.value(key).toString();
                if (colors.size() >= 54) {
                    return colors;
                }
            }
        }
    }
    return {};
}

QColor Theme::between(const QColor& _a, const QColor& _b)
{
    return QColor((_a.red() + _b.red()) / 2, (_a.green() + _b.green()) / 2,
                  (_a.blue() + _b.blue()) / 2);
}

QColor Theme::nearby(const QColor& _color)
{
    return _color.lightness() < 128 ? _color.lighter(118) : _color.darker(106);
}

QString Theme::styleSheet()
{
    const auto& c = s_palette;
    const QString muted = between(c.onBackground, c.background).name();
    return QString(R"(
        QToolTip { color: %1; background: %2; border: none; padding: 6px 9px; }
        QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
        QScrollBar::handle:vertical { background: %3; border-radius: 4px; min-height: 32px; margin: 2px; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
        QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
        QScrollBar::handle:horizontal { background: %3; border-radius: 4px; min-width: 32px; margin: 2px; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
        QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }
        QLineEdit { color: %4; background: %5; border: none; border-bottom: 1px solid %3;
                    padding: 8px 4px; selection-background-color: %6; }
        QLineEdit:focus { border-bottom: 2px solid %6; }
        QMenu { color: @ink; background: transparent; border: none; padding: 9px 0; font-size: 13px; }
        QMenu::item { background: transparent; padding: 10px 34px 10px 16px; border-radius: 11px; margin: 1px 8px; min-width: 150px; }
        QMenu::icon { width: 0; }
        QMenu::item:selected { background: @on; }
        QMenu::item:disabled { color: @mute; }
        QMenu::item:disabled:selected { background: transparent; }
        QMenu::separator { height: 1px; background: @line; margin: 8px 24px; }
        QMenu::indicator { width: 14px; height: 14px; left: 9px; }
        QComboBox { combobox-popup: 0; }
        QComboBox QAbstractItemView { color: @ink; background: transparent; border: none; outline: none; padding: 6px; }
        QComboBox QAbstractItemView::item { min-height: 34px; padding: 0 14px; border-radius: 11px; }
        QComboBox QAbstractItemView::item:selected { background: @on; color: @ink; }
        QSplitter::handle { background: %7; }
    )")
        .arg(c.onPrimary.name(), c.primary.name(), muted, c.onBackground.name(),
             c.background.name(), c.accent.name(), c.surface.name())
        .replace(QLatin1String("@ink"), Glass::css(Glass::ink()))
        .replace(QLatin1String("@mute"), Glass::css(Glass::mute()))
        .replace(QLatin1String("@line"), Glass::css(Glass::line()))
        .replace(QLatin1String("@on"), Glass::css(Glass::on()));
}
