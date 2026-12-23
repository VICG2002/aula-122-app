#pragma once

#include "document/spelling.h"

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVector>

#include <functional>

class QLineEdit;
class QMenu;
class QPainter;
class QPlainTextEdit;
class QWidget;

/**
 * La revisión de ortografía y puntuación, igual en toda la app: el guion, las fichas, la
 * página del proyecto. Aquí vive cómo se ve (una sola onda, roja o azul) y qué ofrece el
 * clic derecho; el texto nunca se toca: el subrayado se pinta encima.
 */
namespace Proofing {

/** Qué se revisa. Lo arma PageEditor con las preferencias y los nombres de la memoria. */
struct Settings {
    bool spelling = true;
    bool punctuation = true;
    bool skipUppercase = true;
    QSet<QString> knownWords;
};

const Settings& settings();
/** Cambia lo que se revisa y vuelve a pintar todos los campos. */
void setSettings(const Settings& _settings);
/** Vuelve a pintar todos los campos (p. ej. al añadir una palabra al diccionario). */
void refreshFields();

QColor colorFor(TextIssue::Kind _kind);

/** La onda: la misma para la ortografía (roja) y la puntuación (azul). */
void drawWave(QPainter* _painter, qreal _x1, qreal _x2, qreal _y, const QColor& _color);

/**
 * El tramo que se subraya. La ortografía, la palabra. Un aviso de puntuación que cae sólo en
 * espacios o signos («hola ,», «dos  espacios») se extiende a la palabra de al lado, como en
 * Word: así se ve igual que una falta, y no como una mancha.
 */
QPair<int, int> displaySpan(const QString& _text, const TextIssue& _issue);

/** Lo que se pinta: cada onda en su lugar, sin encimarse (en una falta manda el rojo). */
struct Mark {
    int start = 0;
    int length = 0;
    TextIssue::Kind kind = TextIssue::Kind::Spelling;
};
QVector<Mark> marks(const QString& _text, const QVector<TextIssue>& _issues);

/** Todos los avisos que tocan esa letra: primero la falta de ortografía, luego el aviso más preciso. */
QVector<TextIssue> issuesAt(const QString& _text, const QVector<TextIssue>& _issues, int _position);

/** Lo que dice el globo al pasar el ratón. */
QString tooltip(const TextIssue& _issue);

/** El menú de una palabra con varios avisos: los de todos, uno tras otro. */
void fillMenu(QMenu* _menu, const QString& _text, const QVector<TextIssue>& _issues,
              const std::function<void(const TextIssue&, const QString&)>& _replace,
              const std::function<void(const TextIssue&)>& _ignore, const std::function<void()>& _refresh);

/**
 * Llena el menú del clic derecho para un aviso. `_replace` cambia el tramo del aviso por el
 * texto dado; `_ignore` olvida este aviso de puntuación; `_refresh` vuelve a pintar.
 */
void fillMenu(QMenu* _menu, const QString& _text, const TextIssue& _issue,
              const std::function<void(const QString&)>& _replace,
              const std::function<void()>& _ignore, const std::function<void()>& _refresh);

/** Revisa un texto suelto (un campo): ortografía y puntuación, ordenado. */
QVector<TextIssue> check(const QString& _text, bool _sentenceStart);

/**
 * La revisión pegada a un campo de texto. Pinta encima del campo (sin tocar su texto), da el
 * globo y pone las sugerencias arriba del menú normal de copiar y pegar.
 */
class Field : public QObject
{
    Q_OBJECT
public:
    /** `_sentenceStart`: el campo es prosa (logline, biografía) y empieza oración. */
    static void attach(QPlainTextEdit* _edit, bool _sentenceStart = true);
    static void attach(QLineEdit* _edit, bool _sentenceStart = false);

    /** Los avisos del campo, tal como se pintan (para las pruebas). */
    QVector<TextIssue> issues();

    static Field* of(QWidget* _edit);

    /**
     * Deshacer y Rehacer del menú del campo los atiende alguien más (la ficha entera).
     * El argumento es true para deshacer.
     */
    void setHistory(std::function<void(bool)> _travel, std::function<bool(bool)> _can);

protected:
    bool eventFilter(QObject* _watched, QEvent* _event) override;

private:
    Field(QWidget* _edit, bool _sentenceStart);
    QString text() const;
    int positionAt(const QPoint& _point) const;
    QVector<TextIssue> issuesAt(const QPoint& _point);
    void paint(QPainter* _painter);
    void replace(const TextIssue& _issue, const QString& _text);
    QString ignoreKey(const TextIssue& _issue) const;

    QPointer<QPlainTextEdit> m_plain;
    QPointer<QLineEdit> m_line;
    QWidget* m_overlay = nullptr;
    bool m_sentenceStart = true;

    QString m_pressedLink; //!< el vínculo donde se apretó el botón: se abre al soltar ahí mismo
    /** El vínculo bajo un punto del campo (solo los de varios renglones; ver Links). */
    QString linkAt(const QPoint& _point) const;

    QString m_cachedText;
    int m_cachedGeneration = -1;
    QVector<TextIssue> m_cached;
    QSet<QString> m_ignored;

    /** El menú de copiar y pegar de Qt, con el historial de quien lo lleve. */
    QMenu* standardMenu(const QPoint& _point);
    std::function<void(bool)> m_travel;
    std::function<bool(bool)> m_can;

    friend class FieldOverlay;
    friend void refreshFields();
};

} // namespace Proofing
