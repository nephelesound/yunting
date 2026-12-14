#include "sdk/comment.h"
#include "test_http.h"
#include "ncmclient.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;
using ncm::test::expectParseError;

namespace {
QJsonObject commentObject()
{
    return {{"user", QJsonObject{{"userId", 7}, {"nickname", "u"}, {"avatarUrl", "http://cover/u.jpg"},
                                 {"avatarDetail", QJsonObject{{"identityIconUrl", "http://cover/id.png"}}},
                                 {"vipType", 11}, {"vipRights", QJsonObject{{"associator", QJsonObject{{"rights", true}}}, {"redplus", QJsonValue::Null}}}}},
            {"pendantData", QJsonObject{{"imageUrl", "http://cover/p.png"}}}, {"content", "hello"}, {"likedCount", 3},
            {"time", qint64(1700000000000)}, {"commentId", 42}, {"liked", true}, {"parentCommentId", 1},
            {"beReplied", QJsonArray{QJsonObject{{"beRepliedCommentId", 9}, {"content", "old"}, {"user", QJsonObject{{"userId", 8}, {"nickname", "v"}}}}}},
            {"showFloorComment", QJsonObject{{"replyCount", 14}}}};
}
QJsonObject dataRoot(const QJsonObject &data) { return {{"code", 200}, {"data", data}}; }
} // namespace

class SdkCommentTest : public QObject {
    Q_OBJECT
private slots:
    void parsesCommentsAndVoices()
    {
        const auto res = parseCommentPage(dataRoot({{"comments", QJsonArray{commentObject()}}, {"totalCount", 123456}, {"cursor", "19"}, {"hasMore", true}}));
        QVERIFY2(res.ok(), qPrintable(res.error.message));
        const Comment &c = res.value->comments.first();
        QVERIFY(res.value->comments.size() == 1 && res.value->total == 123456 && res.value->cursor == "19" && res.value->hasMore
                && c.user == "u" && c.userId == 7 && c.avatar == "http://cover/u.jpg" && c.pendant == "http://cover/p.png"
                && c.identityIcon == "http://cover/id.png" && c.vipLevel == "vip" && c.content == "hello" && c.likes == 3
                && c.time == 1700000000000LL && c.id == 42 && c.liked && c.parentId == 1 && c.replyCount == 14
                && c.beReplied.size() == 1 && c.beReplied.first().id == 9 && c.beReplied.first().content == "old"
                && c.beReplied.first().userId == 8 && c.beReplied.first().user == "v");

        QJsonObject voice = commentObject();
        voice["content"] = QStringLiteral("快点打赏\n[发布了语音，请前往最新移动端版本查看]");
        voice["contentResource"] = QJsonObject{{"resourceType", 1014}, {"url", "http://audio/v.m4a"}, {"duration", 26}, {"contentUrl", QJsonValue::Null}};
        voice["voiceDurationMillSecond"] = 25495; voice["voiceExt"] = QJsonObject{{"asrText", "唱的那句"}};
        QJsonObject secondsOnly = voice; secondsOnly.remove("voiceDurationMillSecond");
        secondsOnly["contentResource"] = QJsonObject{{"resourceType", 1014}, {"url", "http://audio/v.m4a"}, {"duration", 25.6}};
        QJsonObject song = commentObject(); song["contentResource"] = QJsonObject{{"resourceType", 4}, {"url", "http://song"}};
        QJsonObject noUrl = voice; noUrl["contentResource"] = QJsonObject{{"resourceType", 1014}, {"url", QJsonValue::Null}};

        const auto voices = parseCommentPage(dataRoot({{"comments", QJsonArray{voice, secondsOnly, song, noUrl}}}));
        QVERIFY2(voices.ok(), qPrintable(voices.error.message));
        const auto &vc = voices.value->comments;
        QVERIFY(vc.at(0).content == "快点打赏" && vc.at(0).voiceUrl == "http://audio/v.m4a" && vc.at(0).voiceMs == 25495 && vc.at(0).voiceText == "唱的那句"
                && vc.at(1).voiceMs == 25600 && vc.at(2).voiceUrl.isEmpty() && vc.at(2).content == "hello"
                && vc.at(3).voiceUrl.isEmpty() && vc.at(3).content.contains(QStringLiteral("[发布了语音")));
    }

    void commentDefaultsAndPagination()
    {
        const auto missing = parseCommentPage(dataRoot({{"comments", QJsonArray{QJsonObject{{"commentId", 5}}}}}));
        const Comment &cm = missing.value->comments.first();
        QVERIFY(missing.ok() && cm.id == 5 && cm.user.isEmpty() && cm.userId == 0 && cm.content.isEmpty()
                && cm.likes == 0 && !cm.liked && cm.beReplied.isEmpty() && cm.replyCount == 0);

        const auto nulls = parseCommentPage(dataRoot({{"comments", QJsonArray{QJsonObject{
            {"commentId", 6}, {"user", QJsonValue::Null}, {"beReplied", QJsonValue::Null}, {"showFloorComment", QJsonValue::Null}}}}}));
        QVERIFY(nulls.ok() && nulls.value->comments.first().id == 6 && nulls.value->comments.first().beReplied.isEmpty());

        QJsonArray twelve; for (int i = 1; i <= 12; ++i) twelve.append(QJsonObject{{"commentId", i}, {"time", i}});
        QJsonArray hotArray = twelve; hotArray.append(QStringLiteral("ignored past the hot cap"));
        const auto hot = parseHotComments(dataRoot({{"comments", hotArray}, {"totalCount", 99}, {"cursor", "normalHot#2"}, {"hasMore", false}}));
        QVERIFY(hot.ok() && hot.value->comments.size() == 10 && hot.value->comments.first().id == 1 && hot.value->comments.last().id == 10
                && hot.value->total == 99 && hot.value->cursor == "normalHot#2");

        QVERIFY(parseCommentPage(dataRoot({{"comments", twelve}})).value->comments.size() == 12);
        const auto emptyHot = parseHotComments(dataRoot({{"totalCount", 5}}));
        QVERIFY(emptyHot.ok() && emptyHot.value->comments.isEmpty() && emptyHot.value->total == 5);
        const auto nullArr = parseCommentPage(dataRoot({{"comments", QJsonValue::Null}, {"hasMore", true}, {"cursor", "c"}}));
        QVERIFY(nullArr.ok() && nullArr.value->comments.isEmpty() && nullArr.value->hasMore && nullArr.value->cursor == "c");
    }

    void commentPageRejectsMalformedInputs()
    {
        const QString ep = QStringLiteral("api/v2/resource/comments");
        expectParseError(parseHotComments, {{"code", 200}}, ep, "data", "missing object");
        expectParseError(parseHotComments, dataRoot({{"comments", QJsonArray{}}, {"cursor", 19}}), {}, "data", "data.cursor");
        for (const auto &[obj, path, field, msg] : std::initializer_list<std::tuple<QJsonObject, QString, QString, QString>>{
                 {{{"code", 200}, {"data", QJsonArray{}}}, {}, "data", "expected object"},
                 {dataRoot({{"comments", "nope"}, {"totalCount", 1}}), ep, "data.comments", "expected array"},
                 {dataRoot({{"comments", QJsonArray{}}, {"totalCount", "many"}}), {}, "data", "data.totalCount"},
                 {dataRoot({{"comments", QJsonArray{}}, {"hasMore", 1}}), {}, "data", "data.hasMore"},
                 {dataRoot({{"comments", QJsonArray{"nope"}}}), {}, "data.comments[0]", "expected object"},
                 {dataRoot({{"comments", QJsonArray{QJsonObject{{"commentId", 1}, {"likedCount", "3"}}}}}), {}, "data.comments[0]", "data.comments[0].likedCount"},
                 {dataRoot({{"comments", QJsonArray{QJsonObject{{"commentId", 1}, {"user", "u"}}}}}), {}, "data.comments[0].user", "expected object"},
                 {dataRoot({{"comments", QJsonArray{QJsonObject{{"commentId", 1}, {"beReplied", QJsonObject{}}}}}}), {}, "data.comments[0]", "beReplied: expected array"},
             })
            expectParseError(parseCommentPage, obj, path, field, msg);
    }

    void repliesAndMutationsWork()
    {
        const auto res = parseCommentReplies({{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{commentObject(), QJsonObject{{"commentId", 43}, {"time", 18}}}}}},
                                              {"comments", QJsonArray{QJsonObject{{"commentId", 99}}}}, {"more", true}});
        QVERIFY(res.ok() && res.value->comments.size() == 2 && res.value->comments.last().time == 18 && res.value->more);

        const auto fb = parseCommentReplies({{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{}}}}, {"comments", QJsonArray{QJsonObject{{"commentId", 7}, {"time", 70}}}}, {"more", false}});
        QVERIFY(fb.ok() && fb.value->comments.size() == 1 && fb.value->comments.first().id == 7);
        const auto rootOnly = parseCommentReplies({{"code", 200}, {"comments", QJsonArray{QJsonObject{{"commentId", 8}}}}});
        QVERIFY(rootOnly.ok() && rootOnly.value->comments.size() == 1 && rootOnly.value->comments.first().id == 8);
        const auto empty = parseCommentReplies({{"code", 200}});
        QVERIFY(empty.ok() && empty.value->comments.isEmpty() && !empty.value->more);

        for (const auto &[obj, path, field, msg] : std::initializer_list<std::tuple<QJsonObject, QString, QString, QString>>{
                 {{{"code", 200}, {"data", QJsonArray{}}}, "resource/comment/floor/get", "data", "expected object"},
                 {{{"code", 200}, {"data", QJsonObject{{"comments", "nope"}}}}, {}, "data.comments", "expected array"},
                 {{{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{}}}}, {"comments", 42}}, {}, "comments", "expected array"},
                 {{{"code", 200}, {"comments", QJsonArray{"nope"}}}, {}, "comments[0]", {}},
                 {{{"code", 200}, {"comments", QJsonArray{}}, {"more", 1}}, {}, "more", "expected boolean"},
             })
            expectParseError(parseCommentReplies, obj, path, field, msg);

        QVERIFY(commentThreadId(CommentThreadKind::Song, 77) == "R_SO_4_77" && commentThreadId(CommentThreadKind::Playlist, 42) == "A_PL_0_42");
        NcmClient client(nullptr, false); ErrorKind hugKind = ErrorKind::Api, reportKind = ErrorKind::Api;
        hugComment(client, {}, 0, 0, nullptr, [&](Result<bool> r) { hugKind = r.error.kind; });
        reportComment(client, QStringLiteral("R_SO_4_1"), 2, -1, nullptr, [&](Result<bool> r) { reportKind = r.error.kind; });
        QVERIFY(hugKind == ErrorKind::InvalidRequest && reportKind == ErrorKind::InvalidRequest);
    }
};

QTEST_GUILESS_MAIN(SdkCommentTest)
#include "comment_test.moc"
