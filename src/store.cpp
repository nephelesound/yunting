#include "store.h"
#include "json_util.h"
#include "ncmclient.h"
#include "normalize.h"
#include "sdk/sdk_result.h"
#include "sdk/track.h"
#include "sdk/track_service.h"

#include <QDate>
#include <QEventLoop>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInformation>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <utility>

using namespace ncm;

namespace {
QVariant nullVariant() { return QVariant::fromValue(nullptr); }

QString failureMessage(NcmClient::Failure failure, const QJsonObject &body)
{
    switch (failure) {
    case NcmClient::Failure::None: return {};
    case NcmClient::Failure::Offline: return QStringLiteral("网络不可用，请稍后再试");
    case NcmClient::Failure::SessionExpired: return QStringLiteral("登录已过期，请重新登录");
    case NcmClient::Failure::DeviceRisk: {
        const QString msg = body.value("message").toString();
        return msg.isEmpty() ? QStringLiteral("设备被网易云风控，请更换设备或稍后再试") : msg;
    }
    case NcmClient::Failure::RateLimited: return QStringLiteral("操作太频繁，请稍后再试");
    case NcmClient::Failure::Rejected: break;
    }
    for (const char *key : {"message", "msg"})
        if (const QString msg = body.value(QLatin1String(key)).toString(); !msg.isEmpty()) return msg;
    return QStringLiteral("网易云没有接受这次操作");
}
} // namespace

QString Store::privacyMessage(const QJsonObject &body)
{
    const QString msg = body.value("message").toString(body.value("msg").toString());
    return msg.contains(QStringLiteral("隐私")) || msg.contains(QStringLiteral("无权限")) ? msg : QString();
}

Store::Store(NcmClient *client, QObject *parent, std::function<QDateTime()> clock)
    : QObject(parent), m_client(client), m_clock(std::move(clock)),
      m_cache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/queries.db")
{
    if (!m_clock) m_clock = [] { return QDateTime::currentDateTime(); };
    m_data = QVariantMap{
        {"toplists", QVariantList{}}, {"tracks", QVariantList{}}, {"hotSearches", QVariantList{}},
        {"playlist", QVariantMap{{"id", 0.0}, {"name", QString{}}, {"cover", QString{}}, {"description", QString{}}, {"count", 0.0}, {"plays", 0.0}}},
        {"search", QVariantMap{{"query", QString{}}, {"songs", QVariantList{}}, {"artists", QVariantList{}}, {"playlists", QVariantList{}}, {"albums", QVariantList{}}, {"mvs", QVariantList{}}}},
        {"comments", QVariantMap{{"songId", 0.0}, {"items", QVariantList{}}}},
        {"playlistComments", QVariantMap{{"playlistId", 0.0}, {"items", QVariantList{}}}},
    };
    for (const char *k : {"lyrics", "artist", "album", "mv", "user", "wiki", "song"}) m_data.insert(QLatin1String(k), QVariantMap{});
    for (const char *k : {
             "playlistCommentPage", "commentPage", "searchUsers", "searchRadios", "artistSongs",
             "inbox", "inboxThread", "listenTotal", "listenRealtime", "listenRank", "notifications",
             "userFollows", "userFolloweds", "userLevel", "userSubcount", "userEvents", "notices",
             "commentNotices", "forwards", "dynamicCover", "commentReplies", "playlistCommentReplies",
             "similarSongs", "similarPlaylists", "defaultSearch", "friendsListening", "lyricsNew",
             "searchSuggest", "newSongs", "newAlbums", "highqualityTags", "playlistCatalogue",
             "highquality", "recommendedMvs", "recommendedPrograms", "radio", "heartFrom"})
        m_data.insert(QLatin1String(k), nullVariant());

    m_personal = QVariantMap{
        {"likedIds", QVariantList{}}, {"mine", QVariantList{}}, {"subscribed", QVariantList{}}, {"playlists", QVariantList{}},
        {"fm", QVariantMap{{"tracks", QVariantList{}}}}, {"similar", QVariantMap{{"seed", nullVariant()}, {"tracks", QVariantList{}}}},
        {"playlistDetails", QVariantMap{}},
    };
    for (const char *k : {"account", "daily", "dailyHistory", "heart", "radar", "liked", "recent", "cloud",
                          "savedArtists", "savedAlbums", "savedMvs"})
        m_personal.insert(QLatin1String(k), nullVariant());
    m_emptyPersonal = m_personal;
    m_client->setCallbackContext(this);
    connect(&m_cache, &QueryCache::fetchFailed, this, [this](const QString &key) { emit requestFailed(key, QStringLiteral("请求失败，请稍后再试")); });
    connect(this, &Store::requestFailed, this, [](const QString &key, const QString &message) {
        const QString kind = key.section(u':', 0, 0);
        const bool redact = kind == QLatin1String("search") || kind == QLatin1String("searchUsers")
            || kind == QLatin1String("searchRadios") || kind == QLatin1String("searchSuggest");
        qWarning().noquote() << "request failed key=" << (redact ? kind + QStringLiteral(":<redacted>") : key) << "reason=" << message;
    });
    if (m_client->hasMusicU()) m_accountUid = m_cache.peek(QStringLiteral("screen:uid")).toDouble();
    restoreScreen();

    connect(m_client, &NcmClient::requestFinished, this, &Store::requestFinished);
    m_writeDebounce.setSingleShot(true); m_writeDebounce.setInterval(300);
    connect(&m_writeDebounce, &QTimer::timeout, this, &Store::flushDebouncedWrites);
    m_dailyTimer.setInterval(60 * 1000);
    connect(&m_dailyTimer, &QTimer::timeout, this, &Store::checkDailyRollover);
    m_dailyTimer.start();
    if (QNetworkInformation::loadDefaultBackend()) {
        m_netInfo = QNetworkInformation::instance();
        connect(m_netInfo, &QNetworkInformation::reachabilityChanged, this, &Store::connectionRegained);
        if (m_netInfo->reachability() == QNetworkInformation::Reachability::Disconnected) setOnline(false);
    }
}

void Store::connectionRegained()
{
    if (!m_netInfo || m_netInfo->reachability() != QNetworkInformation::Reachability::Online) return;
    if (m_online) { if (std::exchange(m_refreshOwed, false)) refresh(); return; }
    setOnline(true); m_refreshOwed = false; refresh();
}

QDate Store::dailyServiceDay(const QDateTime &now) { return now.time().hour() < 6 ? now.date().addDays(-1) : now.date(); }

void Store::checkDailyRollover()
{
    if (!m_client->hasMusicU() || m_sessionExpired) return;
    const QDateTime now = m_clock(); const QDate day = dailyServiceDay(now);
    if (day == m_dailyDay || (m_dailyTriedAt.isValid() && dailyServiceDay(m_dailyTriedAt) == day && m_dailyTriedAt.secsTo(now) < 10 * 60)) return;
    fetchDaily();
}

QString Store::personalKey() const { return m_client->hasMusicU() ? QStringLiteral("screen:personal") : QStringLiteral("screen:personal:anon"); }
QString Store::personalSlotKey(const QString &slot) const { return personalKey() + u':' + slot; }

StoreTrackList::StoreTrackList(QVariantList tracks, QObject *parent) : QAbstractListModel(parent), m_tracks(std::move(tracks)) {}
int StoreTrackList::count() const { return int((m_filterWords.isEmpty() ? m_tracks.size() : m_filteredIndices.size())); }
QString StoreTrackList::firstCover() const { return m_tracks.isEmpty() ? QString{} : m_tracks.first().toMap().value(QStringLiteral("cover")).toString(); }

void StoreTrackList::setFilter(const QString &filter)
{
    if (m_filter == filter) return;
    m_filter = filter;
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    const QStringList nextWords = filter.toLower().split(ws, Qt::SkipEmptyParts);
    if (nextWords == m_filterWords) return void(emit filterChanged());
    beginResetModel(); m_filterWords = nextWords; rebuildFilterIndices(); endResetModel();
    emit filterChanged(); emit countChanged();
}

int StoreTrackList::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : count(); }
QVariant StoreTrackList::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) return {};
    return (role == PositionRole || role == Qt::DisplayRole) ? QVariant(index.row()) : QVariant{};
}
QHash<int, QByteArray> StoreTrackList::roleNames() const { return {{PositionRole, "position"}}; }
int StoreTrackList::rawIndexForRow(int row) const
{
    if (row < 0) return -1;
    const auto &list = m_filterWords.isEmpty() ? m_tracks : QVariantList{};
    Q_UNUSED(list);
    return m_filterWords.isEmpty() ? (row < m_tracks.size() ? row : -1) : (row < m_filteredIndices.size() ? m_filteredIndices.at(row) : -1);
}

QVariantMap StoreTrackList::at(int row) const
{
    if (const int raw = rawIndexForRow(row); raw >= 0) return m_tracks.at(raw).toMap();
    return {{QStringLiteral("id"), 0.0}, {QStringLiteral("name"), QString{}}, {QStringLiteral("artist"), QString{}},
            {QStringLiteral("dur"), 0.0}, {QStringLiteral("fee"), 0.0}, {QStringLiteral("cover"), QString{}}};
}

int StoreTrackList::originalIndex(int row) const { return (row < 0 || m_filterWords.isEmpty() || row >= m_filteredIndices.size()) ? row : m_filteredIndices.at(row); }

int StoreTrackList::rowOfId(double songId) const
{
    if (songId <= 0) return -1;
    for (int row = 0, n = count(); row < n; ++row)
        if (const int raw = rawIndexForRow(row); raw >= 0 && m_tracks.at(raw).toMap().value(QStringLiteral("id")).toDouble() == songId) return row;
    return -1;
}

QVariantList StoreTrackList::shownTracks() const
{
    if (m_filterWords.isEmpty()) return m_tracks;
    QVariantList out; out.reserve(m_filteredIndices.size());
    for (int raw : m_filteredIndices) out.append(m_tracks.at(raw));
    return out;
}

void StoreTrackList::rebuildFilterIndices()
{
    m_filteredIndices.clear();
    if (m_filterWords.isEmpty()) return;
    for (int i = 0, n = int(m_tracks.size()); i < n; ++i) {
        const QVariantMap t = m_tracks.at(i).toMap();
        if (std::ranges::all_of(m_filterWords, [&](const QString &w) {
                for (const char *k : {"name", "alias", "artist", "album"})
                    if (t.value(QLatin1String(k)).toString().contains(w, Qt::CaseInsensitive)) return true;
                return false;
            }))
            m_filteredIndices.append(i);
    }
}

void StoreTrackList::syncTracks(const QVariantList &nextTracks)
{
    const int oldFull = int(m_tracks.size()), newFull = int(nextTracks.size());
    const QString oldCover = firstCover();
    if (m_filterWords.isEmpty() && oldFull > 0 && newFull >= oldFull) {
        bool prefix = true;
        for (int i = 0; i < oldFull && prefix; ++i)
            prefix = m_tracks.at(i).toMap().value(QStringLiteral("id")).toDouble() == nextTracks.at(i).toMap().value(QStringLiteral("id")).toDouble();
        if (prefix) {
            if (newFull > oldFull) {
                beginInsertRows(QModelIndex(), oldFull, newFull - 1); m_tracks = nextTracks; endInsertRows();
                emit fullCountChanged(); emit countChanged();
            } else {
                m_tracks = nextTracks; emit dataChanged(index(0), index(oldFull - 1));
            }
            if (firstCover() != oldCover) emit firstCoverChanged();
            return;
        }
    }
    beginResetModel(); m_tracks = nextTracks;
    if (!m_filterWords.isEmpty()) rebuildFilterIndices();
    endResetModel();
    if (oldFull != newFull) emit fullCountChanged();
    emit countChanged();
    if (firstCover() != oldCover) emit firstCoverChanged();
}

QObject *Store::createIndexModel(QObject *parent) { return new StoreIndexModel(parent ? parent : this); }

static QVariantMap stripTracksToHeader(QVariantMap map)
{
    const QVariantList tracks = map.take(QStringLiteral("tracks")).toList();
    map.insert(QStringLiteral("trackCount"), int(tracks.size()));
    map.insert(QStringLiteral("firstCover"), tracks.isEmpty() ? QString{} : tracks.first().toMap().value(QStringLiteral("cover")).toString());
    return map;
}

QVariantMap Store::slotHeader(const QString &scope, const QString &slot) const
{
    const QVariant raw = (scope == QLatin1String("d") ? m_data : m_personal).value(slot);
    return (!raw.isValid() || raw.isNull()) ? QVariantMap{} : stripTracksToHeader(raw.toMap());
}

QVariantMap Store::keyedHeader(const QString &scope, const QString &slot, const QString &id) const
{
    const QVariantMap all = (scope == QLatin1String("d") ? m_data : m_personal).value(slot).toMap();
    if (!all.contains(id)) return {};
    QVariantMap item = all.value(id).toMap();
    const bool hasTracks = item.contains(QStringLiteral("tracks"));
    QVariantMap out = stripTracksToHeader(std::move(item));
    out.insert(QStringLiteral("hasTracks"), hasTracks);
    return out;
}

QVariantList Store::tracksForKey(const QString &key) const
{
    for (const char *slot : {"liked", "daily", "radar", "similar", "recent", "cloud"})
        if (key == QLatin1String(slot)) return m_personal.value(QLatin1String(slot)).toMap().value(QStringLiteral("tracks")).toList();
    if (key == QLatin1String("hot")) return m_data.value(QStringLiteral("tracks")).toList();
    if (key.startsWith(QLatin1String("playlist:"))) return m_personal.value(QStringLiteral("playlistDetails")).toMap().value(key.mid(9)).toMap().value(QStringLiteral("tracks")).toList();
    if (key.startsWith(QLatin1String("album:"))) return m_data.value(QStringLiteral("album")).toMap().value(key.mid(6)).toMap().value(QStringLiteral("tracks")).toList();
    if (key.startsWith(QLatin1String("dailyHistory:"))) return m_personal.value(QStringLiteral("dailyHistory")).toMap().value(QStringLiteral("byDate")).toMap().value(key.mid(13)).toMap().value(QStringLiteral("tracks")).toList();
    return {};
}

QVariantList Store::tracksSlice(const QString &key, int limit) const
{
    if (limit <= 0) return {};
    const QVariantList all = tracksForKey(key);
    return all.size() <= limit ? all : all.mid(0, limit);
}

QObject *Store::createTrackList(const QString &key, QObject *parent)
{
    auto *list = new StoreTrackList(tracksForKey(key), parent ? parent : this);
    m_trackLists.append(qMakePair(key, QPointer<StoreTrackList>(list)));
    return list;
}

void Store::notifyTrackLists(const QString &slot, bool personalSide)
{
    for (qsizetype i = m_trackLists.size() - 1; i >= 0; --i) {
        StoreTrackList *model = m_trackLists.at(i).second.data();
        if (!model) { m_trackLists.removeAt(i); continue; }
        const QString &key = m_trackLists.at(i).first;
        const bool match = personalSide
            ? (key == slot || (slot == QLatin1String("playlistDetails") && key.startsWith(QLatin1String("playlist:")))
               || (slot == QLatin1String("dailyHistory") && key.startsWith(QLatin1String("dailyHistory:"))))
            : ((slot == QLatin1String("tracks") && key == QLatin1String("hot"))
               || (slot == QLatin1String("album") && key.startsWith(QLatin1String("album:"))));
        if (match) model->syncTracks(tracksForKey(key));
    }
}

void Store::notifyAllTrackLists()
{
    for (qsizetype i = m_trackLists.size() - 1; i >= 0; --i) {
        if (StoreTrackList *model = m_trackLists.at(i).second.data()) model->syncTracks(tracksForKey(m_trackLists.at(i).first));
        else m_trackLists.removeAt(i);
    }
}

void Store::restoreScreen()
{
    const auto overlay = [](QVariantMap &into, const QVariantMap &cached) {
        for (auto it = cached.constBegin(); it != cached.constEnd(); ++it) if (into.contains(it.key())) into.insert(it.key(), it.value());
    };
    const auto sameAccount = [this](double uid) { return !m_client->hasMusicU() || m_accountUid <= 0 || uid <= 0 || uid == m_accountUid; };
    static const QStringList screenKeys{QStringLiteral("toplists"), QStringLiteral("playlist"), QStringLiteral("tracks"), QStringLiteral("hotSearches")};
    QVariantMap cachedData = m_cache.peek(QStringLiteral("screen:data")).toMap();
    for (auto it = cachedData.begin(); it != cachedData.end();) it = screenKeys.contains(it.key()) ? std::next(it) : cachedData.erase(it);
    overlay(m_data, cachedData);
    for (const QString &key : screenKeys) if (const QVariant v = m_cache.peek(QStringLiteral("screen:data:") + key); v.isValid()) m_data.insert(key, v);

    QVariantMap cachedPersonal = m_cache.peek(personalKey()).toMap();
    cachedPersonal.remove(QStringLiteral("playlistDetails"));
    if (sameAccount(cachedPersonal.value(QStringLiteral("account")).toMap().value(QStringLiteral("id")).toDouble())) overlay(m_personal, cachedPersonal);
    if (sameAccount(m_cache.peek(personalSlotKey(QStringLiteral("account"))).toMap().value(QStringLiteral("id")).toDouble())) {
        for (auto it = m_personal.begin(); it != m_personal.end(); ++it) {
            if (it.key() == QLatin1String("playlistDetails")) continue;
            if (const QVariant v = m_cache.peek(personalSlotKey(it.key())); v.isValid()) it.value() = v;
        }
    }
    syncLikedIdsCache(); syncLikedCountCache();
}

void Store::put(const char *key, const QVariant &value, bool personalSide)
{
    const QString slot = QLatin1String(key);
    (personalSide ? m_personal : m_data).insert(slot, value);
    if (personalSide) {
        if (slot == QLatin1String("likedIds")) syncLikedIdsCache();
        else if (slot == QLatin1String("liked")) syncLikedCountCache();
        persistPersonalSlot(slot, value);
    } else persistScreenSlot(slot, value);
    notifyTrackLists(slot, personalSide);
    if (personalSide) { emit personalSlotChanged(slot); emit personalChanged(); }
    else { emit dataSlotChanged(slot); emit dataChanged(); }
}

void Store::putKeyed(const char *slot, const QString &id, const QVariant &value, bool personalSide)
{
    constexpr qsizetype kept = 8;
    const QString name = QLatin1String(slot);
    QVariantMap all = (personalSide ? m_personal : m_data).value(name).toMap();
    QStringList &order = m_keyedOrder[name];
    order.removeAll(id); order.append(id);
    while (order.size() > kept) all.remove(order.takeFirst());
    all.insert(id, value);
    put(slot, all, personalSide);
}

void Store::putPage(const char *key, QVariantMap page, bool append, bool personalSide, const char *itemsKey)
{
    if (append) {
        const QString itemsName = QLatin1String(itemsKey);
        QVariantList items = (personalSide ? m_personal : m_data).value(QLatin1String(key)).toMap().value(itemsName).toList();
        QSet<QString> seen;
        const auto idOf = [](const QVariant &v) {
            const QVariantMap m = v.toMap();
            return m.contains("key") ? m.value("key").toString() : m.value("id").toString() + u'|' + m.value("vid").toString();
        };
        for (const QVariant &item : std::as_const(items)) seen.insert(idOf(item));
        for (const QVariant &item : page.value(itemsName).toList()) if (!seen.contains(idOf(item))) items.append(item);
        page.insert(itemsName, items);
    }
    put(key, page, personalSide);
}

void Store::querySlot(const QString &key, const char *slot, std::function<void(QueryCache::Done)> fetch)
{
    const QString name = QLatin1String(slot);
    const quint64 token = m_requests.begin(name);
    m_cache.query(key, std::move(fetch), [this, slot, name, token](const QVariant &v) { if (m_requests.current(name, token)) put(slot, v, false); });
}

void Store::queryKeyedSlot(const QString &key, const char *slot, const QString &id, std::function<void(QueryCache::Done)> fetch)
{
    const QString name = QLatin1String(slot) + u':' + id;
    const quint64 token = m_requests.begin(name);
    m_cache.query(key, std::move(fetch), [this, slot, name, id, token](const QVariant &v) { if (m_requests.current(name, token)) putKeyed(slot, id, v); });
}

void Store::persistScreenSlot(const QString &slot, const QVariant &value)
{
    if (slot == QLatin1String("toplists") || slot == QLatin1String("playlist") || slot == QLatin1String("tracks") || slot == QLatin1String("hotSearches"))
        m_cache.remember(QStringLiteral("screen:data:") + slot, value);
}

void Store::persistPersonalSlot(const QString &slot, const QVariant &value)
{
    if (slot != QLatin1String("playlistDetails")) m_cache.remember(personalSlotKey(slot), value);
}

void Store::refresh()
{
    m_similarFired = false; m_similarSeed.clear(); m_heartSeedId = 0;
    fetchAnonymous(); fetchPublicPersonal();
    if (m_client->hasMusicU()) fetchAccount(); else fetchAnonymousPlaylists();
}

void Store::debounceWrite(const QString &key, std::function<void()> action) { m_debouncedWrites.insert(key, std::move(action)); m_writeDebounce.start(); }

void Store::flushDebouncedWrites()
{
    const auto actions = std::exchange(m_debouncedWrites, {});
    for (const auto &action : actions) action();
}

void Store::resetPersonal()
{
    m_debouncedWrites.clear(); m_writeDebounce.stop();
    m_requests.clear(); m_refilling.clear(); m_commentLikes.clear(); m_userPendants.clear(); m_userPendantInFlight.clear();
    for (const char *key : {"inbox", "inboxThread", "notifications", "userLevel", "userSubcount",
                            "listenTotal", "listenRealtime", "listenRank", "userFollows", "userFolloweds", "userEvents",
                            "notices", "commentNotices", "forwards", "dynamicCover", "friendsListening", "heartFrom",
                            "comments", "commentPage", "commentReplies"})
        put(key, nullVariant(), false);
    for (const char *key : {"artist", "album", "user", "wiki"}) { m_keyedOrder.remove(QLatin1String(key)); put(key, QVariantMap{}, false); }
    m_similarFired = false; m_similarSeed.clear(); m_heartSeedId = 0; m_cloudLoading = false; m_cloudComplete = false;
    m_keyedOrder.remove(QStringLiteral("playlistDetails")); m_personal = m_emptyPersonal; m_likedIdSet.clear();
    ++m_likedVersion; emit likedVersionChanged();
    if (m_likedCount != 0) { m_likedCount = 0; emit likedCountChanged(); }
    for (auto it = m_personal.cbegin(); it != m_personal.cend(); ++it) { persistPersonalSlot(it.key(), it.value()); emit personalSlotChanged(it.key()); }
    notifyAllTrackLists(); emit personalChanged();
}

void Store::logout()
{
    if (m_client->hasMusicU()) m_client->postWeapi("logout", {}, true, NcmClient::GetCallback{}, false);
    ++m_epoch; m_client->clearAuthCookies(); resetPersonal(); m_cache.clear(); setSessionExpired(false);
    m_likes.clear(); m_commentLikes.clear(); m_likeTouched.clear();
    m_accountUid = 0; m_similarFired = false; m_similarSeed.clear(); m_heartSeedId = 0;
    refresh(); emit loggedOut();
}

void Store::requestFinished(bool ok, bool networkFailure)
{
    if (networkFailure) { setOnline(false); m_refreshOwed = true; return; }
    setOnline(true);
    if (ok && std::exchange(m_refreshOwed, false)) refresh();
}

void Store::setOnline(bool online) { if (m_online != online) { m_online = online; emit onlineChanged(); } }
void Store::setSessionExpired(bool expired) { if (m_sessionExpired != expired) { m_sessionExpired = expired; emit sessionExpiredChanged(); } }
void Store::markSessionExpired() { setSessionExpired(true); }

void Store::verifySession()
{
    if (!m_client->hasMusicU() || m_sessionExpired || m_verifyInFlight) return;
    const QDateTime now = m_clock();
    if (m_verifyTriedAt.isValid() && m_verifyTriedAt.secsTo(now) < 30) return;
    m_verifyTriedAt = now;
    m_verifyInFlight = true;
    fetchAlways(QStringLiteral("api/nuser/account/get"), {}, true, [this](const QJsonDocument &doc, bool ok) {
        m_verifyInFlight = false;
        if (!ok) return;
        const int code = doc.object().value(QStringLiteral("code")).toInt(200);
        if (code != 200 && code != 301) return;
        const double uid = body(doc).value(QStringLiteral("profile")).toObject().value(QStringLiteral("userId")).toDouble();
        if (uid <= 0) setSessionExpired(true);
    });
}

QString Store::requestFailure(const QJsonDocument &doc, bool ok)
{
    return requestFailure(NcmClient::Response{doc, !doc.isNull(), ok, false, ok ? 200 : 400});
}

QString Store::requestFailure(const NcmClient::Response &response)
{
    const NcmClient::Failure failure = NcmClient::failureOf(response);
    if (failure == NcmClient::Failure::None) return {};
    if (failure == NcmClient::Failure::SessionExpired) setSessionExpired(true);
    return failureMessage(failure, response.doc.object());
}

QString Store::requestFailure(const ncm::sdk::Error &error, const QString &fallback)
{
    if (error.kind == ncm::sdk::ErrorKind::Parse || error.kind == ncm::sdk::ErrorKind::InvalidRequest) return fallback;
    QJsonObject payload;
    if (error.kind == ncm::sdk::ErrorKind::Api) {
        payload.insert(QStringLiteral("code"), error.code);
        if (!error.message.isEmpty()) payload.insert(QStringLiteral("message"), error.message);
    }
    const QString message = requestFailure(NcmClient::Response{
        QJsonDocument(payload), true, error.kind != ncm::sdk::ErrorKind::Api || error.httpStatus < 400,
        error.kind == ncm::sdk::ErrorKind::Network, error.httpStatus});
    return message.isEmpty() ? fallback : message;
}

void Store::fetchAlways(const QString &path, const QUrlQuery &q, bool personal, NcmClient::GetCallback callback)
{
    ++m_pending;
    const quint64 epoch = m_epoch;
    m_client->get(path, q, personal, [this, callback, epoch](const QJsonDocument &doc, bool ok) {
        if (epoch == m_epoch) callback(doc, ok);
        if (--m_pending == 0) emit settled();
    });
}

void Store::fetch(const QString &path, const QUrlQuery &q, bool personal, NcmClient::GetCallback callback, bool acceptNotLoggedIn)
{
    fetchAlways(path, q, personal, [callback, acceptNotLoggedIn](const QJsonDocument &doc, bool ok) {
        const QJsonValue code = doc.object().value("code");
        if (ok && (code.isUndefined() || code.toInt() == 200 || (acceptNotLoggedIn && code.toInt() == 301))) callback(doc, ok);
    });
}

namespace {
struct PlaylistTracks {
    QHash<double, QVariantMap> tracks;
    QList<double> ids;
    QList<double> missing;
    bool valid = false;
};

PlaylistTracks preparePlaylist(const QJsonObject &playlist, const QJsonArray &privileges)
{
    const auto parsed = sdk::parseTracks(arr(playlist, "tracks"), privileges);
    if (!parsed) return {};
    PlaylistTracks result;
    result.valid = true;
    const auto trackIds = arr(playlist, "trackIds");
    result.tracks.reserve(parsed.value->size());
    result.ids.reserve(trackIds.isEmpty() ? parsed.value->size() : trackIds.size());
    for (const auto &track : *parsed.value) {
        result.tracks.insert(double(track.id), sdk::trackToVariantMap(track));
        if (trackIds.isEmpty()) result.ids.append(double(track.id));
    }
    for (const QJsonValue &v : trackIds) {
        const double id = v.toObject().value("id").toDouble();
        result.ids.append(id);
        if (!result.tracks.contains(id)) result.missing.append(id);
    }
    return result;
}
} // namespace

void Store::fetchPlaylistTracks(double id, bool personal, TracksCallback callback)
{
    fetchAlways("api/v6/playlist/detail", query({{"id", num(id)}, {"n", "1000"}, {"s", "8"}}), personal,
                [this, personal, callback](const QJsonDocument &doc, bool ok) {
        const QJsonValue code = doc.object().value("code");
        const QJsonObject playlist = body(doc).value("playlist").toObject();
        if (!ok || (!code.isUndefined() && code.toInt() != 200) || playlist.isEmpty()) return callback({}, {}, false);
        ++m_pending;
        const quint64 epoch = m_epoch;
        QtConcurrent::run(preparePlaylist, playlist, arr(body(doc), "privileges")).then(this,
            [this, epoch, playlist, personal, callback](const PlaylistTracks &result) {
                if (epoch == m_epoch) {
                    const auto finish = [result, playlist, callback](const QHash<double, QVariantMap> &details, bool success) {
                        if (!success) return callback({}, playlist, false);
                        QVariantList ordered;
                        ordered.reserve(result.ids.size());
                        for (double id : result.ids) {
                            const auto it = result.tracks.constFind(id);
                            if (it != result.tracks.cend()) ordered.append(*it);
                            else if (details.contains(id)) ordered.append(details.value(id));
                        }
                        callback(ordered, playlist, true);
                    };
                    if (result.missing.isEmpty()) finish({}, result.valid);
                    else fetchSongDetails(result.missing, personal, finish);
                }
                if (--m_pending == 0) emit settled();
            });
    });
}

void Store::fetchSongDetails(const QList<double> &ids, bool personal,
                             std::function<void(const QHash<double, QVariantMap> &, bool)> callback)
{
    if (ids.isEmpty()) return callback({}, true);
    QList<qint64> songIds; songIds.reserve(ids.size());
    for (double id : ids) songIds.append(qint64(id));
    ++m_pending;
    const quint64 epoch = m_epoch;
    sdk::fetchSongDetails(*m_client, songIds, personal, this,
        [this, epoch, callback = std::move(callback)](sdk::Result<QList<sdk::Track>> result) {
        if (epoch == m_epoch) {
            QHash<double, QVariantMap> tracks;
            if (result) for (const sdk::Track &t : *result.value) tracks.insert(double(t.id), sdk::trackToVariantMap(t));
            callback(tracks, result.ok());
        }
        if (--m_pending == 0) emit settled();
    });
}

void Store::waitForInitial()
{
    refresh();
    if (m_pending <= 0) return;
    QEventLoop loop;
    QTimer::singleShot(30 * 1000, &loop, &QEventLoop::quit);
    connect(this, &Store::settled, &loop, &QEventLoop::quit);
    loop.exec();
}
