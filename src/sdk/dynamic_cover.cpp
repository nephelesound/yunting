#include "sdk/dynamic_cover.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QUrlQuery>
#include <utility>

namespace ncm::sdk {
namespace {

constexpr auto DynamicCoverPath = "api/songplay/dynamic-cover";

QString firstString(const QJsonObject &object, std::initializer_list<const char *> keys)
{
    for (const char *key : keys) {
        const QJsonValue value = object.value(QLatin1String(key));
        if (value.isString() && !value.toString().isEmpty())
            return value.toString();
    }
    return {};
}


} // namespace

Result<DynamicCover> parseDynamicCover(const QJsonObject &root, qint64 songId)
{
    if (songId <= 0) return invalidFailure<DynamicCover>(QString::fromLatin1(DynamicCoverPath), QStringLiteral("songId must be positive"));
    JsonReader reader(root, QStringLiteral("dynamicCover"));
    const QJsonObject data = reader.object("data");
    if (!reader.ok()) return parseFailure<DynamicCover>(DynamicCoverPath, reader, QStringLiteral("dynamicCover.data"));

    DynamicCover cover;
    cover.songId = songId;
    if (data.isEmpty()) return Result<DynamicCover>::success(cover);

    cover.url = firstString(data, {"videoPlayUrl", "url"});
    JsonReader dr(data, QStringLiteral("dynamicCover.data"));
    cover.width = static_cast<int>(dr.integer("width"));
    if (cover.width == 0) cover.width = static_cast<int>(dr.integer("weight")); // upstream typo
    cover.height = static_cast<int>(dr.integer("height"));
    cover.needTransition = dr.boolean("needTransition");
    if (!dr.ok()) return parseFailure<DynamicCover>(DynamicCoverPath, dr, QStringLiteral("dynamicCover.data"));
    cover.available = !cover.url.isEmpty();
    return Result<DynamicCover>::success(cover);
}

void fetchDynamicCover(NcmClient &client, qint64 songId, QObject *context, DynamicCoverCallback callback)
{
    if (!callback) return;
    if (songId <= 0) return callback(invalidFailure<DynamicCover>(QString::fromLatin1(DynamicCoverPath), QStringLiteral("songId must be positive")));
    fetchPostForm<DynamicCover>(client, context, QString::fromLatin1(DynamicCoverPath),
        buildForm({{"songId", QString::number(songId)}}), true,
        [songId](const QJsonObject &root) { return parseDynamicCover(root, songId); }, std::move(callback));
}

} // namespace ncm::sdk
