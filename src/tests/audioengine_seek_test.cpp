#include "../audioengine.h"
#include "../ncmclient.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace ncm::test;

namespace {
QByteArray urlResponse(const QString &url) { return compactJson(QJsonObject{{"code", 200}, {"data", QJsonArray{QJsonObject{{"url", url}, {"expi", 1200}}}}}); }
} // namespace

class AudioEngineSeekTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;

    struct Rig {
        FakeHttpServer server; NcmClient client; AudioEngine audio; QByteArray wav = silentWav(3); int urlRequests = 0, audioRequests = 0;
        explicit Rig(std::function<QByteArray(int reqNum)> pickUrl = {}, std::function<void(const HttpRequest &, QTcpSocket *, const Rig &)> onAudio = {})
            : client(nullptr, false), audio(&client)
        {
            QVERIFY(server.listen(QHostAddress::LocalHost));
            server.socketHandler = [this, pickUrl, onAudio](const HttpRequest &req, QTcpSocket *sock) {
                if (req.path.startsWith("/weapi/song/enhance/player/url") || req.path.startsWith("/api/song/enhance/player/url")) {
                    ++urlRequests; FakeHttpServer::sendResponse(sock, 200, pickUrl ? pickUrl(urlRequests) : urlResponse(server.baseUrl() + QStringLiteral("audio.wav")));
                } else {
                    ++audioRequests;
                    if (onAudio) onAudio(req, sock, *this); else FakeHttpServer::sendResponse(sock, 200, wav, "audio/wav");
                }
            };
            client.setApiBase(server.baseUrl());
        }
    };

private slots:
    void init()
    {
        qputenv("YUNTING_TEST_AO_NULL", "1"); qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
        qputenv("XDG_DATA_HOME", m_dir.filePath("data").toUtf8()); qputenv("XDG_CACHE_HOME", m_dir.filePath("cache").toUtf8());
        qputenv("YUNTING_KEYCHAIN_SERVICE", "yunting-test");
    }
    void pendingSeekDoesNotLeakToNextTrack()
    {
        Rig r; QSignalSpy failed(&r.audio, &AudioEngine::failed);
        r.audio.setTrack({{"id", 1.0}, {"dur", 3.0}}); r.audio.seek(1.0);
        r.audio.setTrack({{"id", 2.0}, {"dur", 3.0}}); r.audio.setPlaying(true);
        waitUntil([&] { return r.audio.position() > 0.05 || !failed.isEmpty(); }, 8000);
        QVERIFY2(failed.isEmpty(), "playback failed"); QVERIFY(r.audio.position() > 0.05 && r.audio.position() < 0.6);
    }
    void prefetchCachesNextUrlWithoutStartingIt()
    {
        Rig r; r.audio.setTrack({{"id", 1.0}, {"dur", 3.0}}); QVERIFY(waitUntil([&] { return r.urlRequests >= 1; }));
        r.audio.prefetch(2.0); QVERIFY(waitUntil([&] { return r.urlRequests >= 2; }) && r.audio.track().value("id").toDouble() == 1.0 && r.audio.position() == 0.0);
        r.audio.setTrack({{"id", 2.0}, {"dur", 3.0}}); r.audio.setPlaying(true); QVERIFY(waitUntil([&] { return r.audio.position() > 0.05; }) && r.urlRequests == 2);
    }
    void playAfterFailureFetchesAFreshUrl()
    {
        Rig r([&](int n) { return urlResponse(r.server.baseUrl() + (n == 1 ? QStringLiteral("broken.wav") : QStringLiteral("audio.wav"))); },
              [](const HttpRequest &req, QTcpSocket *sock, const Rig &rig) { FakeHttpServer::sendResponse(sock, 200, req.path.startsWith("/broken.wav") ? QByteArray("not audio") : rig.wav, "audio/wav"); });
        QSignalSpy failed(&r.audio, &AudioEngine::failed);
        r.audio.setTrack({{"id", 1.0}, {"dur", 3.0}}); r.audio.setPlaying(true);
        QVERIFY(waitUntil([&] { return !failed.isEmpty(); }, 8000) && !r.audio.playing());
        r.audio.setPlaying(true); QVERIFY(waitUntil([&] { return r.audio.position() > 0.05; }, 8000) && r.urlRequests == 2 && failed.count() == 1);
    }
    void retryAfterFailureKeepsThePosition()
    {
        Rig r([&](int n) { return urlResponse(r.server.baseUrl() + (n == 2 ? QStringLiteral("broken.wav") : QStringLiteral("audio.wav"))); },
              [](const HttpRequest &req, QTcpSocket *sock, const Rig &rig) { FakeHttpServer::sendResponse(sock, 200, req.path.startsWith("/broken.wav") ? QByteArray("not audio") : rig.wav, "audio/wav"); });
        QSignalSpy failed(&r.audio, &AudioEngine::failed);
        r.audio.setTrack({{"id", 1.0}, {"dur", 3.0}}); r.audio.setPlaying(true); QVERIFY(waitUntil([&] { return r.audio.position() > 1.0; }, 8000));
        r.audio.setQuality(QStringLiteral("lossless")); QVERIFY(waitUntil([&] { return !failed.isEmpty(); }, 8000));
        const double at = r.audio.position(); QVERIFY(at > 0.9);
        r.audio.setPlaying(true); QVERIFY(waitUntil([&] { return r.urlRequests == 3 && r.audio.position() > 0.05; }, 8000));
        const double resumedAt = r.audio.position(); QVERIFY(resumedAt > at - 0.3 && waitUntil([&] { return r.audio.position() > resumedAt + 0.1; }, 8000));
    }
    void failedQualitySwitchKeepsTheOldFile()
    {
        const QByteArray emptyJson = compactJson(QJsonObject{{"code", 200}, {"data", QJsonArray{QJsonObject{{"url", QJsonValue::Null}}}}});
        Rig r([&](int n) { return n == 2 ? emptyJson : urlResponse(r.server.baseUrl() + QStringLiteral("audio.wav")); });
        QSignalSpy failed(&r.audio, &AudioEngine::failed), finished(&r.audio, &AudioEngine::finished);
        r.audio.setTrack({{"id", 1.0}, {"dur", 3.0}}); r.audio.setPlaying(true); QVERIFY(waitUntil([&] { return r.audio.position() > 0.5; }, 8000));
        r.audio.setQuality(QStringLiteral("lossless")); QVERIFY(waitUntil([&] { return !failed.isEmpty(); }, 8000));
        const double at = r.audio.position(); r.audio.setPlaying(true);
        QVERIFY(waitUntil([&] { return r.audio.position() > at + 0.2; }, 8000) && r.urlRequests == 2 && waitUntil([&] { return !finished.isEmpty(); }, 8000));
        r.audio.setPlaying(true);
        QVERIFY(waitUntil([&] { return r.audio.position() < 0.05; }, 8000) && waitUntil([&] { return r.audio.position() > 0.05; }, 8000) && r.audio.position() < 0.5 && r.urlRequests == 3);
    }
    void sleepPausesAndWakeReloadsFromThePosition_data() { QTest::addColumn<bool>("logind"); QTest::newRow("logind") << true; QTest::newRow("clock only") << false; }
    void sleepPausesAndWakeReloadsFromThePosition()
    {
        Rig r; r.audio.setTrack({{"id", 1.0}, {"dur", 3.0}}); r.audio.setPlaying(true); QVERIFY(waitUntil([&] { return r.audio.position() > 0.8; }, 8000));
        QFETCH(bool, logind); if (logind) { r.audio.pauseForSleep(); QCOMPARE(r.audio.playing(), false); }
        const int before = r.audioRequests; r.audio.recoverAfterSleep(); QCOMPARE(r.audio.playing(), false);
        const double at = r.audio.position(); QTest::qWait(500); QVERIFY(r.audio.position() - at < 0.1);
        r.audio.setPlaying(true); QVERIFY(waitUntil([&] { return r.audioRequests > before && r.audio.position() > 0.05; }, 8000));
        const double resumedAt = r.audio.position(); QVERIFY(resumedAt > at - 0.3 && waitUntil([&] { return r.audio.position() > resumedAt + 0.1; }, 8000));
    }
};

QTEST_GUILESS_MAIN(AudioEngineSeekTest)
#include "audioengine_seek_test.moc"
