#pragma once

#include <QColor>
#include <QCursor>
#include <QIcon>
#include <QObject>
#include <QVector>

class QMenu;

/**
 * El marcatextos (el autor, 22-dic): se toma y se deja con su icono en el widget, y mientras se tiene, a la derecha sale
 * de qué color. Hay uno solo: tomado en una hoja, sirve igual en la otra y en el corcho. El color se recuerda; que esté
 * en la mano, no: la app abre siempre lista para escribir.
 */
class Marker : public QObject
{
    Q_OBJECT

public:
    static Marker* instance();

    bool isOn() const { return m_on; }
    void setOn(bool _on);
    void toggle() { setOn(!m_on); }

    struct Ink {
        QString name;
        QString color;
    };
    static const QVector<Ink>& inks();
    /** Qué número de tinta es un color (desde 1); uno que no se conoce, la primera. */
    static int inkNumber(const QString& _color);
    /** El color de ahora, "#rrggbb". */
    QString color() const { return m_color; }
    void setColor(const QString& _color);

    /** El puntero: un marcatextos con la punta del color de ahora, justo donde marca. */
    QCursor cursor() const;
    /** El icono del widget; con _on, la punta lleva su tinta. */
    static QIcon icon(const QColor& _line, bool _on, int _side);
    static QIcon swatch(const QString& _color, int _side);
    /** Llena el desplegable de colores. */
    void fillInks(QMenu* _menu);

signals:
    void changed();

private:
    Marker();
    bool m_on = false;
    QString m_color;
};
