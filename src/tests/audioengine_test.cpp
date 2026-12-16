#include "../audioengine.h"
#include "../ncmclient.h"
#include "test_http.h"

#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <algorithm>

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
};

QTEST_GUILESS_MAIN(AudioEngineTest)
#include "audioengine_test.moc"
