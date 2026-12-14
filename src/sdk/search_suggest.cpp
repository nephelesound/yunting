#include "sdk/search_suggest.h"

#include "ncmclient.h"
#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrlQuery>
#include <utility>

namespace ncm::sdk {
namespace {

constexpr auto SuggestPath = "api/search/suggest/web";
constexpr auto ResultPath = "searchSuggest.result";

Result<SearchSuggestArtist> artistFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path);
    SearchSuggestArtist a{r.integer("id"), r.string("name"), r.string("picUrl"), r.stringList("alias")};
    if (a.id <= 0) r.fail(QStringLiteral("id must be positive"));
    return r.ok() ? Result<SearchSuggestArtist>::success(a) : parseFailure<SearchSuggestArtist>(SuggestPath, r, path);
}

Result<SearchSuggestSong> songFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path);
    SearchSuggestSong song;
    song.id = r.integer("id"); song.name = r.string("name"); song.alias = r.stringList("alias");
    const QJsonArray artistValues = r.array("artists");
    if (!r.ok()) return parseFailure<SearchSuggestSong>(SuggestPath, r, path);

    auto artists = parseObjectArray<QString>(artistValues, fieldPath(path, "artists"), QString::fromLatin1(SuggestPath),
        [](const QJsonObject &o, const QString &p) -> Result<QString> {
            JsonReader ar(o, p);
            const QString name = ar.string("name");
            return ar.ok() ? Result<QString>::success(name) : parseFailure<QString>(SuggestPath, ar, p);
        }, [](const QString &name) { return !name.isEmpty(); });
    if (!artists) return Result<SearchSuggestSong>::failure(artists.error);
    song.artists = std::move(*artists.value);

    const QString albumPath = fieldPath(path, "album");
    JsonReader al(r.object("album"), albumPath);
    if (!r.ok()) return parseFailure<SearchSuggestSong>(SuggestPath, r, path);
    song.albumId = al.integer("id"); song.albumName = al.string("name"); song.duration = r.integer("duration") / 1000;
    if (!al.ok()) return parseFailure<SearchSuggestSong>(SuggestPath, al, albumPath);
    if (song.id <= 0) r.fail(QStringLiteral("id must be positive"));
    return r.ok() ? Result<SearchSuggestSong>::success(song) : parseFailure<SearchSuggestSong>(SuggestPath, r, path);
}

Result<SearchSuggestAlbum> albumFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path);
    SearchSuggestAlbum a;
    a.id = r.integer("id"); a.name = r.string("name");
    const QJsonObject artist = r.object("artist");
    a.publishTime = r.integer("publishTime"); a.size = r.integer("size");
    if (!r.ok()) return parseFailure<SearchSuggestAlbum>(SuggestPath, r, path);

    const QString artistPath = fieldPath(path, "artist");
    JsonReader ar(artist, artistPath);
    a.artistId = ar.integer("id"); a.artistName = ar.string("name");
    if (!ar.ok()) return parseFailure<SearchSuggestAlbum>(SuggestPath, ar, artistPath);
    if (a.id <= 0) r.fail(QStringLiteral("id must be positive"));
    return r.ok() ? Result<SearchSuggestAlbum>::success(a) : parseFailure<SearchSuggestAlbum>(SuggestPath, r, path);
}

Result<SearchSuggestPlaylist> playlistFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path);
    SearchSuggestPlaylist p{r.integer("id"), r.string("name"), r.string("coverImgUrl"), r.string("description"),
                            r.integer("trackCount"), r.integer("playCount"), r.integer("userId")};
    if (p.id <= 0) r.fail(QStringLiteral("id must be positive"));
    return r.ok() ? Result<SearchSuggestPlaylist>::success(p) : parseFailure<SearchSuggestPlaylist>(SuggestPath, r, path);
}

template <typename Item, typename Fn>
std::optional<Error> parseSection(JsonReader &reader, const QString &resultPath, const char *key, Fn &&fn, QList<Item> &out)
{
    const QJsonArray arr = reader.array(key);
    const QString path = fieldPath(resultPath, key);
    if (!reader.ok()) return parseFailure<QList<Item>>(SuggestPath, reader, path).error;
    auto parsed = parseObjectArray<Item>(arr, path, QString::fromLatin1(SuggestPath), fn);
    if (!parsed) return parsed.error;
    out = std::move(*parsed.value);
    return std::nullopt;
}
} // namespace

Result<SearchSuggestions> parseSearchSuggestions(const QJsonObject &root, QString query)
{
    const QString resultPath = QString::fromLatin1(ResultPath);
    const auto resultObj = requireObject(root, "result", QStringLiteral("searchSuggest"), SuggestPath);
    if (!resultObj) return Result<SearchSuggestions>::failure(resultObj.error);

    JsonReader reader(*resultObj.value, resultPath);
    SearchSuggestions s;
    s.query = std::move(query);
    if (auto err = parseSection(reader, resultPath, "artists", artistFrom, s.artists)) return Result<SearchSuggestions>::failure(*err);
    if (auto err = parseSection(reader, resultPath, "songs", songFrom, s.songs)) return Result<SearchSuggestions>::failure(*err);
    if (auto err = parseSection(reader, resultPath, "albums", albumFrom, s.albums)) return Result<SearchSuggestions>::failure(*err);
    if (auto err = parseSection(reader, resultPath, "playlists", playlistFrom, s.playlists)) return Result<SearchSuggestions>::failure(*err);
    s.order = reader.stringList("order");
    return reader.ok() ? Result<SearchSuggestions>::success(std::move(s)) : parseFailure<SearchSuggestions>(SuggestPath, reader);
}

void fetchSearchSuggestions(NcmClient &client, QString query, QObject *context, SearchSuggestionsCallback callback)
{
    QUrlQuery form = buildForm({{"s", query}});
    fetchPostForm<SearchSuggestions>(client, context, QString::fromLatin1(SuggestPath), std::move(form), false,
        [query = std::move(query)](const QJsonObject &root) { return parseSearchSuggestions(root, query); },
        std::move(callback));
}

} // namespace ncm::sdk
