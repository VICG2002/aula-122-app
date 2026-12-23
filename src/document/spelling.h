#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

class Hunspell;

/**
 * Lo que la revisión encuentra en un párrafo: una palabra mal escrita (se subraya en rojo) o
 * un problema de puntuación (en azul, como en Word). Con replacement no vacío, el menú del
 * clic derecho ofrece arreglarlo de un toque.
 */
struct TextIssue {
    enum class Kind { Spelling, Punctuation };
    Kind kind = Kind::Spelling;
    int start = 0;
    int length = 0;
    QString message;
    /** El texto que va en lugar de [start, start+length). Vacío: no hay arreglo automático. */
    QString replacement;
    bool hasReplacement = false;
    /** Dónde va el arreglo, si no es en el mismo tramo del aviso (p. ej. el «?» que falta
     *  va al final de la pregunta, no en el «¿»). -1: en el tramo del aviso. */
    int fixStart = -1;
    int fixLength = 0;
    /** Lo que dice el menú para el arreglo («Cerrar con «?»»). Vacío: se arma solo. */
    QString fixLabel;
    /** Lo que se subraya, si es más que el tramo del aviso (la pregunta entera a la que le falta un signo). */
    int spanStart = -1;
    int spanLength = 0;

    int replaceStart() const { return fixStart >= 0 ? fixStart : start; }
    int replaceLength() const { return fixStart >= 0 ? fixLength : length; }
};

/**
 * La ortografía, con Hunspell y los diccionarios de LibreOffice (los mismos que usa STARC).
 * Una sola instancia para toda la app: el diccionario pesa y se carga una vez.
 *
 * Además del diccionario están el personal (palabras que se agregan con «Añadir al
 * diccionario», en un .txt que se puede editar a mano) y las ignoradas en esta sesión.
 */
class Spelling
{
public:
    static Spelling& instance();

    /** Los diccionarios que hay: el que trae la app, los que se pongan en la carpeta del
     *  usuario y los que STARC ya descargó. Código ("es-MX") → nombre para mostrar. */
    static QVector<QPair<QString, QString>> availableDictionaries();
    /** "es-MX" → "Español (México)". */
    static QString displayName(const QString& _code);
    /** Dónde se pueden poner diccionarios nuevos (.aff y .dic con el mismo nombre). */
    static QString userDictionariesFolder();

    /** Carga el diccionario _code. Devuelve false si no está. */
    bool load(const QString& _code);
    bool isLoaded() const;
    QString language() const;

    /** ¿Está bien escrita? Sin diccionario cargado, todo está bien. */
    bool isCorrect(const QString& _word);
    QStringList suggestions(const QString& _word, int _max = 6);

    void addToPersonal(const QString& _word);
    void removeFromPersonal(const QString& _word);
    QStringList personalWords() const;
    QString personalDictionaryPath() const;
    void ignore(const QString& _word);

    /** Usar también el corrector de macOS como segunda opinión. */
    void setUseSystem(bool _on);
    bool usesSystem() const;
    /** Aceptar frases en inglés: dos o más palabras seguidas que no son español pero sí
     *  inglés («Before Sunrise», «voice over»). Una palabra suelta en inglés sí se marca. */
    void setAcceptEnglishPhrases(bool _on);

    /** Las listas de palabras que se suman al diccionario: el complemento de Aula y tu
     *  diccionario personal de STARC. Nombre para mostrar → cuántas palabras. */
    QVector<QPair<QString, int>> wordLists() const;

    /** Cambia cada vez que algo de lo anterior cambia: quien guarda resultados los rehace. */
    int generation() const;

    /**
     * Las palabras mal escritas de un párrafo. Se saltan las que llevan números, las de una
     * sola letra, las que están en _knownWords (los nombres de la memoria, sin acentos y en
     * mayúsculas) y, con _skipUppercase, las que van enteras en MAYÚSCULAS (nombres de
     * personaje y encabezados en el guion).
     */
    QVector<TextIssue> check(const QString& _text, const QSet<QString>& _knownWords,
                             bool _skipUppercase);

private:
    Spelling();
    ~Spelling();
    bool isVerbWithPronouns(const QString& _word);
    /** «lacasa» → «la casa»: las palabras que se escribieron pegadas, o vacío. */
    QString unglued(const QString& _word);
    bool onlyNeedsAccent(const QString& _word);
    bool inLists(const QString& _word) const;
    void loadWordLists();
    void loadPersonal();
    void savePersonal();

    std::unique_ptr<Hunspell> m_hunspell;
    QHash<QString, QString> m_unglued;
    QString m_language;
    QSet<QString> m_personal;
    bool m_personalUnread = false; //!< el archivo está, pero no se pudo leer
    QSet<QString> m_ignored;
    /** Palabras de las listas, tal cual y en minúsculas. */
    QSet<QString> m_listed;
    QSet<QString> m_listedLower;
    QVector<QPair<QString, int>> m_lists;
    bool m_useSystem = true;
    bool m_englishPhrases = true;
    QHash<QString, bool> m_englishCache;
    QHash<QString, bool> m_cache;
    int m_generation = 0;
};
