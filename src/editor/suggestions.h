#pragma once

#include <QListWidget>
#include <QStringList>

/**
 * Lo que se sugiere al escribir el renglón de personaje del guion, como en STARC y Final Draft:
 *  - el nombre: los personajes que ya hablan en el guion (los que más hablan primero) y los de la
 *    memoria, que empiezan con lo escrito (sin importar acentos ni mayúsculas);
 *  - al abrir paréntesis: las extensiones, (O.C.), (V.O.)… Las que ya se usan en el guion van
 *    primero; detrás, las de siempre.
 * La lista se recorre con ↑ ↓, se elige con Intro o Tab (o con un clic) y se cierra con Esc.
 */
namespace Suggestions {

/** Las extensiones de siempre, en el orden en que se proponen. */
QStringList defaultExtensions();

/**
 * Los nombres que empiezan con _prefix. _used: cada nombre tantas veces como habla (cuenta el
 * orden por frecuencia); _known: los de la memoria. Nunca el que ya está escrito completo.
 */
QStringList names(const QStringList& _used, const QStringList& _known, const QString& _prefix,
                  int _limit = 8);
/** Las extensiones (sin paréntesis) que empiezan con _prefix: las usadas primero. */
QStringList extensions(const QStringList& _used, const QString& _prefix);

/**
 * La lista flotante, bajo el renglón. No toma el foco: el texto sigue recibiendo las teclas y le
 * pasa ↑ ↓ Intro Tab Esc.
 */
class Popup : public QListWidget
{
    Q_OBJECT

public:
    Popup();
    void showItems(const QStringList& _items, const QPoint& _globalTopLeft, const QFont& _font, QWidget* _host);
    void moveSelection(int _delta);
    QString current() const;

signals:
    void chosen(const QString& _text);
};

} // namespace Suggestions
