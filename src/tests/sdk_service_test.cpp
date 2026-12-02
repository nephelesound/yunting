// Shared SDK transport seam: HTTP errors, business codes, network failures and
// the personal cookie flag. Uses a local TCP server, never the network.
#include "sdk/service.h"

#include "sdk/listen_together.h"

#include "ncmclient.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

using namespace ncm::sdk;

class HttpStub : public QTcpServer {
public:
    int status = 200;
    QByteArray body = "{\"code\":200}";
    QByteArray headers;
    QByteArray requestBody;

    explicit HttpStub(QObject *parent = nullptr) : QTcpServer(parent)
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = nextPendingConnection()) {
                auto *buffer = new QByteArray;
                connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer] {
                    buffer->append(socket->readAll());
                    const qsizetype end = buffer->indexOf("\r\n\r\n");
                    if (end < 0)
                        return;
                    int length = 0;
                    const QByteArray head = buffer->left(end);
                    for (const QByteArray &line : head.split('\n')) {
                        if (line.toLower().startsWith("content-length:"))
                            length = line.mid(15).trimmed().toInt();
                    }
                    if (buffer->mid(end + 4).size() < length)
                        return;
                    headers = head;
                    requestBody = buffer->mid(end + 4, length);
                    buffer->clear();
                    socket->write("HTTP/1.1 " + QByteArray::number(status) + " x\r\n"
                                  "Content-Type: application/json\r\nContent-Length: "
                                  + QByteArray::number(body.size())
                                  + "\r\nConnection: close\r\n\r\n" + body);
                    socket->flush();
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
                connect(socket, &QTcpSocket::disconnected, this, [buffer] { delete buffer; });
            }
        });
    }
};

class SdkServiceTest : public QObject {
    Q_OBJECT

    static bool waitFor(const std::function<bool()> &done, int timeout = 3000)
    {
        QDeadlineTimer deadline(timeout);
        while (!done() && !deadline.hasExpired())
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return done();
    }

    static void call(NcmClient &client, bool personal, std::function<void(Result<QJsonObject>)> done)
    {
        postFormJson(client, nullptr, QStringLiteral("api/test"), {}, std::move(done), personal);
    }

private slots:
    void httpErrorIsApiNotNetwork()
    {
        HttpStub stub;
        QVERIFY(stub.listen(QHostAddress::LocalHost));
        stub.status = 403;
        stub.body = "{\"code\":403,\"message\":\"denied\"}";
        NcmClient client(nullptr, false);
        client.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(stub.serverPort()));

        std::optional<Result<QJsonObject>> result;
        call(client, false, [&](Result<QJsonObject> value) { result = std::move(value); });
        QVERIFY(waitFor([&] { return result.has_value(); }));
        QVERIFY(!result->ok());
        QCOMPARE(result->error.kind, ErrorKind::Api);
        QCOMPARE(result->error.httpStatus, 403);
        QCOMPARE(result->error.code, 403);
    }

    void businessCodeIsApi()
    {
        HttpStub stub;
        QVERIFY(stub.listen(QHostAddress::LocalHost));
        stub.body = "{\"code\":301,\"message\":\"expired\"}";
        NcmClient client(nullptr, false);
        client.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(stub.serverPort()));

        std::optional<Result<QJsonObject>> result;
        call(client, false, [&](Result<QJsonObject> value) { result = std::move(value); });
        QVERIFY(waitFor([&] { return result.has_value(); }));
        QVERIFY(!result->ok());
        QCOMPARE(result->error.kind, ErrorKind::Api);
        QCOMPARE(result->error.code, 301);
    }

    void connectionFailureIsNetwork()
    {
        quint16 port = 0;
        {
            QTcpServer probe;
            QVERIFY(probe.listen(QHostAddress::LocalHost));
            port = probe.serverPort();
        }
        NcmClient client(nullptr, false);
        client.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(port));

        std::optional<Result<QJsonObject>> result;
        call(client, false, [&](Result<QJsonObject> value) { result = std::move(value); });
        QVERIFY(waitFor([&] { return result.has_value(); }, 5000));
        QVERIFY(!result->ok());
        QCOMPARE(result->error.kind, ErrorKind::Network);
    }

    void weapiUsesRelativePathAndPersonalCookie()
    {
        HttpStub stub;
        QVERIFY(stub.listen(QHostAddress::LocalHost));
        NcmClient client(nullptr, false);
        client.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(stub.serverPort()));
        client.adoptCookies(QJsonDocument(QJsonArray{
            QJsonObject{{"MUSIC_U", "session"}, {"__csrf", "csrf"}}}));

        std::optional<Result<QJsonObject>> result;
        postWeapiJson(client, nullptr, QStringLiteral("artist/sublist"), {}, true,
                      [&](Result<QJsonObject> value) { result = std::move(value); });
        QVERIFY(waitFor([&] { return result.has_value(); }));
        QVERIFY(result->ok());
        QVERIFY(stub.headers.contains("POST /weapi/artist/sublist"));
        QVERIFY(stub.headers.contains("MUSIC_U=session"));
    }

    void roomCreateAndJoinUseWindowsIdentity()
    {
        HttpStub stub;
        QVERIFY(stub.listen(QHostAddress::LocalHost));
        stub.body = R"({"code":200,"data":{"joinable":true,"inRoom":true,"roomInfo":{"roomId":"room-42"}}})";
        NcmClient client(nullptr, false);
        client.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(stub.serverPort()));
        client.adoptCookies(QJsonDocument(QJsonArray{QJsonObject{{"MUSIC_U", "session"}}}));

        std::optional<Result<ListenTogetherRoom>> room;
        createRoom(client, nullptr, [&](Result<ListenTogetherRoom> value) { room = std::move(value); });
        QVERIFY(waitFor([&] { return room.has_value(); }));
        QVERIFY(room->ok());
        QVERIFY(stub.headers.startsWith("POST /api/listen/together/room/create "));
        QCOMPARE(stub.requestBody, QByteArray("refer=songplay_more"));
        QVERIFY(stub.headers.contains("MUSIC_U=session; os=pc; appver=3.1.17.204416;"));
        QVERIFY(!stub.headers.contains("os=linux"));

        std::optional<Result<ListenTogetherCheck>> check;
        checkRoom(client, QStringLiteral("room-42"), nullptr,
                  [&](Result<ListenTogetherCheck> value) { check = std::move(value); });
        QVERIFY(waitFor([&] { return check.has_value(); }));
        QVERIFY(check->ok());
        QVERIFY(check->value->joinable);
        QVERIFY(stub.headers.startsWith("POST /api/listen/together/room/check "));
        QCOMPARE(stub.requestBody, QByteArray("roomId=room-42"));
        QVERIFY(stub.headers.contains("MUSIC_U=session; os=pc; appver=3.1.17.204416;"));
        QVERIFY(!stub.headers.contains("os=linux"));

        room.reset();
        acceptRoom(client, QStringLiteral("room-42"), 7, nullptr,
                   [&](Result<ListenTogetherRoom> value) { room = std::move(value); });
        QVERIFY(waitFor([&] { return room.has_value(); }));
        QVERIFY(room->ok());
        QVERIFY(stub.headers.startsWith("POST /api/listen/together/play/invitation/accept "));
        QCOMPARE(stub.requestBody, QByteArray("refer=inbox_invite&roomId=room-42&inviterId=7"));
        QVERIFY(stub.headers.contains("MUSIC_U=session; os=pc; appver=3.1.17.204416;"));
        QVERIFY(!stub.headers.contains("os=linux"));

        std::optional<Result<ListenTogetherStatus>> status;
        fetchStatus(client, nullptr, [&](Result<ListenTogetherStatus> value) { status = std::move(value); });
        QVERIFY(waitFor([&] { return status.has_value(); }));
        QVERIFY(status->ok());
        QVERIFY(stub.headers.startsWith("POST /api/listen/together/status/get "));
        QVERIFY(stub.requestBody.isEmpty());
        QVERIFY(stub.headers.contains("MUSIC_U=session; os=linux; appver=1.2.1.0428;"));
        QVERIFY(!stub.headers.contains("os=pc"));
    }

    void pairInviteSendsDirectMessage()
    {
        HttpStub stub;
        QVERIFY(stub.listen(QHostAddress::LocalHost));
        NcmClient client(nullptr, false);
        client.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(stub.serverPort()));
        client.adoptCookies(QJsonDocument(QJsonArray{
            QJsonObject{{"MUSIC_U", "session"}, {"__csrf", "csrf"}}}));

        std::optional<Result<ListenTogetherResult>> invite;
        sendInviteMessage(client, QStringLiteral("room-42"), 7, nullptr,
                          [&](Result<ListenTogetherResult> value) { invite = std::move(value); });
        QVERIFY(waitFor([&] { return invite.has_value(); }));
        QVERIFY(invite->ok());
        QVERIFY(invite->value->success);
        QVERIFY(stub.headers.startsWith("POST /api/listen/together/invite/message/send "));
        QCOMPARE(stub.requestBody, QByteArray("roomId=room-42&acceptorId=7&csrf_token=csrf"));
        QVERIFY(stub.headers.contains("MUSIC_U=session"));
    }

    void personalFlagControlsCookie()
    {
        HttpStub stub;
        QVERIFY(stub.listen(QHostAddress::LocalHost));
        NcmClient client(nullptr, false);
        client.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(stub.serverPort()));
        client.adoptCookies(QJsonDocument(QJsonArray{
            QJsonObject{{"MUSIC_U", "session"}, {"__csrf", "csrf"}}}));

        std::optional<Result<QJsonObject>> result;
        call(client, true, [&](Result<QJsonObject> value) { result = std::move(value); });
        QVERIFY(waitFor([&] { return result.has_value(); }));
        QVERIFY(result->ok());
        QVERIFY(stub.headers.contains("MUSIC_U=session"));
    }
};

QTEST_GUILESS_MAIN(SdkServiceTest)
#include "sdk_service_test.moc"
