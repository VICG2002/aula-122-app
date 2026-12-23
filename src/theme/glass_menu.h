#pragma once

/**
 * Los menús que saltan (el clic derecho y los desplegables) también son de vidrio (el autor, 21-dic):
 * esmerilan lo que tienen debajo, con la esquina redonda y el canto de las demás piezas. Vale para todo
 * QMenu y toda lista de QComboBox de la app, sin que nadie tenga que pedirlo.
 *
 * Un menú es una ventana aparte: no puede leer lo de abajo de su propia imagen, así que se retrata el
 * pedazo de la ventana que va a tapar. Aparece y se va con un fundido.
 */
class QWidget;

namespace GlassMenu {

/** Una vez, al arrancar (la llama `Motion::install`). */
void install();
/** Para una ventanita que no es QMenu (las sugerencias): la viste, antes de mostrarla. */
void prepare(QWidget* _popup);
/** Retrata lo que _popup va a tapar de _host; ya en su lugar. */
void lookThrough(QWidget* _popup, QWidget* _host);

} // namespace GlassMenu
