#include "link_parser.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>

#include <optional>

namespace {

LinkKind kindFromName(const QString &name)
{
    const QString lowered = name.trimmed().toLower();
    for (const auto &[k, kind] : std::initializer_list<std::pair<const char *, LinkKind>>{
             {"song", LinkKind::Song}, {"playlist", LinkKind::Playlist}, {"album", LinkKind::Album},
             {"artist", LinkKind::Artist}, {"user", LinkKind::User}, {"mv", LinkKind::Mv}})
        if (lowered == QLatin1String(k)) return kind;
    return LinkKind::None;
}

bool positiveId(const QString &text, qint64 &id)
{
    bool ok = false;
    id = text.toLongLong(&ok);
    return ok && id > 0;
}

LinkKind kindFromSegments(const QStringList &segments)
{
    for (const QString &s : segments) {
        if (s.compare(QLatin1String("m"), Qt::CaseInsensitive) == 0) continue;
        if (const LinkKind kind = kindFromName(s); kind != LinkKind::None) return kind;
    }
    return LinkKind::None;
}

bool idFromQuery(const QString &query, qint64 &id)
{
    const QUrlQuery parsed(query);
    return parsed.hasQueryItem(QStringLiteral("id")) && positiveId(parsed.queryItemValue(QStringLiteral("id")), id);
}

std::optional<QJsonObject> base64Json(QString payload)
{
    payload.replace(u'-', u'+').replace(u'_', u'/');
    const auto decoded = QByteArray::fromBase64Encoding(payload.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) return std::nullopt;
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(*decoded, &error);
    return (error.error == QJsonParseError::NoError && doc.isObject()) ? std::optional(doc.object()) : std::nullopt;
}

OpenLink parseOrpheusPayload(const QString &text)
{
    const QString prefix = QStringLiteral("orpheus://");
    if (!text.startsWith(prefix, Qt::CaseInsensitive)) return {};
    const QString payload = QUrl::fromPercentEncoding(text.mid(prefix.size()).toUtf8());
    auto parsed = base64Json(payload);
    if (!parsed && payload.endsWith(u'/')) parsed = base64Json(payload.chopped(1));
    if (!parsed) return {};

    const LinkKind kind = kindFromName(parsed->value(QStringLiteral("type")).toString());
    if (kind == LinkKind::None) return {};
    const QJsonValue idVal = parsed->value(QStringLiteral("id"));
    qint64 id = 0;
    if (idVal.isString() ? !positiveId(idVal.toString(), id) : (!idVal.isDouble() || (id = idVal.toInteger()) <= 0))
        return {};
    return {kind, id};
}

OpenLink parseOrpheusPath(const QString &text)
{
    const QString prefix = QStringLiteral("orpheus://nm/");
    if (!text.startsWith(prefix, Qt::CaseInsensitive)) return {};
    const QString body = text.mid(prefix.size());
    const qsizetype q = body.indexOf(u'?');
    const LinkKind kind = kindFromSegments((q < 0 ? body : body.left(q)).split(u'/', Qt::SkipEmptyParts));
    qint64 id = 0;
    return (kind != LinkKind::None && idFromQuery(q < 0 ? QString() : body.mid(q + 1), id)) ? OpenLink{kind, id} : OpenLink{};
}

OpenLink parseShareUrl(const QString &text)
{
    const QUrl url(text);
    const QString scheme = url.scheme().toLower(), host = url.host().toLower();
    if (!url.isValid() || (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        || (host != QLatin1String("music.163.com") && host != QLatin1String("www.music.163.com") && host != QLatin1String("y.music.163.com")))
        return {};
    const auto linkFrom = [](const QString &path, const QString &query) -> OpenLink {
        const LinkKind kind = kindFromSegments(path.split(u'/', Qt::SkipEmptyParts));
        qint64 id = 0;
        return (kind != LinkKind::None && idFromQuery(query, id)) ? OpenLink{kind, id} : OpenLink{};
    };
    if (const OpenLink link = linkFrom(url.path(), url.query()); link.valid()) return link;
    const QString frag = url.fragment();
    const qsizetype q = frag.indexOf(u'?');
    return q < 0 ? OpenLink{} : linkFrom(frag.left(q), frag.mid(q + 1));
}

} // namespace

OpenLink parseOpenLink(const QString &text)
{
    if (!text.startsWith(QStringLiteral("orpheus://"), Qt::CaseInsensitive)) return parseShareUrl(text);
    return text.startsWith(QStringLiteral("orpheus://nm/"), Qt::CaseInsensitive) ? parseOrpheusPath(text) : parseOrpheusPayload(text);
}

FoundLink findLink(const QString &text)
{
    // 链接在空白、引号、中文标点或括号处结束；末尾的英文句读不算链接
    static const QRegularExpression candidate(
        QStringLiteral("(?:orpheus|https?)://[^\\s<>\"'`\\[\\]{}，。；、！？（）()「」『』【】]+"),
        QRegularExpression::CaseInsensitiveOption);
    auto matches = candidate.globalMatch(text);
    while (matches.hasNext()) {
        QString token = matches.next().captured();
        while (!token.isEmpty() && QStringLiteral(".,;:!?").contains(token.back()))
            token.chop(1);
        FoundLink found;
        found.link = parseOpenLink(token);
        if (found.link.valid())
            return found;
        const QUrl url(token);
        const QString scheme = url.scheme().toLower();
        if ((scheme == QLatin1String("http") || scheme == QLatin1String("https"))
            && url.host().toLower() == QLatin1String("163cn.tv") && url.path().size() > 1) {
            found.shortUrl = url;
            return found;
        }
    }
    return {};
}

QString linkKindName(LinkKind kind)
{
    switch (kind) {
    case LinkKind::Song:
        return QStringLiteral("song");
    case LinkKind::Playlist:
        return QStringLiteral("playlist");
    case LinkKind::Album:
        return QStringLiteral("album");
    case LinkKind::Artist:
        return QStringLiteral("artist");
    case LinkKind::User:
        return QStringLiteral("user");
    case LinkKind::Mv:
        return QStringLiteral("mv");
    case LinkKind::None:
        break;
    }
    return {};
}
