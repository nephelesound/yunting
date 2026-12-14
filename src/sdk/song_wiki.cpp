#include "sdk/song_wiki.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QVariantList>

namespace ncm::sdk {
namespace {
constexpr auto WikiEndpoint = "api/link/page/parent/relation/construct/info";

Result<SongWiki> parseWikiFailure(const QString &msg, const QString &path)
{
    return Result<SongWiki>::failure(endpointError(ErrorKind::Parse, WikiEndpoint, msg, path));
}
qint64 mvIdFromJumpUrl(const QString &url)
{
    static const QRegularExpression re(QStringLiteral("(?:orpheus://mv/|/mv/)(\\d+)"));
    const auto m = re.match(url);
    return m.hasMatch() ? m.captured(1).toLongLong() : 0;
}

template <typename Fn>
QString forEachSubElement(const QJsonObject &info, const QString &path, Fn &&fn)
{
    JsonReader ir(info, path); const QJsonArray els = ir.array("wikiSubElementVos");
    if (!ir.ok()) return ir.error();
    for (qsizetype i = 0; i < els.size(); ++i) {
        const QJsonObject el = els.at(i).toObject();
        JsonReader r(el, indexedPath(fieldPath(path, "wikiSubElementVos"), i));
        fn(el, r);
        if (!r.ok()) return r.error();
    }
    return {};
}

QString appendBlock(const QString &code, const QJsonObject &info, const QString &path, SongWiki &out)
{
    if (code == QLatin1String("wikiSubBlockSongInfoVo")) {
        if (const QString d = info.value(QStringLiteral("desc")).toString(); !d.isEmpty()) out.description = d;
        return {};
    }
    if (code == QLatin1String("wikiSubBlockBaseInfoVo"))
        return forEachSubElement(info, path, [&](const QJsonObject &el, JsonReader &r) {
            SongWikiBasicRow row{r.string("title"), r.string("content"), {}};
            for (const QJsonValue &m : el.value(QStringLiteral("wikiSubMetaVos")).toArray()) row.tags.append(m.toObject().value(QStringLiteral("text")).toString());
            if (!row.tags.isEmpty() || !row.content.isEmpty()) out.basic.append(row);
        });
    if (code == QLatin1String("wikiSubBlockMvInfoVo"))
        return forEachSubElement(info, path, [&](const QJsonObject &, JsonReader &r) {
            const QString url = r.string("jumpUrl");
            if (SongWikiMv mv{mvIdFromJumpUrl(url), url, r.string("title"), r.string("artists"), r.string("imgUrl"), r.integer("duration") / 1000, r.string("publishTime"), r.integer("playNum")};
                !mv.name.isEmpty() || mv.id > 0) out.mvs.append(mv);
        });
    if (code == QLatin1String("wikiSubBlockSongCommentVo"))
        return forEachSubElement(info, path, [&](const QJsonObject &, JsonReader &r) {
            if (SongWikiReview rv{r.integer("id"), r.string("typeName"), r.string("content"), r.string("commenter"), r.integer("likes")}; !rv.content.isEmpty()) out.reviews.append(rv);
        });
    if (code == QLatin1String("wikiSubBlockSheetInfoVo"))
        return forEachSubElement(info, path, [&](const QJsonObject &el, JsonReader &r) {
            if (SongWikiSheet s{r.integer("id"), r.string("name"), objectNameList(el.value(QStringLiteral("type")).toArray()),
                                r.string("difficulty"), r.string("musicKey"), r.integer("bpm"), r.integer("totalPageSize"), r.string("coverImageUrl")}; !s.name.isEmpty())
                out.sheets.append(s);
        });
    if (code == QLatin1String("wikiSubBlockEntertainmentVo"))
        return forEachSubElement(info, path, [&](const QJsonObject &, JsonReader &r) {
            if (SongWikiEntertainment e{r.string("title"), r.string("type"), r.string("resourceType"), r.string("imgUrl")}; !e.title.isEmpty()) out.entertainments.append(e);
        });
    if (code == QLatin1String("wikiSubBlockAwardRecordVo") || code == QLatin1String("wikiSubBlockAlbumAwardRecordVo"))
        return forEachSubElement(info, path, [&](const QJsonObject &, JsonReader &r) {
            if (SongWikiAward a{r.string("title"), r.string("subTitle"), r.string("content"), r.string("imgUrl"), r.string("jumpUrl")};
                !a.title.isEmpty() || !a.awardName.isEmpty() || !a.result.isEmpty()) out.awards.append(a);
        });
    return {};
}

QString parseMemory(const QJsonObject &rn, const QString &path, SongWiki &out)
{
    JsonReader r(rn, path + QStringLiteral(".rnData")), f(r.object("firstListen"), path + QStringLiteral(".rnData.firstListen")),
               t(r.object("totalPlay"), path + QStringLiteral(".rnData.totalPlay"));
    out.memory = {f.string("period"), f.string("season"), f.string("time"), f.integer("timestamp"), t.integer("playCount"), t.string("text")};
    return !r.ok() ? r.error() : (!f.ok() ? f.error() : t.error());
}

void parseCreators(const QJsonObject &root, SongWiki &out)
{
    JsonReader rr(root, QStringLiteral("creators")); const QJsonObject data = rr.object("data");
    if (root.isEmpty() || !rr.ok()) return;
    for (const QJsonValue &rv : data.value(QStringLiteral("songCreatorsRoleVos")).toArray()) {
        const QJsonObject roleObj = rv.toObject();
        SongWikiCreatorRole role{roleObj.value(QStringLiteral("roleName")).toString(), {}};
        for (const QJsonValue &pv : roleObj.value(QStringLiteral("creatorMetaVOS")).toArray()) {
            JsonReader r(pv.toObject());
            if (SongWikiCreator p{r.integer("artistId"), r.string("artistName"), r.string("artistPic"), r.boolean("isSub")}; !p.name.isEmpty()) role.people.append(p);
        }
        if (!role.people.isEmpty()) out.creators.append(role);
    }
}

void parseChorus(const QJsonObject &root, qint64 songId, SongWiki &out)
{
    if (root.isEmpty()) return;
    QJsonArray items = root.value(QStringLiteral("chorus")).toArray();
    if (items.isEmpty()) items = root.value(QStringLiteral("data")).toArray();
    for (const QJsonValue &v : items) {
        const QJsonObject item = v.toObject();
        if (qint64(item.value(QStringLiteral("id")).toDouble()) != songId) continue;
        const double start = item.value(QStringLiteral("startTime")).toDouble(), end = item.value(QStringLiteral("endTime")).toDouble();
        if (start >= 0 && end > start) {
            const QJsonValue locked = item.value(QStringLiteral("ugcLocked"));
            out.chorus = {start / 1000.0, end / 1000.0, locked.isBool() ? locked.toBool() : locked.toInt() != 0};
        }
        break;
    }
}

template <typename List, typename Fn>
QVariantList mapList(const List &items, Fn &&toMap)
{
    QVariantList out; out.reserve(items.size()); for (const auto &item : items) out.append(toMap(item)); return out;
}
} // namespace

Result<SongWiki> SongWiki::fromApi(const QJsonObject &wikiRoot, const QJsonObject &creatorsRoot, const QJsonObject &chorusRoot, qint64 songId)
{
    if (songId <= 0) return Result<SongWiki>::failure(endpointError(ErrorKind::InvalidRequest, WikiEndpoint, QStringLiteral("songId must be positive")));
    JsonReader root(wikiRoot, QStringLiteral("wiki")); const QJsonObject data = root.object("data");
    if (!root.ok() || !root.has("data")) return parseWikiFailure(QStringLiteral("missing wiki.data"), QStringLiteral("wiki.data"));
    JsonReader dr(data, QStringLiteral("wiki.data")); const QJsonArray blocks = dr.array("blocks");
    if (!dr.ok() || !dr.has("blocks")) return parseWikiFailure(QStringLiteral("missing wiki.data.blocks"), QStringLiteral("wiki.data.blocks"));

    SongWiki out; out.songId = songId;
    for (qsizetype i = 0; i < blocks.size(); ++i) {
        const QString path = QStringLiteral("wiki.data.blocks[%1]").arg(i);
        JsonReader br(blocks.at(i).toObject(), path); const QJsonObject rn = br.object("rnData");
        if (!br.ok()) return parseWikiFailure(br.error(), path);
        if (rn.isEmpty()) continue;
        if (rn.contains(QStringLiteral("firstListen")) || rn.contains(QStringLiteral("totalPlay")))
            if (const QString err = parseMemory(rn, path, out); !err.isEmpty()) return parseWikiFailure(err, path);
        if (rn.contains(QStringLiteral("songName"))) {
            JsonReader d(rn, path + QStringLiteral(".rnData"));
            out.songName = d.string("songName"); out.albumName = d.string("albumName");
            out.artistName = d.string("artistName"); out.cover = d.string("coverImage");
            if (!d.ok()) return parseWikiFailure(d.error(), path + QStringLiteral(".rnData"));
        }
        const QJsonArray subBlocks = rn.value(QStringLiteral("blocks")).toArray();
        for (qsizetype j = 0; j < subBlocks.size(); ++j) {
            const QString subPath = QStringLiteral("%1.rnData.blocks[%2]").arg(path).arg(j);
            JsonReader sub(subBlocks.at(j).toObject(), subPath);
            const QString code = sub.string("blockCode"); const QJsonObject info = sub.object("blockInfo");
            if (!sub.ok()) return parseWikiFailure(sub.error(), subPath);
            if (const QString err = appendBlock(code, info, fieldPath(subPath, "blockInfo"), out); !err.isEmpty()) return parseWikiFailure(err, subPath);
        }
    }

    parseCreators(creatorsRoot, out); parseChorus(chorusRoot, songId, out);
    out.empty = out.songName.isEmpty() && out.description.isEmpty() && out.basic.isEmpty() && out.creators.isEmpty()
        && out.mvs.isEmpty() && out.reviews.isEmpty() && out.sheets.isEmpty() && out.entertainments.isEmpty()
        && out.awards.isEmpty() && out.memory.text.isEmpty() && out.memory.time.isEmpty() && !out.chorus.valid();
    return Result<SongWiki>::success(std::move(out));
}

QVariantMap SongWiki::toVariantMap() const
{
    return {
        {"songId", songId}, {"loaded", true}, {"empty", empty}, {"songName", songName},
        {"albumName", albumName}, {"artistName", artistName}, {"cover", cover}, {"description", description},
        {"memory", QVariantMap{{"period", memory.period}, {"season", memory.season}, {"time", memory.time}, {"timestamp", memory.timestamp}, {"playCount", memory.playCount}, {"text", memory.text}}},
        {"chorus", QVariantMap{{"start", chorus.start}, {"end", chorus.end}, {"locked", chorus.locked}}},
        {"basic", mapList(basic, [](const auto &r) { return QVariantMap{{"title", r.title}, {"content", r.content}, {"tags", QVariantList(r.tags.cbegin(), r.tags.cend())}}; })},
        {"creators", mapList(creators, [](const auto &role) { return QVariantMap{{"role", role.role}, {"people", mapList(role.people, [](const auto &p) { return QVariantMap{{"id", p.artistId}, {"name", p.name}, {"avatar", p.avatar}, {"subscribed", p.subscribed}}; })}}; })},
        {"mvs", mapList(mvs, [](const auto &m) { return QVariantMap{{"id", m.id}, {"jumpUrl", m.jumpUrl}, {"name", m.name}, {"artist", m.artist}, {"cover", m.cover}, {"duration", m.duration}, {"publishTime", m.publishTime}, {"playCount", m.playCount}}; })},
        {"reviews", mapList(reviews, [](const auto &r) { return QVariantMap{{"id", r.id}, {"type", r.type}, {"content", r.content}, {"user", r.user}, {"likes", r.likes}}; })},
        {"sheets", mapList(sheets, [](const auto &s) { return QVariantMap{{"id", s.id}, {"name", s.name}, {"types", QVariantList(s.types.cbegin(), s.types.cend())}, {"difficulty", s.difficulty}, {"key", s.key}, {"bpm", s.bpm}, {"pages", s.pages}, {"cover", s.cover}}; })},
        {"entertainments", mapList(entertainments, [](const auto &e) { return QVariantMap{{"title", e.title}, {"type", e.type}, {"resourceType", e.resourceType}, {"cover", e.cover}}; })},
        {"awards", mapList(awards, [](const auto &a) { return QVariantMap{{"title", a.title}, {"awardName", a.awardName}, {"result", a.result}, {"cover", a.cover}, {"jumpUrl", a.jumpUrl}}; })},
    };
}

QJsonObject SongWiki::toJson() const { return QJsonObject::fromVariantMap(toVariantMap()); }
} // namespace ncm::sdk
