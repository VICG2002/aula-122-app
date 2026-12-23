#pragma once

/**
 * El sistema de los menús (el autor, 23-dic: «los menús deberían tener su propio sistema que les diga cómo comportarse»).
 * Aquí viven sus tiempos, sus orillas y sus reglas de convivencia; un menú nuevo no trae los suyos:
 *
 *  - Quién cede, qué cierra Esc y qué cierra un clic afuera lo decide `Menus::Keeper` (menus.h).
 *  - Todo lo que crece desde un botón es un `GlassPanel` y dice qué papel tiene (`GlassPanel::setRole`).
 *  - Los de clic derecho y los desplegables son ventanas de macOS aparte: los viste `GlassMenu`, con estos tiempos.
 *  - El tamaño y la orilla redonda los da `Widgets`; el color, `Glass`.
 */
namespace Menus {

// --- Tiempos (ms) -------------------------------------------------------------------------------
constexpr int kOpenMs = 420; //!< crecer desde el botón
constexpr int kCloseMs = 300; //!< volver a él
constexpr int kChangeMs = 340; //!< otro contenido en el mismo vidrio
constexpr int kSlideMs = 260; //!< la marca de lo elegido, de un renglón a otro
constexpr int kBarMs = 180; //!< una barra que cambia de ancho
constexpr int kBlendMs = 200; //!< fundir lo de atrás o lo de adentro
constexpr int kButtonMs = 240; //!< un botón redondo que aparece o se va
constexpr int kPopInMs = 120; //!< clic derecho y desplegables
constexpr int kPopOutMs = 130;

// --- Lugar --------------------------------------------------------------------------------------
/** El aire entre un menú y otro, y con la orilla de la ventana. */
constexpr int kMargin = 20;
/** De la orilla de arriba a las barras. */
constexpr int kBarTop = 14;
/** Entre una barra y la que se abre debajo de ella. */
constexpr int kBarGap = 8;
/** Entre los botones redondos de la esquina, que son un grupo. */
constexpr int kStack = 14;
/** Los tres botones de la ventana ocupan esto, arriba a la izquierda. */
constexpr int kWindowButtons = 84;

// --- Convivencia --------------------------------------------------------------------------------
enum class Role {
    None,
    Rail, //!< la cápsula: si se recoge, se lleva sus tarjetas
    Card, //!< una a la vez; la cierran Esc y un clic afuera
    Screen, //!< pantalla completa: ninguna tarjeta encima; la cierra Esc
    Drawer, //!< se queda abierto al trabajar; cede si no cabe junto a una tarjeta
};

} // namespace Menus
