#include "listentogether.h"

#include "audioengine.h"
#include "json_util.h"
#include "ncmclient.h"
#include "sdk/listen_together.h"
#include "sdk/track.h"
#include "sdk/track_service.h"
#include "store.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <cstdlib>
#include <utility>

namespace {
Q_LOGGING_CATEGORY(lcListen, "yunting.listen")
namespace sdk = ncm::sdk;
using CommandKind = sdk::ListenTogetherCommandKind;
constexpr int SyncPollMs = 1000, StatusPollMs = 5000, HeartbeatPollMs = 5000, RemoteApplyHoldMs = 250;

QString apiErrorText(const sdk::Error &e, const QString &fallback)
{
    switch (e.kind) {
    case sdk::ErrorKind::Network: return QStringLiteral("网络不可用，请稍后再试");
    case sdk::ErrorKind::Api: return e.message.isEmpty() ? fallback : e.message;
    case sdk::ErrorKind::Parse: return QStringLiteral("服务返回异常，请稍后再试");
    case sdk::ErrorKind::InvalidRequest: return fallback;
    }
    return fallback;
}

qint64 variantId(const QVariant &v) { bool ok = false; const qint64 id = v.toLongLong(&ok); return ok ? id : qRound64(v.toDouble()); }

QList<qint64> positiveIds(const QVariantList &values)
{
    QList<qint64> ids; ids.reserve(values.size());
    for (const QVariant &v : values) if (const qint64 id = variantId(v); id > 0) ids.append(id);
    return ids;
}

QString resultError(const sdk::Result<sdk::ListenTogetherResult> &r, const QString &fallback)
{
    return !r ? apiErrorText(r.error, fallback) : (r.value->message.isEmpty() ? fallback : r.value->message);
}

QHash<qint64, QVariantMap> indexTracks(const QVariantList &tracks)
{
    QHash<qint64, QVariantMap> known; known.reserve(tracks.size());
    for (const QVariant &v : tracks)
        if (const QVariantMap t = v.toMap(); variantId(t.value(QStringLiteral("id"))) > 0) known.insert(variantId(t.value(QStringLiteral("id"))), t);
    return known;
}

QJsonArray versionsArray(const QHash<qint64, qint64> &versions)
{
    QJsonArray out;
    for (auto it = versions.cbegin(); it != versions.cend(); ++it)
        out.append(QJsonObject{{QStringLiteral("userId"), double(it.key())}, {QStringLiteral("version"), double(it.value())}});
    return out;
}

QVariantList variantIds(const QList<qint64> &ids) { QVariantList v; v.reserve(ids.size()); for (qint64 id : ids) v.append(double(id)); return v; }

bool sameIds(const QVariantList &current, const QList<qint64> &wanted)
{
    if (current.size() != wanted.size()) return false;
    for (qsizetype i = 0; i < wanted.size(); ++i) if (variantId(current.at(i)) != wanted.at(i)) return false;
    return true;
}

QVariantList roomUsers(const QList<sdk::ListenTogetherUser> &users)
{
    QVariantList out; out.reserve(users.size());
    for (const sdk::ListenTogetherUser &u : users)
        out.append(QVariantMap{{"userId", double(u.userId)}, {"name", u.nickname}, {"avatar", u.avatar},
                               {"avatarPendant", u.pendant}, {"identityIcon", u.identityIcon},
                               {"identity", u.identity}, {"vipLevel", u.vipLevel}});
    return out;
}

QString playbackKind(CommandKind kind)
{
    switch (kind) {
    case CommandKind::Progress: return QStringLiteral("progress");
    case CommandKind::Play: return QStringLiteral("play");
    case CommandKind::Pause: return QStringLiteral("pause");
    default: return QStringLiteral("goto");
    }
}
} // namespace

ListenTogether::ListenTogether(NcmClient *client, Store *store, AudioEngine *audio, QObject *parent)
    : QObject(parent), m_client(client), m_store(store), m_audio(audio)
{
    const auto makeTimer = [this](int ms, bool singleShot, auto slot) {
        auto *t = new QTimer(this);
        if (ms > 0) t->setInterval(ms);
        t->setSingleShot(singleShot);
        connect(t, &QTimer::timeout, this, slot);
        return t;
    };
    m_syncTimer = makeTimer(SyncPollMs, false, &ListenTogether::fetchSyncPlaylist);
    m_statusTimer = makeTimer(StatusPollMs, false, &ListenTogether::refreshStatus);
    m_heartbeatTimer = makeTimer(HeartbeatPollMs, false, &ListenTogether::sendHeartbeat);
    m_localPlaybackTimer = makeTimer(0, true, &ListenTogether::flushLocalPlaybackReport);
    m_remoteTimer = makeTimer(RemoteApplyHoldMs, true, [this] { if (std::exchange(m_remoteApplying, false)) emit remoteApplyingChanged(); });
    m_lastSongId = currentSongId();
    updateIdentity();

    connect(m_audio, &AudioEngine::trackChanged, this, &ListenTogether::onAudioTrackChanged);
    connect(m_audio, &AudioEngine::playingChanged, this, [this] { queueLocalPlaybackReport(); });
    const auto dropGuestStop = [this] { if (m_inRoom && !m_host && !m_localPlaybackFormerSongId) m_localPlaybackTimer->stop(); };
    connect(m_audio, &AudioEngine::finished, this, dropGuestStop);
    connect(m_audio, &AudioEngine::failed, this, dropGuestStop);
    connect(m_audio, &AudioEngine::seeked, this, &ListenTogether::onAudioSeeked);
    connect(m_store, &Store::loggedOut, this, [this] { ++m_actionGeneration; setBusy(false); clearRoom(true); updateIdentity(); });
    connect(m_store, &Store::personalChanged, this, &ListenTogether::updateIdentity);
    connect(m_store, &Store::dataChanged, this, &ListenTogether::updateIdentity);
    connect(m_client, &NcmClient::ready, this, [this] { if (m_client->hasMusicU()) refresh(); });
    if (m_client->isReady() && m_client->hasMusicU()) QTimer::singleShot(0, this, &ListenTogether::refresh);
}

void ListenTogether::setBusy(bool busy) { if (m_busy != busy) { m_busy = busy; emit busyChanged(); } }
void ListenTogether::setError(const QString &error) { if (m_error != error) { m_error = error; emit errorChanged(); } }
void ListenTogether::clearError() { setError({}); }

bool ListenTogether::ensureLogin()
{
    updateIdentity();
    if (!m_client->hasMusicU() || m_store->accountUid() <= 0) { setError(QStringLiteral("请先登录")); return false; }
    return true;
}

void ListenTogether::updateIdentity()
{
    const double rawUid = m_store->accountUid();
    const qint64 uid = rawUid > 0 ? qint64(rawUid) : 0;
    if (uid == m_myUid) return;
    m_myUid = uid;
    const bool wasHost = m_host; const qint64 oldInviter = m_inviterId;
    m_host = m_inRoom && m_creatorId > 0 && m_creatorId == m_myUid;
    if (m_inRoom && m_inviterId <= 0) m_inviterId = m_creatorId > 0 ? m_creatorId : m_myUid;
    const QString share = buildShareUrl();
    if (wasHost != m_host || oldInviter != m_inviterId || std::exchange(m_shareUrl, share) != share) emit stateChanged();
}

QString ListenTogether::buildShareUrl() const
{
    if (!m_inRoom || m_roomId.isEmpty()) return {};
    const qint64 songId = std::max<qint64>(0, currentSongId() > 0 ? currentSongId() : m_lastSongId);
    const qint64 inviter = m_inviterId > 0 ? m_inviterId : (m_creatorId > 0 ? m_creatorId : m_myUid);
    return QStringLiteral("https://st.music.163.com/listen-together/share/?songId=%1&roomId=%2&inviterId=%3").arg(songId).arg(m_roomId).arg(std::max<qint64>(0, inviter));
}

void ListenTogether::updateShareUrl() { if (const QString share = buildShareUrl(); share != m_shareUrl) { m_shareUrl = share; emit stateChanged(); } }

void ListenTogether::adoptRoom(const sdk::ListenTogetherRoom &room, qint64 inviterId)
{
    if (room.roomId.isEmpty()) return;
    updateIdentity();
    const bool roomChanged = !m_inRoom || m_roomId != room.roomId, oldHost = m_host;
    const qint64 oldCreator = m_creatorId, oldInviter = m_inviterId;
    bool tracksCleared = false;
    if (roomChanged) {
        ++m_generation; ++m_queueGeneration;
        stopTimers(); resetSyncFields();
        if (!m_statistics.isEmpty()) { m_statistics.clear(); emit statisticsChanged(); }
        if (!m_unplayableIds.isEmpty()) { m_unplayableIds.clear(); emit unplayableChanged(); }
        m_remoteTimer->stop();
        if (std::exchange(m_remoteApplying, false)) emit remoteApplyingChanged();
        tracksCleared = !m_tracks.isEmpty() || !m_trackIds.isEmpty();
        m_tracks.clear(); m_trackIds.clear(); m_lastSongId = currentSongId();
    }
    const qint64 knownCreator = m_roomId == room.roomId ? m_creatorId : 0;
    m_roomId = room.roomId;
    m_creatorId = room.creatorId > 0 ? room.creatorId : knownCreator;
    if (inviterId > 0) m_inviterId = inviterId;
    else if (roomChanged || m_inviterId <= 0) m_inviterId = m_creatorId > 0 ? m_creatorId : m_myUid;
    m_inRoom = true; m_host = m_creatorId > 0 && m_creatorId == m_myUid;
    const qint64 previousPeer = otherUid();
    if (const QVariantList users = roomUsers(room.users); users != m_users) { m_users = users; emit usersChanged(); }
    if (tracksCleared) emit tracksChanged();
    const QString share = buildShareUrl();
    if (roomChanged || oldCreator != m_creatorId || oldInviter != m_inviterId || oldHost != m_host || std::exchange(m_shareUrl, share) != share) emit stateChanged();
    if (roomChanged) { startTimers(); fetchSyncPlaylist(); }
    else if (const qint64 peer = otherUid(); m_host && peer > 0 && peer != previousPeer) {
        const qint64 songId = currentSongId();
        reportLocalCommand(QStringLiteral("GOTO"), songId, songId, audioProgressMs(), m_audio->playing());
    }
    refreshStatistics(); refreshPrivileges();
}

void ListenTogether::clearRoom(bool emitLeft)
{
    const bool hadRoom = m_inRoom || !m_roomId.isEmpty(), hadUsers = !m_users.isEmpty();
    const bool hadTracks = !m_tracks.isEmpty() || !m_trackIds.isEmpty(), hadShare = !m_shareUrl.isEmpty();
    ++m_generation; ++m_queueGeneration;
    stopTimers(); m_remoteTimer->stop();
    const bool remoteChanged = std::exchange(m_remoteApplying, false);
    if (!hadRoom) {
        clearError();
        if (hadShare) { m_shareUrl.clear(); emit stateChanged(); }
        if (remoteChanged) emit remoteApplyingChanged();
        return;
    }
    m_inRoom = m_host = false; m_roomId.clear(); m_inviterId = m_creatorId = 0;
    m_users.clear(); m_tracks.clear(); m_trackIds.clear(); m_shareUrl.clear();
    resetSyncFields();
    const bool hadStatistics = !m_statistics.isEmpty(), hadUnplayable = !m_unplayableIds.isEmpty();
    m_statistics.clear(); m_unplayableIds.clear();
    clearError(); emit stateChanged();
    if (hadStatistics) emit statisticsChanged();
    if (hadUnplayable) emit unplayableChanged();
    if (hadUsers) emit usersChanged();
    if (hadTracks) emit tracksChanged();
    if (remoteChanged) emit remoteApplyingChanged();
    if (emitLeft) emit leftRoom();
}

void ListenTogether::resetSyncFields()
{
    m_lastServerSeq = m_lastPlaybackSeq = m_lastRemoteTargetId = m_lastRemoteTargetMs = m_clientSeq = m_playlistVersion = m_statisticsUid = 0;
    m_lastRemoteWasRelative = false;
    m_versions.clear(); m_playMode.clear(); m_privilegeKey.clear();
}

void ListenTogether::startTimers() { for (QTimer *t : {m_syncTimer, m_statusTimer, m_heartbeatTimer}) if (!t->isActive()) t->start(); }

void ListenTogether::stopTimers()
{
    for (QTimer *t : {m_syncTimer, m_statusTimer, m_heartbeatTimer, m_localPlaybackTimer}) t->stop();
    m_localPlaybackFormerSongId.reset();
    m_syncInFlight = m_statusInFlight = m_heartbeatInFlight = false;
}

void ListenTogether::createRoom()
{
    if (!ensureLogin() || m_busy) return;
    clearError(); const quint64 action = ++m_actionGeneration; const qint64 inviter = m_myUid; setBusy(true);
    sdk::createRoom(*m_client, this, [this, action, inviter](sdk::Result<sdk::ListenTogetherRoom> result) {
        if (action != m_actionGeneration) return;
        setBusy(false);
        if (!result) return setError(apiErrorText(result.error, QStringLiteral("创建一起听房间失败")));
        sdk::ListenTogetherRoom room = *result.value; if (room.creatorId <= 0) room.creatorId = inviter;
        adoptRoom(room, inviter);
    });
}

void ListenTogether::joinRoom(const QString &roomRef, const QString &inviterId)
{
    if (!ensureLogin() || m_busy) return;
    QString roomId, parseError; qint64 inviter = 0;
    if (!parseJoinTarget(roomRef, inviterId, &roomId, &inviter, &parseError)) return setError(parseError);
    clearError(); const quint64 action = ++m_actionGeneration; setBusy(true);
    sdk::checkRoom(*m_client, roomId, this, [this, action, roomId, inviter](sdk::Result<sdk::ListenTogetherCheck> check) {
        if (action != m_actionGeneration) return;
        if (check && !check.value->joinable) {
            setBusy(false);
            if ((m_inRoom && m_roomId == roomId) || check.value->type.compare(QLatin1String("sameRoom"), Qt::CaseInsensitive) == 0) return clearError();
            return setError(!check.value->copywriting.isEmpty() ? check.value->copywriting
                            : m_inRoom ? QStringLiteral("请先退出当前一起听房间，再试这条邀请")
                                       : QStringLiteral("这个一起听房间现在无法加入，请让好友重新发送邀请"));
        }
        sdk::acceptRoom(*m_client, roomId, inviter, this, [this, action, inviter](sdk::Result<sdk::ListenTogetherRoom> result) {
            if (action != m_actionGeneration) return;
            setBusy(false);
            if (!result) return setError(apiErrorText(result.error, QStringLiteral("加入一起听房间失败")));
            adoptRoom(*result.value, inviter);
        });
    });
}

void ListenTogether::leaveRoom()
{
    if (m_busy) return;
    if (!m_inRoom || m_roomId.isEmpty()) return setError(QStringLiteral("当前不在房间"));
    clearError(); const quint64 action = ++m_actionGeneration; const QString roomId = m_roomId; setBusy(true);
    sdk::endRoom(*m_client, roomId, this, [this, action, roomId](sdk::Result<sdk::ListenTogetherResult> result) {
        if (action != m_actionGeneration) return;
        setBusy(false);
        if (!result || !result.value->success) return setError(resultError(result, QStringLiteral("退出一起听房间失败")));
        if (m_roomId == roomId) clearRoom(true);
    });
}

void ListenTogether::refresh() { refreshStatus(); }

void ListenTogether::refreshStatus()
{
    if (!m_client->hasMusicU()) { ++m_actionGeneration; setBusy(false); clearRoom(true); return; }
    if (m_statusInFlight) return;
    const quint64 generation = m_generation; m_statusInFlight = true;
    sdk::fetchStatus(*m_client, this, [this, generation](sdk::Result<sdk::ListenTogetherStatus> result) {
        if (generation != m_generation) return;
        m_statusInFlight = false;
        if (!result) return;
        if (result.value->inRoom) adoptRoom(result.value->room, 0); else if (m_inRoom) clearRoom(true);
    });
}

QJsonObject ListenTogether::playlistParam(const QList<qint64> &ids, qint64 seq) const
{
    QJsonArray list; qint64 anchorPosition = -1; const qint64 nowPlaying = currentSongId();
    for (qsizetype i = 0; i < ids.size(); ++i) {
        if (ids.at(i) <= 0) continue;
        list.append(QString::number(ids.at(i)));
        if (ids.at(i) == nowPlaying) anchorPosition = i;
    }
    QJsonObject param{{QStringLiteral("displayList"), list}, {QStringLiteral("randomList"), list},
                      {QStringLiteral("anchorSongId"), QString::number(nowPlaying)},
                      {QStringLiteral("anchorPosition"), double(anchorPosition)}, {QStringLiteral("clientSeq"), double(seq)}};
    if (!m_playMode.isEmpty()) param.insert(QStringLiteral("playMode"), m_playMode);
    return param;
}

void ListenTogether::fetchSyncPlaylist()
{
    if (!m_inRoom || m_syncInFlight || m_roomId.isEmpty()) return;
    const quint64 generation = m_generation; const QString roomId = m_roomId; m_syncInFlight = true;
    sdk::fetchSyncPlaylist(*m_client, roomId, playlistParam(positiveIds(m_trackIds), m_clientSeq), this,
                           [this, generation, roomId](sdk::Result<sdk::ListenTogetherSync> result) {
        if (generation != m_generation || roomId != m_roomId) return;
        m_syncInFlight = false;
        if (!result) { if (!expireIfGone(result.error)) qCDebug(lcListen) << "sync playlist failed:" << result.error.message; return; }
        applySync(*result.value);
    });
}

void ListenTogether::sendHeartbeat()
{
    if (!m_inRoom || m_heartbeatInFlight || m_roomId.isEmpty()) return;
    const quint64 generation = m_generation; const QString roomId = m_roomId; m_heartbeatInFlight = true;
    sdk::reportHeartbeat(*m_client, roomId, currentSongId(), m_audio->playing() ? QStringLiteral("PLAY") : QStringLiteral("PAUSE"),
                         audioProgressMs(), versionsArray(m_versions), this, [this, generation, roomId](sdk::Result<sdk::ListenTogetherResult> result) {
        if (generation != m_generation || roomId != m_roomId) return;
        m_heartbeatInFlight = false;
        if (!result) expireIfGone(result.error);
    });
}

void ListenTogether::applySync(const sdk::ListenTogetherSync &sync)
{
    if (!sync.playlist.versions.isEmpty()) {
        m_versions.clear();
        for (const auto &entry : sync.playlist.versions) m_versions.insert(entry.userId, entry.version);
    }
    if (!sync.playlist.playMode.isEmpty()) m_playMode = sync.playlist.playMode;
    applyPlaylist(sync.playlist);
    if (sync.command) applyCommand(*sync.command);
}

void ListenTogether::applyPlaylist(const sdk::ListenTogetherPlaylist &playlist)
{
    if (!playlist.replaced && !playlist.displayChanged && !playlist.randomChanged) return;
    const QList<qint64> ids = playlist.displayList.isEmpty() ? playlist.randomList : playlist.displayList;
    if (ids.isEmpty() && !playlist.replaced) return;
    const bool same = sameIds(m_trackIds, ids);
    if (same && ids.isEmpty()) { if (!m_tracks.isEmpty()) { ++m_queueGeneration; m_tracks.clear(); emit tracksChanged(); } return; }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (same && (queueComplete(ids) || now - m_lastQueueRetryMs < 10000)) return;
    if (same) m_lastQueueRetryMs = now;
    updateQueue(ids);
}

void ListenTogether::updateQueue(const QList<qint64> &ids)
{
    const quint64 generation = ++m_queueGeneration;
    if (const QVariantList idValues = variantIds(ids); idValues != m_trackIds) { m_trackIds = idValues; emit tracksChanged(); refreshPrivileges(); }
    if (ids.isEmpty()) { if (!m_tracks.isEmpty()) { m_tracks.clear(); emit tracksChanged(); } return; }
    const QHash<qint64, QVariantMap> known = indexTracks(m_tracks);
    QVariantList ordered; QList<qint64> missing; ordered.reserve(ids.size());
    for (qint64 id : ids) { if (known.contains(id)) ordered.append(known.value(id)); else if (id > 0 && !missing.contains(id)) missing.append(id); }
    if (ordered != m_tracks) { m_tracks = ordered; emit tracksChanged(); }
    if (missing.isEmpty()) return;
    fetchSongDetails(missing, [this, generation, ids, known](bool, const QHash<qint64, QVariantMap> &details) {
        if (!m_inRoom || generation != m_queueGeneration) return;
        QHash<qint64, QVariantMap> merged = known; merged.insert(details);
        for (const QVariant &v : std::as_const(m_tracks))
            if (const QVariantMap t = v.toMap(); variantId(t.value(QStringLiteral("id"))) > 0)
                merged.insert(variantId(t.value(QStringLiteral("id"))), merged.value(variantId(t.value(QStringLiteral("id"))), t));
        const QSet<qint64> queuedIds(ids.cbegin(), ids.cend()); QVariantList orderedTracks; orderedTracks.reserve(ids.size());
        for (qint64 id : ids) if (merged.contains(id)) orderedTracks.append(merged.value(id));
        QSet<qint64> appended;
        for (const QVariant &v : std::as_const(m_tracks)) {
            const QVariantMap t = v.toMap(); const qint64 id = variantId(t.value(QStringLiteral("id")));
            if (id > 0 && !queuedIds.contains(id) && !appended.contains(id)) { orderedTracks.append(t); appended.insert(id); }
        }
        if (orderedTracks != m_tracks) { m_tracks = orderedTracks; emit tracksChanged(); }
    });
}

void ListenTogether::fetchSongDetails(const QList<qint64> &ids, std::function<void(bool, const QHash<qint64, QVariantMap> &)> cb)
{
    sdk::fetchSongDetails(*m_client, ids, true, this, [cb = std::move(cb)](sdk::Result<QList<sdk::Track>> result) {
        cb(result.ok(), result ? indexTracks(sdk::tracksToVariantList(*result.value)) : QHash<qint64, QVariantMap>{});
    });
}

void ListenTogether::applyCommand(const sdk::ListenTogetherCommand &command)
{
    if (!m_inRoom || command.serverSeq <= m_lastServerSeq) return;
    m_lastServerSeq = command.serverSeq;
    const CommandKind kind = remoteKind(command);
    if (kind == CommandKind::Unknown) return;
    const bool progressOnly = kind == CommandKind::Progress, targetsCurrent = command.targetSongId == currentSongId();
    const bool transport = kind == CommandKind::Play || kind == CommandKind::Pause || kind == CommandKind::Seek;
    if ((progressOnly && (command.targetSongId <= 0 || !targetsCurrent)) || (m_host && transport && command.targetSongId > 0 && !targetsCurrent)) return;
    m_lastPlaybackSeq = command.serverSeq;
    if (m_myUid > 0 && command.userId == m_myUid) return;
    if (!progressOnly && command.targetSongId > 0 && !queueContains(command.targetSongId)) {
        const quint64 generation = m_generation;
        fetchSongDetails({command.targetSongId}, [this, generation, command, kind](bool, const QHash<qint64, QVariantMap> &details) {
            if (!m_inRoom || generation != m_generation || command.serverSeq != m_lastPlaybackSeq) return;
            if (details.contains(command.targetSongId) && !tracksContain(command.targetSongId)) { m_tracks.append(details.value(command.targetSongId)); emit tracksChanged(); }
            emitCommand(command, kind);
        });
        return;
    }
    emitCommand(command, kind);
}

sdk::ListenTogetherCommandKind ListenTogether::remoteKind(const sdk::ListenTogetherCommand &c) const
{
    const CommandKind kind = sdk::commandKind(c.commandType);
    return (m_host && kind == CommandKind::Goto && c.progress == 0 && c.targetSongId > 0 && c.formerSongId == c.targetSongId && c.targetSongId == currentSongId())
        ? CommandKind::Progress : kind;
}

void ListenTogether::emitCommand(const sdk::ListenTogetherCommand &command, CommandKind kind)
{
    const bool relative = kind == CommandKind::Next || kind == CommandKind::Previous, songChange = relative || kind == CommandKind::Goto;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (songChange && command.targetSongId > 0 && command.targetSongId == m_lastRemoteTargetId && (relative || m_lastRemoteWasRelative) && now - m_lastRemoteTargetMs < 1500) {
        qCDebug(lcListen) << "ignore duplicate remote target" << command.targetSongId << command.commandType << command.serverSeq;
        return;
    }
    if (songChange && command.targetSongId > 0) { m_lastRemoteTargetId = command.targetSongId; m_lastRemoteTargetMs = now; m_lastRemoteWasRelative = relative; }
    const bool playing = kind == CommandKind::Play || (kind != CommandKind::Pause
        && (command.playStatus.compare(QStringLiteral("PLAY"), Qt::CaseInsensitive) == 0
            || command.playStatus.compare(QStringLiteral("PLAYING"), Qt::CaseInsensitive) == 0));
    qint64 progress = command.progress;
    if (playing && command.serverSeq > 1000000000000LL && std::abs(now - command.serverSeq) < 600000) progress += std::max<qint64>(0, now - command.serverSeq);
    emit commandReceived(playbackKind(kind), double(command.targetSongId), double(progress), playing);
}

bool ListenTogether::expireIfGone(const sdk::Error &error)
{
    if (error.code != 488 || !m_inRoom) return false;
    clearRoom(true); setError(QStringLiteral("一起听已失效，可以邀请好友进入新的房间")); return true;
}

qint64 ListenTogether::otherUid() const
{
    for (const QVariant &v : m_users) if (const qint64 uid = variantId(v.toMap().value(QStringLiteral("userId"))); uid > 0 && uid != m_myUid) return uid;
    return 0;
}

void ListenTogether::refreshStatistics()
{
    const qint64 other = otherUid();
    if (!m_inRoom || m_myUid <= 0 || other <= 0 || other == m_statisticsUid) return;
    m_statisticsUid = other; const quint64 generation = m_generation;
    sdk::fetchRelationStatistics(*m_client, m_roomId, {m_creatorId > 0 ? m_creatorId : m_myUid, other}, this,
                                 [this, generation, other](sdk::Result<sdk::ListenTogetherStatistics> r) {
        if (generation != m_generation || other != m_statisticsUid || !r) return;
        m_statistics = {{"listenCount", double(r.value->listenCount)}, {"totalSeconds", double(r.value->totalConnectionTime)}};
        emit statisticsChanged();
    });
}

void ListenTogether::refreshPrivileges()
{
    const qint64 other = otherUid(); const QList<qint64> ids = positiveIds(m_trackIds);
    if (!m_inRoom || other <= 0 || ids.isEmpty()) return;
    QStringList parts{QString::number(other)}; for (qint64 id : ids) parts.append(QString::number(id));
    const QString key = parts.join(u',');
    if (key == m_privilegeKey) return;
    m_privilegeKey = key; const quint64 generation = m_generation;
    sdk::fetchPrivileges(*m_client, other, ids, this, [this, generation, key](sdk::Result<QList<sdk::ListenTogetherPrivilege>> r) {
        if (generation != m_generation || key != m_privilegeKey) return;
        if (!r) { m_privilegeKey.clear(); return; }
        QVariantList unplayable;
        for (const auto &p : *r.value) if (!p.playable && p.songId > 0) unplayable.append(double(p.songId));
        if (unplayable != m_unplayableIds) { m_unplayableIds = unplayable; emit unplayableChanged(); }
    });
}

void ListenTogether::onAudioTrackChanged() { queueLocalPlaybackReport(std::exchange(m_lastSongId, currentSongId())); updateShareUrl(); }

void ListenTogether::queueLocalPlaybackReport(std::optional<qint64> formerSongId)
{
    if (!canReport()) return;
    if (formerSongId && !m_localPlaybackFormerSongId) m_localPlaybackFormerSongId = formerSongId;
    if (!m_localPlaybackTimer->isActive()) m_localPlaybackTimer->start();
}

void ListenTogether::flushLocalPlaybackReport()
{
    const auto former = std::exchange(m_localPlaybackFormerSongId, std::nullopt);
    const qint64 songId = currentSongId(); const bool playing = m_audio->playing();
    reportLocalCommand(former ? QStringLiteral("GOTO") : (playing ? QStringLiteral("PLAY") : QStringLiteral("PAUSE")),
                       former.value_or(songId), songId, audioProgressMs(), playing);
}

void ListenTogether::onAudioSeeked()
{
    const qint64 songId = currentSongId(), progressMs = audioProgressMs();
    reportLocalCommand(progressMs == 0 ? QStringLiteral("GOTO") : QStringLiteral("PROGRESS"), songId, songId, progressMs, m_audio->playing());
}

void ListenTogether::reportLocalCommand(const QString &type, qint64 formerSongId, qint64 targetSongId, qint64 progressMs, bool playing)
{
    if (!canReport() || targetSongId <= 0) return;
    const QJsonObject info{{QStringLiteral("commandType"), type}, {QStringLiteral("progress"), double(progressMs)},
                           {QStringLiteral("playStatus"), playing ? QStringLiteral("PLAY") : QStringLiteral("PAUSE")},
                           {QStringLiteral("formerSongId"), QString::number(formerSongId)},
                           {QStringLiteral("targetSongId"), QString::number(targetSongId)},
                           {QStringLiteral("clientSeq"), double(++m_clientSeq)}};
    const quint64 generation = m_generation;
    sdk::reportPlayCommand(*m_client, m_roomId, info, this, [this, generation](sdk::Result<sdk::ListenTogetherResult> r) {
        if (generation == m_generation && !r) expireIfGone(r.error);
    });
}

bool ListenTogether::canReport() const { return m_inRoom && !m_remoteApplying && m_myUid > 0 && !m_roomId.isEmpty(); }
bool ListenTogether::queueComplete(const QList<qint64> &ids) const { return std::ranges::all_of(ids, [this](qint64 id) { return id <= 0 || tracksContain(id); }); }
bool ListenTogether::queueContains(qint64 id) const { return std::ranges::any_of(m_trackIds, [id](const QVariant &v) { return variantId(v) == id; }); }
bool ListenTogether::tracksContain(qint64 id) const { return std::ranges::any_of(m_tracks, [id](const QVariant &v) { return variantId(v.toMap().value(QStringLiteral("id"))) == id; }); }
qint64 ListenTogether::currentSongId() const { return variantId(m_audio->track().value(QStringLiteral("id"))); }
qint64 ListenTogether::audioProgressMs() const { const double p = m_audio->position(); return p > 0 ? qRound64(p * 1000.0) : 0; }

void ListenTogether::syncQueue(const QVariantList &songIds)
{
    updateIdentity();
    if (!m_inRoom || m_roomId.isEmpty()) return setError(QStringLiteral("当前不在房间"));
    if (!m_host) return setError(QStringLiteral("只有房主可以同步歌单"));
    if (m_myUid <= 0) return setError(QStringLiteral("请先登录"));
    clearError();
    const QList<qint64> ids = positiveIds(songIds);
    const qint64 playlistVersion = m_versions.value(m_myUid) + 1; m_playlistVersion = playlistVersion;
    QHash<qint64, qint64> versions = m_versions; versions.insert(m_myUid, playlistVersion);
    const qint64 clientSeq = ++m_clientSeq; const quint64 syncRequestSeq = ++m_syncRequestSeq, generation = m_generation;
    QJsonObject playlistParamObj = playlistParam(ids, clientSeq);
    playlistParamObj.insert(QStringLiteral("commandType"), QStringLiteral("REPLACE"));
    playlistParamObj.insert(QStringLiteral("version"), versionsArray(versions));
    sdk::reportPlaylist(*m_client, m_roomId, playlistParamObj, clientSeq, this,
                        [this, generation, playlistVersion, syncRequestSeq, ids](sdk::Result<sdk::ListenTogetherResult> r) {
        if (generation != m_generation || playlistVersion != m_playlistVersion || syncRequestSeq != m_syncRequestSeq) return;
        if (!r || !r.value->success) return setError(resultError(r, QStringLiteral("同步歌单失败")));
        m_versions.insert(m_myUid, playlistVersion); clearError(); updateQueue(ids);
    });
}

void ListenTogether::inviteUser(double userId)
{
    updateIdentity();
    const qint64 uid = qRound64(userId);
    if (!m_inRoom || m_roomId.isEmpty()) return setError(QStringLiteral("先开始一起听，才能邀请好友"));
    if (uid <= 0) return setError(QStringLiteral("好友信息无效"));
    if (m_busy) return;
    clearError(); const quint64 generation = m_generation; const QString roomId = m_roomId; setBusy(true);
    sdk::sendInviteMessage(*m_client, roomId, uid, this, [this, generation, roomId, uid](sdk::Result<sdk::ListenTogetherResult> r) {
        if (generation != m_generation || roomId != m_roomId) return;
        setBusy(false);
        if (!r || !r.value->success) return setError(resultError(r, QStringLiteral("邀请好友失败")));
        emit userInvited(double(uid));
    });
}

void ListenTogether::setRemoteApplying(bool applying)
{
    if (applying) {
        m_remoteTimer->stop(); m_localPlaybackTimer->stop(); m_localPlaybackFormerSongId.reset();
        if (!m_remoteApplying) { m_remoteApplying = true; emit remoteApplyingChanged(); }
        return;
    }
    if (!m_remoteApplying) { m_remoteTimer->stop(); return; }
    m_remoteTimer->start();
}

bool ListenTogether::parseJoinTarget(const QString &roomRef, const QString &inviterId, QString *roomId, qint64 *parsedInviterId, QString *error) const
{
    const QString ref = roomRef.trimmed();
    if (ref.isEmpty()) { *error = QStringLiteral("邀请链接或房间号无效"); return false; }
    QString rawRoom = ref, rawInviter = inviterId.trimmed();
    if (ref.contains(QStringLiteral("://")) || ref.contains(u'?') || ref.startsWith(QStringLiteral("st.music.163.com"), Qt::CaseInsensitive)) {
        const QUrl url(ref);
        if (!url.isValid()) { *error = QStringLiteral("邀请链接无效"); return false; }
        const QUrlQuery params(url);
        rawRoom = params.queryItemValue(QStringLiteral("roomId"), QUrl::FullyDecoded).trimmed();
        if (const QString linkInviter = params.queryItemValue(QStringLiteral("inviterId"), QUrl::FullyDecoded).trimmed(); !linkInviter.isEmpty()) rawInviter = linkInviter;
        if (rawRoom.isEmpty()) { *error = QStringLiteral("邀请链接缺少房间信息"); return false; }
    }
    if (rawRoom.isEmpty() || std::ranges::any_of(rawRoom, [](QChar c) { return c.isSpace(); })) { *error = QStringLiteral("邀请链接或房间号无效"); return false; }
    bool numeric = false; qint64 inviter = rawInviter.toLongLong(&numeric);
    if (!numeric) {
        const double v = rawInviter.toDouble(&numeric);
        if (numeric && v > 0 && v < 9.0e18) inviter = static_cast<qint64>(v); else numeric = false;
    }
    if (!numeric || inviter <= 0) { *error = QStringLiteral("邀请信息不完整"); return false; }
    *roomId = rawRoom; *parsedInviterId = inviter;
    return true;
}
