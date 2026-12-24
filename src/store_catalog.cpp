// Store 的目录/详情/发现/搜索/歌词/百科/评论只读与缓存模块。
#include "store.h"
#include "json_util.h"
#include "ncmclient.h"
#include "normalize.h"
#include "sdk/comment.h"
#include "sdk/discovery.h"
#include "sdk/dynamic_cover.h"
#include "sdk/feed.h"
#include "sdk/friend_listening.h"
#include "sdk/lyrics.h"
#include "sdk/mv_page.h"
#include "sdk/pendant.h"
#include "sdk/radio.h"
#include "sdk/search_default.h"
#include "sdk/search_people.h"
#include "sdk/search_suggest.h"
#include "sdk/song_wiki_service.h"
#include "sdk/track.h"
#include "sdk/track_service.h"

#include <QDateTime>
#include <QUrlQuery>
#include <algorithm>
#include <memory>

using namespace ncm;

namespace {
constexpr int kCommentPageSize = 20;

bool businessOk(const QJsonObject &resp)
{
    const QJsonValue code = resp.value("code");
    return code.isUndefined() || code.toInt() == 200;
}

template <typename T, typename Fn>
auto sdkDone(QueryCache::Done done, Fn &&toVariant)
{
    return [done = std::move(done), toVariant = std::forward<Fn>(toVariant)](sdk::Result<T> result) {
        if (!result) done({}, false);
        else done(toVariant(*result.value), true);
    };
}

template <typename T, typename Fn>
QVariantList mapList(const QList<T> &list, Fn &&fn)
{
    QVariantList out;
    out.reserve(list.size());
    for (const T &item : list) out.append(fn(item));
    return out;
}

template <typename T, typename Fn>
void fetchGetToDone(NcmClient *client, const QString &path, const QUrlQuery &params,
                    QueryCache::Done done, sdk::Result<T> (*parse)(const QJsonObject &), Fn &&map)
{
    client->get(path, params, false, [done = std::move(done), parse, map = std::forward<Fn>(map)](const QJsonDocument &doc, bool ok) {
        const QJsonObject resp = doc.object();
        const auto parsed = (ok && resp.value("code").toInt() == 200) ? parse(resp) : sdk::Result<T>{};
        if (!parsed) done({}, false);
        else done(map(*parsed.value), true);
    });
}

QVariantMap radioBase(const sdk::RadioStation &radio)
{
    return {
        {"id", double(radio.id)}, {"name", radio.name}, {"cover", radio.cover}, {"description", radio.description},
        {"dj", QVariantMap{{"id", double(radio.djId)}, {"name", radio.djName}, {"avatar", radio.djAvatar}}},
        {"programCount", double(radio.programCount)}, {"subCount", double(radio.subCount)}, {"playCount", double(radio.playCount)},
    };
}

QVariantMap suggestionsMap(const sdk::SearchSuggestions &suggestions)
{
    const QVariantList songs = mapList(suggestions.songs, [](const sdk::SearchSuggestSong &s) {
        return QVariantMap{{"id", double(s.id)}, {"name", s.name}, {"artist", s.artists.join(QStringLiteral(" / "))}, {"album", s.albumName}};
    });
    const QVariantList artists = mapList(suggestions.artists, [](const sdk::SearchSuggestArtist &a) {
        return QVariantMap{{"id", double(a.id)}, {"name", a.name}, {"cover", a.cover}};
    });
    const QVariantList albums = mapList(suggestions.albums, [](const sdk::SearchSuggestAlbum &a) {
        return QVariantMap{{"id", double(a.id)}, {"name", a.name}, {"artist", a.artistName}, {"artistId", double(a.artistId)}};
    });
    const QVariantList playlists = mapList(suggestions.playlists, [](const sdk::SearchSuggestPlaylist &p) {
        return QVariantMap{{"id", double(p.id)}, {"name", p.name}, {"cover", p.cover}, {"count", double(p.trackCount)}};
    });
    QVariantList order;
    for (const QString &cat : suggestions.order) order.append(cat);
    return {{"query", suggestions.query}, {"order", order}, {"songs", songs}, {"artists", artists}, {"albums", albums}, {"playlists", playlists}};
}

QString commentCursorKey(const QString &threadId, int offset)
{
    return QStringLiteral("commentCursor:%1:%2").arg(threadId).arg(offset);
}

QUrlQuery commentPageQuery(const QString &threadId, int offset, const QString &cursor)
{
    QUrlQuery q = query({{"threadId", threadId}, {"pageNo", QString::number(offset / kCommentPageSize + 1)},
                         {"pageSize", QString::number(kCommentPageSize)}, {"sortType", "3"}});
    if (!cursor.isEmpty()) q.addQueryItem(QStringLiteral("cursor"), cursor);
    return q;
}

} // namespace

void Store::maybeFetchSimilar()
{
    if (m_similarFired || m_similarSeed.isEmpty()) return;
    m_similarFired = true;
    fetch(QStringLiteral("api/v1/discovery/simiSong"),
          query({{"songid", m_similarSeed.value("id").toString()}, {"limit", "20"}}), false,
          [this](const QJsonDocument &doc, bool) {
        if (const auto parsed = sdk::parseTracks(arr(body(doc), "songs")))
            put("similar", QVariantMap{{"seed", m_similarSeed}, {"tracks", sdk::tracksToVariantList(*parsed.value)}}, true);
    });
}

void Store::requestMoreFm()
{
    if (!beginRefill("fm")) return;
    const quint64 generation = m_requests.token(QStringLiteral("fm"));
    fetchAlways(QStringLiteral("api/v1/radio/get"), {}, true, [this, generation](const QJsonDocument &doc, bool ok) {
        QVariantList batch;
        if (const auto parsed = sdk::parseTracks(arr(body(doc), "data")); requestFailure(doc, ok).isEmpty() && parsed)
            batch = sdk::tracksToVariantList(*parsed.value);
        endRefill("fm", generation, batch);
    });
}

void Store::request(const QString &key)
{
    const QStringList p = key.split(u':');
    const QString &head = p.at(0), &arg1 = p.value(1), &arg2 = p.value(2);
    const auto argNum = [&] { return arg1.toDouble(); };
    using Fn = void (Store::*)(const QString &, double);
    for (const auto &[k, fn] : std::initializer_list<std::pair<const char *, Fn>>{
             {"lyrics", &Store::requestLyrics}, {"playlist", &Store::requestPlaylist},
             {"similarSongs", &Store::requestSimilarSongs}, {"similarPlaylists", &Store::requestSimilarPlaylists},
             {"artist", &Store::requestArtist}, {"user", &Store::requestUser},
             {"mv", &Store::requestMv}, {"wiki", &Store::requestWiki},
             {"song", &Store::requestSong}, {"album", &Store::requestAlbum},
         })
        if (head == QLatin1String(k)) return (this->*fn)(key, argNum());

    if (head == QLatin1String("lyricsNew")) return requestLyricsNew(argNum());
    if (head == QLatin1String("searchSuggest")) return requestSearchSuggest(key, key.mid(14));
    if (head == QLatin1String("searchUsers")) return requestSearchUsers(key, key.mid(12));
    if (head == QLatin1String("searchRadios")) return requestSearchRadios(key, key.mid(13));
    if (head == QLatin1String("search")) return requestSearch(key, key.mid(7));
    if (head == QLatin1String("comments")) return p.size() >= 3 ? requestCommentPage(key, argNum(), arg2.toInt()) : requestComments(key, argNum());
    if (head == QLatin1String("playlistComments")) return p.size() >= 3 ? requestPlaylistCommentPage(key, argNum(), arg2.toInt()) : requestPlaylistComments(key, argNum());
    if (head == QLatin1String("playlistCommentReplies")) return requestPlaylistCommentReplies(argNum(), arg2.toDouble(), p.value(3).toLongLong());
    if (head == QLatin1String("commentReplies")) return requestCommentReplies(argNum(), arg2.toDouble(), p.value(3).toLongLong());
    if (head == QLatin1String("artistSongs")) return requestArtistSongs(key, argNum(), arg2.toInt());
    if (head == QLatin1String("userEvents")) return requestUserEvents(key, argNum(), p.size() >= 3 ? arg2.toLongLong() : -1);
    if (head == QLatin1String("library")) {
        if (arg1 == QLatin1String("artists")) return requestSavedArtists(arg2.toInt());
        if (arg1 == QLatin1String("albums")) return requestSavedAlbums(arg2.toInt());
        if (arg1 == QLatin1String("mvs")) return requestSavedMvs(arg2.toInt());
    } else if (head == QLatin1String("notify")) {
        const qint64 cursor = p.size() >= 3 ? arg2.toLongLong() : -1;
        if (arg1 == QLatin1String("notices")) return requestNotices(cursor);
        if (arg1 == QLatin1String("comments")) return requestCommentNotices(cursor);
        if (arg1 == QLatin1String("forwards")) return requestForwards(p.size() >= 3 ? arg2.toInt() : 0);
    }
    if (head == QLatin1String("dynamicCover")) return requestDynamicCover(argNum());
    if (head == QLatin1String("inboxThread")) return requestInboxThread(argNum(), arg2.toLongLong());
    if (head == QLatin1String("inbox")) return requestInbox(arg1.toInt());
    if (key == QLatin1String("listen:total")) return requestListenTotal();
    if (key == QLatin1String("listen:week") || key == QLatin1String("listen:month")) return requestListenRealtime(arg1);
    if (head == QLatin1String("listenRank")) return requestListenRank(arg1);
    if (head == QLatin1String("userFollows")) return requestUserFollows(argNum(), arg2.toInt());
    if (head == QLatin1String("userFolloweds")) return requestUserFolloweds(argNum(), arg2.toInt());
    if (head == QLatin1String("dailyHistory") && !arg1.isEmpty()) return requestDailyHistoryDate(arg1);
    if (key.startsWith(QLatin1String("discover:highquality:"))) return requestHighQuality(arg2, p.value(3).toLongLong());
    if (head == QLatin1String("radio")) return requestRadio(argNum(), arg2.toInt());
    if (key.startsWith(QLatin1String("heart:from:"))) return requestHeartFrom(key, arg2.toDouble());
    for (const auto &[exact, fn] : std::initializer_list<std::pair<const char *, void (Store::*)()>>{
             {"cloud", &Store::requestCloud}, {"defaultSearch", &Store::requestDefaultSearch},
             {"friendsListening", &Store::requestFriendListening}, {"notifications", &Store::requestNotifications},
             {"userLevel", &Store::requestUserLevel}, {"userSubcount", &Store::requestUserSubcount},
             {"dailyHistory", &Store::requestDailyHistory}, {"discover:newSongs", &Store::requestNewSongs},
             {"discover:newAlbums", &Store::requestNewAlbums}, {"discover:highqualityTags", &Store::requestHighQualityTags},
             {"playlistCatalogue", &Store::requestPlaylistCatalogue}, {"discover:mvs", &Store::requestRecommendedMvs},
             {"discover:programs", &Store::requestRecommendedPrograms}, {"fm:next", &Store::requestMoreFm},
         })
        if (key == QLatin1String(exact)) return (this->*fn)();
    qWarning() << "unknown store key:" << head;
}

void Store::requestLyrics(const QString &key, double songId)
{
    if (!(songId > 0)) return;
    queryKeyedSlot(key, "lyrics", num(songId), [this, songId](QueryCache::Done done) {
        m_client->get(QStringLiteral("api/song/lyric"), query({{"id", num(songId)}, {"lv", "-1"}, {"tv", "-1"}}), false,
                      [done, songId](const QJsonDocument &doc, bool ok) {
            const QJsonObject resp = body(doc);
            const auto parsed = ok ? sdk::parseSongLyrics(resp, qint64(songId)) : sdk::Result<sdk::SongLyrics>{};
            if (!ok || !parsed) return done({}, false);
            const sdk::SongLyrics &l = *parsed.value;
            if (l.lrc.isEmpty() && l.tlyric.isEmpty() && !l.pureMusic && !l.uncollected) return done({}, false);
            done(QVariantMap{{"lines", ncmParseLrc(l.lrc, l.tlyric)}, {"pureMusic", l.pureMusic}}, businessOk(resp));
        });
    });
}

void Store::requestLyricsNew(double songId)
{
    if (songId <= 0) return;
    querySlot(QStringLiteral("lyricsNew:") + num(songId), "lyricsNew", [this, songId](QueryCache::Done done) {
        m_client->get(QStringLiteral("api/song/lyric/v1"),
                      query({{"id", num(songId)}, {"cp", "false"}, {"tv", "0"}, {"lv", "0"},
                             {"rv", "0"}, {"kv", "0"}, {"yv", "0"}, {"ytv", "0"}, {"yrv", "0"}}),
                      false, [done, songId](const QJsonDocument &doc, bool ok) {
            const auto parsed = ok ? sdk::parseSongLyrics(body(doc), qint64(songId)) : sdk::Result<sdk::SongLyrics>{};
            if (!ok || !parsed) return done({}, false);
            const sdk::SongLyrics &l = *parsed.value;
            const QString ytlrc = l.ytlrc.isEmpty() ? l.tlyric : l.ytlrc;
            done(QVariantMap{{"songId", songId}, {"lines", l.yrc.isEmpty() ? ncmParseLrc(l.lrc, l.tlyric) : ncmParseYrc(l.yrc, ytlrc)}}, true);
        });
    });
}

void Store::requestSong(const QString &key, double songId)
{
    if (!(songId > 0)) return;
    queryKeyedSlot(key, "song", num(songId), [this, songId](QueryCache::Done done) {
        sdk::fetchSongDetails(*m_client, {qint64(songId)}, m_client->hasMusicU(), this,
                              [done, songId](sdk::Result<QList<sdk::Track>> result) {
            if (!result || result.value->isEmpty() || result.value->first().id != qint64(songId)) done({}, false);
            else done(sdk::trackToVariantMap(result.value->first()), true);
        });
    });
}

void Store::requestWiki(const QString &key, double songId)
{
    if (!(songId > 0)) return;
    queryKeyedSlot(key, "wiki", num(songId), [this, songId](QueryCache::Done done) {
        sdk::fetchSongWiki(*m_client, {qint64(songId)}, this,
                           sdkDone<sdk::SongWiki>(done, [](const sdk::SongWiki &w) { return w.toVariantMap(); }));
    });
}

void Store::requestPlaylist(const QString &key, double playlistId)
{
    if (!(playlistId > 0)) return;
    m_cache.query(key, [this, playlistId](QueryCache::Done done) {
        fetchPlaylistTracks(playlistId, true, [done, playlistId](const QVariantList &tracks, const QJsonObject &pl, bool ok) {
            if (!ok || pl.isEmpty()) return done({}, false);
            done(QVariantMap{
                {"tracks", tracks}, {"description", ncmFirstLine(pl.value("description").toString())},
                {"name", pl.value("name").toString()}, {"cover", ncmSized(pl.value("coverImgUrl"), 400)},
                {"count", pl.value("trackCount").toDouble()}, {"privacy", pl.value("privacy").toInt()},
                {"tags", pl.value("tags").toArray().toVariantList()}, {"id", playlistId},
            }, true);
        });
    }, [this, playlistId](const QVariant &detail) { putKeyed("playlistDetails", num(playlistId), detail, true); });
}

void Store::requestSearch(const QString &key, const QString &raw)
{
    const quint64 generation = ++m_searchGeneration;
    m_cache.query(key, [this, raw](QueryCache::Done done) {
        struct Pending { QVariantMap result; int left = 5; bool ok = true; };
        auto pending = std::make_shared<Pending>();
        pending->result = QVariantMap{{"query", raw}};
        const auto part = [this, raw, pending, done](const char *type, const char *limit, const char *field,
                                                      std::function<QVariant(const QJsonObject &)> pick) {
            m_client->get(QStringLiteral("api/search/get"), query({{"s", raw}, {"type", type}, {"limit", limit}}), false,
                          [this, pending, done, field, pick](const QJsonDocument &doc, bool ok) {
                const QJsonObject resp = body(doc);
                if (const QVariant picked = pick(resp.value("result").toObject()); picked.isValid())
                    pending->result.insert(QLatin1String(field), picked);
                else pending->ok = false;
                pending->ok = pending->ok && ok && businessOk(resp);
                if (--pending->left != 0) return;
                const QVariantList songs = pending->result.value("songs").toList();
                QList<double> ids; ids.reserve(songs.size());
                for (const QVariant &v : songs) ids.append(v.toMap().value("id").toDouble());
                fetchSongDetails(ids, false, [pending, done, songs](const QHash<double, QVariantMap> &details, bool detailsOk) {
                    if (detailsOk && !details.isEmpty()) {
                        QVariantList enriched; enriched.reserve(songs.size());
                        for (const QVariant &v : songs) {
                            const QVariantMap original = v.toMap();
                            enriched.append(details.value(original.value("id").toDouble(), original));
                        }
                        pending->result.insert(QStringLiteral("songs"), enriched);
                    }
                    done(pending->result, pending->ok);
                });
            });
        };
        const auto list = [](const QJsonObject &r, const char *k, QVariantMap (*fn)(const QJsonObject &)) {
            QVariantList out;
            for (const QJsonValue &v : arr(r, k)) out.append(fn(v.toObject()));
            return QVariant(out);
        };
        part("1", "100", "songs", [](const QJsonObject &r) -> QVariant {
            const auto parsed = sdk::parseTracks(arr(r, "songs"));
            return parsed ? QVariant(sdk::tracksToVariantList(*parsed.value)) : QVariant{};
        });
        for (const auto &[type, limit, field, fn] : std::initializer_list<std::tuple<const char *, const char *, const char *, QVariantMap (*)(const QJsonObject &)>>{
                 {"100", "30", "artists", ncmSearchArtist}, {"1000", "30", "playlists", ncmSearchPlaylist},
                 {"10", "30", "albums", ncmSearchAlbum}, {"1004", "12", "mvs", ncmSearchMv}})
            part(type, limit, field, [list, field, fn](const QJsonObject &r) { return list(r, field, fn); });
    }, [this, generation](const QVariant &result) {
        if (generation == m_searchGeneration) put("search", result, false);
    });
}

void Store::requestFriendListening()
{
    if (!m_client->hasMusicU()) return;
    const Guard g = guard(QStringLiteral("friendsListening"));
    sdk::fetchFriendListening(*m_client, this, [this, g](sdk::Result<sdk::FriendListeningPage> result) {
        if (!g.ok()) return;
        if (!result) return void(emit requestFailed(QStringLiteral("friendsListening"), QStringLiteral("暂时取不到好友在听")));
        const QVariantList items = mapList(result.value->items, [](const sdk::FriendListening &f) {
            const sdk::FriendListeningUser &u = f.user;
            return QVariantMap{
                {"userId", double(u.userId)}, {"name", u.name}, {"avatar", ncmSized(QJsonValue(u.avatar), 96)},
                {"avatarPendant", u.avatarPendant}, {"identityIcon", u.identityIcon}, {"signature", u.signature},
                {"mutual", u.mutual}, {"followed", u.followed}, {"vipType", double(u.vipType)}, {"vipLevel", u.vipLevel},
                {"lastListen", f.lastListen}, {"listenStatus", f.listenStatus}, {"lastTime", double(f.lastTime)},
                {"online", f.online}, {"inRoom", f.inRoom}, {"description", f.description},
            };
        });
        put("friendsListening", QVariantMap{
            {"items", items}, {"streakGlobalSwitch", result.value->streakGlobalSwitch},
            {"streakUserSwitch", result.value->streakUserSwitch}, {"matchButtonText", result.value->matchButtonText},
        }, false);
    });
}

void Store::requestAvatarPendant()
{
    if (!m_client->hasMusicU()) return;
    const Guard g = guard(QStringLiteral("avatarPendant"));
    sdk::fetchAvatarPendant(*m_client, 0, this, [this, g](sdk::Result<sdk::AvatarPendant> result) {
        if (!g.ok() || !result) return;
        QVariantMap account = m_personal.value("account").toMap();
        if (account.isEmpty()) return;
        account.insert("avatarPendant", result.value->preferredImage());
        put("account", account, true);
    });
}

void Store::requestUserPendant(double uid)
{
    if (!(uid > 0) || !m_client->hasMusicU() || m_userPendantInFlight.contains(uid)) return;
    const quint64 epoch = m_epoch;
    m_userPendantInFlight.insert(uid);
    sdk::fetchAvatarPendant(*m_client, qint64(uid), this, [this, uid, epoch](sdk::Result<sdk::AvatarPendant> result) {
        m_userPendantInFlight.remove(uid);
        if (epoch != m_epoch || !result) return;
        const sdk::AvatarPendant &p = *result.value;
        const QString image = p.preferredImage();
        m_userPendants.insert(uid, QVariantMap{
            {"id", double(p.id)}, {"name", p.name}, {"imageUrl", image}, {"imagePCUrl", p.pcUrl},
            {"imageAndroidUrl", p.androidUrl}, {"imageIosUrl", p.iosUrl}, {"previewImageUrl", p.previewUrl},
            {"type", p.type}, {"status", p.status},
        });
        QVariantMap all = m_data.value("user").toMap(), user = all.value(num(uid)).toMap();
        if (!user.isEmpty() && user.value("id").toDouble() == uid) {
            user.insert("avatarPendant", image); all.insert(num(uid), user); put("user", all, false);
        }
    });
}

void Store::requestDefaultSearch()
{
    querySlot(QStringLiteral("defaultSearch"), "defaultSearch", [this](QueryCache::Done done) {
        fetchGetToDone(m_client, QStringLiteral("api/search/defaultkeyword/get"), {}, std::move(done),
                       sdk::parseDefaultSearch, [](const sdk::DefaultSearch &v) {
            return QVariantMap{{"showKeyword", v.showKeyword}, {"realKeyword", v.realKeyword}, {"searchType", v.searchType},
                               {"action", v.action}, {"alg", v.alg}, {"imageUrl", v.imageUrl}};
        });
    });
}

void Store::requestSimilarSongs(const QString &key, double songId)
{
    if (!(songId > 0)) return;
    querySlot(key, "similarSongs", [this, songId](QueryCache::Done done) {
        m_client->get(QStringLiteral("api/v1/discovery/simiSong"), query({{"songid", num(songId)}, {"limit", "20"}}), false,
                      [done, songId](const QJsonDocument &doc, bool ok) {
            const QJsonObject resp = body(doc);
            const auto parsed = (ok && resp.value("code").toInt() == 200) ? sdk::parseTracks(arr(resp, "songs")) : sdk::Result<QList<sdk::Track>>{};
            if (!parsed) done({}, false);
            else done(QVariantMap{{"songId", songId}, {"tracks", sdk::tracksToVariantList(*parsed.value)}}, true);
        });
    });
}

void Store::requestSimilarPlaylists(const QString &key, double songId)
{
    if (!(songId > 0)) return;
    querySlot(key, "similarPlaylists", [this, songId](QueryCache::Done done) {
        m_client->get(QStringLiteral("api/discovery/simiPlaylist"), query({{"songid", num(songId)}, {"limit", "20"}, {"offset", "0"}}),
                      false, [done, songId](const QJsonDocument &doc, bool ok) {
            const QJsonObject resp = body(doc);
            const auto parsed = (ok && resp.value("code").toInt() == 200)
                ? sdk::parsePlaylistCards(arr(resp, "playlists"), "coverImgUrl") : sdk::Result<QList<sdk::PlaylistCard>>{};
            if (!parsed) return done({}, false);
            done(QVariantMap{{"songId", songId}, {"items", mapList(*parsed.value, sdk::playlistCardToVariantMap)}}, true);
        });
    });
}

void Store::requestCommentPage(const QString &key, double songId, int offset)
{
    requestCommentPageFor(key, QStringLiteral("R_SO_4_%1").arg(qlonglong(songId)), songId, QStringLiteral("songId"), offset, QStringLiteral("commentPage"));
}
void Store::requestPlaylistCommentPage(const QString &key, double playlistId, int offset)
{
    requestCommentPageFor(key, QStringLiteral("A_PL_0_%1").arg(qlonglong(playlistId)), playlistId, QStringLiteral("playlistId"), offset, QStringLiteral("playlistCommentPage"));
}

void Store::requestCommentPageFor(const QString &key, const QString &threadId, double ownerId,
                                  const QString &ownerKey, int offset, const QString &slot)
{
    if (!(ownerId > 0) || offset < 0) return;
    const quint64 token = m_requests.begin(slot);
    auto fetch = [this, threadId, ownerId, ownerKey, offset](QueryCache::Done done) {
        const auto fetchPage = [this, threadId, ownerId, ownerKey, offset, done](auto self, int pageOffset, const QString &cursor) -> void {
            m_client->get(QStringLiteral("api/v2/resource/comments"), commentPageQuery(threadId, pageOffset, cursor),
                          m_client->hasMusicU(), [this, threadId, ownerId, ownerKey, offset, done, self, pageOffset](const QJsonDocument &doc, bool ok) {
                const QJsonObject resp = body(doc);
                const auto parsed = (ok && resp.value("code").toInt() == 200) ? sdk::parseCommentPage(resp) : sdk::Result<sdk::CommentPage>{};
                if (!parsed) return done({}, false);
                const QList<sdk::Comment> &comments = parsed.value->comments;
                if (pageOffset != offset) {
                    if (comments.isEmpty()) return done({}, false);
                    if (offset < pageOffset + int(comments.size()))
                        return self(self, offset, QString::number(comments.at(offset - pageOffset - 1).time));
                    const QString next = parsed.value->cursor;
                    if (next.isEmpty()) done({}, false);
                    else self(self, pageOffset + int(comments.size()), next);
                    return;
                }
                const QVariantList items = mapList(comments, commentToVariantMap);
                const QString next = parsed.value->cursor;
                if (parsed.value->hasMore && !items.isEmpty() && !next.isEmpty())
                    m_cache.remember(commentCursorKey(threadId, offset + int(items.size())), next);
                done(QVariantMap{{ownerKey, ownerId}, {"offset", offset}, {"total", double(parsed.value->total)},
                                 {"more", parsed.value->hasMore}, {"items", items}}, true);
            });
        };
        const QString cursor = offset > 0 ? m_cache.peek(commentCursorKey(threadId, offset)).toString() : QString();
        fetchPage(fetchPage, cursor.isEmpty() ? 0 : offset, cursor);
    };
    auto deliver = [this, token, slot](const QVariant &page) { if (m_requests.current(slot, token)) put(slot.toUtf8().constData(), page, false); };
    if (m_client->hasMusicU()) m_cache.refresh(key, fetch, deliver);
    else m_cache.query(key, fetch, deliver);
}

void Store::requestComments(const QString &key, double songId)
{
    requestHotCommentsFor(key, QStringLiteral("R_SO_4_%1").arg(qlonglong(songId)), songId, QStringLiteral("songId"), QStringLiteral("comments"));
}
void Store::requestPlaylistComments(const QString &key, double playlistId)
{
    requestHotCommentsFor(key, QStringLiteral("A_PL_0_%1").arg(qlonglong(playlistId)), playlistId, QStringLiteral("playlistId"), QStringLiteral("playlistComments"));
}

void Store::requestHotCommentsFor(const QString &key, const QString &threadId, double ownerId,
                                  const QString &ownerKey, const QString &slot)
{
    if (!(ownerId > 0)) return;
    const quint64 token = m_requests.begin(slot);
    auto fetch = [this, threadId, ownerId, ownerKey](QueryCache::Done done) {
        m_client->get(QStringLiteral("api/v2/resource/comments"),
                      query({{"threadId", threadId}, {"pageNo", "1"}, {"pageSize", "10"}, {"sortType", "2"}}),
                      m_client->hasMusicU(), [done, ownerId, ownerKey](const QJsonDocument &doc, bool ok) {
            const QJsonObject resp = body(doc);
            const auto parsed = sdk::parseHotComments(resp);
            if (!parsed) return done({}, false);
            done(QVariantMap{{ownerKey, ownerId}, {"total", double(parsed.value->total)},
                             {"items", mapList(parsed.value->comments, commentToVariantMap)}}, ok && businessOk(resp));
        });
    };
    auto deliver = [this, token, slot](const QVariant &comments) { if (m_requests.current(slot, token)) put(slot.toUtf8().constData(), comments, false); };
    if (m_client->hasMusicU()) m_cache.refresh(key, fetch, deliver);
    else m_cache.query(key, fetch, deliver);
}

void Store::requestCommentReplies(double songId, double commentId, qint64 before)
{
    requestCommentRepliesFor(QStringLiteral("R_SO_4_%1").arg(num(songId)), songId, QStringLiteral("songId"),
                             QStringLiteral("commentReplies"), QStringLiteral("commentReplies:%1:%2").arg(num(songId), num(commentId)), commentId, before);
}
void Store::requestPlaylistCommentReplies(double playlistId, double commentId, qint64 before)
{
    requestCommentRepliesFor(QStringLiteral("A_PL_0_%1").arg(num(playlistId)), playlistId, QStringLiteral("playlistId"),
                             QStringLiteral("playlistCommentReplies"), QStringLiteral("playlistCommentReplies:%1:%2").arg(num(playlistId), num(commentId)), commentId, before);
}

void Store::requestCommentRepliesFor(const QString &threadId, double ownerId, const QString &ownerKey,
                                     const QString &slot, const QString &failureKey, double commentId, qint64 before)
{
    if (!(ownerId > 0) || !(commentId > 0)) return;
    const quint64 token = before > 0 ? m_requests.token(slot) : m_requests.begin(slot);
    m_client->queryWeapi(QStringLiteral("resource/comment/floor/get"),
                         {{"parentCommentId", num(commentId)}, {"threadId", threadId}, {"time", QString::number(before)}, {"limit", 20}},
                         true, [this, ownerId, ownerKey, slot, failureKey, commentId, before, token](const QJsonDocument &doc, bool ok) {
        if (!m_requests.current(slot, token)) return;
        const QJsonObject root = body(doc);
        const auto parsed = (ok && root.value("code").toInt() == 200) ? sdk::parseCommentReplies(root) : sdk::Result<sdk::CommentReplyPage>{};
        if (!parsed) return void(emit requestFailed(failureKey, QStringLiteral("暂时取不到评论回复")));
        QVariantList items;
        if (before > 0)
            if (const QVariant old = m_data.value(slot); old.toMap().value("commentId").toDouble() == commentId)
                items = old.toMap().value("items").toList();
        for (const sdk::Comment &comment : parsed.value->comments) items.append(commentToVariantMap(comment));
        const qint64 next = parsed.value->comments.isEmpty() ? before : parsed.value->comments.last().time;
        put(slot.toUtf8().constData(), QVariantMap{{ownerKey, ownerId}, {"commentId", commentId}, {"before", next},
                                                   {"more", parsed.value->more}, {"items", items}}, false);
    });
}

void Store::requestArtist(const QString &key, double artistId)
{
    if (!(artistId > 0)) return;
    queryKeyedSlot(key, "artist", num(artistId), [this, artistId](QueryCache::Done done) {
        struct State { QVariantMap artist; QVariantList albums; int left = 2; bool artistOk = false; };
        auto state = std::make_shared<State>();
        const auto finish = [state, done] {
            if (--state->left != 0) return;
            if (!state->artistOk) return done({}, false);
            state->artist.insert("albums", state->albums);
            done(state->artist, true);
        };
        m_client->get(QStringLiteral("api/v1/artist/%1").arg(qlonglong(artistId)), {}, m_client->hasMusicU(),
                      [state, finish](const QJsonDocument &doc, bool ok) {
            const QJsonObject a = body(doc).value("artist").toObject();
            const auto tracks = sdk::parseTracks(arr(body(doc), "hotSongs"));
            if (ok && !a.isEmpty() && tracks) {
                const QJsonArray aliases = arr(a, "alias");
                state->artist = {
                    {"id", a.value("id").toDouble()}, {"name", a.value("name").toString()},
                    {"cover", ncmSized(a.value("picUrl"), 400)},
                    {"alias", aliases.isEmpty() ? QString() : aliases.first().toString()},
                    {"description", a.value("briefDesc").toString()}, {"followed", a.value("followed").toBool()},
                    {"musicSize", a.value("musicSize").toDouble()}, {"albumSize", a.value("albumSize").toDouble()},
                    {"tracks", sdk::tracksToVariantList(*tracks.value)},
                };
                state->artistOk = true;
            }
            finish();
        });
        m_client->get(QStringLiteral("api/artist/albums/%1").arg(qlonglong(artistId)), query({{"limit", "200"}, {"offset", "0"}}),
                      false, [state, finish](const QJsonDocument &doc, bool ok) {
            if (ok) {
                for (const QJsonValue &v : arr(body(doc), "hotAlbums")) {
                    const QJsonObject a = v.toObject();
                    const double ms = a.value("publishTime").toDouble();
                    state->albums.append(QVariantMap{
                        {"id", a.value("id").toDouble()}, {"name", a.value("name").toString()}, {"cover", ncmSized(a.value("picUrl"), 300)},
                        {"year", ms > 0 ? QDateTime::fromSecsSinceEpoch(qlonglong(ms / 1000)).date().year() : 0}, {"count", a.value("size").toDouble()},
                    });
                }
            }
            finish();
        });
    });
}

void Store::requestAlbum(const QString &key, double albumId)
{
    if (!(albumId > 0)) return;
    queryKeyedSlot(key, "album", num(albumId), [this, albumId](QueryCache::Done done) {
        m_client->get(QStringLiteral("api/v1/album/%1").arg(qlonglong(albumId)), {}, false, [done](const QJsonDocument &doc, bool ok) {
            const QJsonObject resp = body(doc), a = resp.value("album").toObject();
            const auto tracks = (!ok || a.isEmpty()) ? sdk::Result<QList<sdk::Track>>{} : sdk::parseTracks(arr(resp, "songs"));
            if (!tracks) return done({}, false);
            const QJsonArray artists = arr(a, "artists");
            const QJsonObject first = artists.isEmpty() ? a.value("artist").toObject() : artists.first().toObject();
            done(QVariantMap{
                {"id", a.value("id").toDouble()}, {"name", a.value("name").toString()},
                {"artist", first.value("name").toString()}, {"artistId", first.value("id").toDouble()},
                {"cover", ncmSized(a.value("picUrl"), 400)}, {"description", a.value("description").toString()},
                {"company", a.value("company").toString()}, {"subscribed", a.value("isSub").toBool()},
                {"publishTime", a.value("publishTime").toDouble()}, {"tracks", sdk::tracksToVariantList(*tracks.value)},
            }, true);
        });
    });
}

void Store::requestArtistSongs(const QString &key, double artistId, int offset)
{
    if (!(artistId > 0)) return;
    const quint64 token = offset > 0 ? m_requests.token(QStringLiteral("artistSongs")) : m_requests.begin(QStringLiteral("artistSongs"));
    m_cache.query(key, [this, artistId, offset](QueryCache::Done done) {
        m_client->get(QStringLiteral("api/v1/artist/songs"),
                      query({{"id", num(artistId)}, {"limit", "50"}, {"offset", QString::number(offset)}, {"order", "hot"}}), false,
                      [done, artistId, offset](const QJsonDocument &doc, bool ok) {
            const QJsonObject resp = body(doc);
            const auto parsed = sdk::parseTracks(arr(resp, "songs"));
            if (!parsed) return done({}, false);
            const QVariantList tracks = sdk::tracksToVariantList(*parsed.value);
            const double total = resp.value("total").toDouble();
            done(QVariantMap{{"artistId", artistId}, {"offset", offset}, {"total", total},
                             {"more", resp.value("more").toBool() || (total > 0 && offset + tracks.size() < total)},
                             {"tracks", tracks}}, ok && resp.value("code").toInt() == 200);
        });
    }, [this, token](const QVariant &page) { if (m_requests.current(QStringLiteral("artistSongs"), token)) put("artistSongs", page, false); });
}

void Store::requestMv(const QString &key, double mvId)
{
    if (!(mvId > 0)) return;
    const QString id = num(mvId), slot = QStringLiteral("mv:") + id;
    const quint64 token = m_requests.begin(slot);
    if (const QVariantMap shown = m_data.value(QStringLiteral("mv")).toMap().value(id).toMap(); !shown.value("url").toString().isEmpty()) {
        QVariantMap cleared = shown;
        for (const auto &[k, v] : std::initializer_list<std::pair<const char *, QVariant>>{
                 {"url", QString{}}, {"br", 0.0}, {"size", 0.0}, {"expires", 0.0}, {"urlPending", true}})
            cleared.insert(k, v);
        putKeyed("mv", id, cleared);
    }

    struct State { QVariantMap mv, url; bool detailOk = false, urlSettled = false; };
    auto state = std::make_shared<State>();
    const auto deliver = [this, state, slot, token, id] {
        if (!m_requests.current(slot, token) || !state->detailOk || !state->urlSettled) return;
        QVariantMap mv = state->mv;
        for (const char *k : {"url", "br", "size", "expires"})
            mv.insert(k, state->url.value(QLatin1String(k), QLatin1String(k) == QLatin1String("url") ? QVariant(QString{}) : QVariant(0.0)));
        mv.insert("urlPending", false);
        putKeyed("mv", id, mv);
    };

    m_cache.query(key, [this, mvId](QueryCache::Done done) {
        m_client->queryWeapi(QStringLiteral("v1/mv/detail"), {{"id", num(mvId)}}, true, [done](const QJsonDocument &doc, bool ok) {
            const QJsonObject root = body(doc);
            const auto parsed = (ok && root.value("code").toInt() == 200) ? sdk::parseMvDetail(root) : sdk::Result<sdk::MvDetail>{};
            if (!parsed) return done({}, false);
            const sdk::MvDetail &d = *parsed.value;
            done(QVariantMap{
                {"id", double(d.id)}, {"name", d.name}, {"cover", ncmSized(QJsonValue(d.cover), 400)}, {"artist", d.artist},
                {"artistId", double(d.artistId)}, {"duration", double(d.duration)}, {"playCount", double(d.playCount)},
                {"subCount", double(d.subCount)}, {"shareCount", double(d.shareCount)}, {"commentCount", double(d.commentCount)},
                {"publishTime", d.publishTime}, {"description", d.description}, {"subscribed", d.subscribed},
            }, true);
        });
    }, [state, deliver](const QVariant &value) { state->mv = value.toMap(); state->detailOk = true; deliver(); });

    m_cache.refresh(QStringLiteral("mvUrl:%1").arg(id), [this, mvId](QueryCache::Done done) {
        m_client->queryWeapi(QStringLiteral("song/enhance/play/mv/url"), {{"id", num(mvId)}, {"r", 1080}}, true,
                             [done](const QJsonDocument &doc, bool ok) {
            const QJsonObject root = body(doc), d = root.value("data").toObject();
            if (!ok || root.value("code").toInt() != 200 || d.value("code").toInt() != 200) done(QVariantMap{}, true);
            else done(QVariantMap{{"url", d.value("url").toString()}, {"br", d.value("r").toDouble()},
                                  {"size", d.value("size").toDouble()}, {"expires", d.value("expi").toDouble()}}, true);
        });
    }, [state, deliver](const QVariant &value) { state->url = value.toMap(); state->urlSettled = true; deliver(); });
}

void Store::requestSearchUsers(const QString &key, const QString &raw)
{
    querySlot(key, "searchUsers", [this, raw](QueryCache::Done done) {
        m_client->get(QStringLiteral("api/cloudsearch/pc"), query({{"s", raw}, {"type", "1002"}, {"limit", "20"}, {"offset", "0"}}),
                      false, [done, raw](const QJsonDocument &doc, bool ok) {
            const QJsonObject resp = body(doc);
            const auto parsed = (ok && resp.value("code").toInt() == 200) ? sdk::parseSearchUsers(resp, raw) : sdk::Result<sdk::SearchUsers>{};
            if (!parsed) return done({}, false);
            done(QVariantMap{{"query", parsed.value->query}, {"items", mapList(parsed.value->items, [](const sdk::SearchUser &u) {
                return QVariantMap{{"id", double(u.id)}, {"name", u.name}, {"cover", ncmSized(QJsonValue(u.cover), 300)},
                                   {"avatarPendant", u.pendant}, {"identityIcon", u.identityIcon}, {"followed", u.followed},
                                   {"fans", double(u.fans)}, {"follows", double(u.follows)}, {"playlists", double(u.playlists)}, {"signature", u.signature}};
            })}}, true);
        });
    });
}

void Store::requestSearchRadios(const QString &key, const QString &raw)
{
    querySlot(key, "searchRadios", [this, raw](QueryCache::Done done) {
        m_client->get(QStringLiteral("api/cloudsearch/pc"), query({{"s", raw}, {"type", "1009"}, {"limit", "20"}, {"offset", "0"}}),
                      false, [done, raw](const QJsonDocument &doc, bool ok) {
            const QJsonObject resp = body(doc);
            const auto parsed = (ok && resp.value("code").toInt() == 200) ? sdk::parseSearchRadios(resp, raw) : sdk::Result<sdk::SearchRadios>{};
            if (!parsed) return done({}, false);
            done(QVariantMap{{"query", parsed.value->query}, {"items", mapList(parsed.value->items, [](const sdk::SearchRadio &r) {
                return QVariantMap{{"id", double(r.id)}, {"name", r.name}, {"cover", ncmSized(QJsonValue(r.cover), 300)},
                                   {"description", r.description}, {"host", r.host}, {"programCount", double(r.programCount)},
                                   {"subCount", double(r.subCount)}, {"playCount", double(r.playCount)}};
            })}}, true);
        });
    });
}

void Store::requestDynamicCover(double songId)
{
    if (!(songId > 0)) return;
    const Guard g = guard(QStringLiteral("dynamicCover"));
    const QVariantMap empty{{"songId", songId}, {"url", QString{}}, {"width", 0.0}, {"height", 0.0}};
    if (!m_client->hasMusicU()) return put("dynamicCover", empty, false);
    sdk::fetchDynamicCover(*m_client, qint64(songId), this, [this, songId, g, empty](sdk::Result<sdk::DynamicCover> result) {
        if (!g.ok()) return;
        if (!result && result.error.kind == ncm::sdk::ErrorKind::Api && result.error.code == 301) setSessionExpired(true);
        put("dynamicCover", (!result || !result.value->available) ? empty
                : QVariantMap{{"songId", songId}, {"url", result.value->url}, {"width", result.value->width}, {"height", result.value->height}}, false);
    });
}

void Store::requestSearchSuggest(const QString &key, const QString &query)
{
    if (query.trimmed().isEmpty()) return;
    querySlot(key, "searchSuggest", [this, query](QueryCache::Done done) {
        sdk::fetchSearchSuggestions(*m_client, query, this, sdkDone<sdk::SearchSuggestions>(done, suggestionsMap));
    });
}

void Store::requestNewSongs()
{
    querySlot(QStringLiteral("discover:newSongs"), "newSongs", [this](QueryCache::Done done) {
        sdk::fetchNewSongs(*m_client, 20, this, sdkDone<QList<sdk::NewSong>>(done, [](const auto &list) {
            return QVariant(mapList(list, [](const sdk::NewSong &s) { return sdk::trackToVariantMap(sdk::trackFromNewSong(s), {}, 0); }));
        }));
    });
}

void Store::requestNewAlbums()
{
    querySlot(QStringLiteral("discover:newAlbums"), "newAlbums", [this](QueryCache::Done done) {
        sdk::fetchNewAlbums(*m_client, 30, 0, {}, this, sdkDone<QList<sdk::NewAlbum>>(done, [](const auto &list) {
            return QVariant(mapList(list, [](const sdk::NewAlbum &a) {
                return QVariantMap{{"id", double(a.id)}, {"name", a.name}, {"cover", a.cover}, {"artist", a.artistName},
                                   {"artistId", double(a.artistId)}, {"publishTime", double(a.publishTime)}, {"size", double(a.size)}};
            }));
        }));
    });
}

void Store::requestHighQualityTags()
{
    querySlot(QStringLiteral("discover:highqualityTags"), "highqualityTags", [this](QueryCache::Done done) {
        sdk::fetchHighQualityTags(*m_client, this, sdkDone<QList<sdk::HighQualityTag>>(done, [](const auto &list) {
            return QVariant(mapList(list, [](const sdk::HighQualityTag &t) { return QVariantMap{{"name", t.name}, {"hot", t.hot}}; }));
        }));
    });
}

void Store::requestPlaylistCatalogue()
{
    querySlot(QStringLiteral("playlistCatalogue"), "playlistCatalogue", [this](QueryCache::Done done) {
        sdk::fetchPlaylistCatalogue(*m_client, this, sdkDone<sdk::PlaylistCatalogue>(done, [](const auto &cat) {
            return QVariantMap{{"all", cat.allName}, {"tags", mapList(cat.tags, [](const sdk::PlaylistCatalogueTag &t) {
                return QVariantMap{{"name", t.name}, {"category", t.category}, {"count", double(t.count)}, {"hot", t.hot}};
            })}};
        }));
    });
}

void Store::requestHighQuality(const QString &cat, qint64 before)
{
    const QString category = cat.trimmed().isEmpty() ? QStringLiteral("全部") : cat;
    const qint64 cursor = std::max<qint64>(0, before);
    const quint64 token = cursor > 0 ? m_requests.token(QStringLiteral("highquality")) : m_requests.begin(QStringLiteral("highquality"));
    const QString key = QStringLiteral("discover:highquality:%1").arg(category) + (cursor > 0 ? QStringLiteral(":%1").arg(cursor) : QString());
    m_cache.query(key, [this, category, cursor](QueryCache::Done done) {
        sdk::fetchHighQualityPlaylists(*m_client, category, 20, cursor, this, sdkDone<sdk::HighQualityPlaylistPage>(done, [category](const auto &page) {
            return QVariantMap{{"cat", category}, {"next", double(page.lasttime)}, {"more", page.more},
                               {"items", mapList(page.items, [](const sdk::HighQualityPlaylist &p) {
                                   return QVariantMap{{"id", double(p.id)}, {"name", p.name}, {"cover", p.cover}, {"count", double(p.trackCount)},
                                                      {"plays", double(p.playCount)}, {"description", p.description}, {"creator", p.creatorName}};
                               })}};
        }));
    }, [this, token, category, cursor](const QVariant &value) {
        if (!m_requests.current(QStringLiteral("highquality"), token)) return;
        const bool samePage = m_data.value("highquality").toMap().value("cat").toString() == category;
        putPage("highquality", value.toMap(), cursor > 0 && samePage, false);
    });
}

void Store::requestRecommendedMvs()
{
    querySlot(QStringLiteral("discover:mvs"), "recommendedMvs", [this](QueryCache::Done done) {
        sdk::fetchPersonalizedMvs(*m_client, this, sdkDone<QList<sdk::PersonalizedMv>>(done, [](const auto &list) {
            return QVariant(mapList(list, [](const sdk::PersonalizedMv &m) {
                return QVariantMap{{"id", double(m.id)}, {"name", m.name}, {"cover", m.cover}, {"artist", m.artistName},
                                   {"artistId", double(m.artistId)}, {"duration", double(m.duration)},
                                   {"playCount", double(m.playCount)}, {"reason", m.copywriter}};
            }));
        }));
    });
}

void Store::requestRecommendedPrograms()
{
    querySlot(QStringLiteral("discover:programs"), "recommendedPrograms", [this](QueryCache::Done done) {
        sdk::fetchRecommendedPrograms(*m_client, this, sdkDone<QList<sdk::RadioProgram>>(done, [](const auto &list) {
            QVariantList out;
            for (const sdk::RadioProgram &p : list) if (p.mainSongId > 0) out.append(sdk::programToVariantMap(p));
            return QVariant(out);
        }));
    });
}

void Store::requestRadio(double radioId, int offset)
{
    if (!(radioId > 0)) return;
    const int start = std::max(0, offset);
    const quint64 token = start > 0 ? m_requests.token(QStringLiteral("radio")) : m_requests.begin(QStringLiteral("radio"));
    const QString key = QStringLiteral("radio:%1").arg(qlonglong(radioId)) + (start > 0 ? QStringLiteral(":%1").arg(start) : QString());
    m_cache.query(key, [this, radioId, start](QueryCache::Done done) {
        struct State { QVariantMap detail; QList<sdk::RadioProgram> programs; bool detailReady = false, programsReady = false, more = false, failed = false; };
        auto state = std::make_shared<State>();
        const auto fail = [state, done] { if (!std::exchange(state->failed, true)) done({}, false); };
        const auto finish = [state, done, radioId, start] {
            if (state->failed || !state->detailReady || !state->programsReady) return;
            const QVariantMap dj = state->detail.value("dj").toMap();
            QVariantList programs;
            for (const sdk::RadioProgram &p : state->programs)
                if (p.mainSongId > 0)
                    programs.append(sdk::programToVariantMap(p, state->detail.value("name").toString(), dj.value("name").toString(),
                                                             state->detail.value("cover").toString(), qint64(radioId)));
            QVariantMap page = state->detail;
            page.insert("next", start + int(state->programs.size())); page.insert("more", state->more); page.insert("programs", programs);
            done(page, true);
        };
        const QVariantMap shown = m_data.value(QStringLiteral("radio")).toMap();
        if (start > 0 && shown.value("id").toDouble() == radioId) {
            for (const char *k : {"id", "name", "cover", "description", "dj", "programCount", "subCount", "playCount"})
                state->detail.insert(QLatin1String(k), shown.value(QLatin1String(k)));
            state->detailReady = true;
        } else {
            sdk::fetchRadio(*m_client, qint64(radioId), this, [state, fail, finish](sdk::Result<sdk::RadioStation> r) {
                if (!r) return fail();
                state->detail = radioBase(*r.value); state->detailReady = true; finish();
            });
        }
        sdk::fetchRadioPrograms(*m_client, qint64(radioId), 30, start, false, this, [state, fail, finish](sdk::Result<sdk::RadioProgramPage> r) {
            if (!r) return fail();
            state->programs = r.value->items; state->more = r.value->more; state->programsReady = true; finish();
        });
    }, [this, token, radioId, start](const QVariant &value) {
        if (!m_requests.current(QStringLiteral("radio"), token)) return;
        const bool samePage = m_data.value("radio").toMap().value("id").toDouble() == radioId;
        putPage("radio", value.toMap(), start > 0 && samePage, false, "programs");
    });
}
