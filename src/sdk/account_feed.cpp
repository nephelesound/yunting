#include "sdk/account_feed.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonValue>

#include <utility>

namespace ncm::sdk {
namespace {

constexpr auto ToplistDetailPath = "api/toplist/detail";
constexpr auto HotSearchListPath = "api/hotsearchlist/get";
constexpr auto LikedIdsPath = "api/song/like/get";

constexpr qsizetype MaxToplists = 12;
constexpr qsizetype MaxHotSearches = 20;

Result<ToplistPreview> previewFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path);
    ToplistPreview p{r.string("first"), r.string("second")};
    return r.ok() ? Result<ToplistPreview>::success(p) : parseFailure<ToplistPreview>(QString::fromLatin1(ToplistDetailPath), r);
}

Result<Toplist> toplistFrom(const QJsonObject &object, const QString &path)
{
    const QString endpoint = QString::fromLatin1(ToplistDetailPath);
    JsonReader r(object, path);
    Toplist t{r.number("id"), r.string("name"), r.string("coverImgUrl"), r.string("updateFrequency"), r.number("trackCount"), {}};
    const QJsonArray tracks = r.array("tracks");
    if (!r.ok()) return parseFailure<Toplist>(endpoint, r);
    auto preview = parseObjectArray<ToplistPreview>(tracks, fieldPath(path, "tracks"), endpoint, previewFrom);
    if (!preview) return Result<Toplist>::failure(preview.error);
    t.preview = std::move(*preview.value);
    return Result<Toplist>::success(t);
}

Result<HotSearch> hotSearchFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path);
    HotSearch hot{r.string("searchWord"), r.string("content"), r.number("score")};
    return r.ok() ? Result<HotSearch>::success(hot) : parseFailure<HotSearch>(QString::fromLatin1(HotSearchListPath), r);
}

template <typename Item, typename Fn>
Result<QList<Item>> parseCappedArray(const QJsonObject &root, const char *endpointCstr,
                                     const QString &rootPath, const char *key, qsizetype cap,
                                     Fn &&parseItem)
{
    const QString endpoint = QString::fromLatin1(endpointCstr);
    const QString listPath = fieldPath(rootPath, key);
    JsonReader reader(root, rootPath);
    QJsonArray rows = reader.array(key);
    if (!reader.ok())
        return parseFailure<QList<Item>>(endpoint, reader, listPath);
    if (rows.size() > cap) {
        QJsonArray truncated;
        for (qsizetype i = 0; i < cap; ++i)
            truncated.append(rows.at(i));
        rows = std::move(truncated);
    }
    return parseObjectArray<Item>(rows, listPath, endpoint, parseItem);
}

} // namespace

Result<QList<Toplist>> parseToplists(const QJsonObject &root)
{
    return parseCappedArray<Toplist>(root, ToplistDetailPath, QStringLiteral("toplists"), "list",
                                     MaxToplists, toplistFrom);
}

Result<QList<HotSearch>> parseHotSearches(const QJsonObject &root)
{
    return parseCappedArray<HotSearch>(root, HotSearchListPath, QStringLiteral("hotSearches"),
                                       "data", MaxHotSearches, hotSearchFrom);
}

Result<LikedIds> parseLikedIds(const QJsonObject &root)
{
    const QString endpoint = QString::fromLatin1(LikedIdsPath);
    const QString rootPath = QStringLiteral("likedIds");
    const QString idsPath = fieldPath(rootPath, "ids");
    JsonReader reader(root, rootPath);
    const QJsonArray values = reader.array("ids");
    if (!reader.ok())
        return parseFailure<LikedIds>(endpoint, reader, idsPath);

    LikedIds liked;
    liked.ids.reserve(values.size());
    for (qsizetype i = 0; i < values.size(); ++i) {
        if (!values.at(i).isDouble()) {
            const QString itemPath = indexedPath(idsPath, i);
            return Result<LikedIds>::failure(endpointError(
                ErrorKind::Parse, endpoint, itemPath + QStringLiteral(": expected number"),
                itemPath));
        }
        liked.ids.append(values.at(i).toDouble());
    }
    return Result<LikedIds>::success(std::move(liked));
}

} // namespace ncm::sdk
