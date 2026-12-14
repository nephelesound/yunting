#pragma once
/**
 * Listen-together SDK: typed room state, playback sync, privileges, and action results.
 * Create/check/accept use the Windows desktop cookie context for compatibility.
 */
#include "sdk/sdk_result.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <functional>
#include <optional>

class NcmClient;

namespace ncm::sdk {

struct ListenTogetherUser {
    qint64 userId = 0;
    QString nickname;
    QString avatar;
    QString pendant;
    QString identityIcon;
    QString identity;
    QString vipLevel;
};

struct ListenTogetherRoom {
    QString roomId;
    qint64 creatorId = 0;
    QList<ListenTogetherUser> users;
    bool valid() const { return !roomId.isEmpty(); }
};

struct ListenTogetherStatus {
    bool inRoom = false;
    ListenTogetherRoom room;
    QString status;
};

struct ListenTogetherCheck {
    bool joinable = false;
    QString type;
    QString status;
    QString copywriting;
};

struct ListenTogetherCommand {
    qint64 userId = 0;
    QString commandType;
    qint64 progress = 0;
    QString playStatus;
    qint64 formerSongId = 0;
    qint64 targetSongId = 0;
    qint64 clientSeq = 0;
    qint64 serverSeq = 0;
};

enum class ListenTogetherCommandKind { Unknown, Goto, Next, Previous, Seek, Progress, Play, Pause };
ListenTogetherCommandKind commandKind(const QString &commandType);

struct ListenTogetherVersion {
    qint64 userId = 0;
    qint64 version = 0;
};

struct ListenTogetherPlaylist {
    QList<qint64> displayList;
    QList<qint64> randomList;
    bool displayChanged = false;
    bool randomChanged = false;
    bool replaced = false;
    QList<ListenTogetherVersion> versions;
    QString playMode;
};

struct ListenTogetherSync {
    std::optional<ListenTogetherCommand> command;
    ListenTogetherPlaylist playlist;
};

struct ListenTogetherResult {
    bool success = false;
    QString message;
};

struct ListenTogetherPrivilege {
    qint64 songId = 0;
    bool playable = false;
    QString unplayableType;
    QList<qint64> unplayableUserIds;
    QList<qint64> unplayableOuterIds;
};

struct ListenTogetherStatistics {
    qint64 listenCount = 0;
    qint64 totalConnectionTime = 0;
};

using RoomCallback = std::function<void(Result<ListenTogetherRoom>)>;
using StatusCallback = std::function<void(Result<ListenTogetherStatus>)>;
using CheckCallback = std::function<void(Result<ListenTogetherCheck>)>;
using SyncCallback = std::function<void(Result<ListenTogetherSync>)>;
using ResultCallback = std::function<void(Result<ListenTogetherResult>)>;
using PrivilegeCallback = std::function<void(Result<QList<ListenTogetherPrivilege>>)>;
using StatisticsCallback = std::function<void(Result<ListenTogetherStatistics>)>;

Result<ListenTogetherRoom> parseRoomCreate(const QJsonObject &root);
Result<ListenTogetherStatus> parseRoomStatus(const QJsonObject &root);
Result<ListenTogetherCheck> parseRoomCheck(const QJsonObject &root);
Result<ListenTogetherSync> parseSyncPlaylist(const QJsonObject &root);
Result<ListenTogetherResult> parseListenResult(const QJsonObject &root);
Result<QList<ListenTogetherPrivilege>> parsePrivileges(const QJsonObject &root);
Result<ListenTogetherStatistics> parseRelationStatistics(const QJsonObject &root);
Result<ListenTogetherResult> parseActionResult(const QJsonObject &root);

void createRoom(NcmClient &client, QObject *context, RoomCallback callback);
void acceptRoom(NcmClient &client, QString roomId, qint64 inviterId, QObject *context, RoomCallback callback);
void endRoom(NcmClient &client, QString roomId, QObject *context, ResultCallback callback);
void fetchStatus(NcmClient &client, QObject *context, StatusCallback callback);
void checkRoom(NcmClient &client, QString roomId, QObject *context, CheckCallback callback);
void fetchSyncPlaylist(NcmClient &client, QString roomId, QJsonObject playlistParam, QObject *context, SyncCallback callback);
void reportHeartbeat(NcmClient &client, QString roomId, qint64 songId, QString playStatus, qint64 progressMs,
                     QJsonArray playlistVersion, QObject *context, ResultCallback callback);
void reportPlayCommand(NcmClient &client, QString roomId, QJsonObject commandInfo, QObject *context, ResultCallback callback);
void reportPlaylist(NcmClient &client, QString roomId, QJsonObject playlistParam, qint64 clientSeq, QObject *context, ResultCallback callback);
void inviteUsers(NcmClient &client, QString roomId, QList<qint64> userIds, QObject *context, ResultCallback callback);
void sendInviteMessage(NcmClient &client, QString roomId, qint64 acceptorId, QObject *context, ResultCallback callback);
void fetchPrivileges(NcmClient &client, qint64 otherUserId, QList<qint64> trackIds, QObject *context, PrivilegeCallback callback);
void fetchRelationStatistics(NcmClient &client, QString roomId, QList<qint64> userIds, QObject *context, StatisticsCallback callback);
void reportVipGift(NcmClient &client, QString sku, qint64 receiver, QString roomId, QObject *context, ResultCallback callback);
void notifyPlaylistChange(NcmClient &client, QString roomId, QObject *context, ResultCallback callback);

} // namespace ncm::sdk
