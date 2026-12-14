#include "sdk/friend_listening.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"
#include "sdk/user_vip.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <utility>

namespace ncm::sdk {
namespace {

constexpr auto FriendsPath = "api/listen/together/mutual/follows/get/v2";

QString firstString(const QJsonObject &object, std::initializer_list<const char *> keys)
{
    for (const char *key : keys)
        if (const QJsonValue v = object.value(QLatin1String(key)); v.isString() && !v.toString().isEmpty()) return v.toString();
    return {};
}

Result<FriendListening> friendFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path);
    const QString userPath = fieldPath(path, "userInfo");
    const QJsonObject userInfo = r.object("userInfo");
    if (!r.ok()) return parseFailure<FriendListening>(FriendsPath, r, userPath);
    JsonReader ur(userInfo, userPath);
    FriendListeningUser user{
        ur.integer("userId"),
        firstString(object, {"customNickname"}).isEmpty() ? firstString(userInfo, {"nickname"}) : firstString(object, {"customNickname"}),
        ur.string("avatarUrl"),
        firstString(r.object("pendant"), {"image", "imageAndroid", "imageIos"}),
        ur.object("avatarDetail").value(QStringLiteral("identityIconUrl")).toString(),
        ur.string("signature"), ur.boolean("mutual"), ur.boolean("followed"),
        static_cast<int>(ur.integer("vipType")), vipLevel(userInfo),
    };
    if (!ur.ok()) return parseFailure<FriendListening>(FriendsPath, ur, userPath);
    FriendListening item{std::move(user), r.boolean("lastListen"), static_cast<int>(r.integer("listenStatus")),
                         r.integer("lastTime"), r.boolean("online"), r.boolean("inRoom"), r.string("description")};
    return r.ok() ? Result<FriendListening>::success(std::move(item)) : parseFailure<FriendListening>(FriendsPath, r, path);
}
} // namespace

Result<FriendListeningPage> parseFriendListening(const QJsonObject &root)
{
    const QString dataPath = QStringLiteral("friendsListening.data");
    JsonReader rootReader(root, QStringLiteral("friendsListening"));
    const QJsonObject data = rootReader.object("data");
    if (!rootReader.ok()) return parseFailure<FriendListeningPage>(FriendsPath, rootReader, dataPath);
    return parsePagedObject<FriendListeningPage, FriendListening>(data, "mutualFollowLists", dataPath, FriendsPath,
        [](JsonReader &r, FriendListeningPage &p) {
            p.streakGlobalSwitch = static_cast<int>(r.integer("streakGlobalSwitch"));
            p.streakUserSwitch = static_cast<int>(r.integer("streakUserSwitch"));
            p.matchButtonText = r.string("matchButtonText");
        }, friendFrom);
}

void fetchFriendListening(NcmClient &client, QObject *context, FriendListeningCallback callback)
{
    fetchPostForm<FriendListeningPage>(client, context, QString::fromLatin1(FriendsPath), {}, true,
                                       parseFriendListening, std::move(callback));
}

} // namespace ncm::sdk
