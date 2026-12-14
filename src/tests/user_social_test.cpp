#include "sdk/user_social.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

using namespace ncm::sdk;
using ncm::test::expectParseError;

class UserSocialTest : public QObject {
    Q_OBJECT

    static QJsonObject userObject(qint64 id, const QString &name)
    {
        return {{"userId", id}, {"nickname", name}, {"avatarUrl", "http://p1.music.126.net/avatar.jpg"},
                {"pendantData", QJsonObject{{"imageUrl", "http://p1.music.126.net/p.png"}}},
                {"avatarDetail", QJsonObject{{"identityIconUrl", "http://p1.music.126.net/i.png"}}},
                {"signature", "signature"}, {"gender", 1}, {"followed", true}, {"mutual", true}, {"vipType", 11},
                {"vipRights", QJsonObject{{"associator", QJsonObject{{"rights", true}}}, {"redplus", QJsonObject{{"rights", true}}}}},
                {"unknownField", "ignored"}};
    }

private slots:
    void parsesFollowsAndFolloweds()
    {
        const auto f = parseUserFollows({{"code", 200}, {"more", true},
            {"follow", QJsonArray{userObject(42, QStringLiteral("Alice")), userObject(7, QStringLiteral("Bob"))}},
            {"followeds", QJsonArray{userObject(99, QStringLiteral("WrongKey"))}}});
        QVERIFY2(f.ok(), qPrintable(f.error.message));
        QVERIFY(f.value->more && f.value->items.size() == 2);
        const SocialUser &u = f.value->items.first();
        QVERIFY(u.id == 42 && u.name == QStringLiteral("Alice") && u.avatar == QStringLiteral("http://p1.music.126.net/avatar.jpg")
                && u.pendant == QStringLiteral("http://p1.music.126.net/p.png") && u.identityIcon == QStringLiteral("http://p1.music.126.net/i.png")
                && u.signature == QStringLiteral("signature") && u.gender == 1 && u.followed && u.mutual && u.vipType == 11 && u.vipLevel == QStringLiteral("svip"));
        QCOMPARE(f.value->items.at(1).id, qint64(7));

        const auto fd = parseUserFolloweds({{"code", 200},
            {"follow", QJsonArray{userObject(99, QStringLiteral("WrongKey"))}}, {"followeds", QJsonArray{userObject(7, QStringLiteral("Follower"))}}});
        QVERIFY(fd.ok() && !fd.value->more && fd.value->items.size() == 1 && fd.value->items.first().id == 7 && fd.value->items.first().name == QStringLiteral("Follower"));

        for (const QJsonObject &root : {QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"follow", QJsonValue::Null}}})
            QVERIFY(parseUserFollows(root).value->items.isEmpty());
        QVERIFY(parseUserFolloweds({{"code", 200}, {"followeds", QJsonArray{}}}).value->items.isEmpty());

        const auto minUser = parseUserFollows({{"code", 200}, {"follow", QJsonArray{QJsonObject{{"userId", 7}}}}});
        QVERIFY(minUser.ok() && minUser.value->items.first().id == 7 && minUser.value->items.first().name.isEmpty() && !minUser.value->items.first().followed);

        expectParseError(parseUserFollows, {{"code", 200}, {"follow", QStringLiteral("nope")}}, QStringLiteral("api/user/getfollows/"), QStringLiteral("userFollows.follow"), QStringLiteral("expected array"));
        expectParseError(parseUserFolloweds, {{"code", 200}, {"followeds", QJsonObject{}}}, QStringLiteral("api/user/getfolloweds/"), QStringLiteral("userFolloweds.followeds"));
        expectParseError(parseUserFollows, {{"code", 200}, {"follow", QJsonArray{}}, {"more", QStringLiteral("yes")}}, {}, QStringLiteral("userFollows.more"));
        expectParseError(parseUserFollows, {{"code", 200}, {"follow", QJsonArray{42}}}, {}, QStringLiteral("userFollows.follow[0]"), QStringLiteral("expected object"));
        QJsonObject badUser = userObject(42, QStringLiteral("Alice")); badUser.insert("mutual", "yes");
        expectParseError(parseUserFollows, {{"code", 200}, {"follow", QJsonArray{badUser}}}, {}, QStringLiteral("userFollows.follow[0]"), QStringLiteral("expected boolean"));
    }

    void parsesLevelAndSubcount()
    {
        const auto lvl = parseUserLevel({{"code", 200}, {"data", QJsonObject{
            {"level", 9}, {"nowPlayCount", 10}, {"nextPlayCount", 20}, {"nowLoginCount", 3}, {"nextLoginCount", 4}, {"progress", 0.5}, {"info", "next level"}}}});
        QVERIFY(lvl.ok() && lvl.value->level == 9 && lvl.value->nowPlayCount == 10 && lvl.value->nextPlayCount == 20
                && lvl.value->nowLoginCount == 3 && lvl.value->nextLoginCount == 4 && lvl.value->progress == 0.5 && lvl.value->info == QStringLiteral("next level"));
        const auto minLvl = parseUserLevel({{"code", 200}, {"data", QJsonObject{{"level", 3}}}});
        QVERIFY(minLvl.ok() && minLvl.value->level == 3 && minLvl.value->nowPlayCount == 0 && minLvl.value->info.isEmpty());

        for (const QJsonObject &root : {QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"data", QJsonObject{}}}, QJsonObject{{"code", 200}, {"data", QJsonValue::Null}}})
            expectParseError(parseUserLevel, root, QStringLiteral("api/user/level"), QStringLiteral("userLevel.data"));
        expectParseError(parseUserLevel, {{"code", 200}, {"data", QStringLiteral("nope")}}, {}, QStringLiteral("userLevel.data"), QStringLiteral("expected object"));
        expectParseError(parseUserLevel, {{"code", 200}, {"data", QJsonObject{{"nowPlayCount", QStringLiteral("many")}}}}, {}, QStringLiteral("userLevel.data.nowPlayCount"), QStringLiteral("expected number"));

        const auto sub = parseUserSubcount({{"code", 200}, {"artistCount", 1}, {"createdPlaylistCount", 2}, {"subPlaylistCount", 3}, {"mvCount", 4}, {"djRadioCount", 5}, {"ignored", true}});
        QVERIFY(sub.ok() && sub.value->artistCount == 1 && sub.value->createdPlaylistCount == 2 && sub.value->subPlaylistCount == 3 && sub.value->mvCount == 4 && sub.value->djRadioCount == 5);
        for (const QJsonObject &root : {QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"artistCount", QJsonValue::Null}}})
            QVERIFY(parseUserSubcount(root).value->artistCount == 0);
        expectParseError(parseUserSubcount, {{"code", 200}, {"djRadioCount", true}}, QStringLiteral("api/subcount"), QStringLiteral("userSubcount.djRadioCount"), QStringLiteral("expected number"));
    }
};

QTEST_GUILESS_MAIN(UserSocialTest)
#include "user_social_test.moc"
