#include "normalize.h"
#include "json_util.h"
#include "sdk/comment.h"
#include "sdk/track.h"
#include "sdk/user_vip.h"

#include <QDate>
#include <QDateTime>
#include <QMap>
#include <QRegularExpression>
#include <QStringTokenizer>
#include <cmath>

using namespace ncm;

namespace {
QString textOr(const QJsonObject &o, const char *k, const QString &fallback = {})
{
    const QJsonValue v = o.value(QLatin1String(k));
    return v.isString() ? v.toString() : fallback;
}

double numOr(const QJsonObject &o, const char *k, double fallback = 0)
{
    const QJsonValue v = o.value(QLatin1String(k));
    return v.isDouble() ? v.toDouble() : fallback;
}

QMap<double, QString> lrcStamps(const QString &text)
{
    static const QRegularExpression stamp(QStringLiteral("^\\[(\\d+):(\\d+)(?:[.:](\\d+))?\\]"));
    static const QRegularExpression wordTiming(QStringLiteral("<\\d+:\\d+(?:[.:]\\d+)?>"));
    QMap<double, QString> out;
    for (const QStringView raw : QStringTokenizer(QStringView(text), u'\n')) {
        QString line = raw.trimmed().toString();
        QList<double> times;
        qsizetype pos = 0;
        for (QRegularExpressionMatch m; (m = stamp.matchView(QStringView(line).mid(pos))).hasMatch();) {
            const QStringView fraction = m.capturedView(3);
            double div = 1.0;
            for (qsizetype k = 0; k < fraction.size(); ++k) div *= 10.0;
            times.append(m.capturedView(1).toDouble() * 60 + m.capturedView(2).toDouble() + (fraction.isEmpty() ? 0.0 : fraction.toDouble() / div));
            pos += m.capturedLength();
        }
        if (pos > 0) line.remove(0, pos);
        const QString body = line.remove(wordTiming).trimmed();
        if (body.isEmpty()) continue;
        for (double t : std::as_const(times)) {
            const double key = round(t * 100) / 100;
            if (!out.contains(key)) out.insert(key, body);
        }
    }
    return out;
}
} // namespace

QString ncmSized(const QJsonValue &url, int px) { return sdk::sizedUrl(url.isString() ? url.toString() : QString(), px); }

QVariantMap ncmCloudTrack(const QJsonObject &item)
{
    sdk::Track track;
    if (item.value("simpleSong").isObject()) {
        if (const auto parsed = sdk::parseTrack(item.value("simpleSong").toObject())) {
            QVariantMap map = sdk::trackToVariantMap(*parsed.value);
            map.insert("playable", true); map.insert("blockedBy", QString());
            return map;
        }
    }
    track.id = qint64(numOr(item, "songId"));
    track.name = textOr(item, "songName", textOr(item, "fileName"));
    track.albumName = textOr(item, "album");
    QVariantMap map = sdk::trackToVariantMap(track);
    map.insert("artist", textOr(item, "artist")); map.insert("artists", QVariantList{});
    map.insert("playable", true); map.insert("blockedBy", QString());
    return map;
}

QVariantMap ncmProfile(const QJsonObject &p, int avatarPx, int backgroundPx)
{
    return {{"id", p.value("userId").toDouble()}, {"name", p.value("nickname").toString()},
            {"avatar", ncmSized(p.value("avatarUrl"), avatarPx)}, {"background", ncmSized(p.value("backgroundUrl"), backgroundPx)},
            {"avatarPendant", p.value("pendantData").toObject().value("imageUrl").toString()},
            {"identityIcon", p.value("avatarDetail").toObject().value("identityIconUrl").toString()},
            {"signature", p.value("signature").toString()}, {"followed", p.value("followed").toBool()},
            {"follows", p.value("follows").toDouble()}, {"followeds", p.value("followeds").toDouble()},
            {"playlistCount", p.value("playlistCount").toDouble()}, {"vipType", p.value("vipType").toDouble()},
            {"vipLevel", sdk::vipLevel(p)}, {"level", p.value("level").toDouble()},
            {"listenSongs", p.value("listenSongs").toDouble()}, {"createTime", p.value("createTime").toDouble()},
            {"mutual", p.value("mutual").toBool()}};
}

QVariantMap commentToVariantMap(const sdk::Comment &c)
{
    QVariantList replied; replied.reserve(c.beReplied.size());
    for (const sdk::RepliedComment &r : c.beReplied)
        replied.append(QVariantMap{{"id", double(r.id)}, {"content", r.content}, {"userId", double(r.userId)}, {"user", r.user}});
    return {{"user", c.user}, {"userId", double(c.userId)}, {"avatar", ncmSized(QJsonValue(c.avatar), 96)},
            {"avatarPendant", c.pendant}, {"identityIcon", c.identityIcon}, {"vipLevel", c.vipLevel}, {"content", c.content},
            {"likes", double(c.likes)}, {"time", double(c.time)}, {"id", double(c.id)}, {"liked", c.liked},
            {"parentId", double(c.parentId)}, {"beReplied", replied}, {"replyCount", double(c.replyCount)},
            {"voice", QVariantMap{{"url", c.voiceUrl}, {"seconds", double((c.voiceMs + 500) / 1000)}, {"text", c.voiceText}}}};
}

QVariantMap ncmSearchArtist(const QJsonObject &a)
{
    const QString cover = textOr(a, "picUrl");
    return {{"id", numOr(a, "id")}, {"name", textOr(a, "name")},
            {"cover", ncmSized(cover.isEmpty() ? textOr(a, "img1v1Url") : cover, 300)}, {"albums", numOr(a, "albumSize")}};
}

QVariantMap ncmSearchPlaylist(const QJsonObject &p)
{
    const QJsonObject creator = p.value("creator").toObject();
    return {{"id", numOr(p, "id")}, {"name", textOr(p, "name")}, {"cover", ncmSized(p.value("coverImgUrl"), 300)},
            {"count", numOr(p, "trackCount")}, {"creator", textOr(creator, "nickname")}, {"creatorId", creator.value("userId").toDouble()},
            {"description", ncmFirstLine(p.value("description").toString())}, {"playCount", p.value("playCount").toDouble()}};
}

QVariantMap ncmSearchAlbum(const QJsonObject &a)
{
    const double ms = numOr(a, "publishTime");
    return {{"id", numOr(a, "id")}, {"name", textOr(a, "name")}, {"artist", textOr(a.value("artist").toObject(), "name")},
            {"cover", ncmSized(a.value("picUrl"), 300)},
            {"year", ms > 0 ? QDateTime::fromSecsSinceEpoch(qlonglong(ms / 1000)).date().year() : 0}};
}

QVariantMap ncmSearchMv(const QJsonObject &m)
{
    return {{"id", numOr(m, "id")}, {"name", textOr(m, "name")}, {"cover", ncmSized(m.value("cover"), 300)},
            {"artist", textOr(m, "artistName")}, {"artistId", numOr(m, "artistId")},
            {"duration", std::floor(numOr(m, "duration") / 1000)}, {"playCount", numOr(m, "playCount")}};
}

QVariantList ncmParseLrc(const QString &lrc, const QString &tlyric)
{
    const QMap<double, QString> tr = lrcStamps(tlyric), lines = lrcStamps(lrc);
    QVariantList out;
    for (auto it = lines.cbegin(); it != lines.cend(); ++it)
        out.append(QVariantMap{{"t", it.key()}, {"text", it.value()}, {"tr", tr.value(it.key())}});
    if (!out.isEmpty()) return out;
    for (const QString &raw : lrc.split(u'\n'))
        if (const QString line = raw.trimmed(); !line.isEmpty() && !line.startsWith(u'{') && !line.startsWith(u'['))
            out.append(QVariantMap{{"t", -1.0}, {"text", line}, {"tr", QString()}});
    return out;
}

QVariantList ncmParseYrc(const QString &yrc, const QString &tlyric)
{
    static const QRegularExpression lineStart(QStringLiteral("^\\[(\\d+),(\\d+)\\]"));
    static const QRegularExpression wordTag(QStringLiteral("\\((\\d+),(\\d+),(\\d+)\\)"));
    const QMap<double, QString> tr = lrcStamps(tlyric);
    QMap<double, QVariantMap> out;
    for (const QString &raw : yrc.split(u'\n')) {
        const QString line = raw.trimmed();
        const QRegularExpressionMatch head = lineStart.match(line);
        if (!head.hasMatch()) continue;
        QVariantList words; QString text; bool haveWord = false; double ws = 0, wd = 0; qsizetype from = 0;
        const auto push = [&](qsizetype end) {
            if (!haveWord) return;
            if (const QString w = line.mid(from, end < 0 ? -1 : end - from); !w.isEmpty()) {
                words.append(QVariantMap{{"t", ws}, {"d", wd}, {"text", w}}); text += w;
            }
        };
        for (auto it = wordTag.globalMatch(line, head.capturedEnd()); it.hasNext();) {
            const QRegularExpressionMatch tag = it.next();
            push(tag.capturedStart()); haveWord = true;
            ws = tag.captured(1).toDouble() / 1000; wd = tag.captured(2).toDouble() / 1000; from = tag.capturedEnd();
        }
        push(-1);
        const QString body = text.trimmed();
        if (body.isEmpty()) continue;
        const double t = round(head.captured(1).toDouble() / 1000 * 100) / 100;
        if (!out.contains(t)) out.insert(t, QVariantMap{{"t", t}, {"text", body}, {"tr", tr.value(t)}, {"words", words}});
    }
    QVariantList lines; for (const QVariantMap &v : out) lines.append(v);
    return lines;
}

QString ncmLyricsToLrc(const QVariantList &lines)
{
    QString out;
    for (const QVariant &v : lines) {
        const QVariantMap line = v.toMap();
        if (line.value("t").toDouble() < 0) { out += line.value("text").toString() + u'\n'; continue; }
        const qint64 c = qRound64(line.value("t").toDouble() * 100);
        const QString stamp = QStringLiteral("[%1:%2.%3]").arg(c / 6000, 2, 10, QLatin1Char('0'))
                                  .arg(c / 100 % 60, 2, 10, QLatin1Char('0')).arg(c % 100, 2, 10, QLatin1Char('0'));
        out += stamp + line.value("text").toString() + u'\n';
        if (const QString tr = line.value("tr").toString(); !tr.isEmpty()) out += stamp + tr + u'\n';
    }
    return out;
}

QString ncmFirstLine(const QString &text) { return text.section(u'\n', 0, 0); }

NcmPlayedLevel ncmPlayedLevel(const QJsonObject &urlItem, const QString &requestedLevel)
{
    const QString ret = urlItem.value(QStringLiteral("level")).toString(), level = ret.isEmpty() ? requestedLevel : ret;
    if (level == QLatin1String("hires") || level == QLatin1String("lossless")) return {level, 999000};
    if (level == QLatin1String("higher")) return {level, 192000};
    if (level == QLatin1String("standard")) return {level, 128000};
    return {level, 320000};
}
