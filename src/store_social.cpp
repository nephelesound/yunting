// Store 的社交、用户资料/动态、统计/收藏、通知、私信与关注写操作。
#include "store.h"

#include "json_util.h"
#include "link_parser.h"
#include "ncmclient.h"
#include "normalize.h"
#include "sdk/comment.h"
#include "sdk/library.h"
#include "sdk/listen_data.h"
#include "sdk/notification.h"
#include "sdk/notify.h"
#include "sdk/social.h"
#include "sdk/track.h"
#include "sdk/user_social.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <memory>

using namespace ncm;

namespace {
QString resourceKind(int t)
{
    switch (t) {
    case 0: return QStringLiteral("song"); case 1: return QStringLiteral("mv");
    case 2: return QStringLiteral("playlist"); case 3: return QStringLiteral("album");
    case 5: return QStringLiteral("video"); case 7: return QStringLiteral("program");
    default: return QStringLiteral("other");
    }
}

QString resourceKind(const QString &k)
{
    for (const char *s : {"song", "playlist", "album", "program", "video"}) if (k == QLatin1String(s)) return QString::fromLatin1(s);
    return QStringLiteral("other");
}

QString videoIdFor(const QString &kind, qint64 id) { return kind == QLatin1String("video") && id > 0 ? QString::number(id) : QString(); }

QVariantMap resourceMap(const QString &kind, qint64 id, const QString &vid, const QString &name, const QString &cover, const QString &artist)
{
    const bool video = kind == QLatin1String("video");
    QVariantMap out{{"kind", kind}, {"id", video ? 0.0 : double(id)}, {"name", name}, {"cover", cover}, {"artist", artist}};
    if (video) out.insert(QStringLiteral("vid"), vid);
    return out;
}

template <typename List, typename Fn>
QVariantList mapItems(const List &src, Fn &&fn) { QVariantList out; out.reserve(src.size()); for (const auto &x : src) out.append(fn(x)); return out; }

template <typename User>
QVariantMap basicUserMap(const User &u, qint64 fallbackId = 0)
{
    return {{"id", double(u.id > 0 ? u.id : fallbackId)}, {"name", u.name}, {"avatar", u.avatar},
            {"avatarPendant", u.pendant}, {"identityIcon", u.identityIcon}};
}

QVariantMap socialUserMap(const sdk::SocialUser &u)
{
    return {{"id", double(u.id)}, {"name", u.name}, {"avatar", ncmSized(QJsonValue(u.avatar), 96)},
            {"avatarPendant", u.pendant}, {"identityIcon", u.identityIcon}, {"signature", u.signature},
            {"gender", u.gender}, {"followed", u.followed}, {"mutual", u.mutual},
            {"vipType", double(u.vipType)}, {"vipLevel", u.vipLevel}};
}

QString pageFailureKey(const QString &prefix, qint64 cursor, bool paging) { return paging ? prefix + u':' + QString::number(cursor) : prefix; }

QVariantMap systemNoticeResource(const sdk::SystemNoticePayload &p)
{
    if (p.playlistId > 0) return resourceMap(QStringLiteral("playlist"), p.playlistId, {}, p.playlistName, p.playlistCover, {});
    if (p.resourceId > 0) {
        const QString kind = p.specialResourceType > 0 ? resourceKind(p.specialResourceType) : QStringLiteral("other");
        return resourceMap(kind, p.resourceId, videoIdFor(kind, p.resourceId), {}, {}, {});
    }
    return resourceMap(QStringLiteral("other"), p.commentId > 0 ? p.commentId : 0, {}, {}, {}, {});
}

QString systemNoticeText(const sdk::SystemNoticePayload &p)
{
    static constexpr const char *const kTexts[] = {nullptr, nullptr, "收藏了你的歌单", "关注了你", "赞了你的评论", "回复了你的评论", "转发了你的动态"};
    if (p.type >= 2 && p.type <= 6) return QString::fromUtf8(kTexts[p.type]);
    if (!p.actionDesc.isEmpty()) return p.actionDesc;
    if (!p.content.isEmpty()) return p.content;
    return p.commentContent.isEmpty() ? QStringLiteral("收到一条新通知") : QStringLiteral("评论了你的内容：%1").arg(p.commentContent);
}

QString commentThreadFor(const QString &kind, double ownerId)
{
    return sdk::commentThreadId(kind == QLatin1String("playlist") ? sdk::CommentThreadKind::Playlist : sdk::CommentThreadKind::Song, qint64(ownerId));
}
QString commentActionPrefix(const QString &kind) { return kind == QLatin1String("playlist") ? QStringLiteral("歌单评论") : QStringLiteral("歌曲评论"); }
QJsonObject parsePayload(const QString &raw) { return QJsonDocument::fromJson(raw.toUtf8()).object(); }

QUrl appTarget(const QString &nativeUrl)
{
    const QUrl url(nativeUrl);
    if (url.scheme() == QLatin1String("orpheus") && url.host() == QLatin1String("open"))
        if (const QString inner = QUrlQuery(url).queryItemValue(QStringLiteral("url1"), QUrl::FullyDecoded); !inner.isEmpty()) return QUrl(inner);
    return url;
}

QString webFallback(const QString &webUrl)
{
    const QUrl url(webUrl);
    return ((url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"))
            && !url.path().startsWith(QLatin1String("/app-upgrade/"))) ? webUrl : QString();
}

QVariantMap cardOf(const QJsonObject &payload)
{
    QString title, subtitle, cover, web;
    QUrl target;
    if (payload.value("generalMsg").isObject()) {
        const QJsonObject g = payload.value("generalMsg").toObject();
        title = g.value("title").toString(); subtitle = g.value("subTitle").toString();
        cover = ncmSized(g.value("cover"), 120); web = webFallback(g.value("webUrl").toString());
        target = appTarget(g.value("nativeUrl").toString());
        if (target.scheme() == QLatin1String("orpheus") && target.host() == QLatin1String("nm") && target.path() == QLatin1String("/play/listenTogether")) {
            const QUrlQuery q(target);
            return {{"kind", QStringLiteral("listen")}, {"title", title}, {"subtitle", subtitle}, {"cover", cover},
                    {"roomId", q.queryItemValue(QStringLiteral("roomId"), QUrl::FullyDecoded)},
                    {"inviterId", q.queryItemValue(QStringLiteral("inviterId"), QUrl::FullyDecoded)}};
        }
    } else if (payload.value("promotionUrl").isObject()) {
        const QJsonObject p = payload.value("promotionUrl").toObject();
        title = p.value("title").toString(); subtitle = p.value("text").toString();
        cover = ncmSized(p.value("coverUrl"), 120); web = webFallback(p.value("url").toString());
    } else return {};
    QVariantMap card{{"kind", QStringLiteral("card")}, {"title", title}, {"subtitle", subtitle}, {"cover", cover}, {"web", web}};
    OpenLink open = parseOpenLink(target.toString());
    if (!open.valid()) open = parseOpenLink(web);
    if (open.valid()) { card.insert("openKind", linkKindName(open.kind)); card.insert("openId", double(open.id)); }
    return card;
}

QString payloadText(const QJsonObject &payload)
{
    if (const QString text = payload.value("msg").toString(); !text.isEmpty()) return text;
    if (const QVariantMap card = cardOf(payload); !card.isEmpty()) return card.value("title").toString();
    for (const char *k : {"song", "album", "playlist", "mv"}) if (payload.contains(QLatin1String(k))) return payload.value(QLatin1String(k)).toObject().value("name").toString();
    return {};
}

QString payloadKind(const QJsonObject &payload)
{
    if (const QVariantMap card = cardOf(payload); !card.isEmpty()) return card.value("kind").toString();
    if (payload.value("picInfo").isObject()) return QStringLiteral("image");
    for (const char *k : {"song", "album", "playlist", "mv", "program", "event", "dj"}) if (payload.contains(QLatin1String(k))) return QString::fromLatin1(k);
    return QStringLiteral("text");
}

QVariantMap normalizePayload(const QJsonObject &payload)
{
    QVariantMap out{{"text", payloadText(payload)}, {"kind", payloadKind(payload)}};
    if (const QVariantMap card = cardOf(payload); !card.isEmpty()) out.insert(card.value("kind").toString(), card);
    if (payload.value("song").isObject())
        if (const auto t = sdk::parseTrack(payload.value("song").toObject())) out.insert("song", sdk::trackToVariantMap(*t.value));
    if (const QJsonObject a = payload.value("album").toObject(); !a.isEmpty())
        out.insert("album", QVariantMap{{"id", a.value("id").toDouble()}, {"name", a.value("name").toString()},
                                        {"cover", ncmSized(a.value("picUrl"), 300)}, {"artist", a.value("artist").toObject().value("name").toString()}});
    if (payload.value("playlist").isObject())
        if (const auto card = sdk::parsePlaylistCard(payload.value("playlist").toObject(), "coverImgUrl"))
            out.insert("playlist", sdk::playlistCardToVariantMap(*card.value));
    if (const QJsonObject m = payload.value("mv").toObject(); !m.isEmpty())
        out.insert("mv", QVariantMap{{"id", m.value("id").toDouble()}, {"name", m.value("name").toString()},
                                     {"cover", ncmSized(m.value("cover"), 300)}, {"artist", m.value("artistName").toString()}});
    if (const QJsonObject pic = payload.value("picInfo").toObject(); !pic.isEmpty())
        if (const QString url = pic.value("picUrl").toString(); !url.isEmpty())
            out.insert("image", QVariantMap{{"url", ncmSized(url, 480)}, {"width", pic.value("width").toInt()},
                                            {"height", pic.value("height").toInt()}, {"format", pic.value("format").toString()},
                                            {"emojiGroupId", pic.value("emojiGroupId").toDouble()}});
    return out;
}

QVariantMap normalizeConversation(const QJsonObject &c, double me)
{
    const QJsonObject from = c.value("fromUser").toObject(), to = c.value("toUser").toObject(), user = c.value("user").toObject();
    QJsonObject other = from.value("userId").toDouble() == me ? to : from;
    if (other.isEmpty()) other = from;
    QJsonObject payload = parsePayload(c.value("lastMsg").toString());
    if (payload.isEmpty()) payload = parsePayload(user.value("lastMsg").toString());
    return {{"key", QString::number(qlonglong(other.value("userId").toDouble()))}, {"userId", other.value("userId").toDouble()},
            {"name", other.value("nickname").toString()}, {"avatar", ncmSized(other.value("avatarUrl"), 96)},
            {"avatarPendant", other.value("pendantData").toObject().value("imageUrl").toString()},
            {"identityIcon", other.value("avatarDetail").toObject().value("identityIconUrl").toString()},
            {"vipType", other.value("vipType").toDouble()}, {"lastText", payloadText(payload)}, {"kind", payloadKind(payload)},
            {"lastTime", c.value("lastMsgTime").toDouble()}, {"lastMsgId", c.value("lastMsgId").toDouble()},
            {"unread", c.value("newMsgCount").toDouble()}, {"messageCount", user.value("msgCount").toDouble()}};
}

QVariantMap normalizeMessage(const QJsonObject &m, double me)
{
    QJsonObject from = m.value("fromUser").toObject();
    if (from.isEmpty() && m.value("realFromUser").isObject()) from = m.value("realFromUser").toObject();
    const QJsonObject to = m.value("toUser").toObject();
    const qint64 id = qint64(m.value("id").toDouble());
    const double fromId = from.value("userId").toDouble(), time = m.value("time").toDouble(), batch = m.value("batchId").toDouble();
    return {{"id", m.value("id").toDouble()}, {"fromUserId", fromId}, {"fromName", from.value("nickname").toString()},
            {"fromAvatar", ncmSized(from.value("avatarUrl"), 96)},
            {"fromAvatarPendant", from.value("pendantData").toObject().value("imageUrl").toString()},
            {"fromIdentityIcon", from.value("avatarDetail").toObject().value("identityIconUrl").toString()},
            {"toUserId", to.value("userId").toDouble()}, {"toName", to.value("nickname").toString()},
            {"mine", fromId == me}, {"time", time}, {"batchId", batch}, {"message", normalizePayload(parsePayload(m.value("msg").toString()))},
            {"key", id > 0 ? QString::number(id) : QStringLiteral("%1:%2:%3").arg(qlonglong(fromId)).arg(qlonglong(time)).arg(qlonglong(batch))}};
}

template <typename FailSig, typename OkSig, typename Call>
void runSocialMutation(Store *self, NcmClient *client, const QString &action, double id, bool valid,
                       const QString &needLoginMsg, const QString &invalidMsg, const QString &failFallback,
                       FailSig failSig, OkSig okSig, Call &&call, std::function<void()> onOk = {})
{
    if (!client->hasMusicU()) return void(emit (self->*failSig)(action, id, needLoginMsg));
    if (!valid) return void(emit (self->*failSig)(action, id, invalidMsg));
    call([self, action, id, failFallback, failSig, okSig, onOk = std::move(onOk)](sdk::Result<bool> r) {
        if (!r) return void(emit (self->*failSig)(action, id, r.error.message.isEmpty() ? failFallback : r.error.message));
        if (onOk) onOk();
        emit (self->*okSig)(action, id);
    });
}
} // namespace

void Store::requestUser(const QString &key, double uid)
{
    if (!(uid > 0)) return;
    const QString slot = QStringLiteral("user:") + num(uid);
    const quint64 token = m_requests.begin(slot);
    m_cache.query(key, [this, uid](QueryCache::Done done) {
        struct State { QVariantMap user; QVariantList playlists; bool detailOk = false; QString restricted; int left = 2; };
        auto state = std::make_shared<State>();
        const auto finish = [state, done, uid] {
            if (--state->left != 0) return;
            if (!state->detailOk && state->restricted.isEmpty()) return done({}, false);
            if (!state->restricted.isEmpty()) { state->user.insert("id", uid); state->user.insert("restricted", true); state->user.insert("message", state->restricted); }
            state->user.insert("playlists", state->playlists);
            done(state->user, true);
        };
        m_client->queryWeapi(QStringLiteral("v1/user/detail/%1").arg(qlonglong(uid)), {}, true, [state, finish](const QJsonDocument &doc, bool ok) {
            const QJsonObject root = body(doc);
            if (const QString privacy = Store::privacyMessage(root); !privacy.isEmpty()) { state->restricted = privacy; state->detailOk = true; return finish(); }
            if (const QJsonObject p = root.value("profile").toObject(); ok && root.value("code").toInt() == 200 && !p.isEmpty()) {
                state->user = ncmProfile(p, 300, 800);
                state->user.insert("level", root.value("level").toDouble()); state->user.insert("listenSongs", root.value("listenSongs").toDouble());
                state->user.insert("playlists", QVariantList{}); state->detailOk = true;
            }
            finish();
        });
        m_client->queryWeapi(QStringLiteral("user/playlist"), {{"uid", num(uid)}, {"limit", QStringLiteral("1000")}, {"offset", QStringLiteral("0")}, {"includeVideo", true}},
                             true, [this, state, finish, uid](const QJsonDocument &doc, bool ok) {
            const QJsonObject root = body(doc);
            if (const QString privacy = Store::privacyMessage(root); !privacy.isEmpty()) { state->restricted = privacy; return finish(); }
            if (!ok || root.value("code").toInt() != 200) return finish();
            QtConcurrent::run([rows = arr(root, "playlist"), uid] {
                QVariantList cards;
                cards.reserve(rows.size());
                for (const QJsonValue &v : rows) {
                    if (const auto parsedCard = sdk::parsePlaylistCard(v.toObject(), "coverImgUrl")) {
                        QVariantMap card = sdk::playlistCardToVariantMap(*parsedCard.value);
                        card.insert("owned", double(parsedCard.value->creatorId) == uid);
                        cards.append(card);
                    }
                }
                return cards;
            }).then(this, [state, finish](const QVariantList &cards) {
                state->playlists = cards;
                finish();
            });
        });
    }, [this, slot, token, uid](const QVariant &user) {
        if (!m_requests.current(slot, token)) return;
        QVariantMap map = user.toMap();
        if (const auto p = m_userPendants.constFind(uid); p != m_userPendants.constEnd()) map.insert("avatarPendant", p.value().value("imageUrl"));
        putKeyed("user", num(uid), map); requestUserPendant(uid);
        if (map.value("restricted").toBool()) emit requestRestricted(QStringLiteral("user:") + num(uid), map.value("message").toString());
    });
}

void Store::requestUserFollows(double uid, int offset) { requestPeople("userFollows", QStringLiteral("api/user/getfollows/%1"), sdk::parseUserFollows, QStringLiteral("暂时取不到关注列表"), uid, offset, true); }
void Store::requestUserFolloweds(double uid, int offset) { requestPeople("userFolloweds", QStringLiteral("api/user/getfolloweds/%1"), sdk::parseUserFolloweds, QStringLiteral("暂时取不到粉丝列表"), uid, offset, false); }

void Store::requestPeople(const char *slot, const QString &path, sdk::Result<sdk::FollowPage> (*parse)(const QJsonObject &),
                          const QString &failText, double uid, int offset, bool newestFirst)
{
    if (uid <= 0) return;
    const QString kind = QLatin1String(slot);
    const Guard g = guard(kind, offset > 0);
    QUrlQuery params = query({{"offset", QString::number(offset)}, {"limit", "30"}});
    if (newestFirst) params.addQueryItem(QStringLiteral("order"), QStringLiteral("true"));
    m_client->get(path.arg(qlonglong(uid)), params, true, [this, slot, kind, parse, failText, uid, offset, g](const QJsonDocument &doc, bool ok) {
        if (!g.ok()) return;
        const QJsonObject r = body(doc);
        const QString errKey = pageFailureKey(kind + u':' + QString::number(qlonglong(uid)), offset, offset > 0);
        if (const QString restricted = Store::privacyMessage(r); !restricted.isEmpty()) {
            put(slot, QVariantMap{{"userId", uid}, {"offset", offset}, {"more", false}, {"items", QVariantList{}}, {"restricted", true}, {"message", restricted}}, false);
            return void(emit requestRestricted(errKey, restricted));
        }
        if (const QString failure = requestFailure(doc, ok); !failure.isEmpty()) return void(emit requestFailed(errKey, failure));
        const auto parsed = parse(r);
        if (!parsed) return void(emit requestFailed(errKey, failText));
        const bool samePerson = m_data.value(kind).toMap().value("userId").toDouble() == uid;
        putPage(slot, QVariantMap{{"userId", uid}, {"offset", offset}, {"next", offset + int(parsed.value->items.size())},
                                  {"more", parsed.value->more}, {"items", mapItems(parsed.value->items, socialUserMap)}}, offset > 0 && samePerson, false);
    });
}

void Store::requestUserLevel()
{
    getAccountSlot(QStringLiteral("api/user/level"), {}, {}, QStringLiteral("userLevel"),
                   QStringLiteral("暂时取不到等级信息"), "userLevel", sdk::parseUserLevel, [](const sdk::UserLevel &l) {
        return QVariantMap{{"level", l.level}, {"nowPlayCount", l.nowPlayCount}, {"nextPlayCount", l.nextPlayCount},
                           {"nowLoginCount", l.nowLoginCount}, {"nextLoginCount", l.nextLoginCount}, {"progress", l.progress}, {"info", l.info}};
    });
}

void Store::requestUserSubcount()
{
    getAccountSlot(QStringLiteral("api/subcount"), {}, {}, QStringLiteral("userSubcount"),
                   QStringLiteral("暂时取不到收藏计数"), "userSubcount", sdk::parseUserSubcount, [](const sdk::UserSubcount &c) {
        return QVariantMap{{"artistCount", c.artistCount}, {"createdPlaylistCount", c.createdPlaylistCount},
                           {"subPlaylistCount", c.subPlaylistCount}, {"mvCount", c.mvCount}, {"djRadioCount", c.djRadioCount}};
    });
}

void Store::requestUserEvents(const QString &key, double uid, qint64 cursor)
{
    if (!m_client->hasMusicU() || !(uid > 0)) return;
    const bool paging = cursor > 0;
    const Guard g = guard(QStringLiteral("userEvents"), paging);
    sdk::fetchUserEvents(*m_client, qint64(uid), cursor, 20, true, this, [this, key, uid, cursor, paging, g](sdk::Result<sdk::EventPage> result) {
        if (!g.ok()) return;
        if (!result) {
            const QString restricted = result.error.kind == sdk::ErrorKind::Api ? privacyMessage(QJsonObject{{QStringLiteral("message"), result.error.message}}) : QString();
            if (!restricted.isEmpty()) {
                put("userEvents", QVariantMap{{"userId", uid}, {"next", double(cursor)}, {"more", false}, {"items", QVariantList{}}, {"restricted", true}, {"message", restricted}}, false);
                return void(emit requestRestricted(key, restricted));
            }
            return void(emit requestFailed(key, requestFailure(result.error, QStringLiteral("暂时取不到用户动态"))));
        }
        const auto items = mapItems(result.value->items, [](const sdk::UserEvent &e) {
            const QString kind = resourceKind(e.resource.resourceType);
            return QVariantMap{{"id", double(e.id)}, {"action", e.actionName}, {"text", e.description.isEmpty() ? e.title : e.description},
                               {"time", double(e.eventTime)}, {"user", basicUserMap(e.user)},
                               {"resource", resourceMap(kind, e.resource.id, videoIdFor(kind, e.resource.id), e.resource.name, e.resource.cover, {})},
                               {"likes", double(e.likeCount)}, {"comments", double(e.commentCount)}, {"shares", double(e.shareCount)}, {"privacySetting", e.privacySetting}};
        });
        const bool samePerson = m_data.value("userEvents").toMap().value("userId").toDouble() == uid;
        putPage("userEvents", QVariantMap{{"userId", uid}, {"next", double(result.value->lasttime)}, {"more", result.value->more}, {"items", items}}, paging && samePerson, false);
    });
}

void Store::requestListenTotal()
{
    getAccountSlot(QStringLiteral("api/content/activity/listen/data/total"), {}, {}, QStringLiteral("listen:total"),
                   QStringLiteral("暂时取不到听歌统计"), "listenTotal", sdk::parseListenTotal,
                   [](const sdk::ListenTotal &t) { return QVariantMap{{"seconds", double(t.seconds)}}; });
}

void Store::requestListenRealtime(const QString &type)
{
    const QString kind = type == QLatin1String("month") ? QStringLiteral("month") : QStringLiteral("week");
    getAccountSlot(QStringLiteral("api/content/activity/listen/data/realtime/report"), query({{"type", kind}}), {},
                   QStringLiteral("listen:") + kind, QStringLiteral("暂时取不到听歌统计"), "listenRealtime",
                   sdk::parseListenRealtime, [kind](const sdk::ListenRealtime &r) {
        return QVariantMap{{"type", kind}, {"startTime", double(r.startTime)}, {"endTime", double(r.endTime)}, {"userNickName", r.userNickName},
                           {"listenTimeDistribution", r.listenTimeDistribution}, {"weekFriends", r.weekFriends}, {"weekToday", r.weekToday}};
    });
}

void Store::requestListenRank(const QString &type)
{
    const QString kind = type == QLatin1String("week") ? QStringLiteral("week") : QStringLiteral("month");
    getAccountSlot(QStringLiteral("api/content/activity/listen/data/song/play/rank"), query({{"type", kind}}),
                   QStringLiteral("listenRank"), QStringLiteral("listenRank:") + kind, QStringLiteral("暂时取不到播放排行"),
                   "listenRank", sdk::parseListenRank, [kind](const sdk::ListenRank &rank) {
        const auto items = mapItems(rank.items, [](const sdk::ListenRankSong &s) {
            return QVariantMap{{"id", double(s.id)}, {"name", s.name}, {"album", s.album},
                               {"cover", ncmSized(QJsonValue(s.cover), 120)}, {"playCount", double(s.playCount)},
                               {"artists", mapItems(s.artists, [](const sdk::ListenRankArtist &a) { return QVariantMap{{"id", double(a.id)}, {"name", a.name}}; })}};
        });
        return QVariantMap{{"type", kind}, {"startTime", double(rank.startTime)}, {"endTime", double(rank.endTime)}, {"songCount", double(rank.songCount)}, {"items", items}};
    });
}

void Store::requestSavedArtists(int offset)
{
    if (!m_client->hasMusicU() || offset < 0) return;
    const Guard g = guard(QStringLiteral("savedArtists"), offset > 0);
    sdk::fetchSubscribedArtists(*m_client, 25, offset, this, sdkPageDone<sdk::SubscribedArtistPage>(
        g, pageFailureKey(QStringLiteral("library:artists"), offset, offset > 0), QStringLiteral("暂时取不到收藏的歌手"),
        [this, offset](const sdk::SubscribedArtistPage &p) {
            putPage("savedArtists", QVariantMap{{"next", offset + int(p.items.size())}, {"more", p.hasMore}, {"count", double(p.count)},
                {"items", mapItems(p.items, [](const sdk::SubscribedArtist &a) {
                    return QVariantMap{{"id", double(a.id)}, {"name", a.name}, {"cover", a.cover},
                                       {"alias", a.alias.isEmpty() ? QString() : a.alias.first()}, {"albums", double(a.albumSize)}, {"mvs", double(a.mvSize)}};
                })}}, offset > 0, true);
        }));
}

void Store::requestSavedAlbums(int offset)
{
    if (!m_client->hasMusicU() || offset < 0) return;
    const Guard g = guard(QStringLiteral("savedAlbums"), offset > 0);
    sdk::fetchSubscribedAlbums(*m_client, 25, offset, this, sdkPageDone<sdk::SubscribedAlbumPage>(
        g, pageFailureKey(QStringLiteral("library:albums"), offset, offset > 0), QStringLiteral("暂时取不到收藏的专辑"),
        [this, offset](const sdk::SubscribedAlbumPage &p) {
            putPage("savedAlbums", QVariantMap{{"next", offset + int(p.items.size())}, {"more", p.hasMore}, {"count", double(p.count)},
                {"items", mapItems(p.items, [](const sdk::SubscribedAlbum &a) {
                    return QVariantMap{{"id", double(a.id)}, {"name", a.name}, {"cover", a.cover},
                                       {"artist", a.artistName}, {"artistId", double(a.artistId)}, {"size", double(a.size)}};
                })}}, offset > 0, true);
        }));
}

void Store::requestSavedMvs(int offset)
{
    if (!m_client->hasMusicU() || offset < 0) return;
    const Guard g = guard(QStringLiteral("savedMvs"), offset > 0);
    sdk::fetchSubscribedMvs(*m_client, 25, offset, this, sdkPageDone<sdk::SubscribedMvPage>(
        g, pageFailureKey(QStringLiteral("library:mvs"), offset, offset > 0), QStringLiteral("暂时取不到收藏的 MV"),
        [this, offset](const sdk::SubscribedMvPage &p) {
            putPage("savedMvs", QVariantMap{{"next", offset + int(p.items.size())}, {"more", p.hasMore}, {"count", double(p.count)},
                {"items", mapItems(p.items, [](const sdk::SubscribedMv &mv) {
                    const bool video = mv.type == 1;
                    return QVariantMap{{"kind", video ? QStringLiteral("video") : QStringLiteral("mv")}, {"id", video ? 0.0 : double(mv.id.toLongLong())},
                                       {"vid", video ? mv.id : QString()}, {"name", mv.name}, {"cover", mv.cover},
                                       {"artist", mv.creatorName}, {"duration", double(mv.duration)}, {"playCount", double(mv.playCount)}};
                })}}, offset > 0, true);
        }));
}

void Store::requestNotifications()
{
    getAccountSlot(QStringLiteral("api/pl/count"), {}, QStringLiteral("notifications"), QStringLiteral("notifications"),
                   QStringLiteral("暂时取不到通知计数"), "notifications", sdk::parseNotificationCount, [](const sdk::NotificationCount &c) {
        return QVariantMap{{"msg", c.msg}, {"comment", c.comment}, {"event", c.event}, {"follow", c.follow}, {"notice", c.notice},
                           {"forward", c.forward}, {"newProgramCount", c.newProgramCount},
                           {"total", c.msg + c.comment + c.event + c.follow + c.notice + c.forward}};
    });
}

void Store::requestNotices(qint64 before)
{
    if (!m_client->hasMusicU()) return;
    const bool paging = before > 0;
    const Guard g = guard(QStringLiteral("notices"), paging);
    sdk::fetchSystemNotices(*m_client, 30, before, this, sdkPageDone<sdk::SystemNoticePage>(
        g, pageFailureKey(QStringLiteral("notify:notices"), before, paging), QStringLiteral("暂时取不到系统通知"),
        [this, paging](const sdk::SystemNoticePage &p) {
            QVariantList items;
            for (const sdk::SystemNotice &n : p.items) if (n.payloadValid)
                items.append(QVariantMap{{"id", double(n.id)}, {"time", double(n.time)}, {"user", basicUserMap(n.payload.user, n.userId)},
                                         {"text", systemNoticeText(n.payload)}, {"resource", systemNoticeResource(n.payload)}});
            putPage("notices", QVariantMap{{"next", double(p.nextTime)}, {"more", p.more}, {"items", items}}, paging, false);
        }));
}

void Store::requestCommentNotices(qint64 before)
{
    if (!m_client->hasMusicU() || m_accountUid <= 0) return;
    const bool paging = before > 0;
    const Guard g = guard(QStringLiteral("commentNotices"), paging);
    sdk::fetchCommentNotifications(*m_client, qint64(m_accountUid), 30, before, this, sdkPageDone<sdk::CommentNotificationPage>(
        g, pageFailureKey(QStringLiteral("notify:comments"), before, paging), QStringLiteral("暂时取不到评论通知"),
        [this, paging](const sdk::CommentNotificationPage &p) {
            putPage("commentNotices", QVariantMap{{"next", double(p.nextBeforeTime)}, {"more", p.more}, {"total", double(p.total)},
                {"items", mapItems(p.items, [](const sdk::CommentNotification &n) {
                    return QVariantMap{{"id", n.combinedId}, {"time", double(n.time)}, {"user", basicUserMap(n.user)},
                                       {"content", n.content}, {"repliedContent", n.repliedContent},
                                       {"resource", resourceMap(resourceKind(n.resourceType), 0, {}, {}, {}, {})}};
                })}}, paging, false);
        }));
}

void Store::requestForwards(int offset)
{
    if (!m_client->hasMusicU() || offset < 0) return;
    const bool paging = offset > 0;
    const Guard g = guard(QStringLiteral("forwards"), paging);
    sdk::fetchForwardNotifications(*m_client, 30, offset, this, sdkPageDone<sdk::ForwardNotificationPage>(
        g, pageFailureKey(QStringLiteral("notify:forwards"), offset, paging), QStringLiteral("暂时取不到@我的消息"),
        [this, offset, paging](const sdk::ForwardNotificationPage &p) {
            putPage("forwards", QVariantMap{{"next", offset + int(p.items.size())}, {"more", p.more}, {"newCount", p.newCount},
                {"items", mapItems(p.items, [](const sdk::ForwardNotification &n) {
                    const QString kind = resourceKind(n.resourceKind);
                    return QVariantMap{{"id", double(n.id)}, {"time", double(n.time)}, {"user", basicUserMap(n.user, n.userId)}, {"message", n.message},
                                       {"resource", resourceMap(kind, n.resourceId, videoIdFor(kind, n.resourceId), n.resourceTitle, n.resourceCover, n.resourceArtist)}};
                })}}, paging, false);
        }));
}

void Store::requestInbox(int offset)
{
    if (!m_client->hasMusicU()) return;
    const Guard g = guard(QStringLiteral("inbox"), offset > 0);
    m_client->queryWeapi(QStringLiteral("msg/private/users"), {{"offset", offset}, {"limit", 30}, {"total", QStringLiteral("true")}},
                         true, [this, offset, g](const NcmClient::Response &response) {
        if (!g.ok()) return;
        if (const QString failure = requestFailure(response); !failure.isEmpty())
            return void(emit requestFailed(pageFailureKey(QStringLiteral("inbox"), offset, offset > 0), failure));
        const QJsonObject resp = response.doc.object();
        const QJsonArray msgs = arr(resp, "msgs");
        QVariantList items; items.reserve(msgs.size());
        for (const QJsonValue &v : msgs) items.append(normalizeConversation(v.toObject(), m_accountUid));
        const QVariant old = m_data.value("inbox");
        putPage("inbox", QVariantMap{{"offset", offset}, {"next", offset + int(msgs.size())}, {"unread", resp.value("newMsgCount").toDouble()},
                                     {"more", resp.value("more").toBool()}, {"items", items}}, offset > 0 && old.isValid() && !old.isNull(), false);
    });
}

void Store::requestInboxThread(double userId, qint64 before)
{
    if (!m_client->hasMusicU() || userId <= 0) return;
    const Guard g = guard(QStringLiteral("inboxThread"), before > 0);
    m_client->queryWeapi(QStringLiteral("msg/private/history"),
                         {{"userId", num(userId)}, {"limit", 30}, {"time", QString::number(before)}, {"total", QStringLiteral("true")}},
                         true, [this, userId, before, g](const NcmClient::Response &response) {
        if (!g.ok()) return;
        if (const QString failure = requestFailure(response); !failure.isEmpty())
            return void(emit requestFailed(pageFailureKey(QStringLiteral("inboxThread:") + num(userId), before, before > 0), failure));
        const QJsonObject resp = response.doc.object();
        const QJsonArray msgs = arr(resp, "msgs");
        QVariantList items; items.reserve(msgs.size());
        for (const QJsonValue &v : msgs) items.append(normalizeMessage(v.toObject(), m_accountUid));
        const qint64 next = msgs.isEmpty() ? before : qint64(msgs.last().toObject().value("time").toDouble());
        const bool samePerson = m_data.value("inboxThread").toMap().value("userId").toDouble() == userId;
        putPage("inboxThread", QVariantMap{{"userId", userId}, {"before", next}, {"more", resp.value("more").toBool()}, {"items", items}}, before > 0 && samePerson, false);
    });
}

void Store::sendInboxPayload(double userId, QUrlQuery form)
{
    if (!m_client->hasMusicU()) return void(emit inboxMessageFailed(userId, QStringLiteral("登录后才能发送私信")));
    if (const QString csrf = m_client->cookieJar().value(QStringLiteral("__csrf")); !csrf.isEmpty()) form.addQueryItem(QStringLiteral("csrf_token"), csrf);
    const Guard g = guard();
    m_client->postForm(QStringLiteral("api/msg/private/send"), form, true, [this, userId, g](const NcmClient::Response &response) {
        if (!g.ok()) return;
        if (const QString failure = requestFailure(response); !failure.isEmpty()) return void(emit inboxMessageFailed(userId, failure));
        if (response.doc.object().value(QStringLiteral("id")).toDouble() <= 0) return void(emit inboxMessageFailed(userId, QStringLiteral("对方没有接收这条私信")));
        requestInboxThread(userId, 0); requestInbox(0); emit inboxMessageSent(userId);
    });
}

void Store::sendInboxText(double userId, const QString &text)
{
    const QString msg = text.trimmed();
    if (userId <= 0 || msg.isEmpty()) return void(emit inboxMessageFailed(userId, QStringLiteral("私信内容不能为空")));
    sendInboxPayload(userId, query({{"type", "text"}, {"msg", msg}, {"userIds", QStringLiteral("[%1]").arg(qlonglong(userId))}}));
}

void Store::sendInboxSong(double userId, double songId, const QString &text)
{
    if (userId <= 0 || songId <= 0) return void(emit inboxMessageFailed(userId, QStringLiteral("没有可分享的歌曲")));
    sendInboxPayload(userId, query({{"type", "song"}, {"id", QString::number(qlonglong(songId))}, {"msg", text.trimmed()}, {"userIds", QStringLiteral("[%1]").arg(qlonglong(userId))}}));
}

void Store::followWrite(const QString &path, const QJsonObject &payload, const QString &action, std::function<void()> onSuccess)
{
    if (!m_client->hasMusicU()) return void(emit followFailed(action, QStringLiteral("登录后才能操作")));
    const Guard g = guard();
    m_client->postWeapi(path, payload, true, [this, g, action, onSuccess](const NcmClient::Response &response) {
        if (!g.ok()) return;
        if (const QString failure = requestFailure(response); failure.isEmpty()) onSuccess(); else emit followFailed(action, failure);
    });
}

void Store::updateSaved(const char *slot, double id, bool subscribed)
{
    m_requests.begin(QLatin1String(slot));
    if (subscribed) { put(slot, QVariant::fromValue(nullptr), true); return; }
    QVariantMap saved = m_personal.value(QLatin1String(slot)).toMap(); QVariantList items = saved.value("items").toList();
    if (items.removeIf([id](const QVariant &v) { return v.toMap().value("id").toDouble() == id; }) == 0) return;
    saved.insert("items", items); saved.insert("count", std::max(0.0, saved.value("count").toDouble() - 1));
    put(slot, saved, true);
}

void Store::setArtistSubscribed(double id, bool subscribed)
{
    debounceWrite(QStringLiteral("follow:artist:") + num(id), [this, id, subscribed] {
        followWrite(subscribed ? QStringLiteral("artist/sub") : QStringLiteral("artist/unsub"),
                    {{"artistId", num(id)}, {"artistIds", QStringLiteral("[%1]").arg(num(id))}},
                    subscribed ? QStringLiteral("关注歌手") : QStringLiteral("取消关注歌手"), [this, id, subscribed] {
            if (QVariantMap a = m_data.value("artist").toMap().value(num(id)).toMap(); !a.isEmpty()) { a.insert("followed", subscribed); putKeyed("artist", num(id), a); }
            m_cache.forget(QStringLiteral("artist:") + num(id)); updateSaved("savedArtists", id, subscribed); emit artistChanged(id, subscribed);
        });
    });
}

void Store::setAlbumSubscribed(double id, bool subscribed)
{
    debounceWrite(QStringLiteral("follow:album:") + num(id), [this, id, subscribed] {
        followWrite(subscribed ? QStringLiteral("album/sub") : QStringLiteral("album/unsub"), {{"id", num(id)}},
                    subscribed ? QStringLiteral("收藏专辑") : QStringLiteral("取消收藏专辑"), [this, id, subscribed] {
            if (QVariantMap a = m_data.value("album").toMap().value(num(id)).toMap(); !a.isEmpty()) { a.insert("subscribed", subscribed); putKeyed("album", num(id), a); }
            m_cache.forget(QStringLiteral("album:") + num(id)); updateSaved("savedAlbums", id, subscribed); emit albumChanged(id, subscribed);
        });
    });
}

void Store::hugComment(const QString &kind, double ownerId, double commentId, double targetUserId)
{
    const bool okKind = kind == QLatin1String("song") || kind == QLatin1String("playlist");
    runSocialMutation(this, m_client, commentActionPrefix(kind) + QStringLiteral("抱一抱"), commentId,
                      okKind && ownerId > 0 && commentId > 0 && targetUserId > 0, QStringLiteral("登录后才能抱一抱"),
                      okKind ? QStringLiteral("评论信息无效") : QStringLiteral("评论类型无效"), QStringLiteral("暂时不能抱一抱"),
                      &Store::commentActionFailed, &Store::commentActionSucceeded, [&](auto cb) {
                          sdk::hugComment(*m_client, commentThreadFor(kind, ownerId), qint64(commentId), qint64(targetUserId), this, std::move(cb));
                      });
}

void Store::reportComment(const QString &kind, double ownerId, double commentId, int reason)
{
    const bool okKind = kind == QLatin1String("song") || kind == QLatin1String("playlist");
    runSocialMutation(this, m_client, commentActionPrefix(kind) + QStringLiteral("举报"), commentId,
                      okKind && ownerId > 0 && commentId > 0 && reason >= 0, QStringLiteral("登录后才能举报"),
                      okKind ? QStringLiteral("举报信息无效") : QStringLiteral("评论类型无效"), QStringLiteral("暂时不能举报"),
                      &Store::commentActionFailed, &Store::commentActionSucceeded, [&](auto cb) {
                          sdk::reportComment(*m_client, commentThreadFor(kind, ownerId), qint64(commentId), reason, this, std::move(cb));
                      });
}

void Store::forwardEvent(double eventId, double eventUserId, const QString &text)
{
    runSocialMutation(this, m_client, QStringLiteral("转发动态"), eventId, eventId > 0 && eventUserId > 0,
                      QStringLiteral("登录后才能转发动态"), QStringLiteral("动态信息无效"), QStringLiteral("暂时不能转发动态"),
                      &Store::eventActionFailed, &Store::eventActionSucceeded, [&](auto cb) {
                          sdk::forwardEvent(*m_client, qint64(eventId), qint64(eventUserId), text, this, std::move(cb));
                      });
}

void Store::deleteEvent(double eventId)
{
    runSocialMutation(this, m_client, QStringLiteral("删除动态"), eventId, eventId > 0,
                      QStringLiteral("登录后才能删除动态"), QStringLiteral("动态信息无效"), QStringLiteral("暂时不能删除动态"),
                      &Store::eventActionFailed, &Store::eventActionSucceeded,
                      [&](auto cb) { sdk::deleteEvent(*m_client, qint64(eventId), this, std::move(cb)); },
                      [this, eventId] {
                          QVariantMap page = m_data.value("userEvents").toMap(); QVariantList items = page.value("items").toList();
                          items.removeIf([eventId](const QVariant &v) { return v.toMap().value("id").toDouble() == eventId; });
                          page.insert("items", items); put("userEvents", page, false);
                      });
}

void Store::setEventPrivacy(double eventId, int privacy)
{
    const bool validP = eventId > 0 && (privacy == 0 || privacy == 1 || privacy == 2 || privacy == 6);
    runSocialMutation(this, m_client, QStringLiteral("修改动态可见性"), eventId, validP,
                      QStringLiteral("登录后才能修改动态可见性"), QStringLiteral("动态可见性无效"), QStringLiteral("暂时不能修改动态可见性"),
                      &Store::eventActionFailed, &Store::eventActionSucceeded,
                      [&](auto cb) { sdk::setEventPrivacy(*m_client, qint64(eventId), privacy, this, std::move(cb)); },
                      [this, eventId, privacy] {
                          QVariantMap page = m_data.value("userEvents").toMap(); QVariantList items = page.value("items").toList();
                          for (QVariant &v : items) if (QVariantMap item = v.toMap(); item.value("id").toDouble() == eventId) { item.insert("privacySetting", privacy); v = item; }
                          page.insert("items", items); put("userEvents", page, false);
                      });
}
