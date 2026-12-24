// Store behavioral tests using local FakeHttpServer without mocking internals.
#include "../store.h"
#include "../ncmclient.h"
#include "../session.h"
#include "test_http.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>
#include <utility>

using namespace ncm::test;
using FakeApi = FakeHttpServer;

class StoreTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    FakeApi *m_api = nullptr;
    NcmClient *m_client = nullptr;
    Store *m_store = nullptr;

    static QByteArray json(const QJsonObject &o) { return compactJson(o); }
    static QString enc(const QJsonObject &o) { return QString::fromUtf8(json(o)); }
    QVariantMap dataSlot(const char *s) const { return m_store->data().value(QLatin1String(s)).toMap(); }
    QVariantMap personalSlot(const char *s) const { return m_store->personal().value(QLatin1String(s)).toMap(); }
    QVariantMap playlistDetail(const char *id) const { return personalSlot("playlistDetails").value(QLatin1String(id)).toMap(); }
    QVariantMap lyricsOf(double id) const { return dataSlot("lyrics").value(QString::number(qlonglong(id))).toMap(); }
    double dailyId() const { const auto tr = personalSlot("daily").value("tracks").toList(); return tr.isEmpty() ? 0 : tr.first().toMap().value("id").toDouble(); }
    QString dailyDate() const { return personalSlot("daily").value("date").toString(); }
    static bool likedIdsContain(const Store *store, double songId)
    {
        for (const QVariant &v : store->personal().value("likedIds").toList()) if (v.toDouble() == songId) return true;
        return false;
    }

    static QJsonObject trackJson(double id, const QString &name = QStringLiteral("song"))
    {
        return {{"id", id}, {"name", name}, {"ar", QJsonArray{}}, {"al", QJsonObject{}}, {"dt", 1000}};
    }
    static QJsonObject playlistJson(double id, const QString &name, const QJsonArray &tracks, const QJsonArray &trackIds = {}, const QString &desc = {})
    {
        QJsonArray ids = trackIds;
        if (ids.isEmpty()) for (const QJsonValue &v : tracks) ids.append(QJsonObject{{"id", v.toObject().value("id")}});
        return {{"id", id}, {"name", name}, {"coverImgUrl", ""}, {"description", desc}, {"trackCount", ids.size()}, {"tracks", tracks}, {"trackIds", ids}};
    }
    static QJsonObject commentJson(double id, const char *content, double time = 1, int replies = 0, int likes = 1, bool liked = false, int uid = 1)
    {
        return {{"commentId", id}, {"content", content}, {"likedCount", likes}, {"time", time}, {"liked", liked},
                {"user", QJsonObject{{"userId", uid}, {"nickname", "u"}}}, {"showFloorComment", QJsonObject{{"replyCount", replies}}}};
    }
    static QJsonObject profileOk(qint64 uid = 42, const QString &name = QStringLiteral("n"))
    {
        return {{"code", 200}, {"profile", QJsonObject{{"userId", uid}, {"nickname", name}}}};
    }
    static QJsonObject radioObject()
    {
        return {{"id", 7}, {"name", "电台"}, {"picUrl", "http://cover/radio.jpg"}, {"desc", "电台简介"}, {"playCount", 12},
                {"programCount", 3}, {"subCount", 4}, {"dj", QJsonObject{{"userId", 99}, {"nickname", "主播"}, {"avatarUrl", "http://cover/dj.jpg"}}}};
    }
    static QJsonObject programObject(int mainSongId = 55)
    {
        QJsonObject ms{{"name", "节目歌"}, {"duration", 65000}, {"fee", 0}, {"artists", QJsonArray{QJsonObject{{"id", 9}, {"name", "歌手"}}}}};
        if (mainSongId > 0) ms.insert("id", mainSongId);
        return {{"id", 66}, {"name", "节目"}, {"description", "节目简介"}, {"createTime", 1700000000000.0}, {"duration", 794000},
                {"serialNum", 31}, {"coverUrl", "http://cover/program.jpg"}, {"mainSong", ms}, {"radio", radioObject()}};
    }

    void serveRoutes(QHash<QByteArray, QByteArray> routes)
    {
        m_api->handler = [routes = std::move(routes)](const FakeApi::Request &req, const FakeApi::Responder &r) {
            r(200, routes.value(req.path, QByteArrayLiteral("{\"code\":200}")));
        };
    }
    template <typename Fn>
    void servePath(const QByteArray &path, Fn &&fn)
    {
        m_api->handler = [path, fn = std::forward<Fn>(fn)](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == path) fn(req, r); else r(200, "{\"code\":200}");
        };
    }
    void serveAccount(double likedPlaylistId = 100, const QJsonArray &likedIds = {}, const QJsonArray &likedTracks = {}, const QJsonArray &extraPlaylists = {})
    {
        QJsonArray playlists{QJsonObject{{"id", likedPlaylistId}, {"trackCount", likedTracks.size()}, {"creator", QJsonObject{{"userId", 42}}}}}, trackIds;
        for (const QJsonValue &v : extraPlaylists) playlists.append(v);
        for (const QJsonValue &v : likedTracks) trackIds.append(QJsonObject{{"id", v.toObject().value("id")}});
        m_api->handler = [=](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/nuser/account/get") r(200, json(profileOk()));
            else if (req.path == "/api/user/playlist") r(200, json({{"code", 200}, {"playlist", playlists}}));
            else if (req.path == "/api/song/like/get") r(200, json({{"code", 200}, {"ids", likedIds}}));
            else if (req.path == "/api/v6/playlist/detail")
                r(200, json({{"code", 200}, {"playlist", playlistJson(likedPlaylistId, QStringLiteral("liked"), likedTracks, trackIds)}}));
            else r(200, "{\"code\":200}");
        };
    }
    void servePlaylistComments(bool failLike, QList<QByteArray> *threads = nullptr)
    {
        m_api->handler = [failLike, threads](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/v2/resource/comments") {
                if (threads) threads->append(req.urlQuery().queryItemValue(QStringLiteral("threadId")).toUtf8());
                r(200, json({{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{commentJson(501, "playlist comment", 10, 0, 2, false, 7)}},
                    {"cursor", "10"}, {"hasMore", false}, {"totalCount", 1}}}}));
            } else r(200, (failLike && req.path == "/weapi/v1/comment/like") ? "{\"code\":500,\"message\":\"no\"}" : "{\"code\":200}");
        };
        m_store->request(QStringLiteral("playlistComments:42"));
        QVERIFY(waitUntil([&] { return dataSlot("playlistComments").value("items").toList().size() == 1; }));
        m_store->request(QStringLiteral("playlistComments:42:0"));
        QVERIFY(waitUntil([&] { return dataSlot("playlistCommentPage").value("items").toList().size() == 1; }));
    }
    void serveUser42(int level, bool withPlaylist, const std::function<void(const FakeApi::Responder &)> &onPendant = {})
    {
        m_api->handler = [=](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/weapi/v1/user/detail/42") {
                QJsonObject p{{"userId", 42}, {"nickname", "Listener"}, {"avatarUrl", ""}};
                if (withPlaylist) { p.insert("signature", "hi"); p.insert("follows", 3); p.insert("followeds", 4);
                    p.insert("playlistCount", 1); p.insert("vipType", 11); p.insert("vipRights", QJsonObject{{"redplus", QJsonObject{{"rights", true}}}}); }
                r(200, json({{"code", 200}, {"level", level}, {"listenSongs", 1031}, {"profile", p}}));
            } else if (req.path == "/weapi/user/playlist") {
                QJsonArray pl;
                if (withPlaylist) pl.append(QJsonObject{{"id", 7}, {"name", "Public"}, {"coverImgUrl", ""}, {"trackCount", 2},
                                                        {"description", "d"}, {"creator", QJsonObject{{"userId", 42}}}});
                r(200, json({{"code", 200}, {"playlist", pl}}));
            } else if (req.path == "/api/pendant/user/get" && onPendant) onPendant(r);
            else r(200, "{\"code\":200}");
        };
    }
    void serveHeart(std::function<bool(double, const FakeApi::Responder &)> hold = {})
    {
        m_api->handler = [hold](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/nuser/account/get") r(200, json(profileOk()));
            else if (req.path == "/api/user/playlist")
                r(200, json({{"code", 200}, {"playlist", QJsonArray{QJsonObject{{"id", 100}, {"trackCount", 1}, {"creator", QJsonObject{{"userId", 42}}}}}}}));
            else if (req.path == "/api/song/like/get") r(200, R"({"code":200,"ids":[7]})");
            else if (req.path == "/api/v6/playlist/detail") r(200, json({{"code", 200}, {"playlist", playlistJson(100, QStringLiteral("liked"), {trackJson(7)})}}));
            else if (req.path == "/api/v3/song/detail") r(200, json({{"code", 200}, {"songs", QJsonArray{trackJson(77)}}}));
            else if (req.path == "/api/playmode/intelligence/list") {
                const double seed = req.urlQuery().queryItemValue("songId").toDouble();
                const FakeApi::Responder ans = [r, seed](int s, const QByteArray &) {
                    r(s, json({{"code", 200}, {"data", QJsonArray{QJsonObject{{"songInfo", trackJson(seed * 10)}}}}}));
                };
                if (!hold || !hold(seed, ans)) ans(200, {});
            } else r(200, "{\"code\":200}");
        };
    }
    bool heartIs(double seed) const
    {
        const QVariantMap h = personalSlot("heart"); const QVariantList tr = h.value("tracks").toList();
        return h.value("seed").toMap().value("id").toDouble() == seed && !tr.isEmpty() && tr.first().toMap().value("id").toDouble() == seed * 10;
    }

private slots:
    void init()
    {
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
        qputenv("XDG_DATA_HOME", m_dir.filePath("data").toUtf8());
        qputenv("XDG_CACHE_HOME", m_dir.filePath("cache").toUtf8());
        qputenv("YUNTING_KEYCHAIN_SERVICE", "yunting-test");
        m_api = new FakeApi(this); QVERIFY(m_api->listen(QHostAddress::LocalHost));
        m_client = new NcmClient(nullptr, false);
        m_client->setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(m_api->serverPort()));
        m_client->adoptCookies(QJsonDocument(QJsonArray{QJsonObject{{"MUSIC_U", "test"}, {"__csrf", "csrf"}}}));
        m_store = new Store(m_client);
    }
    void cleanup()
    {
        delete m_store; m_store = nullptr; delete m_client; m_client = nullptr; delete m_api; m_api = nullptr;
        QDir(m_dir.filePath("cache")).removeRecursively();
    }

    void businessErrorIsNotCachedAsFresh()
    {
        int reqs = 0;
        servePath("/api/song/lyric", [&](const FakeApi::Request &, const FakeApi::Responder &r) {
            r(200, ++reqs == 1 ? QByteArray("{\"code\":-460}") : QByteArray("{\"code\":200,\"lrc\":{\"lyric\":\"[00:01.00]hello\"},\"tlyric\":{\"lyric\":\"\"}}"));
        });
        m_store->request(QStringLiteral("lyrics:9"));
        QVERIFY(waitUntil([&] { return reqs >= 1; })); QTest::qWait(100); QVERIFY(lyricsOf(9).isEmpty());
        m_store->request(QStringLiteral("lyrics:9"));
        QVERIFY(waitUntil([&] { return reqs >= 2 && lyricsOf(9).value("lines").toList().size() == 1; }));
    }

    void lyricsOfDifferentSongsCoexist()
    {
        QHash<QString, int> reqs;
        servePath("/api/song/lyric", [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            const QString id = req.urlQuery().queryItemValue(QStringLiteral("id"));
            ++reqs[id]; r(200, "{\"code\":200,\"lrc\":{\"lyric\":\"[00:01.00]" + id.toLatin1() + "\"}}");
        });
        m_store->request(QStringLiteral("lyrics:21")); m_store->request(QStringLiteral("lyrics:22"));
        QVERIFY(waitUntil([&] { return !lyricsOf(21).isEmpty() && !lyricsOf(22).isEmpty(); })
                && lyricsOf(21).value("lines").toList().first().toMap().value("text") == "21"
                && lyricsOf(22).value("lines").toList().first().toMap().value("text") == "22");
        m_store->request(QStringLiteral("lyrics:21")); m_store->request(QStringLiteral("lyrics:22")); QTest::qWait(150);
        QVERIFY(reqs.value(QStringLiteral("21")) == 1 && reqs.value(QStringLiteral("22")) == 1);
        for (int id = 31; id <= 37; ++id) m_store->request(QStringLiteral("lyrics:%1").arg(id));
        QVERIFY(waitUntil([&] { return !lyricsOf(37).isEmpty(); })
                && m_store->data().value("lyrics").toMap().size() == 8 && lyricsOf(21).isEmpty() && !lyricsOf(22).isEmpty());
    }

    void slotsCoexistById_data()
    {
        QTest::addColumn<QString>("slot"); QTest::addColumn<QString>("prefix");
        QTest::addColumn<QString>("firstId"); QTest::addColumn<QString>("secondId");
        QTest::addColumn<QString>("trackPath"); QTest::addColumn<QString>("readyField");
        QTest::addColumn<QString>("firstExpected"); QTest::addColumn<QString>("secondExpected");
        QTest::newRow("artist") << "artist" << "artist:" << "1" << "2" << "/api/v1/artist/1" << "name" << "A1" << "A2";
        QTest::newRow("album") << "album" << "album:" << "1" << "2" << "/api/v1/album/1" << "name" << "B1" << "B2";
        QTest::newRow("user") << "user" << "user:" << "1" << "2" << "/weapi/v1/user/detail/1" << "name" << "U1" << "U2";
        QTest::newRow("wiki") << "wiki" << "wiki:" << "1" << "2" << "/api/link/page/parent/relation/construct/info" << "loaded" << "1" << "2";
        QTest::newRow("song") << "song" << "song:" << "101" << "202" << "/api/v3/song/detail" << "name" << "song-101" << "song-202";
    }

    void slotsCoexistById()
    {
        QFETCH(QString, slot); QFETCH(QString, prefix); QFETCH(QString, firstId); QFETCH(QString, secondId);
        QFETCH(QString, trackPath); QFETCH(QString, readyField); QFETCH(QString, firstExpected); QFETCH(QString, secondExpected);
        QHash<QString, int> reqs;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            const QString path = QString::fromLatin1(req.path);
            ++reqs[path];
            const int id = path.section(u'/', -1).toInt();
            if (path.startsWith(QLatin1String("/api/v1/artist/")))
                r(200, json({{"code", 200}, {"hotSongs", QJsonArray{}}, {"artist", QJsonObject{{"id", id}, {"name", QStringLiteral("A%1").arg(id)}, {"alias", QJsonArray{}}, {"picUrl", ""}, {"briefDesc", ""}, {"followed", false}, {"musicSize", 0}, {"albumSize", 0}}}}));
            else if (path.startsWith(QLatin1String("/api/artist/albums/"))) r(200, R"({"code":200,"hotAlbums":[]})");
            else if (path.startsWith(QLatin1String("/api/v1/album/")))
                r(200, json({{"code", 200}, {"songs", QJsonArray{}}, {"album", QJsonObject{{"id", id}, {"name", QStringLiteral("B%1").arg(id)}, {"artists", QJsonArray{}}, {"publishTime", 0}}}}));
            else if (path.startsWith(QLatin1String("/weapi/v1/user/detail/")))
                r(200, json({{"code", 200}, {"profile", QJsonObject{{"userId", id}, {"nickname", QStringLiteral("U%1").arg(id)}, {"avatarUrl", ""}}}}));
            else if (path == QLatin1String("/weapi/user/playlist")) r(200, R"({"code":200,"playlist":[]})");
            else if (path == QLatin1String("/api/link/page/parent/relation/construct/info")) r(200, R"({"code":200,"data":{"blocks":[]}})");
            else if (path == QLatin1String("/api/v3/song/detail")) {
                QJsonArray songs;
                for (const QJsonValue &v : QJsonDocument::fromJson(req.urlQuery().queryItemValue(QStringLiteral("c")).toUtf8()).array()) {
                    const int sid = v.toObject().value("id").toInt();
                    songs.append(trackJson(sid, QStringLiteral("song-%1").arg(sid)));
                }
                r(200, json({{"code", 200}, {"songs", songs}}));
            } else r(200, "{\"code\":200}");
        };
        const auto ok = [&](const QString &id, const QString &exp) {
            const QVariantMap e = dataSlot(slot.toLatin1().constData()).value(id).toMap();
            return readyField == QLatin1String("loaded") ? (e.value(readyField).toBool() && e.value("songId").toDouble() == exp.toDouble())
                                                         : (e.value(readyField).toString() == exp);
        };
        m_store->request(prefix + firstId); m_store->request(prefix + secondId);
        QVERIFY(waitUntil([&] { return ok(firstId, firstExpected) && ok(secondId, secondExpected); }));
        const int before = reqs.value(trackPath); QVERIFY(before >= 1);
        m_store->request(prefix + firstId); QTest::qWait(150);
        QVERIFY(reqs.value(trackPath) == before && ok(secondId, secondExpected));
    }

    void artistFollowedComesFromSignedInDetail()
    {
        servePath("/api/v1/artist/42", [](const FakeApi::Request &req, const FakeApi::Responder &r) {
            r(200, json({{"code", 200}, {"artist", QJsonObject{{"id", 42}, {"name", "A"}, {"followed", req.headers.contains("MUSIC_U=test")}}}, {"hotSongs", QJsonArray{}}}));
        });
        const auto artist = [this] { return dataSlot("artist").value("42").toMap(); };
        m_store->request(QStringLiteral("artist:42"));
        QVERIFY(waitUntil([&] { return artist().value("name") == "A"; }) && artist().value("followed").toBool());
        m_store->logout(); QVERIFY(artist().isEmpty());
        m_store->request(QStringLiteral("artist:42"));
        QVERIFY(waitUntil([&] { return artist().value("name") == "A"; }) && !artist().value("followed").toBool());
    }

    void mvSlotsCoexistByMvId()
    {
        int details = 0, urls = 0;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/weapi/v1/mv/detail") {
                const double id = ++details == 1 ? 7.0 : 8.0;
                r(200, json({{"code", 200}, {"subed", false}, {"data", QJsonObject{
                    {"id", id}, {"name", QStringLiteral("MV%1").arg(qlonglong(id))}, {"cover", "http://cover"},
                    {"artistName", "A"}, {"artistId", 9}, {"duration", 120000}, {"playCount", 1}, {"subCount", 2},
                    {"shareCount", 3}, {"commentCount", 4}, {"publishTime", "2020-01-01"}, {"desc", "d"}}}}));
            } else if (req.path == "/weapi/song/enhance/play/mv/url") {
                r(200, json({{"code", 200}, {"data", QJsonObject{{"code", 200}, {"url", QStringLiteral("http://media/%1").arg(++urls)}, {"r", 1080}, {"size", 100}, {"expi", 1}}}}));
            } else r(200, "{\"code\":200}");
        };
        const auto entry = [this](const char *id) { return dataSlot("mv").value(QLatin1String(id)).toMap(); };
        m_store->request(QStringLiteral("mv:7")); QVERIFY(waitUntil([&] { return !entry("7").value("url").toString().isEmpty(); }));
        m_store->request(QStringLiteral("mv:8")); QVERIFY(waitUntil([&] { return !entry("8").value("url").toString().isEmpty(); }));
        QVERIFY(details == 2 && entry("7").value("name") == "MV7" && entry("8").value("name") == "MV8");
        m_store->request(QStringLiteral("mv:7")); QVERIFY(waitUntil([&] { return urls == 3; }) && details == 2 && entry("8").value("name") == "MV8");
    }

    void unexplainedEmptyLyricsIsNotCached()
    {
        int reqs = 0;
        servePath("/api/song/lyric", [&](const FakeApi::Request &, const FakeApi::Responder &r) {
            r(200, ++reqs == 1 ? QByteArray("{\"code\":200,\"lrc\":{\"lyric\":\"\"},\"tlyric\":{\"lyric\":\"\"}}")
                               : QByteArray("{\"code\":200,\"lrc\":{\"lyric\":\"[00:01.00]hello\"},\"tlyric\":{\"lyric\":\"\"}}"));
        });
        m_store->request(QStringLiteral("lyrics:10"));
        QVERIFY(waitUntil([&] { return reqs >= 1; })); QTest::qWait(100); QVERIFY(lyricsOf(10).isEmpty());
        m_store->request(QStringLiteral("lyrics:10"));
        QVERIFY(waitUntil([&] { return reqs >= 2 && lyricsOf(10).value("lines").toList().size() == 1; }) && !lyricsOf(10).value("pureMusic").toBool());
    }

    void knownEmptyLyricsAreCachedForever_data()
    {
        QTest::addColumn<double>("songId"); QTest::addColumn<QByteArray>("flag");
        QTest::addColumn<bool>("pureMusic"); QTest::addColumn<bool>("checkPermanent");
        QTest::newRow("pureMusic") << 11.0 << QByteArray("pureMusic") << true << true;
        QTest::newRow("nolyric") << 12.0 << QByteArray("nolyric") << true << false;
        QTest::newRow("uncollected") << 13.0 << QByteArray("uncollected") << false << true;
    }

    void knownEmptyLyricsAreCachedForever()
    {
        QFETCH(double, songId); QFETCH(QByteArray, flag); QFETCH(bool, pureMusic); QFETCH(bool, checkPermanent);
        int reqs = 0;
        servePath("/api/song/lyric", [&](const FakeApi::Request &, const FakeApi::Responder &r) {
            ++reqs; r(200, "{\"code\":200,\"" + flag + "\":true,\"lrc\":{\"lyric\":\"\"}}");
        });
        const QString key = QStringLiteral("lyrics:%1").arg(qlonglong(songId));
        m_store->request(key);
        QVERIFY(waitUntil([&] { return !lyricsOf(songId).isEmpty(); }) && lyricsOf(songId).value("pureMusic").toBool() == pureMusic && lyricsOf(songId).value("lines").toList().isEmpty());
        if (checkPermanent) { m_store->request(key); QTest::qWait(150); QVERIFY(reqs == 1 && lyricsOf(songId).value("pureMusic").toBool() == pureMusic); }
    }

    void privacyRestrictionsAreInline()
    {
        serveRoutes({{"/api/user/getfolloweds/4242", "{\"code\":-460,\"message\":\"用户隐私无权限查看\"}"},
                     {"/weapi/v1/user/detail/9", "{\"code\":-460,\"message\":\"用户隐私无权限查看\"}"}});
        QSignalSpy restricted(m_store, &Store::requestRestricted), failed(m_store, &Store::requestFailed);
        m_store->request(QStringLiteral("userFolloweds:4242"));
        QVERIFY(waitUntil([&] { return restricted.count() == 1; }) && restricted.first().at(0) == "userFolloweds:4242"
                && dataSlot("userFolloweds").value("restricted").toBool() && dataSlot("userFolloweds").value("message") == "用户隐私无权限查看");
        m_store->request(QStringLiteral("user:9"));
        QVERIFY(waitUntil([&] { return restricted.count() == 2; }) && failed.isEmpty());
        const QVariantMap u = dataSlot("user").value("9").toMap();
        QVERIFY(u.value("id").toDouble() == 9.0 && u.value("restricted").toBool());
    }

    void qrLoginAcceptsCookieString()
    {
        bool keyHasType = false, pollHasType = false;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/login/qrcode/unikey") { keyHasType = req.query.contains("type=3"); r(200, "{\"code\":200,\"unikey\":\"qr-key\"}"); }
            else if (req.path == "/api/login/qrcode/client/login") { pollHasType = req.query.contains("type=3"); r(200, "{\"code\":803,\"cookie\":\"MUSIC_U=session-cookie; __csrf=session-csrf; NMTID=session-nmtid\"}"); }
            else r(200, "{\"code\":200}");
        };
        Session s(m_client, m_store); s.start();
        QVERIFY(waitUntil([&] { return s.state() == "done"; }) && keyHasType && pollHasType
                && m_client->cookieJar().value("MUSIC_U") == "session-cookie" && m_client->cookieJar().value("__csrf") == "session-csrf");
    }

    void cookieLoginAcceptsHeaderAndBareToken()
    {
        QByteArray seenCookie;
        servePath("/api/nuser/account/get", [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (seenCookie.isEmpty()) seenCookie = req.headers;
            r(200, "{\"code\":200,\"profile\":{\"userId\":42}}");
        });
        Session s1(m_client, m_store);
        s1.loginWithCookie(QStringLiteral("MUSIC_U=web-cookie; __csrf=web-csrf; NMTID=web-nmtid"));
        QVERIFY(waitUntil([&] { return s1.state() == "done"; }) && m_client->cookieJar().value("MUSIC_U") == "web-cookie"
                && m_client->cookieJar().value("__csrf") == "web-csrf" && seenCookie.contains("MUSIC_U=web-cookie"));
        Session s2(m_client, m_store);
        s2.loginWithCookie(QStringLiteral("  bare-token-value  "));
        QVERIFY(waitUntil([&] { return s2.state() == "done"; }) && m_client->cookieJar().value("MUSIC_U") == "bare-token-value" && !m_client->cookieJar().contains("__csrf"));
    }

    void cookieLoginAcceptsCommonPasteFormats()
    {
        serveRoutes({{"/api/nuser/account/get", "{\"code\":200,\"profile\":{\"userId\":42}}"}});
        for (const char *input : {
                 "MUSIC_U\tweb-cookie", "MUSIC_U web-cookie", "MUSIC_U: web-cookie", "MUSIC_U = \"web-cookie\"; Path=/; HttpOnly",
                 "Cookie: MUSIC_U=web-cookie; __csrf=web-csrf", "MUSIC_U=web-cookie\n__csrf=web-csrf", "MUSIC_U%3Dweb-cookie%3B%20__csrf%3Dweb-csrf"}) {
            Session s(m_client, m_store); s.loginWithCookie(QString::fromUtf8(input));
            QVERIFY2(waitUntil([&] { return s.state() == "done"; }), input);
            QCOMPARE(m_client->cookieJar().value("MUSIC_U"), QStringLiteral("web-cookie"));
            QTest::qWait(1100);
        }
    }

    void qrLoginModeSelectsType()
    {
        QStringList unikeyQ, pollQ;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/login/qrcode/unikey") { unikeyQ.append(QString::fromUtf8(req.query)); r(200, "{\"code\":200,\"unikey\":\"qr-key\"}"); }
            else if (req.path == "/api/login/qrcode/client/login") { pollQ.append(QString::fromUtf8(req.query)); r(200, "{\"code\":801}"); }
            else r(200, "{\"code\":200}");
        };
        Session s(m_client, m_store); QCOMPARE(s.loginMode(), QStringLiteral("client")); s.start();
        QVERIFY(waitUntil([&] { return !unikeyQ.isEmpty(); }) && unikeyQ.last().contains("type=3"));
        s.setLoginMode(QStringLiteral("web"));
        QVERIFY(s.loginMode() == "web" && waitUntil([&] { return unikeyQ.size() == 2; }) && unikeyQ.last().contains("type=1")
                && waitUntil([&] { return !pollQ.isEmpty(); }) && pollQ.last().contains("type=1"));
        s.setLoginMode(QStringLiteral("nonsense")); QCOMPARE(s.loginMode(), QStringLiteral("web")); s.cancel();
    }

    void cookieLoginRejectsInvalidCookie()
    {
        for (const QByteArray &reply : {QByteArray("{\"code\":301}"), QByteArray("{\"code\":250}")}) {
            serveRoutes({{"/api/nuser/account/get", reply}});
            Session s(m_client, m_store); QSignalSpy failed(&s, &Session::loginFailed);
            s.loginWithCookie(QStringLiteral("MUSIC_U=bad-cookie"));
            QVERIFY(waitUntil([&] { return failed.count() == 1 && s.state() == "error"; })
                    && m_client->cookieJar().value("MUSIC_U") == "test" && m_client->cookieJar().value("__csrf") == "csrf");
            QCOMPARE(failed.first().at(0).toString().contains(u"无效"), reply.contains("301"));
        }
    }

    void cancelledCookieLoginStaysCancelled()
    {
        FakeApi::Responder pending; int unikeyReqs = 0;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/nuser/account/get") pending = r;
            else { if (req.path == "/api/login/qrcode/unikey") ++unikeyReqs; r(200, "{\"code\":200}"); }
        };
        Session s(m_client, m_store); QSignalSpy failed(&s, &Session::loginFailed);
        s.loginWithCookie(QStringLiteral("MUSIC_U=expired"));
        QVERIFY(waitUntil([&] { return bool(pending); }));
        s.cancel(); pending(200, "{\"code\":301}"); QTest::qWait(300);
        QVERIFY(s.state() == "idle" && failed.isEmpty() && unikeyReqs == 0 && m_client->cookieJar().value("MUSIC_U") == "test");
    }

    void cookieLoginStopsQrPolling()
    {
        FakeApi::Responder pending; int polls = 0;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/nuser/account/get") pending = r;
            else if (req.path == "/api/login/qrcode/unikey") r(200, "{\"code\":200,\"unikey\":\"qr-key\"}");
            else if (req.path == "/api/login/qrcode/client/login") { ++polls; r(200, "{\"code\":801}"); }
            else r(200, "{\"code\":200}");
        };
        Session s(m_client, m_store);
        s.loginWithCookie(QStringLiteral("MUSIC_U=good")); QVERIFY(waitUntil([&] { return bool(pending); }));
        s.start(); QVERIFY(waitUntil([&] { return polls > 0; }));
        pending(200, "{\"code\":200,\"profile\":{\"userId\":42}}");
        QVERIFY(waitUntil([&] { return s.state() == "done"; }));
        const int after = polls; QTest::qWait(2500); QCOMPARE(polls, after);
    }

    void cookieLoginRejectsInputWithoutMusicU()
    {
        int reqs = 0;
        m_api->handler = [&](const FakeApi::Request &, const FakeApi::Responder &r) { ++reqs; r(200, "{\"code\":200}"); };
        Session s(m_client, m_store); QSignalSpy failed(&s, &Session::loginFailed);
        s.loginWithCookie(QStringLiteral("__csrf=only"));
        QVERIFY(failed.count() == 1 && reqs == 0);
    }

    void startupFetchesOnlyTheFirstScreen()
    {
        constexpr int total = 1250; int pages = 0; QSet<QString> details;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/nuser/account/get") r(200, json(profileOk()));
            else if (req.path == "/api/v1/discovery/recommend/resource")
                r(200, json({{"code", 200}, {"recommend", QJsonArray{QJsonObject{{"id", 501}, {"name", "推荐"}, {"picUrl", "http://cover"}, {"trackCount", 3000}}}}}));
            else if (req.path == "/api/v1/cloud/get") {
                ++pages;
                const int off = req.urlQuery().queryItemValue("offset").toInt(), lim = req.urlQuery().queryItemValue("limit").toInt();
                QJsonArray data;
                for (int i = off; i < std::min(off + lim, total); ++i) data.append(QJsonObject{{"songId", i + 1}, {"songName", QStringLiteral("歌 %1").arg(i)}});
                r(200, json({{"code", 200}, {"count", total}, {"size", 1}, {"maxSize", 2}, {"data", data}}));
            } else { if (req.path == "/api/v6/playlist/detail") details.insert(req.urlQuery().queryItemValue("id")); r(200, "{\"code\":200}"); }
        };
        const auto cloud = [&] { return personalSlot("cloud"); };
        QSignalSpy settled(m_store, &Store::settled);
        m_store->refresh();
        QVERIFY(waitUntil([&] { return !settled.isEmpty() && !cloud().isEmpty(); }) && m_store->personal().value("playlists").toList().size() == 1
                && !details.contains("501") && pages == 1 && cloud().value("count").toInt() == total && cloud().value("tracks").toList().size() == 200);
        m_store->request(QStringLiteral("cloud")); m_store->request(QStringLiteral("cloud"));
        QVERIFY(waitUntil([&] { return cloud().value("tracks").toList().size() == total; }) && pages == 8);
        m_store->request(QStringLiteral("cloud")); QTest::qWait(100); QCOMPARE(pages, 8);
    }

    void legacySnapshotDoesNotRestorePlaylistDetails()
    {
        delete m_store; m_store = nullptr;
        {
            QueryCache legacy(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/queries.db");
            legacy.remember(QStringLiteral("screen:personal"), QVariantMap{
                {"playlistDetails", QVariantMap{{"501", QVariantMap{{"tracks", QVariantList{QVariantMap{{"id", 1}}}}}}}}, {"likedIds", QVariantList{7}}});
        }
        m_store = new Store(m_client);
        QVERIFY(m_store->personal().value("likedIds").toList().size() == 1 && personalSlot("playlistDetails").isEmpty());
    }

    void zeroIdsNeverHitNetwork()
    {
        int reqs = 0; m_api->handler = [&](const FakeApi::Request &, const FakeApi::Responder &r) { ++reqs; r(200, "{\"code\":200}"); };
        QSignalSpy failed(m_store, &Store::requestFailed);
        for (const char *k : {"user:0", "artist:0", "album:0", "mv:0", "playlist:0", "artistSongs:0:0", "lyrics:0", "comments:0", "comments:0:0", "commentReplies:0:0", "radio:0", "radio:0:30"})
            m_store->request(QString::fromLatin1(k));
        QTest::qWait(200);
        QVERIFY(reqs == 0 && failed.isEmpty());
    }

    void playlistWriteInvalidatesCachedDetail()
    {
        bool removed = false; int details = 0;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/v6/playlist/detail") {
                ++details; r(200, json({{"code", 200}, {"playlist", playlistJson(501, QStringLiteral("P"), removed ? QJsonArray{} : QJsonArray{trackJson(7)})}}));
            } else { if (req.path == "/weapi/playlist/manipulate/tracks") removed = true; r(200, "{\"code\":200}"); }
        };
        m_store->request(QStringLiteral("playlist:501"));
        QVERIFY(waitUntil([&] { return details >= 1 && m_store->personal().value("playlistDetails").toMap().contains("501"); }));
        m_store->request(QStringLiteral("playlist:501")); QTest::qWait(100); QCOMPARE(details, 1);
        m_store->removeSongFromPlaylist(501, 7);
        QVERIFY(waitUntil([&] { return playlistDetail("501").value("tracks").toList().isEmpty(); }));
        m_store->request(QStringLiteral("playlist:501")); QVERIFY(waitUntil([&] { return details >= 2; }));
    }

    void secondLikeClickIsQueued()
    {
        int reqs = 0; QList<FakeApi::Responder> held;
        servePath("/weapi/radio/like", [&](const FakeApi::Request &, const FakeApi::Responder &r) { ++reqs; held.append(r); });
        m_store->setLiked(5, true); QVERIFY(waitUntil([&] { return reqs == 1; }) && likedIdsContain(m_store, 5));
        m_store->setLiked(5, false); QVERIFY(reqs == 1 && !likedIdsContain(m_store, 5));
        held.takeFirst()(200, "{\"code\":200}"); QVERIFY(waitUntil([&] { return reqs == 2; }));
        held.takeFirst()(200, "{\"code\":200}"); QVERIFY(waitUntil([&] { return held.isEmpty() && !likedIdsContain(m_store, 5); }) && reqs == 2);
    }

    void lateLikeDetailDoesNotReaddUnlikedSong()
    {
        bool detailHeld = false; FakeApi::Responder heldDetail; serveAccount(100, {}, {}, {});
        const auto base = m_api->handler;
        m_api->handler = [&, base](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/v3/song/detail") { detailHeld = true; heldDetail = r; return; }
            base(req, r);
        };
        m_store->refresh();
        QVERIFY(waitUntil([&] { const QVariant l = m_store->personal().value("liked"); return l.isValid() && !l.isNull(); }));
        m_store->setLiked(77, true); QVERIFY(waitUntil([&] { return detailHeld; }));
        m_store->setLiked(77, false); QVERIFY(waitUntil([&] { return !likedIdsContain(m_store, 77); }));
        heldDetail(200, json({{"code", 200}, {"songs", QJsonArray{trackJson(77)}}}));
        QTest::qWait(100); QVERIFY(personalSlot("liked").value("tracks").toList().isEmpty());
    }

    void dailyRefreshesAfterTheSixOClockRollover()
    {
        QDateTime now(QDate(2026, 10, 20), QTime(23, 0)); delete m_store; m_store = new Store(m_client, nullptr, [&now] { return now; });
        int dailyReqs = 0, histReqs = 0; bool dailyFails = false;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/nuser/account/get") r(200, json(profileOk()));
            else if (req.path == "/api/discovery/recommend/songs/history/recent") { ++histReqs; r(200, R"({"code":200,"data":{"dates":[]}})"); }
            else if (req.path == "/api/v3/discovery/recommend/songs") {
                ++dailyReqs; r(dailyFails ? 500 : 200, dailyFails ? QByteArray("{\"code\":500}") : json({{"code", 200}, {"data", QJsonObject{{"dailySongs", QJsonArray{trackJson(100.0 + dailyReqs)}}}}}));
            } else r(200, "{\"code\":200}");
        };
        m_store->refresh(); QVERIFY(waitUntil([&] { return dailyReqs == 1 && dailyId() == 101; }) && dailyDate() == "10月20日");
        now = QDateTime(QDate(2026, 10, 21), QTime(3, 0)); QMetaObject::invokeMethod(m_store, "checkDailyRollover"); QTest::qWait(100);
        QVERIFY(dailyReqs == 1 && dailyDate() == "10月20日");
        m_store->request(QStringLiteral("dailyHistory")); QVERIFY(waitUntil([&] { return !m_store->personal().value("dailyHistory").isNull(); }) && histReqs == 1);
        dailyFails = true; now = QDateTime(QDate(2026, 10, 21), QTime(6, 0)); QMetaObject::invokeMethod(m_store, "checkDailyRollover");
        QVERIFY(waitUntil([&] { return dailyReqs == 2 && histReqs == 2; })); QTest::qWait(100); QCOMPARE(dailyDate(), QStringLiteral("10月20日"));
        now = QDateTime(QDate(2026, 10, 21), QTime(6, 1)); QMetaObject::invokeMethod(m_store, "checkDailyRollover"); QTest::qWait(100); QCOMPARE(dailyReqs, 2);
        dailyFails = false; now = QDateTime(QDate(2026, 10, 21), QTime(6, 10)); QMetaObject::invokeMethod(m_store, "checkDailyRollover");
        QVERIFY(waitUntil([&] { return dailyReqs == 3 && dailyId() == 103; }) && dailyDate() == "10月21日");
        now = QDateTime(QDate(2026, 10, 21), QTime(6, 30)); QMetaObject::invokeMethod(m_store, "checkDailyRollover"); QTest::qWait(100); QCOMPARE(dailyReqs, 3);
    }

    void dailyHistoryDatesAndDays()
    {
        int recentCalls = 0;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/discovery/recommend/songs/history/recent") {
                r(200, json({{"code", 200}, {"data", QJsonObject{
                    {"dates", ++recentCalls == 1 ? QJsonArray{"2026-10-20", "2026-10-19"} : QJsonArray{"2026-10-21", "2026-10-20"}},
                    {"description", "desc"}, {"noHistoryMessage", "none"}}}}));
            } else if (req.path == "/api/discovery/recommend/songs/history/detail") {
                const QString d = req.urlQuery().queryItemValue("date");
                r(200, json({{"code", 200}, {"data", QJsonObject{{"songs", d == "2026-10-18" ? QJsonArray{} : QJsonArray{trackJson(d == "2026-10-20" ? 11.0 : 12.0)}}}}}));
            } else r(200, "{\"code\":200}");
        };
        const auto history = [this] { return personalSlot("dailyHistory"); };
        m_store->request(QStringLiteral("dailyHistory:2026-10-19"));
        QVERIFY(waitUntil([&] { return history().value("byDate").toMap().contains("2026-10-19"); }) && !history().contains("dates"));
        QSignalSpy failed(m_store, &Store::requestFailed);
        m_store->request(QStringLiteral("dailyHistory:2026-10-18"));
        QVERIFY(waitUntil([&] { return failed.count() == 1; }) && failed.first().first() == "dailyHistory:2026-10-18" && !history().value("byDate").toMap().contains("2026-10-18"));
        m_store->request(QStringLiteral("dailyHistory"));
        QVERIFY(waitUntil([&] { return history().value("dates").toList().size() == 2; }) && history().value("description") == "desc");
        m_store->request(QStringLiteral("dailyHistory:2026-10-20"));
        QVERIFY(waitUntil([&] { return history().value("byDate").toMap().value("2026-10-20").toMap().value("tracks").toList().size() == 1; })
                && history().value("byDate").toMap().value("2026-10-20").toMap().value("tracks").toList().first().toMap().value("id").toDouble() == 11.0);
        m_store->request(QStringLiteral("dailyHistory:2026-10-19"));
        QVERIFY(waitUntil([&] { return history().value("byDate").toMap().contains("2026-10-19"); }));
        m_store->request(QStringLiteral("dailyHistory"));
        QVERIFY(waitUntil([&] { return history().value("dates").toList().value(0) == "2026-10-21"; }));
        const QVariantMap byDate = history().value("byDate").toMap();
        QVERIFY(byDate.contains("2026-10-20") && !byDate.contains("2026-10-19"));
    }

    void heartFollowsTheFirstLikedSong()
    {
        serveHeart(); m_store->refresh(); QVERIFY(waitUntil([&] { return heartIs(7); }));
        m_store->setLiked(77, true); QVERIFY(waitUntil([&] { return heartIs(77); }));
        m_store->setLiked(77, false); QVERIFY(waitUntil([&] { return heartIs(7); }));
    }

    void heartFromLeavesTheHomeStreamAlone()
    {
        bool fail = false;
        serveHeart([&](double seed, const FakeApi::Responder &ans) { if (seed != 9 || !fail) return false; ans(500, {}); return true; });
        QStringList failures;
        connect(m_store, &Store::requestFailed, this, [&](const QString &k, const QString &) { failures.append(k); });
        m_store->refresh(); QVERIFY(waitUntil([&] { return heartIs(7); }));
        const auto heartFrom = [&] { return m_store->data().value("heartFrom").toMap(); };
        m_store->request(QStringLiteral("heart:from:9"));
        QVERIFY(waitUntil([&] { return heartFrom().value("seed").toDouble() == 9; })
                && heartFrom().value("tracks").toList().first().toMap().value("id").toDouble() == 90.0 && heartIs(7));
        fail = true; m_store->request(QStringLiteral("heart:from:9"));
        QVERIFY(waitUntil([&] { return failures.contains(QStringLiteral("heart:from:9")); }) && heartFrom().isEmpty());
    }

    void failedRefillDoesNotStopTheStream()
    {
        serveHeart(); const auto base = m_api->handler;
        int fmCalls = 0; bool rejectNext = false;
        m_api->handler = [&, base](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path != "/api/v1/radio/get") return base(req, r);
            ++fmCalls;
            if (std::exchange(rejectNext, false)) return r(200, R"({"code":-460,"message":"拒绝"})");
            r(200, json({{"code", 200}, {"data", QJsonArray{trackJson(500 + fmCalls, QStringLiteral("fm"))}}}));
        };
        const auto fmCount = [&] { return personalSlot("fm").value("tracks").toList().size(); };
        m_store->refresh(); QVERIFY(waitUntil([&] { return heartIs(7) && fmCount() == 1; }));
        QTest::qWait(1100); const int startupCalls = fmCalls;
        rejectNext = true; m_store->request(QStringLiteral("fm:next")); QVERIFY(waitUntil([&] { return fmCalls == startupCalls + 1; }));
        QTest::qWait(100); m_store->request(QStringLiteral("fm:next")); QVERIFY(waitUntil([&] { return fmCount() == 2; }));
    }

    void lateSearchUsersResultIsDropped()
    {
        FakeApi::Responder heldA;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            const QString s = req.urlQuery().queryItemValue(QStringLiteral("s"));
            const QByteArray reply = "{\"code\":200,\"result\":{\"userprofileCount\":1,\"userprofiles\":[{\"userId\":1,\"nickname\":\"" + s.toUtf8() + "\"}]}}";
            if (s == QLatin1String("a")) { heldA = [r, reply](int st, const QByteArray &) { r(st, reply); }; return; }
            r(200, reply);
        };
        m_store->request(QStringLiteral("searchUsers:a")); QVERIFY(waitUntil([&] { return bool(heldA); }));
        m_store->request(QStringLiteral("searchUsers:ab")); QVERIFY(waitUntil([&] { return dataSlot("searchUsers").value("query") == "ab"; }));
        heldA(200, {}); QTest::qWait(100); QCOMPARE(dataSlot("searchUsers").value("query").toString(), QStringLiteral("ab"));
    }

    void subscribingKeepsTheCardTheUserActedOn()
    {
        serveRoutes({});
        const QVariantMap card{{"id", 888.0}, {"name", QStringLiteral("Similar")}, {"cover", QStringLiteral("http://cover/s.jpg")}, {"count", 12.0}};
        QSignalSpy changed(m_store, &Store::playlistChanged);
        m_store->setPlaylistSubscribed(card, true);
        QVERIFY(waitUntil([&] { return changed.count() == 1; }) && m_store->personal().value("subscribed").toList().size() == 1
                && m_store->personal().value("subscribed").toList().first().toMap() == card);
        m_store->setPlaylistSubscribed(card, false);
        QVERIFY(waitUntil([&] { return changed.count() == 2; }) && m_store->personal().value("subscribed").toList().isEmpty());
    }

    void addingPresentSongDoesNotInflateCount()
    {
        serveAccount(100, {}, {}, {QJsonObject{{"id", 101}, {"name", "Mine"}, {"trackCount", 1}, {"creator", QJsonObject{{"userId", 42}}}}});
        const auto base = m_api->handler;
        m_api->handler = [base](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/v6/playlist/detail") {
                const double id = req.urlQuery().queryItemValue(QStringLiteral("id")).toDouble();
                return r(200, json({{"code", 200}, {"playlist", playlistJson(id, QStringLiteral("P"), id == 101 ? QJsonArray{trackJson(7)} : QJsonArray{})}}));
            }
            base(req, r);
        };
        m_store->refresh();
        QVERIFY(waitUntil([&] { const QVariant l = m_store->personal().value("liked"); return l.isValid() && !l.isNull(); }));
        m_store->request(QStringLiteral("playlist:101")); QVERIFY(waitUntil([&] { return playlistDetail("101").value("tracks").toList().size() == 1; }));
        QSignalSpy changed(m_store, &Store::playlistChanged);
        m_store->addSongToPlaylist(101, 7); QVERIFY(waitUntil([&] { return changed.count() > 0; })); QTest::qWait(100);
        QVERIFY(playlistDetail("101").value("count").toDouble() == 1.0 && playlistDetail("101").value("tracks").toList().size() == 1);
    }

    void reorderTracksUpdatesLocalOrder()
    {
        serveRoutes({{"/api/v6/playlist/detail", json({{"code", 200}, {"playlist", playlistJson(501, QStringLiteral("P"),
            {trackJson(1, QStringLiteral("song1")), trackJson(2, QStringLiteral("song2")), trackJson(3, QStringLiteral("song3"))})}})}});
        m_store->request(QStringLiteral("playlist:501")); QVERIFY(waitUntil([&] { return playlistDetail("501").value("tracks").toList().size() == 3; }));
        QSignalSpy changed(m_store, &Store::playlistChanged);
        m_store->reorderPlaylistTracks(501, {3, 1, 2}); QVERIFY(waitUntil([&] { return changed.count() > 0; }));
        const QVariantList tracks = playlistDetail("501").value("tracks").toList(); QCOMPARE(tracks.size(), 3);
        for (int i = 0; i < 3; ++i) QCOMPARE(tracks.at(i).toMap().value("id").toDouble(), (std::array{3.0, 1.0, 2.0})[i]);
    }

    void playlistDescriptionUpdatesLocalDetail()
    {
        bool wrote = false;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/v6/playlist/detail") r(200, json({{"code", 200}, {"playlist", playlistJson(501, QStringLiteral("P"), {}, {}, QStringLiteral("old"))}}));
            else { if (req.path == "/weapi/playlist/desc/update") wrote = true; r(200, R"({"code":200})"); }
        };
        m_store->request(QStringLiteral("playlist:501"));
        QVERIFY(waitUntil([&] { return playlistDetail("501").value("description").toString() == "old"; }));
        QSignalSpy changed(m_store, &Store::playlistChanged);
        m_store->setPlaylistDescription(501, QStringLiteral("new description"));
        QVERIFY(waitUntil([&] { return wrote && changed.count() > 0; }) && playlistDetail("501").value("description") == "new description");
    }

    void followAndAlbumSubscribeEmitChanges()
    {
        serveRoutes({});
        QSignalSpy artist(m_store, &Store::artistChanged), album(m_store, &Store::albumChanged);
        m_store->setArtistSubscribed(6452, true); m_store->setAlbumSubscribed(32311, true);
        QVERIFY(waitUntil([&] { return artist.count() == 1 && album.count() == 1; })
                && artist.first().at(0).toDouble() == 6452.0 && artist.first().at(1).toBool()
                && album.first().at(0).toDouble() == 32311.0 && album.first().at(1).toBool());
    }

    void commentLikeUpdatesThenRollsBack()
    {
        serveRoutes({
            {"/api/v2/resource/comments", json({{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{
                commentJson(500, "a", 1, 0, 10, false, 7), commentJson(501, "b", 2, 0, 20, true, 8)}}}}})},
            {"/weapi/v1/comment/unlike", R"({"code":500,"message":"no"})"},
        });
        m_store->request(QStringLiteral("comments:1")); QVERIFY(waitUntil([&] { return dataSlot("comments").value("items").toList().size() == 2; }));
        m_store->setCommentLiked(QStringLiteral("song"), 1, 500, true);
        QVERIFY(waitUntil([&] { const QVariantMap c = dataSlot("comments").value("items").toList().first().toMap(); return c.value("liked").toBool() && c.value("likes").toDouble() == 11; }));
        QSignalSpy failed(m_store, &Store::commentLikeFailed);
        m_store->setCommentLiked(QStringLiteral("song"), 1, 501, false); QVERIFY(waitUntil([&] { return failed.count() == 1; }));
        const QVariantMap second = dataSlot("comments").value("items").toList().at(1).toMap();
        QVERIFY(second.value("liked").toBool() && second.value("likes").toDouble() == 20.0);
    }

    void deviceRiskInHttpErrorBodyRollsBack()
    {
        m_api->handler = [](const FakeApi::Request &, const FakeApi::Responder &r) { r(400, R"({"code":250,"message":"系统检测到您的设备存在安全风险"})"); };
        QSignalSpy failed(m_store, &Store::commentLikeFailed);
        m_store->setCommentLiked(QStringLiteral("song"), 1, 888, true);
        QVERIFY(waitUntil([&] { return failed.count() == 1; }) && failed.first().at(3) == "系统检测到您的设备存在安全风险");
    }

    void deviceRiskIsItsOwnFailureClass()
    {
        NcmClient::Response response; response.ok = true;
        response.doc = QJsonDocument(QJsonObject{{"code", 250}, {"message", "系统检测到您的设备存在安全风险"}});
        QCOMPARE(NcmClient::failureOf(response), NcmClient::Failure::DeviceRisk);
    }

    void rapidCommentToggleCoalescesToNoRequest()
    {
        m_api->requests.clear(); serveRoutes({});
        m_store->setCommentLiked(QStringLiteral("song"), 1, 999, true); m_store->setCommentLiked(QStringLiteral("song"), 1, 999, false);
        QTest::qWait(500);
        int writes = 0;
        for (const FakeApi::Request &req : std::as_const(m_api->requests))
            if (req.path == "/weapi/v1/comment/like" || req.path == "/weapi/v1/comment/unlike") ++writes;
        QCOMPARE(writes, 0);
    }

    void commentLikeUsesCompleteClientContext()
    {
        serveRoutes({}); m_api->requests.clear(); m_store->setCommentLiked(QStringLiteral("song"), 1, 777, true);
        QByteArray headers;
        QVERIFY(waitUntil([&] { for (const FakeApi::Request &req : std::as_const(m_api->requests)) if (req.path == "/weapi/v1/comment/like") { headers = req.headers; return true; } return false; }));
        QVERIFY(headers.contains("os=linux") && headers.contains("appver=1.2.1.0428") && headers.contains("channel=netease") && !headers.contains("appver=3.1.17;"));
    }

    void commentsUseV2WithCursorAndReplyCounts()
    {
        int hotReqs = 0; bool sawCursor2 = false;
        servePath("/api/v2/resource/comments", [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            const QUrlQuery q = req.urlQuery();
            const QString sort = q.queryItemValue(QStringLiteral("sortType")), cursor = q.queryItemValue(QStringLiteral("cursor"));
            if (sort == QLatin1String("2")) {
                ++hotReqs;
                r(200, json({{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{commentJson(10, "c", 30, 14), commentJson(11, "c", 29, 0)}},
                    {"cursor", "normalHot#2"}, {"hasMore", false}, {"totalCount", 2}}}}));
            } else if (sort != QLatin1String("3")) r(200, R"({"code":400})");
            else if (cursor.isEmpty())
                r(200, json({{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{commentJson(20, "c", 20, 2), commentJson(21, "c", 19, 0)}},
                    {"cursor", "19"}, {"hasMore", true}, {"totalCount", 3}}}}));
            else {
                sawCursor2 = cursor == QLatin1String("19");
                r(200, json({{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{commentJson(22, "c", 18, 5)}}, {"cursor", "18"}, {"hasMore", false}, {"totalCount", 3}}}}));
            }
        });
        m_store->request(QStringLiteral("comments:77")); QVERIFY(waitUntil([&] { return dataSlot("comments").value("items").toList().size() == 2; }));
        const QVariantList hot = dataSlot("comments").value("items").toList();
        QVERIFY(hot.first().toMap().value("replyCount").toDouble() == 14.0 && hot.last().toMap().value("replyCount").toDouble() == 0.0 && hotReqs == 1);
        m_store->request(QStringLiteral("comments:77:0"));
        QVERIFY(waitUntil([&] { return dataSlot("commentPage").value("offset").toInt() == 0 && dataSlot("commentPage").value("items").toList().size() == 2; })
                && dataSlot("commentPage").value("total").toDouble() == 3.0 && dataSlot("commentPage").value("more").toBool()
                && dataSlot("commentPage").value("items").toList().first().toMap().value("replyCount").toDouble() == 2.0);
        m_store->request(QStringLiteral("comments:77:2"));
        QVERIFY(waitUntil([&] { return dataSlot("commentPage").value("offset").toInt() == 2; }) && sawCursor2);
        const QVariantMap page = dataSlot("commentPage");
        QVERIFY(page.value("total").toDouble() == 3.0 && !page.value("more").toBool()
                && page.value("items").toList().first().toMap().value("id").toDouble() == 22.0 && page.value("items").toList().first().toMap().value("replyCount").toDouble() == 5.0);
    }

    void songSimilarRequestsUseSongId()
    {
        m_api->handler = [](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/v1/discovery/simiSong") {
                QCOMPARE(req.urlQuery().queryItemValue(QStringLiteral("songid")), QStringLiteral("108485"));
                r(200, json({{"code", 200}, {"songs", QJsonArray{QJsonObject{{"id", 42}, {"name", "相似歌"}, {"duration", 1000}, {"fee", 0},
                    {"artists", QJsonArray{QJsonObject{{"id", 7}, {"name", "歌手"}}}}, {"album", QJsonObject{{"id", 8}, {"name", "专辑"}}}}}}}));
            } else if (req.path == "/api/discovery/simiPlaylist") {
                QCOMPARE(req.urlQuery().queryItemValue(QStringLiteral("songid")), QStringLiteral("108485"));
                r(200, json({{"code", 200}, {"playlists", QJsonArray{QJsonObject{{"id", 99}, {"name", "相似歌单"}, {"coverImgUrl", "http://cover/p.jpg"}, {"trackCount", 3}}}}}));
            } else r(200, R"({"code":200})");
        };
        m_store->request(QStringLiteral("similarSongs:108485"));
        QVERIFY(waitUntil([&] { return dataSlot("similarSongs").value("tracks").toList().size() == 1; })
                && dataSlot("similarSongs").value("songId").toDouble() == 108485.0 && dataSlot("similarSongs").value("tracks").toList().first().toMap().value("id").toDouble() == 42.0);
        m_store->request(QStringLiteral("similarPlaylists:108485"));
        QVERIFY(waitUntil([&] { return dataSlot("similarPlaylists").value("items").toList().size() == 1; })
                && dataSlot("similarPlaylists").value("items").toList().first().toMap().value("id").toDouble() == 99.0);
    }

    void playlistCommentsAndLikes()
    {
        QList<QByteArray> threads; servePlaylistComments(false, &threads);
        const QVariantMap page = dataSlot("playlistCommentPage");
        QVERIFY(dataSlot("playlistComments").value("playlistId").toDouble() == 42.0 && page.value("offset").toInt() == 0
                && page.value("total").toDouble() == 1.0 && threads.size() >= 2 && threads.first() == "A_PL_0_42" && threads.last() == "A_PL_0_42");
        const auto checkSlots = [&](bool liked, double likes) {
            for (const char *slot : {"playlistComments", "playlistCommentPage"}) {
                const QVariantMap row = dataSlot(slot).value("items").toList().first().toMap();
                QVERIFY(row.value("liked").toBool() == liked && row.value("likes").toDouble() == likes);
            }
        };
        QSignalSpy succeeded(m_store, &Store::commentLikeSucceeded);
        m_store->setCommentLiked(QStringLiteral("playlist"), 42, 501, true);
        QVERIFY(waitUntil([&] { return succeeded.count() == 1; }) && succeeded.first().at(0) == "playlist"
                && succeeded.first().at(1).toDouble() == 42.0 && succeeded.first().at(2).toDouble() == 501.0);
        checkSlots(true, 3.0);
        m_store->setCommentLiked(QStringLiteral("playlist"), 42, 501, false);
        QVERIFY(waitUntil([&] { return succeeded.count() == 2; }) && !succeeded.at(1).at(3).toBool());
        checkSlots(false, 2.0);
    }

    void playlistCommentLikeFailureRollsBackBothSlots()
    {
        servePlaylistComments(true); QSignalSpy failed(m_store, &Store::commentLikeFailed);
        m_store->setCommentLiked(QStringLiteral("playlist"), 42, 501, true);
        QVERIFY(waitUntil([&] { return failed.count() == 1; }) && failed.first().at(0) == "playlist"
                && failed.first().at(1).toDouble() == 42.0 && failed.first().at(2).toDouble() == 501.0);
        for (const char *slot : {"playlistComments", "playlistCommentPage"}) {
            const QVariantMap row = dataSlot(slot).value("items").toList().first().toMap();
            QVERIFY(!row.value("liked").toBool() && row.value("likes").toDouble() == 2.0);
        }
    }

    void commentPageAfterColdOffsetWalksCursors()
    {
        int reqs = 0; bool secondCursor = false;
        servePath("/api/v2/resource/comments", [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            ++reqs; const QUrlQuery q = req.urlQuery();
            if (q.queryItemValue(QStringLiteral("cursor")).isEmpty()) {
                QJsonArray comments; for (int i = 0; i < 20; ++i) comments.append(commentJson(100 + i, "c", 1000 - i, i));
                return r(200, json({{"code", 200}, {"data", QJsonObject{{"comments", comments}, {"cursor", "981"}, {"hasMore", true}, {"totalCount", 21}}}}));
            }
            secondCursor = q.queryItemValue(QStringLiteral("cursor")) == QLatin1String("981") && q.queryItemValue(QStringLiteral("pageNo")) == QLatin1String("2");
            r(200, json({{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{commentJson(200, "c", 980)}}, {"cursor", "980"}, {"hasMore", false}, {"totalCount", 21}}}}));
        });
        m_store->request(QStringLiteral("comments:77:20"));
        QVERIFY(waitUntil([&] { return dataSlot("commentPage").value("offset").toInt() == 20; }) && secondCursor && reqs == 2
                && dataSlot("commentPage").value("items").toList().first().toMap().value("id").toDouble() == 200.0);
    }

    void userProfileAndPlaylists()
    {
        serveUser42(9, true); m_store->request(QStringLiteral("user:42"));
        QVERIFY(waitUntil([&] { const QVariantMap u = dataSlot("user").value("42").toMap(); return u.value("name") == "Listener" && u.value("playlists").toList().size() == 1; }));
        const QVariantMap u = dataSlot("user").value("42").toMap();
        QVERIFY(u.value("id").toDouble() == 42.0 && u.value("follows").toDouble() == 3.0 && u.value("level").toDouble() == 9.0
                && u.value("listenSongs").toDouble() == 1031.0 && u.value("vipLevel") == "svip" && !u.contains("vipRights")
                && u.value("playlists").toList().first().toMap().value("name") == "Public");
    }

    void userPendantDoesNotDelayProfile()
    {
        QElapsedTimer elapsed; elapsed.start(); FakeApi::Responder pendantRespond;
        serveUser42(1, false, [&](const FakeApi::Responder &r) { pendantRespond = r; });
        m_store->request(QStringLiteral("user:42"));
        QVERIFY(waitUntil([&] { return dataSlot("user").value("42").toMap().value("name") == "Listener"; }, 1000));
        QVERIFY2(elapsed.elapsed() < 1000, "profile waited for pendant");
        QVERIFY(dataSlot("user").value("42").toMap().value("avatarPendant").toString().isEmpty() && waitUntil([&] { return bool(pendantRespond); }, 1000));
        pendantRespond(200, json({{"code", 200}, {"data", QJsonObject{{"pendantData", QJsonObject{{"id", 7}, {"name", "P"}, {"imageUrl", "http://p1/p.png"}}}}}}));
        QVERIFY(waitUntil([&] { return dataSlot("user").value("42").toMap().value("avatarPendant") == "http://p1/p.png"; }));
    }

    void userPendantFailureIsNotCached()
    {
        int reqs = 0; bool fail = true;
        serveUser42(1, false, [&](const FakeApi::Responder &r) {
            ++reqs; r(fail ? 500 : 200, fail ? QByteArray("{}") : json({{"code", 200}, {"data", QJsonObject{{"pendantData", QJsonObject{{"id", 8}, {"name", "P2"}, {"imageUrl", "http://p1/p2.png"}}}}}}));
        });
        m_store->request(QStringLiteral("user:42"));
        QVERIFY(waitUntil([&] { return dataSlot("user").value("42").toMap().value("name") == "Listener" && reqs >= 1; })
                && dataSlot("user").value("42").toMap().value("avatarPendant").toString().isEmpty());
        QTest::qWait(100); fail = false; m_store->request(QStringLiteral("user:42"));
        QVERIFY(waitUntil([&] { return dataSlot("user").value("42").toMap().value("avatarPendant") == "http://p1/p2.png"; }) && reqs >= 2);
    }

    void followsPageAndFailureKeys()
    {
        bool failSecond = false;
        servePath("/api/user/getfollows/42", [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            const bool second = req.query.contains("offset=30");
            if (second && failSecond) return r(200, R"({"code":500})");
            r(200, json({{"code", 200}, {"more", !second}, {"follow", QJsonArray{QJsonObject{
                {"userId", second ? 2 : 1}, {"nickname", second ? "B" : "A"}, {"mutual", !second},
                {"vipType", second ? 0 : 11}, {"vipRights", QJsonObject{{"redplus", QJsonObject{{"rights", second}}}}}}}}}));
        });
        QSignalSpy failed(m_store, &Store::requestFailed);
        m_store->request(QStringLiteral("userFollows:42")); QVERIFY(waitUntil([&] { return dataSlot("userFollows").value("items").toList().size() == 1; }));
        m_store->request(QStringLiteral("userFollows:42:30")); QVERIFY(waitUntil([&] { return dataSlot("userFollows").value("items").toList().size() == 2; }));
        const QVariantList items = dataSlot("userFollows").value("items").toList();
        QVERIFY(items.at(0).toMap().value("mutual").toBool() && items.at(0).toMap().value("vipLevel") == "vip"
                && items.at(1).toMap().value("name") == "B" && items.at(1).toMap().value("vipLevel") == "svip" && m_api->requests.last().query.contains("order=true"));
        m_store->request(QStringLiteral("userFollows:42:30")); QTest::qWait(150); QCOMPARE(dataSlot("userFollows").value("items").toList().size(), 2);
        failSecond = true; m_store->request(QStringLiteral("userFollows:42:30"));
        QVERIFY(waitUntil([&] { return failed.count() == 1; }) && failed.first().at(0) == "userFollows:42:30");
    }

    void shiftedPageStillAdvances()
    {
        servePath("/api/user/getfollows/42", [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            const int off = req.urlQuery().queryItemValue("offset").toInt(), id = off == 2 ? 2 : 1;
            r(200, json({{"code", 200}, {"more", off < 2}, {"follow", QJsonArray{QJsonObject{{"userId", id}, {"nickname", id == 1 ? "A" : "B"}}}}}));
        });
        m_store->request(QStringLiteral("userFollows:42")); QVERIFY(waitUntil([&] { return dataSlot("userFollows").value("next").toInt() == 1; }));
        m_store->request(QStringLiteral("userFollows:42:1")); QVERIFY(waitUntil([&] { return dataSlot("userFollows").value("next").toInt() == 2; }) && dataSlot("userFollows").value("items").toList().size() == 1);
        m_store->request(QStringLiteral("userFollows:42:2")); QVERIFY(waitUntil([&] { return dataSlot("userFollows").value("items").toList().size() == 2; }));
    }

    void readsInboxAndThread()
    {
        const QString payload = enc({{"msg", "hello"}, {"song", trackJson(9, "s")}});
        serveRoutes({
            {"/weapi/msg/private/users", json({{"code", 200}, {"more", false}, {"newMsgCount", 3}, {"msgs", QJsonArray{QJsonObject{
                {"fromUser", QJsonObject{{"userId", 7}, {"nickname", "Peer"}, {"avatarUrl", "http://a"}}}, {"toUser", QJsonObject{{"userId", 1}, {"nickname", "Me"}, {"avatarUrl", "http://m"}}},
                {"lastMsg", payload}, {"lastMsgTime", 123}, {"lastMsgId", 55}, {"newMsgCount", 3}, {"user", QJsonObject{{"msgCount", 8}}}}}}})},
            {"/weapi/msg/private/history", json({{"code", 200}, {"more", false}, {"msgs", QJsonArray{QJsonObject{
                {"id", 55}, {"fromUser", QJsonObject{{"userId", 7}, {"nickname", "Peer"}, {"avatarUrl", "http://a"}}},
                {"toUser", QJsonObject{{"userId", 1}, {"nickname", "Me"}}}, {"msg", R"({"msg":"hello"})"}, {"time", 123}}}}})},
        });
        m_store->request(QStringLiteral("inbox")); QVERIFY(waitUntil([&] { return dataSlot("inbox").value("items").toList().size() == 1; }));
        const QVariantMap c = dataSlot("inbox").value("items").toList().first().toMap();
        QVERIFY(c.value("userId").toDouble() == 7.0 && c.value("name") == "Peer" && c.value("unread").toDouble() == 3.0 && c.value("kind") == "song" && c.value("key") == "7");
        m_store->request(QStringLiteral("inboxThread:7")); QVERIFY(waitUntil([&] { return dataSlot("inboxThread").value("items").toList().size() == 1; }));
        const QVariantMap m = dataSlot("inboxThread").value("items").toList().first().toMap();
        QVERIFY(m.value("fromUserId").toDouble() == 7.0 && !m.value("mine").toBool() && m.value("message").toMap().value("text") == "hello" && !m.value("key").toString().isEmpty());
        const int before = m_api->requests.size();
        m_store->request(QStringLiteral("inbox:1")); m_store->request(QStringLiteral("inboxThread:7:%1").arg(qlonglong(m.value("time").toDouble())));
        QVERIFY(waitUntil([&] { return m_api->requests.size() >= before + 2; })); QTest::qWait(150);
        QVERIFY(dataSlot("inbox").value("items").toList().size() == 1 && dataSlot("inboxThread").value("items").toList().size() == 1);
    }

    void sendsInboxText()
    {
        QByteArray sentBody;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/msg/private/send") { sentBody = req.body; return r(200, R"({"code":200,"id":99})"); }
            r(200, (req.path == "/weapi/msg/private/history" || req.path == "/weapi/msg/private/users") ? R"({"code":200,"more":false,"msgs":[]})" : R"({"code":200})");
        };
        QSignalSpy sent(m_store, &Store::inboxMessageSent), failed(m_store, &Store::inboxMessageFailed);
        m_store->sendInboxText(7, QStringLiteral("  hello  "));
        QVERIFY(waitUntil([&] { return sent.count() == 1; }) && failed.isEmpty() && sent.first().at(0).toDouble() == 7.0
                && sentBody.contains("type=text") && sentBody.contains("msg=hello") && sentBody.contains("userIds=%5B7%5D") && sentBody.contains("csrf_token=csrf"));
    }

    void sharesInboxSong()
    {
        QByteArray sentBody;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/msg/private/send") { sentBody = req.body; return r(200, R"({"code":200,"id":100})"); }
            r(200, (req.path == "/weapi/msg/private/history" || req.path == "/weapi/msg/private/users") ? R"({"code":200,"more":false,"msgs":[]})" : R"({"code":200})");
        };
        QSignalSpy sent(m_store, &Store::inboxMessageSent);
        m_store->sendInboxSong(7, 3376894533.0, QStringLiteral("听听这个"));
        QVERIFY(waitUntil([&] { return sent.count() == 1; }) && sentBody.contains("type=song")
                && sentBody.contains("id=3376894533") && sentBody.contains("msg=%E5%90%AC%E5%90%AC%E8%BF%99%E4%B8%AA") && sentBody.contains("userIds=%5B7%5D"));
    }

    void inboxImageMessages()
    {
        const QString payload = enc({{"type", 16}, {"msg", ""}, {"picInfo", QJsonObject{
            {"picUrl", "http://p1.music.126.net/emoji.jpg"}, {"width", 240}, {"height", 240}, {"format", "jpg"}, {"emojiGroupId", 4001}}}});
        serveRoutes({{"/weapi/msg/private/history", json({{"code", 200}, {"more", false}, {"msgs", QJsonArray{QJsonObject{
            {"id", 70}, {"time", 170}, {"fromUser", QJsonObject{{"userId", 7}, {"nickname", "Peer"}}}, {"toUser", QJsonObject{{"userId", 1}}}, {"msg", payload}}}}})}});
        m_store->request(QStringLiteral("inboxThread:7")); QVERIFY(waitUntil([&] { return dataSlot("inboxThread").value("items").toList().size() == 1; }));
        const QVariantMap msg = dataSlot("inboxThread").value("items").toList().first().toMap().value("message").toMap(), img = msg.value("image").toMap();
        QVERIFY(msg.value("kind") == "image" && img.value("url").toString().contains("emoji.jpg") && img.value("width").toInt() == 240 && img.value("height").toInt() == 240);
    }

    void inboxCardsAndListenInvites()
    {
        const auto wrapped = [](const QString &inner) {
            return QStringLiteral("orpheus://open?url1=%1&url2=%2").arg(QString::fromLatin1(QUrl::toPercentEncoding(inner)),
                QString::fromLatin1(QUrl::toPercentEncoding("https://st.music.163.com/app-upgrade/index/index.html?type=1")));
        };
        const auto row = [&](int id, const QJsonObject &p) {
            return QJsonObject{{"id", id}, {"time", 100 + id}, {"fromUser", QJsonObject{{"userId", 7}, {"nickname", "Peer"}}}, {"toUser", QJsonObject{{"userId", 1}}}, {"msg", enc(p)}};
        };
        serveRoutes({{"/weapi/msg/private/history", json({{"code", 200}, {"more", false}, {"msgs", QJsonArray{
            row(61, {{"type", 23}, {"msg", ""}, {"generalMsg", QJsonObject{{"title", "一起听邀请"}, {"cover", "http://p1/c.jpg"}, {"webUrl", "https://st.music.163.com/app-upgrade/index/index.html?type=1"}, {"nativeUrl", wrapped("orpheus://nm/play/listenTogether?roomId=r-42&inviterId=7&showWindow=1")}}}}),
            row(62, {{"type", 23}, {"msg", "新专辑上线"}, {"generalMsg", QJsonObject{{"title", "A"}, {"subTitle", "专辑"}, {"webUrl", "https://music.163.com/"}, {"nativeUrl", wrapped("orpheus://nm/album/detail?id=5")}}}}),
            row(63, {{"type", 12}, {"msg", ""}, {"promotionUrl", QJsonObject{{"title", "活动"}, {"text", "说明"}, {"url", "https://st.music.163.com/app-upgrade/index/index.html?type=2"}}}}),
        }}})}});
        m_store->request(QStringLiteral("inboxThread:7")); QVERIFY(waitUntil([&] { return dataSlot("inboxThread").value("items").toList().size() == 3; }));
        QHash<double, QVariantMap> byId;
        for (const QVariant &item : dataSlot("inboxThread").value("items").toList()) byId.insert(item.toMap().value("id").toDouble(), item.toMap().value("message").toMap());
        const QVariantMap invite = byId.value(61), album = byId.value(62).value("card").toMap(), promo = byId.value(63).value("card").toMap();
        QVERIFY(invite.value("kind") == "listen" && invite.value("listen").toMap().value("roomId") == "r-42"
                && invite.value("listen").toMap().value("inviterId") == "7" && invite.value("text") == "一起听邀请"
                && album.value("openKind") == "album" && album.value("openId").toDouble() == 5.0
                && promo.value("title") == "活动" && promo.value("web").toString().isEmpty() && !promo.contains("openKind"));
    }

    void readOnlyExtrasNormalize()
    {
        serveRoutes({
            {"/api/content/activity/listen/data/total", R"({"code":200,"data":{"totalDuration":7200}})"},
            {"/api/pl/count", R"({"code":200,"msg":2,"comment":3,"event":0,"follow":0,"notice":0,"forward":0,"newProgramCount":0})"},
            {"/api/user/level", R"({"code":200,"data":{"level":9,"nowPlayCount":10,"nextPlayCount":20,"progress":0.5}})"},
            {"/api/song/lyric/v1", R"({"code":200,"lrc":{"lyric":"[00:01.00]hello"},"tlyric":{"lyric":""},"yrc":{"lyric":""},"klyric":{"lyric":""},"romalrc":{"lyric":""}})"},
            {"/weapi/resource/comment/floor/get", json({{"code", 200}, {"data", QJsonObject{{"comments", QJsonArray{
                QJsonObject{{"commentId", 2}, {"content", "reply"}, {"likedCount", 0}, {"liked", false}, {"time", 2}, {"parentCommentId", 1}, {"user", QJsonObject{{"userId", 9}, {"nickname", "u"}}}}}}}}})},
        });
        for (const auto *req : {"listen:total", "notifications", "userLevel", "lyricsNew:1", "commentReplies:1:1"}) m_store->request(QString::fromLatin1(req));
        QVERIFY(waitUntil([&] {
            return dataSlot("listenTotal").value("seconds").toDouble() == 7200 && dataSlot("notifications").value("total").toInt() == 5
                && dataSlot("userLevel").value("level").toInt() == 9 && dataSlot("lyricsNew").value("lines").toList().size() == 1
                && dataSlot("commentReplies").value("items").toList().size() == 1;
        }));
        const QVariantMap reply = dataSlot("commentReplies").value("items").toList().first().toMap();
        QVERIFY(reply.value("parentId").toDouble() == 1.0 && reply.value("userId").toDouble() == 9.0);
    }

    void listenStatsKeepQmlShape()
    {
        const QJsonObject dist{{"timeDistribution", QJsonObject{{"morning", 60}, {"night", 40}}}}, friends{{"friendCount", 3}, {"rank", 2}}, today{{"playCount", 7}, {"songCount", 5}};
        serveRoutes({
            {"/api/content/activity/listen/data/realtime/report", json({{"code", 200}, {"data", QJsonObject{
                {"startTime", 1750000000000.0}, {"endTime", 1750604800000.0}, {"userNickName", "Listener"},
                {"listenTimeDistributionBlock", dist}, {"weekFriendsListenBlock", friends}, {"weekTodayListenBlock", today}}}})},
            {"/api/content/activity/listen/data/song/play/rank", json({{"code", 200}, {"data", QJsonObject{
                {"startTime", 1750000000000.0}, {"endTime", 1750604800000.0}, {"songCount", 1}, {"songItems", QJsonArray{QJsonObject{
                    {"songId", 42}, {"songName", "First"}, {"albumName", "album"}, {"picUrl", "http://p1.music.126.net/cover.jpg"},
                    {"playCount", 17}, {"artists", QJsonArray{QJsonObject{{"artistId", 7}, {"artistName", "Alice"}}, QJsonObject{{"artistId", 8}, {"artistName", "Bob"}}}}}}}}}})},
        });
        m_store->request(QStringLiteral("listen:week")); m_store->request(QStringLiteral("listenRank:month"));
        QVERIFY(waitUntil([&] { return dataSlot("listenRealtime").value("type") == "week" && dataSlot("listenRank").value("type") == "month"; }));
        const QVariantMap rt = dataSlot("listenRealtime"), rank = dataSlot("listenRank"), song = rank.value("items").toList().first().toMap();
        QCOMPARE(rt.keys(), (QStringList{"endTime", "listenTimeDistribution", "startTime", "type", "userNickName", "weekFriends", "weekToday"}));
        QVERIFY(rt.value("startTime").toDouble() == 1750000000000.0 && rt.value("endTime").toDouble() == 1750604800000.0
                && rt.value("userNickName") == "Listener" && rt.value("listenTimeDistribution").toJsonObject() == dist
                && rt.value("weekFriends").toJsonObject() == friends && rt.value("weekToday").toJsonObject() == today);
        QCOMPARE(rank.keys(), (QStringList{"endTime", "items", "songCount", "startTime", "type"}));
        QCOMPARE(song.keys(), (QStringList{"album", "artists", "cover", "id", "name", "playCount"}));
        QVERIFY(rank.value("songCount").toDouble() == 1.0 && song.value("id").toDouble() == 42.0 && song.value("name") == "First"
                && song.value("album") == "album" && song.value("cover") == "http://p1.music.126.net/cover.jpg?param=120y120" && song.value("playCount").toDouble() == 17.0
                && song.value("artists").toList() == (QVariantList{QVariantMap{{"id", 7.0}, {"name", QStringLiteral("Alice")}}, QVariantMap{{"id", 8.0}, {"name", QStringLiteral("Bob")}}}));
    }

    void friendsListeningMapsPresence()
    {
        const QJsonObject userInfo{{"userId", 42}, {"nickname", "Friend"}, {"avatarUrl", "http://p1/a.jpg"}, {"avatarDetail", QJsonObject{{"identityIconUrl", "http://p1/id.png"}}},
                                   {"signature", "hi"}, {"mutual", true}, {"followed", true}, {"vipType", 11}, {"vipRights", QJsonObject{{"associator", QJsonObject{{"rights", true}}}}}};
        serveRoutes({{"/api/listen/together/mutual/follows/get/v2", json({{"code", 200}, {"data", QJsonObject{
            {"mutualFollowLists", QJsonArray{QJsonObject{{"userInfo", userInfo}, {"pendant", QJsonObject{{"image", "http://p1/p.png"}}}, {"lastListen", true}, {"listenStatus", 1}, {"lastTime", 1234}, {"online", true}, {"inRoom", false}, {"description", "在线"}}}},
            {"streakGlobalSwitch", 1}, {"streakUserSwitch", 1}, {"matchButtonText", "匹配"}}}})}});
        m_store->request(QStringLiteral("friendsListening")); QVERIFY(waitUntil([&] { return dataSlot("friendsListening").value("items").toList().size() == 1; }));
        const QVariantMap page = dataSlot("friendsListening"), f = page.value("items").toList().first().toMap();
        QVERIFY(page.value("matchButtonText") == "匹配" && f.value("userId").toDouble() == 42.0 && f.value("name") == "Friend"
                && f.value("avatarPendant") == "http://p1/p.png" && f.value("identityIcon") == "http://p1/id.png"
                && f.value("vipLevel") == "vip" && f.value("online").toBool() && f.value("lastListen").toBool() && f.value("lastTime").toDouble() == 1234.0 && f.value("description") == "在线");
    }

    void listenRankLatestTabWins()
    {
        FakeApi::Responder weekRespond; bool captured = false;
        servePath("/api/content/activity/listen/data/song/play/rank", [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.urlQuery().queryItemValue("type") == "week") { captured = true; weekRespond = r; return; }
            r(200, R"({"code":200,"data":{"startTime":2,"endTime":3,"songCount":1,"songItems":[{"songId":2,"songName":"Month"}]}})");
        });
        m_store->request(QStringLiteral("listenRank:week")); QVERIFY(waitUntil([&] { return captured; }));
        m_store->request(QStringLiteral("listenRank:month")); QVERIFY(waitUntil([&] { return dataSlot("listenRank").value("type") == "month"; }));
        weekRespond(200, R"({"code":200,"data":{"startTime":1,"endTime":2,"songCount":1,"songItems":[{"songId":1,"songName":"Week"}]}})"); QTest::qWait(100);
        QVERIFY(dataSlot("listenRank").value("type") == "month" && dataSlot("listenRank").value("items").toList().first().toMap().value("name") == "Month");
    }

    void malformedListenStatsReportUserFacingFailures()
    {
        serveRoutes({{"/api/content/activity/listen/data/total", "{\"code\":200,\"data\":{}}"},
                     {"/api/content/activity/listen/data/realtime/report", "{\"code\":200,\"data\":{\"startTime\":\"yesterday\"}}"},
                     {"/api/content/activity/listen/data/song/play/rank", "{\"code\":200,\"data\":{\"songItems\":\"nope\"}}"}});
        QSignalSpy failed(m_store, &Store::requestFailed);
        for (const char *k : {"listen:total", "listen:month", "listenRank:month"}) m_store->request(QString::fromLatin1(k));
        QVERIFY(waitUntil([&] { return failed.count() == 3; }));
        QHash<QString, QString> msgs; for (const QList<QVariant> &sig : failed) msgs.insert(sig.at(0).toString(), sig.at(1).toString());
        QVERIFY(msgs.value("listen:total") == "暂时取不到听歌统计" && msgs.value("listen:month") == "暂时取不到听歌统计" && msgs.value("listenRank:month") == "暂时取不到播放排行"
                && m_store->data().value("listenTotal").isNull() && m_store->data().value("listenRealtime").isNull() && m_store->data().value("listenRank").isNull());
    }

    void reopenMvFetchesSignedUrlAgain()
    {
        int details = 0, urls = 0;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/weapi/v1/mv/detail") {
                ++details; r(200, json({{"code", 200}, {"subed", false}, {"data", QJsonObject{{"id", 7}, {"name", "MV"}, {"cover", "http://cover"}, {"artistName", "A"}, {"artistId", 9},
                    {"duration", 120000}, {"playCount", 1}, {"subCount", 2}, {"shareCount", 3}, {"commentCount", 4}, {"publishTime", "2020-01-01"}, {"desc", "d"}}}}));
            } else if (req.path == "/weapi/song/enhance/play/mv/url") {
                r(200, json({{"code", 200}, {"data", QJsonObject{{"code", 200}, {"url", QStringLiteral("http://media/%1").arg(++urls)}, {"r", 1080}, {"size", 100}, {"expi", 1}}}}));
            } else r(200, "{\"code\":200}");
        };
        const auto url = [this] { return dataSlot("mv").value("7").toMap().value("url").toString(); };
        const auto pending = [this] { return dataSlot("mv").value("7").toMap().value("urlPending").toBool(); };
        m_store->request(QStringLiteral("mv:7")); QVERIFY(waitUntil([&] { return url() == "http://media/1"; }) && !pending() && details == 1 && urls == 1);
        QTest::qWait(1100); m_store->request(QStringLiteral("mv:7"));
        QVERIFY(url().isEmpty() && pending() && waitUntil([&] { return url() == "http://media/2"; }) && !pending() && details == 1 && urls == 2);
    }

    void failedOnDemandRequestNotifies()
    {
        m_api->handler = [](const FakeApi::Request &, const FakeApi::Responder &r) { r(500, "{\"code\":500}"); };
        QSignalSpy failed(m_store, &Store::requestFailed); m_store->request(QStringLiteral("playlist:999"));
        QVERIFY(waitUntil([&] { return failed.count() == 1; }) && failed.first().at(0) == "playlist:999");
    }

    void commentRepliesFailureUsesFullKey()
    {
        serveRoutes({{"/weapi/resource/comment/floor/get", "{\"code\":500}"}}); QSignalSpy failed(m_store, &Store::requestFailed);
        m_store->request(QStringLiteral("commentReplies:9:500"));
        QVERIFY(waitUntil([&] { return failed.count() == 1; }) && failed.first().at(0) == "commentReplies:9:500");
    }

    void playlistWriteErrors_data()
    {
        QTest::addColumn<int>("status"); QTest::addColumn<QByteArray>("body"); QTest::addColumn<bool>("remove");
        QTest::addColumn<QString>("expectedMsg"); QTest::addColumn<bool>("expectExpired"); QTest::addColumn<bool>("expectOnline");
        QTest::newRow("301-expired") << 200 << QByteArray(R"({"code":301,"message":"需要登录"})") << false << "登录已过期，请重新登录" << true << true;
        QTest::newRow("ratelimit-460") << 200 << QByteArray(R"({"code":-460,"message":"请求过于频繁"})") << false << "操作太频繁，请稍后再试" << false << true;
        QTest::newRow("ratelimit-405") << 200 << QByteArray(R"({"code":405})") << false << "操作太频繁，请稍后再试" << false << true;
        QTest::newRow("offline-drop") << 0 << QByteArray() << false << "网络不可用，请稍后再试" << false << false;
        QTest::newRow("server-msg") << 200 << QByteArray(R"({"code":500,"message":"歌单名称重复"})") << false << "歌单名称重复" << false << true;
        QTest::newRow("fallback-msg") << 200 << QByteArray(R"({"code":500})") << true << "网易云没有接受这次操作" << false << true;
    }

    void playlistWriteErrors()
    {
        QFETCH(int, status); QFETCH(QByteArray, body); QFETCH(bool, remove);
        QFETCH(QString, expectedMsg); QFETCH(bool, expectExpired); QFETCH(bool, expectOnline);
        m_api->handler = [=](const FakeApi::Request &req, const FakeApi::Responder &r) {
            const bool write = req.path == "/weapi/playlist/create" || req.path == "/weapi/playlist/remove";
            r(write ? status : 200, write ? body : QByteArray("{\"code\":200}"));
        };
        QSignalSpy failed(m_store, &Store::playlistActionFailed); QVERIFY(!m_store->sessionExpired());
        if (remove) m_store->deletePlaylist(42); else m_store->createPlaylist(QStringLiteral("travel"));
        QVERIFY(waitUntil([&] { return failed.count() == 1; }) && failed.first().at(1) == expectedMsg
                && m_store->sessionExpired() == expectExpired && m_store->online() == expectOnline);
    }

    void largePlaylistPublishedInRequestedOrderBeforeSettled()
    {
        QJsonArray tracks, ids;
        for (int i = 1; i <= 1000; ++i) {
            tracks.append(trackJson(i));
            ids.append(QJsonObject{{"id", 1001 - i}});
        }
        serveRoutes({{"/api/v6/playlist/detail", json({{"code", 200}, {"playlist", playlistJson(602, "P", tracks, ids)}})}});
        QSignalSpy settled(m_store, &Store::settled);
        m_store->request(QStringLiteral("playlist:602"));
        QVERIFY(settled.wait());
        const QVariantList ordered = playlistDetail("602").value("tracks").toList();
        QCOMPARE(ordered.size(), 1000);
        for (int i = 0; i < ordered.size(); ++i) QCOMPARE(ordered.at(i).toMap().value("id").toInt(), 1000 - i);
    }

    void playlistTracksUseParallelPrivileges()
    {
        serveRoutes({
            {"/api/v6/playlist/detail", json({{"code", 200}, {"playlist", playlistJson(601, QStringLiteral("P"),
                {QJsonObject{{"id", 7}, {"name", "a"}, {"fee", 1}}}, {QJsonObject{{"id", 7}}, QJsonObject{{"id", 8}}})},
                {"privileges", QJsonArray{QJsonObject{{"id", 7}, {"fee", 1}, {"pl", 320000}, {"st", 0}}}}})},
            {"/api/v3/song/detail", json({{"code", 200}, {"songs", QJsonArray{QJsonObject{{"id", 8}, {"name", "b"}, {"fee", 1}}}},
                {"privileges", QJsonArray{QJsonObject{{"id", 8}, {"fee", 1}, {"pl", 0}, {"st", 0}}}}})},
        });
        m_store->request(QStringLiteral("playlist:601")); QVERIFY(waitUntil([&] { return playlistDetail("601").value("tracks").toList().size() == 2; }));
        const QVariantList tracks = playlistDetail("601").value("tracks").toList();
        QVERIFY(tracks.at(0).toMap().value("playable").toBool() && !tracks.at(1).toMap().value("playable").toBool() && tracks.at(1).toMap().value("blockedBy") == "vip");
    }

    void lyricsNewIsCachedForever()
    {
        int reqs = 0;
        servePath("/api/song/lyric/v1", [&](const FakeApi::Request &, const FakeApi::Responder &r) { ++reqs; r(200, R"({"code":200,"lrc":{"lyric":"[00:01.00]hello"}})"); });
        m_store->request(QStringLiteral("lyricsNew:8")); QVERIFY(waitUntil([&] { return dataSlot("lyricsNew").value("songId").toDouble() == 8; }));
        m_store->request(QStringLiteral("lyricsNew:8")); QTest::qWait(150); QCOMPARE(reqs, 1);
    }

    void lyricsNewParsesWordTimings()
    {
        bool fail = false;
        servePath("/api/song/lyric/v1", [&fail](const FakeApi::Request &, const FakeApi::Responder &r) {
            if (fail) return r(500, R"({"code":500})");
            r(200, json({{"code", 200}, {"lrc", QJsonObject{{"lyric", "[00:01.00]hello"}}}, {"tlyric", QJsonObject{{"lyric", "[00:01.00]LRC 的译文"}}},
                {"ytlrc", QJsonObject{{"lyric", "[00:01.00]你好"}}}, {"yrc", QJsonObject{{"lyric", "{\"t\":0,\"c\":[{\"tx\":\"作词: \"}]}\n[1000,1200](1000,200,0)Hel(1200,300,0)lo (1500,700,0)world\n"}}}}));
        });
        m_store->request(QStringLiteral("lyricsNew:5")); QVERIFY(waitUntil([&] { return dataSlot("lyricsNew").value("lines").toList().size() == 1; }));
        const QVariantMap lyrics = dataSlot("lyricsNew"), line = lyrics.value("lines").toList().first().toMap(); const QVariantList words = line.value("words").toList();
        QVERIFY(lyrics.value("songId").toDouble() == 5.0 && !lyrics.contains("yrc") && line.value("t").toDouble() == 1.0 && line.value("text") == "Hello world"
                && line.value("tr") == "你好" && words.size() == 3 && words.at(1).toMap().value("t").toDouble() == 1.2 && words.at(1).toMap().value("d").toDouble() == 0.3 && words.at(2).toMap().value("text") == "world");
        fail = true; QSignalSpy failed(m_store, &Store::requestFailed); m_store->request(QStringLiteral("lyricsNew:6"));
        QVERIFY(waitUntil([&] { return failed.count() == 1; }) && failed.first().at(0) == "lyricsNew:6");
    }

    void offlineCacheServesPlaylistAlbumArtist()
    {
        serveRoutes({
            {"/api/v6/playlist/detail", json({{"code", 200}, {"playlist", playlistJson(601, QStringLiteral("P"), {trackJson(7)})}})},
            {"/api/v1/album/123", json({{"code", 200}, {"album", QJsonObject{{"id", 123}, {"name", "A"}, {"artists", QJsonArray{QJsonObject{{"id", 9}, {"name", "X"}}}}}}, {"songs", QJsonArray{trackJson(8, QStringLiteral("b"))}}})},
            {"/api/v1/artist/321", json({{"code", 200}, {"artist", QJsonObject{{"id", 321}, {"name", "Ar"}, {"musicSize", 1}}}, {"hotSongs", QJsonArray{trackJson(9, QStringLiteral("h"))}}})},
            {"/api/artist/albums/321", R"({"code":200,"hotAlbums":[]})"},
        });
        const auto cachedValues = [this] {
            return playlistDetail("601").value("name") == "P" && dataSlot("album").value("123").toMap().value("name") == "A" && dataSlot("artist").value("321").toMap().value("name") == "Ar";
        };
        m_store->request(QStringLiteral("playlist:601")); m_store->request(QStringLiteral("album:123")); m_store->request(QStringLiteral("artist:321"));
        QVERIFY(waitUntil(cachedValues));
        const QString cachePath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/queries.db";
        const auto ageCache = [&cachePath](qint64 seconds) {
            bool ok = false;
            { QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("store-test-age")); db.setDatabaseName(cachePath);
              if (db.open()) { QSqlQuery query(db); query.prepare(QStringLiteral("UPDATE entries SET fetched_at = ?")); query.addBindValue(QDateTime::currentSecsSinceEpoch() - seconds); ok = query.exec(); } }
            QSqlDatabase::removeDatabase(QStringLiteral("store-test-age")); return ok;
        };
        const quint16 port = m_api->serverPort();
        const auto dropStore = [this] { delete m_store; m_store = nullptr; delete m_client; m_client = nullptr; };
        const auto reopen = [this, port] {
            m_client = new NcmClient(nullptr, false); m_client->setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(port));
            m_client->adoptCookies(QJsonDocument(QJsonArray{QJsonObject{{"MUSIC_U", "test"}, {"__csrf", "csrf"}}})); m_store = new Store(m_client);
        };
        m_api->requests.clear(); m_api->handler = [](const FakeApi::Request &, const FakeApi::Responder &r) { r(0, {}); };
        dropStore(); QVERIFY(ageCache(5 * 60)); reopen();
        {
            QSignalSpy failed(m_store, &Store::requestFailed);
            for (const char *k : {"playlist:601", "album:123", "artist:321"}) m_store->request(QString::fromLatin1(k));
            QVERIFY(cachedValues()); QTest::qWait(100); QVERIFY(m_api->requests.isEmpty() && failed.isEmpty());
        }
        dropStore(); QVERIFY(ageCache(31 * 24 * 60 * 60)); m_api->close(); reopen();
        QSignalSpy failed(m_store, &Store::requestFailed);
        for (const char *k : {"playlist:601", "album:123", "artist:321"}) m_store->request(QString::fromLatin1(k));
        QVERIFY(cachedValues() && waitUntil([&] { return failed.count() == 3; }, 15000) && cachedValues());
    }

    void wikiCombinesBlocksCreatorsAndChorus()
    {
        const QJsonArray songBlocks{
            QJsonObject{{"blockCode", "wikiSubBlockSongInfoVo"}, {"blockInfo", QJsonObject{{"desc", "一首动画片头曲。"}}}},
            QJsonObject{{"blockCode", "wikiSubBlockBaseInfoVo"}, {"blockInfo", QJsonObject{{"wikiSubElementVos", QJsonArray{
                QJsonObject{{"title", "语种"}, {"content", "日语"}}, QJsonObject{{"title", "曲风"}, {"wikiSubMetaVos", QJsonArray{QJsonObject{{"text", "原声带"}}, QJsonObject{{"text", "动画"}}}}}}}}}},
            QJsonObject{{"blockCode", "wikiSubBlockMvInfoVo"}, {"blockInfo", QJsonObject{{"wikiSubElementVos", QJsonArray{
                QJsonObject{{"title", "ALIVE"}, {"artists", "ClariS"}, {"imgUrl", "http://mv"}, {"duration", 221000}, {"publishTime", "2022-08-03"}, {"playNum", 2750}, {"jumpUrl", "orpheus://mv/22621587"}}}}}}},
            QJsonObject{{"blockCode", "wikiSubBlockSongCommentVo"}, {"blockInfo", QJsonObject{{"wikiSubElementVos", QJsonArray{
                QJsonObject{{"content", "好听"}, {"commenter", "某人"}, {"likes", 7}, {"typeName", "精选乐评"}}}}}}},
        };
        const QJsonObject songDetail{{"songName", "ALIVE"}, {"albumName", "ALIVE"}, {"artistName", "ClariS"}, {"coverImage", "http://cover"}, {"blocks", songBlocks}};
        const QJsonObject memoryRn{{"moduleTitle", "回忆坐标"}, {"firstListen", QJsonObject{{"period", "深夜"}, {"season", "仲夏"}, {"time", "01:25"}, {"timestamp", 1657387559000.0}}}, {"totalPlay", QJsonObject{{"playCount", 1887}, {"text", "听到天荒地老"}}}};
        const QByteArray wikiJson = json({{"code", 200}, {"data", QJsonObject{{"blocks", QJsonArray{QJsonObject{{"rnData", memoryRn}}, QJsonObject{{"rnData", songDetail}}}}}}});
        const QByteArray creatorsJson = json({{"code", 200}, {"data", QJsonObject{{"songCreatorsRoleVos", QJsonArray{QJsonObject{{"roleName", "作词"}, {"creatorMetaVOS", QJsonArray{QJsonObject{{"artistId", 42}, {"artistName", "重永亮介"}, {"artistPic", "http://creator"}, {"isSub", false}}}}}}}}}});
        bool wikiP = false, creatorsP = false, chorusP = false;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/link/page/parent/relation/construct/info") { wikiP = req.headers.contains("MUSIC_U=test"); r(200, wikiJson); }
            else if (req.path == "/api/song/creators") { creatorsP = req.headers.contains("MUSIC_U=test"); r(200, creatorsJson); }
            else if (req.path == "/api/song/chorus") { chorusP = req.headers.contains("MUSIC_U=test"); r(200, R"({"code":200,"chorus":[{"id":9,"startTime":42402,"endTime":80866}]})"); }
            else r(200, "{\"code\":200}");
        };
        m_store->request(QStringLiteral("wiki:9"));
        QVERIFY(waitUntil([&] { const auto w = dataSlot("wiki").value("9").toMap(); return w.value("songId").toDouble() == 9 && w.value("loaded").toBool(); }));
        const QVariantMap w = dataSlot("wiki").value("9").toMap();
        QVERIFY(w.value("songName") == "ALIVE" && w.value("description") == "一首动画片头曲。" && w.value("basic").toList().size() == 2
                && w.value("creators").toList().size() == 1 && w.value("mvs").toList().at(0).toMap().value("id").toDouble() == 22621587.0
                && w.value("reviews").toList().at(0).toMap().value("content") == "好听" && w.value("memory").toMap().value("period") == "深夜"
                && w.value("chorus").toMap().value("start").toDouble() == 42.402 && !w.value("empty").toBool() && wikiP && creatorsP && chorusP);
    }

    void searchSuggestLatestWinsAndStaysOffDisk()
    {
        QHash<QString, FakeApi::Responder> pending; int reqs = 0;
        servePath("/api/search/suggest/web", [&](const FakeApi::Request &req, const FakeApi::Responder &r) { ++reqs; pending.insert(req.form().queryItemValue("s", QUrl::FullyDecoded), r); });
        const auto reply = [&](int id) {
            return json({{"code", 200}, {"result", QJsonObject{{"order", QJsonArray{"songs", "artists", "albums", "playlists"}},
                {"songs", QJsonArray{QJsonObject{{"id", id}, {"name", "歌"}, {"artists", QJsonArray{QJsonObject{{"id", 11}, {"name", "歌手"}}}}, {"album", QJsonObject{{"id", 12}, {"name", "专辑"}}}}}},
                {"artists", QJsonArray{QJsonObject{{"id", 21}, {"name", "艺人"}, {"picUrl", "http://cover/artist.jpg"}}}},
                {"albums", QJsonArray{QJsonObject{{"id", 31}, {"name", "碟"}, {"artist", QJsonObject{{"id", 21}, {"name", "艺人"}}}}}},
                {"playlists", QJsonArray{QJsonObject{{"id", 41}, {"name", "单"}, {"coverImgUrl", "http://cover/playlist.jpg"}, {"trackCount", 7}}}}}}});
        };
        m_store->request(QStringLiteral("searchSuggest:first")); QVERIFY(waitUntil([&] { return pending.contains("first"); }));
        m_store->request(QStringLiteral("searchSuggest:second")); QVERIFY(waitUntil([&] { return pending.contains("second"); }));
        pending.value("second")(200, reply(2)); QVERIFY(waitUntil([&] { return dataSlot("searchSuggest").value("query") == "second"; }));
        pending.value("first")(200, reply(1)); QTest::qWait(150);
        const QVariantMap suggest = dataSlot("searchSuggest"), song = suggest.value("songs").toList().first().toMap();
        QVERIFY(suggest.value("query") == "second" && suggest.value("order").toList().size() == 4 && song.value("id").toDouble() == 2.0
                && song.value("artist") == "歌手" && song.value("album") == "专辑"
                && suggest.value("artists").toList().first().toMap().value("cover") == "http://cover/artist.jpg"
                && suggest.value("albums").toList().first().toMap().value("artistId").toDouble() == 21.0
                && suggest.value("playlists").toList().first().toMap().value("count").toDouble() == 7.0);
        const int before = reqs; m_store->request(QStringLiteral("searchSuggest:   ")); m_store->request(QStringLiteral("searchSuggest:"));
        QTest::qWait(100); QCOMPARE(reqs, before);
        m_store->request(QStringLiteral("searchSuggest:colon:query")); QVERIFY(waitUntil([&] { return pending.contains("colon:query"); }));
        pending.value("colon:query")(200, reply(9)); QVERIFY(waitUntil([&] { return dataSlot("searchSuggest").value("query") == "colon:query"; }));
        const int beforeReopen = reqs; delete m_store; m_store = new Store(m_client);
        m_store->request(QStringLiteral("searchSuggest:second")); QVERIFY(waitUntil([&] { return reqs == beforeReopen + 1 && pending.contains("second"); }));
        pending.value("second")(200, reply(5)); QVERIFY(waitUntil([&] { return dataSlot("searchSuggest").value("songs").toList().value(0).toMap().value("id").toDouble() == 5.0; }));
    }

    void discoverNewSongsUseQueueTrackShape()
    {
        serveRoutes({{"/api/personalized/newsong", json({{"code", 200}, {"result", QJsonArray{QJsonObject{{"id", 1}, {"picUrl", "http://cover/fallback.jpg"},
            {"song", QJsonObject{{"id", 101}, {"name", "新歌"}, {"duration", 210500}, {"fee", 1}, {"alia", QJsonArray{"别名"}}, {"sq", true}, {"mv", 77},
                {"artists", QJsonArray{QJsonObject{{"id", 3}, {"name", "歌手"}}, QJsonObject{{"id", 4}, {"name", "合作"}}}},
                {"album", QJsonObject{{"id", 5}, {"name", "专辑"}, {"picUrl", "http://cover/new.jpg"}}}}}}}}})}});
        m_store->request(QStringLiteral("discover:newSongs")); QVERIFY(waitUntil([&] { return m_store->data().value("newSongs").toList().size() == 1; }));
        const QVariantMap t = m_store->data().value("newSongs").toList().first().toMap();
        QVERIFY(t.value("id").toDouble() == 101.0 && t.value("artist") == "歌手 / 合作" && t.value("artistId").toDouble() == 3.0
                && t.value("artists").toList().at(1).toMap().value("id").toDouble() == 4.0 && t.value("albumId").toDouble() == 5.0
                && t.value("album") == "专辑" && t.value("dur").toDouble() == 210.0 && t.value("cover") == "http://cover/new.jpg"
                && t.value("alias") == "别名" && t.value("quality") == "lossless" && t.value("mv").toDouble() == 77.0
                && !t.value("playable").toBool() && t.value("blockedBy") == "vip" && t.contains("reason"));
    }

    void discoverNewAlbumsTagsAndMvs()
    {
        serveRoutes({
            {"/api/album/new", json({{"code", 200}, {"total", 100}, {"albums", QJsonArray{QJsonObject{{"id", 2}, {"name", "新碟"}, {"picUrl", "http://cover/album.jpg"},
                {"publishTime", 1700000000000.0}, {"artist", QJsonObject{{"id", 8}, {"name", "主歌手"}}}, {"size", 10}}}}})},
            {"/api/playlist/highquality/tags", R"({"code":200,"tags":[{"id":1,"name":"华语","type":0,"category":0,"hot":true}]})"},
            {"/api/personalized/mv", json({{"code", 200}, {"result", QJsonArray{QJsonObject{{"id", 55}, {"type", 1}, {"name", "MV"}, {"copywriter", "推荐语"},
                {"picUrl", "http://cover/mv.jpg"}, {"duration", 214000}, {"playCount", 99}, {"artistId", 8}, {"artistName", "主歌手"}}}}})},
        });
        m_store->request(QStringLiteral("discover:newAlbums")); m_store->request(QStringLiteral("discover:highqualityTags")); m_store->request(QStringLiteral("discover:mvs"));
        QVERIFY(waitUntil([&] { return m_store->data().value("newAlbums").toList().size() == 1 && m_store->data().value("highqualityTags").toList().size() == 1 && m_store->data().value("recommendedMvs").toList().size() == 1; }));
        const QVariantMap album = m_store->data().value("newAlbums").toList().first().toMap(), tag = m_store->data().value("highqualityTags").toList().first().toMap(), mv = m_store->data().value("recommendedMvs").toList().first().toMap();
        QVERIFY(album.value("id").toDouble() == 2.0 && album.value("artist") == "主歌手" && album.value("artistId").toDouble() == 8.0
                && album.value("publishTime").toDouble() == 1700000000000.0 && album.value("size").toDouble() == 10.0 && tag.value("name") == "华语" && tag.value("hot").toBool()
                && mv.value("id").toDouble() == 55.0 && mv.value("artist") == "主歌手" && mv.value("artistId").toDouble() == 8.0
                && mv.value("duration").toDouble() == 214.0 && mv.value("playCount").toDouble() == 99.0 && mv.value("reason") == "推荐语" && mv.value("cover") == "http://cover/mv.jpg");
    }

    void highqualityPagingKeepsFirstPageToken()
    {
        QHash<QString, FakeApi::Responder> pending; QStringList cats;
        servePath("/api/playlist/highquality/list", [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            const QString cat = req.form().queryItemValue("cat"); pending.insert(cat + u':' + req.form().queryItemValue("lasttime"), r); cats.append(cat);
        });
        const auto page = [&](int id, double next) {
            return json({{"code", 200}, {"more", true}, {"lasttime", next}, {"playlists", QJsonArray{QJsonObject{{"id", id}, {"name", "精品"},
                {"coverImgUrl", "http://cover/hq.jpg"}, {"description", "简介"}, {"trackCount", 12}, {"playCount", 34}, {"creator", QJsonObject{{"userId", 9}, {"nickname", "歌单主"}}}}}}});
        };
        m_store->request(QStringLiteral("discover:highquality:全部")); QVERIFY(waitUntil([&] { return pending.contains("全部:0"); }));
        pending.value("全部:0")(200, page(5, 777)); QVERIFY(waitUntil([&] { return dataSlot("highquality").value("next").toDouble() == 777.0; }));
        m_store->request(QStringLiteral("discover:highquality:全部:777")); QVERIFY(waitUntil([&] { return pending.contains("全部:777"); }));
        pending.value("全部:777")(200, page(6, 888)); QVERIFY(waitUntil([&] { return dataSlot("highquality").value("next").toDouble() == 888.0; }));
        const QVariantMap paged = dataSlot("highquality"), second = paged.value("items").toList().at(1).toMap();
        QVERIFY(paged.value("cat") == "全部" && paged.value("more").toBool() && paged.value("items").toList().size() == 2
                && paged.value("items").toList().at(0).toMap().value("id").toDouble() == 5.0 && second.value("id").toDouble() == 6.0
                && second.value("count").toDouble() == 12.0 && second.value("plays").toDouble() == 34.0 && second.value("creator") == "歌单主");
        m_store->request(QStringLiteral("discover:highquality:全部:777")); QTest::qWait(150); QCOMPARE(dataSlot("highquality").value("items").toList().size(), 2);
        m_store->request(QStringLiteral("discover:highquality:华语")); QVERIFY(waitUntil([&] { return pending.contains("华语:0"); }));
        pending.value("华语:0")(200, page(7, 1000)); QVERIFY(waitUntil([&] { return dataSlot("highquality").value("cat") == "华语"; }));
        const QVariantMap switched = dataSlot("highquality");
        QVERIFY(switched.value("next").toDouble() == 1000.0 && switched.value("items").toList().size() == 1
                && switched.value("items").toList().first().toMap().value("id").toDouble() == 7.0 && cats == (QStringList{"全部", "全部", "华语"}));
    }

    void radioDetailThenProgramPagingReusesDetail()
    {
        int details = 0; QHash<QString, FakeApi::Responder> pending; QStringList asc;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/djradio/v2/get") { ++details; r(200, json({{"code", 200}, {"data", radioObject()}})); }
            else if (req.path == "/api/dj/program/byradio") { pending.insert(req.form().queryItemValue("offset"), r); asc.append(req.form().queryItemValue("asc")); }
            else r(200, R"({"code":200})");
        };
        const auto page = [](int id) { return json({{"code", 200}, {"count", 2}, {"more", true}, {"programs", QJsonArray{programObject(id), programObject(0)}}}); };
        m_store->request(QStringLiteral("radio:7")); QVERIFY(waitUntil([&] { return pending.contains("0"); }));
        pending.value("0")(200, page(55));
        QVERIFY(waitUntil([&] { return dataSlot("radio").value("id").toDouble() == 7.0 && dataSlot("radio").value("programs").toList().size() == 1; }));
        const QVariantMap radio = dataSlot("radio"), prog = radio.value("programs").toList().first().toMap();
        QVERIFY(radio.value("name") == "电台" && radio.value("more").toBool() && radio.value("dj").toMap().value("id").toDouble() == 99.0
                && radio.value("dj").toMap().value("avatar") == "http://cover/dj.jpg" && radio.value("next").toInt() == 2
                && prog.value("id").toDouble() == 55.0 && prog.value("name") == "节目" && prog.value("artist") == "主播"
                && prog.value("album") == "电台" && prog.value("albumId").toDouble() == 0.0 && prog.value("artistId").toDouble() == 0.0
                && prog.value("artists").toList().first().toMap().value("name") == "主播" && prog.value("dur").toDouble() == 65.0
                && prog.value("cover") == "http://cover/program.jpg" && prog.value("programId").toDouble() == 66.0 && prog.value("radioId").toDouble() == 7.0
                && prog.value("serial").toDouble() == 31.0 && prog.value("createTime").toDouble() == 1700000000000.0 && prog.value("description") == "节目简介");
        m_store->request(QStringLiteral("radio:7:2")); QVERIFY(waitUntil([&] { return pending.contains("2"); }) && details == 1);
        pending.value("2")(200, page(56)); QVERIFY(waitUntil([&] { return dataSlot("radio").value("next").toInt() == 4; }));
        const QVariantMap paged = dataSlot("radio"); const QVariantList programs = paged.value("programs").toList();
        QVERIFY(paged.value("id").toDouble() == 7.0 && programs.size() == 2 && programs.at(0).toMap().value("id").toDouble() == 55.0
                && programs.at(1).toMap().value("id").toDouble() == 56.0 && details == 1 && asc == (QStringList{"false", "false"}));
    }

    void discoverRecommendedProgramsFillProgramShape()
    {
        serveRoutes({{"/api/personalized/djprogram", json({{"code", 200}, {"result", QJsonArray{QJsonObject{{"id", 66}, {"program", programObject(55)}}}}})}});
        m_store->request(QStringLiteral("discover:programs")); QVERIFY(waitUntil([&] { return m_store->data().value("recommendedPrograms").toList().size() == 1; }));
        const QVariantMap p = m_store->data().value("recommendedPrograms").toList().first().toMap();
        QVERIFY(p.value("id").toDouble() == 55.0 && p.value("name") == "节目" && p.value("artist") == "主播"
                && p.value("album") == "电台" && p.value("dur").toDouble() == 65.0 && p.value("programId").toDouble() == 66.0 && p.value("radioId").toDouble() == 7.0);
    }

    void userEventsPagesAndMapsResource()
    {
        int calls = 0;
        servePath("/api/event/get/900042", [&](const FakeApi::Request &, const FakeApi::Responder &r) {
            const bool second = ++calls > 1;
            const QJsonObject ev{{"id", second ? 900010 : 900009}, {"actName", second ? "分享歌单 B" : "分享歌单"}, {"eventTime", second ? 1700000001000.0 : 1700000000000.0},
                {"user", QJsonObject{{"userId", second ? 900102 : 900101}, {"nickname", second ? "B" : "A"}, {"avatarUrl", second ? "http://avatar-b" : "http://avatar-a"}}},
                {"info", QJsonObject{{"title", second ? "标题 B" : "标题"}, {"description", second ? "正文 B" : "正文"}, {"likedCount", second ? 8 : 7}, {"commentCount", 2}, {"shareCount", 1},
                    {"commentThread", QJsonObject{{"id", "A_EV_2_1"}, {"resourceType", 2}, {"resourceInfo", QJsonObject{{"id", second ? 900142 : 900141}, {"name", second ? "第二页歌单" : "分享歌单"}, {"imgUrl", "http://event-cover"}, {"eventType", 13}}}}}}}};
            r(200, json({{"code", 200}, {"more", !second}, {"lasttime", second ? 1700000002000.0 : 1700000001000.0}, {"events", QJsonArray{ev}}}));
        });
        m_store->request(QStringLiteral("userEvents:900042")); QVERIFY(waitUntil([&] { return dataSlot("userEvents").value("items").toList().size() == 1; }));
        const QVariantMap first = dataSlot("userEvents"), item = first.value("items").toList().first().toMap(), res = item.value("resource").toMap();
        QVERIFY(first.value("userId").toDouble() == 900042.0 && first.value("next").toDouble() == 1700000001000.0 && first.value("more").toBool()
                && item.value("id").toDouble() == 900009.0 && item.value("action") == "分享歌单" && item.value("text") == "正文"
                && item.value("time").toDouble() == 1700000000000.0 && item.value("likes").toDouble() == 7.0 && item.value("comments").toDouble() == 2.0 && item.value("shares").toDouble() == 1.0
                && item.value("user").toMap().value("id").toDouble() == 900101.0 && item.value("user").toMap().value("avatar") == "http://avatar-a"
                && res.value("kind") == "playlist" && res.value("id").toDouble() == 900141.0 && res.value("name") == "分享歌单" && res.value("cover") == "http://event-cover");
        m_store->request(QStringLiteral("userEvents:900042:1700000001000")); QVERIFY(waitUntil([&] { return dataSlot("userEvents").value("items").toList().size() == 2; }));
        const QVariantMap second = dataSlot("userEvents");
        QVERIFY(second.value("next").toDouble() == 1700000002000.0 && !second.value("more").toBool() && second.value("items").toList().at(0).toMap().value("id").toDouble() == 900009.0);
    }

    void userEventsPrivacyIsInlineRestriction()
    {
        serveRoutes({{"/api/event/get/900042", "{\"code\":-460,\"message\":\"用户隐私无权限查看\"}"}});
        QSignalSpy restricted(m_store, &Store::requestRestricted), failed(m_store, &Store::requestFailed);
        m_store->request(QStringLiteral("userEvents:900042"));
        QVERIFY(waitUntil([&] { return restricted.count() == 1; }) && failed.isEmpty() && restricted.first().at(0) == "userEvents:900042");
        const QVariantMap slot = dataSlot("userEvents");
        QVERIFY(slot.value("userId").toDouble() == 900042.0 && slot.value("restricted").toBool() && slot.value("message") == "用户隐私无权限查看" && slot.value("items").toList().isEmpty());
    }

    void accountBoundRequestsNeedLogin()
    {
        m_client->clearAuthCookies(); m_api->requests.clear();
        QSignalSpy failed(m_store, &Store::requestFailed), restricted(m_store, &Store::requestRestricted);
        for (const char *k : {"userEvents:900042", "userEvents:900042:1700000001000", "library:artists", "library:albums", "library:mvs", "notify:notices", "notify:comments", "notify:forwards"})
            m_store->request(QString::fromLatin1(k));
        QTest::qWait(150); QVERIFY(m_api->requests.isEmpty() && failed.isEmpty() && restricted.isEmpty());
        m_store->request(QStringLiteral("dynamicCover:900009"));
        const QVariantMap cover = dataSlot("dynamicCover");
        QVERIFY(m_api->requests.isEmpty() && failed.isEmpty() && cover.value("songId").toDouble() == 900009.0
                && cover.value("url").toString().isEmpty() && cover.value("width").toDouble() == 0.0 && cover.value("height").toDouble() == 0.0);
    }

    void libraryPagesAndUnsubscribeRemoval()
    {
        int artistReqs = 0, albumReqs = 0;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/weapi/artist/sublist") {
                QJsonArray data;
                if (++artistReqs == 1) data.append(QJsonObject{{"id", 900101}, {"name", "歌手"}, {"picUrl", "http://artist"}, {"alias", QJsonArray{"Alias"}}, {"albumSize", 9}, {"mvSize", 3}});
                else if (artistReqs == 2) data.append(QJsonObject{{"id", 900102}, {"name", "第二页歌手"}});
                r(200, json({{"code", 200}, {"count", artistReqs >= 3 ? 0 : 2}, {"hasMore", artistReqs == 1}, {"data", data}}));
            } else if (req.path == "/weapi/album/sublist") {
                QJsonArray data;
                if (++albumReqs == 1) data.append(QJsonObject{{"id", 900201}, {"name", "专辑"}, {"picUrl", "http://album"}, {"artists", QJsonArray{QJsonObject{{"id", 900101}, {"name", "歌手"}}}}, {"size", 4}});
                r(200, json({{"code", 200}, {"count", albumReqs >= 2 ? 0 : 1}, {"hasMore", false}, {"data", data}}));
            } else if (req.path == "/weapi/cloudvideo/allvideo/sublist") {
                r(200, json({{"code", 200}, {"count", 2}, {"hasMore", false}, {"data", QJsonArray{
                    QJsonObject{{"type", 0}, {"title", "MV"}, {"durationms", 265000}, {"creator", QJsonArray{QJsonObject{{"userName", "作者"}}}}, {"playTime", 782783}, {"coverUrl", "http://mv"}, {"vid", "5307442"}},
                    QJsonObject{{"type", 1}, {"title", "视频"}, {"durationms", 1000}, {"creator", QJsonArray{QJsonObject{{"userName", "用户"}}}}, {"playTime", 3}, {"coverUrl", "http://video"}, {"vid", "4E673ABCA5B939B889FDE4A2B148C2BD"}}}}}));
            } else r(200, R"({"code":200})");
        };
        m_store->request(QStringLiteral("library:artists")); QVERIFY(waitUntil([&] { return personalSlot("savedArtists").value("items").toList().size() == 1; }));
        const QVariantMap artists = personalSlot("savedArtists"), artist = artists.value("items").toList().first().toMap();
        QVERIFY(artists.value("next").toInt() == 1 && artists.value("more").toBool() && artists.value("count").toDouble() == 2.0
                && artist.value("id").toDouble() == 900101.0 && artist.value("alias") == "Alias" && artist.value("albums").toDouble() == 9.0
                && artist.value("mvs").toDouble() == 3.0 && artist.value("cover") == "http://artist");
        m_store->request(QStringLiteral("library:artists:1")); QVERIFY(waitUntil([&] { return personalSlot("savedArtists").value("items").toList().size() == 2; }) && personalSlot("savedArtists").value("next").toInt() == 2);
        m_store->request(QStringLiteral("library:albums")); QVERIFY(waitUntil([&] { return personalSlot("savedAlbums").value("items").toList().size() == 1; }));
        const QVariantMap album = personalSlot("savedAlbums").value("items").toList().first().toMap();
        QVERIFY(album.value("id").toDouble() == 900201.0 && album.value("name") == "专辑" && album.value("artist") == "歌手" && album.value("artistId").toDouble() == 900101.0 && album.value("size").toDouble() == 4.0);
        m_store->request(QStringLiteral("library:mvs")); QVERIFY(waitUntil([&] { return personalSlot("savedMvs").value("items").toList().size() == 2; }));
        const QVariantList mvs = personalSlot("savedMvs").value("items").toList();
        QVERIFY(mvs.at(0).toMap().value("kind") == "mv" && mvs.at(0).toMap().value("id").toDouble() == 5307442.0 && mvs.at(0).toMap().value("vid").toString().isEmpty()
                && mvs.at(0).toMap().value("duration").toDouble() == 265.0 && mvs.at(0).toMap().value("playCount").toDouble() == 782783.0
                && mvs.at(1).toMap().value("kind") == "video" && mvs.at(1).toMap().value("id").toDouble() == 0.0 && mvs.at(1).toMap().value("vid") == "4E673ABCA5B939B889FDE4A2B148C2BD");
        QSignalSpy artistChanged(m_store, &Store::artistChanged), albumChanged(m_store, &Store::albumChanged);
        m_store->setArtistSubscribed(900101, false); m_store->setAlbumSubscribed(900201, false);
        QVERIFY(waitUntil([&] { return artistChanged.count() == 1 && albumChanged.count() == 1; })
                && personalSlot("savedArtists").value("items").toList().size() == 1 && personalSlot("savedArtists").value("count").toDouble() == 1.0
                && personalSlot("savedAlbums").value("items").toList().isEmpty() && personalSlot("savedAlbums").value("count").toDouble() == 0.0);
        const int before = artistReqs; m_store->request(QStringLiteral("library:artists"));
        QVERIFY(waitUntil([&] { return artistReqs > before && personalSlot("savedArtists").value("items").toList().isEmpty(); }));
        m_store->setAlbumSubscribed(900201, true); QVERIFY(waitUntil([&] { return albumChanged.count() == 2; }) && m_store->personal().value("savedAlbums").isNull());
        m_store->logout(); for (const char *slot : {"savedArtists", "savedAlbums", "savedMvs"}) QVERIFY(m_store->personal().value(slot).isNull());
    }

    void notificationListsMapAndPage()
    {
        int noticeCalls = 0, forwardCalls = 0;
        const auto plNotice = [&](double id, double plId, const char *name, const char *cov, double time) {
            return QJsonObject{{"id", id}, {"userId", 900001}, {"time", time}, {"notice", enc({{"type", 2},
                {"user", QJsonObject{{"userId", 900001}, {"nickname", "收藏者"}, {"avatarUrl", "http://notice-avatar"}}},
                {"playlist", QJsonObject{{"id", plId}, {"name", name}, {"coverImgUrl", cov}}}})}};
        };
        const auto fwdRow = [&](double id, double uid, const char *nick, const char *avatar, const QJsonObject &inner, double time) {
            return QJsonObject{{"id", id}, {"userId", uid}, {"time", time}, {"type", 1}, {"json", enc({{"user", QJsonObject{{"userId", uid}, {"nickname", nick}, {"avatarUrl", avatar}}}, {"type", 13}, {"json", enc(inner)}})}};
        };
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/api/nuser/account/get") r(200, json(profileOk(900042, QStringLiteral("我"))));
            else if (req.path == "/weapi/msg/notices") {
                QJsonArray arr;
                if (++noticeCalls == 1)
                    arr = {QJsonObject{{"id", 900301}, {"userId", 900001}, {"time", 1700000000001.0}, {"notice", "not-json"}},
                           plNotice(900302, 900401, "歌单名", "http://playlist-cover", 1700000000002.0),
                           QJsonObject{{"id", 900303}, {"userId", 900002}, {"time", 1700000000003.0}, {"notice", enc({{"type", 1},
                               {"user", QJsonObject{{"userId", 900002}, {"nickname", "通知用户"}, {"avatarUrl", "http://general-avatar"}}},
                               {"comment", QJsonObject{{"commentId", 900501}, {"content", "被赞的评论"}}},
                               {"generalNotice", QJsonObject{{"actionDesc", "赞了你的评论"}, {"content", "通知正文"}, {"type", 3}, {"resourceId", 900456}}}})}}};
                else arr = {plNotice(900304, 900402, "第二页歌单", "http://playlist-cover-2", 1700000000004.0)};
                r(200, json({{"code", 200}, {"more", noticeCalls == 1}, {"notices", arr}}));
            } else if (req.path == "/weapi/v1/user/comments/900042") {
                r(200, json({{"code", 200}, {"total", 12}, {"more", true}, {"comments", QJsonArray{QJsonObject{
                    {"user", QJsonObject{{"userId", 900003}, {"nickname", "回复者"}, {"avatarUrl", "http://reply-avatar"}}},
                    {"beRepliedContent", "原评论"}, {"content", "回复内容"}, {"time", 1700000000100.0}, {"combindId", "1700000000100_900003_4"}, {"resourceType", 4}}}}}));
            } else if (req.path == "/weapi/forwards/get") {
                QJsonArray arr;
                if (++forwardCalls == 1) {
                    const QJsonObject song{{"id", 900601}, {"name", "分享的歌"}, {"artists", QJsonArray{QJsonObject{{"name", "歌手"}}}}, {"album", QJsonObject{{"picUrl", "http://song-cover"}}}};
                    const QJsonObject ev{{"user", QJsonObject{{"userId", 900004}, {"nickname", "动态作者"}, {"avatarUrl", "http://event-avatar"}}}, {"type", 13}, {"json", enc({{"msg", "事件正文"}, {"song", song}})}};
                    arr = {fwdRow(900701, 900004, "动态作者", "http://event-avatar", {{"msg", "@了你"}, {"event", ev}}, 1700000000200.0),
                           fwdRow(900702, 900005, "视频用户", "http://video-avatar", {{"msg", "分享了视频"}, {"video", QJsonObject{{"vid", "5307442"}, {"title", "视频"}, {"coverUrl", "http://video-cover"}, {"creator", QJsonObject{{"nickname", "视频作者"}}}}}}, 1700000000201.0)};
                } else arr = {fwdRow(900703, 900006, "第二页用户", "", {{"msg", "第二页"}, {"playlist", QJsonObject{{"id", 900801}, {"name", "第二页歌单"}}}}, 1700000000202.0)};
                r(200, json({{"code", 200}, {"more", forwardCalls == 1}, {"newCount", 3}, {"lasttime", 1700000000201.0}, {"forwards", arr}}));
            } else r(200, "{\"code\":200}");
        };
        m_store->refresh(); QVERIFY(waitUntil([&] { return personalSlot("account").value("id").toDouble() == 900042; }));
        m_store->request(QStringLiteral("notify:notices")); QVERIFY(waitUntil([&] { return dataSlot("notices").value("items").toList().size() == 2; }));
        const QVariantMap notices = dataSlot("notices"), plN = notices.value("items").toList().at(0).toMap(), genN = notices.value("items").toList().at(1).toMap();
        QVERIFY(notices.value("next").toDouble() == 1700000000003.0 && notices.value("more").toBool() && plN.value("id").toDouble() == 900302.0
                && plN.value("text") == "收藏了你的歌单" && plN.value("user").toMap().value("avatar") == "http://notice-avatar"
                && plN.value("resource").toMap().value("kind") == "playlist" && plN.value("resource").toMap().value("id").toDouble() == 900401.0 && plN.value("resource").toMap().value("name") == "歌单名"
                && genN.value("text") == "赞了你的评论" && genN.value("resource").toMap().value("kind") == "other" && genN.value("resource").toMap().value("id").toDouble() == 900456.0);
        m_store->request(QStringLiteral("notify:notices:1700000000003"));
        QVERIFY(waitUntil([&] { return dataSlot("notices").value("items").toList().size() == 3; }) && !dataSlot("notices").value("more").toBool());
        m_store->request(QStringLiteral("notify:comments")); QVERIFY(waitUntil([&] { return dataSlot("commentNotices").value("items").toList().size() == 1; }));
        const QVariantMap comments = dataSlot("commentNotices"), c0 = comments.value("items").toList().first().toMap();
        QVERIFY(comments.value("next").toDouble() == 1700000000100.0 && comments.value("more").toBool() && comments.value("total").toDouble() == 12.0
                && c0.value("id") == "1700000000100_900003_4" && c0.value("content") == "回复内容" && c0.value("repliedContent") == "原评论"
                && c0.value("user").toMap().value("name") == "回复者" && c0.value("resource").toMap().value("kind") == "other");
        m_store->request(QStringLiteral("notify:forwards")); QVERIFY(waitUntil([&] { return dataSlot("forwards").value("items").toList().size() == 2; }));
        const QVariantMap fwds = dataSlot("forwards"), f0 = fwds.value("items").toList().at(0).toMap(), f1 = fwds.value("items").toList().at(1).toMap();
        QVERIFY(fwds.value("next").toInt() == 2 && fwds.value("more").toBool() && fwds.value("newCount").toInt() == 3
                && f0.value("id").toDouble() == 900701.0 && f0.value("user").toMap().value("name") == "动态作者" && f0.value("message") == "@了你"
                && f0.value("resource").toMap().value("kind") == "song" && f0.value("resource").toMap().value("id").toDouble() == 900601.0 && f0.value("resource").toMap().value("name") == "分享的歌"
                && f1.value("resource").toMap().value("kind") == "video" && f1.value("resource").toMap().value("id").toDouble() == 0.0 && f1.value("resource").toMap().value("vid") == "5307442");
        m_store->request(QStringLiteral("notify:forwards:2"));
        QVERIFY(waitUntil([&] { return dataSlot("forwards").value("items").toList().size() == 3; }) && dataSlot("forwards").value("next").toInt() == 3);
        m_store->logout(); for (const char *slot : {"notices", "commentNotices", "forwards"}) QVERIFY(m_store->data().value(slot).isNull());
    }

    void dynamicCoverLatestRequestWins()
    {
        FakeApi::Responder held;
        servePath("/api/songplay/dynamic-cover", [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.body.contains("songId=900009")) { held = r; return; }
            r(200, req.body.contains("songId=900010")
                ? json({{"code", 200}, {"data", QJsonObject{{"videoPlayUrl", "http://cover-10"}, {"width", 1080}, {"height", 1920}}}})
                : json({{"code", 200}, {"data", QJsonValue::Null}}));
        });
        m_store->request(QStringLiteral("dynamicCover:900009")); QVERIFY(waitUntil([&] { return static_cast<bool>(held); }));
        m_store->request(QStringLiteral("dynamicCover:900010")); QVERIFY(waitUntil([&] { return dataSlot("dynamicCover").value("songId").toDouble() == 900010; }));
        const QVariantMap avail = dataSlot("dynamicCover");
        QVERIFY(avail.value("url") == "http://cover-10" && avail.value("width").toInt() == 1080 && avail.value("height").toInt() == 1920);
        held(200, json({{"code", 200}, {"data", QJsonObject{{"videoPlayUrl", "http://cover-9"}, {"width", 1}, {"height", 2}}}}));
        QTest::qWait(150); QCOMPARE(dataSlot("dynamicCover").value("songId").toDouble(), 900010.0);
        m_store->request(QStringLiteral("dynamicCover:900011"));
        QVERIFY(waitUntil([&] { const auto s = dataSlot("dynamicCover"); return s.value("songId").toDouble() == 900011 && s.value("url").toString().isEmpty(); })
                && dataSlot("dynamicCover").value("width").toDouble() == 0.0 && dataSlot("dynamicCover").value("height").toDouble() == 0.0);
        QSignalSpy failed(m_store, &Store::requestFailed); m_client->clearAuthCookies(); m_api->requests.clear();
        m_store->request(QStringLiteral("dynamicCover:900012"));
        const QVariantMap loggedOut = dataSlot("dynamicCover");
        QVERIFY(m_api->requests.isEmpty() && failed.isEmpty() && loggedOut.value("songId").toDouble() == 900012.0
                && loggedOut.value("url").toString().isEmpty() && loggedOut.value("width").toDouble() == 0.0 && loggedOut.value("height").toDouble() == 0.0);
        m_store->logout(); QVERIFY(m_store->data().value("dynamicCover").isNull());
    }

    void trackListModelFiltersAndSyncsIncrementally()
    {
        QVariantList initial{
            QVariantMap{{"id", 1.0}, {"name", "晴天"}, {"alias", ""}, {"artist", "周杰伦"}, {"album", "叶惠美"}, {"cover", "http://c/1"}},
            QVariantMap{{"id", 2.0}, {"name", "Seven Days"}, {"alias", "Live"}, {"artist", "Artist B"}, {"album", "Album Two"}, {"cover", "http://c/2"}},
            QVariantMap{{"id", 3.0}, {"name", "七里香"}, {"alias", ""}, {"artist", "周杰伦"}, {"album", "七里香"}, {"cover", "http://c/3"}},
        };
        StoreTrackList model(initial);
        QVERIFY(model.count() == 3 && model.fullCount() == 3 && model.firstCover() == "http://c/1" && model.rowOfId(2.0) == 1);
        model.setFilter(QStringLiteral("周杰伦  七里香"));
        QVERIFY(model.count() == 1 && model.fullCount() == 3 && model.originalIndex(0) == 2 && model.at(0).value("id").toDouble() == 3.0
                && model.rowOfId(3.0) == 0 && model.rowOfId(1.0) == -1 && model.shownTracks().size() == 1);
        model.setFilter({}); QCOMPARE(model.count(), 3);
        QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted), reset(&model, &QAbstractItemModel::modelReset);
        QVariantList extended = initial; extended.append(QVariantMap{{"id", 4.0}, {"name", "夜曲"}, {"artist", "周杰伦"}});
        model.syncTracks(extended);
        QVERIFY(inserted.count() == 1 && reset.isEmpty() && model.count() == 4);
    }

    void proactiveRefreshRenewsAndGuardsStaleSetCookie()
    {
        QSettings().remove(QStringLiteral("session"));
        QDateTime now = QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::utc());
        int refreshCount = 0; QByteArray seenCookie; QTcpSocket *staleSock = nullptr;
        m_api->socketHandler = [&](const FakeApi::Request &req, QTcpSocket *sock) {
            if (req.path == "/weapi/login/token/refresh") {
                ++refreshCount; seenCookie = req.header("cookie");
                const QByteArray cookie = refreshCount == 1 ? "Set-Cookie: MUSIC_U=renewed-1; Path=/\r\n" : "Set-Cookie: MUSIC_U=renewed-2; Path=/\r\n";
                FakeHttpServer::sendResponse(sock, 200, "{\"code\":200}", "application/json", cookie);
            } else if (req.path == "/api/stale") {
                staleSock = sock;
            } else FakeHttpServer::sendResponse(sock, 200, "{\"code\":200}");
        };
        m_client->get(QStringLiteral("api/stale"), {}, true, [](const QJsonDocument &, bool) {});
        QVERIFY(waitUntil([&] { return staleSock != nullptr; }));

        Session s(m_client, m_store, nullptr, [&] { return now; });
        QSignalSpy refreshed(&s, &Session::refreshed);
        s.checkRefresh();
        QVERIFY(waitUntil([&] { return refreshed.count() == 1; }));
        QVERIFY(seenCookie.contains("__remember_me=true"));
        QCOMPARE(m_client->cookieJar().value(QStringLiteral("MUSIC_U")), QStringLiteral("renewed-1"));

        FakeHttpServer::sendResponse(staleSock, 200, "{\"code\":200}", "application/json", "Set-Cookie: MUSIC_U=stale-old; Path=/\r\n");
        QTest::qWait(100);
        QCOMPARE(m_client->cookieJar().value(QStringLiteral("MUSIC_U")), QStringLiteral("renewed-1"));

        now = now.addSecs(23 * 3600);
        s.checkRefresh();
        QTest::qWait(100);
        QCOMPARE(refreshCount, 1);

        now = now.addSecs(2 * 3600);
        s.checkRefresh();
        QVERIFY(waitUntil([&] { return refreshed.count() == 2; }));
        QCOMPARE(m_client->cookieJar().value(QStringLiteral("MUSIC_U")), QStringLiteral("renewed-2"));
        m_api->socketHandler = {};
        QSettings().remove(QStringLiteral("session"));
    }

    void proactiveRefreshVerifies301BeforeExpiring()
    {
        QSettings().remove(QStringLiteral("session"));
        QDateTime now = QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::utc());
        int refreshCount = 0; bool accountValid = true;
        m_api->handler = [&](const FakeApi::Request &req, const FakeApi::Responder &r) {
            if (req.path == "/weapi/login/token/refresh") { ++refreshCount; r(200, "{\"code\":301}"); }
            else if (req.path == "/api/nuser/account/get") r(200, accountValid ? json(profileOk()) : QByteArrayLiteral("{\"code\":301}"));
            else r(200, "{\"code\":200}");
        };
        Session s(m_client, m_store, nullptr, [&] { return now; });
        QSignalSpy failed(&s, &Session::refreshFailed);
        s.checkRefresh();
        QTest::qWait(200);
        QVERIFY(refreshCount == 1 && !m_store->sessionExpired() && failed.isEmpty());

        // Still backed off for 24h after account check succeeded.
        now = now.addSecs(23 * 3600);
        s.checkRefresh();
        QTest::qWait(100);
        QCOMPARE(refreshCount, 1);

        accountValid = false;
        now = now.addSecs(2 * 3600);
        s.checkRefresh();
        QVERIFY(waitUntil([&] { return m_store->sessionExpired() && failed.count() == 1; }));
        QTest::qWait(150);
        QCOMPARE(refreshCount, 2); // No reactive retry loop after proactive 301 + dead account.
        QSettings().remove(QStringLiteral("session"));
    }

    void dynamicCover301MarksSessionExpired()
    {
        servePath("/api/songplay/dynamic-cover", [](const FakeApi::Request &, const FakeApi::Responder &r) {
            r(200, "{\"code\":301,\"message\":\"需要登录\"}");
        });
        QVERIFY(!m_store->sessionExpired());
        m_store->request(QStringLiteral("dynamicCover:900099"));
        QVERIFY(waitUntil([&] { return m_store->sessionExpired(); }));
    }
};

QTEST_GUILESS_MAIN(StoreTest)
#include "store_test.moc"
