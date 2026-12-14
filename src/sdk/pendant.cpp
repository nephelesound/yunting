#include "sdk/pendant.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QUrlQuery>

#include <QJsonObject>
#include <utility>

namespace ncm::sdk {
namespace {
constexpr auto PendantPath = "api/pendant/user/get";
}

Result<AvatarPendant> parseAvatarPendant(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("avatarPendant");
    const QString dataPath = rootPath + QStringLiteral(".data");
    const QString pendantPath = dataPath + QStringLiteral(".pendantData");
    JsonReader rr(root, rootPath);
    const QJsonObject data = rr.object("data");
    if (!rr.ok()) return parseFailure<AvatarPendant>(QString::fromLatin1(PendantPath), rr, dataPath);

    const QJsonValue pv = data.value(QStringLiteral("pendantData"));
    // Null pendant means "not wearing one", not a request failure.
    if (pv.isUndefined() || pv.isNull()) return Result<AvatarPendant>::success(AvatarPendant{});
    if (!pv.isObject()) return itemTypeFailure<AvatarPendant>(QString::fromLatin1(PendantPath), pendantPath);

    JsonReader r(pv.toObject(), pendantPath);
    AvatarPendant p{r.integer("id"), r.string("name"), r.string("imageUrl"), r.string("imageAndroidUrl"),
                    r.string("imageIosUrl"), r.string("imagePCUrl"), r.string("previewImageUrl"),
                    static_cast<int>(r.integer("type")), static_cast<int>(r.integer("status"))};
    if (!r.ok()) return parseFailure<AvatarPendant>(QString::fromLatin1(PendantPath), r, pendantPath);
    return Result<AvatarPendant>::success(std::move(p));
}

void fetchAvatarPendant(NcmClient &client, qint64 userId, QObject *context, AvatarPendantCallback callback)
{
    QUrlQuery form;
    if (userId > 0) form.addQueryItem(QStringLiteral("userId"), QString::number(userId));
    fetchPostForm<AvatarPendant>(client, context, QString::fromLatin1(PendantPath), std::move(form),
                                 true, parseAvatarPendant, std::move(callback));
}

} // namespace ncm::sdk
