#pragma once
/**
 * Notification SDK: typed models and parsers for signed-in message center endpoints
 * (`msg/notices`, `v1/user/comments/<uid>`, `forwards/get`; personal weapi POST).
 * Pagination: notices uses last item time; comments uses last item time as beforeTime;
 * forwards uses requested offset + items.size(). Embedded notice/json fields decode best-effort.
 */
#include "sdk/sdk_result.h"

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <functional>

class NcmClient;

namespace ncm::sdk {

struct NotificationUser {
    qint64 id = 0;      // userId (number or numeric string)
    QString name;       // nickname
    QString avatar;     // avatarUrl
    QString pendant;    // pendantData.imageUrl
    QString identityIcon; // avatarDetail.identityIconUrl
};

struct SystemNoticePayload {
    int type = 0;
    NotificationUser user;
    qint64 commentId = 0;
    QString commentContent;
    qint64 commentTime = 0;
    qint64 commentParentId = 0;
    qint64 playlistId = 0;
    QString playlistName;
    QString playlistCover;
    QString actionDesc;
    QString content;
    QString webUrl;
    QString nativeUrl;
    int generalType = 0;
    qint64 resourceId = 0;
    int specialResourceType = 0;
};

struct SystemNotice {
    qint64 id = 0;
    qint64 userId = 0;
    qint64 time = 0;
    bool queued = false;
    int type = 0;
    bool payloadValid = false;
    SystemNoticePayload payload;
};

struct SystemNoticePage {
    QList<SystemNotice> items;
    bool more = false;
    qint64 nextTime = -1; // -1 when empty
};

struct CommentNotification {
    NotificationUser user;
    NotificationUser repliedUser;
    QString repliedContent;
    QString content;
    qint64 time = 0;
    qint64 parentCommentId = 0;
    int resourceType = 0;
    int commentLocationType = 0;
    QString combinedId;
    QString expressionUrl;
    QString repliedExpressionUrl;
};

struct CommentNotificationPage {
    QList<CommentNotification> items;
    bool more = false;
    qint64 total = 0;
    qint64 nextBeforeTime = -1; // -1 when empty
};

struct ForwardNotification {
    qint64 id = 0;
    qint64 userId = 0;
    qint64 time = 0;
    int type = 0;
    bool payloadValid = false;
    QString message;
    NotificationUser user;
    int eventType = 0;
    QString resourceKind; // song/playlist/album/program/video/event/empty
    qint64 resourceId = 0;
    QString resourceTitle;
    QString resourceCover;
    QString resourceArtist;
};

struct ForwardNotificationPage {
    QList<ForwardNotification> items;
    bool more = false;
    int newCount = 0;
    qint64 lasttime = 0;
    int offset = 0;
};

using SystemNoticesCallback = std::function<void(Result<SystemNoticePage>)>;
using CommentNotificationsCallback = std::function<void(Result<CommentNotificationPage>)>;
using ForwardNotificationsCallback = std::function<void(Result<ForwardNotificationPage>)>;

void fetchSystemNotices(NcmClient &client, int limit, qint64 lasttime, QObject *context, SystemNoticesCallback callback);
void fetchCommentNotifications(NcmClient &client, qint64 uid, int limit, qint64 beforeTime, QObject *context, CommentNotificationsCallback callback);
void fetchForwardNotifications(NcmClient &client, int limit, int offset, QObject *context, ForwardNotificationsCallback callback);

Result<SystemNoticePage> parseSystemNotices(const QJsonObject &root);
Result<CommentNotificationPage> parseCommentNotifications(const QJsonObject &root);
Result<ForwardNotificationPage> parseForwardNotifications(const QJsonObject &root);

} // namespace ncm::sdk
