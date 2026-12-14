#include "sdk/social.h"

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
constexpr auto EventsPath = "api/event/get/", ForwardPath = "api/event/forward", DeletePath = "event/delete", PrivacyPath = "api/event/privacy/op";

QString eventJsonCover(const QJsonObject &shared)
{
    const QJsonObject res = shared.value(QStringLiteral("resource")).toObject();
    for (const char *c : {"mlogBaseData", "song", "album", "playlist", "mv"}) {
        const QJsonObject o = res.value(QLatin1String(c)).toObject();
        for (const char *k : {"coverUrl", "picUrl", "imgUrl", "coverImgUrl"})
            if (const QString v = o.value(QLatin1String(k)).toString(); !v.isEmpty()) return v;
    }
    return {};
}

Result<UserEvent> eventFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path), ur(r.object("user"), fieldPath(path, "user")), ir(r.object("info"), fieldPath(path, "info")),
               tr(ir.object("commentThread"), fieldPath(path, "info.commentThread")),
               rr(tr.object("resourceInfo"), fieldPath(path, "info.commentThread.resourceInfo"));
    UserEvent e;
    e.id = r.integer("id"); e.actionName = r.string("actName"); e.eventTime = r.integer("eventTime");
    e.user = {ur.integer("userId"), ur.string("nickname"), ur.string("avatarUrl"),
              ur.object("pendantData").value(QStringLiteral("imageUrl")).toString(),
              ur.object("avatarDetail").value(QStringLiteral("identityIconUrl")).toString()};
    e.title = ir.string("title"); e.description = ir.string("description");
    e.likeCount = ir.integer("likedCount"); e.commentCount = ir.integer("commentCount"); e.shareCount = ir.integer("shareCount");
    e.privacySetting = static_cast<int>(ir.integer("privacySetting"));
    if (e.privacySetting == 0) e.privacySetting = static_cast<int>(r.integer("privacySetting"));
    e.resource = {rr.integer("id"), rr.string("name"), rr.string("imgUrl"), rr.string("webUrl"),
                  static_cast<int>(tr.integer("resourceType")), static_cast<int>(rr.integer("eventType"))};
    if (e.resource.id == 0) e.resource.id = ir.integer("resourceId");
    if (e.resource.resourceType == 0) e.resource.resourceType = static_cast<int>(ir.integer("resourceType"));

    const QJsonObject shared = decodeJsonObject(object.value(QStringLiteral("json")).toString());
    if (e.description.isEmpty()) e.description = shared.value(QStringLiteral("msg")).toString();
    if (e.title.isEmpty()) e.title = shared.value(QStringLiteral("title")).toString();
    if (e.resource.cover.isEmpty()) e.resource.cover = eventJsonCover(shared);
    if (e.title.isEmpty()) e.title = e.resource.name;
    if (e.title.isEmpty()) e.title = e.actionName;
    for (const JsonReader *chk : {&r, &ur, &ir, &tr, &rr}) if (!chk->ok()) return parseFailure<UserEvent>(EventsPath, *chk, path);
    return Result<UserEvent>::success(e);
}

void postCsrfForm(NcmClient &client, const char *ep, std::initializer_list<std::pair<const char *, QString>> items, QObject *ctx, SocialActionCallback cb)
{
    fetchPostForm<bool>(client, ctx, QString::fromLatin1(ep), buildForm(items, client.cookieJar().value(QStringLiteral("__csrf"))),
                        true, [](const QJsonObject &) { return Result<bool>::success(true); }, std::move(cb));
}
} // namespace

Result<EventPage> parseUserEvents(const QJsonObject &root)
{
    return parsePagedObject<EventPage, UserEvent>(
        root, "events", QStringLiteral("social.events"), EventsPath,
        [](JsonReader &r, EventPage &p) { p.more = r.boolean("more"); p.size = r.integer("size"); p.lasttime = r.integer("lasttime"); }, eventFrom);
}

void fetchUserEvents(NcmClient &client, qint64 uid, qint64 lasttime, int limit, bool personal, QObject *ctx, UserEventsCallback cb)
{
    if (!cb) return;
    if (uid <= 0) return cb(invalidFailure<EventPage>(QString::fromLatin1(EventsPath), QStringLiteral("uid must be positive")));
    fetchPostForm<EventPage>(client, ctx, QString::fromLatin1(EventsPath) + QString::number(uid),
        buildForm({{"getcounts", QStringLiteral("true")}, {"time", QString::number(lasttime <= 0 ? -1 : lasttime)},
                   {"limit", QString::number(std::max(1, limit))}, {"total", QStringLiteral("false")}, {"fromRN", QStringLiteral("true")}}),
        personal, parseUserEvents, std::move(cb));
}

void forwardEvent(NcmClient &client, qint64 eventId, qint64 eventUserId, const QString &comment, QObject *ctx, SocialActionCallback cb)
{
    if (!cb) return;
    if (eventId <= 0 || eventUserId <= 0) return cb(invalidFailure<bool>(ForwardPath, QStringLiteral("eventId and eventUserId must be positive")));
    QUrlQuery form = buildForm({{"id", QString::number(eventId)}, {"eventUserId", QString::number(eventUserId)}}, client.cookieJar().value(QStringLiteral("__csrf")));
    form.addQueryItem(QStringLiteral("forwards"), comment);
    fetchPostForm<bool>(client, ctx, QString::fromLatin1(ForwardPath), std::move(form), true, [](const QJsonObject &) { return Result<bool>::success(true); }, std::move(cb));
}

void deleteEvent(NcmClient &client, qint64 eventId, QObject *ctx, SocialActionCallback cb)
{
    if (!cb) return;
    if (eventId <= 0) return cb(invalidFailure<bool>(DeletePath, QStringLiteral("eventId must be positive")));
    fetchPostWeapi<bool>(client, ctx, QString::fromLatin1(DeletePath), {{QStringLiteral("id"), QString::number(eventId)}}, true,
                         [](const QJsonObject &) { return Result<bool>::success(true); }, std::move(cb));
}

void setEventPrivacy(NcmClient &client, qint64 eventId, int privacy, QObject *ctx, SocialActionCallback cb)
{
    if (!cb) return;
    if (eventId <= 0 || (privacy != 0 && privacy != 1 && privacy != 2 && privacy != 6))
        return cb(invalidFailure<bool>(PrivacyPath, QStringLiteral("eventId must be positive and privacy must be 0, 1, 2 or 6")));
    postCsrfForm(client, PrivacyPath, {{"eventId", QString::number(eventId)}, {"privacy", QString::number(privacy)}}, ctx, std::move(cb));
}

} // namespace ncm::sdk
