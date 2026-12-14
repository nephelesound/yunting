// Store 的红心与曲目查找：乐观更新、在途意图排队、失败回滚、最近播放。
#include "store.h"

#include "json_util.h"

#include <algorithm>

using namespace ncm;

// 与歌单/评论不同，失败不需要用户重试按钮：下一次点击会重新发。
void Store::setLiked(double songId, bool liked)
{
    if (!m_client->hasMusicU()) {
        emit likeFailed(songId, liked, QStringLiteral("登录后才能同步红心"));
        return;
    }

    const auto pending = m_likes.find(songId);
    if (pending != m_likes.end()) {
        // 请求在途：不丢用户的新意图，记下来，回包落地后追发
        if (pending->desired == liked)
            return;
        pending->desired = liked;
        ++m_likeGeneration;
        m_likeTouched.insert(songId);
        setLikedLocal(songId, liked);
        if (!pending->inFlight)
            debounceWrite(QStringLiteral("like:") + num(songId),
                          [this, songId] { flushLike(songId); });
        return;
    }

    const bool currentlyLiked = isLiked(songId);
    if (currentlyLiked == liked) {
        emit likeSucceeded(songId, liked);
        return;
    }

    m_likes.insert(songId, LikeState{currentlyLiked, liked, false});
    ++m_likeGeneration;
    m_likeTouched.insert(songId);
    setLikedLocal(songId, liked);
    debounceWrite(QStringLiteral("like:") + num(songId),
                  [this, songId] { flushLike(songId); });
}

void Store::sendLike(double songId, bool liked)
{
    const quint64 epoch = m_epoch;
    m_client->postWeapi("radio/like",
                        QJsonObject{{"alg", QStringLiteral("itembased")},
                                    {"trackId", num(songId)},
                                    {"like", liked ? QStringLiteral("true") : QStringLiteral("false")},
                                    {"time", QStringLiteral("25")}},
                        true,
                        [this, songId, liked, epoch](const NcmClient::Response &response) {
        const auto pending = m_likes.find(songId);
        if (epoch != m_epoch) {   // 期间退出登录：不要把回包写到新会话
            if (pending != m_likes.end())
                m_likes.erase(pending);
            return;
        }
        if (pending == m_likes.end())
            return;
        const QString failure = requestFailure(response);
        if (failure.isEmpty()) {
            pending->serverState = liked;
            pending->inFlight = false;
            if (pending->desired != liked) {
                debounceWrite(QStringLiteral("like:") + num(songId),
                              [this, songId] { flushLike(songId); });
                return;
            }
            const bool finalState = pending->desired;
            m_likes.erase(pending);
            if (finalState)
                addLikedTrack(songId);
            else
                removeLikedTrack(songId);
            emit likeSucceeded(songId, finalState);
            return;
        }

        // 失败：退回服务器确认过的状态（可能是同一批里的上一次成功），丢弃排队的意图。
        const bool serverState = pending->serverState;
        const bool desired = pending->desired;
        m_likes.erase(pending);
        setLikedLocal(songId, serverState);
        emit likeFailed(songId, desired, failure);
        qWarning() << "like failed:" << songId
                   << response.doc.object().value("code").toInt();
    });
}

void Store::flushLike(double songId)
{
    auto it = m_likes.find(songId);
    if (it == m_likes.end() || it->inFlight)
        return;
    if (it->desired == it->serverState) {
        const bool state = it->desired;
        m_likes.erase(it);
        emit likeSucceeded(songId, state);
        return;
    }
    it->inFlight = true;
    sendLike(songId, it->desired);
}

void Store::syncLikedIdsCache()
{
    m_likedIdSet.clear();
    const QVariantList ids = m_personal.value(QStringLiteral("likedIds")).toList();
    m_likedIdSet.reserve(ids.size());
    for (const QVariant &v : ids)
        m_likedIdSet.insert(v.toDouble());
    ++m_likedVersion;
    emit likedVersionChanged();
}

void Store::syncLikedCountCache()
{
    const double count = m_personal.value(QStringLiteral("liked")).toMap()
                             .value(QStringLiteral("count")).toDouble();
    if (m_likedCount != count) {
        m_likedCount = count;
        emit likedCountChanged();
    }
}

// 乐观写入：保持原有顺序，过滤掉这首歌，目标为喜欢时追加到末尾。
void Store::setLikedLocal(double songId, bool liked)
{
    if (isLiked(songId) == liked)
        return;

    QVariantList ids = m_personal.value(QStringLiteral("likedIds")).toList();
    if (liked) {
        m_likedIdSet.insert(songId);
        ids.append(songId);
    } else {
        m_likedIdSet.remove(songId);
        for (qsizetype i = ids.size() - 1; i >= 0; --i)
            if (ids.at(i).toDouble() == songId)
                ids.removeAt(i);
    }
    m_personal.insert(QStringLiteral("likedIds"), ids);
    persistPersonalSlot(QStringLiteral("likedIds"), ids);
    ++m_likedVersion;
    emit likedVersionChanged();
    emit personalSlotChanged(QStringLiteral("likedIds"));

    const QVariant raw = m_personal.value(QStringLiteral("liked"));
    if (raw.isValid() && !raw.isNull()) {
        QVariantMap likedMap = raw.toMap();
        likedMap.insert(QStringLiteral("count"),
                        std::max(0.0, likedMap.value(QStringLiteral("count")).toDouble() + (liked ? 1 : -1)));
        m_personal.insert(QStringLiteral("liked"), likedMap);
        syncLikedCountCache();
    }
    emit personalChanged();
}

bool Store::isLiked(double songId) const
{
    return m_likedIdSet.contains(songId);
}

void Store::notePlayed(const QVariantMap &track)
{
    const QVariant raw = m_personal.value("recent");
    if (track.isEmpty() || !raw.isValid() || raw.isNull())
        return;
    QVariantMap recent = raw.toMap();
    const double id = track.value("id").toDouble();
    QVariantList tracks = recent.value("tracks").toList();
    for (qsizetype i = tracks.size() - 1; i >= 0; --i)
        if (tracks.at(i).toMap().value("id").toDouble() == id)
            tracks.removeAt(i);
    tracks.prepend(track);
    recent.insert("tracks", tracks);
    recent.insert("total", std::max(recent.value("total").toDouble(), double(tracks.size())));
    put("recent", recent, true);
}

QVariantMap Store::trackById(double songId) const
{
    const auto in = [songId](const QVariantList &list) -> QVariantMap {
        for (const QVariant &v : list) {
            const QVariantMap track = v.toMap();
            if (track.value("id").toDouble() == songId)
                return track;
        }
        return {};
    };
    QVariantMap found = in(m_personal.value("recent").toMap().value("tracks").toList());
    if (!found.isEmpty())
        return found;
    found = in(m_data.value("tracks").toList());
    if (!found.isEmpty())
        return found;
    found = in(m_data.value("search").toMap().value("songs").toList());
    if (!found.isEmpty())
        return found;
    for (const char *key : {"daily", "heart", "radar", "similar", "fm"}) {
        found = in(m_personal.value(QLatin1String(key)).toMap().value("tracks").toList());
        if (!found.isEmpty())
            return found;
    }
    const QVariantMap details = m_personal.value("playlistDetails").toMap();
    for (auto it = details.constBegin(); it != details.constEnd(); ++it) {
        found = in(it.value().toMap().value("tracks").toList());
        if (!found.isEmpty())
            return found;
    }
    return {};
}

void Store::addLikedTrack(double songId)
{
    const QVariant raw = m_personal.value("liked");
    if (!raw.isValid() || raw.isNull())
        return;
    QVariantMap liked = raw.toMap();
    QVariantList tracks = liked.value("tracks").toList();
    for (const QVariant &v : tracks)
        if (v.toMap().value("id").toDouble() == songId)
            return;
    const QVariantMap known = trackById(songId);
    if (!known.isEmpty()) {
        tracks.prepend(known);
        liked.insert("tracks", tracks);
        putLiked(liked);
        return;
    }
    // 本地没有这首歌（比如从播放条直接红心）：取一次详情再插到列表首位
    const quint64 epoch = m_epoch;
    fetchSongDetails({songId}, true,
                     [this, songId, epoch](const QHash<double, QVariantMap> &details, bool ok) {
        // 详情回来前用户可能已经取消红心（甚至退出登录）：那时不能再把它插回去
        if (epoch != m_epoch || !isLiked(songId))
            return;
        if (!ok || !details.contains(songId))
            return;
        const QVariant raw = m_personal.value("liked");
        if (!raw.isValid() || raw.isNull())
            return;
        QVariantMap liked = raw.toMap();
        QVariantList tracks = liked.value("tracks").toList();
        for (const QVariant &v : tracks)
            if (v.toMap().value("id").toDouble() == songId)
                return;
        tracks.prepend(details.value(songId));
        liked.insert("tracks", tracks);
        putLiked(liked);
    });
}

void Store::removeLikedTrack(double songId)
{
    const QVariant raw = m_personal.value("liked");
    if (!raw.isValid() || raw.isNull())
        return;
    QVariantMap liked = raw.toMap();
    QVariantList tracks = liked.value("tracks").toList();
    for (qsizetype i = tracks.size() - 1; i >= 0; --i)
        if (tracks.at(i).toMap().value("id").toDouble() == songId)
            tracks.removeAt(i);
    liked.insert("tracks", tracks);
    putLiked(liked);
}
