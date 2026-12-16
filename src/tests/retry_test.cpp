#include "../ncmclient.h"
#include "test_http.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

using namespace ncm::test;

class RetryTest : public QObject {
    Q_OBJECT

    class ScriptedApi : public FakeHttpServer {
    public:
        QList<int> script; QByteArray setCookie, location; bool hold = false; QPointer<QTcpSocket> held;
        explicit ScriptedApi(QObject *parent = nullptr) : FakeHttpServer(parent)
        {
            socketHandler = [this](const HttpRequest &, QTcpSocket *sock) {
                if (hold) { held = sock; hold = false; return; }
                const int status = script.isEmpty() ? 200 : script.takeFirst();
                const QByteArray extra = (setCookie.isEmpty() ? QByteArray() : "Set-Cookie: " + setCookie + "\r\n")
                                       + (location.isEmpty() ? QByteArray() : "Location: " + location + "\r\n");
                sendResponse(sock, status, "{\"code\":200}\n", "application/json", extra);
            };
        }
        bool release(const QByteArray &body = R"({"code":200})", const QByteArray &cookie = {})
        {
            if (!held) return false;
            sendResponse(held.data(), 200, body, "application/json", cookie.isEmpty() ? QByteArray() : "Set-Cookie: " + cookie + "\r\n");
            held.clear(); return true;
        }
    };

    struct Outcome { bool ok = false, networkFailure = false; int calls = 0; void record(bool o, bool n) { ++calls; ok = o; networkFailure = n; } };
    QTemporaryDir m_home;

    static quint16 deadPort() { QTcpServer p; const quint16 port = p.listen(QHostAddress::LocalHost) ? p.serverPort() : 1; p.close(); return port; }
    static bool wait(const Outcome &out) { return waitUntil([&] { return out.calls != 0; }, 6000) && out.calls == 1; }

private slots:
    void initTestCase() { QVERIFY(m_home.isValid()); qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent"); qputenv("XDG_DATA_HOME", m_home.path().toUtf8()); }

    void anonymousClientNeverWritesCredentials()
    {
        ScriptedApi api; QVERIFY(api.listen(QHostAddress::LocalHost)); api.setCookie = "__csrf=normal-test-value; Path=/";
        const auto req = [&](NcmClient &c) { c.setApiBase(api.baseUrl()); Outcome o; c.get("api/x", {}, false, [&](const QJsonDocument &, bool ok) { o.record(ok, false); }); QVERIFY(wait(o)); };
        NcmClient anon(nullptr, false); const QString store = anon.fallbackPath(); QFile::remove(store);
        req(anon); QVERIFY(anon.flushCredentials(3000) && !QFile::exists(store));
        NcmClient norm; QTRY_VERIFY(norm.isReady()); req(norm); QVERIFY(norm.flushCredentials(3000) && QFile::exists(store));
    }
    void largePostCompletesOnClientThread()
    {
        ScriptedApi api;
        QVERIFY(api.listen(QHostAddress::LocalHost));
        api.hold = true;
        NcmClient client(nullptr, false);
        client.setApiBase(api.baseUrl());
        Outcome outcome;
        const QString payload(128 * 1024, u'x');
        client.queryWeapi("user/playlist", {}, false, [&](const NcmClient::Response &response) {
            QCOMPARE(QThread::currentThread(), client.thread());
            QCOMPARE(response.doc.object().value("value").toString(), payload);
            outcome.record(response.ok, response.networkFailure);
        });
        QVERIFY(waitUntil([&] { return !api.held.isNull(); }));
        QVERIFY(api.release(compactJson(QJsonObject{{"code", 200}, {"value", payload}})));
        QVERIFY(wait(outcome));
        QVERIFY(outcome.ok && !outcome.networkFailure);
    }

    void lateSetCookieAfterLogoutIsIgnored()
    {
        ScriptedApi api; QVERIFY(api.listen(QHostAddress::LocalHost)); api.hold = true;
        NcmClient c; QTRY_VERIFY(c.isReady()); c.setApiBase(api.baseUrl());
        c.adoptCookies(QJsonDocument(QJsonArray{QJsonObject{{"MUSIC_U", "old"}}})); QVERIFY(c.hasMusicU());
        int cb = 0; c.get("api/x", {}, true, [&](const QJsonDocument &, bool) { ++cb; }); QTRY_VERIFY(api.held != nullptr);
        c.clearAuthCookies(); QVERIFY(!c.hasMusicU() && api.release(R"({"code":200})", "MUSIC_U=late; Path=/"));
        QTRY_COMPARE(cb, 1); QVERIFY(!c.hasMusicU());
    }
    void getRetryPolicy_data()
    {
        QTest::addColumn<QList<int>>("script"); QTest::addColumn<bool>("expectedOk"); QTest::addColumn<qint64>("minMs"); QTest::addColumn<qint64>("maxMs");
        QTest::newRow("5xx-then-200") << QList<int>{503, 200} << true << qint64(450) << qint64(3000);
        QTest::newRow("5xx-exhausted") << QList<int>{503, 502, 504, 500} << false << qint64(3400) << qint64(6000);
        QTest::newRow("4xx-no-retry") << QList<int>{404} << false << qint64(0) << qint64(1000);
    }
    void getRetryPolicy()
    {
        QFETCH(QList<int>, script); QFETCH(bool, expectedOk); QFETCH(qint64, minMs); QFETCH(qint64, maxMs);
        ScriptedApi api; QVERIFY(api.listen(QHostAddress::LocalHost)); api.script = script;
        NcmClient c; c.setApiBase(api.baseUrl()); Outcome o; QElapsedTimer clk; clk.start();
        c.get("api/x", {}, false, [&](const QJsonDocument &d, bool ok) { o.record(ok, false); QCOMPARE(d.object().value("code").toInt(), 200); });
        QVERIFY(wait(o) && o.ok == expectedOk && !o.networkFailure && api.script.isEmpty() && clk.elapsed() >= minMs && clk.elapsed() < maxMs);
    }
    void shortLinkResolvesToItsTargetWithoutFollowing()
    {
        ScriptedApi api; QVERIFY(api.listen(QHostAddress::LocalHost)); api.script = {302, 500, 200}; api.location = "/song?id=186001";
        NcmClient c; QUrl target; bool done = false;
        c.resolveRedirect(QUrl(api.baseUrl() + "xLb2c3"), [&](const QUrl &t) { target = t; done = true; });
        QTRY_VERIFY(done && target == QUrl(api.baseUrl() + "song?id=186001") && api.script.size() == 2);
        api.location.clear(); done = false;
        c.resolveRedirect(QUrl(api.baseUrl() + "gone"), [&](const QUrl &t) { target = t; done = true; });
        QTRY_VERIFY(done && target.isEmpty() && api.script.size() == 1);
    }
    void refusedConnectionExhaustsRetriesAsNetworkFailure()
    {
        NcmClient c; c.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(deadPort())); Outcome o; QElapsedTimer clk; clk.start();
        c.get("api/x", {}, false, [&](const QJsonDocument &, bool ok) { o.record(ok, o.networkFailure); });
        connect(&c, &NcmClient::requestFinished, [&](bool, bool net) { o.networkFailure = net; });
        QVERIFY(wait(o) && !o.ok && o.networkFailure && clk.elapsed() >= 3400 && clk.elapsed() < 6000);
    }
    void weapiReadRetriesButWriteDoesNot()
    {
        ScriptedApi api; QVERIFY(api.listen(QHostAddress::LocalHost)); api.script = {503, 200};
        NcmClient c; c.setApiBase(api.baseUrl()); Outcome r, w;
        c.queryWeapi("song/enhance/player/url/v1", {}, false, [&](const QJsonDocument &, bool ok) { r.record(ok, false); });
        QVERIFY(wait(r) && r.ok && api.script.isEmpty());
        api.script = {503, 200};
        c.postWeapi("song/like", {}, false, [&](const QJsonDocument &, bool ok) { w.record(ok, false); });
        QVERIFY(wait(w) && !w.ok && api.script.size() == 1);
    }
    void weapiReadRetriesRefusedConnection()
    {
        NcmClient c; c.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(deadPort())); Outcome o; int fin = 0; QElapsedTimer clk; clk.start();
        connect(&c, &NcmClient::requestFinished, [&](bool, bool net) { ++fin; o.networkFailure = net; });
        c.queryWeapi("song/enhance/player/url/v1", {}, false, [&](const QJsonDocument &, bool ok) { o.record(ok, o.networkFailure); });
        QVERIFY(wait(o) && !o.ok && o.networkFailure && fin == 1 && clk.elapsed() >= 3400);
    }
};

QTEST_GUILESS_MAIN(RetryTest)
#include "retry_test.moc"
