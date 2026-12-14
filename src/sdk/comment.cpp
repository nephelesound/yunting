#include "sdk/comment.h"

#include "ncmclient.h"
#include "sdk/sdk_json.h"
#include "sdk/service.h"
#include "sdk/user_vip.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QUrlQuery>
#include <algorithm>
#include <utility>

namespace ncm::sdk {
namespace {
constexpr auto CommentsPath = "api/v2/resource/comments", RepliesPath = "resource/comment/floor/get", LikePath = "v1/comment/like",
               UnlikePath = "v1/comment/unlike", HugPath = "api/v2/resource/comments/hug/listener", ReportPath = "api/report/reportcomment";
constexpr qsizetype HotLimit = 10;
constexpr qint64 VoiceResourceType = 1014;

Result<RepliedComment> repliedFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader r(obj, path);
    const QJsonObject user = r.object("user");
    if (!r.ok()) return parseFailure<RepliedComment>(ep, r, fieldPath(path, "user"));
    JsonReader ur(user, fieldPath(path, "user"));
    RepliedComment out{r.integer("beRepliedCommentId"), r.string("content"), ur.integer("userId"), ur.string("nickname")};
    return (!r.ok() || !ur.ok()) ? parseFailure<RepliedComment>(ep, r.ok() ? ur : r, r.ok() ? fieldPath(path, "user") : path)
                                 : Result<RepliedComment>::success(out);
}

Result<Comment> commentFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader r(obj, path);
    const QJsonObject user = r.object("user");
    if (!r.ok()) return parseFailure<Comment>(ep, r, fieldPath(path, "user"));
    JsonReader ur(user, fieldPath(path, "user")), fl(r.object("showFloorComment"), fieldPath(path, "showFloorComment")),
               res(r.object("contentResource"), fieldPath(path, "contentResource"));
    Comment c;
    c.user = ur.string("nickname"); c.userId = ur.integer("userId"); c.avatar = ur.string("avatarUrl");
    c.pendant = r.object("pendantData").value(QStringLiteral("imageUrl")).toString();
    c.identityIcon = ur.object("avatarDetail").value(QStringLiteral("identityIconUrl")).toString();
    c.vipLevel = vipLevel(user);
    c.content = r.string("content"); c.likes = r.integer("likedCount"); c.time = r.integer("time");
    c.id = r.integer("commentId"); c.liked = r.boolean("liked"); c.parentId = r.integer("parentCommentId"); c.replyCount = fl.integer("replyCount");
    const QJsonArray replied = r.array("beReplied");
    if (const QString voiceUrl = res.integer("resourceType") == VoiceResourceType ? res.string("url") : QString(); !voiceUrl.isEmpty()) {
        c.voiceUrl = voiceUrl; c.voiceMs = r.integer("voiceDurationMillSecond");
        if (c.voiceMs <= 0) c.voiceMs = qRound64(res.number("duration") * 1000);
        c.voiceText = r.object("voiceExt").value(QStringLiteral("asrText")).toString();
        static const QString placeholder = QStringLiteral("[发布了语音，请前往最新移动端版本查看]");
        c.content.remove(placeholder); c.content = c.content.trimmed();
    }
    if (!res.ok()) return parseFailure<Comment>(ep, res, fieldPath(path, "contentResource"));
    if (!r.ok()) return parseFailure<Comment>(ep, r, path);
    if (!ur.ok()) return parseFailure<Comment>(ep, ur, fieldPath(path, "user"));
    if (!fl.ok()) return parseFailure<Comment>(ep, fl, fieldPath(path, "showFloorComment"));

    auto parsedReplied = parseObjectArray<RepliedComment>(replied, fieldPath(path, "beReplied"), QString::fromLatin1(ep),
        [ep](const QJsonObject &o, const QString &p) { return repliedFrom(o, p, ep); });
    if (!parsedReplied) return Result<Comment>::failure(parsedReplied.error);
    c.beReplied = std::move(*parsedReplied.value);
    return Result<Comment>::success(std::move(c));
}

Result<QList<Comment>> commentsFrom(QJsonArray values, const QString &arrayPath, const char *ep, qsizetype limit)
{
    if (limit >= 0 && values.size() > limit) {
        QJsonArray sliced; for (qsizetype i = 0; i < limit; ++i) sliced.append(values.at(i)); values = std::move(sliced);
    }
    return parseObjectArray<Comment>(values, arrayPath, QString::fromLatin1(ep),
        [ep](const QJsonObject &o, const QString &p) { return commentFrom(o, p, ep); });
}

Result<CommentPage> parseV2Page(const QJsonObject &root, qsizetype limit)
{
    const auto data = requireObject(root, "data", {}, CommentsPath);
    if (!data) return Result<CommentPage>::failure(data.error);
    JsonReader r(*data.value, QStringLiteral("data"));
    const QJsonArray values = r.array("comments");
    if (!r.ok()) return parseFailure<CommentPage>(CommentsPath, r, QStringLiteral("data.comments"));
    CommentPage page{{}, r.integer("totalCount"), r.string("cursor"), r.boolean("hasMore")};
    if (!r.ok()) return parseFailure<CommentPage>(CommentsPath, r, QStringLiteral("data"));
    auto comments = commentsFrom(values, QStringLiteral("data.comments"), CommentsPath, limit);
    if (!comments) return Result<CommentPage>::failure(comments.error);
    page.comments = std::move(*comments.value);
    return Result<CommentPage>::success(std::move(page));
}

void postCommentForm(NcmClient &client, const char *ep, const QString &threadId, qint64 commentId,
                     const char *extraKey, qint64 extraVal, QObject *context, CommentActionCallback cb)
{
    fetchPostForm<bool>(client, context, QString::fromLatin1(ep),
        buildForm({{"threadId", threadId}, {"commentId", QString::number(commentId)}, {extraKey, QString::number(extraVal)}},
                  client.cookieJar().value(QStringLiteral("__csrf"))),
        true, [](const QJsonObject &) { return Result<bool>::success(true); }, std::move(cb));
}
} // namespace

Result<CommentPage> parseHotComments(const QJsonObject &root) { return parseV2Page(root, HotLimit); }
Result<CommentPage> parseCommentPage(const QJsonObject &root) { return parseV2Page(root, -1); }

Result<CommentReplyPage> parseCommentReplies(const QJsonObject &root)
{
    JsonReader rr(root);
    const QJsonObject data = rr.object("data");
    if (!rr.ok()) return parseFailure<CommentReplyPage>(RepliesPath, rr, QStringLiteral("data"));
    JsonReader dr(data, QStringLiteral("data"));
    QJsonArray source = dr.array("comments");
    if (!dr.ok()) return parseFailure<CommentReplyPage>(RepliesPath, dr, QStringLiteral("data.comments"));
    QString sourcePath = QStringLiteral("data.comments");
    if (source.isEmpty()) {
        source = rr.array("comments"); sourcePath = QStringLiteral("comments");
        if (!rr.ok()) return parseFailure<CommentReplyPage>(RepliesPath, rr, sourcePath);
    }
    const bool more = rr.boolean("more");
    if (!rr.ok()) return parseFailure<CommentReplyPage>(RepliesPath, rr, QStringLiteral("more"));
    auto comments = commentsFrom(source, sourcePath, RepliesPath, -1);
    return comments ? Result<CommentReplyPage>::success({std::move(*comments.value), more}) : Result<CommentReplyPage>::failure(comments.error);
}

QString commentThreadId(CommentThreadKind kind, qint64 ownerId)
{ return QString::fromLatin1(kind == CommentThreadKind::Playlist ? "A_PL_0_" : "R_SO_4_") + QString::number(ownerId); }

void setCommentLiked(NcmClient &client, CommentThreadKind kind, qint64 ownerId, qint64 commentId, bool liked, QObject *context, CommentLikeCallback cb)
{
    if (!cb) return;
    const QString ep = QString::fromLatin1(liked ? LikePath : UnlikePath);
    if (ownerId <= 0 || commentId <= 0) return cb(invalidFailure<CommentLikeState>(ep, QStringLiteral("ownerId and commentId must be positive")));
    fetchPostWeapi<CommentLikeState>(client, context, ep, {{"threadId", commentThreadId(kind, ownerId)}, {"commentId", QString::number(commentId)}},
        true, [commentId, liked](const QJsonObject &) { return Result<CommentLikeState>::success({commentId, liked}); }, std::move(cb));
}

void hugComment(NcmClient &client, const QString &threadId, qint64 commentId, qint64 targetUserId, QObject *context, CommentActionCallback cb)
{
    if (!cb) return;
    if (threadId.isEmpty() || commentId <= 0 || targetUserId <= 0)
        return cb(invalidFailure<bool>(HugPath, QStringLiteral("threadId, commentId and targetUserId are required")));
    postCommentForm(client, HugPath, threadId, commentId, "targetUserId", targetUserId, context, std::move(cb));
}

void reportComment(NcmClient &client, const QString &threadId, qint64 commentId, int reason, QObject *context, CommentActionCallback cb)
{
    if (!cb) return;
    if (threadId.isEmpty() || commentId <= 0 || reason < 0)
        return cb(invalidFailure<bool>(ReportPath, QStringLiteral("threadId, commentId and a non-negative reason are required")));
    postCommentForm(client, ReportPath, threadId, commentId, "reason", reason, context, std::move(cb));
}
} // namespace ncm::sdk
