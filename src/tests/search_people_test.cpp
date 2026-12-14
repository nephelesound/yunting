#include "sdk/search_people.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

using namespace ncm::sdk;
using ncm::test::checkParseError;

namespace {

QJsonObject userObject()
{
    return {{"userId", 42}, {"nickname", "用户甲"}, {"avatarUrl", "http://p1.music.126.net/avatar.jpg"},
            {"followed", true}, {"followeds", 7}, {"follows", 3}, {"playlistCount", 5}, {"signature", "签名"}, {"vipType", 0}};
}

QJsonObject radioObject()
{
    return {{"id", 7}, {"name", "电台甲"}, {"picUrl", "http://p1.music.126.net/radio.jpg"}, {"desc", "电台简介"},
            {"dj", QJsonObject{{"nickname", "主播甲"}, {"userId", 99}}}, {"programCount", 12}, {"subCount", 34}, {"playCount", 56}, {"categoryId", 3}};
}

QJsonObject rootOf(const QJsonObject &result)
{
    return {{"code", 200}, {"result", result}};
}

} // namespace

class SearchPeopleTest : public QObject {
    Q_OBJECT

private slots:
    void parsesAndValidatesUsers()
    {
        const auto parsed = parseSearchUsers(rootOf({{"userprofiles", QJsonArray{userObject(), QJsonObject{{"userId", 7}, {"nickname", QStringLiteral("用户乙")}}}}}), QStringLiteral("用户"));
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        QVERIFY(parsed.value->query == QStringLiteral("用户") && parsed.value->items.size() == 2);
        const SearchUser &u = parsed.value->items.first();
        QVERIFY(u.id == 42 && u.name == QStringLiteral("用户甲") && u.cover == QStringLiteral("http://p1.music.126.net/avatar.jpg")
                && u.followed && u.fans == 7 && u.follows == 3 && u.playlists == 5 && u.signature == QStringLiteral("签名"));
        QCOMPARE(parsed.value->items.at(1).name, QStringLiteral("用户乙"));

        const QJsonObject nulls{{"userId", 42}, {"nickname", QJsonValue::Null}, {"avatarUrl", QJsonValue::Null},
                                {"followed", QJsonValue::Null}, {"signature", QJsonValue::Null}};
        for (const QJsonObject &item : {QJsonObject{{"userId", 42}}, nulls}) {
            const SearchUser &d = parseSearchUsers(rootOf({{"userprofiles", QJsonArray{item}}})).value->items.first();
            QVERIFY(d.id == 42 && d.name.isEmpty() && d.cover.isEmpty() && !d.followed && d.fans == 0 && d.signature.isEmpty());
        }

        for (const QJsonObject &root : {rootOf({}), QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"result", QJsonValue::Null}},
                                        rootOf({{"userprofiles", QJsonArray{}}}), rootOf({{"userprofiles", QJsonValue::Null}})})
            QVERIFY(parseSearchUsers(root).value->items.isEmpty());

        const QString ep = QStringLiteral("api/cloudsearch/pc");
        checkParseError(parseSearchUsers({{"code", 200}, {"result", QJsonArray{}}}), ep, QStringLiteral("searchUsers.result"), QStringLiteral("expected object"));
        checkParseError(parseSearchUsers(rootOf({{"userprofiles", QJsonObject{}}})), {}, QStringLiteral("searchUsers.result.userprofiles"), QStringLiteral("expected array"));
        checkParseError(parseSearchUsers(rootOf({{"userprofiles", QJsonArray{42}}})), {}, QStringLiteral("searchUsers.result.userprofiles[0]"), QStringLiteral("expected object"));
        QJsonObject badId = userObject(); badId.insert("userId", "42");
        checkParseError(parseSearchUsers(rootOf({{"userprofiles", QJsonArray{badId}}})), {}, QStringLiteral("searchUsers.result.userprofiles[0]"), QStringLiteral("userId: expected number"));
        QJsonObject badBool = userObject(); badBool.insert("followed", "yes");
        checkParseError(parseSearchUsers(rootOf({{"userprofiles", QJsonArray{badBool}}})), {}, QStringLiteral("searchUsers.result.userprofiles[0]"), QStringLiteral("followed: expected boolean"));
    }

    void parsesAndValidatesRadios()
    {
        const auto parsed = parseSearchRadios(rootOf({{"djRadios", QJsonArray{radioObject()}}}), QStringLiteral("电台"));
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        QVERIFY(parsed.value->query == QStringLiteral("电台") && parsed.value->items.size() == 1);
        const SearchRadio &r = parsed.value->items.first();
        QVERIFY(r.id == 7 && r.name == QStringLiteral("电台甲") && r.cover == QStringLiteral("http://p1.music.126.net/radio.jpg")
                && r.description == QStringLiteral("电台简介") && r.host == QStringLiteral("主播甲")
                && r.programCount == 12 && r.subCount == 34 && r.playCount == 56);

        const QJsonObject nulls{{"id", 7}, {"name", QJsonValue::Null}, {"picUrl", QJsonValue::Null},
                                {"desc", QJsonValue::Null}, {"dj", QJsonValue::Null}, {"playCount", QJsonValue::Null}};
        for (const QJsonObject &item : {QJsonObject{{"id", 7}}, nulls}) {
            const SearchRadio &d = parseSearchRadios(rootOf({{"djRadios", QJsonArray{item}}})).value->items.first();
            QVERIFY(d.id == 7 && d.name.isEmpty() && d.cover.isEmpty() && d.description.isEmpty() && d.host.isEmpty() && d.playCount == 0);
        }

        for (const QJsonObject &root : {rootOf({}), QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"result", QJsonValue::Null}},
                                        rootOf({{"djRadios", QJsonArray{}}}), rootOf({{"djRadios", QJsonValue::Null}})})
            QVERIFY(parseSearchRadios(root).value->items.isEmpty());

        checkParseError(parseSearchRadios({{"code", 200}, {"result", false}}), {}, QStringLiteral("searchRadios.result"), QStringLiteral("expected object"));
        checkParseError(parseSearchRadios(rootOf({{"djRadios", 7}})), {}, QStringLiteral("searchRadios.result.djRadios"), QStringLiteral("expected array"));
        checkParseError(parseSearchRadios(rootOf({{"djRadios", QJsonArray{QJsonValue::Null}}})), {}, QStringLiteral("searchRadios.result.djRadios[0]"), QStringLiteral("expected object"));
        QJsonObject badProg = radioObject(); badProg.insert("programCount", "12");
        checkParseError(parseSearchRadios(rootOf({{"djRadios", QJsonArray{badProg}}})), {}, QStringLiteral("searchRadios.result.djRadios[0]"), QStringLiteral("programCount: expected number"));
        checkParseError(parseSearchRadios(rootOf({{"djRadios", QJsonArray{QJsonObject{{"id", 7}, {"dj", "主播"}}}}})), {}, QStringLiteral("searchRadios.result.djRadios[0].dj"), QStringLiteral("expected object"));
        checkParseError(parseSearchRadios(rootOf({{"djRadios", QJsonArray{QJsonObject{{"id", 7}, {"dj", QJsonObject{{"nickname", 9}}}}}}})), {}, QStringLiteral("searchRadios.result.djRadios[0].dj"), QStringLiteral("nickname: expected string"));
    }
};

QTEST_GUILESS_MAIN(SearchPeopleTest)
#include "search_people_test.moc"
