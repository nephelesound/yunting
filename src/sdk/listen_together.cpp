#include "sdk/listen_together.h"

#include "clientidentity.h"
#include "ncmclient.h"
#include "sdk/sdk_json.h"
#include "sdk/service.h"
#include "sdk/user_vip.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QUrlQuery>
#include <utility>

namespace ncm::sdk {
namespace {

constexpr auto CreateRoomPath = "api/listen/together/room/create";
constexpr auto AcceptRoomPath = "api/listen/together/play/invitation/accept";
constexpr auto EndRoomPath = "api/listen/together/end/v2";
constexpr auto StatusPath = "api/listen/together/status/get";
constexpr auto CheckRoomPath = "api/listen/together/room/check";
constexpr auto SyncPlaylistPath = "api/listen/together/sync/playlist/get";
constexpr auto HeartbeatPath = "api/listen/together/heartbeat";
constexpr auto PlayCommandPath = "api/listen/together/play/command/report";
constexpr auto SyncListCommandPath = "api/listen/together/sync/list/command/report";
constexpr auto InvitePath = "api/listen/together/multi/invite";
constexpr auto InviteMessagePath = "api/listen/together/invite/message/send";
constexpr auto PrivilegePath = "api/listen/together/privilege/get";
constexpr auto StatisticsPath = "api/listen/together/relation/statistics/get/v2";
constexpr auto VipGiftPath = "api/listen/together/vip/gift/report";
constexpr auto SyncNoticePath = "api/listen/together/sync/notice";
constexpr auto ResultPath = "api/listen/together";

QString compactJson(const QJsonObject &obj) { return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)); }
QString compactJson(const QJsonArray &arr) { return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)); }

template <typename T>
Result<T> parseErr(const char *ep, const QString &path, const char *detail)
{
    return Result<T>::failure(endpointError(ErrorKind::Parse, QString::fromLatin1(ep), path + QLatin1String(detail), path));
}

template <typename T, typename Callback>
bool requireArg(bool ok, const char *ep, const char *msg, Callback &cb)
{
    if (ok) return true;
    cb(Result<T>::failure(endpointError(ErrorKind::InvalidRequest, QString::fromLatin1(ep), QString::fromLatin1(msg))));
    return false;
}

Result<QJsonObject> dataObject(const QJsonObject &root, const char *ep, const QString &rootPath)
{
    const QString path = fieldPath(rootPath, "data");
    const QJsonValue v = root.value(QStringLiteral("data"));
    if (v.isUndefined() || v.isNull()) return missingFailure<QJsonObject>(QString::fromLatin1(ep), path, QStringLiteral("data"));
    if (!v.isObject()) return itemTypeFailure<QJsonObject>(QString::fromLatin1(ep), path);
    return Result<QJsonObject>::success(v.toObject());
}

Result<qint64> songIdValue(const QJsonValue &v, const QString &path, const char *ep)
{
    if (v.isUndefined() || v.isNull()) return Result<qint64>::success(0);
    if (v.isDouble()) return Result<qint64>::success(static_cast<qint64>(v.toDouble()));
    if (!v.isString()) return parseErr<qint64>(ep, path, ": expected string or number");
    bool ok = false;
    const qint64 id = v.toString().toLongLong(&ok);
    return ok ? Result<qint64>::success(id) : parseErr<qint64>(ep, path, ": expected numeric id");
}

Result<ListenTogetherUser> userFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader r(obj, path);
    ListenTogetherUser u{r.integer("userId"), r.string("nickname"), r.string("avatarUrl"),
                         r.object("pendantData").value(QStringLiteral("imageUrl")).toString(),
                         r.string("identityIcon"), r.string("identityName"), vipLevel(obj)};
    if (u.identityIcon.isEmpty()) u.identityIcon = r.object("avatarDetail").value(QStringLiteral("identityIconUrl")).toString();
    return r.ok() ? Result<ListenTogetherUser>::success(std::move(u)) : parseFailure<ListenTogetherUser>(QString::fromLatin1(ep), r);
}

Result<ListenTogetherRoom> roomFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader r(obj, path);
    ListenTogetherRoom room{r.string("roomId"), r.integer("creatorId"), {}};
    const QJsonArray users = r.array("roomUsers");
    if (!r.ok()) return parseFailure<ListenTogetherRoom>(QString::fromLatin1(ep), r);
    if (room.roomId.isEmpty()) return missingFailure<ListenTogetherRoom>(QString::fromLatin1(ep), fieldPath(path, "roomId"), QStringLiteral("roomId"));
    auto parsed = parseObjectArray<ListenTogetherUser>(users, fieldPath(path, "roomUsers"), QString::fromLatin1(ep),
        [ep](const QJsonObject &o, const QString &p) { return userFrom(o, p, ep); });
    if (!parsed) return Result<ListenTogetherRoom>::failure(parsed.error);
    room.users = std::move(*parsed.value);
    return Result<ListenTogetherRoom>::success(std::move(room));
}

Result<ListenTogetherRoom> roomResponse(const QJsonObject &root, const char *ep, const QString &rootPath)
{
    const auto data = dataObject(root, ep, rootPath);
    if (!data) return Result<ListenTogetherRoom>::failure(data.error);
    const auto roomObj = requireObject(*data.value, "roomInfo", fieldPath(rootPath, "data"), QString::fromLatin1(ep));
    return roomObj ? roomFrom(*roomObj.value, fieldPath(fieldPath(rootPath, "data"), "roomInfo"), ep) : Result<ListenTogetherRoom>::failure(roomObj.error);
}

Result<ListenTogetherCommand> commandFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader r(obj, path);
    ListenTogetherCommand cmd{r.integer("userId"), r.string("commandType"), r.integer("progress"), r.string("playStatus"), 0, 0, r.integer("clientSeq"), r.integer("serverSeq")};
    if (!r.ok()) return parseFailure<ListenTogetherCommand>(QString::fromLatin1(ep), r);
    const auto former = songIdValue(obj.value(QStringLiteral("formerSongId")), fieldPath(path, "formerSongId"), ep);
    if (!former) return Result<ListenTogetherCommand>::failure(former.error);
    const auto target = songIdValue(obj.value(QStringLiteral("targetSongId")), fieldPath(path, "targetSongId"), ep);
    if (!target) return Result<ListenTogetherCommand>::failure(target.error);
    cmd.formerSongId = *former.value; cmd.targetSongId = *target.value;
    return Result<ListenTogetherCommand>::success(std::move(cmd));
}

Result<QList<qint64>> songIdList(const QJsonValue &value, const QString &path, const char *ep, bool unwrapResult, bool dropNonPositive)
{
    if (value.isUndefined() || value.isNull()) return Result<QList<qint64>>::success({});
    QJsonValue list = value;
    QString listPath = path;
    if (unwrapResult && value.isObject()) {
        listPath = fieldPath(path, "result");
        list = value.toObject().value(QStringLiteral("result"));
        if (list.isUndefined() || list.isNull()) return Result<QList<qint64>>::success({});
    }
    if (!list.isArray()) return parseErr<QList<qint64>>(ep, listPath, ": expected array");
    const QJsonArray arr = list.toArray();
    QList<qint64> ids;
    ids.reserve(arr.size());
    for (qsizetype i = 0; i < arr.size(); ++i) {
        const auto id = songIdValue(arr.at(i), indexedPath(listPath, i), ep);
        if (!id) return Result<QList<qint64>>::failure(id.error);
        if (!dropNonPositive || *id.value > 0) ids.append(*id.value);
    }
    return Result<QList<qint64>>::success(std::move(ids));
}

std::optional<Error> readSyncSongField(const QJsonObject &obj, const char *key, const QString &path, const char *ep, QList<qint64> &outList, bool &outChanged)
{
    const QJsonValue v = obj.value(QLatin1String(key));
    const QString field = fieldPath(path, key);
    auto parsed = songIdList(v, field, ep, true, false);
    if (!parsed) return parsed.error;
    outList = std::move(*parsed.value);
    if (!v.isUndefined() && !v.isNull()) {
        outChanged = true;
        if (v.isObject() && !v.toObject().value(QStringLiteral("changed")).isUndefined()) {
            JsonReader r(v.toObject(), field);
            outChanged = r.boolean("changed");
            if (!r.ok()) return parseFailure<QList<qint64>>(QString::fromLatin1(ep), r).error;
        }
    }
    return std::nullopt;
}

Result<ListenTogetherPlaylist> playlistFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader reader(obj, path);
    const QJsonValue replaceVal = obj.value(QStringLiteral("replace")), versionsValue = obj.value(QStringLiteral("version"));
    ListenTogetherPlaylist pl;
    pl.replaced = (!replaceVal.isUndefined() && !replaceVal.isNull()) ? reader.boolean("replace") : reader.boolean("replaced");
    pl.playMode = reader.string("playMode");
    const QJsonArray versions = reader.array("version");
    if (!reader.ok()) return parseFailure<ListenTogetherPlaylist>(QString::fromLatin1(ep), reader);
    if (auto err = readSyncSongField(obj, "randomList", path, ep, pl.randomList, pl.randomChanged)) return Result<ListenTogetherPlaylist>::failure(*err);
    if (auto err = readSyncSongField(obj, "displayList", path, ep, pl.displayList, pl.displayChanged)) return Result<ListenTogetherPlaylist>::failure(*err);
    if (!versionsValue.isUndefined() && !versionsValue.isNull()) {
        auto parsedVersions = parseObjectArray<ListenTogetherVersion>(versions, fieldPath(path, "version"), QString::fromLatin1(ep),
            [ep](const QJsonObject &entry, const QString &ePath) -> Result<ListenTogetherVersion> {
                const auto uid = songIdValue(entry.value(QStringLiteral("userId")), fieldPath(ePath, "userId"), ep);
                const auto ver = uid ? songIdValue(entry.value(QStringLiteral("version")), fieldPath(ePath, "version"), ep) : Result<qint64>::failure(uid.error);
                return ver ? Result<ListenTogetherVersion>::success({*uid.value, *ver.value}) : Result<ListenTogetherVersion>::failure(ver.error);
            });
        if (!parsedVersions) return Result<ListenTogetherPlaylist>::failure(parsedVersions.error);
        pl.versions = std::move(*parsedVersions.value);
    }
    return Result<ListenTogetherPlaylist>::success(std::move(pl));
}

Result<ListenTogetherResult> resultFrom(const QJsonObject &root, const char *ep)
{
    const QString rootPath = QStringLiteral("listenTogether.result"), dataPath = fieldPath(rootPath, "data");
    const auto data = dataObject(root, ep, rootPath);
    if (!data) return Result<ListenTogetherResult>::failure(data.error);
    const QJsonObject &payload = *data.value;
    JsonReader reader(payload, dataPath);
    ListenTogetherResult res;
    if (payload.contains(QStringLiteral("result"))) res.success = reader.boolean("result");
    else if (payload.contains(QStringLiteral("success"))) res.success = reader.boolean("success");
    else return parseErr<ListenTogetherResult>(ep, dataPath, ": missing result/success");
    res.message = reader.string("message");
    if (!reader.ok()) return parseFailure<ListenTogetherResult>(QString::fromLatin1(ep), reader);
    if (res.message.isEmpty()) res.message = optionalString(root, "message");
    return Result<ListenTogetherResult>::success(std::move(res));
}

QJsonArray positiveIdStrings(const QList<qint64> &ids)
{
    QJsonArray arr;
    for (qint64 id : ids) if (id > 0) arr.append(QString::number(id));
    return arr;
}
} // namespace

Result<ListenTogetherRoom> parseRoomCreate(const QJsonObject &root) { return roomResponse(root, CreateRoomPath, QStringLiteral("listenTogether.create")); }

Result<ListenTogetherStatus> parseRoomStatus(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("listenTogether.status"), dataPath = fieldPath(rootPath, "data");
    const auto data = dataObject(root, StatusPath, rootPath);
    if (!data) return Result<ListenTogetherStatus>::failure(data.error);
    JsonReader r(*data.value, dataPath);
    ListenTogetherStatus status{r.boolean("inRoom"), {}, r.string("status")};
    const QJsonObject roomInfo = r.object("roomInfo");
    if (!r.ok()) return parseFailure<ListenTogetherStatus>(QString::fromLatin1(StatusPath), r);
    if (!roomInfo.isEmpty()) {
        const auto room = roomFrom(roomInfo, fieldPath(dataPath, "roomInfo"), StatusPath);
        if (!room) return Result<ListenTogetherStatus>::failure(room.error);
        status.room = *room.value;
    }
    return Result<ListenTogetherStatus>::success(std::move(status));
}

Result<ListenTogetherCheck> parseRoomCheck(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("listenTogether.check");
    const auto data = dataObject(root, CheckRoomPath, rootPath);
    if (!data) return Result<ListenTogetherCheck>::failure(data.error);
    JsonReader r(*data.value, fieldPath(rootPath, "data"));
    ListenTogetherCheck check{r.boolean("joinable"), r.string("type"), r.string("status"), r.string("copywriting")};
    return r.ok() ? Result<ListenTogetherCheck>::success(std::move(check)) : parseFailure<ListenTogetherCheck>(QString::fromLatin1(CheckRoomPath), r);
}

ListenTogetherCommandKind commandKind(const QString &commandType)
{
    using Kind = ListenTogetherCommandKind;
    for (const auto &[name, kind] : {std::pair{"GOTO", Kind::Goto}, {"NEXT", Kind::Next}, {"PREVIOUS", Kind::Previous},
                                     {"PREV", Kind::Previous}, {"SEEK", Kind::Seek}, {"PROGRESS", Kind::Progress},
                                     {"PLAY", Kind::Play}, {"PAUSE", Kind::Pause}})
        if (commandType.compare(QLatin1String(name), Qt::CaseInsensitive) == 0) return kind;
    return Kind::Unknown;
}

Result<ListenTogetherSync> parseSyncPlaylist(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("listenTogether.sync"), dataPath = fieldPath(rootPath, "data");
    const auto data = dataObject(root, SyncPlaylistPath, rootPath);
    if (!data) return Result<ListenTogetherSync>::failure(data.error);
    const QJsonObject &payload = *data.value;
    ListenTogetherSync sync;
    auto parseChild = [&](const char *key, auto fn, auto &dst) -> std::optional<Error> {
        const QJsonValue v = payload.value(QLatin1String(key));
        if (v.isUndefined() || v.isNull()) return std::nullopt;
        const QString p = fieldPath(dataPath, key);
        if (!v.isObject()) return itemTypeFailure<ListenTogetherSync>(QString::fromLatin1(SyncPlaylistPath), p).error;
        const auto parsed = fn(v.toObject(), p, SyncPlaylistPath);
        if (!parsed) return parsed.error;
        dst = *parsed.value;
        return std::nullopt;
    };
    if (auto err = parseChild("playCommand", commandFrom, sync.command)) return Result<ListenTogetherSync>::failure(*err);
    if (auto err = parseChild("playlist", playlistFrom, sync.playlist)) return Result<ListenTogetherSync>::failure(*err);
    return Result<ListenTogetherSync>::success(std::move(sync));
}

Result<ListenTogetherResult> parseListenResult(const QJsonObject &root) { return resultFrom(root, ResultPath); }

Result<QList<ListenTogetherPrivilege>> parsePrivileges(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("listenTogether.privileges"), dataPath = fieldPath(rootPath, "data");
    const auto data = dataObject(root, PrivilegePath, rootPath);
    if (!data) return Result<QList<ListenTogetherPrivilege>>::failure(data.error);
    JsonReader dataReader(*data.value, dataPath);
    const QJsonArray rows = dataReader.array("result");
    if (!dataReader.ok()) return parseFailure<QList<ListenTogetherPrivilege>>(QString::fromLatin1(PrivilegePath), dataReader);
    return parseObjectArray<ListenTogetherPrivilege>(rows, fieldPath(dataPath, "result"), QString::fromLatin1(PrivilegePath),
        [](const QJsonObject &obj, const QString &entryPath) -> Result<ListenTogetherPrivilege> {
            const auto songId = songIdValue(obj.value(QStringLiteral("songId")), fieldPath(entryPath, "songId"), PrivilegePath);
            if (!songId) return Result<ListenTogetherPrivilege>::failure(songId.error);
            const QJsonValue playable = obj.value(QStringLiteral("playable"));
            if (!playable.isBool()) return parseErr<ListenTogetherPrivilege>(PrivilegePath, fieldPath(entryPath, "playable"), ": expected boolean");
            JsonReader r(obj, entryPath);
            ListenTogetherPrivilege p{*songId.value, playable.toBool(), r.string("unplayableType"), {}, {}};
            if (!r.ok()) return parseFailure<ListenTogetherPrivilege>(QString::fromLatin1(PrivilegePath), r);
            const auto userIds = songIdList(obj.value(QStringLiteral("unplayableUserIds")), fieldPath(entryPath, "unplayableUserIds"), PrivilegePath, false, true);
            if (!userIds) return Result<ListenTogetherPrivilege>::failure(userIds.error);
            const auto outerIds = songIdList(obj.value(QStringLiteral("unplayableOuterIds")), fieldPath(entryPath, "unplayableOuterIds"), PrivilegePath, false, true);
            if (!outerIds) return Result<ListenTogetherPrivilege>::failure(outerIds.error);
            p.unplayableUserIds = *userIds.value; p.unplayableOuterIds = *outerIds.value;
            return Result<ListenTogetherPrivilege>::success(std::move(p));
        });
}

Result<ListenTogetherStatistics> parseRelationStatistics(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("listenTogether.statistics");
    const auto data = dataObject(root, StatisticsPath, rootPath);
    if (!data) return Result<ListenTogetherStatistics>::failure(data.error);
    JsonReader r(*data.value, fieldPath(rootPath, "data"));
    ListenTogetherStatistics stats{r.integer("listenCount"), r.integer("totalConnectionTime")};
    return r.ok() ? Result<ListenTogetherStatistics>::success(std::move(stats)) : parseFailure<ListenTogetherStatistics>(QString::fromLatin1(StatisticsPath), r);
}

Result<ListenTogetherResult> parseActionResult(const QJsonObject &root)
{
    JsonReader rr(root, QStringLiteral("listenTogether.action"));
    const QJsonObject data = rr.object("data");
    if (!rr.ok()) return parseFailure<ListenTogetherResult>(QString::fromLatin1(ResultPath), rr);
    JsonReader dr(data, QStringLiteral("listenTogether.action.data"));
    ListenTogetherResult res{true, dr.string("message")};
    if (!dr.ok()) return parseFailure<ListenTogetherResult>(QString::fromLatin1(ResultPath), dr);
    if (res.message.isEmpty()) {
        res.message = rr.string("message");
        if (!rr.ok()) return parseFailure<ListenTogetherResult>(QString::fromLatin1(ResultPath), rr);
    }
    return Result<ListenTogetherResult>::success(std::move(res));
}

void postRoomAction(NcmClient &client, QObject *context, const char *ep, const QString &roomId, QUrlQuery form, ResultCallback cb, bool useAction = false)
{
    if (!cb || !requireArg<ListenTogetherResult>(!roomId.isEmpty(), ep, "roomId must not be empty", cb)) return;
    if (!form.hasQueryItem(QStringLiteral("roomId"))) form.addQueryItem(QStringLiteral("roomId"), roomId);
    fetchPostForm<ListenTogetherResult>(client, context, QString::fromLatin1(ep), std::move(form), true,
        [ep, useAction](const QJsonObject &root) { return useAction ? parseActionResult(root) : resultFrom(root, ep); }, std::move(cb));
}

void createRoom(NcmClient &client, QObject *context, RoomCallback cb)
{
    fetchPostForm<ListenTogetherRoom>(client, context, QString::fromLatin1(CreateRoomPath), buildForm({{"refer", QStringLiteral("songplay_more")}}),
        true, [](const QJsonObject &root) { return roomResponse(root, CreateRoomPath, QStringLiteral("listenTogether.create")); },
        std::move(cb), ncm::client::windowsDesktopCookieContext());
}

void acceptRoom(NcmClient &client, QString roomId, qint64 inviterId, QObject *context, RoomCallback cb)
{
    if (!cb || !requireArg<ListenTogetherRoom>(!roomId.isEmpty(), AcceptRoomPath, "roomId must not be empty", cb)
        || !requireArg<ListenTogetherRoom>(inviterId > 0, AcceptRoomPath, "inviterId must be positive", cb)) return;
    fetchPostForm<ListenTogetherRoom>(client, context, QString::fromLatin1(AcceptRoomPath),
        buildForm({{"refer", QStringLiteral("inbox_invite")}, {"roomId", roomId}, {"inviterId", QString::number(inviterId)}}),
        true, [](const QJsonObject &root) { return roomResponse(root, AcceptRoomPath, QStringLiteral("listenTogether.accept")); },
        std::move(cb), ncm::client::windowsDesktopCookieContext());
}

void endRoom(NcmClient &client, QString roomId, QObject *context, ResultCallback cb) { postRoomAction(client, context, EndRoomPath, roomId, {}, std::move(cb)); }

void fetchStatus(NcmClient &client, QObject *context, StatusCallback cb)
{
    fetchPostForm<ListenTogetherStatus>(client, context, QString::fromLatin1(StatusPath), {}, true, parseRoomStatus, std::move(cb));
}

void checkRoom(NcmClient &client, QString roomId, QObject *context, CheckCallback cb)
{
    if (!cb || !requireArg<ListenTogetherCheck>(!roomId.isEmpty(), CheckRoomPath, "roomId must not be empty", cb)) return;
    fetchPostForm<ListenTogetherCheck>(client, context, QString::fromLatin1(CheckRoomPath), buildForm({{"roomId", roomId}}),
        true, parseRoomCheck, std::move(cb), ncm::client::windowsDesktopCookieContext());
}

void fetchSyncPlaylist(NcmClient &client, QString roomId, QJsonObject playlistParam, QObject *context, SyncCallback cb)
{
    if (!cb || !requireArg<ListenTogetherSync>(!roomId.isEmpty(), SyncPlaylistPath, "roomId must not be empty", cb)) return;
    fetchPostForm<ListenTogetherSync>(client, context, QString::fromLatin1(SyncPlaylistPath),
        buildForm({{"roomId", roomId}, {"playlistParam", playlistParam.isEmpty() ? QString() : compactJson(playlistParam)}}), true, parseSyncPlaylist, std::move(cb));
}

void reportHeartbeat(NcmClient &client, QString roomId, qint64 songId, QString playStatus, qint64 progressMs, QJsonArray playlistVersion, QObject *context, ResultCallback cb)
{
    postRoomAction(client, context, HeartbeatPath, roomId,
        buildForm({{"songId", QString::number(songId)}, {"playStatus", playStatus}, {"progress", QString::number(progressMs)},
                   {"playlistVersion", playlistVersion.isEmpty() ? QString() : compactJson(playlistVersion)}}), std::move(cb));
}

void reportPlayCommand(NcmClient &client, QString roomId, QJsonObject commandInfo, QObject *context, ResultCallback cb)
{
    postRoomAction(client, context, PlayCommandPath, roomId, buildForm({{"commandInfo", compactJson(commandInfo)}}), std::move(cb));
}

void reportPlaylist(NcmClient &client, QString roomId, QJsonObject playlistParam, qint64 clientSeq, QObject *context, ResultCallback cb)
{
    postRoomAction(client, context, SyncListCommandPath, roomId,
        buildForm({{"playlistParam", compactJson(playlistParam)}, {"clientSeq", QString::number(clientSeq)}}), std::move(cb));
}

void inviteUsers(NcmClient &client, QString roomId, QList<qint64> userIds, QObject *context, ResultCallback cb)
{
    if (!cb || !requireArg<ListenTogetherResult>(!roomId.isEmpty(), InvitePath, "roomId must not be empty", cb)) return;
    QStringList ids;
    for (qint64 uid : userIds) if (uid > 0) ids.append(QString::number(uid));
    if (!requireArg<ListenTogetherResult>(!ids.isEmpty(), InvitePath, "at least one invited user is required", cb)) return;
    fetchPostForm<ListenTogetherResult>(client, context, QString::fromLatin1(InvitePath),
        buildForm({{"roomId", roomId}, {"groupIds", QStringLiteral("[]")}, {"inviteUids", QStringLiteral("[") + ids.join(u',') + QStringLiteral("]")}},
                  client.cookieJar().value(QStringLiteral("__csrf"))),
        true, [](const QJsonObject &root) { return Result<ListenTogetherResult>::success({true, root.value(QStringLiteral("message")).toString()}); }, std::move(cb));
}

void sendInviteMessage(NcmClient &client, QString roomId, qint64 acceptorId, QObject *context, ResultCallback cb)
{
    if (!cb || !requireArg<ListenTogetherResult>(acceptorId > 0, InviteMessagePath, "acceptorId must be positive", cb)) return;
    postRoomAction(client, context, InviteMessagePath, roomId,
        buildForm({{"roomId", roomId}, {"acceptorId", QString::number(acceptorId)}}, client.cookieJar().value(QStringLiteral("__csrf"))), std::move(cb), true);
}

void fetchPrivileges(NcmClient &client, qint64 otherUserId, QList<qint64> trackIds, QObject *context, PrivilegeCallback cb)
{
    if (!cb || !requireArg<QList<ListenTogetherPrivilege>>(otherUserId > 0, PrivilegePath, "otherUserId must be positive", cb)) return;
    const QJsonArray ids = positiveIdStrings(trackIds);
    fetchPostForm<QList<ListenTogetherPrivilege>>(client, context, QString::fromLatin1(PrivilegePath),
        buildForm({{"otherUserId", QString::number(otherUserId)}, {"trackIds", ids.isEmpty() ? QString() : compactJson(ids)}}),
        true, parsePrivileges, std::move(cb));
}

void fetchRelationStatistics(NcmClient &client, QString roomId, QList<qint64> userIds, QObject *context, StatisticsCallback cb)
{
    if (!cb || !requireArg<ListenTogetherStatistics>(!roomId.isEmpty(), StatisticsPath, "roomId must not be empty", cb)) return;
    const QJsonArray ids = positiveIdStrings(userIds);
    if (!requireArg<ListenTogetherStatistics>(!ids.isEmpty(), StatisticsPath, "at least one userId is required", cb)) return;
    fetchPostForm<ListenTogetherStatistics>(client, context, QString::fromLatin1(StatisticsPath),
        buildForm({{"roomId", roomId}, {"roomUserIds", compactJson(ids)}}), true, parseRelationStatistics, std::move(cb));
}

void reportVipGift(NcmClient &client, QString sku, qint64 receiver, QString roomId, QObject *context, ResultCallback cb)
{
    if (!cb || !requireArg<ListenTogetherResult>(!sku.isEmpty(), VipGiftPath, "sku must not be empty", cb)
        || !requireArg<ListenTogetherResult>(receiver > 0, VipGiftPath, "receiver must be positive", cb)) return;
    postRoomAction(client, context, VipGiftPath, roomId, buildForm({{"sku", sku}, {"receiver", QString::number(receiver)}}), std::move(cb), true);
}

void notifyPlaylistChange(NcmClient &client, QString roomId, QObject *context, ResultCallback cb) { postRoomAction(client, context, SyncNoticePath, roomId, {}, std::move(cb), true); }

} // namespace ncm::sdk
