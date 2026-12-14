#include "sdk/library.h"

#include "ncmclient.h"
#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <algorithm>
#include <utility>

namespace ncm::sdk {
namespace {
constexpr auto ArtistSublistPath = "artist/sublist", AlbumSublistPath = "album/sublist", MvSublistPath = "cloudvideo/allvideo/sublist";

Result<SubscribedArtist> artistFrom(const QJsonObject &o, const QString &path, const char *ep)
{
    JsonReader r(o, path);
    SubscribedArtist a{r.integer("id"), r.string("name"), r.string("picUrl"), r.string("trans"),
                       r.stringList("alias"), r.integer("albumSize"), r.integer("mvSize"), r.string("info")};
    if (a.cover.isEmpty()) a.cover = r.string("img1v1Url");
    if (a.id <= 0) r.fail(QStringLiteral("id must be positive"));
    return r.ok() ? Result<SubscribedArtist>::success(a) : parseFailure<SubscribedArtist>(ep, r, path);
}

Result<SubscribedAlbum> albumFrom(const QJsonObject &o, const QString &path, const char *ep)
{
    JsonReader r(o, path);
    SubscribedAlbum a;
    a.id = r.integer("id"); a.name = r.string("name"); a.cover = r.string("picUrl");
    a.size = r.integer("size"); a.subTime = r.integer("subTime"); a.alias = r.stringList("alias");
    const QJsonArray artists = r.array("artists");
    for (qsizetype i = 0; i < artists.size(); ++i) {
        const QString ap = indexedPath(fieldPath(path, "artists"), i);
        if (!artists.at(i).isObject()) return itemTypeFailure<SubscribedAlbum>(ep, ap);
        JsonReader ar(artists.at(i).toObject(), ap);
        const qint64 artistId = ar.integer("id"); const QString artistName = ar.string("name");
        if (!ar.ok()) return parseFailure<SubscribedAlbum>(ep, ar, ap);
        if (a.artists.isEmpty()) { a.artistId = artistId; a.artistName = artistName; }
        if (!artistName.isEmpty()) a.artists.append(artistName);
    }
    if (a.id <= 0) r.fail(QStringLiteral("id must be positive"));
    return r.ok() ? Result<SubscribedAlbum>::success(a) : parseFailure<SubscribedAlbum>(ep, r, path);
}

Result<SubscribedMv> mvFrom(const QJsonObject &o, const QString &path, const char *ep)
{
    JsonReader r(o, path);
    SubscribedMv mv{r.string("vid"), static_cast<int>(r.integer("type")), r.string("title"),
                    r.string("coverUrl"), r.integer("durationms") / 1000, r.integer("playTime"), 0, {}};
    if (const QJsonArray creators = r.array("creator"); !creators.isEmpty()) {
        const QString cp = fieldPath(path, "creator[0]");
        if (!creators.first().isObject()) return itemTypeFailure<SubscribedMv>(ep, cp);
        JsonReader cr(creators.first().toObject(), cp);
        mv.creatorId = cr.integer("userId"); mv.creatorName = cr.string("userName");
        if (!cr.ok()) return parseFailure<SubscribedMv>(ep, cr, cp);
    }
    if (mv.id.isEmpty()) r.fail(QStringLiteral("vid must not be empty"));
    return r.ok() ? Result<SubscribedMv>::success(mv) : parseFailure<SubscribedMv>(ep, r, path);
}

template <typename Page, typename Item, typename Fn>
Result<Page> parseSublistPage(const QJsonObject &root, const QString &rp, const char *ep, Fn &&fn, qint64 *paidCount = nullptr)
{
    return parsePagedObject<Page, Item>(root, "data", rp, ep,
        [paidCount](JsonReader &r, Page &p) { p.count = r.integer("count"); if (paidCount) *paidCount = r.integer("paidCount"); p.hasMore = r.boolean("hasMore"); },
        [&](const QJsonObject &o, const QString &p) { return fn(o, p, ep); });
}

template <typename Page, typename Parser, typename Callback>
void fetchSublistPage(NcmClient &c, const char *ep, int limit, int offset, QObject *ctx, Parser &&parser, Callback &&cb)
{
    const int off = std::max(0, offset);
    fetchPostWeapi<Page>(c, ctx, QString::fromLatin1(ep),
        {{QStringLiteral("limit"), limit > 0 ? limit : 25}, {QStringLiteral("offset"), off}, {QStringLiteral("total"), true}},
        true, [off, parser = std::forward<Parser>(parser)](const QJsonObject &root) {
            auto page = parser(root); if (page) page.value->offset = off; return page;
        }, std::forward<Callback>(cb));
}
} // namespace

Result<SubscribedArtistPage> parseSubscribedArtists(const QJsonObject &root) { return parseSublistPage<SubscribedArtistPage, SubscribedArtist>(root, QStringLiteral("library.artists"), ArtistSublistPath, artistFrom); }
Result<SubscribedAlbumPage> parseSubscribedAlbums(const QJsonObject &root)
{
    qint64 paid = 0; auto page = parseSublistPage<SubscribedAlbumPage, SubscribedAlbum>(root, QStringLiteral("library.albums"), AlbumSublistPath, albumFrom, &paid);
    if (page) page.value->paidCount = paid;
    return page;
}
Result<SubscribedMvPage> parseSubscribedMvs(const QJsonObject &root) { return parseSublistPage<SubscribedMvPage, SubscribedMv>(root, QStringLiteral("library.mvs"), MvSublistPath, mvFrom); }
void fetchSubscribedArtists(NcmClient &c, int limit, int offset, QObject *ctx, SubscribedArtistsCallback cb) { fetchSublistPage<SubscribedArtistPage>(c, ArtistSublistPath, limit, offset, ctx, parseSubscribedArtists, std::move(cb)); }
void fetchSubscribedAlbums(NcmClient &c, int limit, int offset, QObject *ctx, SubscribedAlbumsCallback cb) { fetchSublistPage<SubscribedAlbumPage>(c, AlbumSublistPath, limit, offset, ctx, parseSubscribedAlbums, std::move(cb)); }
void fetchSubscribedMvs(NcmClient &c, int limit, int offset, QObject *ctx, SubscribedMvsCallback cb) { fetchSublistPage<SubscribedMvPage>(c, MvSublistPath, limit, offset, ctx, parseSubscribedMvs, std::move(cb)); }

} // namespace ncm::sdk
