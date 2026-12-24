#include "../audioengine.h"
#include "../ncmclient.h"
#include "test_http.h"

#include <MpvController>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <numbers>

using namespace ncm::test;

namespace {
class ApiServer : public FakeHttpServer {
public:
    QString audioUrl;
    explicit ApiServer(QObject *parent = nullptr) : FakeHttpServer(parent)
    {
        handler = [this](const HttpRequest &, const Responder &r) {
            r(200, compactJson(QJsonObject{{"code", 200}, {"data", QJsonArray{QJsonObject{{"url", audioUrl}, {"expi", 1200}}}}}));
        };
    }
};
} // namespace

class AudioEngineTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    NcmClient *client(const QTemporaryDir &dir)
    {
        qputenv("XDG_DATA_HOME", dir.filePath("data").toUtf8());
        qputenv("XDG_CACHE_HOME", dir.filePath("cache").toUtf8());
        return new NcmClient(this);
    }
    AudioEngine *engine(const QTemporaryDir &dir) { return new AudioEngine(client(dir), this); }

    void makeSilent(const char *name, int seconds, ApiServer &api, NcmClient &c)
    {
        if (seconds > 0) QVERIFY(writeSilentWav(m_dir.filePath(QLatin1String(name)), seconds));
        QVERIFY(api.listen(QHostAddress::LocalHost));
        api.audioUrl = QUrl::fromLocalFile(m_dir.filePath(QLatin1String(name))).toString();
        c.setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(api.serverPort()));
    }

private slots:
    void init()
    {
        qputenv("YUNTING_TEST_AO_NULL", "1");
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
        qputenv("XDG_DATA_HOME", m_dir.filePath("data").toUtf8());
        qputenv("XDG_CACHE_HOME", m_dir.filePath("cache").toUtf8());
        qputenv("YUNTING_KEYCHAIN_SERVICE", "yunting-test");
    }

    void defaultsMatchDesign()
    {
        QTemporaryDir dir; AudioEngine *audio = engine(dir);
        QVERIFY(audio->volume() == 0.7 && !audio->muted() && audio->eqAvailable());
    }

    void volumeIsClampedToUnitRange()
    {
        QTemporaryDir dir; AudioEngine *audio = engine(dir);
        audio->setVolume(1.5); QCOMPARE(audio->volume(), 1.0);
        audio->setVolume(-0.2); QCOMPARE(audio->volume(), 0.0);
        audio->setVolume(0.42); QCOMPARE(audio->volume(), 0.42);
    }

    void settersNotifyOnlyOnChange()
    {
        QTemporaryDir dir; AudioEngine *audio = engine(dir);
        QSignalSpy vol(audio, &AudioEngine::volumeChanged), mut(audio, &AudioEngine::mutedChanged);
        audio->setVolume(0.9); QCOMPARE(vol.count(), 1); audio->setVolume(0.9); QCOMPARE(vol.count(), 1);
        audio->setVolume(1.9); QCOMPARE(vol.count(), 2); QCOMPARE(audio->volume(), 1.0);
        audio->setMuted(true); QCOMPARE(mut.count(), 1); QVERIFY(audio->muted());
        audio->setMuted(true); QCOMPARE(mut.count(), 1); audio->setMuted(false); QCOMPARE(mut.count(), 2); QVERIFY(!audio->muted());
    }

    void equalizerGainsAreClampedAndReset()
    {
        QTemporaryDir dir; AudioEngine *audio = engine(dir);
        QCOMPARE(audio->eqGains().size(), 10);
        QSignalSpy gains(audio, &AudioEngine::eqGainsChanged);
        audio->setEqGain(0, 99); QVERIFY(audio->eqGains().at(0).toDouble() == 12.0 && gains.count() == 1);
        audio->setEqGain(0, 12.0); QCOMPARE(gains.count(), 1);
        audio->setEqGain(10, -3); QCOMPARE(gains.count(), 1);
        audio->resetEq(); QVERIFY(audio->eqGains().at(0).toDouble() == 0.0 && gains.count() == 2);
    }

    void playingAdvancesPositionAndReportsDuration()
    {
        ApiServer api; NcmClient client(nullptr, false); makeSilent("long.wav", 3, api, client);
        AudioEngine audio(&client); QSignalSpy failed(&audio, &AudioEngine::failed);
        audio.setTrack(QVariantMap{{"id", 1.0}, {"dur", 3.0}}); audio.setPlaying(true);
        QVERIFY2(waitUntil([&] { return audio.position() > 0.1; }, 8000), "playback did not start");
        QVERIFY(failed.isEmpty() && audio.duration() > 2.9 && audio.duration() < 3.1);
    }

    void pauseFadesOutBeforeStopping()
    {
        ApiServer api; NcmClient client(nullptr, false); makeSilent("long.wav", 3, api, client);
        AudioEngine audio(&client);
        audio.setTrack(QVariantMap{{"id", 1.0}, {"dur", 3.0}}); audio.setPlaying(true);
        QVERIFY2(waitUntil([&] { return audio.position() > 0.2; }, 8000), "playback did not start");
        audio.setPlaying(false); QVERIFY(!audio.playing());
        const double atPause = audio.position();
        QVERIFY2(waitUntil([&] { return audio.position() > atPause; }, 200), "no fade-out: sound stopped at once");
        QTest::qWait(400); const double stopped = audio.position(); QTest::qWait(300);
        QCOMPARE(audio.position(), stopped);
    }

    void switchingWhilePlayingFadesTheOldTrackOut()
    {
        ApiServer api; NcmClient client(nullptr, false); makeSilent("long.wav", 3, api, client);
        AudioEngine audio(&client); QSignalSpy finished(&audio, &AudioEngine::finished);
        audio.setTrack(QVariantMap{{"id", 1.0}, {"dur", 3.0}}); audio.setPlaying(true);
        QVERIFY2(waitUntil([&] { return audio.position() > 1.0; }, 8000), "playback did not start");
        audio.setTrack(QVariantMap{{"id", 2.0}, {"dur", 5.0}});
        QVERIFY(audio.track().value("id").toDouble() == 2.0 && audio.position() == 0.0);
        QTest::qWait(150);
        QVERIFY(audio.position() == 0.0 && audio.duration() == 5.0);
        QVERIFY2(waitUntil([&] { return audio.position() > 0.1; }, 8000), "new track did not start after the fade");
        QVERIFY(audio.position() < 1.0 && audio.playing() && finished.isEmpty());
    }

    void seekLandsAndEmitsSeeked()
    {
        ApiServer api; NcmClient client(nullptr, false); makeSilent("long.wav", 3, api, client);
        AudioEngine audio(&client); QSignalSpy seeked(&audio, &AudioEngine::seeked), failed(&audio, &AudioEngine::failed);
        audio.setTrack(QVariantMap{{"id", 2.0}, {"dur", 3.0}}); audio.setPlaying(true);
        QVERIFY(waitUntil([&] { return audio.position() > 0.1; }, 8000));
        audio.seek(1.5);
        QCOMPARE(audio.property("position").toDouble(), 1.5);
        QVERIFY(waitUntil([&] { return audio.property("position").toDouble() > 1.6; }, 3000));
        QVERIFY(seeked.count() == 1 && waitUntil([&] { return audio.position() > 1.4 && audio.position() < 2.5; }, 8000) && failed.isEmpty());
    }

    void endOfFileEmitsFinished()
    {
        ApiServer api; NcmClient client(nullptr, false); makeSilent("short.wav", 1, api, client);
        AudioEngine audio(&client); QSignalSpy finished(&audio, &AudioEngine::finished), failed(&audio, &AudioEngine::failed);
        audio.setTrack(QVariantMap{{"id", 3.0}, {"dur", 1.0}}); audio.setPlaying(true);
        QVERIFY2(waitUntil([&] { return finished.count() > 0; }, 8000), "end of file did not emit finished");
        QVERIFY(finished.count() == 1 && !audio.playing() && failed.isEmpty());
    }

    void qualityChangeReloadsCurrentTrack()
    {
        ApiServer api; NcmClient client(nullptr, false); makeSilent("long.wav", 3, api, client);
        AudioEngine audio(&client); QSignalSpy failed(&audio, &AudioEngine::failed);
        audio.setTrack(QVariantMap{{"id", 6.0}, {"dur", 3.0}}); audio.setPlaying(true);
        QVERIFY(waitUntil([&] { return audio.position() > 0.5 && api.requests.size() == 1; }, 8000));
        const double before = audio.position(); double lowest = before;
        connect(&audio, &AudioEngine::positionChanged, this, [&] { lowest = std::min(lowest, audio.position()); });
        audio.setQuality(QStringLiteral("higher")); QCOMPARE(audio.quality(), QStringLiteral("higher"));
        QVERIFY2(waitUntil([&] { return api.requests.size() == 2; }, 8000), "quality change did not refetch the URL");
        QVERIFY2(waitUntil([&] { return audio.position() > before + 0.1; }, 8000), "quality change did not resume playback");
        QVERIFY2(lowest > before - 0.1, qPrintable(QStringLiteral("position fell to %1").arg(lowest)));
        QVERIFY(audio.playing() && failed.isEmpty());
    }

    void missingFileEmitsFailed()
    {
        ApiServer api; NcmClient client(nullptr, false); makeSilent("missing.wav", 0, api, client);
        AudioEngine audio(&client); QSignalSpy failed(&audio, &AudioEngine::failed);
        audio.setTrack(QVariantMap{{"id", 4.0}, {"dur", 3.0}}); audio.setPlaying(true);
        QVERIFY2(waitUntil([&] { return failed.count() > 0; }, 8000), "missing file did not fail");
        QVERIFY(failed.takeFirst().at(0) == "暂时无法播放这首歌" && !audio.playing());
    }

    void boostedEqPreservesSineWave()
    {
        constexpr int rate = 48000;
        constexpr double step = 2 * std::numbers::pi * 1000 / rate;
        QFile input(m_dir.filePath("tone.raw")), output(m_dir.filePath("filtered.raw"));
        QVERIFY(input.open(QIODevice::WriteOnly));
        QDataStream pcm(&input);
        pcm.setByteOrder(QDataStream::LittleEndian);
        for (int i = 0; i < rate; ++i) {
            const auto sample = qint16(24000 * std::sin(i * step));
            pcm << sample << qint16(-sample);
        }
        input.close();

        {
            NcmClient client(nullptr, false);
            AudioEngine audio(&client);
            auto *mpv = audio.findChild<MpvController *>();
            QVERIFY(mpv);
            QCOMPARE(mpv->setProperty("demuxer", "rawaudio"), 0);
            QCOMPARE(mpv->setProperty("demuxer-rawaudio-rate", rate), 0);
            QCOMPARE(mpv->setProperty("ao", "pcm"), 0);
            QCOMPARE(mpv->setProperty("ao-pcm-file", output.fileName()), 0);
            QCOMPARE(mpv->setProperty("ao-pcm-waveheader", false), 0);
            QCOMPARE(mpv->setProperty("audio-format", "float"), 0);
            audio.setLocalFiles([&](qint64) { return input.fileName(); });
            audio.setVolume(1);
            for (int band = 0; band < 10; ++band) audio.setEqGain(band, 12);
            QSignalSpy finished(&audio, &AudioEngine::finished);
            audio.setTrack({{"id", 1.0}});
            audio.setPlaying(true);
            QVERIFY(waitUntil([&] { return !finished.isEmpty(); }));
        }

        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.size(), qint64(rate * 2 * sizeof(float)));
        QDataStream samples(&output);
        samples.setByteOrder(QDataStream::LittleEndian);
        samples.setFloatingPointPrecision(QDataStream::SinglePrecision);
        double sine = 0, cosine = 0, energy = 0;
        for (int i = 0; i < rate; ++i) {
            float left, right;
            samples >> left >> right;
            QVERIFY(std::abs(left) <= 1 && std::abs(right) <= 1);
            if (i < rate / 2) continue;
            sine += left * std::sin(i * step);
            cosine += left * std::cos(i * step);
            energy += left * left;
        }
        // 滤波会改变相位。用正弦和余弦投影检查稳态输出的基频能量，削波会产生谐波。
        const double fundamental = 2 * (sine * sine + cosine * cosine) / (rate / 2);
        QVERIFY(fundamental > 0.99 * energy);
        QVERIFY(energy > 0.4 * (rate / 2));
    }

    void eqChangeDuringPlaybackKeepsPlaying()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("mpv af failed")));
        ApiServer api; NcmClient client(nullptr, false); makeSilent("long.wav", 3, api, client);
        AudioEngine audio(&client); QSignalSpy failed(&audio, &AudioEngine::failed);
        audio.setTrack(QVariantMap{{"id", 5.0}, {"dur", 3.0}}); audio.setPlaying(true);
        QVERIFY(waitUntil([&] { return audio.position() > 0.1; }, 8000));
        const double before = audio.position();
        audio.setEqGain(0, 6); audio.setBassBoost(3); audio.setStereoWidth(1.4); audio.applyEqPreset(QStringLiteral("rock"));
        QVERIFY(audio.playing() && waitUntil([&] { return audio.position() > before + 0.05; }, 8000) && failed.isEmpty());
    }

    void audioOutputsLeaveTheDefaultToTheMenu()
    {
        const QVariantList outputs = AudioEngine::audioOutputsFrom(QVariantList{
            QVariantMap{{"name", "auto"}, {"description", "Autoselect device"}},
            QVariantMap{{"name", "pipewire/alsa_output.usb-headset"}, {"description", "USB Headset"}},
        });
        QVERIFY(outputs.size() == 1 && outputs.first().toMap().value("id") == "pipewire/alsa_output.usb-headset"
                && outputs.first().toMap().value("description") == "USB Headset");
        QTemporaryDir dir; AudioEngine *audio = engine(dir);
        audio->setOutputDevice(QStringLiteral("auto")); QCOMPARE(audio->outputDevice(), QString());
        audio->setOutputDevice(QString()); QCOMPARE(audio->outputDevice(), QString());
    }

    void playUrl301EmitsSessionExpired()
    {
        FakeHttpServer api; QVERIFY(api.listen(QHostAddress::LocalHost));
        api.handler = [](const HttpRequest &, const FakeHttpServer::Responder &r) { r(200, "{\"code\":301}"); };
        NcmClient client(nullptr, false); client.setApiBase(api.baseUrl());
        AudioEngine audio(&client);
        QSignalSpy failed(&audio, &AudioEngine::failed), expired(&audio, &AudioEngine::sessionExpired);
        audio.setTrack(QVariantMap{{"id", 9.0}, {"dur", 3.0}}); audio.setPlaying(true);
        QVERIFY(waitUntil([&] { return failed.count() == 1 && expired.count() == 1; }, 5000));
        QCOMPARE(failed.first().at(0).toString(), QStringLiteral("登录已过期，请重新登录后播放"));
    }

    void vipEmptyUrlRequestsAuthCheck()
    {
        FakeHttpServer api; QVERIFY(api.listen(QHostAddress::LocalHost));
        api.handler = [](const HttpRequest &, const FakeHttpServer::Responder &r) {
            r(200, "{\"code\":200,\"data\":[{\"id\":10,\"code\":-110,\"fee\":1,\"url\":null}]}");
        };
        NcmClient client(nullptr, false); client.setApiBase(api.baseUrl());
        client.replaceAuthCookies({{QStringLiteral("MUSIC_U"), QStringLiteral("token")}});
        AudioEngine audio(&client);
        QSignalSpy failed(&audio, &AudioEngine::failed), check(&audio, &AudioEngine::authCheckNeeded);
        audio.setTrack(QVariantMap{{"id", 10.0}, {"dur", 3.0}}); audio.setPlaying(true);
        QVERIFY(waitUntil([&] { return failed.count() == 1 && check.count() == 1; }, 5000));
        QCOMPARE(failed.first().at(0).toString(), QStringLiteral("暂时无法播放这首歌"));
    }
};

QTEST_GUILESS_MAIN(AudioEngineTest)
#include "audioengine_test.moc"
