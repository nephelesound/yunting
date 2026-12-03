// Store 的关注/收藏写操作：歌手关注、专辑收藏。都是单发写请求，不重试。
#include "store.h"

#include "json_util.h"
#include "sdk/social.h"

#include <algorithm>

using namespace ncm;

void Store::followWrite(const QString &path, const QJsonObject &payload, const QString &action,
                        std::function<void()> onSuccess)
{
    if (!m_client->hasMusicU()) {
        emit followFailed(action, QStringLiteral("登录后才能操作"));
        return;
    }
    const quint64 epoch = m_epoch, auth = m_client->authGeneration();
    m_client->postWeapi(path, payload, true,
                        [this, epoch, auth, action, onSuccess](const NcmClient::Response &response) {
        if (epoch != m_epoch || auth != m_client->authGeneration())
            return;
        const QString failure = requestFailure(response);
        if (failure.isEmpty()) {
            onSuccess();
            return;
        }
        emit followFailed(action, failure);
    });
}

// 收藏列表（savedArtists / savedAlbums）只由取它的请求和这里写。在途的回包一律作废：它是改动前的状态。
// 取消：把这一项立刻移掉；新收藏：清掉整张列表，下次打开向服务器取（新的一项排在哪由服务器决定）
void Store::updateSaved(const char *slot, double id, bool subscribed)
{
    m_requests.begin(QLatin1String(slot));
    if (subscribed) {
        put(slot, QVariant::fromValue(nullptr), true);
        return;
    }
    QVariantMap saved = m_personal.value(QLatin1String(slot)).toMap();
    QVariantList kept;
    for (const QVariant &v : saved.value("items").toList()) {
        if (v.toMap().value("id").toDouble() != id)
            kept.append(v);
    }
    if (kept.size() == saved.value("items").toList().size())
        return;
    saved.insert("items", kept);
    saved.insert("count", std::max(0.0, saved.value("count").toDouble() - 1));
    put(slot, saved, true);
}

void Store::requestArtistFollowState(double artistId)
{
    if (!(artistId > 0) || !m_client->hasMusicU() || m_sessionExpired)
        return;

    // The public request for the same artist cannot tell us whether this account follows them.
    const QString id = num(artistId);
    const QString key = QStringLiteral("artistFollow:") + id;
    const auto token = m_requests.begin(key);
    const auto auth = m_client->authGeneration();
    fetchAlways(QLatin1String(sdk::ArtistDetailPath) + id, {}, true,
                [this, key, id, artistId, token, auth](const QJsonDocument &doc, bool ok) {
        if (auth != m_client->authGeneration() || !m_requests.current(key, token))
            return;
        const auto state = sdk::parseArtistFollowState(body(doc), artistId);
        if (ok && state) {
            putKeyed("artistFollow", id, *state.value);
        } else {
            const QString failure = requestFailure(doc, ok);
            if (!m_sessionExpired)
                emit requestFailed(key, failure.isEmpty() ? QStringLiteral("关注状态加载失败") : failure);
        }
    });
}

void Store::setArtistSubscribed(double id, bool subscribed)
{
    // 快速防抖：连续点关注/取消只发最后一次意图，避免连点触发风控。
    const QString action = subscribed ? QStringLiteral("关注歌手") : QStringLiteral("取消关注歌手");
    const auto auth = m_client->authGeneration();
    debounceWrite(QStringLiteral("follow:artist:") + num(id), [this, id, subscribed, action, auth] {
        if (auth != m_client->authGeneration())
            return;
        followWrite(subscribed ? QStringLiteral("artist/sub") : QStringLiteral("artist/unsub"),
                QJsonObject{{"artistId", num(id)},
                            {"artistIds", QStringLiteral("[%1]").arg(num(id))}},
                action, [this, id, subscribed] {
            const QString key = num(id);
            // A read sent before the write can still return the previous state.
            m_requests.begin(QStringLiteral("artistFollow:") + key);
            putKeyed("artistFollow", key, subscribed);
            updateSaved("savedArtists", id, subscribed);
            emit artistChanged(id, subscribed);
        });
    });
}

void Store::setAlbumSubscribed(double id, bool subscribed)
{
    const QString action = subscribed ? QStringLiteral("收藏专辑") : QStringLiteral("取消收藏专辑");
    debounceWrite(QStringLiteral("follow:album:") + num(id), [this, id, subscribed, action] {
        followWrite(subscribed ? QStringLiteral("album/sub") : QStringLiteral("album/unsub"),
                QJsonObject{{"id", num(id)}}, action, [this, id, subscribed] {
        const QString key = num(id);
        QVariantMap album = m_data.value("album").toMap().value(key).toMap();
        if (!album.isEmpty()) {
            album.insert("subscribed", subscribed);
            putKeyed("album", key, album);
        }
        m_cache.forget(QStringLiteral("album:") + num(id));
        updateSaved("savedAlbums", id, subscribed);
        emit albumChanged(id, subscribed);
    });
    });
}
