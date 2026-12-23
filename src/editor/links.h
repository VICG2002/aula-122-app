#pragma once

#include <QColor>
#include <QString>
#include <QSyntaxHighlighter>
#include <QVector>

#include <functional>

/**
 * Los vínculos escritos o pegados (el autor, 22-dic): se ven azules y subrayados, y un clic abre la página. El
 * texto no se toca: es una dirección como cualquier otra palabra, así que ni el archivo ni ⌘Z saben de esto.
 */
namespace Links {

struct Link {
    int start = 0;
    int length = 0;
    QString url; //!< completa: «www.x.com» lleva https:// y un correo, mailto:
};
/** Los que hay en un texto: http(s)://, www. y correos, sin el punto o el paréntesis que los cierra. */
QVector<Link> find(const QString& _text);

/** La dirección que hay en _point (en las coordenadas del documento); vacía si ahí no hay ninguna.
 * Con _whole, todo lo escrito es un vínculo a esa dirección (el nombre de un video). */
QString at(const QTextDocument* _document, const QPointF& _point, const QString& _whole = {});

/** La abre en el navegador (o en el correo). Solo http, https y mailto. */
bool open(const QString& _url);

/** Sobre papel (hojas, corcho) o sobre el vidrio de los formularios. */
QColor onPaper();
QColor onGlass();

/** Los pinta mientras se escribe. Vive lo que el documento. */
class Painter : public QSyntaxHighlighter
{
public:
    /** _whole: ¿todo lo escrito es un vínculo? (el nombre de un video) */
    Painter(QTextDocument* _document, std::function<QColor()> _color, std::function<bool()> _whole = {});

protected:
    void highlightBlock(const QString& _text) override;

private:
    std::function<QColor()> m_color;
    std::function<bool()> m_whole;
};

} // namespace Links
