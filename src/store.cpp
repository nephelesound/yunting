#include "store.h"
#include "json_util.h"
#include "ncmclient.h"
#include "normalize.h"
#include "sdk/sdk_result.h"
#include "sdk/track.h"
#include "sdk/track_service.h"

#include <QDate>
#include <QEventLoop>
#include <algorithm>
#include <cmath>
#include <QHash>
#include <QNetworkInformation>
#include <QSet>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>
#include <QUrlQuery>
#include <utility>

using namespace ncm;

namespace {
QVariant nullVariant() { return QVariant::fromValue(nullptr); }

// 每种失败一句话：发生了什么 + 该做什么。只有「拒绝」用网易云自己的 message：
// 它本来就是给用户看的中文，而且是唯一知道具体原因的一方（歌单重名、这首歌不能收藏…）
QString failureMessage(NcmClient::Failure failure, const QJsonObject &body)
{
    switch (failure) {
    case NcmClient::Failure::None:
        return {};
    case NcmClient::Failure::Offline:
        return QStringLiteral("网络不可用，请稍后再试");
    case NcmClient::Failure::SessionExpired:
        return QStringLiteral("登录已过期，请重新登录");
    case NcmClient::Failure::DeviceRisk: {
        const QString message = body.value("message").toString();
        return message.isEmpty() ? QStringLiteral("设备被网易云风控，请更换设备或稍后再试") : message;
    }
    case NcmClient::Failure::RateLimited:
        return QStringLiteral("操作太频繁，请稍后再试");
    case NcmClient::Failure::Rejected:
        break;
    }
    for (const char *key : {"message", "msg"}) {
        const QString message = body.value(QLatin1String(key)).toString();
        if (!message.isEmpty())
            return message;
    }
    return QStringLiteral("网易云没有接受这次操作");
}
} // namespace

QString Store::privacyMessage(const QJsonObject &body)
{
    const QString message = body.value("message").toString(body.value("msg").toString());
    return message.contains(QStringLiteral("隐私")) || message.contains(QStringLiteral("无权限"))
        ? message : QString();
}

Store::Store(NcmClient *client, QObject *parent, std::function<QDateTime()> clock)
    : QObject(parent), m_client(client), m_clock(std::move(clock)),
      m_cache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/queries.db")
{
    if (!m_clock)
        m_clock = [] { return QDateTime::currentDateTime(); };

    // 骨架先就位：形状永远完整，QML 绑定不会踩到缺键（值本身仍可为 null / 空表）
    m_data = QVariantMap{
        {"toplists", QVariantList{}},
        {"playlist", QVariantMap{{"id", 0.0}, {"name", QString{}}, {"cover", QString{}},
                                 {"description", QString{}}, {"count", 0.0}, {"plays", 0.0}}},
        {"tracks", QVariantList{}},
        {"lyrics", QVariantMap{}},   // <songId> → { lines, pureMusic }，最近几首
        {"search", QVariantMap{{"query", QString{}}, {"songs", QVariantList{}},
                               {"artists", QVariantList{}}, {"playlists", QVariantList{}},
                               {"albums", QVariantList{}}, {"mvs", QVariantList{}}}},
        {"hotSearches", QVariantList{}},
        {"comments", QVariantMap{{"songId", 0.0}, {"items", QVariantList{}}}},
        // 歌单评论：{ playlistId, offsets/total/more/items }；初始空/ null
        {"playlistComments", QVariantMap{{"playlistId", 0.0}, {"items", QVariantList{}}}},
        {"playlistCommentPage", nullVariant()},
        // 全部评论分页：{ songId, offset, total, more, items }；初始 null
        {"commentPage", nullVariant()},
        {"searchUsers", nullVariant()},
        {"searchRadios", nullVariant()},
        // 按需详情按 id 存：data.<kind>[<id>]，只留最近 8 个 id；结构与 snapshot.py 保持一致
        {"artist", QVariantMap{}},
        {"artistSongs", nullVariant()},
        {"album", QVariantMap{}},
        {"mv", QVariantMap{}},
        {"user", QVariantMap{}},
        {"wiki", QVariantMap{}},
        {"song", QVariantMap{}},   // <songId> → Track，最近 8 首
        // 只读信箱：私密数据只进内存，不写首屏快照
        {"inbox", nullVariant()},
        {"inboxThread", nullVariant()},
        {"listenTotal", nullVariant()},
        {"listenRealtime", nullVariant()},
        {"listenRank", nullVariant()},
        {"notifications", nullVariant()},
        {"userFollows", nullVariant()},
        {"userFolloweds", nullVariant()},
        {"userLevel", nullVariant()},
        {"userSubcount", nullVariant()},
        {"userEvents", nullVariant()},
        {"notices", nullVariant()},
        {"commentNotices", nullVariant()},
        {"forwards", nullVariant()},
        {"dynamicCover", nullVariant()},
        {"commentReplies", nullVariant()},
        {"playlistCommentReplies", nullVariant()},
        {"similarSongs", nullVariant()},
        {"similarPlaylists", nullVariant()},
        {"defaultSearch", nullVariant()},
        {"friendsListening", nullVariant()},
        {"lyricsNew", nullVariant()},
        // 匿名发现：形状见 docs/API-FRONTEND.md「已实现的新增数据槽」。没取之前是 null，[] 是取到了但为空
        {"searchSuggest", nullVariant()},
        {"newSongs", nullVariant()},
        {"newAlbums", nullVariant()},
        {"highqualityTags", nullVariant()},
        {"playlistCatalogue", nullVariant()},
        {"highquality", nullVariant()},
        {"recommendedMvs", nullVariant()},
        {"recommendedPrograms", nullVariant()},
        {"radio", nullVariant()},
        {"heartFrom", nullVariant()},
    };
    m_personal = QVariantMap{
        {"account", nullVariant()},
        {"daily", nullVariant()},
        {"dailyHistory", nullVariant()},
        {"heart", nullVariant()},
        {"radar", nullVariant()},
        {"liked", nullVariant()},
        {"likedIds", QVariantList{}},
        {"mine", QVariantList{}},
        {"recent", nullVariant()},
        {"cloud", nullVariant()},
        {"subscribed", QVariantList{}},
        {"playlists", QVariantList{}},
        {"fm", QVariantMap{{"tracks", QVariantList{}}}},
        {"similar", QVariantMap{{"seed", nullVariant()}, {"tracks", QVariantList{}}}},
        {"playlistDetails", QVariantMap{}},
        {"savedArtists", nullVariant()},
        {"savedAlbums", nullVariant()},
        {"savedMvs", nullVariant()},
    };
    m_emptyPersonal = m_personal;
    m_client->setCallbackContext(this);
    // QueryCache 的失败只在这里汇总成 QML 可消费的通用失败信号；成功仍走 dataChanged
    connect(&m_cache, &QueryCache::fetchFailed, this, [this](const QString &key) {
        emit requestFailed(key, QStringLiteral("请求失败，请稍后再试"));
    });
    // 失败日志：key 足够定位，但搜索 key 带用户输入，不能原样写进日志。
    connect(this, &Store::requestFailed, this, [](const QString &key, const QString &message) {
        const QString kind = key.section(u':', 0, 0);
        const QString safe = (kind == QLatin1String("search") || kind == QLatin1String("searchUsers")
                              || kind == QLatin1String("searchRadios")
                              || kind == QLatin1String("searchSuggest"))
            ? kind + QStringLiteral(":<redacted>") : key;
        qWarning().noquote() << "request failed key=" << safe << "reason=" << message;
    });
    // 换账号检测只认 userId：昵称会重复（「音乐爱好者」），不能当身份。
    // 先读它，恢复个人缓存时才能丢掉属于另一个账号的快照。
    if (m_client->hasMusicU())
        m_accountUid = m_cache.peek(QStringLiteral("screen:uid")).toDouble();
    restoreScreen();

    connect(m_client, &NcmClient::requestFinished, this, &Store::requestFinished);
    m_writeDebounce.setSingleShot(true);
    m_writeDebounce.setInterval(300);
    connect(&m_writeDebounce, &QTimer::timeout, this, &Store::flushDebouncedWrites);
    // 每日推荐在 6:00 换日：挂过换日点的客户端自己重取。对的是墙钟而不是定一个 6:00 的
    // 闹钟——单次定时器走单调时钟，睡眠跨过 6:00 后会在醒来时再等完剩余时间。
    m_dailyTimer.setInterval(60 * 1000);
    connect(&m_dailyTimer, &QTimer::timeout, this, &Store::checkDailyRollover);
    m_dailyTimer.start();
    // 系统说网络恢复（离线→在线沿）：还上离线期间欠的那次刷新
    if (QNetworkInformation::loadDefaultBackend()) {
        m_netInfo = QNetworkInformation::instance();
        connect(m_netInfo, &QNetworkInformation::reachabilityChanged, this, &Store::connectionRegained);
        if (m_netInfo->reachability() == QNetworkInformation::Reachability::Disconnected)
            setOnline(false);
    }
}

// 离线→在线：QNetworkInformation 报告恢复，或（后端不可用时）下一个请求成功。
// m_refreshOwed 保证每次离线期间只补拉一次，两个来源谁先到谁还，不循环刷新。
void Store::connectionRegained()
{
    if (!m_netInfo || m_netInfo->reachability() != QNetworkInformation::Reachability::Online)
        return;
    if (m_online) {
        // 迟到的 Online 沿（请求成功已把 online 翻回 true）：按欠账处理，不重复刷
        if (m_refreshOwed) {
            m_refreshOwed = false;
            refresh();
        }
        return;
    }
    setOnline(true);
    m_refreshOwed = false;
    refresh();
}

// 每日推荐在 6:00 换日（界面上的文案也是这么写的）：0:00–5:59 取到的仍是前一天的列表。
QDate Store::dailyServiceDay(const QDateTime &now)
{
    const QDate date = now.date();
    return now.time().hour() < 6 ? date.addDays(-1) : date;
}

// 每分钟对墙钟：手里的列表不是这个服务日的就重取。睡眠或改时区后醒来，最多一分钟就能补上；
// 这一天已经试过却没取到（服务器出错、限流），隔 10 分钟再试，不每分钟打一次
void Store::checkDailyRollover()
{
    if (!m_client->hasMusicU() || m_sessionExpired)
        return;
    const QDateTime now = m_clock();
    const QDate day = dailyServiceDay(now);
    if (day == m_dailyDay)
        return;
    if (m_dailyTriedAt.isValid() && dailyServiceDay(m_dailyTriedAt) == day && m_dailyTriedAt.secsTo(now) < 10 * 60)
        return;
    fetchDaily();
}

// 上次的首屏值先放上（只放骨架里有的键，旧版本缓存里多出来的字段不带进来）。
// 个人部分按会话分开存：登录与匿名各一份，互不覆盖；换了账号由 fetchAccount 发现并清掉
QString Store::personalKey() const
{
    return m_client->hasMusicU() ? QStringLiteral("screen:personal") : QStringLiteral("screen:personal:anon");
}

QString Store::personalSlotKey(const QString &slot) const
{
    return personalKey() + u':' + slot;
}

StoreTrackList::StoreTrackList(QVariantList tracks, QObject *parent)
    : QAbstractListModel(parent), m_tracks(std::move(tracks))
{
}

int StoreTrackList::count() const
{
    return m_filterWords.isEmpty() ? static_cast<int>(m_tracks.size())
                                   : static_cast<int>(m_filteredIndices.size());
}

QString StoreTrackList::firstCover() const
{
    if (m_tracks.isEmpty())
        return {};
    return m_tracks.first().toMap().value(QStringLiteral("cover")).toString();
}

void StoreTrackList::setFilter(const QString &filter)
{
    if (m_filter == filter)
        return;
    m_filter = filter;
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    const QStringList nextWords = filter.toLower().split(ws, Qt::SkipEmptyParts);
    if (nextWords == m_filterWords) {
        emit filterChanged();
        return;
    }
    beginResetModel();
    m_filterWords = nextWords;
    rebuildFilterIndices();
    endResetModel();
    emit filterChanged();
    emit countChanged();
}

int StoreTrackList::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant StoreTrackList::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= count())
        return {};
    if (role == PositionRole || role == Qt::DisplayRole)
        return index.row();
    return {};
}

QHash<int, QByteArray> StoreTrackList::roleNames() const
{
    return {{PositionRole, "position"}};
}

int StoreTrackList::rawIndexForRow(int row) const
{
    if (row < 0)
        return -1;
    if (m_filterWords.isEmpty())
        return row < m_tracks.size() ? row : -1;
    return row < m_filteredIndices.size() ? m_filteredIndices.at(row) : -1;
}

QVariantMap StoreTrackList::at(int row) const
{
    const int raw = rawIndexForRow(row);
    if (raw >= 0)
        return m_tracks.at(raw).toMap();
    return {
        {QStringLiteral("id"), 0.0},
        {QStringLiteral("name"), QString{}},
        {QStringLiteral("artist"), QString{}},
        {QStringLiteral("dur"), 0.0},
        {QStringLiteral("fee"), 0.0},
        {QStringLiteral("cover"), QString{}},
    };
}

int StoreTrackList::originalIndex(int row) const
{
    if (row < 0)
        return row;
    if (m_filterWords.isEmpty())
        return row;
    return row < m_filteredIndices.size() ? m_filteredIndices.at(row) : row;
}

int StoreTrackList::rowOfId(double songId) const
{
    if (songId <= 0)
        return -1;
    const int n = count();
    for (int row = 0; row < n; ++row) {
        const int raw = rawIndexForRow(row);
        if (raw >= 0 && m_tracks.at(raw).toMap().value(QStringLiteral("id")).toDouble() == songId)
            return row;
    }
    return -1;
}

QVariantList StoreTrackList::shownTracks() const
{
    if (m_filterWords.isEmpty())
        return m_tracks;
    QVariantList out;
    out.reserve(m_filteredIndices.size());
    for (int raw : m_filteredIndices)
        out.append(m_tracks.at(raw));
    return out;
}

void StoreTrackList::rebuildFilterIndices()
{
    m_filteredIndices.clear();
    if (m_filterWords.isEmpty())
        return;
    const int n = static_cast<int>(m_tracks.size());
    for (int i = 0; i < n; ++i) {
        const QVariantMap t = m_tracks.at(i).toMap();
        const QString name = t.value(QStringLiteral("name")).toString();
        const QString alias = t.value(QStringLiteral("alias")).toString();
        const QString artist = t.value(QStringLiteral("artist")).toString();
        const QString album = t.value(QStringLiteral("album")).toString();
        bool matches = true;
        for (const QString &word : m_filterWords) {
            if (!name.contains(word, Qt::CaseInsensitive)
                && !alias.contains(word, Qt::CaseInsensitive)
                && !artist.contains(word, Qt::CaseInsensitive)
                && !album.contains(word, Qt::CaseInsensitive)) {
                matches = false;
                break;
            }
        }
        if (matches)
            m_filteredIndices.append(i);
    }
}

void StoreTrackList::syncTracks(const QVariantList &nextTracks)
{
    const int oldFull = static_cast<int>(m_tracks.size());
    const int newFull = static_cast<int>(nextTracks.size());
    const QString oldCover = firstCover();

    if (m_filterWords.isEmpty() && oldFull > 0 && newFull >= oldFull) {
        bool prefix = true;
        for (int i = 0; i < oldFull; ++i) {
            if (m_tracks.at(i).toMap().value(QStringLiteral("id")).toDouble()
                != nextTracks.at(i).toMap().value(QStringLiteral("id")).toDouble()) {
                prefix = false;
                break;
            }
        }
        if (prefix) {
            if (newFull > oldFull) {
                beginInsertRows(QModelIndex(), oldFull, newFull - 1);
                m_tracks = nextTracks;
                endInsertRows();
                emit fullCountChanged();
                emit countChanged();
                if (firstCover() != oldCover)
                    emit firstCoverChanged();
            } else {
                m_tracks = nextTracks;
                emit dataChanged(index(0), index(oldFull - 1));
                if (firstCover() != oldCover)
                    emit firstCoverChanged();
            }
            return;
        }
    }

    beginResetModel();
    m_tracks = nextTracks;
    if (!m_filterWords.isEmpty())
        rebuildFilterIndices();
    endResetModel();
    if (oldFull != newFull)
        emit fullCountChanged();
    emit countChanged();
    if (firstCover() != oldCover)
        emit firstCoverChanged();
}

QObject *Store::createIndexModel(QObject *parent)
{
    return new StoreIndexModel(parent ? parent : this);
}

static QVariantMap stripTracksToHeader(QVariantMap map)
{
    const QVariantList tracks = map.take(QStringLiteral("tracks")).toList();
    map.insert(QStringLiteral("trackCount"), static_cast<int>(tracks.size()));
    map.insert(QStringLiteral("firstCover"),
               tracks.isEmpty() ? QString{} : tracks.first().toMap().value(QStringLiteral("cover")).toString());
    return map;
}

QVariantMap Store::slotHeader(const QString &scope, const QString &slot) const
{
    const QVariant raw = (scope == QLatin1String("d") ? m_data : m_personal).value(slot);
    if (!raw.isValid() || raw.isNull())
        return {};
    return stripTracksToHeader(raw.toMap());
}

QVariantMap Store::keyedHeader(const QString &scope, const QString &slot, const QString &id) const
{
    const QVariantMap all = (scope == QLatin1String("d") ? m_data : m_personal).value(slot).toMap();
    if (!all.contains(id))
        return {};
    QVariantMap item = all.value(id).toMap();
    const bool hasTracks = item.contains(QStringLiteral("tracks"));
    QVariantMap out = stripTracksToHeader(std::move(item));
    out.insert(QStringLiteral("hasTracks"), hasTracks);
    return out;
}

QVariantList Store::tracksForKey(const QString &key) const
{
    if (key == QLatin1String("liked"))
        return m_personal.value(QStringLiteral("liked")).toMap().value(QStringLiteral("tracks")).toList();
    if (key == QLatin1String("daily"))
        return m_personal.value(QStringLiteral("daily")).toMap().value(QStringLiteral("tracks")).toList();
    if (key == QLatin1String("radar"))
        return m_personal.value(QStringLiteral("radar")).toMap().value(QStringLiteral("tracks")).toList();
    if (key == QLatin1String("similar"))
        return m_personal.value(QStringLiteral("similar")).toMap().value(QStringLiteral("tracks")).toList();
    if (key == QLatin1String("recent"))
        return m_personal.value(QStringLiteral("recent")).toMap().value(QStringLiteral("tracks")).toList();
    if (key == QLatin1String("cloud"))
        return m_personal.value(QStringLiteral("cloud")).toMap().value(QStringLiteral("tracks")).toList();
    if (key == QLatin1String("hot"))
        return m_data.value(QStringLiteral("tracks")).toList();
    if (key.startsWith(QLatin1String("playlist:"))) {
        const QString id = key.mid(9);
        return m_personal.value(QStringLiteral("playlistDetails")).toMap()
            .value(id).toMap().value(QStringLiteral("tracks")).toList();
    }
    if (key.startsWith(QLatin1String("album:"))) {
        const QString id = key.mid(6);
        return m_data.value(QStringLiteral("album")).toMap()
            .value(id).toMap().value(QStringLiteral("tracks")).toList();
    }
    if (key.startsWith(QLatin1String("dailyHistory:"))) {
        const QString date = key.mid(13);
        return m_personal.value(QStringLiteral("dailyHistory")).toMap()
            .value(QStringLiteral("byDate")).toMap().value(date).toMap()
            .value(QStringLiteral("tracks")).toList();
    }
    return {};
}

QVariantList Store::tracksSlice(const QString &key, int limit) const
{
    if (limit <= 0)
        return {};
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
        if (!model) {
            m_trackLists.removeAt(i);
            continue;
        }
        const QString &key = m_trackLists.at(i).first;
        bool match = false;
        if (personalSide) {
            if (key == slot)
                match = true;
            else if (slot == QLatin1String("playlistDetails") && key.startsWith(QLatin1String("playlist:")))
                match = true;
            else if (slot == QLatin1String("dailyHistory") && key.startsWith(QLatin1String("dailyHistory:")))
                match = true;
        } else {
            if (slot == QLatin1String("tracks") && key == QLatin1String("hot"))
                match = true;
            else if (slot == QLatin1String("album") && key.startsWith(QLatin1String("album:")))
                match = true;
        }
        if (match)
            model->syncTracks(tracksForKey(key));
    }
}

void Store::notifyAllTrackLists()
{
    for (qsizetype i = m_trackLists.size() - 1; i >= 0; --i) {
        StoreTrackList *model = m_trackLists.at(i).second.data();
        if (!model) {
            m_trackLists.removeAt(i);
            continue;
        }
        model->syncTracks(tracksForKey(m_trackLists.at(i).first));
    }
}

void Store::restoreScreen()
{
    const auto overlay = [](QVariantMap &into, const QVariantMap &cached) {
        for (auto it = cached.constBegin(); it != cached.constEnd(); ++it)
            if (into.contains(it.key()))
                into.insert(it.key(), it.value());
    };
    // 旧版把整个 m_data 写进 screen:data；只恢复首屏字段，别把历史搜索词带进内存
    static const QStringList screenKeys{QStringLiteral("toplists"), QStringLiteral("playlist"),
                                        QStringLiteral("tracks"), QStringLiteral("hotSearches")};
    QVariantMap cachedData = m_cache.peek(QStringLiteral("screen:data")).toMap();
    for (auto it = cachedData.begin(); it != cachedData.end();) {
        if (screenKeys.contains(it.key()))
            ++it;
        else
            it = cachedData.erase(it);
    }
    overlay(m_data, cachedData);
    for (const QString &key : screenKeys) {
        const QVariant value = m_cache.peek(QStringLiteral("screen:data:") + key);
        if (value.isValid())
            m_data.insert(key, value);
    }

    QVariantMap cachedPersonal = m_cache.peek(personalKey()).toMap();
    // 0.6.31 及更早的快照带着歌单详情：恢复它们会让歌单页拿着旧曲目不再取，也绕过 putKeyed 的上限
    cachedPersonal.remove(QStringLiteral("playlistDetails"));
    const double cachedUid = cachedPersonal.value(QStringLiteral("account")).toMap().value(QStringLiteral("id")).toDouble();
    // 登录态下个人快照可能属于上一个账号（例如换了 cookie 启动）：宁可不显示，也不串号。
    // 没有 UID 的旧缓存或匿名快照照常恢复。
    if (!m_client->hasMusicU() || m_accountUid <= 0 || cachedUid <= 0 || cachedUid == m_accountUid)
        overlay(m_personal, cachedPersonal);

    const QVariant slotAccount = m_cache.peek(personalSlotKey(QStringLiteral("account")));
    const double slotUid = slotAccount.toMap().value(QStringLiteral("id")).toDouble();
    if (!m_client->hasMusicU() || m_accountUid <= 0 || slotUid <= 0 || slotUid == m_accountUid) {
        for (auto it = m_personal.begin(); it != m_personal.end(); ++it) {
            if (it.key() == QLatin1String("playlistDetails"))
                continue;
            const QVariant value = m_cache.peek(personalSlotKey(it.key()));
            if (value.isValid())
                it.value() = value;
        }
    }
    syncLikedIdsCache();
    syncLikedCountCache();
}

void Store::put(const char *key, const QVariant &value, bool personalSide)
{
    const QString slot = QLatin1String(key);
    if (personalSide) {
        m_personal.insert(slot, value);
        if (slot == QLatin1String("likedIds"))
            syncLikedIdsCache();
        else if (slot == QLatin1String("liked"))
            syncLikedCountCache();
        persistPersonalSlot(slot, value);
        notifyTrackLists(slot, true);
        emit personalSlotChanged(slot);
        emit personalChanged();
    } else {
        m_data.insert(slot, value);
        persistScreenSlot(slot, value);
        notifyTrackLists(slot, false);
        emit dataSlotChanged(slot);
        emit dataChanged();
    }
}

// 多个页面可能同时读同一类详情的不同 id：各存各的，不能互相覆盖（单槽时两边会互相换掉、
// 再各自重取，形成请求循环）。每个槽只留最近 8 个 id，写入一个就淘汰最久没写的。
void Store::putKeyed(const char *slot, const QString &id, const QVariant &value, bool personalSide)
{
    constexpr qsizetype kept = 8;
    const QString name = QLatin1String(slot);
    QVariantMap all = (personalSide ? m_personal : m_data).value(name).toMap();
    QStringList &order = m_keyedOrder[name];
    order.removeAll(id);
    order.append(id);
    while (order.size() > kept)
        all.remove(order.takeFirst());
    all.insert(id, value);
    put(slot, all, personalSide);
}

void Store::putPage(const char *key, QVariantMap page, bool append, bool personalSide, const char *itemsKey)
{
    if (append) {
        const QString itemsName = QLatin1String(itemsKey);
        QVariantList items = (personalSide ? m_personal : m_data).value(QLatin1String(key)).toMap()
                                 .value(itemsName).toList();
        QSet<QString> seen;
        // 行自带 key 时按它认（会话、私信），否则按 id（视频另有 vid）
        const auto identity = [](const QVariant &item) {
            const QVariantMap map = item.toMap();
            return map.contains("key") ? map.value("key").toString()
                                       : map.value("id").toString() + u'|' + map.value("vid").toString();
        };
        for (const QVariant &item : std::as_const(items))
            seen.insert(identity(item));
        for (const QVariant &item : page.value(itemsName).toList()) {
            if (!seen.contains(identity(item)))
                items.append(item);
        }
        page.insert(itemsName, items);
    }
    put(key, page, personalSide);
}

// 首屏快照只留首屏字段。搜索词、评论、歌手/专辑/MV 详情都在别的 key 里，
// 混进 screen:data 会绕过「搜索词不落盘」。按槽分别落盘，改动单个槽不重序列化整包数据。
void Store::persistScreenSlot(const QString &slot, const QVariant &value)
{
    if (slot == QLatin1String("toplists") || slot == QLatin1String("playlist")
        || slot == QLatin1String("tracks") || slot == QLatin1String("hotSearches"))
        m_cache.remember(QStringLiteral("screen:data:") + slot, value);
}

void Store::persistPersonalSlot(const QString &slot, const QVariant &value)
{
    if (slot == QLatin1String("playlistDetails"))
        return;
    m_cache.remember(personalSlotKey(slot), value);
}

void Store::refresh()
{
    // 种子可能换人（匿名热歌第一首 → 登录后红心第一首），重新竞速一次
    m_similarFired = false;
    m_similarSeed.clear();
    m_heartSeedId = 0;
    fetchAnonymous();
    fetchPublicPersonal();   // 漫游是公共接口：匿名也取（带 cookie 时是个人的）
    if (m_client->hasMusicU())
        fetchAccount();      // 账号有效就走个人链；无效时在回调里退回匿名推荐歌单
    else
        fetchAnonymousPlaylists();
}

void Store::debounceWrite(const QString &key, std::function<void()> action)
{
    m_debouncedWrites.insert(key, std::move(action));
    m_writeDebounce.start();
}
void Store::flushDebouncedWrites()
{
    const auto actions = std::exchange(m_debouncedWrites, {});
    for (const auto &action : actions)
        action();
}

void Store::resetPersonal()
{
    m_debouncedWrites.clear();
    m_writeDebounce.stop();
    m_requests.clear();
    m_refilling.clear();   // 旧账号的续取回包会被 epoch 丢掉，不会自己结束
    m_commentLikes.clear();
    m_userPendants.clear();
    m_userPendantInFlight.clear();
    // 私信与账号绑定：退出 / 换账号时不能留在内存里
    put("inbox", nullVariant(), false);
    put("inboxThread", nullVariant(), false);
    put("notifications", nullVariant(), false);
    put("userLevel", nullVariant(), false);
    put("userSubcount", nullVariant(), false);
    put("listenTotal", nullVariant(), false);
    put("listenRealtime", nullVariant(), false);
    put("listenRank", nullVariant(), false);
    put("userFollows", nullVariant(), false);
    put("userFolloweds", nullVariant(), false);
    // 动态、通知、收藏列表与动态封面都带着当前账号的私有状态
    for (const char *key : {"userEvents", "notices", "commentNotices", "forwards", "dynamicCover",
                            "friendsListening", "heartFrom"})
        put(key, nullVariant(), false);
    // 按需详情里的 followed / subscribed / liked 都带账号状态：换账号后不能继续显示上一号的结果
    put("comments", nullVariant(), false);
    put("commentPage", nullVariant(), false);
    put("commentReplies", nullVariant(), false);
    for (const char *key : {"artist", "album", "user", "wiki"}) {
        m_keyedOrder.remove(QLatin1String(key));
        put(key, QVariantMap{}, false);
    }
    m_similarFired = false;
    m_similarSeed.clear();
    m_heartSeedId = 0;
    m_cloudLoading = false;   // 旧账号的云盘续取回包会被 epoch 丢掉
    m_cloudComplete = false;
    m_keyedOrder.remove(QStringLiteral("playlistDetails"));
    m_personal = m_emptyPersonal;
    m_likedIdSet.clear();
    ++m_likedVersion;
    emit likedVersionChanged();
    if (m_likedCount != 0) {
        m_likedCount = 0;
        emit likedCountChanged();
    }
    for (auto it = m_personal.cbegin(); it != m_personal.cend(); ++it) {
        persistPersonalSlot(it.key(), it.value());
        emit personalSlotChanged(it.key());
    }
    notifyAllTrackLists();
    emit personalChanged();
}

void Store::logout()
{
    // 先发出 logout（请求头在调用时已带上旧 cookie），随后立刻清本地。
    // 不在这里等服务器回包：等 15 秒会让旧数据留在界面上，也会让旧请求有机会写回。
    if (m_client->hasMusicU())
        m_client->postWeapi("logout", {}, true, NcmClient::GetCallback{}, /*keepCookies=*/false);
    ++m_epoch;
    m_client->clearAuthCookies();
    resetPersonal();
    m_cache.clear();
    setSessionExpired(false);
    m_likes.clear();
    m_commentLikes.clear();
    m_likeTouched.clear();
    m_accountUid = 0;
    m_similarFired = false;
    m_similarSeed.clear();
    m_heartSeedId = 0;
    refresh();
    emit loggedOut();
}

// 连接状态与会话过期的唯一写入口：请求落地的真相在这里收敛
void Store::requestFinished(bool ok, bool networkFailure)
{
    // 只要服务器回了话（成功、4xx、业务码、坏 JSON 都算），网络就是通的；只有连不上才算离线
    if (networkFailure) {
        setOnline(false);
        m_refreshOwed = true;
        return;
    }
    setOnline(true);
    // 后端不可用时的兜底：网络通了本身就是恢复信号，还掉欠账
    if (ok && m_refreshOwed) {
        m_refreshOwed = false;
        refresh();
    }
}

void Store::setOnline(bool online)
{
    if (m_online == online)
        return;
    m_online = online;
    emit onlineChanged();
}

void Store::setSessionExpired(bool expired)
{
    if (m_sessionExpired == expired)
        return;
    m_sessionExpired = expired;
    emit sessionExpiredChanged();
}

// 个人请求（写操作与信箱）失败的唯一收尾。放在这里而不是各调用点，301 才不会在某个
// 写路径被忘掉；句子也只有一个来源。
QString Store::requestFailure(const QJsonDocument &doc, bool ok)
{
    NcmClient::Response response;
    response.doc = doc;
    response.parsed = !doc.isNull();
    response.ok = ok;
    response.httpStatus = ok ? 200 : 400;
    return requestFailure(response);
}

QString Store::requestFailure(const NcmClient::Response &response)
{
    const NcmClient::Failure failure = NcmClient::failureOf(response);
    if (failure == NcmClient::Failure::None)
        return {};
    if (failure == NcmClient::Failure::SessionExpired)
        setSessionExpired(true);
    return failureMessage(failure, response.doc.object());
}

QString Store::requestFailure(const ncm::sdk::Error &error, const QString &fallback)
{
    // 解析失败没有服务端句子可用：用调用方给的固定文案，绝不把 error.message（JSON path）交给界面。
    if (error.kind == ncm::sdk::ErrorKind::Parse
        || error.kind == ncm::sdk::ErrorKind::InvalidRequest)
        return fallback;
    NcmClient::Response response;
    response.parsed = true;
    response.networkFailure = error.kind == ncm::sdk::ErrorKind::Network;
    response.httpStatus = error.httpStatus;
    response.ok = error.kind != ncm::sdk::ErrorKind::Api || error.httpStatus < 400;
    QJsonObject payload;
    if (error.kind == ncm::sdk::ErrorKind::Api) {
        payload.insert(QStringLiteral("code"), error.code);
        // Api 错误的 message 是网易云自己给用户的句子；只有它允许原样展示。
        if (!error.message.isEmpty())
            payload.insert(QStringLiteral("message"), error.message);
    }
    response.doc = QJsonDocument(payload);
    const QString message = requestFailure(response);
    return message.isEmpty() ? fallback : message;
}

void Store::fetchAlways(const QString &path, const QUrlQuery &q, bool personal,
                        NcmClient::GetCallback callback)
{
    ++m_pending;
    const quint64 epoch = m_epoch;
    m_client->get(path, q, personal, [this, callback, epoch](const QJsonDocument &doc, bool ok) {
        if (epoch == m_epoch)   // 期间退出登录：旧账号的数据不再落地
            callback(doc, ok);
        if (--m_pending == 0)
            emit settled();
    });
}

void Store::fetch(const QString &path, const QUrlQuery &q, bool personal, NcmClient::GetCallback callback,
                  bool acceptNotLoggedIn)
{
    // stale-while-revalidate 的另一半：失败（断网、超时、接口回 301 未登录等）一律不回调，
    // 已经恢复或取到的旧值原样保留，绝不用空结果覆盖。
    // 例外：账号接口要看到 301，才能判断「登录已过期」（acceptNotLoggedIn）
    fetchAlways(path, q, personal, [callback, acceptNotLoggedIn](const QJsonDocument &doc, bool ok) {
        const QJsonValue code = doc.object().value("code");
        const bool success = code.isUndefined() || code.toInt() == 200;
        if (ok && (success || (acceptNotLoggedIn && code.toInt() == 301)))
            callback(doc, ok);
    });
}

// 服务端 playlist.tracks 最多约 1000 条，但 trackIds 总是完整的。
// 先把已有的曲目按 id 建表，再只为缺失的 id 取歌曲详情，最后按 trackIds 顺序还原。
void Store::fetchPlaylistTracks(double id, bool personal, TracksCallback callback)
{
    fetchAlways("api/v6/playlist/detail", query({{"id", num(id)}, {"n", "1000"}, {"s", "8"}}), personal,
                [this, personal, callback](const QJsonDocument &doc, bool ok) {
        const QJsonValue code = doc.object().value("code");
        if (!ok || (!code.isUndefined() && code.toInt() != 200)) {
            callback({}, {}, false);
            return;
        }
        const QJsonObject playlist = body(doc).value("playlist").toObject();
        if (playlist.isEmpty()) {
            callback({}, {}, false);
            return;
        }
        const auto parsed = sdk::parseTracks(arr(playlist, "tracks"),
                                             arr(body(doc), "privileges"));
        if (!parsed) {
            callback({}, playlist, false);
            return;
        }
        const QVariantList loaded = sdk::tracksToVariantList(*parsed.value);

        QHash<double, QVariantMap> byId;
        byId.reserve(loaded.size());
        for (const QVariant &v : loaded) {
            const QVariantMap track = v.toMap();
            byId.insert(track.value("id").toDouble(), track);
        }

        QList<double> ids;
        const QJsonArray trackIds = arr(playlist, "trackIds");
        if (!trackIds.isEmpty()) {
            ids.reserve(trackIds.size());
            for (const QJsonValue &v : trackIds)
                ids.append(v.toObject().value("id").toDouble());
        } else {
            ids.reserve(loaded.size());
            for (const QVariant &v : loaded)
                ids.append(v.toMap().value("id").toDouble());
        }

        QList<double> missing;
        for (double trackId : ids)
            if (!byId.contains(trackId))
                missing.append(trackId);

        const auto finish = [ids, playlist, byId, callback](bool detailsOk,
                                                            const QHash<double, QVariantMap> &details) {
            if (!detailsOk) {
                callback({}, playlist, false);
                return;
            }
            QHash<double, QVariantMap> merged = byId;
            for (auto it = details.constBegin(); it != details.constEnd(); ++it)
                merged.insert(it.key(), it.value());
            // 已删除/下架的曲目可能不在详情回包里：跳过，但仍保持原顺序
            QVariantList ordered;
            ordered.reserve(ids.size());
            for (double trackId : ids)
                if (merged.contains(trackId))
                    ordered.append(merged.value(trackId));
            callback(ordered, playlist, true);
        };

        if (missing.isEmpty()) {
            finish(true, {});
            return;
        }
        fetchSongDetails(missing, personal,
                         [finish](const QHash<double, QVariantMap> &details, bool detailsOk) {
            finish(detailsOk, details);
        });
    });
}

void Store::fetchSongDetails(const QList<double> &ids, bool personal,
                             std::function<void(const QHash<double, QVariantMap> &, bool)> callback)
{
    if (ids.isEmpty()) {
        callback({}, true);
        return;
    }

    QList<qint64> songIds;
    songIds.reserve(ids.size());
    for (double id : ids)
        songIds.append(static_cast<qint64>(id));

    // 与 fetchAlways 相同：计数用于首屏等待，epoch 保证退出登录后的回包不落地。
    ++m_pending;
    const quint64 epoch = m_epoch;
    sdk::fetchSongDetails(*m_client, songIds, personal, this,
        [this, epoch, callback = std::move(callback)](
            sdk::Result<QList<sdk::Track>> result) {
        if (epoch == m_epoch) {
            QHash<double, QVariantMap> tracks;
            if (result) {
                for (const sdk::Track &track : *result.value)
                    tracks.insert(static_cast<double>(track.id),
                                  sdk::trackToVariantMap(track));
            }
            callback(tracks, result.ok());
        }
        if (--m_pending == 0)
            emit settled();
    });
}

void Store::waitForInitial()
{
    refresh();
    if (m_pending > 0) {
        QEventLoop loop;
        // 兜底：网络挂了也要退出，不悬挂 --dump-store
        QTimer::singleShot(30 * 1000, &loop, &QEventLoop::quit);
        connect(this, &Store::settled, &loop, &QEventLoop::quit);
        loop.exec();
    }
}
