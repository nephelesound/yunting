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
    // 分页请求沿用当前页所属的代号：不能每翻一页就把上一页尚未落地的结果作废。
    quint64 token(const QString &slot) const { return m_tokens.value(slot); }
    bool current(const QString &slot, quint64 token) const { return m_tokens.value(slot) == token; }
    void clear() { m_tokens.clear(); }

private:
    QHash<QString, quint64> m_tokens;
};

// 索引列表模型：向 QML ListView 暴露整数行号与增量追加信号，避免为几千首歌分配几千个 ListModel JS 对象。
class StoreIndexModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles { PositionRole = Qt::UserRole + 1 };

    explicit StoreIndexModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : m_count;
    }

    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_count)
            return {};
        if (role == PositionRole || role == Qt::DisplayRole)
            return index.row();
        return {};
    }

    QHash<int, QByteArray> roleNames() const override
    {
        return {{PositionRole, "position"}};
    }

    Q_INVOKABLE void sync(int prefixLen, int newCount)
    {
        const int target = std::max(0, newCount);
        if (prefixLen == m_count && target >= m_count) {
            if (target > m_count) {
                beginInsertRows(QModelIndex(), m_count, target - 1);
                m_count = target;
                endInsertRows();
            }
            return;
        }
        beginResetModel();
        m_count = target;
        endResetModel();
    }

private:
    int m_count = 0;
};

// 曲目列表模型：直接持有隐式共享的 C++ QVariantList，按需为 ListView 可见行暴露单首曲目，
// 在 C++ 侧完成关键词筛选与前缀增量追加，避免把几千首 QVariantMap 整包塞进 V4 JS 堆。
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
    // 与 Data.js / Personal.js 同形；没有 MUSIC_U 时 personal 是匿名替身。
    // 骨架字段（toplists / lyrics / daily / account …）在构造时就位，QML 绑定不会踩到缺键。
    Q_PROPERTY(QVariantMap data READ data NOTIFY dataChanged)
    Q_PROPERTY(QVariantMap personal READ personal NOTIFY personalChanged)
    // 细粒度计数与版本号：避免点红心 / 切歌时把几千首曲目的 QVariantMap 整包重新拷贝到 QML。
    Q_PROPERTY(int likedVersion READ likedVersion NOTIFY likedVersionChanged)
    Q_PROPERTY(double likedCount READ likedCount NOTIFY likedCountChanged)
    // 任一请求因网络原因（无连接、超时、DNS）失败后为 false；之后任一请求成功回 true
    Q_PROPERTY(bool online READ online NOTIFY onlineChanged)
    // 持有 MUSIC_U 但账号接口说没有会话（无 profile / 301）；登录成功或 refresh 拿到账号后回 false
    Q_PROPERTY(bool sessionExpired READ sessionExpired NOTIFY sessionExpiredChanged)
public:
    // clock：当前墙钟（默认读系统时间）；测试替换它来跨过每日推荐的换日点
    explicit Store(NcmClient *client, QObject *parent = nullptr,
                   std::function<QDateTime()> clock = {});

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
    // 当前账号 userId（匿名/未加载为 0）；一起听用它填 version/自己消息判断。
    Q_INVOKABLE double accountUid() const { return m_accountUid; }

    // 按需加载："lyrics:<id>"、"playlist:<id>"、"search:<query>"、"comments:<id>"、
    // "discover:*"、"radio:<id>"；同 key 在途时去重
    Q_INVOKABLE void request(const QString &key);
    // 重新拉全部首屏数据（登录成功后调用）
    Q_INVOKABLE void refresh();
    // 红心：乐观更新 likedIds（界面立刻变），weapi 失败时改回并发 likeFailed
    Q_INVOKABLE void setLiked(double songId, bool liked);
    // 退出：先尽力通知服务器，然后无条件清本地凭据、个人数据与含个人数据的缓存
    Q_INVOKABLE void logout();

    // 歌单写操作：创建 / 收藏 / 加歌 / 移歌 / 改名 / 删除 / 排序。成功后同步本地 personal。
    Q_INVOKABLE void createPlaylist(const QString &name, bool privatePlaylist = false);
    // playlist：用户点的那张歌单卡片（{id, name, cover, count}，界面上正显示着）；收藏后原样放进「收藏的歌单」
    Q_INVOKABLE void setPlaylistSubscribed(const QVariantMap &playlist, bool subscribed);
    Q_INVOKABLE void addSongToPlaylist(double playlistId, double songId);
    Q_INVOKABLE void removeSongFromPlaylist(double playlistId, double songId);
    Q_INVOKABLE void renamePlaylist(double id, const QString &name);
    Q_INVOKABLE void setPlaylistDescription(double id, const QString &description);
    Q_INVOKABLE void setPlaylistPrivacy(double id, bool privatePlaylist);
    Q_INVOKABLE void setPlaylistTags(double id, const QStringList &tags);
    // 歌单导入：文本或链接；成功后发 playlistImportStarted(taskId)
    Q_INVOKABLE void importPlaylistFromText(const QString &text, const QString &name = {});
    Q_INVOKABLE void importPlaylistFromLinks(const QVariantList &links, const QString &name = {});
    Q_INVOKABLE void deletePlaylist(double id);
    Q_INVOKABLE void reorderPlaylists(const QVariantList &ids);
    // 歌单内曲目排序：pid + 完整的新顺序 trackIds
    Q_INVOKABLE void reorderPlaylistTracks(double playlistId, const QVariantList &trackIds);
    // 关注歌手 / 收藏专辑：成功只发对应 changed，失败发 followFailed
    Q_INVOKABLE void setArtistSubscribed(double id, bool subscribed);
    Q_INVOKABLE void setAlbumSubscribed(double id, bool subscribed);
    // 评论点赞：kind 为 "song" / "playlist"；乐观更新该线程的热评与分页槽，失败回滚并发 commentLikeFailed
    Q_INVOKABLE void setCommentLiked(const QString &kind, double ownerId, double commentId, bool liked);
    // 评论互动：kind 为 "song" / "playlist"；targetUserId 是被抱一抱的评论作者
    Q_INVOKABLE void hugComment(const QString &kind, double ownerId, double commentId, double targetUserId);
    Q_INVOKABLE void reportComment(const QString &kind, double ownerId, double commentId, int reason);
    // 动态写：转发 / 删除 / 可见性（0 所有人, 1 关注, 2 仅自己, 6 互关）
    Q_INVOKABLE void forwardEvent(double eventId, double eventUserId, const QString &text);
    Q_INVOKABLE void deleteEvent(double eventId);
    Q_INVOKABLE void setEventPrivacy(double eventId, int privacy);
    // 发送文本 / 当前歌曲私信；成功后重取当前对话与会话列表，结果经 inboxMessageSent/Failed 发出
    Q_INVOKABLE void sendInboxText(double userId, const QString &text);
    Q_INVOKABLE void sendInboxSong(double userId, double songId, const QString &text = {});
    // 云盘上传：Web 路径，单文件 100 MB；结果经 cloudUpload* 信号发出
    Q_INVOKABLE void uploadCloudSong(const QString &filePath);
    Q_INVOKABLE void cancelCloudUpload();

public slots:
    // AudioEngine 打卡成功后调用：本地「最近播放」立刻反映刚听的歌，不必等下次 refresh
    void notePlayed(const QVariantMap &track);

    // --dump-store 用：发 refresh() 并等全部在途首屏请求落地（含兜底超时）
    void waitForInitial();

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
    // liked 是用户刚才的意图；失败时个人数据已经改回原状态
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
    // 按需请求失败（含信箱与私信对话）：请求时的 key 与给用户看的一句话；成功走 dataChanged
    void requestFailed(const QString &key, const QString &message);
    // 预期内的不可见状态（例如对方设置了隐私）：在对应页面内说明，不弹全局错误
    void requestRestricted(const QString &key, const QString &message);
    // 私信发送结果；成功后会重新拉当前对话与会话列表
    void inboxMessageSent(double userId);
    void inboxMessageFailed(double userId, const QString &message);

private slots:
    // NcmClient 每个请求的落地真相：收敛 online / sessionExpired 与欠账刷新
    void requestFinished(bool ok, bool networkFailure);
    // QNetworkInformation 的离线→在线沿：恢复后拉一次首屏（每次离线期间只欠一次）
    void connectionRegained();
    // 每分钟对一次墙钟：跨过 6:00 的换日点就重取每日推荐
    void checkDailyRollover();

private:
    // 发一条首屏请求并计数；waitForInitial 等计数归零
    void fetch(const QString &path, const QUrlQuery &query, bool personal, NcmClient::GetCallback callback,
               bool acceptNotLoggedIn = false);
    // 与 fetch 相同地计数，但无论成功失败都回调：批量请求要靠失败回调收尾，否则链会永久等待。
    void fetchAlways(const QString &path, const QUrlQuery &query, bool personal, NcmClient::GetCallback callback);
    void fetchAnonymous();
    void fetchAccount();
    void fetchPublicPersonal();
    void fetchAnonymousPlaylists();
    void fetchDaily();
    // 历史日推：可用日期（新的在前）与某一天的曲目
    void requestDailyHistory();
    void requestDailyHistoryDate(const QString &date);
    // 每日推荐在 6:00 换日：0:00–5:59 仍属于前一天（与界面上的「每天 6:00 更新」一致）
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
    // 云盘分页的共享状态：递归回调只持有 state，不形成 shared_ptr 自环
    // 首屏只取第一页（「我的」入口要的首数与容量都在里面）；打开云盘页时 request("cloud") 才取全
    struct CloudState;
    void fetchCloudPage(const std::shared_ptr<CloudState> &state);
    void requestCloud();
    void refreshCloud();
    // 歌单 / 红心的完整曲目：playlist.tracks 最多约 1000 条，其余用 trackIds + SDK 歌曲详情补齐
    using TracksCallback = std::function<void(const QVariantList &, const QJsonObject &, bool)>;
    void fetchPlaylistTracks(double id, bool personal, TracksCallback callback);
    // SDK 批量取歌曲详情（含失败分类与 epoch 过滤）；供歌单补齐与搜索封面补全共用
    void fetchSongDetails(const QList<double> &ids, bool personal,
                          std::function<void(const QHash<double, QVariantMap> &, bool)> callback);
    void resetPersonal();
    // 红心成功后同步 personal.liked.tracks（列表已加载时）：先找本地曲目，找不到再取详情
    void addLikedTrack(double songId);
    // 关注 / 收藏成功后同步收藏列表：取消就移掉，新收藏就清空等下次重取
    void updateSaved(const char *slot, double id, bool subscribed);
    void removeLikedTrack(double songId);
    QVariantMap trackById(double songId) const;
    // 红心的本地写入与服务器请求：同一首歌在途时记住最后一次意图，回包落地后追发
    void sendLike(double songId, bool liked);
    void setLikedLocal(double songId, bool liked);
    // 用户连续点击时先攒 300ms，只发最后一次意图；同一个 key 的后一次覆盖前一次
    void debounceWrite(const QString &key, std::function<void()> action);
    void flushDebouncedWrites();
    void flushLike(double songId);
    void flushCommentLike(const QString &key);
    void sendCommentLike(const QString &key, const QString &kind, double ownerId,
                         double commentId, bool liked);
    void applyCommentLike(const QString &kind, double ownerId, double commentId, bool liked, int delta);
    std::optional<bool> commentLiked(const QString &kind, double ownerId, double commentId) const;
    void syncLikedIdsCache();
    void syncLikedCountCache();
    // 网易的预期内隐私拒绝（用户主页/关注粉丝）：页面内说明，不当网络错误。
    static QString privacyMessage(const QJsonObject &body);
    // 个人请求失败的唯一收尾：分类、会话过期置位、每种失败固定一句给用户的话。
    // 返回空串表示服务器已接受（业务码 200）；分类只看传输结果与业务码，不看 message 文本。
    QString requestFailure(const NcmClient::Response &response);
    // GET 回调只有 doc/ok；构造同样的 Response，让 250/301 也走统一分类
    QString requestFailure(const QJsonDocument &doc, bool ok);
    // SDK 已经分好类：网络/业务码走同一套文案；解析错误用它自己的 fallback，绝不显示 parser 文本
    QString requestFailure(const ncm::sdk::Error &error, const QString &fallback);
    // 歌单写请求的共同部分：登录检查、epoch 防串号、错误消息
    void startPlaylistImport(const QString &playlistName, const QJsonArray &songs);
    void playlistWrite(const QString &path, const QJsonObject &payload, const QString &action,
                       std::function<void(const QJsonObject &)> onSuccess);
    void followWrite(const QString &path, const QJsonObject &payload, const QString &action,
                     std::function<void()> onSuccess);
    void requestLyrics(const QString &key, double songId);
    void requestPlaylist(const QString &key, double playlistId);
    void requestSearch(const QString &key, const QString &raw);
    void requestSearchUsers(const QString &key, const QString &raw);
    void requestSearchRadios(const QString &key, const QString &raw);
    void requestComments(const QString &key, double songId);
    void requestCommentPage(const QString &key, double songId, int offset);
    void requestHotCommentsFor(const QString &key, const QString &threadId, double ownerId,
                               const QString &ownerKey, const QString &slot);
    void requestCommentPageFor(const QString &key, const QString &threadId, double ownerId,
                               const QString &ownerKey, int offset, const QString &slot);
    void requestCommentRepliesFor(const QString &threadId, double ownerId,
                                  const QString &ownerKey, const QString &slot,
                                  const QString &failureKey, double commentId, qint64 before);
    // 歌单评论：A_PL_0_<id>，键为 playlistComments:<id>[:<offset>]
    void requestPlaylistComments(const QString &key, double playlistId);
    void requestPlaylistCommentPage(const QString &key, double playlistId, int offset);
    void requestPlaylistCommentReplies(double playlistId, double commentId, qint64 before);
    // 当前歌曲的相似歌曲 / 相似歌单（按 songid 取，不是首页的全局种子）
    void requestSimilarSongs(const QString &key, double songId);
    void requestSimilarPlaylists(const QString &key, double songId);
    void requestDefaultSearch();
    // 当前登录用户正在佩戴的头像挂件；profile 接口不返回它。
    void requestAvatarPendant();
    void requestUserPendant(double uid);
    void requestFriendListening();
    void requestArtist(const QString &key, double artistId);
    void requestArtistSongs(const QString &key, double artistId, int offset);
    void requestAlbum(const QString &key, double albumId);
    // 歌曲百科：完整 block 页 + 创作者 + 副歌时间；只读、不落盘
    void requestWiki(const QString &key, double songId);
    // 只知道 id 的歌曲：取详情，按 id 存进 data.song（链接打开、下载等共用）
    void requestSong(const QString &key, double songId);
    // -- 匿名发现：搜索联想、新歌/新碟/精品歌单/推荐 MV/节目、电台；只读、可落盘（联想除外）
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
    // -- 信箱：data.inbox / data.inboxThread；不落盘，退出/换号清空。
    // 私信发送是唯一的写操作，其余为只读。
    void requestInbox(int offset);
    void requestInboxThread(double userId, qint64 before);
    void sendInboxPayload(double userId, QUrlQuery form);
    // -- 听歌足迹：data.listenTotal / listenRealtime / listenRank；仅登录后
    void requestListenTotal();
    void requestListenRealtime(const QString &type);
    void requestListenRank(const QString &type);
    // -- 通知计数：data.notifications；前端按分类做角标
    void requestNotifications();
    // -- 社交：关注/粉丝/等级/收藏计数；列表只读，不做关注写
    void requestUserFollows(double uid, int offset);
    void requestUserFolloweds(double uid, int offset);
    void requestPeople(const char *slot, const QString &path,
                       ncm::sdk::Result<ncm::sdk::FollowPage> (*parse)(const QJsonObject &),
                       const QString &failText, double uid, int offset, bool newestFirst);
    void requestUserLevel();
    void requestUserSubcount();
    // -- 用户动态：需要登录；别人的主页也能看。cursor 为第一页时传 SDK 的初始值 -1
    void requestUserEvents(const QString &key, double uid, qint64 cursor);
    // -- 收藏列表：歌手 / 专辑 / MV+视频；分页从 0 开始
    void requestSavedArtists(int offset);
    void requestSavedAlbums(int offset);
    void requestSavedMvs(int offset);
    // -- 通知列表：系统通知 / 评论 / @我；游标分页（前两者）与 offset 分页（@我）
    void requestNotices(qint64 before);
    void requestCommentNotices(qint64 before);
    void requestForwards(int offset);
    // -- 动态封面：签名 URL，只进内存；没有封面不是失败
    void requestDynamicCover(double songId);
    // -- 评论楼中楼：data.commentReplies；只读
    void requestCommentReplies(double songId, double commentId, qint64 before);
    // -- 逐字歌词：data.lyricsNew = { songId, lines }，lines 与普通歌词同形，有 yrc 时每句多 words
    void requestLyricsNew(double songId);
    // 首屏的 stale-while-revalidate：启动时先放上次的值，refresh() 的结果陆续覆盖
    void restoreScreen();
    QString personalKey() const;
    QString personalSlotKey(const QString &slot) const;
    // 相似歌曲的种子（红心第一首，未登录退回热歌榜第一首）到齐后发一次
    void maybeFetchSimilar();

    // 归一化结果写回 m_data / m_personal 并 NOTIFY
    void put(const char *key, const QVariant &value, bool personalSide);
    // 按 id 存的详情槽：m_data[slot][id] = value（personalSide 时在 m_personal），只留最近 8 个 id（最久未写的先丢）
    void putKeyed(const char *slot, const QString &id, const QVariant &value, bool personalSide = false);
    // 按槽增量落盘：只重写变动的槽，不整包重序列化个人快照
    void persistScreenSlot(const QString &slot, const QVariant &value);
    void persistPersonalSlot(const QString &slot, const QVariant &value);
    // 分页槽：第一页（append 为 false）整槽换成这一页；之后的页把 itemsKey 下的条目接在已有的后面
    //（按 id/vid 去重：缓存命中后再刷新会把同一页送来两次），其余字段（more、next、计数）取这一页的
    void putPage(const char *key, QVariantMap page, bool append, bool personalSide, const char *itemsKey = "items");
    void setOnline(bool online);
    void setSessionExpired(bool expired);

    NcmClient *m_client;
    std::function<QDateTime()> m_clock;
    CloudUploader *m_cloudUploader = nullptr;
    bool m_cloudLoading = false;   // 正在逐页取全；取全之后 request("cloud") 不再发请求
    bool m_cloudComplete = false;
    QVariantMap m_data;
    QVariantMap m_personal;
    QVariantMap m_emptyPersonal;     // 个人骨架（换账号时清回它）
    QHash<QString, QStringList> m_keyedOrder;   // 各按 id 存的槽里 id 的先后：超出上限时先丢最早的
    QHash<double, QVariantMap> m_userPendants;   // 用户页挂件，独立于 QueryCache；失败不覆盖
    QSet<double> m_userPendantInFlight;
    QSet<QString> m_refilling;       // 正在续取的流（fm），见 beginRefill
    QVariantMap m_similarSeed;
    bool m_similarFired = false;
    double m_heartSeedId = 0;        // 心动模式当前（或在途）的种子：红心第一首
    QDate m_dailyDay;                // 手里的每日推荐属于哪个服务日；无效 = 还没取到过
    QDateTime m_dailyTriedAt;        // 最近一次请求每日推荐的时刻（取不到时据此隔一阵再试）
    bool m_online = true;
    bool m_sessionExpired = false;
    QNetworkInformation *m_netInfo = nullptr;
    bool m_refreshOwed = false;      // 离线期间欠下的恢复刷新；到账后只还一次
    QueryCache m_cache;              // 按需数据与首屏快照的缓存（~/.cache/yunting/queries.db，SQLite）
    RequestLedger m_requests;        // 单槽数据的请求代号：旧页面晚到的回包不能覆盖新页面
    int m_pending = 0;               // 首屏在途请求计数
    quint64 m_epoch = 0;             // 退出登录/换账号时递增，旧账号的回包不再写入
    quint64 m_searchGeneration = 0;   // 每次搜索递增：旧搜索的晚到结果不能覆盖新词
    double m_accountUid = 0;         // 上次拉到的账号 userId（昵称不可靠，换账号看它）
    struct LikeState {
        bool serverState = false;   // 服务器已确认的状态
        bool desired = false;       // 用户最后一次意图
        bool inFlight = false;      // 请求已发出；期间的点击只改 desired
    };
    QHash<double, LikeState> m_likes;   // 同一首歌的红心请求在途/防抖中排队最后一次意图
    QSet<double> m_likedIdSet;
    int m_likedVersion = 0;
    double m_likedCount = 0;
    quint64 m_likeGeneration = 0;       // 每次红心改动递增：旧的 like/get 快照要与本地合并
    QSet<double> m_likeTouched;         // 上次快照之后改过的歌
    struct CommentLikeState {
        bool serverState = false;
        bool desired = false;
        bool inFlight = false;
    };
    QHash<QString, CommentLikeState> m_commentLikes; // kind:ownerId:commentId 的防抖/在途意图
    QTimer m_writeDebounce;
    QTimer m_dailyTimer;             // 每分钟对墙钟，跨过 6:00 就重取每日推荐
    QHash<QString, std::function<void()>> m_debouncedWrites;
    QList<QPair<QString, QPointer<StoreTrackList>>> m_trackLists;

    void notifyTrackLists(const QString &slot, bool personalSide);
    void notifyAllTrackLists();
};
