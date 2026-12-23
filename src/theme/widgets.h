#pragma once

#include "theme/theme.h"

#include <QList>
#include <QObject>
#include <QSize>
#include <QString>

/**
 * Lo que comparten los widgets flotantes (la barra de las hojas y la de la letra, las del corcho, la de
 * los proyectos, la cápsula y los botones redondos): su tamaño, su orilla y qué iconos llevan.
 *
 * El tamaño es uno, el mediano, hasta que se elija otro en Ajustes (el autor, 22-dic: «debería ser uno
 * predeterminado y debería de cambiar todo uniformemente, incluido las letras»); la ventana no lo cambia.
 * Todas las medidas y las letras se escriben en las del mediano y pasan por px(), con el mismo factor.
 */
namespace Widgets {

enum class Step { Small, Medium, Large };
Step step();
/** El que se eligió en Ajustes; avisa con changed(). */
void setStep(Step _step);
/** Cuánto crece o se achica todo contra el mediano. */
qreal factor();

/** Una medida del mediano, en el tamaño de ahora. */
int px(int _medium);
QSize px(int _width, int _height);
/** Una letra de la interfaz, en el tamaño de ahora. */
QFont font(Theme::FontRole _role);
/** Los iconos dibujados a mano: píxeles por punto para que en el grande sigan nítidos. */
qreal iconRatio();

// --- La orilla, la misma en toda la app -----------------------------------------------------
/** Una barra es una cápsula: media altura. */
constexpr int kBarHeight = 46;
inline int barHeight() { return px(kBarHeight); }
inline qreal barRadius() { return barHeight() / 2.0; }
/** Tarjetas, pantallas, la cápsula y el menú de hojas. */
constexpr int kPanelRadius = 28;
/** Menús, listas y avisos que se abren encima. */
constexpr int kMenuRadius = 18;
/** Campos, imágenes y renglones dentro de una tarjeta. */
constexpr int kFieldRadius = 14;
/** Un renglón dentro de un menú: la orilla del menú menos su aire. */
constexpr int kItemRadius = 11;

// --- Qué iconos lleva cada barra (menú «Widget») -----------------------------------------------
struct Item {
    QString id; //!< el que se guarda: "corcho/foto"
    QString name;
};
struct Group {
    QString name;
    QList<Item> items;
};
const QList<Group>& groups();
bool shown(const QString& _id);
void setShown(const QString& _id, bool _shown);
void showAll();

class Notifier : public QObject
{
    Q_OBJECT
public:
    static Notifier* instance();
signals:
    /** Cambió el tamaño o qué iconos se ven. */
    void changed();
};

} // namespace Widgets
