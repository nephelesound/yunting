#include "sdk/listen_data.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonValue>

namespace ncm::sdk {
namespace {

constexpr auto TotalPath = "api/content/activity/listen/data/total";
constexpr auto RealtimePath = "api/content/activity/listen/data/realtime/report";
constexpr auto RankPath = "api/content/activity/listen/data/song/play/rank";

static Result<QJsonObject> readDataObject(const QJsonObject &root, const QString &rootPath, const char *endpoint)
{
    const auto data = requireObject(root, "data", rootPath, endpoint);
    if (!data) return Result<QJsonObject>::failure(data.error);
    if (data.value->isEmpty()) return missingFailure<QJsonObject>(QString::fromLatin1(endpoint), fieldPath(rootPath, "data"), QStringLiteral("object"));
    return data;
}
} // namespace

Result<ListenTotal> parseListenTotal(const QJsonObject &root)
{
    const auto data = readDataObject(root, QStringLiteral("listenTotal"), TotalPath);
    if (!data) return Result<ListenTotal>::failure(data.error);
    JsonReader r(*data.value, QStringLiteral("listenTotal.data"));
    ListenTotal total{r.integer("totalDuration")};
    return r.ok() ? Result<ListenTotal>::success(total) : parseFailure<ListenTotal>(QString::fromLatin1(TotalPath), r);
}

Result<ListenRealtime> parseListenRealtime(const QJsonObject &root)
{
    const auto data = readDataObject(root, QStringLiteral("listenRealtime"), RealtimePath);
    if (!data) return Result<ListenRealtime>::failure(data.error);
    JsonReader r(*data.value, QStringLiteral("listenRealtime.data"));
    ListenRealtime rt{r.integer("startTime"), r.integer("endTime"), r.string("userNickName"),
                      r.object("listenTimeDistributionBlock"), r.object("weekFriendsListenBlock"), r.object("weekTodayListenBlock")};
    return r.ok() ? Result<ListenRealtime>::success(rt) : parseFailure<ListenRealtime>(QString::fromLatin1(RealtimePath), r);
}

Result<ListenRank> parseListenRank(const QJsonObject &root)
{
    const QString dataPath = QStringLiteral("listenRank.data"), endpoint = QString::fromLatin1(RankPath);
    const auto data = readDataObject(root, QStringLiteral("listenRank"), RankPath);
    if (!data) return Result<ListenRank>::failure(data.error);
    JsonReader r(*data.value, dataPath);
    ListenRank rk{r.integer("startTime"), r.integer("endTime"), r.integer("songCount"), {}};
    const QJsonArray songRows = r.array("songItems");
    if (!r.ok()) return parseFailure<ListenRank>(endpoint, r);
    auto parsed = parseObjectArray<ListenRankSong>(songRows, fieldPath(dataPath, "songItems"), endpoint,
        [&endpoint](const QJsonObject &row, const QString &itemPath) -> Result<ListenRankSong> {
            JsonReader sr(row, itemPath);
            ListenRankSong song{sr.integer("songId"), sr.string("songName"), sr.string("albumName"),
                                sr.string("picUrl"), sr.integer("playCount"), {}};
            const QJsonArray artistRows = sr.array("artists");
            if (!sr.ok()) return parseFailure<ListenRankSong>(endpoint, sr);
            auto artists = parseObjectArray<ListenRankArtist>(artistRows, fieldPath(itemPath, "artists"), endpoint,
                [&endpoint](const QJsonObject &a, const QString &artistPath) {
                    JsonReader ar(a, artistPath);
                    ListenRankArtist artist{ar.integer("artistId"), ar.string("artistName")};
                    return ar.ok() ? Result<ListenRankArtist>::success(artist) : parseFailure<ListenRankArtist>(endpoint, ar);
                });
            if (!artists) return Result<ListenRankSong>::failure(std::move(artists.error));
            song.artists = std::move(*artists.value);
            return Result<ListenRankSong>::success(std::move(song));
        });
    if (!parsed) return Result<ListenRank>::failure(std::move(parsed.error));
    rk.items = std::move(*parsed.value);
    return Result<ListenRank>::success(std::move(rk));
}

} // namespace ncm::sdk
