#pragma once
// ListenTogether: QML bridge for shared room state, playlist sync, and monotonic playback commands.
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <optional>

class AudioEngine;
class NcmClient;
class Store;
class QTimer;

namespace ncm::sdk {
struct Error;
struct ListenTogetherCommand;
enum class ListenTogetherCommandKind;
struct ListenTogetherPlaylist;
struct ListenTogetherRoom;
struct ListenTogetherSync;
}

class ListenTogether : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool inRoom READ inRoom NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool host READ host NOTIFY stateChanged)
    Q_PROPERTY(bool remoteApplying READ remoteApplying NOTIFY remoteApplyingChanged)
    Q_PROPERTY(QString roomId READ roomId NOTIFY stateChanged)
    Q_PROPERTY(double inviterId READ inviterId NOTIFY stateChanged)
    Q_PROPERTY(double creatorId READ creatorId NOTIFY stateChanged)
    Q_PROPERTY(QVariantList users READ users NOTIFY usersChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList trackIds READ trackIds NOTIFY tracksChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString shareUrl READ shareUrl NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap statistics READ statistics NOTIFY statisticsChanged)
    Q_PROPERTY(QVariantList unplayableIds READ unplayableIds NOTIFY unplayableChanged)
public:
    explicit ListenTogether(NcmClient *client, Store *store, AudioEngine *audio, QObject *parent = nullptr);

    bool inRoom() const { return m_inRoom; }
    bool busy() const { return m_busy; }
    bool host() const { return m_host; }
    bool remoteApplying() const { return m_remoteApplying; }
    QString roomId() const { return m_roomId; }
    double inviterId() const { return static_cast<double>(m_inviterId); }
    double creatorId() const { return static_cast<double>(m_creatorId); }
    QVariantList users() const { return m_users; }
    QVariantList tracks() const { return m_tracks; }
    QVariantList trackIds() const { return m_trackIds; }
    QString error() const { return m_error; }
    QString shareUrl() const { return m_shareUrl; }
    QVariantMap statistics() const { return m_statistics; }
    QVariantList unplayableIds() const { return m_unplayableIds; }

    Q_INVOKABLE void createRoom();
    Q_INVOKABLE void joinRoom(const QString &roomRef, const QString &inviterId = {});
    Q_INVOKABLE void leaveRoom();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void syncQueue(const QVariantList &songIds);
    Q_INVOKABLE void inviteUser(double userId);
    Q_INVOKABLE void setRemoteApplying(bool applying);

signals:
    void stateChanged();
    void busyChanged();
    void usersChanged();
    void tracksChanged();
    void remoteApplyingChanged();
    void errorChanged();
    void leftRoom();
    void userInvited(double userId);
    void statisticsChanged();
    void unplayableChanged();
    void commandReceived(QString kind, double songId, double progressMs, bool playing);

private:
    void setBusy(bool busy);
    void setError(const QString &error);
    void clearError();
    bool ensureLogin();
    void updateIdentity();
    void updateShareUrl();
    QString buildShareUrl() const;
    void adoptRoom(const ncm::sdk::ListenTogetherRoom &room, qint64 inviterId);
    void clearRoom(bool emitLeft);
    void resetSyncFields();
    void startTimers();
    void stopTimers();
    void refreshStatus();
    QJsonObject playlistParam(const QList<qint64> &ids, qint64 seq) const;
    void fetchSyncPlaylist();
    void sendHeartbeat();
    void applySync(const ncm::sdk::ListenTogetherSync &sync);
    void applyPlaylist(const ncm::sdk::ListenTogetherPlaylist &playlist);
    void applyCommand(const ncm::sdk::ListenTogetherCommand &command);
    ncm::sdk::ListenTogetherCommandKind remoteKind(const ncm::sdk::ListenTogetherCommand &command) const;
    void emitCommand(const ncm::sdk::ListenTogetherCommand &command, ncm::sdk::ListenTogetherCommandKind kind);
    bool expireIfGone(const ncm::sdk::Error &error);
    qint64 otherUid() const;
    void refreshStatistics();
    void refreshPrivileges();
    void updateQueue(const QList<qint64> &ids);
    void fetchSongDetails(const QList<qint64> &ids,
                          std::function<void(bool, const QHash<qint64, QVariantMap> &)> callback);
    void onAudioTrackChanged();
    void onAudioSeeked();
    void queueLocalPlaybackReport(std::optional<qint64> formerSongId = std::nullopt);
    void flushLocalPlaybackReport();
    void reportLocalCommand(const QString &type, qint64 formerSongId, qint64 targetSongId, qint64 progressMs, bool playing);
    bool canReport() const;
    bool queueContains(qint64 songId) const;
    bool tracksContain(qint64 songId) const;
    qint64 currentSongId() const;
    qint64 audioProgressMs() const;
    bool parseJoinTarget(const QString &roomRef, const QString &inviterId,
                         QString *roomId, qint64 *parsedInviterId, QString *error) const;
    bool queueComplete(const QList<qint64> &ids) const;

    NcmClient *m_client;
    Store *m_store;
    AudioEngine *m_audio;
    QTimer *m_syncTimer = nullptr, *m_statusTimer = nullptr, *m_heartbeatTimer = nullptr;
    QTimer *m_remoteTimer = nullptr, *m_localPlaybackTimer = nullptr;
    std::optional<qint64> m_localPlaybackFormerSongId;

    bool m_inRoom = false, m_busy = false, m_host = false, m_remoteApplying = false;
    QString m_roomId, m_error, m_shareUrl, m_privilegeKey, m_playMode;
    qint64 m_inviterId = 0, m_creatorId = 0, m_statisticsUid = 0, m_myUid = 0;
    QVariantList m_users, m_tracks, m_trackIds, m_unplayableIds;
    QVariantMap m_statistics;
    quint64 m_generation = 0, m_actionGeneration = 0, m_queueGeneration = 0, m_syncRequestSeq = 0;
    bool m_syncInFlight = false, m_statusInFlight = false, m_heartbeatInFlight = false;
    qint64 m_lastServerSeq = 0, m_lastPlaybackSeq = 0;
    qint64 m_lastRemoteTargetId = 0, m_lastRemoteTargetMs = 0;
    bool m_lastRemoteWasRelative = false;
    qint64 m_playlistVersion = 0, m_clientSeq = 0, m_lastSongId = 0, m_lastQueueRetryMs = 0;
    QHash<qint64, qint64> m_versions;
};
