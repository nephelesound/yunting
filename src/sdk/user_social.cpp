#include "sdk/user_social.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"
#include "sdk/user_vip.h"

#include <QJsonArray>
#include <QJsonValue>

namespace ncm::sdk {
namespace {

constexpr auto FollowsPath = "api/user/getfollows/";
constexpr auto FollowedsPath = "api/user/getfolloweds/";
constexpr auto LevelPath = "api/user/level";
constexpr auto SubcountPath = "api/subcount";

Result<SocialUser> userFrom(const QJsonObject &object, const QString &path, const char *endpoint)
{
    JsonReader r(object, path);
    SocialUser u{r.integer("userId"), r.string("nickname"), r.string("avatarUrl"),
                 r.object("pendantData").value(QStringLiteral("imageUrl")).toString(),
                 r.object("avatarDetail").value(QStringLiteral("identityIconUrl")).toString(),
                 r.string("signature"), static_cast<int>(r.integer("gender")),
                 r.boolean("followed"), r.boolean("mutual"), static_cast<int>(r.integer("vipType")), vipLevel(object)};
    return r.ok() ? Result<SocialUser>::success(u) : parseFailure<SocialUser>(QString::fromLatin1(endpoint), r, path);
}

Result<FollowPage> parseFollowPage(const QJsonObject &root, const char *listKey, const char *endpoint, const QString &rootPath)
{
    JsonReader r(root, rootPath);
    const QJsonArray rows = r.array(listKey);
    if (!r.ok()) return parseFailure<FollowPage>(endpoint, r, fieldPath(rootPath, listKey));
    const bool more = r.boolean("more");
    if (!r.ok()) return parseFailure<FollowPage>(endpoint, r, fieldPath(rootPath, "more"));
    auto users = parseObjectArray<SocialUser>(rows, fieldPath(rootPath, listKey), QString::fromLatin1(endpoint),
        [endpoint](const QJsonObject &obj, const QString &itemPath) { return userFrom(obj, itemPath, endpoint); });
    return users ? Result<FollowPage>::success({std::move(*users.value), more}) : Result<FollowPage>::failure(users.error);
}
} // namespace

Result<FollowPage> parseUserFollows(const QJsonObject &root)
{
    return parseFollowPage(root, "follow", FollowsPath, QStringLiteral("userFollows"));
}

Result<FollowPage> parseUserFolloweds(const QJsonObject &root)
{
    return parseFollowPage(root, "followeds", FollowedsPath, QStringLiteral("userFolloweds"));
}

Result<UserLevel> parseUserLevel(const QJsonObject &root)
{
    const auto data = requireObject(root, "data", QStringLiteral("userLevel"), LevelPath);
    if (!data) return Result<UserLevel>::failure(data.error);
    if (data.value->isEmpty()) return missingFailure<UserLevel>(QString::fromLatin1(LevelPath), QStringLiteral("userLevel.data"), QStringLiteral("object"));
    JsonReader r(*data.value, QStringLiteral("userLevel.data"));
    UserLevel level{static_cast<int>(r.integer("level")), static_cast<int>(r.integer("nowPlayCount")),
                    static_cast<int>(r.integer("nextPlayCount")), static_cast<int>(r.integer("nowLoginCount")),
                    static_cast<int>(r.integer("nextLoginCount")), r.number("progress"), r.string("info")};
    return r.ok() ? Result<UserLevel>::success(level) : parseFailure<UserLevel>(QString::fromLatin1(LevelPath), r);
}

Result<UserSubcount> parseUserSubcount(const QJsonObject &root)
{
    JsonReader r(root, QStringLiteral("userSubcount"));
    UserSubcount c{static_cast<int>(r.integer("artistCount")), static_cast<int>(r.integer("createdPlaylistCount")),
                   static_cast<int>(r.integer("subPlaylistCount")), static_cast<int>(r.integer("mvCount")),
                   static_cast<int>(r.integer("djRadioCount"))};
    return r.ok() ? Result<UserSubcount>::success(c) : parseFailure<UserSubcount>(QString::fromLatin1(SubcountPath), r);
}

} // namespace ncm::sdk
