#include "sdk/friend_listening.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;

class FriendListeningTest : public QObject {
    Q_OBJECT
private slots:
    void parsesFriends()
    {
        const QJsonObject userInfo{
            {"userId", 42}, {"nickname", "Alice"}, {"avatarUrl", "http://p1/a.jpg"},
            {"avatarDetail", QJsonObject{{"identityIconUrl", "http://p1/id.png"}}},
            {"signature", "hi"}, {"mutual", true}, {"followed", true},
            {"vipType", 11}, {"vipRights", QJsonObject{{"associator", QJsonObject{{"rights", true}}}}},
        };
        const QJsonObject friendObject{
            {"userInfo", userInfo}, {"pendant", QJsonObject{{"id", 7}, {"image", "http://p1/p.png"}}},
            {"lastListen", true}, {"listenStatus", 1}, {"lastTime", 1234},
            {"online", true}, {"inRoom", false}, {"description", "在线"},
        };
        const auto parsed = parseFriendListening({{"code", 200}, {"data", QJsonObject{
            {"mutualFollowLists", QJsonArray{friendObject}}, {"streakGlobalSwitch", 1},
            {"streakUserSwitch", 1}, {"matchButtonText", "匹配"}}}});
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        QCOMPARE(parsed.value->items.size(), 1);
        const FriendListening &f = parsed.value->items.first();
        QVERIFY(f.user.userId == 42 && f.user.name == QStringLiteral("Alice")
                && f.user.avatarPendant == QStringLiteral("http://p1/p.png")
                && f.user.identityIcon == QStringLiteral("http://p1/id.png")
                && f.user.vipLevel == QStringLiteral("vip")
                && f.online && f.lastListen && f.lastTime == 1234
                && f.description == QStringLiteral("在线"));
        QCOMPARE(parsed.value->matchButtonText, QStringLiteral("匹配"));
    }

    void remarkAndEdgeCases()
    {
        const auto row = [](const QJsonValue &remark) {
            return QJsonObject{{"userInfo", QJsonObject{{"userId", 1}, {"nickname", "Alice"}}}, {"customNickname", remark}};
        };
        const auto parsed = parseFriendListening({{"data", QJsonObject{{"mutualFollowLists", QJsonArray{row("小艾"), row(QJsonValue::Null)}}}}});
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        QCOMPARE(parsed.value->items.at(0).user.name, QStringLiteral("小艾"));
        QCOMPARE(parsed.value->items.at(1).user.name, QStringLiteral("Alice"));

        const auto empty = parseFriendListening({{"data", QJsonObject{{"mutualFollowLists", QJsonArray{}}}}});
        QVERIFY(empty.ok() && empty.value->items.isEmpty());

        const auto bad = parseFriendListening({{"data", QJsonObject{{"mutualFollowLists", QJsonArray{QJsonObject{
            {"userInfo", QJsonObject{{"userId", 1}}}, {"online", "yes"}}}}}}});
        QVERIFY(!bad.ok() && bad.error.kind == ErrorKind::Parse);
    }
};

QTEST_GUILESS_MAIN(FriendListeningTest)
#include "friend_listening_test.moc"
