#include "sdk/discovery.h"

#include "ncmclient.h"
#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrlQuery>
#include <algorithm>
#include <utility>

namespace ncm::sdk {
namespace {
constexpr auto NewSongsPath = "api/personalized/newsong", NewAlbumsPath = "api/album/new", HighQualityPath = "api/playlist/highquality/list",
               HighQualityTagsPath = "api/playlist/highquality/tags", BannersPath = "api/v2/banner/get", CataloguePath = "api/playlist/catalogue";
} // namespace

Result<QList<NewSong>> parseNewSongs(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("discovery.newSongs");
    const auto items = requireArray(root, "result", rootPath, NewSongsPath);
    if (!items) return Result<QList<NewSong>>::failure(items.error);
    QList<NewSong> songs;
    for (qsizetype i = 0; i < items.value->size(); ++i) {
        const QString itemPath = indexedPath(fieldPath(rootPath, "result"), i);
        JsonReader itemReader(items.value->at(i).toObject(), itemPath);
        const QJsonObject song = itemReader.object("song");
        if (!itemReader.ok()) return parseFailure<QList<NewSong>>(NewSongsPath, itemReader, itemPath);
        if (song.isEmpty()) continue;
        const auto parsed = parseTrack(song);
        if (!parsed) return Result<QList<NewSong>>::failure(endpointError(ErrorKind::Parse, NewSongsPath, parsed.error.message, parsed.error.path));
        const Track &t = *parsed.value;
        NewSong out{t.id, t.name, {}, t.albumId, t.albumName, t.cover.isEmpty() ? itemReader.string("picUrl") : t.cover, t.duration, int(t.fee), t.alias, t.quality, t.mv};
        for (const TrackArtist &a : t.artists) if (a.id > 0 || !a.name.isEmpty()) out.artists.append({a.id, a.name});
        if (out.songId > 0) songs.append(std::move(out));
    }
    return Result<QList<NewSong>>::success(std::move(songs));
}

Track trackFromNewSong(const NewSong &s)
{
    Track t; t.id = s.songId; t.name = s.name; t.albumId = s.albumId; t.albumName = s.albumName;
    t.cover = s.cover; t.duration = s.duration; t.fee = s.fee; t.alias = s.alias; t.quality = s.quality; t.mv = s.mv;
    for (const NewSongArtist &a : s.artists) t.artists.append({a.id, a.name});
    return t;
}

Result<QList<NewAlbum>> parseNewAlbums(const QJsonObject &root)
{
    return parseListEndpoint<NewAlbum>(root, "albums", QStringLiteral("discovery.newAlbums"), NewAlbumsPath,
        [](const QJsonObject &obj, const QString &path) -> Result<NewAlbum> {
            JsonReader item(obj, path), artist(item.object("artist"), fieldPath(path, "artist"));
            NewAlbum out{item.integer("id"), item.string("name"), item.string("picUrl"), item.integer("publishTime"),
                         artist.integer("id"), artist.string("name"), objectNameList(item.array("artists")), item.integer("size")};
            return (!item.ok() || !artist.ok()) ? parseFailure<NewAlbum>(NewAlbumsPath, item.ok() ? artist : item, path) : Result<NewAlbum>::success(std::move(out));
        }, [](const NewAlbum &a) { return a.id > 0; });
}

Result<HighQualityPlaylistPage> parseHighQualityPlaylists(const QJsonObject &root)
{
    return parsePagedObject<HighQualityPlaylistPage, HighQualityPlaylist>(root, "playlists", QStringLiteral("discovery.highQualityPlaylists"), HighQualityPath,
        [](JsonReader &r, HighQualityPlaylistPage &p) { p.more = r.boolean("more"); p.lasttime = r.integer("lasttime"); },
        [](const QJsonObject &obj, const QString &path) -> Result<HighQualityPlaylist> {
            JsonReader item(obj, path), creator(item.object("creator"), fieldPath(path, "creator"));
            HighQualityPlaylist out{item.integer("id"), item.string("name"), item.string("coverImgUrl"), item.string("description"),
                                    item.integer("trackCount"), item.integer("playCount"), item.integer("subscribedCount"),
                                    creator.integer("userId"), creator.string("nickname"), item.integer("updateTime")};
            return (!item.ok() || !creator.ok()) ? parseFailure<HighQualityPlaylist>(HighQualityPath, item.ok() ? creator : item, path)
                                                 : Result<HighQualityPlaylist>::success(std::move(out));
        });
}

Result<QList<HighQualityTag>> parseHighQualityTags(const QJsonObject &root)
{
    return parseListEndpoint<HighQualityTag>(root, "tags", QStringLiteral("discovery.highQualityTags"), HighQualityTagsPath,
        [](const QJsonObject &obj, const QString &path) -> Result<HighQualityTag> {
            JsonReader r(obj, path);
            HighQualityTag out{r.integer("id"), r.string("name"), int(r.integer("type")), int(r.integer("category")), r.boolean("hot")};
            return r.ok() ? Result<HighQualityTag>::success(std::move(out)) : parseFailure<HighQualityTag>(HighQualityTagsPath, r, path);
        }, [](const HighQualityTag &t) { return !t.name.isEmpty(); });
}

Result<QList<Banner>> parseBanners(const QJsonObject &root)
{
    return parseListEndpoint<Banner>(root, "banners", QStringLiteral("discovery.banners"), BannersPath,
        [](const QJsonObject &obj, const QString &path) -> Result<Banner> {
            JsonReader r(obj, path);
            Banner out{r.string("typeTitle"), r.string("imageUrl"), r.string("url"), int(r.integer("targetType")), r.integer("targetId")};
            return r.ok() ? Result<Banner>::success(std::move(out)) : parseFailure<Banner>(BannersPath, r, path);
        }, [](const Banner &b) { return !b.imageUrl.isEmpty(); });
}

void fetchNewSongs(NcmClient &client, int limit, QObject *context, NewSongsCallback cb)
{
    fetchPostForm<QList<NewSong>>(client, context, QString::fromLatin1(NewSongsPath),
        buildForm({{"type", QStringLiteral("recommend")}, {"limit", QString::number(std::max(1, limit))}, {"areaId", QStringLiteral("0")}}),
        false, parseNewSongs, std::move(cb));
}

void fetchNewAlbums(NcmClient &client, int limit, int offset, QString area, QObject *context, NewAlbumsCallback cb)
{
    fetchPostForm<QList<NewAlbum>>(client, context, QString::fromLatin1(NewAlbumsPath),
        buildForm({{"limit", QString::number(std::max(1, limit))}, {"offset", QString::number(std::max(0, offset))},
                   {"total", QStringLiteral("true")}, {"area", area.isEmpty() ? QStringLiteral("ALL") : area}}),
        false, parseNewAlbums, std::move(cb));
}

void fetchHighQualityPlaylists(NcmClient &client, QString cat, int limit, qint64 before, QObject *context, HighQualityPlaylistsCallback cb)
{
    fetchPostForm<HighQualityPlaylistPage>(client, context, QString::fromLatin1(HighQualityPath),
        buildForm({{"cat", cat.isEmpty() ? QStringLiteral("全部") : cat}, {"limit", QString::number(std::max(1, limit))},
                   {"lasttime", QString::number(std::max<qint64>(0, before))}, {"total", QStringLiteral("true")}}),
        false, [](const QJsonObject &root) {
            auto page = parseHighQualityPlaylists(root);
            if (page) page.value->items.removeIf([](const HighQualityPlaylist &p) { return p.id <= 0; });
            return page;
        }, std::move(cb));
}

void fetchHighQualityTags(NcmClient &client, QObject *context, HighQualityTagsCallback cb)
{ fetchPostForm<QList<HighQualityTag>>(client, context, QString::fromLatin1(HighQualityTagsPath), {}, false, parseHighQualityTags, std::move(cb)); }

void fetchBanners(NcmClient &client, QObject *context, BannersCallback cb)
{ fetchPostForm<QList<Banner>>(client, context, QString::fromLatin1(BannersPath), buildForm({{"clientType", QStringLiteral("pc")}}), false, parseBanners, std::move(cb)); }

Result<PlaylistCatalogue> parsePlaylistCatalogue(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("discovery.playlistCatalogue");
    JsonReader reader(root, rootPath), allReader(reader.object("all"), fieldPath(rootPath, "all"));
    PlaylistCatalogue out{allReader.string("name"), {}};
    if (!allReader.ok()) return parseFailure<PlaylistCatalogue>(CataloguePath, allReader, fieldPath(rootPath, "all"));
    const QJsonArray sub = reader.array("sub");
    if (!reader.ok()) return parseFailure<PlaylistCatalogue>(CataloguePath, reader, fieldPath(rootPath, "sub"));
    auto parsed = parseObjectArray<PlaylistCatalogueTag>(sub, fieldPath(rootPath, "sub"), QString::fromLatin1(CataloguePath),
        [](const QJsonObject &obj, const QString &path) -> Result<PlaylistCatalogueTag> {
            JsonReader item(obj, path);
            PlaylistCatalogueTag tag{item.string("name"), int(item.integer("category")), item.integer("resourceCount"), item.boolean("hot")};
            return item.ok() ? Result<PlaylistCatalogueTag>::success(std::move(tag)) : parseFailure<PlaylistCatalogueTag>(CataloguePath, item, path);
        }, [](const PlaylistCatalogueTag &t) { return !t.name.isEmpty(); });
    if (!parsed) return Result<PlaylistCatalogue>::failure(parsed.error);
    out.tags = std::move(*parsed.value);
    return Result<PlaylistCatalogue>::success(std::move(out));
}

void fetchPlaylistCatalogue(NcmClient &client, QObject *context, PlaylistCatalogueCallback cb)
{ fetchGet<PlaylistCatalogue>(client, context, QString::fromLatin1(CataloguePath), {}, false, parsePlaylistCatalogue, std::move(cb)); }
} // namespace ncm::sdk
