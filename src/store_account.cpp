// Store 的首屏账号链：匿名首页、账号、每日推荐、红心列表、心动、私人雷达、最近播放、云盘。
#include "store.h"

#include "clouduploader.h"
#include "json_util.h"
#include "normalize.h"
#include "sdk/account_feed.h"
#include "sdk/track.h"

#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>

using namespace ncm;

namespace {
constexpr double HotChart = 3778678, Radar = 3136952023;

QVariantList playlistCardStubs(const QJsonArray &array, const char *coverKey)
{
    const auto parsed = sdk::parsePlaylistCards(array, coverKey);
    if (!parsed) return {};
    QVariantList cards; cards.reserve(parsed.value->size());
    for (const sdk::PlaylistCard &c : *parsed.value) {
        QVariantMap card = sdk::playlistCardToVariantMap(c);
        card.insert("tracks", QVariantList{}); card.insert("description", QString{});
        cards.append(std::move(card));
    }
    return cards;
}

bool okResp(const QJsonDocument &doc, bool ok)
{
    const QJsonValue code = doc.object().value("code");
    return ok && (code.isUndefined() || code.toInt() == 200);
}
} // namespace

void Store::fetchAnonymous()
{
    fetch(QStringLiteral("api/toplist/detail"), {}, false, [this](const QJsonDocument &doc, bool ok) {
        QVariantList toplists;
        if (ok) if (const auto parsed = sdk::parseToplists(body(doc)))
            for (const sdk::Toplist &t : *parsed.value) {
                QVariantList preview;
                for (const sdk::ToplistPreview &p : t.preview) preview.append(QVariantMap{{"name", p.name}, {"artist", p.artist}});
                toplists.append(QVariantMap{{"id", t.id}, {"name", t.name}, {"cover", ncmSized(t.cover, 300)},
                                            {"update", t.update}, {"count", t.count}, {"preview", preview}});
            }
        put("toplists", toplists, false);
    });

    fetchPlaylistTracks(HotChart, false, [this](const QVariantList &tracks, const QJsonObject &hot, bool ok) {
        if (!ok) return;
        put("tracks", tracks, false);
        put("playlist", QVariantMap{{"id", hot.value("id").toDouble()}, {"name", hot.value("name").toString()},
                                    {"cover", ncmSized(hot.value("coverImgUrl"), 400)},
                                    {"description", ncmFirstLine(hot.value("description").toString())},
                                    {"count", hot.value("trackCount").toDouble()}, {"plays", hot.value("playCount").toDouble()}}, false);
        if (!tracks.isEmpty()) { m_similarSeed = tracks.at(0).toMap(); if (!m_client->hasMusicU()) maybeFetchSimilar(); }
    });

    fetch(QStringLiteral("api/hotsearchlist/get"), {}, false, [this](const QJsonDocument &doc, bool ok) {
        QVariantList hot;
        if (ok) if (const auto parsed = sdk::parseHotSearches(body(doc)))
            for (const sdk::HotSearch &item : *parsed.value) hot.append(QVariantMap{{"word", item.word}, {"note", item.note}, {"score", item.score}});
        put("hotSearches", hot, false);
    });
}

void Store::fetchAccount()
{
    fetch(QStringLiteral("api/nuser/account/get"), {}, true, [this](const QJsonDocument &doc, bool ok) {
        const QJsonObject profile = body(doc).value("profile").toObject();
        const double uid = profile.value("userId").toDouble();
        setSessionExpired(ok && uid <= 0);
        if ((ok && uid > 0 && ((m_accountUid > 0 && uid != m_accountUid) || m_accountUid <= 0))
            || (ok && uid <= 0 && (m_accountUid > 0 || !m_personal.value("account").isNull()))) {
            ++m_epoch; m_cache.clear(); m_accountUid = 0; m_likes.clear(); m_likeTouched.clear();
            resetPersonal(); fetchAnonymous(); fetchPublicPersonal();
        }
        if (uid <= 0) { if (ok) qWarning() << "session expired, serving anonymous personal data"; return fetchAnonymousPlaylists(); }
        m_accountUid = uid; m_cache.remember(QStringLiteral("screen:uid"), uid);
        const QVariantMap oldAccount = m_personal.value("account").toMap();
        const QString oldPendant = oldAccount.value("id").toDouble() == uid ? oldAccount.value("avatarPendant").toString() : QString();
        QVariantMap account = ncmProfile(profile, 96, 1200);
        account.insert("vip", profile.value("vipType").toDouble() > 0);
        if (!oldPendant.isEmpty() && account.value("avatarPendant").toString().isEmpty()) account.insert("avatarPendant", oldPendant);
        put("account", account, true);
        requestAvatarPendant(); requestFriendListening();

        const quint64 likeGeneration = m_likeGeneration;
        fetch(QStringLiteral("api/song/like/get"), query({{"uid", num(uid)}}), true, [this, likeGeneration](const QJsonDocument &doc, bool) {
            QVariantList ids; QSet<double> serverIds;
            if (const auto parsed = sdk::parseLikedIds(body(doc))) {
                ids.reserve(parsed.value->ids.size());
                for (double songId : parsed.value->ids) { ids.append(songId); serverIds.insert(songId); }
            }
            if (likeGeneration != m_likeGeneration) {
                for (double songId : std::as_const(m_likeTouched)) {
                    const bool local = isLiked(songId), present = serverIds.contains(songId);
                    if (local && !present) ids.append(songId);
                    else if (!local && present) ids.removeIf([songId](const QVariant &v) { return v.toDouble() == songId; });
                }
            } else m_likeTouched.clear();
            put("likedIds", ids, true);
        });
        fetchDaily(); fetchUserLists(uid); fetchRadar();
    }, /*acceptNotLoggedIn=*/true);
}

void Store::fetchPublicPersonal()
{
    fetch(QStringLiteral("api/v1/radio/get"), {}, true, [this](const QJsonDocument &doc, bool) {
        if (const auto parsed = sdk::parseTracks(arr(body(doc), "data"))) {
            m_requests.begin(QStringLiteral("fm"));
            put("fm", QVariantMap{{"tracks", sdk::tracksToVariantList(*parsed.value)}}, true);
        }
    });
}

void Store::fetchAnonymousPlaylists()
{
    fetch(QStringLiteral("api/personalized/playlist"), query({{"limit", "12"}}), false, [this](const QJsonDocument &doc, bool) {
        if (const QVariantList cards = playlistCardStubs(arr(body(doc), "result"), "picUrl");
            !cards.isEmpty() || arr(body(doc), "result").isEmpty())
            put("playlists", cards, true);
    });
}

void Store::fetchDaily()
{
    const QDateTime now = m_clock(); const QDate day = dailyServiceDay(now); m_dailyTriedAt = now;
    if (!m_personal.value("dailyHistory").isNull()) requestDailyHistory();
    const quint64 token = m_requests.begin(QStringLiteral("daily"));
    fetchAlways(QStringLiteral("api/v3/discovery/recommend/songs"), {}, true, [this, day, token](const QJsonDocument &doc, bool ok) {
        if (!m_requests.current(QStringLiteral("daily"), token) || !okResp(doc, ok)) return;
        QString date = day.toString(QStringLiteral("MM月dd日")); if (date.startsWith(u'0')) date.remove(0, 1);
        const QJsonObject data = body(doc).value("data").toObject();
        QHash<double, QString> reasons;
        for (const QJsonValue &r : arr(data, "recommendReasons")) reasons.insert(r.toObject().value("songId").toDouble(), r.toObject().value("reason").toString());
        QJsonArray privileges = arr(data, "privileges"); if (privileges.isEmpty()) privileges = arr(body(doc), "privileges");
        const auto parsed = sdk::parseTracks(take(arr(data, "dailySongs"), 30), privileges);
        if (!parsed) return;
        m_dailyDay = day;
        QVariantList tracks; tracks.reserve(parsed.value->size());
        for (const sdk::Track &t : *parsed.value) tracks.append(sdk::trackToVariantMap(t, reasons.value(double(t.id))));
        put("daily", QVariantMap{{"date", date}, {"day", QString::number(day.day())}, {"tracks", tracks}}, true);
    });
}

void Store::requestDailyHistory()
{
    const quint64 token = m_requests.begin(QStringLiteral("dailyHistory"));
    fetchAlways(QStringLiteral("api/discovery/recommend/songs/history/recent"), {}, true, [this, token](const QJsonDocument &doc, bool ok) {
        if (!m_requests.current(QStringLiteral("dailyHistory"), token)) return;
        if (!okResp(doc, ok)) return void(emit requestFailed(QStringLiteral("dailyHistory"), QStringLiteral("暂时取不到历史日推")));
        const QJsonObject data = body(doc).value("data").toObject();
        QVariantList dates; for (const QJsonValue &v : arr(data, "dates")) dates.append(v.toString());
        QVariantMap history = m_personal.value("dailyHistory").toMap(), byDate;
        const QVariantMap fetched = history.value("byDate").toMap();
        for (const QVariant &d : std::as_const(dates)) if (fetched.contains(d.toString())) byDate.insert(d.toString(), fetched.value(d.toString()));
        history.insert("dates", dates); history.insert("description", data.value("description").toString());
        history.insert("noHistoryMessage", data.value("noHistoryMessage").toString()); history.insert("byDate", byDate);
        put("dailyHistory", history, true);
    });
}

void Store::requestDailyHistoryDate(const QString &date)
{
    if (date.isEmpty()) return;
    const QString key = QStringLiteral("dailyHistory:") + date;
    const quint64 token = m_requests.begin(key);
    fetchAlways(QStringLiteral("api/discovery/recommend/songs/history/detail"), query({{"date", date}}), true, [this, date, key, token](const QJsonDocument &doc, bool ok) {
        if (!m_requests.current(key, token)) return;
        const auto parsed = sdk::parseTracks(arr(body(doc).value("data").toObject(), "songs"), {});
        if (!okResp(doc, ok) || !parsed || parsed.value->empty()) return void(emit requestFailed(key, QStringLiteral("暂时取不到这一天的推荐")));
        QVariantMap history = m_personal.value("dailyHistory").toMap(), byDate = history.value("byDate").toMap();
        byDate.insert(date, QVariantMap{{"tracks", sdk::tracksToVariantList(*parsed.value)}});
        history.insert("byDate", byDate); put("dailyHistory", history, true);
    });
}

void Store::fetchUserLists(double uid)
{
    fetch(QStringLiteral("api/user/playlist"), query({{"uid", num(uid)}, {"limit", "1000"}, {"offset", "0"}}), true, [this, uid](const QJsonDocument &doc, bool ok) {
        const QJsonArray lists = arr(body(doc), "playlist");
        if (!ok || lists.isEmpty()) return;
        QVariantList mine, subscribed;
        for (int i = 1; i < lists.size(); ++i)
            if (const auto card = sdk::parsePlaylistCard(lists.at(i).toObject(), "coverImgUrl"))
                (double(card.value->creatorId) == uid ? &mine : &subscribed)->append(sdk::playlistCardToVariantMap(*card.value));
        put("mine", mine, true); put("subscribed", subscribed, true);
        fetchLiked(lists.at(0).toObject());
    });
}

void Store::fetchLiked(const QJsonObject &likedList)
{
    fetchPlaylistTracks(likedList.value("id").toDouble(), true, [this](const QVariantList &tracks, const QJsonObject &liked, bool ok) {
        if (ok) putLiked(QVariantMap{{"id", liked.value("id").toDouble()}, {"count", liked.value("trackCount").toDouble()}, {"tracks", tracks}});
    });
}

void Store::putLiked(const QVariantMap &liked)
{
    put("liked", liked, true);
    const QVariantList tracks = liked.value("tracks").toList();
    const QVariantMap seed = tracks.isEmpty() ? QVariantMap{} : tracks.first().toMap();
    const double seedId = seed.value("id").toDouble();
    if (seedId == m_heartSeedId) return;
    m_heartSeedId = seedId;
    if (seed.isEmpty()) put("heart", QVariant::fromValue(nullptr), true);
    else fetchHeart(seed, liked.value("id").toDouble());
}

void Store::fetchHeart(const QVariantMap &seed, double likedId)
{
    m_similarSeed = seed; maybeFetchSimilar();
    fetchHeartBatch(seed.value("id").toDouble(), likedId, [this, seed](const QVariantList &tracks, bool ok) {
        if (seed.value("id").toDouble() != m_heartSeedId) return;
        if (!ok) { m_heartSeedId = 0; return; }
        put("heart", QVariantMap{{"seed", seed}, {"tracks", tracks.mid(0, 30)}}, true);
    });
}

void Store::requestHeartFrom(const QString &key, double songId)
{
    const double likedId = m_personal.value("liked").toMap().value("id").toDouble();
    if (songId <= 0) return;
    if (likedId <= 0) return void(emit requestFailed(key, QStringLiteral("红心列表还没有加载")));
    put("heartFrom", QVariant::fromValue(nullptr), false);
    fetchHeartBatch(songId, likedId, [this, key, songId](const QVariantList &tracks, bool ok) {
        if (!ok || tracks.isEmpty()) emit requestFailed(key, QStringLiteral("暂时取不到心动模式的推荐"));
        else put("heartFrom", QVariantMap{{"seed", songId}, {"tracks", tracks}}, false);
    });
}

bool Store::beginRefill(const char *stream) { if (m_refilling.contains(QLatin1String(stream))) return false; m_refilling.insert(QLatin1String(stream)); return true; }

void Store::endRefill(const char *stream, quint64 generation, const QVariantList &batch)
{
    m_refilling.remove(QLatin1String(stream));
    if (!m_requests.current(QLatin1String(stream), generation)) return;
    QVariantMap current = m_personal.value(QLatin1String(stream)).toMap();
    if (current.isEmpty()) return;
    QVariantList tracks = current.value("tracks").toList(); QSet<double> seen;
    for (const QVariant &t : std::as_const(tracks)) seen.insert(t.toMap().value("id").toDouble());
    const qsizetype before = tracks.size();
    for (const QVariant &t : batch) if (!seen.contains(t.toMap().value("id").toDouble())) tracks.append(t);
    if (tracks.size() == before) return;
    current.insert("tracks", tracks); put(stream, current, true);
}

void Store::fetchHeartBatch(double songId, double likedId, std::function<void(const QVariantList &, bool)> done)
{
    fetchAlways(QStringLiteral("api/playmode/intelligence/list"),
                query({{"songId", num(songId)}, {"type", "fromPlayAll"}, {"playlistId", num(likedId)}, {"startMusicId", num(songId)}, {"count", "1"}}),
                true, [this, done = std::move(done)](const QJsonDocument &doc, bool ok) {
        if (!requestFailure(doc, ok).isEmpty()) return done({}, false);
        const QJsonObject resp = body(doc);
        QJsonArray songs; for (const QJsonValue &x : arr(resp, "data")) songs.append(x.toObject().value("songInfo").toObject());
        const auto parsed = sdk::parseTracks(songs, arr(resp, "privileges"));
        done(parsed ? sdk::tracksToVariantList(*parsed.value) : QVariantList{}, bool(parsed));
    });
}

void Store::fetchRadar()
{
    fetchPlaylistTracks(Radar, true, [this](const QVariantList &tracks, const QJsonObject &radar, bool ok) {
        if (ok) put("radar", QVariantMap{{"id", radar.value("id").toDouble()}, {"name", QStringLiteral("私人雷达")},
                                         {"description", radar.value("name").toString()}, {"cover", ncmSized(radar.value("coverImgUrl"), 300)}, {"tracks", tracks}}, true);
        fetchTail();
    });
}

void Store::fetchTail()
{
    fetch(QStringLiteral("api/v1/discovery/recommend/resource"), {}, true, [this](const QJsonDocument &doc, bool) {
        if (const QVariantList cards = playlistCardStubs(arr(body(doc), "recommend"), "picUrl");
            !cards.isEmpty() || arr(body(doc), "recommend").isEmpty())
            put("playlists", cards, true);
    });
    fetch(QStringLiteral("api/play-record/song/list"), query({{"limit", "300"}}), true, [this](const QJsonDocument &doc, bool) {
        const QJsonObject resp = body(doc), record = resp.value("data").toObject();
        QJsonArray privs = arr(record, "privileges"); if (privs.isEmpty()) privs = arr(resp, "privileges");
        QJsonArray songs; for (const QJsonValue &x : arr(record, "list")) songs.append(x.toObject().value("data").toObject());
        if (const auto parsed = sdk::parseTracks(songs, privs))
            put("recent", QVariantMap{{"total", record.value("total").toDouble()}, {"tracks", sdk::tracksToVariantList(*parsed.value)}}, true);
    });
    fetchCloudPage(std::make_shared<CloudState>(m_requests.begin(QStringLiteral("cloud")), false));
    m_cloudLoading = m_cloudComplete = false;
}

struct Store::CloudState { quint64 token; bool full; QVariantList tracks; double count = 0, size = 0, maxSize = 0; int offset = 0; };

void Store::requestCloud() { if (m_client->hasMusicU() && !m_cloudLoading && !m_cloudComplete) refreshCloud(); }
void Store::refreshCloud() { m_cloudLoading = true; m_cloudComplete = false; fetchCloudPage(std::make_shared<CloudState>(m_requests.begin(QStringLiteral("cloud")), true)); }

void Store::fetchCloudPage(const std::shared_ptr<CloudState> &state)
{
    fetchAlways(QStringLiteral("api/v1/cloud/get"), query({{"limit", "200"}, {"offset", QString::number(state->offset)}}), true,
                [this, state](const QJsonDocument &doc, bool ok) {
        if (!m_requests.current(QStringLiteral("cloud"), state->token)) return;
        if (!requestFailure(doc, ok).isEmpty()) { m_cloudLoading = false; return; }
        const QJsonObject resp = body(doc);
        state->count = resp.value("count").toDouble(); state->size = resp.value("size").toDouble(); state->maxSize = std::floor(resp.value("maxSize").toDouble());
        const QJsonArray items = arr(resp, "data");
        for (const QJsonValue &x : items) state->tracks.append(ncmCloudTrack(x.toObject()));
        state->offset += items.size();
        put("cloud", QVariantMap{{"count", state->count}, {"size", state->size}, {"maxSize", state->maxSize}, {"tracks", state->tracks}}, true);
        const bool more = !items.isEmpty() && state->offset < state->count;
        if (state->full && more) return fetchCloudPage(state);
        m_cloudLoading = false; m_cloudComplete = !more;
    });
}

void Store::uploadCloudSong(const QString &filePath)
{
    if (!m_client->hasMusicU()) return void(emit cloudUploadFailed(QStringLiteral("登录后才能上传到云盘")));
    if (m_cloudUploader) return void(emit cloudUploadFailed(QStringLiteral("已有上传任务在进行")));
    auto *uploader = new CloudUploader(m_client, this);
    m_cloudUploader = uploader;
    connect(uploader, &CloudUploader::progress, this, &Store::cloudUploadProgress);
    connect(uploader, &CloudUploader::finished, this, [this, uploader](double songId) { m_cloudUploader = nullptr; emit cloudUploadFinished(songId); refreshCloud(); uploader->deleteLater(); });
    connect(uploader, &CloudUploader::failed, this, [this, uploader](const QString &msg) { m_cloudUploader = nullptr; emit cloudUploadFailed(msg); uploader->deleteLater(); });
    uploader->upload(filePath);
}

void Store::cancelCloudUpload() { if (m_cloudUploader) m_cloudUploader->cancel(); }
