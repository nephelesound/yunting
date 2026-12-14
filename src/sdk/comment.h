#pragma once
/**
 * Comment SDK: typed models, parsers, and write calls for song/playlist comment threads & floor replies.
 * Thread prefixes: Song `R_SO_4_`, Playlist `A_PL_0_`. Hot comments cap at 10 items.
 */
#include "sdk_result.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <functional>

class NcmClient;
class QObject;

namespace ncm::sdk {

enum class CommentThreadKind { Song, Playlist };

struct RepliedComment { qint64 id = 0; QString content; qint64 userId = 0; QString user; };
struct Comment {
    QString user; qint64 userId = 0; QString avatar, pendant, identityIcon, vipLevel, content;
    qint64 likes = 0, time = 0, id = 0; bool liked = false; qint64 parentId = 0;
    QList<RepliedComment> beReplied; qint64 replyCount = 0;
    QString voiceUrl; qint64 voiceMs = 0; QString voiceText;
};
struct CommentPage { QList<Comment> comments; qint64 total = 0; QString cursor; bool hasMore = false; };
struct CommentReplyPage { QList<Comment> comments; bool more = false; };
struct CommentLikeState { qint64 commentId = 0; bool liked = false; };

QString commentThreadId(CommentThreadKind kind, qint64 ownerId);

using CommentLikeCallback = std::function<void(Result<CommentLikeState>)>;
using CommentActionCallback = std::function<void(Result<bool>)>;

void setCommentLiked(NcmClient &client, CommentThreadKind kind, qint64 ownerId, qint64 commentId, bool liked, QObject *context, CommentLikeCallback callback);
void hugComment(NcmClient &client, const QString &threadId, qint64 commentId, qint64 targetUserId, QObject *context, CommentActionCallback callback);
void reportComment(NcmClient &client, const QString &threadId, qint64 commentId, int reason, QObject *context, CommentActionCallback callback);

Result<CommentPage> parseHotComments(const QJsonObject &root);
Result<CommentPage> parseCommentPage(const QJsonObject &root);
Result<CommentReplyPage> parseCommentReplies(const QJsonObject &root);

} // namespace ncm::sdk
