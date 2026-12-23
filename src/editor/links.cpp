#include "links.h"

#include "theme/glass.h"

#include <QAbstractTextDocumentLayout>
#include <QDesktopServices>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QUrl>

namespace Links {

QVector<Link> find(const QString& _text)
{
    QVector<Link> links;
    // Lo que tiene casi todo párrafo: nada. Se descarta sin la expresión.
    if (!_text.contains(QLatin1String("://")) && !_text.contains(QLatin1String("www."), Qt::CaseInsensitive)
        && !_text.contains(QLatin1Char('@'))) {
        return links;
    }
    static const QRegularExpression pattern(
        R"((?<![\w@.])(?:(?<web>https?://[^\s<>"«»“”]+)|(?<www>www\.[^\s<>"«»“”]+\.[^\s<>"«»“”]+)|(?<mail>[\w.+-]+@[\w-]+(?:\.[\w-]+)+)))",
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    auto matches = pattern.globalMatch(_text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        QString found = match.captured();
        // «(ver www.x.com).»: el punto y el paréntesis son de la frase, no de la dirección.
        while (!found.isEmpty()) {
            const QChar last = found.back();
            const bool closes = (last == ')' && found.count('(') < found.count(')'))
                || (last == ']' && found.count('[') < found.count(']'));
            if (!closes && !QStringLiteral(".,;:!?…'’*").contains(last)) {
                break;
            }
            found.chop(1);
        }
        const QString url = !match.captured("web").isEmpty() ? found
            : !match.captured("www").isEmpty()               ? "https://" + found
                                                             : "mailto:" + found;
        if (QUrl(url).isValid() && (url.startsWith("mailto:") || !QUrl(url).host().isEmpty())) {
            links.append({ int(match.capturedStart()), int(found.size()), url });
        }
    }
    return links;
}

QString at(const QTextDocument* _document, const QPointF& _point, const QString& _whole)
{
    const auto layout = _document->documentLayout();
    const int position = layout->hitTest(_point, Qt::FuzzyHit);
    const QTextBlock block = position < 0 ? QTextBlock() : _document->findBlock(position);
    if (!block.isValid() || !block.layout()) {
        return {};
    }
    const auto links = _whole.isEmpty() ? find(block.text()) : QVector<Link>{ { 0, int(block.text().size()), _whole } };
    if (links.isEmpty()) {
        return {};
    }
    // La letra más cercana puede estar lejos: el punto tiene que caer en lo escrito.
    const QPointF inside = _point - layout->blockBoundingRect(block).topLeft();
    for (const auto& link : links) {
        for (int i = 0; i < block.layout()->lineCount(); ++i) {
            const QTextLine line = block.layout()->lineAt(i);
            const int from = std::max(link.start, line.textStart());
            const int to = std::min(link.start + link.length, line.textStart() + line.textLength());
            if (from < to && inside.y() >= line.y() && inside.y() <= line.y() + line.height()
                && inside.x() >= line.cursorToX(from) && inside.x() <= line.cursorToX(to)) {
                return link.url;
            }
        }
    }
    return {};
}

bool open(const QString& _url)
{
    const QUrl url(_url);
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https") && scheme != QLatin1String("mailto")) {
        return false;
    }
    return QDesktopServices::openUrl(url);
}

QColor onPaper()
{
    return QColor("#1b57c0");
}

QColor onGlass()
{
    return Glass::settings().light ? QColor("#1b57c0") : QColor("#7db4ff");
}

Painter::Painter(QTextDocument* _document, std::function<QColor()> _color, std::function<bool()> _whole)
    : QSyntaxHighlighter(_document)
    , m_color(std::move(_color))
    , m_whole(std::move(_whole))
{
}

void Painter::highlightBlock(const QString& _text)
{
    const auto links = m_whole && m_whole() ? QVector<Link>{ { 0, int(_text.size()), {} } } : find(_text);
    if (links.isEmpty()) {
        return;
    }
    QTextCharFormat format;
    format.setForeground(m_color());
    format.setFontUnderline(true);
    for (const auto& link : links) {
        setFormat(link.start, link.length, format);
    }
}

} // namespace Links
