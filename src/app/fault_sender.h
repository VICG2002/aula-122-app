#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QWidget>

#include <functional>

/**
 * Los cierres inesperados de Aula, para que lleguen solos a Diez50 (el autor, 23-dic). Solo si la persona dijo que sí: se
 * pregunta la primera vez que Aula se cierra de golpe, enseñando justo lo que se mandaría, y se cambia en Ajustes › General.
 *
 * Lo que sale es una lista cerrada (`distill`), no el informe de macOS con cosas tachadas: qué falló, en qué función, la
 * versión de Aula, el macOS y el modelo de Mac. Ni textos, ni nombres de proyectos, ni rutas, ni identificadores.
 */
namespace FaultSender {

/** A dónde se manda. Vacía: nada de esto existe para la persona (ni pregunta, ni ajuste, ni envíos). */
QString address();

enum class Answer { NotAsked, Yes, No };
Answer answer();
/** Decir que sí en Ajustes vale de ahí en adelante (_past = false); al contestar la pregunta, también para ese cierre. */
void setAnswer(bool _yes, bool _past);

/** De un informe .ips de macOS, solo lo que se manda. Vacío si no es un cierre de Aula o no se entiende. */
QByteArray distill(const QByteArray& _ips);
/** Lo mismo, para leerse. */
QString readable(const QByteArray& _report);

/** Los cierres que todavía no se han visto, ya filtrados. */
QList<QByteArray> fresh();
/** Pasa los cierres nuevos a la fila (con permiso) y los da por vistos. */
void collect();
/** Manda lo que haya en la fila, en otro hilo. Lo que no se pueda, espera. */
void send();
/** Cuántos esperan. */
int waiting();

/** Al abrir y cada hora. _ask enseña la pregunta con lo que se mandaría. ¿Se encarga de avisar del cierre? */
bool watch(QWidget* _window, const std::function<bool()>& _isFree, const std::function<void(const QString&)>& _ask);

// Para las pruebas. `published` es la dirección de verdad.
QString published();
void setAddress(const QString& _address);
void setFolder(const QString& _queue);

} // namespace FaultSender

/** La pregunta, dentro de la hoja de vidrio (`PageSheet`). */
class FaultQuestion : public QWidget
{
    Q_OBJECT

public:
    FaultQuestion(QWidget* _parent, const QString& _what);

signals:
    void left();

private:
    void style();
};
