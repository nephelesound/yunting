#include "sdk/notification.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;
using namespace ncm::test;

namespace {
QString encode(const QJsonObject &o) { return QString::fromUtf8(compactJson(o)); }
QJsonObject userObj(qint64 id, const QString &name, const QString &avatar) { return {{"userId", id}, {"nickname", name}, {"avatarUrl", avatar}}; }
QJsonObject noticeRow(const QJsonObject &p, const QJsonValue &id, const QJsonValue &uid, qint64 t)
{
    return {{"queued", false}, {"id", id}, {"userId", uid}, {"time", t}, {"notice", encode(p)}, {"pushMsg", QJsonValue::Null}, {"type", 0}};
}
QJsonObject forwardRow(const QJsonObject &p, const QJsonValue &id, qint64 t) { return {{"id", id}, {"userId", 42}, {"time", t}, {"type", 1}, {"json", encode(p)}}; }
} // namespace

class SdkNotificationTest : public QObject {
    Q_OBJECT
private slots:
    void parsesSystemNotices()
    {
        const QJsonObject pl{{"type", 2}, {"user", userObj(1001, "收藏者", "http://avatar")},
                             {"playlist", QJsonObject{{"id", 153503871}, {"name", "我喜欢的音乐"}, {"coverImgUrl", "http://cover"}}}};
        const QJsonObject gen{{"type", 1}, {"user", userObj(1001, "通知用户", "http://avatar2")},
                              {"comment", QJsonObject{{"commentId", 777}, {"content", "被赞的评论"}, {"time", 1589466289378.0}, {"parentCommentId", 5}}},
                              {"generalNotice", QJsonObject{{"actionDesc", "赞了你的评论"}, {"content", "通知正文"},
                                  {"webUrl", "https://music.163.com/notice"}, {"nativeUrl", "orpheus://notice/1"},
                                  {"type", 3}, {"resourceId", 456}, {"specialResourceType", QJsonValue::Null}}}};
        const auto res = parseSystemNotices({{"code", 200}, {"more", true}, {"notices", QJsonArray{
            noticeRow(pl, QStringLiteral("49595824594"), QStringLiteral("1001"), 1589466289377),
            noticeRow(gen, QJsonValue(qint64(49595824595)), QJsonValue(qint64(1001)), 1589466289378)}}});
        QVERIFY2(res.ok(), qPrintable(res.error.message));
        const auto &page = *res.value; const SystemNotice &p = page.items.at(0), &g = page.items.at(1);
        QVERIFY(page.more && page.items.size() == 2 && page.nextTime == 1589466289378
                && p.id == 49595824594 && p.userId == 1001 && p.time == 1589466289377 && !p.queued && p.type == 0 && p.payloadValid
                && p.payload.type == 2 && p.payload.user.id == 1001 && p.payload.user.name == "收藏者" && p.payload.user.avatar == "http://avatar"
                && p.payload.playlistId == 153503871 && p.payload.playlistName == "我喜欢的音乐" && p.payload.playlistCover == "http://cover"
                && g.id == 49595824595 && g.payloadValid && g.payload.commentId == 777 && g.payload.commentContent == "被赞的评论"
                && g.payload.commentTime == 1589466289378 && g.payload.commentParentId == 5 && g.payload.actionDesc == "赞了你的评论"
                && g.payload.content == "通知正文" && g.payload.webUrl == "https://music.163.com/notice"
                && g.payload.nativeUrl == "orpheus://notice/1" && g.payload.generalType == 3 && g.payload.resourceId == 456 && g.payload.specialResourceType == 0);
    }

    void parsesCommentAndForwardNotifications()
    {
        const auto comments = parseCommentNotifications({{"code", 200}, {"total", 12}, {"more", true}, {"comments", QJsonArray{QJsonObject{
            {"user", userObj(1, "回复者", "http://a")}, {"beRepliedUser", userObj(2, "我", "http://b")},
            {"beRepliedContent", "原评论"}, {"time", 1700000000000.0}, {"content", "回复内容"},
            {"combindId", "1700000000000_2_4"}, {"expressionUrl", "http://expr"}, {"commentLocationType", 1}, {"parentCommentId", 99}, {"resourceType", 4}}}}});
        QVERIFY2(comments.ok(), qPrintable(comments.error.message));
        const CommentNotification &n = comments.value->items.first();
        QVERIFY(comments.value->more && comments.value->total == 12 && comments.value->items.size() == 1 && comments.value->nextBeforeTime == 1700000000000
                && n.user.id == 1 && n.user.name == "回复者" && n.user.avatar == "http://a" && n.repliedUser.id == 2 && n.repliedUser.name == "我"
                && n.repliedContent == "原评论" && n.content == "回复内容" && n.time == 1700000000000 && n.parentCommentId == 99
                && n.resourceType == 4 && n.commentLocationType == 1 && n.combinedId == "1700000000000_2_4"
                && n.expressionUrl == "http://expr" && n.repliedExpressionUrl.isEmpty());

        const QJsonObject song{{"id", 111}, {"name", "分享的歌"}, {"artists", QJsonArray{QJsonObject{{"name", "歌手"}}}}, {"album", QJsonObject{{"picUrl", "http://songcover"}}}};
        const QJsonObject ev{{"id", 9001}, {"type", 13}, {"user", userObj(77, "动态作者", "http://event")}, {"json", encode({{"msg", "事件正文"}, {"song", song}})}};
        const QJsonObject p1{{"user", userObj(42, "阿婆主", "http://u")}, {"type", 1}, {"json", encode({{"msg", "@了你"}, {"event", ev}})}};
        const QJsonObject p2{{"json", encode({{"msg", "分享歌单"}, {"playlist", QJsonObject{{"id", 321}, {"name", "分享歌单名"}, {"coverImgUrl", "http://pl"}, {"creator", userObj(5, "歌单主", {})}}}})}};
        const auto fwds = parseForwardNotifications({{"code", 200}, {"newCount", 3}, {"lasttime", 1700000000000.0}, {"more", true},
            {"forwards", QJsonArray{forwardRow(p1, 777, 1700000000000), forwardRow(p2, QStringLiteral("888"), 1700000000001)}}});
        QVERIFY2(fwds.ok(), qPrintable(fwds.error.message));
        const auto &s = fwds.value->items.at(0), &d = fwds.value->items.at(1);
        QVERIFY(fwds.value->more && fwds.value->newCount == 3 && fwds.value->lasttime == 1700000000000 && fwds.value->offset == 0 && fwds.value->items.size() == 2
                && s.id == 777 && s.userId == 42 && s.time == 1700000000000 && s.type == 1 && s.payloadValid && s.message == "@了你"
                && s.user.id == 42 && s.user.name == "阿婆主" && s.eventType == 1 && s.resourceKind == "song" && s.resourceId == 111
                && s.resourceTitle == "分享的歌" && s.resourceCover == "http://songcover" && s.resourceArtist == "歌手"
                && d.id == 888 && d.payloadValid && d.user.name.isEmpty() && d.eventType == 0 && d.message == "分享歌单"
                && d.resourceKind == "playlist" && d.resourceId == 321 && d.resourceTitle == "分享歌单名" && d.resourceCover == "http://pl" && d.resourceArtist == "歌单主");
    }

    void forwardEventFallbacksAndToleratedPayloads()
    {
        const QJsonObject ev{{"id", 9001}, {"type", 13}, {"user", userObj(77, "动态作者", "http://event")}, {"json", encode({{"msg", "事件正文"}})}};
        const auto fb = parseForwardNotifications({{"code", 200}, {"forwards", QJsonArray{forwardRow({{"json", encode({{"event", ev}})}}, 999, 1700000000002)}}});
        QVERIFY2(fb.ok(), qPrintable(fb.error.message)); const auto &fn = fb.value->items.first();
        QVERIFY(fn.payloadValid && fn.eventType == 13 && fn.resourceId == 9001 && fn.message == "事件正文"
                && fn.user.id == 77 && fn.user.name == "动态作者" && fn.resourceKind == "event");

        const auto nOpt = parseSystemNotices({{"code", 200}, {"notices", QJsonArray{QJsonObject{{"id", 1}, {"userId", 2}, {"time", 3}}}}});
        const auto cOpt = parseCommentNotifications({{"code", 200}, {"comments", QJsonArray{QJsonObject{{"time", 5}}}}});
        const auto fOpt = parseForwardNotifications({{"code", 200}, {"forwards", QJsonArray{QJsonObject{{"id", 9}, {"userId", 10}, {"time", 11}}}}});
        const auto badN = parseSystemNotices({{"code", 200}, {"notices", QJsonArray{QJsonObject{{"id", 1}, {"userId", 2}, {"time", 3}, {"notice", "not-json"}}}}});
        const auto badF = parseForwardNotifications({{"code", 200}, {"forwards", QJsonArray{QJsonObject{{"id", 9}, {"userId", 10}, {"time", 11}, {"json", "not-json"}}}}});
        const auto ign = parseSystemNotices({{"code", 200}, {"notices", QJsonArray{QJsonObject{{"id", 1}, {"userId", 2}, {"time", 3}, {"notice", encode({{"type", 2}, {"user", "bad"}, {"playlist", "bad"}})}}}}});
        const auto eN = parseSystemNotices({{"code", 200}, {"notices", QJsonArray{}}});
        const auto eC = parseCommentNotifications({{"code", 200}, {"comments", QJsonArray{}}});
        const auto eF = parseForwardNotifications({{"code", 200}, {"forwards", QJsonArray{}}});
        QVERIFY(nOpt.ok() && !nOpt.value->more && nOpt.value->nextTime == 3 && !nOpt.value->items.first().payloadValid
                && cOpt.ok() && !cOpt.value->more && cOpt.value->total == 0 && cOpt.value->nextBeforeTime == 5 && cOpt.value->items.first().content.isEmpty()
                && fOpt.ok() && !fOpt.value->more && fOpt.value->newCount == 0 && !fOpt.value->items.first().payloadValid
                && badN.ok() && !badN.value->items.first().payloadValid && badN.value->nextTime == 3
                && badF.ok() && !badF.value->items.first().payloadValid && badF.value->items.first().resourceKind.isEmpty()
                && ign.ok() && ign.value->items.first().payloadValid && ign.value->items.first().payload.type == 2 && ign.value->items.first().payload.user.name.isEmpty()
                && eN.ok() && eN.value->items.isEmpty() && eN.value->nextTime == -1
                && eC.ok() && eC.value->items.isEmpty() && eC.value->nextBeforeTime == -1 && eF.ok() && eF.value->items.isEmpty() && eF.value->offset == 0);
    }

    void rejectsMissingOrMalformedFields()
    {
        for (const auto &[obj, ep, path, msg] : std::initializer_list<std::tuple<QJsonObject, QString, QString, QString>>{
                 {{{"code", 200}}, "msg/notices", "notification.notices.notices", "missing array"},
                 {{{"code", 200}, {"notices", "bad"}}, {}, "notification.notices.notices", "expected array"},
                 {{{"code", 200}, {"notices", QJsonArray{QJsonObject{{"id", 1}, {"userId", 2}, {"time", 3}, {"queued", "not-a-bool"}}}}}, "msg/notices", "notification.notices.notices[0]", "queued"}})
            expectParseError(parseSystemNotices, obj, ep, path, msg);
        for (const auto &[obj, ep, path, msg] : std::initializer_list<std::tuple<QJsonObject, QString, QString, QString>>{
                 {{{"code", 200}}, "v1/user/comments/", "notification.comments.comments", "missing array"},
                 {{{"code", 200}, {"comments", QJsonArray{1}}}, {}, "notification.comments.comments[0]", "expected object"},
                 {{{"code", 200}, {"comments", QJsonArray{QJsonObject{{"content", "回复"}, {"time", "not-a-number"}}}}}, "v1/user/comments/", "notification.comments.comments[0]", "time"}})
            expectParseError(parseCommentNotifications, obj, ep, path, msg);
        for (const auto &[obj, ep, path, msg] : std::initializer_list<std::tuple<QJsonObject, QString, QString, QString>>{
                 {{{"code", 200}}, "forwards/get", "notification.forwards.forwards", "missing array"},
                 {{{"code", 200}, {"forwards", "bad"}}, {}, "notification.forwards.forwards", "expected array"},
                 {{{"code", 200}, {"forwards", QJsonArray{QJsonObject{{"id", 9}, {"userId", 10}, {"time", "not-a-number"}}}}}, "forwards/get", "notification.forwards.forwards[0]", "time"}})
            expectParseError(parseForwardNotifications, obj, ep, path, msg);
    }
};

QTEST_GUILESS_MAIN(SdkNotificationTest)
#include "sdk_notification_test.moc"
