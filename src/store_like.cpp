// Store 的红心、曲目查找与评论点赞：乐观更新、防抖排队、失败回滚。
#include "store.h"
#include "json_util.h"
#include "sdk/comment.h"

#include <algorithm>

using namespace ncm;

namespace {
struct ThreadSpec { const char *kind, *hot, *page, *owner; sdk::CommentThreadKind wireKind; };

const ThreadSpec *threadSpec(const QString &kind)
{
    static constexpr ThreadSpec specs[] = {
        {"song", "comments", "commentPage", "songId", sdk::CommentThreadKind::Song},
        {"playlist", "playlistComments", "playlistCommentPage", "playlistId", sdk::CommentThreadKind::Playlist},
    };
    for (const ThreadSpec &spec : specs) if (kind == QLatin1String(spec.kind)) return &spec;
    return nullptr;
}

bool patchItems(QVariantList &items, double commentId, bool liked, int delta)
{
    bool changed = false;
    for (QVariant &v : items) {
        QVariantMap c = v.toMap();
        if (c.value("id").toDouble() != commentId) continue;
        c.insert("liked", liked); c.insert("likes", std::max(0.0, c.value("likes").toDouble() + delta));
        v = c; changed = true;
    }
    return changed;
}

void eraseSong(QVariantList &tracks, double songId) { tracks.removeIf([songId](const QVariant &v) { return v.toMap().value("id").toDouble() == songId; }); }
} // namespace

void Store::setLiked(double songId, bool liked)
{
    if (!m_client->hasMusicU()) return void(emit likeFailed(songId, liked, QStringLiteral("登录后才能同步红心")));
    auto pending = m_likes.find(songId);
    if (pending == m_likes.end()) {
        if (isLiked(songId) == liked) return void(emit likeSucceeded(songId, liked));
        pending = m_likes.insert(songId, LikeState{!liked, liked, false});
    } else if (pending->desired == liked) return;
    else pending->desired = liked;
    ++m_likeGeneration; m_likeTouched.insert(songId); setLikedLocal(songId, liked);
    if (!pending->inFlight) debounceWrite(QStringLiteral("like:") + num(songId), [this, songId] { flushLike(songId); });
}

void Store::sendLike(double songId, bool liked)
{
    const quint64 epoch = m_epoch;
    m_client->postWeapi(QStringLiteral("radio/like"),
                        {{"alg", QStringLiteral("itembased")}, {"trackId", num(songId)},
                         {"like", liked ? QStringLiteral("true") : QStringLiteral("false")}, {"time", QStringLiteral("25")}},
                        true, [this, songId, liked, epoch](const NcmClient::Response &r) {
        const auto pending = m_likes.find(songId);
        if (epoch != m_epoch) { if (pending != m_likes.end()) m_likes.erase(pending); return; }
        if (pending == m_likes.end()) return;
        if (const QString failure = requestFailure(r); !failure.isEmpty()) {
            const bool serverState = pending->serverState, desired = pending->desired;
            m_likes.erase(pending); setLikedLocal(songId, serverState);
            return void(emit likeFailed(songId, desired, failure));
        }
        pending->serverState = liked; pending->inFlight = false;
        if (pending->desired != liked) return debounceWrite(QStringLiteral("like:") + num(songId), [this, songId] { flushLike(songId); });
        m_likes.erase(pending);
        if (liked) addLikedTrack(songId); else removeLikedTrack(songId);
        emit likeSucceeded(songId, liked);
    });
}

void Store::flushLike(double songId)
{
    auto it = m_likes.find(songId);
    if (it == m_likes.end() || it->inFlight) return;
    if (it->desired == it->serverState) { const bool state = it->desired; m_likes.erase(it); return void(emit likeSucceeded(songId, state)); }
    it->inFlight = true; sendLike(songId, it->desired);
}

void Store::syncLikedIdsCache()
{
    m_likedIdSet.clear();
    const QVariantList ids = m_personal.value(QStringLiteral("likedIds")).toList();
    m_likedIdSet.reserve(ids.size());
    for (const QVariant &v : ids) m_likedIdSet.insert(v.toDouble());
    ++m_likedVersion; emit likedVersionChanged();
}

void Store::syncLikedCountCache()
{
    const double count = m_personal.value(QStringLiteral("liked")).toMap().value(QStringLiteral("count")).toDouble();
    if (m_likedCount != count) { m_likedCount = count; emit likedCountChanged(); }
}

void Store::setLikedLocal(double songId, bool liked)
{
    if (isLiked(songId) == liked) return;
    QVariantList ids = m_personal.value(QStringLiteral("likedIds")).toList();
    if (liked) { m_likedIdSet.insert(songId); ids.append(songId); }
    else { m_likedIdSet.remove(songId); ids.removeIf([songId](const QVariant &v) { return v.toDouble() == songId; }); }
    m_personal.insert(QStringLiteral("likedIds"), ids); persistPersonalSlot(QStringLiteral("likedIds"), ids);
    ++m_likedVersion; emit likedVersionChanged(); emit personalSlotChanged(QStringLiteral("likedIds"));
    if (const QVariant raw = m_personal.value(QStringLiteral("liked")); raw.isValid() && !raw.isNull()) {
        QVariantMap m = raw.toMap();
        m.insert(QStringLiteral("count"), std::max(0.0, m.value(QStringLiteral("count")).toDouble() + (liked ? 1 : -1)));
        m_personal.insert(QStringLiteral("liked"), m); syncLikedCountCache();
    }
    emit personalChanged();
}

bool Store::isLiked(double songId) const { return m_likedIdSet.contains(songId); }

void Store::notePlayed(const QVariantMap &track)
{
    const QVariant raw = m_personal.value("recent");
    if (track.isEmpty() || !raw.isValid() || raw.isNull()) return;
    QVariantMap recent = raw.toMap(); QVariantList tracks = recent.value("tracks").toList();
    eraseSong(tracks, track.value("id").toDouble()); tracks.prepend(track);
    recent.insert("tracks", tracks); recent.insert("total", std::max(recent.value("total").toDouble(), double(tracks.size())));
    put("recent", recent, true);
}

QVariantMap Store::trackById(double songId) const
{
    const auto findIn = [songId](const QVariantList &list) -> QVariantMap {
        for (const QVariant &v : list) if (const QVariantMap t = v.toMap(); t.value("id").toDouble() == songId) return t;
        return {};
    };
    for (const QVariantList &list : {m_personal.value("recent").toMap().value("tracks").toList(),
                                     m_data.value("tracks").toList(), m_data.value("search").toMap().value("songs").toList()})
        if (auto found = findIn(list); !found.isEmpty()) return found;
    for (const char *key : {"daily", "heart", "radar", "similar", "fm"})
        if (auto found = findIn(m_personal.value(QLatin1String(key)).toMap().value("tracks").toList()); !found.isEmpty()) return found;
    for (const QVariant &v : m_personal.value("playlistDetails").toMap())
        if (auto found = findIn(v.toMap().value("tracks").toList()); !found.isEmpty()) return found;
    return {};
}

void Store::addLikedTrack(double songId)
{
    const auto prependTrack = [this, songId](const QVariantMap &track) {
        const QVariant raw = m_personal.value("liked");
        if (!raw.isValid() || raw.isNull()) return;
        QVariantMap liked = raw.toMap(); QVariantList tracks = liked.value("tracks").toList();
        for (const QVariant &v : tracks) if (v.toMap().value("id").toDouble() == songId) return;
        tracks.prepend(track); liked.insert("tracks", tracks); putLiked(liked);
    };
    const QVariant raw = m_personal.value("liked");
    if (!raw.isValid() || raw.isNull()) return;
    if (const QVariantMap known = trackById(songId); !known.isEmpty()) return prependTrack(known);
    const quint64 epoch = m_epoch;
    fetchSongDetails({songId}, true, [this, songId, epoch, prependTrack](const QHash<double, QVariantMap> &details, bool ok) {
        if (epoch == m_epoch && isLiked(songId) && ok && details.contains(songId)) prependTrack(details.value(songId));
    });
}

void Store::removeLikedTrack(double songId)
{
    const QVariant raw = m_personal.value("liked");
    if (!raw.isValid() || raw.isNull()) return;
    QVariantMap liked = raw.toMap(); QVariantList tracks = liked.value("tracks").toList();
    eraseSong(tracks, songId); liked.insert("tracks", tracks); putLiked(liked);
}

void Store::applyCommentLike(const QString &kind, double ownerId, double commentId, bool liked, int delta)
{
    const ThreadSpec *spec = threadSpec(kind);
    if (!spec) return;
    for (const char *slot : {spec->hot, spec->page}) {
        const QVariant raw = m_data.value(QLatin1String(slot));
        if (raw.isNull()) continue;
        QVariantMap data = raw.toMap();
        if (data.value(QLatin1String(spec->owner)).toDouble() != ownerId) continue;
        QVariantList items = data.value("items").toList();
        if (patchItems(items, commentId, liked, delta)) { data.insert("items", items); put(slot, data, false); }
    }
}

std::optional<bool> Store::commentLiked(const QString &kind, double ownerId, double commentId) const
{
    const ThreadSpec *spec = threadSpec(kind);
    if (!spec) return std::nullopt;
    for (const char *slot : {spec->hot, spec->page}) {
        const QVariantMap data = m_data.value(QLatin1String(slot)).toMap();
        if (data.value(QLatin1String(spec->owner)).toDouble() != ownerId) continue;
        for (const QVariant &v : data.value("items").toList())
            if (const QVariantMap c = v.toMap(); c.value("id").toDouble() == commentId) return c.value("liked").toBool();
    }
    return std::nullopt;
}

void Store::setCommentLiked(const QString &kind, double ownerId, double commentId, bool liked)
{
    if (!threadSpec(kind) || !(ownerId > 0) || !(commentId > 0)) return;
    if (!m_client->hasMusicU()) return void(emit commentLikeFailed(kind, ownerId, commentId, QStringLiteral("登录后才能点赞评论")));
    const QString key = kind + u':' + num(ownerId) + u':' + num(commentId);
    auto existing = m_commentLikes.find(key); int delta = 0;
    if (existing == m_commentLikes.end()) {
        const bool serverState = commentLiked(kind, ownerId, commentId).value_or(!liked);
        if (serverState == liked) return;
        existing = m_commentLikes.insert(key, CommentLikeState{serverState, liked, false});
        delta = liked ? 1 : -1;
    } else if (existing->desired == liked) return;
    else { delta = (liked ? 1 : 0) - (existing->desired ? 1 : 0); existing->desired = liked; }
    if (delta != 0) applyCommentLike(kind, ownerId, commentId, liked, delta);
    if (!existing->inFlight) debounceWrite(QStringLiteral("comment:") + key, [this, key] { flushCommentLike(key); });
}

void Store::sendCommentLike(const QString &key, const QString &kind, double ownerId, double commentId, bool liked)
{
    const ThreadSpec *spec = threadSpec(kind);
    if (!spec) return;
    const quint64 epoch = m_epoch;
    sdk::setCommentLiked(*m_client, spec->wireKind, qlonglong(ownerId), qlonglong(commentId), liked, this,
                         [this, key, kind, ownerId, commentId, liked, epoch](sdk::Result<sdk::CommentLikeState> result) {
        if (epoch != m_epoch) return;
        const auto state = m_commentLikes.find(key);
        if (state == m_commentLikes.end()) return;
        if (!result) {
            if (const int delta = (state->serverState ? 1 : 0) - (state->desired ? 1 : 0); delta != 0)
                applyCommentLike(kind, ownerId, commentId, state->serverState, delta);
            const QString msg = requestFailure(result.error, QStringLiteral("暂时不能更新评论点赞"));
            m_commentLikes.erase(state); return void(emit commentLikeFailed(kind, ownerId, commentId, msg));
        }
        state->serverState = liked; state->inFlight = false;
        if (state->desired != liked) return debounceWrite(QStringLiteral("comment:") + key, [this, key] { flushCommentLike(key); });
        m_commentLikes.erase(state); emit commentLikeSucceeded(kind, ownerId, commentId, liked);
    });
}

void Store::flushCommentLike(const QString &key)
{
    auto it = m_commentLikes.find(key);
    if (it == m_commentLikes.end() || it->inFlight) return;
    if (it->desired == it->serverState) { m_commentLikes.erase(it); return; }
    const QStringList parts = key.split(u':');
    if (parts.size() != 3) return;
    it->inFlight = true; sendCommentLike(key, parts.at(0), parts.at(1).toDouble(), parts.at(2).toDouble(), it->desired);
}
