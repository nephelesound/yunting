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
    void parsesEvents()
    {
        const auto result = parseUserEvents({{"code", 200}, {"more", true}, {"size", 10}, {"lasttime", 1234}, {"events", QJsonArray{eventObject()}}});
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        QVERIFY(result.value->more && result.value->lasttime == 1234);
        const UserEvent &event = result.value->items.first();
        QVERIFY(event.id == 9 && event.actionName == QStringLiteral("宝藏音乐") && event.user.name == QStringLiteral("示例用户")
                && event.title == QStringLiteral("标题") && event.likeCount == 7 && event.resource.id == 42 && event.resource.resourceType == 2);
    }

    void parsesFallbackContentWhenResourceInfoIsNull()
    {
        const QString json = QStringLiteral("{\"msg\":\"动态正文\",\"title\":\"动态标题\",\"resource\":{\"mlogBaseData\":{\"coverUrl\":\"http://mlog\"}}}");
        const QJsonObject info{{"resourceId", 88}, {"resourceType", 2}, {"commentThread", QJsonObject{{"resourceType", 2}}}};
        const auto result = parseUserEvents({{"code", 200}, {"events", QJsonArray{QJsonObject{
            {"id", 10}, {"actName", "发布动态"}, {"json", json}, {"user", QJsonObject{{"userId", 1001}, {"nickname", "用户"}}}, {"info", info}}}}});
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        const UserEvent &out = result.value->items.first();
        QVERIFY(out.title == QStringLiteral("动态标题") && out.description == QStringLiteral("动态正文")
                && out.resource.id == 88 && out.resource.cover == QStringLiteral("http://mlog"));
    }

    void missingEventsIsParseError()
    {
        const auto result = parseUserEvents(QJsonObject{{"code", 200}});
        QVERIFY(!result.ok() && result.error.kind == ErrorKind::Parse && result.error.message.contains(QStringLiteral("events")));
    }

    void invalidEventActionsFailWithoutRequest()
    {
        NcmClient client(nullptr, false);
        ErrorKind fKind = ErrorKind::Api, dKind = ErrorKind::Api, pKind = ErrorKind::Api;
        forwardEvent(client, 0, 0, QString(), nullptr, [&](Result<bool> r) { fKind = r.error.kind; });
        deleteEvent(client, 0, nullptr, [&](Result<bool> r) { dKind = r.error.kind; });
        setEventPrivacy(client, 5, 3, nullptr, [&](Result<bool> r) { pKind = r.error.kind; });
        QVERIFY(fKind == ErrorKind::InvalidRequest && dKind == ErrorKind::InvalidRequest && pKind == ErrorKind::InvalidRequest);
    }
};

QTEST_GUILESS_MAIN(SdkSocialTest)
#include "sdk_social_test.moc"
