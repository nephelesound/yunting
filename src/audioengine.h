#pragma once
// AudioEngine: libmpv playback boundary for Playback.qml (volume 0-1 -> mpv 0-100, lavfi EQ/bass/width, fades).
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <optional>

class MpvController;
class QVariantAnimation;
class NcmClient;
class QTimer;

class AudioEngine : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap track READ track WRITE setTrack NOTIFY trackChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY playingChanged)
    Q_PROPERTY(double position READ observedPosition NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    Q_PROPERTY(QString quality READ quality WRITE setQuality NOTIFY qualityChanged)
    Q_PROPERTY(QStringList qualities READ qualities CONSTANT)
    Q_PROPERTY(bool eqAvailable READ eqAvailable CONSTANT)
    Q_PROPERTY(QVariantList eqGains READ eqGains NOTIFY eqGainsChanged)
    Q_PROPERTY(double bassBoost READ bassBoost WRITE setBassBoost NOTIFY bassBoostChanged)
    Q_PROPERTY(double stereoWidth READ stereoWidth WRITE setStereoWidth NOTIFY stereoWidthChanged)
    Q_PROPERTY(QString outputDevice READ outputDevice NOTIFY outputDeviceChanged)
    Q_PROPERTY(QString scrobbleMode READ scrobbleMode WRITE setScrobbleMode NOTIFY scrobbleModeChanged)
public:
    explicit AudioEngine(NcmClient *client, QObject *parent = nullptr);
    ~AudioEngine() override;

    QVariantMap track() const { return m_track; }
    bool playing() const { return m_playing; }
    // QML 各处共享同一次 time-pos 通知，避免每个绑定都同步查询 mpv。
    double observedPosition() const { return !m_fileLoaded && m_pendingSeek >= 0 ? m_pendingSeek : m_position; }
    double position() const;
    double duration() const;
    double volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    QString quality() const { return m_quality; }
    static QStringList qualityLevels();
    QStringList qualities() const { return qualityLevels(); }
    bool eqAvailable() const { return true; }
    QVariantList eqGains() const { return m_eqGains; }
    double bassBoost() const { return m_bassBoost; }
    double stereoWidth() const { return m_stereoWidth; }
    void setBassBoost(double db);
    void setStereoWidth(double width);
    QString outputDevice() const { return m_outputDeviceId; }
    QString scrobbleMode() const { return m_scrobbleMode; }
    void setScrobbleMode(const QString &mode);
    void setScrobblingAllowed(bool allowed) { m_scrobblingAllowed = allowed; }
    void setLocalFiles(std::function<QString(qint64)> lookup) { m_localFile = std::move(lookup); }

    void setTrack(const QVariantMap &track);
    void setPlaying(bool playing);
    void setVolume(double volume);
    void setMuted(bool muted);
    void setQuality(const QString &quality);

    Q_INVOKABLE void toggle();
    Q_INVOKABLE void seek(double seconds);
    Q_INVOKABLE void prefetch(double songId);
    Q_INVOKABLE void setEqGain(int band, double db);
    Q_INVOKABLE void resetEq();
    Q_INVOKABLE void applyEqPreset(const QString &preset);
    Q_INVOKABLE QVariantList audioOutputs() const;
    static QVariantList audioOutputsFrom(const QVariant &deviceList);
    Q_INVOKABLE void setOutputDevice(const QString &id);

    void pauseForSleep();
    void recoverAfterSleep();
    int smokeTest(double songId, int seconds);

signals:
    void trackChanged();
    void playingChanged();
    void positionChanged();
    void durationChanged();
    void volumeChanged();
    void mutedChanged();
    void qualityChanged();
    void eqGainsChanged();
    void bassBoostChanged();
    void stereoWidthChanged();
    void outputDeviceChanged();
    void scrobbleModeChanged();
    void seeked();
    void finished();
    void failed(const QString &reason);
    void sessionExpired();
    void authCheckNeeded();
    void scrobbled(const QVariantMap &track);

private:
    void reloadAudioOutput();
    void resolveUrl(double songId);
    void startSource(const QString &url, const QString &level, int bitrate);
    QString effectiveLevel() const;
    void discardEvents();
    void handleProperty(const QString &name, const QVariant &value);
    void onFileLoaded();
    void onEndFile(const QString &reason);
    void seekNow(double target);
    bool seekInFlight() const;
    void setPaused(bool paused);
    void fadeTo(double target, int ms, std::function<void()> done = {});
    void applyVolume();
    void finishSwitch();
    void applyFilters();
    void updateFilter(const char *target, const char *command, double value);
    void notePlaybackStarted();
    void scrobbleStart();
    void scrobbleFinish();
    void scrobbleNcbl(int seconds);
    void sendWeblog(const char *action, int seconds);

    struct CachedUrl { QString url; QString level; int bitrate = 320000; QDateTime expires; };
    QHash<QString, CachedUrl> m_urls;
    QSet<QString> m_urlRequests;

    NcmClient *m_client;
    MpvController *m_controller = nullptr;
    QVariantMap m_track;
    bool m_playing = false, m_failed = false, m_reloadOnPlay = false;
    bool m_urlReady = false, m_fileLoaded = false, m_atEof = false, m_finishedEmitted = false;
    QString m_sourceUrl;
    double m_volume = 0.7;
    bool m_muted = false;
    QString m_quality = QStringLiteral("auto");
    QString m_outputDeviceId;
    QTimer *m_audioDeviceDebounce = nullptr;
    QVariant m_deviceList;
    QString m_playedLevel;
    int m_playedBitrate = 320000;
    bool m_scrobblingAllowed = false;
    std::function<QString(qint64)> m_localFile = [](qint64) { return QString(); };
    QString m_scrobbleMode = QStringLiteral("legacy");
    QString m_scrobbleRoundMode, m_scrobbleAccountToken;
    QVariantList m_eqGains = QVariantList(10, 0.0);
    double m_bassBoost = 0, m_stereoWidth = 1;
    double m_pendingSeek = -1, m_seekTarget = -1;
    QElapsedTimer m_seekClock;
    double m_position = 0, m_duration = 0;
    bool m_scrobbleStarted = false, m_scrobbleFinished = false;
    QElapsedTimer m_trackClock, m_playClock;
    qint64 m_playedMs = 0;
    bool m_playClockRunning = false, m_firstAudioLogged = false;

    QVariantAnimation *m_fadeAnimation = nullptr;
    double m_fade = 1.0;
    std::function<void()> m_afterFade;
    bool m_switching = false;
    struct PendingSource { QString url; QString level; int bitrate = 320000; };
    std::optional<PendingSource> m_pendingSource;
};
