#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QObject>

/**
 * Colores, tipografía y medidas, tomados del sistema de diseño de STARC
 * (corelib/ui/design_system en el fork) para que la ventana se sienta igual.
 */
class Theme : public QObject
{
    Q_OBJECT

public:
    enum class Mode { Dark, Light, Custom };
    enum class FontRole { H4, H5, H6, Subtitle1, Subtitle2, Body1, Body2, Button, Caption, Overline };

    struct Palette {
        QColor primary, accent, background, surface, error, shadow;
        QColor onPrimary, onAccent, onBackground, onSurface;
    };

    static Theme* instance();

    /** Registra las fuentes incluidas en la app. Llamar una vez al arrancar. */
    static void loadFonts();

    static const Palette& color();
    static QFont font(FontRole _role);
    /** Pone la letra a una etiqueta y le da alto para los acentos de las mayúsculas
     *  («DESCRIPCIÓN», «SOÑADO»): con el alto justo de la letra, Qt los corta. */
    static void setLabelFont(class QWidget* _label, FontRole _role);

    /**
     * Los formularios (fichas, pestaña del proyecto) con una sola regla de letra:
     *  - lo que se escribe, todo igual: formFieldFont (15 px, normal);
     *  - las etiquetas de cada campo: Overline (10 px, versalitas), con setLabelFont;
     *  - el nombre de la página: formTitleFont (24 px, medio);
     *  - el título de cada sección: formSectionFont (17 px, medio).
     * La negrita solo marca títulos; nunca lo que se escribe.
     */
    static QFont formFieldFont();
    static QFont formTitleFont();
    static QFont formSectionFont();
    /** La hoja de estilo de los campos de un formulario: cuadros, líneas y listas iguales. */
    static QString formFieldStyleSheet();
    /** Deja un menú como los de macOS: sin iconos (Qt se los pone a los de copiar y pegar). */
    static void tidyMenu(class QMenu* _menu);
    static QFont iconFont(int _pixelSize = 24);
    static Mode mode();
    static void setMode(Mode _mode);
    /** ¿El fondo es oscuro? (en el tema personalizado depende de los colores). */
    static bool isDark();

    /** El tema personalizado: los colores en el mismo orden y formato que STARC
     *  ("323740ffffff…": primario, sobre primario, acento, sobre acento, fondo, sobre fondo,
     *  superficie, sobre superficie, error…). */
    static Palette customPalette();
    static void setCustomPalette(const Palette& _palette);
    static QString paletteToString(const Palette& _palette);
    static Palette paletteFromString(const QString& _colors);
    /** El tema personalizado que se usaba en STARC (el fork o el original); vacío si no hay. */
    static QString starcCustomTheme();

    /** Una mezcla al 50 % entre dos colores (ColorHelper::colorBetween en STARC). */
    static QColor between(const QColor& _a, const QColor& _b);
    /** Un tono apenas distinto del dado (ColorHelper::nearby en STARC). */
    static QColor nearby(const QColor& _color);

    // Medidas (DesignSystem::layout en STARC).
    static constexpr int px4 = 4, px8 = 8, px12 = 12, px16 = 16, px24 = 24;
    static constexpr int cardRadius = 4;

    // Glifos de Material Design Icons que usa STARC.
    static constexpr auto kIconCreate = u8"\U000f0415";
    static constexpr auto kIconOpen = u8"\U000f0256";
    static constexpr auto kIconImport = u8"\U000f0220";
    static constexpr auto kIconBack = u8"\U000f004d";
    static constexpr auto kIconDots = u8"\U000f01d9";
    static constexpr auto kIconAlert = u8"\U000f05d6";
    // Los del árbol del proyecto, los mismos que STARC (Domain::iconForType en el fork).
    static constexpr auto kIconProject = u8"\U000f0ab7";
    static constexpr auto kIconTitlePage = u8"\U000f00be";
    static constexpr auto kIconScreenplay = u8"\U000F0FCE";
    static constexpr auto kIconNovel = u8"\U000F05DA";
    static constexpr auto kIconPoem = u8"\U000F0D2B"; // feather
    static constexpr auto kIconPdf = u8"\U000F0226"; // file-pdf-box
    static constexpr auto kIconText = u8"\U000F0BC2";
    static constexpr auto kIconCharacters = u8"\U000f0849";
    static constexpr auto kIconCharacter = u8"\U000f0004";
    static constexpr auto kIconLocations = u8"\U000F0DD4";
    static constexpr auto kIconLocation = u8"\U000f02dc";
    static constexpr auto kIconMemory = u8"\U000F09D1"; // brain
    static constexpr auto kIconExport = u8"\U000f0207";
    static constexpr auto kIconStatistics = u8"\U000f0127"; // el de STARC
    static constexpr auto kIconCorkBoard = u8"\U000f0403";  // chincheta
    static constexpr auto kIconSettings = u8"\U000f0493";

    /** Un glifo de Material Design Icons como icono, del color dado. */
    static QIcon glyphIcon(const char* _glyph, const QColor& _color, int _size = 20);

    /** Hoja de estilo para los widgets estándar, derivada de la paleta actual. */
    static QString styleSheet();

signals:
    void changed();

private:
    Theme() = default;
};
