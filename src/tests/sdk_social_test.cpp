// Typed Social SDK contract for a user's event feed.
#include "sdk/social.h"

#include "ncmclient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;

class SdkSocialTest : public QObject {
    Q_OBJECT

    static QJsonObject eventObject()
    {
        QJsonObject user{{"userId", 1}, {"nickname", "示例用户"},
                         {"avatarUrl", "http://avatar"}};
        QJsonObject resource{{"id", 42}, {"name", "分享歌单"}, {"imgUrl", "http://cover"},
                             {"webUrl", "https://music.163.com/x"}, {"eventType", 13}};
        QJsonObject thread{{"id", "A_EV"}, {"resourceType", 2}, {"resourceInfo", resource}};
        QJsonObject info{{"title", "标题"}, {"description", "描述"},
                         {"likedCount", 7}, {"commentCount", 2}, {"shareCount", 1},
                         {"commentThread", thread}};
        return QJsonObject{{"id", 9}, {"actName", "宝藏音乐"}, {"eventTime", 1700000000000.0},
                           {"user", user}, {"info", info}};
    }

private slots:
    void parsesOnlyConfirmedArtistFollowState()
    {
        const auto parse = [](QJsonObject artist) {
            return parseArtistFollowState({{"code", 200}, {"artist", artist}}, 42);
        };
        const auto followed = parse({{"id", 42}, {"followed", true}});
        QVERIFY(followed.ok());
        QCOMPARE(*followed.value, true);
        const auto unfollowed = parse({{"id", 42}, {"followed", false}});
        QVERIFY(unfollowed.ok());
        QCOMPARE(*unfollowed.value, false);
        QVERIFY(!parse({{"id", 42}}));
        QVERIFY(!parse({{"id", 42}, {"followed", QJsonValue::Null}}));
        QVERIFY(!parse({{"id", 42}, {"followed", "false"}}));
        QVERIFY(!parse({{"id", 41}, {"followed", true}}));
    }

    void parsesEvents()
    {
        const QJsonObject root{{"code", 200}, {"more", true}, {"size", 10},
                               {"lasttime", 1234},
                               {"events", QJsonArray{eventObject()}}};
        const auto result = parseUserEvents(root);
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        QCOMPARE(result.value->more, true);
        QCOMPARE(result.value->lasttime, qint64(1234));
        const UserEvent &event = result.value->items.first();
        QCOMPARE(event.id, qint64(9));
        QCOMPARE(event.actionName, QStringLiteral("宝藏音乐"));
        QCOMPARE(event.user.name, QStringLiteral("示例用户"));
        QCOMPARE(event.title, QStringLiteral("标题"));
        QCOMPARE(event.likeCount, qint64(7));
        QCOMPARE(event.resource.id, qint64(42));
        QCOMPARE(event.resource.resourceType, 2);
    }

    void parsesFallbackContentWhenResourceInfoIsNull()
    {
        const QString json = QStringLiteral(
            "{\"msg\":\"动态正文\",\"title\":\"动态标题\","
            "\"resource\":{\"mlogBaseData\":{\"coverUrl\":\"http://mlog\"}}}");
        QJsonObject info{{"resourceId", 88}, {"resourceType", 2},
                         {"commentThread", QJsonObject{{"resourceType", 2}}}};
        QJsonObject event{{"id", 10}, {"actName", "发布动态"}, {"json", json},
                          {"user", QJsonObject{{"userId", 1001}, {"nickname", "用户"}}},
                          {"info", info}};
        const auto result = parseUserEvents(
            QJsonObject{{"code", 200}, {"events", QJsonArray{event}}});
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        const UserEvent &out = result.value->items.first();
        QCOMPARE(out.title, QStringLiteral("动态标题"));
        QCOMPARE(out.description, QStringLiteral("动态正文"));
        QCOMPARE(out.resource.id, qint64(88));
        QCOMPARE(out.resource.cover, QStringLiteral("http://mlog"));
    }

    void missingEventsIsParseError()
    {
        const auto result = parseUserEvents(QJsonObject{{"code", 200}});
        QVERIFY(!result.ok());
        QCOMPARE(result.error.kind, ErrorKind::Parse);
        QVERIFY(result.error.message.contains(QStringLiteral("events")));
    }

    void invalidEventActionsFailWithoutRequest()
    {
        NcmClient client(nullptr, false);

        bool forwarded = false;
        ErrorKind forwardKind = ErrorKind::Api;
        forwardEvent(client, 0, 0, QString(), nullptr, [&](Result<bool> result) {
            forwarded = true;
            if (!result)
                forwardKind = result.error.kind;
        });
        QVERIFY(forwarded);
        QCOMPARE(forwardKind, ErrorKind::InvalidRequest);

        bool deleted = false;
        ErrorKind deleteKind = ErrorKind::Api;
        deleteEvent(client, 0, nullptr, [&](Result<bool> result) {
            deleted = true;
            if (!result)
                deleteKind = result.error.kind;
        });
        QVERIFY(deleted);
        QCOMPARE(deleteKind, ErrorKind::InvalidRequest);

        bool privateSet = false;
        ErrorKind privacyKind = ErrorKind::Api;
        setEventPrivacy(client, 5, 3, nullptr, [&](Result<bool> result) {
            privateSet = true;
            if (!result)
                privacyKind = result.error.kind;
        });
        QVERIFY(privateSet);
        QCOMPARE(privacyKind, ErrorKind::InvalidRequest);
    }
};

QTEST_GUILESS_MAIN(SdkSocialTest)
#include "sdk_social_test.moc"
