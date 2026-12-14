#include "store.h"
#include "json_util.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <algorithm>

using namespace ncm;

namespace {
QString encodeUri(const QString &v) { return QString::fromUtf8(QUrl::toPercentEncoding(v, QByteArray(";/?:@&=+$,#-_.!~*'()"))); }

QString defaultImportName(const QString &name)
{
    const QString t = name.trimmed();
    return t.isEmpty() ? QStringLiteral("导入音乐 %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"))) : t;
}

QVariantList reorderByIdList(const QVariantList &source, const QVariantList &wantedIds)
{
    QHash<double, QVariant> byId; byId.reserve(source.size());
    for (const QVariant &v : source) byId.tryEmplace(v.toMap().value(QStringLiteral("id")).toDouble(), v);
    QVariantList ordered; ordered.reserve(source.size());
    QSet<double> seen; seen.reserve(source.size());
    for (const QVariant &w : wantedIds) {
        const double id = w.toDouble();
        if (const auto it = byId.constFind(id); it != byId.constEnd() && !seen.contains(id)) { ordered.append(*it); seen.insert(id); }
    }
    for (const QVariant &v : source)
        if (const double id = v.toMap().value(QStringLiteral("id")).toDouble(); !seen.contains(id)) { ordered.append(v); seen.insert(id); }
    return ordered;
}
} // namespace

void Store::playlistWrite(const QString &path, const QJsonObject &payload, const QString &action,
                          std::function<void(const QJsonObject &)> onSuccess)
{
    if (!m_client->hasMusicU()) return void(emit playlistActionFailed(action, QStringLiteral("登录后才能修改歌单")));
    const quint64 epoch = m_epoch;
    m_client->postWeapi(path, payload, true, [this, epoch, action, onSuccess](const NcmClient::Response &r) {
        if (epoch != m_epoch) return;
        if (const QString failure = requestFailure(r); failure.isEmpty()) onSuccess(r.doc.object());
        else emit playlistActionFailed(action, failure);
    });
}

void Store::mutatePlaylists(double id, const std::function<int(QVariantMap &, bool)> &mutate)
{
    for (const char *key : {"playlists", "mine", "subscribed"}) {
        QVariantList cards = m_personal.value(QLatin1String(key)).toList();
        bool changed = false;
        for (qsizetype i = cards.size() - 1; i >= 0; --i) {
            QVariantMap card = cards.at(i).toMap();
            if (card.value("id").toDouble() != id) continue;
            if (const int act = mutate(card, false); act < 0) { cards.removeAt(i); changed = true; }
            else if (act > 0) { cards[i] = card; changed = true; }
        }
        if (changed) put(key, cards, true);
    }
    const QString key = num(id);
    QVariantMap details = m_personal.value("playlistDetails").toMap();
    if (details.contains(key)) {
        QVariantMap detail = details.value(key).toMap();
        if (const int act = mutate(detail, true); act < 0) {
            details.remove(key);
            m_keyedOrder[QStringLiteral("playlistDetails")].removeAll(key);
            put("playlistDetails", details, true);
        } else if (act > 0) {
            details.insert(key, detail);
            put("playlistDetails", details, true);
        }
    }
    m_cache.forget(QStringLiteral("playlist:") + key);
    emit playlistChanged(id);
}

void Store::updatePlaylistContainers(double id, const QString &field, const QVariant &value)
{
    mutatePlaylists(id, [&](QVariantMap &c, bool) { c.insert(field, value); return 1; });
}

void Store::createPlaylist(const QString &name, bool privatePlaylist)
{
    playlistWrite(QStringLiteral("playlist/create"),
                  {{"name", name}, {"privacy", privatePlaylist ? QStringLiteral("10") : QStringLiteral("0")}, {"type", QStringLiteral("NORMAL")}},
                  QStringLiteral("创建歌单"), [this, name](const QJsonObject &resp) {
        double id = resp.value("id").toDouble();
        if (id <= 0) id = resp.value("playlist").toObject().value("id").toDouble();
        if (id <= 0) return void(emit playlistActionFailed(QStringLiteral("创建歌单"), QStringLiteral("接口没有返回歌单 id")));
        QVariantList mine = m_personal.value("mine").toList();
        mine.prepend(QVariantMap{{"id", id}, {"name", name}, {"cover", QString{}}, {"count", 0.0}, {"reason", QString{}}});
        put("mine", mine, true);
        emit playlistCreated(id, name);
    });
}

void Store::setPlaylistSubscribed(const QVariantMap &playlist, bool subscribed)
{
    const double id = playlist.value("id").toDouble();
    if (!(id > 0)) return;
    const QString action = subscribed ? QStringLiteral("收藏歌单") : QStringLiteral("取消收藏歌单");
    debounceWrite(QStringLiteral("subscribe:playlist:") + num(id), [this, id, playlist, subscribed, action] {
        playlistWrite(subscribed ? QStringLiteral("playlist/subscribe") : QStringLiteral("playlist/unsubscribe"),
                      {{"id", num(id)}}, action, [this, id, playlist, subscribed](const QJsonObject &) {
            QVariantList lists = m_personal.value("subscribed").toList();
            lists.removeIf([id](const QVariant &v) { return v.toMap().value("id").toDouble() == id; });
            if (subscribed) lists.prepend(playlist);
            put("subscribed", lists, true);
            m_cache.forget(QStringLiteral("playlist:") + num(id));
            emit playlistChanged(id);
        });
    });
}

void Store::addSongToPlaylist(double playlistId, double songId)
{
    playlistWrite(QStringLiteral("playlist/manipulate/tracks"),
                  {{"op", QStringLiteral("add")}, {"pid", num(playlistId)}, {"trackIds", QStringLiteral("[%1]").arg(num(songId))}, {"imme", QStringLiteral("true")}},
                  QStringLiteral("添加歌曲"), [this, playlistId, songId](const QJsonObject &) {
        const QVariantMap track = trackById(songId);
        bool stale = false;
        mutatePlaylists(playlistId, [&](QVariantMap &c, bool isDetail) {
            QVariantList list = c.value("tracks").toList();
            for (const QVariant &t : std::as_const(list)) if (t.toMap().value("id").toDouble() == songId) return 0;
            if (!track.isEmpty() && (isDetail || !list.isEmpty() || c.value("count").toDouble() == 0)) {
                list.append(track); c.insert("tracks", list); c.insert("count", std::max(0.0, c.value("count").toDouble()) + 1);
                return 1;
            }
            stale = true; return 0;
        });
        if (stale) requestPlaylist(QStringLiteral("playlist:") + num(playlistId), playlistId);
    });
}

void Store::removeSongFromPlaylist(double playlistId, double songId)
{
    playlistWrite(QStringLiteral("playlist/manipulate/tracks"),
                  {{"op", QStringLiteral("del")}, {"pid", num(playlistId)}, {"trackIds", QStringLiteral("[%1]").arg(num(songId))}, {"imme", QStringLiteral("true")}},
                  QStringLiteral("移出歌单"), [this, playlistId, songId](const QJsonObject &) {
        mutatePlaylists(playlistId, [songId](QVariantMap &c, bool) {
            QVariantList list = c.value("tracks").toList();
            if (list.removeIf([songId](const QVariant &v) { return v.toMap().value("id").toDouble() == songId; }) == 0) return 0;
            c.insert("tracks", list); c.insert("count", std::max(0.0, c.value("count").toDouble() - 1));
            return 1;
        });
    });
}

void Store::renamePlaylist(double id, const QString &name)
{
    playlistWrite(QStringLiteral("playlist/update/name"), {{"id", num(id)}, {"name", name}}, QStringLiteral("重命名歌单"),
                  [this, id, name](const QJsonObject &) { updatePlaylistContainers(id, QStringLiteral("name"), name); });
}

void Store::setPlaylistDescription(double id, const QString &description)
{
    playlistWrite(QStringLiteral("playlist/desc/update"), {{"id", num(id)}, {"desc", description}}, QStringLiteral("更新歌单描述"),
                  [this, id, description](const QJsonObject &) { updatePlaylistContainers(id, QStringLiteral("description"), description); });
}

void Store::setPlaylistPrivacy(double id, bool privatePlaylist)
{
    const QString privacy = privatePlaylist ? QStringLiteral("10") : QStringLiteral("0");
    playlistWrite(QStringLiteral("playlist/update/privacy"), {{"id", num(id)}, {"privacy", privacy}}, QStringLiteral("修改歌单隐私"),
                  [this, id, privacy](const QJsonObject &) { updatePlaylistContainers(id, QStringLiteral("privacy"), privacy); });
}

void Store::setPlaylistTags(double id, const QStringList &tags)
{
    QStringList cleaned;
    for (const QString &tag : tags) if (const QString v = tag.trimmed(); !v.isEmpty()) cleaned.append(v);
    playlistWrite(QStringLiteral("playlist/tags/update"), {{"id", num(id)}, {"tags", cleaned.join(u',')}}, QStringLiteral("更新歌单标签"),
                  [this, id, cleaned](const QJsonObject &) { updatePlaylistContainers(id, QStringLiteral("tags"), QVariantList(cleaned.cbegin(), cleaned.cend())); });
}

void Store::startPlaylistImport(const QString &playlistName, const QJsonArray &songs)
{
    playlistWrite(QStringLiteral("playlist/import/name/task/create"),
                  {{"songs", QString::fromUtf8(QJsonDocument(songs).toJson(QJsonDocument::Compact))}, {"playlistName", playlistName}},
                  QStringLiteral("导入歌单"), [this](const QJsonObject &resp) {
        const double taskId = resp.value(QStringLiteral("data")).toObject().value(QStringLiteral("taskId")).toDouble();
        if (taskId <= 0) emit playlistActionFailed(QStringLiteral("导入歌单"), QStringLiteral("接口没有返回任务 id"));
        else emit playlistImportStarted(taskId);
    });
}

void Store::importPlaylistFromText(const QString &text, const QString &name)
{
    if (text.trimmed().isEmpty()) return void(emit playlistActionFailed(QStringLiteral("导入歌单"), QStringLiteral("导入内容为空")));
    const QString playlistName = defaultImportName(name);
    startPlaylistImport(playlistName, {QJsonObject{{"name", playlistName}, {"type", QString()},
                                                   {"url", encodeUri(QStringLiteral("rpc://playlist/import?text=") + text)}}});
}

void Store::importPlaylistFromLinks(const QVariantList &links, const QString &name)
{
    QJsonArray songs;
    const QString playlistName = defaultImportName(name);
    for (const QVariant &value : links)
        if (const QString url = value.toString().trimmed(); !url.isEmpty())
            songs.append(QJsonObject{{"name", playlistName}, {"type", QString()}, {"url", encodeUri(url)}});
    if (songs.isEmpty()) return void(emit playlistActionFailed(QStringLiteral("导入歌单"), QStringLiteral("没有可导入的链接")));
    startPlaylistImport(playlistName, songs);
}

void Store::deletePlaylist(double id)
{
    playlistWrite(QStringLiteral("playlist/remove"), {{"ids", QStringLiteral("[%1]").arg(num(id))}},
                  QStringLiteral("删除歌单"), [this, id](const QJsonObject &) { mutatePlaylists(id, [](QVariantMap &, bool) { return -1; }); });
}

void Store::reorderPlaylistTracks(double playlistId, const QVariantList &trackIds)
{
    QStringList encodedIds; encodedIds.reserve(trackIds.size());
    for (const QVariant &v : trackIds) encodedIds.append(num(v.toDouble()));
    playlistWrite(QStringLiteral("playlist/manipulate/tracks"),
                  {{"op", QStringLiteral("update")}, {"pid", num(playlistId)}, {"trackIds", QLatin1Char('[') + encodedIds.join(u',') + QLatin1Char(']')}},
                  QStringLiteral("调整歌曲顺序"), [this, playlistId, trackIds](const QJsonObject &) {
        mutatePlaylists(playlistId, [&](QVariantMap &c, bool isDetail) {
            const QVariantList list = c.value("tracks").toList();
            if (!isDetail && list.isEmpty()) return 0;
            c.insert("tracks", reorderByIdList(list, trackIds));
            return 1;
        });
    });
}

void Store::reorderPlaylists(const QVariantList &ids)
{
    QJsonArray order; for (const QVariant &v : ids) order.append(v.toDouble());
    playlistWrite(QStringLiteral("playlist/order/update"), {{"ids", QString::fromUtf8(QJsonDocument(order).toJson(QJsonDocument::Compact))}},
                  QStringLiteral("调整歌单顺序"), [this, ids](const QJsonObject &) {
        put("mine", reorderByIdList(m_personal.value("mine").toList(), ids), true);
        emit playlistChanged(0);
    });
}
