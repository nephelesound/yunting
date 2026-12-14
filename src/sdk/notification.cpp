#include "sdk/notification.h"

#include "ncmclient.h"
#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <algorithm>
#include <utility>

namespace ncm::sdk {
namespace {
constexpr auto SystemNoticesPath = "msg/notices", CommentNotificationsPath = "v1/user/comments/", ForwardNotificationsPath = "forwards/get";

NotificationUser userFrom(const QJsonObject &obj, const QString &path)
{
    JsonReader r(obj, path);
    return {numericId(obj, "userId"), r.string("nickname"), r.string("avatarUrl"),
            r.object("pendantData").value(QStringLiteral("imageUrl")).toString(),
            r.object("avatarDetail").value(QStringLiteral("identityIconUrl")).toString()};
}

SystemNoticePayload noticePayloadFrom(const QJsonObject &obj, const QString &path)
{
    JsonReader r(obj, path), c(r.object("comment"), fieldPath(path, "comment")),
               pl(r.object("playlist"), fieldPath(path, "playlist")), g(r.object("generalNotice"), fieldPath(path, "generalNotice"));
    const QJsonObject comment = r.object("comment"), playlist = r.object("playlist"), general = r.object("generalNotice");
    return {int(r.integer("type")), userFrom(r.object("user"), fieldPath(path, "user")),
            numericId(comment, "commentId"), c.string("content"), c.integer("time"), numericId(comment, "parentCommentId"),
            numericId(playlist, "id"), pl.string("name"), pl.string("coverImgUrl"),
            g.string("actionDesc"), g.string("content"), g.string("webUrl"), g.string("nativeUrl"),
            int(numericId(general, "type")), numericId(general, "resourceId"), int(numericId(general, "specialResourceType"))};
}

Result<SystemNotice> systemNoticeFrom(const QJsonObject &obj, const QString &path)
{
    JsonReader r(obj, path);
    SystemNotice n{numericId(obj, "id"), numericId(obj, "userId"), r.integer("time"), r.boolean("queued"), int(r.integer("type")), false, {}};
    if (!r.ok()) return parseFailure<SystemNotice>(SystemNoticesPath, r, path);
    if (const QJsonObject payload = decodeJsonObject(optionalString(obj, "notice")); !payload.isEmpty()) {
        n.payloadValid = true; n.payload = noticePayloadFrom(payload, fieldPath(path, "notice"));
    }
    return Result<SystemNotice>::success(n);
}

Result<CommentNotification> commentNotificationFrom(const QJsonObject &obj, const QString &path)
{
    JsonReader r(obj, path);
    CommentNotification n{
        userFrom(r.object("user"), fieldPath(path, "user")), userFrom(r.object("beRepliedUser"), fieldPath(path, "beRepliedUser")),
        r.string("beRepliedContent"), r.string("content"), r.integer("time"), numericId(obj, "parentCommentId"),
        int(numericId(obj, "resourceType")), int(numericId(obj, "commentLocationType")),
        r.string("combindId"), optionalString(obj, "expressionUrl"), optionalString(obj, "beRepliedExpressionUrl")};
    return r.ok() ? Result<CommentNotification>::success(n) : parseFailure<CommentNotification>(CommentNotificationsPath, r, path);
}

struct ForwardContent { QString kind; qint64 id = 0; QString title, cover, artist; };

ForwardContent directContentFrom(const QJsonObject &obj)
{
    if (const QJsonObject song = obj.value(QStringLiteral("song")).toObject(); !song.isEmpty()) {
        const QStringList artists = objectNameList(song.value(QStringLiteral("artists")).toArray());
        return {QStringLiteral("song"), numericId(song, "id"), song.value(QStringLiteral("name")).toString(),
                song.value(QStringLiteral("album")).toObject().value(QStringLiteral("picUrl")).toString(),
                artists.isEmpty() ? QString() : artists.first()};
    }
    struct Spec { const char *key, *idKey, *altIdKey, *titleKey, *coverKey, *artistObj, *artistKey; };
    for (const auto &s : std::initializer_list<Spec>{
             {"playlist", "id", nullptr, "name", "coverImgUrl", "creator", "nickname"},
             {"album", "id", nullptr, "name", "picUrl", "artist", "name"},
             {"program", "id", nullptr, "name", "coverUrl", "radio", "name"},
             {"video", "videoId", "vid", "title", "coverUrl", "creator", "nickname"}}) {
        const QJsonObject c = obj.value(QLatin1String(s.key)).toObject();
        if (c.isEmpty()) continue;
        qint64 id = numericId(c, s.idKey);
        if (id == 0 && s.altIdKey) id = numericId(c, s.altIdKey);
        return {QString::fromLatin1(s.key), id, c.value(QLatin1String(s.titleKey)).toString(),
                c.value(QLatin1String(s.coverKey)).toString(), c.value(QLatin1String(s.artistObj)).toObject().value(QLatin1String(s.artistKey)).toString()};
    }
    return {};
}

ForwardContent eventContentFrom(const QJsonObject &event, QString *eventMessage)
{
    if (const QJsonObject shared = decodeJsonObject(event.value(QStringLiteral("json")).toString()); !shared.isEmpty()) {
        if (eventMessage && eventMessage->isEmpty()) *eventMessage = shared.value(QStringLiteral("msg")).toString();
        if (const ForwardContent c = directContentFrom(shared); !c.kind.isEmpty()) return c;
    }
    const QJsonObject info = event.value(QStringLiteral("info")).toObject(),
                      ri = info.value(QStringLiteral("commentThread")).toObject().value(QStringLiteral("resourceInfo")).toObject();
    QString title = info.value(QStringLiteral("title")).toString();
    if (title.isEmpty()) title = info.value(QStringLiteral("resourceTitle")).toString();
    if (title.isEmpty()) title = ri.value(QStringLiteral("name")).toString();
    return {QStringLiteral("event"), numericId(event, "id"), title, ri.value(QStringLiteral("imgUrl")).toString(),
            event.value(QStringLiteral("user")).toObject().value(QStringLiteral("nickname")).toString()};
}

void assignForwardContent(ForwardNotification &n, const ForwardContent &c)
{
    n.resourceKind = c.kind; n.resourceId = c.id; n.resourceTitle = c.title; n.resourceCover = c.cover; n.resourceArtist = c.artist;
}

Result<ForwardNotification> forwardNotificationFrom(const QJsonObject &obj, const QString &path)
{
    JsonReader r(obj, path);
    ForwardNotification n;
    n.id = numericId(obj, "id"); n.userId = numericId(obj, "userId"); n.time = r.integer("time"); n.type = int(r.integer("type"));
    if (!r.ok()) return parseFailure<ForwardNotification>(ForwardNotificationsPath, r, path);
    const QJsonObject outer = decodeJsonObject(optionalString(obj, "json"));
    if (outer.isEmpty()) return Result<ForwardNotification>::success(n);
    n.payloadValid = true;
    JsonReader outerReader(outer, fieldPath(path, "json"));
    n.user = userFrom(outerReader.object("user"), fieldPath(path, "json.user")); n.eventType = int(outerReader.integer("type"));
    const QJsonObject shared = decodeJsonObject(outer.value(QStringLiteral("json")).toString());
    if (shared.isEmpty()) return Result<ForwardNotification>::success(n);
    n.message = shared.value(QStringLiteral("msg")).toString();
    if (const QJsonObject event = shared.value(QStringLiteral("event")).toObject(); !event.isEmpty()) {
        QString eventMsg;
        const ForwardContent content = eventContentFrom(event, &eventMsg);
        if (n.message.isEmpty()) n.message = eventMsg;
        if (n.user.id == 0 && n.user.name.isEmpty() && n.user.avatar.isEmpty())
            n.user = userFrom(event.value(QStringLiteral("user")).toObject(), fieldPath(path, "json.json.event.user"));
        if (n.eventType == 0) n.eventType = int(JsonReader(event).integer("type"));
        if (!content.kind.isEmpty()) assignForwardContent(n, content);
    }
    if (n.resourceKind.isEmpty()) if (const ForwardContent c = directContentFrom(shared); !c.kind.isEmpty()) assignForwardContent(n, c);
    return Result<ForwardNotification>::success(n);
}
} // namespace

Result<SystemNoticePage> parseSystemNotices(const QJsonObject &root)
{
    auto page = parsePagedObject<SystemNoticePage, SystemNotice>(root, "notices", QStringLiteral("notification.notices"), SystemNoticesPath,
        [](JsonReader &r, SystemNoticePage &p) { p.more = r.boolean("more"); }, systemNoticeFrom);
    if (page && !page.value->items.isEmpty()) page.value->nextTime = page.value->items.last().time;
    return page;
}

Result<CommentNotificationPage> parseCommentNotifications(const QJsonObject &root)
{
    auto page = parsePagedObject<CommentNotificationPage, CommentNotification>(root, "comments", QStringLiteral("notification.comments"),
        CommentNotificationsPath, [](JsonReader &r, CommentNotificationPage &p) { p.more = r.boolean("more"); p.total = r.integer("total"); },
        commentNotificationFrom);
    if (page && !page.value->items.isEmpty()) page.value->nextBeforeTime = page.value->items.last().time;
    return page;
}

Result<ForwardNotificationPage> parseForwardNotifications(const QJsonObject &root)
{
    return parsePagedObject<ForwardNotificationPage, ForwardNotification>(root, "forwards", QStringLiteral("notification.forwards"),
        ForwardNotificationsPath, [](JsonReader &r, ForwardNotificationPage &p) {
            p.more = r.boolean("more"); p.newCount = int(r.integer("newCount")); p.lasttime = r.integer("lasttime");
        }, forwardNotificationFrom);
}

void fetchSystemNotices(NcmClient &client, int limit, qint64 lasttime, QObject *context, SystemNoticesCallback cb)
{
    fetchPostWeapi<SystemNoticePage>(client, context, QString::fromLatin1(SystemNoticesPath),
        {{"limit", limit > 0 ? limit : 30}, {"time", lasttime <= 0 ? -1 : lasttime}}, true, parseSystemNotices, std::move(cb));
}

void fetchCommentNotifications(NcmClient &client, qint64 uid, int limit, qint64 beforeTime, QObject *context, CommentNotificationsCallback cb)
{
    if (!cb) return;
    if (uid <= 0) return cb(invalidFailure<CommentNotificationPage>(QString::fromLatin1(CommentNotificationsPath), QStringLiteral("uid must be positive")));
    fetchPostWeapi<CommentNotificationPage>(client, context, QString::fromLatin1(CommentNotificationsPath) + QString::number(uid),
        {{"beforeTime", QString::number(beforeTime <= 0 ? -1 : beforeTime)}, {"limit", limit > 0 ? limit : 30}, {"total", QStringLiteral("true")}, {"uid", uid}},
        true, parseCommentNotifications, std::move(cb));
}

void fetchForwardNotifications(NcmClient &client, int limit, int offset, QObject *context, ForwardNotificationsCallback cb)
{
    const int reqOffset = std::max(0, offset);
    fetchPostWeapi<ForwardNotificationPage>(client, context, QString::fromLatin1(ForwardNotificationsPath),
        {{"offset", reqOffset}, {"limit", limit > 0 ? limit : 30}, {"total", QStringLiteral("true")}}, true,
        [reqOffset](const QJsonObject &root) { auto p = parseForwardNotifications(root); if (p) p.value->offset = reqOffset; return p; }, std::move(cb));
}
} // namespace ncm::sdk
