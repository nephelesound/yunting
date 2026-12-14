#include "sdk/service.h"
#include "sdk/listen_together.h"
#include "test_http.h"
#include "ncmclient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;
using namespace ncm::test;

class SdkServiceTest : public QObject {
    Q_OBJECT

    static Result<QJsonObject> callSync(NcmClient &c, bool personal)
    {
        std::optional<Result<QJsonObject>> res;
        postFormJson(c, nullptr, QStringLiteral("api/test"), {}, [&](Result<QJsonObject> v) { res = std::move(v); }, personal);
        QTest::qWait(1); waitUntil([&] { return res.has_value(); }, 5000); return *res;
    }

private slots:
    void httpErrorBusinessCodeAndPersonalCookie()
    {
        FakeHttpServer stub; QVERIFY(stub.listen(QHostAddress::LocalHost));
        NcmClient client(nullptr, false); client.setApiBase(stub.baseUrl());
        client.adoptCookies(QJsonDocument(QJsonArray{QJsonObject{{"MUSIC_U", "session"}, {"__csrf", "csrf"}}}));

        stub.handler = [](const HttpRequest &, const FakeHttpServer::Responder &r) { r(403, R"({"code":403,"message":"denied"})"); };
        const auto httpErr = callSync(client, false);
        QVERIFY(!httpErr.ok() && httpErr.error.kind == ErrorKind::Api && httpErr.error.httpStatus == 403 && httpErr.error.code == 403);

        stub.handler = [](const HttpRequest &, const FakeHttpServer::Responder &r) { r(200, R"({"code":301,"message":"expired"})"); };
        const auto bizErr = callSync(client, false);
        QVERIFY(!bizErr.ok() && bizErr.error.kind == ErrorKind::Api && bizErr.error.code == 301);

        stub.handler = [](const HttpRequest &, const FakeHttpServer::Responder &r) { r(200, R"({"code":200})"); };
        const auto pers = callSync(client, true);
        QVERIFY(pers.ok() && stub.requests.last().headers.contains("MUSIC_U=session"));

        std::optional<Result<QJsonObject>> weapiRes;
        postWeapiJson(client, nullptr, QStringLiteral("artist/sublist"), {}, true, [&](Result<QJsonObject> v) { weapiRes = std::move(v); });
        QVERIFY(waitUntil([&] { return weapiRes.has_value(); }, 3000) && weapiRes->ok()
                && stub.requests.last().headers.contains("POST /weapi/artist/sublist") && stub.requests.last().headers.contains("MUSIC_U=session"));
    }

    void connectionFailureIsNetwork()
    {
        quint16 port = 0; { QTcpServer probe; QVERIFY(probe.listen(QHostAddress::LocalHost)); port = probe.serverPort(); }
        NcmClient client(nullptr, false); client.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(port));
        const auto res = callSync(client, false);
        QVERIFY(!res.ok() && res.error.kind == ErrorKind::Network);
    }

    void roomCreateAndJoinUseWindowsIdentity()
    {
        FakeHttpServer stub; QVERIFY(stub.listen(QHostAddress::LocalHost));
        stub.handler = [](const HttpRequest &, const FakeHttpServer::Responder &r) {
            r(200, R"({"code":200,"data":{"joinable":true,"inRoom":true,"roomInfo":{"roomId":"room-42"}}})");
        };
        NcmClient client(nullptr, false); client.setApiBase(stub.baseUrl());
        client.adoptCookies(QJsonDocument(QJsonArray{QJsonObject{{"MUSIC_U", "session"}}}));

        const auto reqCheck = [&](const char *start, const char *body, const char *has, const char *lacks = nullptr) {
            const auto &r = stub.requests.last();
            QVERIFY(r.headers.startsWith(start) && r.body == QByteArray(body) && r.headers.contains(has) && (!lacks || !r.headers.contains(lacks)));
        };

        std::optional<Result<ListenTogetherRoom>> room;
        createRoom(client, nullptr, [&](Result<ListenTogetherRoom> v) { room = std::move(v); });
        QVERIFY(waitUntil([&] { return room.has_value(); }, 3000) && room->ok());
        reqCheck("POST /api/listen/together/room/create ", "refer=songplay_more", "MUSIC_U=session; os=pc; appver=3.1.17.204416;", "os=linux");

        std::optional<Result<ListenTogetherCheck>> check;
        checkRoom(client, QStringLiteral("room-42"), nullptr, [&](Result<ListenTogetherCheck> v) { check = std::move(v); });
        QVERIFY(waitUntil([&] { return check.has_value(); }, 3000) && check->ok() && check->value->joinable);
        reqCheck("POST /api/listen/together/room/check ", "roomId=room-42", "MUSIC_U=session; os=pc; appver=3.1.17.204416;");

        room.reset();
        acceptRoom(client, QStringLiteral("room-42"), 7, nullptr, [&](Result<ListenTogetherRoom> v) { room = std::move(v); });
        QVERIFY(waitUntil([&] { return room.has_value(); }, 3000) && room->ok());
        reqCheck("POST /api/listen/together/play/invitation/accept ", "refer=inbox_invite&roomId=room-42&inviterId=7", "MUSIC_U=session; os=pc; appver=3.1.17.204416;");

        std::optional<Result<ListenTogetherStatus>> status;
        fetchStatus(client, nullptr, [&](Result<ListenTogetherStatus> v) { status = std::move(v); });
        QVERIFY(waitUntil([&] { return status.has_value(); }, 3000) && status->ok());
        reqCheck("POST /api/listen/together/status/get ", "", "MUSIC_U=session; os=linux; appver=1.2.1.0428;", "os=pc");

        client.adoptCookies(QJsonDocument(QJsonArray{QJsonObject{{"MUSIC_U", "session"}, {"__csrf", "csrf"}}}));
        std::optional<Result<ListenTogetherResult>> invite;
        sendInviteMessage(client, QStringLiteral("room-42"), 7, nullptr, [&](Result<ListenTogetherResult> v) { invite = std::move(v); });
        QVERIFY(waitUntil([&] { return invite.has_value(); }, 3000) && invite->ok() && invite->value->success);
        reqCheck("POST /api/listen/together/invite/message/send ", "roomId=room-42&acceptorId=7&csrf_token=csrf", "MUSIC_U=session");
    }
};

QTEST_GUILESS_MAIN(SdkServiceTest)
#include "sdk_service_test.moc"
