#pragma once

class QWidget;

/**
 * La ventana sin barra de título (el autor, 21-dic: «quiero que los botones rojos, amarillos y verdes estén
 * sobre lo que sea que esté abierto»): lo de adentro llega hasta arriba y los tres botones de macOS van
 * encima. El título sigue existiendo para Mission Control y el menú Ventana, pero no se pinta.
 */
namespace WindowChrome {
/** Antes de mostrarla. */
void prepare(QWidget* _window);
/** Al mostrarse, y cada vez que macOS rehace la ventana (al volver de pantalla completa). */
void hideTitle(QWidget* _window);
/** ¿Un clic en este punto (de la ventana) le llega a lo de adentro? Para las pruebas en pantalla. */
bool contentGetsClickAt(QWidget* _window, int _x, int _y);
} // namespace WindowChrome
