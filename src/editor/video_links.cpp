#include "video_links.h"

#include "storage/web.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QTextDocumentFragment>
#include <QUrl>
#include <QUrlQuery>

namespace VideoLinks {
namespace {

QString hostOf(const QUrl& _url)
{
    QString host = _url.host().toLower();
    for (const auto* front : { "www.", "m.", "music." }) {
        if (host.startsWith(QLatin1String(front))) {
            host.remove(0, int(qstrlen(front)));
        }
    }
    return host;
}

QString youTubeId(const QUrl& _url)
{
    static const QRegularExpression inPath(QStringLiteral("^/(?:shorts|live|embed|v)/([\\w-]{11})(?:/|$)"));
    static const QRegularExpression alone(QStringLiteral("^/?([\\w-]{11})(?:/|$)"));
    const QString host = hostOf(_url);
    if (host == QLatin1String("youtu.be")) {
        return alone.match(_url.path()).captured(1);
    }
    if (host != QLatin1String("youtube.com") && host != QLatin1String("youtube-nocookie.com")) {
        return {};
    }
    if (_url.path() == QLatin1String("/watch")) {
        return alone.match(QUrlQuery(_url).queryItemValue(QStringLiteral("v"))).captured(1);
    }
    return inPath.match(_url.path()).captured(1);
}

QString encoded(const QString& _url)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(_url));
}

QImage picture(const QString& _url)
{
    return _url.isEmpty() ? QImage() : QImage::fromData(Web::get(_url));
}

/** Lo que una página dice de sí misma para compartirse: <meta property="og:title" content="…">, en cualquier orden. */
QString meta(const QString& _html, const QString& _name)
{
    static const QRegularExpression tag(QStringLiteral("<meta\\s[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpression named(QStringLiteral("(?:property|name)\\s*=\\s*[\"']%1[\"']").arg(QRegularExpression::escape(_name)),
                                   QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression content(QStringLiteral("content\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)')"),
                                            QRegularExpression::CaseInsensitiveOption);
    auto tags = tag.globalMatch(_html);
    while (tags.hasNext()) {
        const QString one = tags.next().captured();
        if (named.match(one).hasMatch()) {
            const auto match = content.match(one);
            return QTextDocumentFragment::fromHtml(match.captured(1) + match.captured(2)).toPlainText().trimmed();
        }
    }
    return {};
}

} // namespace

QString service(const QString& _url)
{
    const QUrl url(_url);
    if (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http")) {
        return {};
    }
    if (!youTubeId(url).isEmpty()) {
        return QStringLiteral("YouTube");
    }
    struct Site {
        const char* host;
        const char* path; //!< cómo empieza lo que sí es un video ahí
        const char* name;
    };
    static const Site sites[] = {
        { "vimeo.com", "^/(?:[^/]+/)*\\d{5,}", "Vimeo" },
        { "player.vimeo.com", "^/video/\\d+", "Vimeo" },
        { "tiktok.com", "^/(?:@[^/]+/video/\\d+|t/\\w+)", "TikTok" },
        { "vm.tiktok.com", "^/\\w+", "TikTok" },
        { "vt.tiktok.com", "^/\\w+", "TikTok" },
        { "dailymotion.com", "^/video/\\w+", "Dailymotion" },
        { "dai.ly", "^/\\w+", "Dailymotion" },
        { "instagram.com", "^/(?:[^/]+/)?(?:reel|reels|tv)/[\\w-]+", "Instagram" },
        { "facebook.com", "^/(?:watch|reel/|share/[vr]/|[^/]+/videos/)", "Facebook" },
        { "fb.watch", "^/[\\w-]+", "Facebook" },
        { "twitch.tv", "^/(?:videos/\\d+|[^/]+/clip/)", "Twitch" },
        { "clips.twitch.tv", "^/[\\w-]+", "Twitch" },
    };
    const QString host = hostOf(url);
    for (const auto& site : sites) {
        if (host == QLatin1String(site.host) && QRegularExpression(QLatin1String(site.path)).match(url.path()).hasMatch()) {
            return QLatin1String(site.name);
        }
    }
    return {};
}

QStringList in(const QString& _text)
{
    QStringList links;
    if (_text.size() > 20000) {
        return links;
    }
    static const QRegularExpression space(QStringLiteral("\\s+"));
    const auto words = _text.split(space, Qt::SkipEmptyParts);
    for (const QString& word : words) {
        const QString url = word.contains(QLatin1String("://")) ? word : QStringLiteral("https://") + word;
        if (service(url).isEmpty()) {
            return {};
        }
        if (!links.contains(url)) {
            links.append(url);
        }
    }
    return links;
}

QString placeholder(const QString& _url)
{
    return QObject::tr("Video de %1").arg(service(_url));
}

Found look(const QString& _url)
{
    Found found;
    QUrl url(_url);
    url.setScheme(QStringLiteral("https"));
    const QString from = service(_url);
    QString image;
    // Lo que cada sitio publica para esto (oEmbed): el nombre y la miniatura limpia.
    const QString ask = from == QLatin1String("YouTube") ? QStringLiteral("https://www.youtube.com/oembed?format=json&url=%1")
        : from == QLatin1String("Vimeo")                 ? QStringLiteral("https://vimeo.com/api/oembed.json?width=1280&url=%1")
        : from == QLatin1String("TikTok")                ? QStringLiteral("https://www.tiktok.com/oembed?url=%1")
        : from == QLatin1String("Dailymotion")           ? QStringLiteral("https://www.dailymotion.com/services/oembed?format=json&url=%1")
                                                         : QString();
    const QString id = youTubeId(url);
    if (!ask.isEmpty()) {
        const QString plain = id.isEmpty() ? _url : QStringLiteral("https://www.youtube.com/watch?v=") + id;
        const auto answer = QJsonDocument::fromJson(Web::get(ask.arg(encoded(plain)))).object();
        found.name = answer.value(QLatin1String("title")).toString().simplified();
        image = answer.value(QLatin1String("thumbnail_url")).toString();
    }
    if (!id.isEmpty()) {
        // De la más grande a la que siempre hay. Un video vertical trae la suya; esa última lleva franjas negras.
        QStringList sizes = { QStringLiteral("maxresdefault"), QStringLiteral("hq720"), QStringLiteral("hqdefault") };
        if (url.path().startsWith(QLatin1String("/shorts/"))) {
            sizes.prepend(QStringLiteral("oardefault"));
        }
        for (const QString& size : std::as_const(sizes)) {
            found.picture = picture(QStringLiteral("https://i.ytimg.com/vi/%1/%2.jpg").arg(id, size));
            if (!found.picture.isNull()) {
                if (const int high = found.picture.width() * 9 / 16; size == QLatin1String("hqdefault") && high < found.picture.height()) {
                    found.picture = found.picture.copy(0, (found.picture.height() - high) / 2, found.picture.width(), high);
                }
                break;
            }
        }
    } else {
        found.picture = picture(image);
    }
    if (!found.name.isEmpty() && !found.picture.isNull()) {
        return found;
    }
    // Lo que falte, de la propia página.
    const QString html = QString::fromUtf8(Web::get(url.toString(QUrl::FullyEncoded)));
    if (found.name.isEmpty()) {
        found.name = meta(html, QStringLiteral("og:title")).simplified();
        static const QRegularExpression door(QStringLiteral("^(?:log ?in|inicia|entrar)\\b"), QRegularExpression::CaseInsensitiveOption);
        if (found.name.compare(from, Qt::CaseInsensitive) == 0 || door.match(found.name).hasMatch()) {
            found.name.clear(); // la portada del sitio (pide entrar), no el video
            return found;
        }
    }
    if (found.picture.isNull()) {
        image = meta(html, QStringLiteral("og:image"));
        if (image.contains(QLatin1String("/filter/overlay"))) {
            // Vimeo le pinta encima el botón de reproducir (el autor: sin él); la limpia viene adentro.
            image = QUrlQuery(QUrl(image)).queryItemValue(QStringLiteral("src0"), QUrl::FullyDecoded);
        }
        found.picture = picture(image);
    }
    return found;
}

} // namespace VideoLinks
