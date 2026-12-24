#pragma once
// Store：QML 的数据接缝（prototype/Source.qml 消费 data / personal / request / refresh）。
// 形状定义在 scripts/snapshot.py 的归一化函数里（src/normalize.cpp 移植），契约由
// scripts/check_contract.py 把关。
#include "ncmclient.h"
#include "querycache.h"
#include <QAbstractListModel>
#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariant>
#include <memory>
#include <optional>
#include <QVariantMap>
#include <functional>

class NcmClient;
class CloudUploader;
class QNetworkInformation;
class QTimer;

namespace ncm::sdk {
struct Error;
struct FollowPage;
template <typename T> struct Result;
}

// 一个数据槽的请求代号。页面切换会开始新代号；旧请求晚到时凭代号丢弃，
// 不把上一页的数据写进当前槽。只在同一槽内递增，不参与跨槽排序。
class RequestLedger {
public:
    quint64 begin(const QString &slot) { return ++m_tokens[slot]; }
    quint64 token(const QString &slot) const { return m_tokens.value(slot); }
    bool current(const QString &slot, quint64 token) const { return m_tokens.value(slot) == token; }
    void clear() { m_tokens.clear(); }

private:
    QHash<QString, quint64> m_tokens;
};

// Index model exposing row numbers so ListView avoids allocating per-track JS objects.
class StoreIndexModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles { PositionRole = Qt::UserRole + 1 };
    explicit StoreIndexModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = QModelIndex()) const override { return parent.isValid() ? 0 : m_count; }
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_count) return {};
        return (role == PositionRole || role == Qt::DisplayRole) ? QVariant(index.row()) : QVariant{};
    }
    QHash<int, QByteArray> roleNames() const override { return {{PositionRole, "position"}}; }
    Q_INVOKABLE void sync(int prefixLen, int newCount)
    {
        const int target = std::max(0, newCount);
        if (prefixLen == m_count && target >= m_count) {
            if (target > m_count) { beginInsertRows(QModelIndex(), m_count, target - 1); m_count = target; endInsertRows(); }
            return;
        }
        beginResetModel(); m_count = target; endResetModel();
    }

private:
    int m_count = 0;
};

class StoreTrackList : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int fullCount READ fullCount NOTIFY fullCountChanged)
    Q_PROPERTY(QString firstCover READ firstCover NOTIFY firstCoverChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
public:
    enum Roles { PositionRole = Qt::UserRole + 1 };
    explicit StoreTrackList(QVariantList tracks = {}, QObject *parent = nullptr);

    int count() const;
    int fullCount() const { return static_cast<int>(m_tracks.size()); }
    QString firstCover() const;
    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE QVariantMap at(int row) const;
    Q_INVOKABLE int originalIndex(int row) const;
    Q_INVOKABLE int rowOfId(double songId) const;
    Q_INVOKABLE QVariantList shownTracks() const;
    Q_INVOKABLE QVariantList allTracks() const { return m_tracks; }
    void syncTracks(const QVariantList &nextTracks);

signals:
    void countChanged();
    void fullCountChanged();
    void firstCoverChanged();
    void filterChanged();

private:
    void rebuildFilterIndices();
    int rawIndexForRow(int row) const;
    QVariantList m_tracks;
    QString m_filter;
    QStringList m_filterWords;
    QList<int> m_filteredIndices;
};

class Store : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap data READ data NOTIFY dataChanged)
    Q_PROPERTY(QVariantMap personal READ personal NOTIFY personalChanged)
    Q_PROPERTY(int likedVersion READ likedVersion NOTIFY likedVersionChanged)
    Q_PROPERTY(double likedCount READ likedCount NOTIFY likedCountChanged)
    Q_PROPERTY(bool online READ online NOTIFY onlineChanged)
    Q_PROPERTY(bool sessionExpired READ sessionExpired NOTIFY sessionExpiredChanged)
public:
    explicit Store(NcmClient *client, QObject *parent = nullptr, std::function<QDateTime()> clock = {});

    QVariantMap data() const { return m_data; }
    QVariantMap personal() const { return m_personal; }
    Q_INVOKABLE QVariant dataSlot(const QString &key) const { return m_data.value(key); }
    Q_INVOKABLE QVariant personalSlot(const QString &key) const { return m_personal.value(key); }
    Q_INVOKABLE QVariantMap slotHeader(const QString &scope, const QString &slot) const;
    Q_INVOKABLE QVariantMap keyedHeader(const QString &scope, const QString &slot, const QString &id) const;
    Q_INVOKABLE QVariantList tracksSlice(const QString &key, int limit) const;
    Q_INVOKABLE QVariantList tracksForKey(const QString &key) const;
    Q_INVOKABLE QObject *createTrackList(const QString &key, QObject *parent = nullptr);
    Q_INVOKABLE bool isLiked(double songId) const;
    Q_INVOKABLE QObject *createIndexModel(QObject *parent = nullptr);
    int likedVersion() const { return m_likedVersion; }
    double likedCount() const { return m_likedCount; }
    bool online() const { return m_online; }
    bool sessionExpired() const { return m_sessionExpired; }
    Q_INVOKABLE double accountUid() const { return m_accountUid; }

    Q_INVOKABLE void request(const QString &key);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void setLiked(double songId, bool liked);
    Q_INVOKABLE void logout();

    Q_INVOKABLE void createPlaylist(const QString &name, bool privatePlaylist = false);
    Q_INVOKABLE void setPlaylistSubscribed(const QVariantMap &playlist, bool subscribed);
    Q_INVOKABLE void addSongToPlaylist(double playlistId, double songId);
    Q_INVOKABLE void removeSongFromPlaylist(double playlistId, double songId);
    Q_INVOKABLE void renamePlaylist(double id, const QString &name);
    Q_INVOKABLE void setPlaylistDescription(double id, const QString &description);
    Q_INVOKABLE void setPlaylistPrivacy(double id, bool privatePlaylist);
    Q_INVOKABLE void setPlaylistTags(double id, const QStringList &tags);
    Q_INVOKABLE void importPlaylistFromText(const QString &text, const QString &name = {});
    Q_INVOKABLE void importPlaylistFromLinks(const QVariantList &links, const QString &name = {});
    Q_INVOKABLE void deletePlaylist(double id);
    Q_INVOKABLE void reorderPlaylists(const QVariantList &ids);
    Q_INVOKABLE void reorderPlaylistTracks(double playlistId, const QVariantList &trackIds);
    Q_INVOKABLE void setArtistSubscribed(double id, bool subscribed);
    Q_INVOKABLE void setAlbumSubscribed(double id, bool subscribed);
    Q_INVOKABLE void setCommentLiked(const QString &kind, double ownerId, double commentId, bool liked);
    Q_INVOKABLE void hugComment(const QString &kind, double ownerId, double commentId, double targetUserId);
    Q_INVOKABLE void reportComment(const QString &kind, double ownerId, double commentId, int reason);
    Q_INVOKABLE void forwardEvent(double eventId, double eventUserId, const QString &text);
    Q_INVOKABLE void deleteEvent(double eventId);
    Q_INVOKABLE void setEventPrivacy(double eventId, int privacy);
    Q_INVOKABLE void sendInboxText(double userId, const QString &text);
    Q_INVOKABLE void sendInboxSong(double userId, double songId, const QString &text = {});
    Q_INVOKABLE void uploadCloudSong(const QString &filePath);
    Q_INVOKABLE void cancelCloudUpload();

public slots:
    void notePlayed(const QVariantMap &track);
    void waitForInitial();
    void markSessionExpired();
    void verifySession();

signals:
    void dataChanged();
    void personalChanged();
    void dataSlotChanged(const QString &key);
    void personalSlotChanged(const QString &key);
    void likedVersionChanged();
    void likedCountChanged();
    void onlineChanged();
    void sessionExpiredChanged();
    void settled();
    void likeFailed(double songId, bool liked, const QString &message);
    void likeSucceeded(double songId, bool liked);
    void loggedOut();
    void playlistCreated(double id, const QString &name);
    void playlistChanged(double id);
    void playlistActionFailed(const QString &action, const QString &message);
    void playlistImportStarted(double taskId);
    void cloudUploadProgress(qint64 sent, qint64 total);
    void cloudUploadFinished(double songId);
    void cloudUploadFailed(const QString &message);
    void artistChanged(double id, bool subscribed);
    void albumChanged(double id, bool subscribed);
    void followFailed(const QString &action, const QString &message);
    void commentLikeFailed(const QString &kind, double ownerId, double commentId, const QString &message);
    void commentLikeSucceeded(const QString &kind, double ownerId, double commentId, bool liked);
    void commentActionSucceeded(const QString &action, double commentId);
    void commentActionFailed(const QString &action, double commentId, const QString &message);
    void eventActionSucceeded(const QString &action, double eventId);
    void eventActionFailed(const QString &action, double eventId, const QString &message);
    void requestFailed(const QString &key, const QString &message);
    void requestRestricted(const QString &key, const QString &message);
    void inboxMessageSent(double userId);
    void inboxMessageFailed(double userId, const QString &message);

private slots:
    void requestFinished(bool ok, bool networkFailure);
    void connectionRegained();
    void checkDailyRollover();

private:
    void fetch(const QString &path, const QUrlQuery &query, bool personal, NcmClient::GetCallback callback, bool acceptNotLoggedIn = false);
    void fetchAlways(const QString &path, const QUrlQuery &query, bool personal, NcmClient::GetCallback callback);
    void fetchAnonymous();
    void fetchAccount();
    void fetchPublicPersonal();
    void fetchAnonymousPlaylists();
    void fetchDaily();
    void requestDailyHistory();
    void requestDailyHistoryDate(const QString &date);
    static QDate dailyServiceDay(const QDateTime &now);
    void fetchUserLists(double uid);
    void fetchLiked(const QJsonObject &likedList);
    void putLiked(const QVariantMap &liked);
    void fetchHeart(const QVariantMap &seed, double likedId);
    void fetchHeartBatch(double songId, double likedId, std::function<void(const QVariantList &, bool)> done);
    bool beginRefill(const char *stream);
    void endRefill(const char *stream, quint64 generation, const QVariantList &batch);
    void fetchRadar();
    void fetchTail();
    struct CloudState;
    void fetchCloudPage(const std::shared_ptr<CloudState> &state);
    void requestCloud();
    void refreshCloud();
    using TracksCallback = std::function<void(const QVariantList &, const QJsonObject &, bool)>;
    void fetchPlaylistTracks(double id, bool personal, TracksCallback callback);
    void fetchSongDetails(const QList<double> &ids, bool personal, std::function<void(const QHash<double, QVariantMap> &, bool)> callback);
    void resetPersonal();
    void addLikedTrack(double songId);
    void updateSaved(const char *slot, double id, bool subscribed);
    void removeLikedTrack(double songId);
    QVariantMap trackById(double songId) const;
    void sendLike(double songId, bool liked);
    void setLikedLocal(double songId, bool liked);
    void debounceWrite(const QString &key, std::function<void()> action);
    void flushDebouncedWrites();
    void flushLike(double songId);
    void flushCommentLike(const QString &key);
    void sendCommentLike(const QString &key, const QString &kind, double ownerId, double commentId, bool liked);
    void applyCommentLike(const QString &kind, double ownerId, double commentId, bool liked, int delta);
    std::optional<bool> commentLiked(const QString &kind, double ownerId, double commentId) const;
    void syncLikedIdsCache();
    void syncLikedCountCache();
    static QString privacyMessage(const QJsonObject &body);
    QString requestFailure(const NcmClient::Response &response);
    QString requestFailure(const QJsonDocument &doc, bool ok);
    QString requestFailure(const ncm::sdk::Error &error, const QString &fallback);
    void startPlaylistImport(const QString &playlistName, const QJsonArray &songs);
    void playlistWrite(const QString &path, const QJsonObject &payload, const QString &action, std::function<void(const QJsonObject &)> onSuccess);
    void mutatePlaylists(double id, const std::function<int(QVariantMap &, bool isDetail)> &mutate);
    void updatePlaylistContainers(double id, const QString &field, const QVariant &value);
    void followWrite(const QString &path, const QJsonObject &payload, const QString &action, std::function<void()> onSuccess);
    void requestLyrics(const QString &key, double songId);
    void requestPlaylist(const QString &key, double playlistId);
    void requestSearch(const QString &key, const QString &raw);
    void requestSearchUsers(const QString &key, const QString &raw);
    void requestSearchRadios(const QString &key, const QString &raw);
    void requestComments(const QString &key, double songId);
    void requestCommentPage(const QString &key, double songId, int offset);
    void requestHotCommentsFor(const QString &key, const QString &threadId, double ownerId, const QString &ownerKey, const QString &slot);
    void requestCommentPageFor(const QString &key, const QString &threadId, double ownerId, const QString &ownerKey, int offset, const QString &slot);
    void requestCommentRepliesFor(const QString &threadId, double ownerId, const QString &ownerKey, const QString &slot, const QString &failureKey, double commentId, qint64 before);
    void requestPlaylistComments(const QString &key, double playlistId);
    void requestPlaylistCommentPage(const QString &key, double playlistId, int offset);
    void requestPlaylistCommentReplies(double playlistId, double commentId, qint64 before);
    void requestSimilarSongs(const QString &key, double songId);
    void requestSimilarPlaylists(const QString &key, double songId);
    void requestDefaultSearch();
    void requestAvatarPendant();
    void requestUserPendant(double uid);
    void requestFriendListening();
    void requestArtist(const QString &key, double artistId);
    void requestArtistSongs(const QString &key, double artistId, int offset);
    void requestAlbum(const QString &key, double albumId);
    void requestWiki(const QString &key, double songId);
    void requestSong(const QString &key, double songId);
    void requestSearchSuggest(const QString &key, const QString &query);
    void requestNewSongs();
    void requestNewAlbums();
    void requestHighQualityTags();
    void requestPlaylistCatalogue();
    void requestHighQuality(const QString &cat, qint64 before);
    void requestRecommendedMvs();
    void requestRecommendedPrograms();
    void requestRadio(double radioId, int offset);
    void requestMoreFm();
    void requestHeartFrom(const QString &key, double songId);
    void requestMv(const QString &key, double mvId);
    void requestUser(const QString &key, double uid);
    void requestInbox(int offset);
    void requestInboxThread(double userId, qint64 before);
    void sendInboxPayload(double userId, QUrlQuery form);
    void requestListenTotal();
    void requestListenRealtime(const QString &type);
    void requestListenRank(const QString &type);
    void requestNotifications();
    void requestUserFollows(double uid, int offset);
    void requestUserFolloweds(double uid, int offset);
    void requestPeople(const char *slot, const QString &path, ncm::sdk::Result<ncm::sdk::FollowPage> (*parse)(const QJsonObject &),
                       const QString &failText, double uid, int offset, bool newestFirst);
    void requestUserLevel();
    void requestUserSubcount();
    void requestUserEvents(const QString &key, double uid, qint64 cursor);
    void requestSavedArtists(int offset);
    void requestSavedAlbums(int offset);
    void requestSavedMvs(int offset);
    void requestNotices(qint64 before);
    void requestCommentNotices(qint64 before);
    void requestForwards(int offset);
    void requestDynamicCover(double songId);
    void requestCommentReplies(double songId, double commentId, qint64 before);
    void requestLyricsNew(double songId);
    void restoreScreen();
    QString personalKey() const;
    QString personalSlotKey(const QString &slot) const;
    void maybeFetchSimilar();

    void put(const char *key, const QVariant &value, bool personalSide);
    void putKeyed(const char *slot, const QString &id, const QVariant &value, bool personalSide = false);
    void persistScreenSlot(const QString &slot, const QVariant &value);
    void persistPersonalSlot(const QString &slot, const QVariant &value);
    void putPage(const char *key, QVariantMap page, bool append, bool personalSide, const char *itemsKey = "items");
    void querySlot(const QString &key, const char *slot, std::function<void(QueryCache::Done)> fetch);
    void queryKeyedSlot(const QString &key, const char *slot, const QString &id, std::function<void(QueryCache::Done)> fetch);

    struct Guard {
        Store *store;
        quint64 epoch;
        QString slot;
        quint64 token;
        bool ok() const { return store->m_epoch == epoch && (slot.isEmpty() || store->m_requests.current(slot, token)); }
    };
    Guard guard(const QString &slot = {}, bool paging = false)
    {
        const quint64 tok = slot.isEmpty() ? 0 : (paging ? m_requests.token(slot) : m_requests.begin(slot));
        return {this, m_epoch, slot, tok};
    }
    template <typename T, typename Fn>
    auto sdkPageDone(const Guard &g, const QString &errKey, const QString &failText, Fn &&onOk)
    {
        return [this, g, errKey, failText, fn = std::forward<Fn>(onOk)](ncm::sdk::Result<T> r) {
            if (!g.ok()) return;
            if (!r) emit requestFailed(errKey, requestFailure(r.error, failText));
            else fn(*r.value);
        };
    }
    template <typename T, typename Fn>
    void getAccountSlot(const QString &path, const QUrlQuery &params, const QString &guardSlot,
                        const QString &errKey, const QString &failMsg, const char *slot,
                        ncm::sdk::Result<T> (*parse)(const QJsonObject &), Fn &&map)
    {
        if (!m_client->hasMusicU()) return;
        const Guard g = guard(guardSlot);
        m_client->get(path, params, true, [this, g, errKey, failMsg, slot, parse, map = std::forward<Fn>(map)](const QJsonDocument &doc, bool ok) {
            if (!g.ok()) return;
            if (const QString f = requestFailure(doc, ok); !f.isEmpty()) return void(emit requestFailed(errKey, f));
            const QJsonObject r = doc.object();
            const auto parsed = r.isEmpty() ? ncm::sdk::Result<T>{} : parse(r);
            if (!parsed) return void(emit requestFailed(errKey, failMsg));
            put(slot, map(*parsed.value), false);
        });
    }

    void setOnline(bool online);
    void setSessionExpired(bool expired);
    void notifyTrackLists(const QString &slot, bool personalSide);
    void notifyAllTrackLists();

    NcmClient *m_client;
    std::function<QDateTime()> m_clock;
    CloudUploader *m_cloudUploader = nullptr;
    bool m_cloudLoading = false, m_cloudComplete = false;
    QVariantMap m_data, m_personal, m_emptyPersonal;
    QHash<QString, QStringList> m_keyedOrder;
    QHash<double, QVariantMap> m_userPendants;
    QSet<double> m_userPendantInFlight, m_likedIdSet, m_likeTouched;
    QSet<QString> m_refilling;
    QVariantMap m_similarSeed;
    bool m_similarFired = false, m_online = true, m_sessionExpired = false, m_refreshOwed = false, m_verifyInFlight = false;
    double m_heartSeedId = 0, m_accountUid = 0, m_likedCount = 0;
    QDate m_dailyDay;
    QDateTime m_dailyTriedAt, m_verifyTriedAt;
    QNetworkInformation *m_netInfo = nullptr;
    QueryCache m_cache;
    RequestLedger m_requests;
    int m_pending = 0, m_likedVersion = 0;
    quint64 m_epoch = 0, m_searchGeneration = 0, m_likeGeneration = 0;
    struct LikeState { bool serverState = false, desired = false, inFlight = false; };
    using CommentLikeState = LikeState;
    QHash<double, LikeState> m_likes;
    QHash<QString, CommentLikeState> m_commentLikes;
    QTimer m_writeDebounce, m_dailyTimer;
    QHash<QString, std::function<void()>> m_debouncedWrites;
    QList<QPair<QString, QPointer<StoreTrackList>>> m_trackLists;
};
