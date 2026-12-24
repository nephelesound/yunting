#include "cli.h"
#include "apicli.h"
#include "audioengine.h"
#include "clipboardhelper.h"
#include "diagnostics.h"
#include "downloadmanager.h"
#include "imagecache.h"
#include "layershellhelper.h"
#include "links.h"
#include "listentogether.h"
#include "mpris.h"
#include "mvvideo.h"
#include "ncmclient.h"
#include "powerinhibitor.h"
#include "realtimebudget.h"
#include "sdk/listen_together.h"
#include "session.h"
#include "store.h"
#include "systemsleep.h"
#include "tray.h"
#include "voiceplayer.h"

#include <KDBusService>
#include <KLocalizedQmlContext>
#include <QApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <qqml.h>
#include <algorithm>
#include <csignal>
#include <cstdio>
#include <functional>
#include <memory>

#ifdef YUNTING_KSIGNALHANDLER
#include <KSignalHandler>
#else
#include <QSocketNotifier>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

struct CommandLine {
    QCommandLineParser parser;
    QCommandLineOption dumpStore{"dump-store", "Fetch initial data, write {data, personal} JSON and exit", "file"};
    QCommandLineOption smokeAudio{"smoke-audio", "Resolve a song's play URL and play it for a few seconds", "songId"};
    QCommandLineOption audioQuality{"audio-quality", "Set playback quality: " + AudioEngine::qualityLevels().join(u'|'), "level"};
    QCommandLineOption importGtk4Cookies{"import-gtk4-cookies", "Import MUSIC_U/__csrf/NMTID from netease-cloud-music-gtk4 once"};
    QCommandLineOption allowWrite{"allow-write", "Allow explicit write commands (like / playlist selftests)"};
    QCommandLineOption like{"like", "Like/unlike a song: --like <songId> [on|off] --allow-write", "songId"};
    QCommandLineOption commentLike{"comment-like", "Like/unlike a comment: --comment-like <songId>:<commentId> [on|off] --allow-write", "comment"};
    QCommandLineOption playlistSelfTest{"playlist-selftest", "Create, fill, rename and delete a private test playlist, then exit"};
    QCommandLineOption subscribeSelfTest{"playlist-subscribe-selftest", "Subscribe and unsubscribe one public playlist, then exit"};
    QCommandLineOption detail{"detail", "Fetch one artist/album and print JSON: --detail artist:6452", "key"};
    QCommandLineOption comments{"comments", "Fetch one comments page: --comments <songId>[:offset]", "song"};
    QCommandLineOption artistSongs{"artist-songs", "Fetch one artist songs page: --artist-songs <artistId>[:offset]", "artist"};
    QCommandLineOption mv{"mv", "Fetch one MV (detail + play URL): --mv <mvId>", "mv"};
    QCommandLineOption searchUsers{"search-users", "Search users: --search-users <query>", "query"};
    QCommandLineOption searchRadios{"search-radios", "Search radio stations: --search-radios <query>", "query"};
    QCommandLineOption api{"api", "Inspect/debug backend API: --api list | --api get <path> [key=value...]", "command"};
    QCommandLineOption apiPersonal{"api-personal", "Send stored cookies with --api get"};
    QCommandLineOption anonymous{"anonymous", "Skip keychain/cookies (read-only debugging)"};
    QCommandLineOption verbose{"verbose", "Print warnings and this app's debug logs, including every request path, to stderr"};
    QCommandLineOption screenshot{"screenshot", "Load the UI, wait for live data, save a PNG of the window and exit", "file"};
    QCommandLineOption eqPreset{"eq-preset", "Experimental EQ preset: flat/pop/rock/bass/vocal/live/spatial", "preset"};
    QCommandLineOption soakAudio{"soak-audio", "Headless playback soak: cycle tracks/seek/EQ/device for N seconds", "seconds"};
    QCommandLineOption scrobbleMode{"scrobble-mode", "Listening log: legacy (web) or ncbl (PC client PLV/PLD)", "mode"};
    QCommandLineOption inbox{"inbox", "Read-only mailbox; optional user ID for one conversation", "uid", QString()};
    QCommandLineOption storeKey{"store-key", "Debug: request one Store key and print data/personal", "key"};
    QCommandLineOption listenTogetherSelfTest{"listen-together-selftest", "Create a room, sync a two-song queue and end it (requires --allow-write)"};
    QCommandLineOption refreshSession{"refresh-session", "Refresh the stored MUSIC_U cookie and exit"};
    QCommandLineOption downloadSelfTest{"download-selftest", "Download one song to the offline directory, verify it and remove it (requires --allow-write)", "songId"};

    CommandLine()
    {
        parser.setApplicationDescription(QStringLiteral("NetEase Cloud Music client"));
        parser.addHelpOption();
        for (const auto *o : {
                 &dumpStore, &smokeAudio, &audioQuality, &importGtk4Cookies, &allowWrite, &like,
                 &commentLike, &playlistSelfTest, &subscribeSelfTest, &detail, &comments,
                 &artistSongs, &mv, &searchUsers, &searchRadios, &api, &apiPersonal, &anonymous,
                 &verbose, &screenshot, &eqPreset, &soakAudio, &scrobbleMode, &inbox, &storeKey,
                 &listenTogetherSelfTest, &refreshSession, &downloadSelfTest})
            parser.addOption(*o);
    }
};

template <typename Setup>
void runLoop(int timeoutMs, Setup &&setup)
{
    QEventLoop loop;
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    bool doneEarly = false;
    setup(loop, doneEarly);
    if (!doneEarly) loop.exec();
}

void printJson(const QJsonObject &obj) { std::printf("%s", QJsonDocument(obj).toJson(QJsonDocument::Indented).constData()); }

int waitForStoreData(Store &store, const QString &requestKey, const QString &dataKey, const std::function<bool(const QVariantMap &)> &match)
{
    int rc = 2;
    runLoop(20 * 1000, [&](QEventLoop &loop, bool &done) {
        QObject::connect(&store, &Store::dataChanged, &loop, [&] {
            if (rc == 0) return;
            const QVariant value = store.data().value(dataKey);
            if (!value.isValid() || value.isNull() || !match(value.toMap())) return;
            printJson({{dataKey, QJsonValue::fromVariant(value)}}); rc = 0; done = true; loop.quit();
        });
        store.request(requestKey);
    });
    return rc;
}

#ifndef YUNTING_KSIGNALHANDLER
int g_signalPipe[2] = {-1, -1};
void signalToPipe(int) { const char b = 1; [[maybe_unused]] const ssize_t n = ::write(g_signalPipe[1], &b, 1); }
#endif

void installQuitSignals()
{
#ifdef YUNTING_KSIGNALHANDLER
    KSignalHandler *h = KSignalHandler::self();
    QObject::connect(h, &KSignalHandler::signalReceived, qApp, [](int) { QCoreApplication::quit(); });
    h->watchSignal(SIGTERM); h->watchSignal(SIGINT);
#else
    if (::pipe(g_signalPipe) != 0) return;
    for (const int fd : g_signalPipe) if (const int f = ::fcntl(fd, F_GETFL, 0); f >= 0) ::fcntl(fd, F_SETFL, f | O_NONBLOCK);
    auto *n = new QSocketNotifier(g_signalPipe[0], QSocketNotifier::Read, qApp);
    QObject::connect(n, &QSocketNotifier::activated, qApp, [n] { char b = 0; while (::read(n->socket(), &b, 1) > 0) {} QCoreApplication::quit(); });
    struct sigaction act {}; act.sa_handler = signalToPipe; sigemptyset(&act.sa_mask); act.sa_flags = SA_RESTART;
    ::sigaction(SIGTERM, &act, nullptr); ::sigaction(SIGINT, &act, nullptr);
#endif
}

void waitForClientReady(NcmClient &client, int timeoutMs = 10 * 1000)
{
    if (!client.isReady()) runLoop(timeoutMs, [&](QEventLoop &l, bool &) { QObject::connect(&client, &NcmClient::ready, &l, &QEventLoop::quit); });
}

struct Backend { NcmClient &client; Store &store; AudioEngine &audio; Session &session; Mpris &mpris; };

int runDump(const CommandLine &cli, Backend &backend)
{
    Store &store = backend.store; store.waitForInitial();
    const QString probe = QStringLiteral("林俊杰");
    const QVariantList hot = store.data().value("tracks").toList();
    const double songId = hot.isEmpty() ? 0 : hot.first().toMap().value("id").toDouble();
    const auto landed = [&] {
        const QVariantMap d = store.data();
        return d.value("search").toMap().value("query") == probe && !d.value("search").toMap().value("songs").toList().isEmpty()
            && (songId == 0 || (d.value("lyrics").toMap().contains(QString::number(qlonglong(songId)))
                               && d.value("comments").toMap().value("songId").toDouble() == songId));
    };
    store.request(QStringLiteral("search:") + probe);
    if (songId != 0) { store.request(QStringLiteral("lyrics:%1").arg(qlonglong(songId))); store.request(QStringLiteral("comments:%1").arg(qlonglong(songId))); }
    if (!landed()) runLoop(15 * 1000, [&](QEventLoop &l, bool &) { QObject::connect(&store, &Store::dataChanged, &l, [&] { if (landed()) l.quit(); }); });
    QFile out(cli.parser.value(cli.dumpStore));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) { std::fprintf(stderr, "cannot write %s\n", qPrintable(cli.parser.value(cli.dumpStore))); return 1; }
    out.write(QJsonDocument(QJsonObject{{"data", QJsonObject::fromVariantMap(store.data())}, {"personal", QJsonObject::fromVariantMap(store.personal())}}).toJson());
    return 0;
}

int runLike(const CommandLine &cli, Backend &backend)
{
    const double songId = cli.parser.value(cli.like).toDouble();
    const bool liked = cli.parser.positionalArguments().value(0, QStringLiteral("on")).compare(QLatin1String("off"), Qt::CaseInsensitive) != 0;
    if (songId <= 0) { std::fprintf(stderr, "invalid song id\n"); return 1; }
    if (!backend.client.hasMusicU()) { std::fprintf(stderr, "not logged in\n"); return 1; }
    backend.store.waitForInitial();
    int rc = 2;
    runLoop(20 * 1000, [&](QEventLoop &loop, bool &done) {
        QObject::connect(&backend.store, &Store::likeSucceeded, &loop, [&](double id, bool st) {
            if (id == songId) { rc = 0; done = true; std::printf("%s %lld\n", st ? "liked" : "unliked", qlonglong(songId)); loop.quit(); }
        });
        QObject::connect(&backend.store, &Store::likeFailed, &loop, [&](double id, bool, const QString &msg) {
            if (id == songId) { rc = 1; done = true; std::fprintf(stderr, "%s\n", qPrintable(msg)); loop.quit(); }
        });
        backend.store.setLiked(songId, liked);
    });
    return rc;
}

int runCommentLike(const CommandLine &cli, Backend &backend)
{
    const QStringList p = cli.parser.value(cli.commentLike).split(u':');
    if (p.size() != 2) { std::fprintf(stderr, "expected songId:commentId\n"); return 1; }
    const double songId = p.at(0).toDouble(), commentId = p.at(1).toDouble();
    if (songId <= 0 || commentId <= 0) { std::fprintf(stderr, "invalid song/comment id\n"); return 1; }
    if (!backend.client.hasMusicU()) { std::fprintf(stderr, "not logged in\n"); return 1; }
    const bool liked = cli.parser.positionalArguments().value(0, QStringLiteral("on")).compare(QLatin1String("off"), Qt::CaseInsensitive) != 0;
    int rc = 2;
    runLoop(8 * 1000, [&](QEventLoop &loop, bool &) {
        QObject::connect(&backend.store, &Store::commentLikeSucceeded, &loop, [&](const QString &k, double s, double c, bool st) {
            if (k == QLatin1String("song") && s == songId && c == commentId) {
                std::printf("%s %lld:%lld\n", st ? "liked" : "unliked", qlonglong(songId), qlonglong(commentId)); rc = 0; loop.quit();
            }
        });
        QObject::connect(&backend.store, &Store::commentLikeFailed, &loop, [&](const QString &k, double s, double c, const QString &msg) {
            if (k == QLatin1String("song") && s == songId && c == commentId) { std::fprintf(stderr, "comment like failed: %s\n", qPrintable(msg)); rc = 1; loop.quit(); }
        });
        backend.store.setCommentLiked(QStringLiteral("song"), songId, commentId, liked);
    });
    if (rc == 2) std::fprintf(stderr, "comment-like: no response within 8s (unknown; not a success)\n");
    return rc;
}

int runSearch(const CommandLine &cli, Backend &backend)
{
    const bool users = cli.parser.isSet(cli.searchUsers);
    const QString q = cli.parser.value(users ? cli.searchUsers : cli.searchRadios);
    if (q.isEmpty()) { std::fprintf(stderr, "empty query\n"); return 1; }
    const QString kind = users ? QStringLiteral("searchUsers") : QStringLiteral("searchRadios");
    return waitForStoreData(backend.store, kind + u':' + q, kind, [&](const QVariantMap &r) { return r.value("query") == q; });
}

int runMv(const CommandLine &cli, Backend &backend)
{
    const double mvId = cli.parser.value(cli.mv).toDouble();
    if (mvId <= 0) { std::fprintf(stderr, "expected <mvId>\n"); return 1; }
    return waitForStoreData(backend.store, QStringLiteral("mv:%1").arg(qlonglong(mvId)), QStringLiteral("mv"),
                            [&](const QVariantMap &byId) { return byId.contains(QString::number(qlonglong(mvId))); });
}

int runPagedQuery(const QString &raw, const char *errHint, const char *reqFmt, const QString &slot, const char *ownerKey, Backend &backend)
{
    const QStringList p = raw.split(u':'); const double id = p.value(0).toDouble(); const int off = p.value(1).toInt();
    if (id <= 0 || off < 0) { std::fprintf(stderr, "%s\n", errHint); return 1; }
    return waitForStoreData(backend.store, QString::fromLatin1(reqFmt).arg(qlonglong(id)).arg(off), slot,
                            [&](const QVariantMap &page) { return page.value(QLatin1String(ownerKey)).toDouble() == id && page.value("offset").toInt() == off; });
}

int runArtistSongs(const CommandLine &c, Backend &b) { return runPagedQuery(c.parser.value(c.artistSongs), "expected <artistId>[:offset]", "artistSongs:%1:%2", QStringLiteral("artistSongs"), "artistId", b); }
int runComments(const CommandLine &c, Backend &b) { return runPagedQuery(c.parser.value(c.comments), "expected <songId>[:offset]", "comments:%1:%2", QStringLiteral("commentPage"), "songId", b); }

int runDetail(const CommandLine &cli, Backend &backend)
{
    const QString key = cli.parser.value(cli.detail), kind = key.section(u':', 0, 0); const double id = key.section(u':', 1).toDouble();
    if ((kind != QLatin1String("artist") && kind != QLatin1String("album")) || id <= 0) { std::fprintf(stderr, "expected artist:<id> or album:<id>\n"); return 1; }
    return waitForStoreData(backend.store, key, kind, [&](const QVariantMap &byId) { return byId.contains(QString::number(qlonglong(id))); });
}

int runSubscribeSelfTest(Backend &backend)
{
    if (!backend.client.hasMusicU()) { std::fprintf(stderr, "not logged in\n"); return 1; }
    Store &store = backend.store; store.waitForInitial();
    QSet<double> subscribed;
    for (const QVariant &v : store.personal().value("subscribed").toList()) subscribed.insert(v.toMap().value("id").toDouble());
    double pid = 0; QVariantMap playlist;
    for (const QVariant &v : store.personal().value("playlists").toList()) {
        const QVariantMap card = v.toMap();
        if (const double id = card.value("id").toDouble(); id > 0 && !subscribed.contains(id)) {
            pid = id; playlist = card; std::printf("candidate %lld %s\n", qlonglong(pid), qPrintable(card.value("name").toString())); break;
        }
    }
    if (pid <= 0) { std::fprintf(stderr, "no unsubscribed public playlist found\n"); return 2; }
    const auto has = [&] { for (const QVariant &v : store.personal().value("subscribed").toList()) if (v.toMap().value("id").toDouble() == pid) return true; return false; };
    int rc = 2, step = 0;
    runLoop(30 * 1000, [&](QEventLoop &loop, bool &) {
        QObject::connect(&store, &Store::playlistChanged, &loop, [&](double id) {
            if (id != pid) return;
            if (step == 0) {
                if (!has()) { std::fprintf(stderr, "subscribe landed but local subscribed is missing\n"); return loop.quit(); }
                step = 1; std::printf("subscribed\n"); store.setPlaylistSubscribed(playlist, false);
            } else if (step == 1) {
                if (has()) { std::fprintf(stderr, "unsubscribe landed but local subscribed still has it\n"); return loop.quit(); }
                std::printf("unsubscribed, local=ok\n"); rc = 0; loop.quit();
            }
        });
        QObject::connect(&store, &Store::playlistActionFailed, &loop, [&](const QString &a, const QString &m) { std::fprintf(stderr, "%s: %s\n", qPrintable(a), qPrintable(m)); loop.quit(); });
        store.setPlaylistSubscribed(playlist, true);
    });
    if (rc != 0 && has()) runLoop(5 * 1000, [&](QEventLoop &l, bool &) {
        QObject::connect(&store, &Store::playlistChanged, &l, [&](double id) { if (id == pid) l.quit(); });
        store.setPlaylistSubscribed(playlist, false);
    });
    return rc;
}

int runPlaylistSelfTest(Backend &backend)
{
    if (!backend.client.hasMusicU()) { std::fprintf(stderr, "not logged in\n"); return 1; }
    Store &store = backend.store; store.waitForInitial();
    int rc = 2, step = 0; double pid = 0; bool localOk = true;
    const auto cardIn = [&](const char *k) {
        for (const QVariant &v : store.personal().value(QLatin1String(k)).toList()) if (v.toMap().value("id").toDouble() == pid) return v.toMap();
        return QVariantMap{};
    };
    const QString name = QStringLiteral("云听自检 %1").arg(QDateTime::currentSecsSinceEpoch());
    runLoop(45 * 1000, [&](QEventLoop &loop, bool &) {
        QObject::connect(&store, &Store::playlistCreated, &loop, [&](double id, const QString &) {
            if (step != 0) return;
            pid = id; step = 1; localOk = localOk && !cardIn("mine").isEmpty();
            std::printf("created %lld\n", qlonglong(pid)); store.addSongToPlaylist(pid, 287398);
        });
        QObject::connect(&store, &Store::playlistChanged, &loop, [&](double id) {
            if (id != pid) return;
            if (step == 1) {
                step = 2; const QVariantMap c = cardIn("mine");
                localOk = localOk && c.value("count").toDouble() == 1 && !c.value("tracks").toList().isEmpty();
                std::printf("added\n"); store.removeSongFromPlaylist(pid, 287398);
            } else if (step == 2) {
                step = 3; const QVariantMap c = cardIn("mine");
                localOk = localOk && c.value("count").toDouble() == 0 && c.value("tracks").toList().isEmpty();
                std::printf("removed\n"); store.renamePlaylist(pid, name + QStringLiteral(" renamed"));
            } else if (step == 3) {
                step = 4; localOk = localOk && cardIn("mine").value("name").toString().endsWith(QStringLiteral(" renamed"));
                std::printf("renamed\n"); store.deletePlaylist(pid);
            } else if (step == 4) {
                localOk = localOk && cardIn("mine").isEmpty(); std::printf("deleted, local=%s\n", localOk ? "ok" : "bad");
                rc = localOk ? 0 : 1; loop.quit();
            }
        });
        QObject::connect(&store, &Store::playlistActionFailed, &loop, [&](const QString &a, const QString &m) {
            std::fprintf(stderr, "%s: %s\n", qPrintable(a), qPrintable(m)); rc = 1; loop.quit();
        });
        store.createPlaylist(name, true);
    });
    if (rc != 0 && pid > 0) runLoop(5 * 1000, [&](QEventLoop &l, bool &) {
        QObject::connect(&store, &Store::playlistChanged, &l, [&](double id) { if (id == pid) l.quit(); });
        store.deletePlaylist(pid);
    });
    return rc;
}

int runSoak(const CommandLine &cli, QApplication &app, Backend &backend)
{
    AudioEngine &audio = backend.audio;
    if (cli.parser.isSet(cli.audioQuality)) audio.setQuality(cli.parser.value(cli.audioQuality));
    const int seconds = std::max(10, cli.parser.value(cli.soakAudio).toInt());
    const QList<double> ids{1973665667, 287398, 108485, 347230, 1330348068};
    const QStringList presets{QStringLiteral("flat"), QStringLiteral("pop"), QStringLiteral("rock"),
                              QStringLiteral("bass"), QStringLiteral("vocal"), QStringLiteral("live"), QStringLiteral("spatial")};
    int step = 0, failures = 0;
    QObject::connect(&audio, &AudioEngine::failed, &audio, [&failures](const QString &r) { ++failures; std::fprintf(stderr, "[soak] failure: %s\n", qPrintable(r)); });
    auto rssKb = [] {
        QFile status(QStringLiteral("/proc/self/status"));
        if (status.open(QIODevice::ReadOnly))
            for (const QByteArray &line : status.readAll().split('\n'))
                if (line.startsWith("VmRSS:")) return line.mid(6).trimmed().split(' ').value(0).toLongLong();
        return qint64(0);
    };
    audio.setVolume(0.55);
    QTimer cycle(&audio);
    QObject::connect(&cycle, &QTimer::timeout, &audio, [&] {
        const int i = step++;
        audio.applyEqPreset(presets.at(i % presets.size())); audio.setVolume(0.35 + 0.05 * (i % 10)); audio.setMuted(i % 12 == 6);
        audio.setTrack(QVariantMap{{"id", ids.at(i % ids.size())}, {"dur", 0}}); audio.setPlaying(true);
        if (i % 2 == 0) audio.seek(12);
        if (i % 7 == 0) if (const QVariantList outs = audio.audioOutputs(); outs.size() > 1)
            audio.setOutputDevice(outs.at((i / 7) % outs.size()).toMap().value("id").toString());
        std::printf("[soak] step=%d track=%lld rss=%lldkB failures=%d\n", i, qlonglong(ids.at(i % ids.size())), rssKb(), failures);
        std::fflush(stdout);
    });
    cycle.start(20 * 1000);
    QTimer::singleShot(seconds * 1000, &app, [&] {
        audio.setPlaying(false); audio.setMuted(false); cycle.stop();
        std::printf("[soak] done failures=%d\n", failures); QCoreApplication::quit();
    });
    return app.exec();
}

int runRequestPrint(Backend &backend, const QString &key, const char *errTag, const std::function<QJsonObject(Store &)> &buildOut)
{
    waitForClientReady(backend.client, 15 * 1000);
    runLoop(20 * 1000, [&](QEventLoop &loop, bool &) {
        QObject::connect(&backend.store, &Store::dataChanged, &loop, &QEventLoop::quit);
        QObject::connect(&backend.store, &Store::requestFailed, &loop, [&](const QString &k, const QString &reason) {
            std::fprintf(stderr, "%s: %s: %s\n", errTag, qPrintable(k), qPrintable(reason)); loop.quit();
        });
        backend.store.request(key);
    });
    printJson(buildOut(backend.store));
    return 0;
}

int runDownloadSelfTest(const CommandLine &cli, Backend &backend)
{
    const qint64 songId = cli.parser.value(cli.downloadSelfTest).toLongLong();
    if (songId <= 0) return 1;
    DownloadManager downloads(&backend.client); int rc = 1;
    runLoop(90 * 1000, [&](QEventLoop &loop, bool &) {
        QObject::connect(&downloads, &DownloadManager::finished, &loop, [&](double id, const QString &path) {
            const qint64 size = QFileInfo(path).size();
            std::printf("download selftest: id=%lld bytes=%lld path=%s\n", static_cast<long long>(id), static_cast<long long>(size), qPrintable(path));
            downloads.remove(id); rc = size > 0 ? 0 : 1; loop.quit();
        });
        QObject::connect(&downloads, &DownloadManager::failed, &loop, [&](double, const QString &msg) {
            std::fprintf(stderr, "download selftest failed: %s\n", qPrintable(msg)); loop.quit();
        });
        downloads.download(double(songId), QStringLiteral("lossless"));
    });
    return rc;
}

int runRefreshSession(Backend &backend)
{
    int rc = 1; Session session(&backend.client, &backend.store);
    runLoop(20 * 1000, [&](QEventLoop &loop, bool &) {
        QObject::connect(&session, &Session::refreshed, &loop, [&] { std::printf("session refresh: ok\n"); rc = 0; loop.quit(); });
        QObject::connect(&session, &Session::refreshFailed, &loop, [&](const QString &msg) { std::fprintf(stderr, "session refresh failed: %s\n", qPrintable(msg)); loop.quit(); });
        session.refreshSession();
    });
    return rc;
}

int runListenTogetherSelfTest(Backend &backend)
{
    backend.store.waitForInitial();
    if (!backend.client.hasMusicU() || backend.store.accountUid() <= 0) {
        std::fprintf(stderr, "listen-together selftest requires a signed-in session\n"); return 1;
    }
    bool alreadyInRoom = false;
    runLoop(15 * 1000, [&](QEventLoop &loop, bool &) {
        ncm::sdk::fetchStatus(backend.client, &loop, [&](ncm::sdk::Result<ncm::sdk::ListenTogetherStatus> s) { alreadyInRoom = s && s.value->inRoom; loop.quit(); });
    });
    if (alreadyInRoom) { std::fprintf(stderr, "listen-together selftest: account is already in a room; refusing to touch it\n"); return 1; }
    ListenTogether room(&backend.client, &backend.store, &backend.audio);
    int rc = 1; bool queueSent = false;
    runLoop(20 * 1000, [&](QEventLoop &loop, bool &) {
        QObject::connect(&room, &ListenTogether::stateChanged, &loop, [&] {
            if (!room.inRoom() || queueSent) return;
            queueSent = true; room.syncQueue(QVariantList{108485.0, 1.0});
            QTimer::singleShot(1500, &room, &ListenTogether::leaveRoom);
        });
        QObject::connect(&room, &ListenTogether::leftRoom, &loop, [&] { std::printf("listen-together selftest: created, synced, ended\n"); rc = 0; loop.quit(); });
        QObject::connect(&room, &ListenTogether::errorChanged, &loop, [&] { if (!room.error().isEmpty()) std::fprintf(stderr, "listen-together: %s\n", qPrintable(room.error())); });
        room.createRoom();
    });
    return rc;
}

int runGui(const CommandLine &cli, QApplication &app, Backend &backend)
{
    NcmClient &client = backend.client; Store &store = backend.store; AudioEngine &audio = backend.audio;
    Session &session = backend.session; Mpris &mpris = backend.mpris;
    ListenTogether listenTogether(&client, &store, &audio); Links links(&client);
    std::unique_ptr<KDBusService> dbusService;
    if (!cli.parser.isSet(cli.screenshot)) {
        const QString applicationName = QCoreApplication::applicationName();
        QCoreApplication::setApplicationName(QStringLiteral("Yunting"));
        dbusService = std::make_unique<KDBusService>(KDBusService::Unique | KDBusService::NoExitOnFailure);
        QCoreApplication::setApplicationName(applicationName);
        QObject::connect(dbusService.get(), &KDBusService::activateRequested, &links,
                         [&links](const QStringList &arguments, const QString &) { links.activate(arguments); });
    }
    audio.setScrobblingAllowed(true);
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
    Tray tray(&audio); PowerInhibitor power;
    QObject::connect(&audio, &AudioEngine::playingChanged, &power, [&] { power.setPreventSleep(audio.playing()); });
    store.refresh();
    if (!client.isReady()) QObject::connect(&client, &NcmClient::ready, &store, &Store::refresh, Qt::SingleShotConnection);

    app.setOrganizationName(QStringLiteral("."));
    DownloadManager downloads(&client);
    audio.setLocalFiles([d = QPointer(&downloads)](qint64 songId) { return d ? d->localPath(double(songId)) : QString(); });
    qmlRegisterType<MvVideo>("org.nephelesound.yunting", 1, 0, "MvVideo");
    QQmlApplicationEngine engine; KLocalization::setupLocalizedContext(&engine);
    ImageCacheFactory imageCache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/images");
    engine.setNetworkAccessManagerFactory(&imageCache);
    LayerShellHelper layerShell; ClipboardHelper clipboard; VoicePlayer voice; SystemSleep sleep;
    QObject::connect(&audio, &AudioEngine::sessionExpired, &store, &Store::markSessionExpired);
    QObject::connect(&audio, &AudioEngine::authCheckNeeded, &store, &Store::verifySession);
    QObject::connect(&sleep, &SystemSleep::aboutToSleep, &audio, [&audio, &voice] { audio.pauseForSleep(); voice.stop(); });
    QObject::connect(&sleep, &SystemSleep::resumed, &audio, [&audio, &voice, &session] {
        audio.recoverAfterSleep(); voice.recoverAfterSleep(); session.checkRefresh();
    });
    session.startKeepAlive();
    Diagnostics diagnostics; diagnostics.traffic = [&client] { return client.trafficSummary(); };
    engine.setInitialProperties({{"backend", QVariantMap{
        {"links", QVariant::fromValue<QObject *>(&links)}, {"store", QVariant::fromValue<QObject *>(&store)},
        {"audio", QVariant::fromValue<QObject *>(&audio)}, {"session", QVariant::fromValue<QObject *>(&session)},
        {"mpris", QVariant::fromValue<QObject *>(&mpris)}, {"tray", QVariant::fromValue<QObject *>(&tray)},
        {"layerShell", QVariant::fromValue<QObject *>(&layerShell)}, {"power", QVariant::fromValue<QObject *>(&power)},
        {"clipboard", QVariant::fromValue<QObject *>(&clipboard)}, {"diagnostics", QVariant::fromValue<QObject *>(&diagnostics)},
        {"listenTogether", QVariant::fromValue<QObject *>(&listenTogether)}, {"voice", QVariant::fromValue<QObject *>(&voice)},
        {"downloads", QVariant::fromValue<QObject *>(&downloads)},
    }}});
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.load(QUrl(QStringLiteral("qrc:/qt/qml/org/nephelesound/yunting/main.qml")));
    if (engine.rootObjects().isEmpty()) return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    tray.setAssociatedWindow(window); links.setWindow(window); links.start(cli.parser.positionalArguments());
    if (cli.parser.isSet(cli.screenshot)) {
        const QString file = cli.parser.value(cli.screenshot);
        QTimer::singleShot(8000, &app, [window, file] { QCoreApplication::exit(window && window->grabWindow().save(file) ? 0 : 1); });
    }
    return app.exec();
}
} // namespace

namespace Cli {
int run(QApplication &app)
{
    CommandLine cli; cli.parser.process(app);
    if (cli.parser.isSet(cli.verbose) || cli.parser.isSet(cli.screenshot)) {
        if (cli.parser.isSet(cli.verbose)) QLoggingCategory::setFilterRules(QStringLiteral("yunting.*.debug=true"));
        qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &ctx, const QString &msg) {
            if ((ctx.category && qstrncmp(ctx.category, "yunting.", 8) == 0) || (type != QtDebugMsg && type != QtInfoMsg))
                std::fprintf(stderr, "%s\n", qPrintable(msg));
        });
    }
    Diagnostics::install(); installQuitSignals(); RealtimeBudget::refuseZero();
    NcmClient client(nullptr, !cli.parser.isSet(cli.anonymous));
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &client, [&client] {
        std::fprintf(stderr, "aboutToQuit: flushing credentials\n");
        if (!client.flushCredentials(2000)) qWarning() << "credential flush timed out; credentials may not be persisted";
    });
    waitForClientReady(client);
    if (cli.parser.isSet(cli.importGtk4Cookies)) {
        const int n = client.importGtk4();
        if (n < 0) { std::fprintf(stderr, "import failed\n"); return 1; }
        std::printf("imported %d cookies\n", n); return 0;
    }
    Store store(&client); AudioEngine audio(&client);
    if (cli.parser.isSet(cli.eqPreset)) audio.applyEqPreset(cli.parser.value(cli.eqPreset));
    if (cli.parser.isSet(cli.scrobbleMode)) audio.setScrobbleMode(cli.parser.value(cli.scrobbleMode));
    audio.setScrobblingAllowed(cli.parser.isSet(cli.allowWrite));
    Session session(&client, &store); Mpris mpris(&audio, &store);
    QObject::connect(&audio, &AudioEngine::scrobbled, &store, &Store::notePlayed);
    Backend backend{client, store, audio, session, mpris};
    if (cli.parser.isSet(cli.dumpStore)) return runDump(cli, backend);
    if (cli.parser.isSet(cli.api)) return runApiCommand(client, cli.parser.value(cli.api), cli.parser.positionalArguments(), cli.parser.isSet(cli.apiPersonal));
    for (const auto *o : {&cli.like, &cli.commentLike, &cli.playlistSelfTest, &cli.subscribeSelfTest, &cli.listenTogetherSelfTest, &cli.downloadSelfTest})
        if (cli.parser.isSet(*o) && !cli.parser.isSet(cli.allowWrite)) { std::fprintf(stderr, "refusing write commands without --allow-write\n"); return 1; }
    if (cli.parser.isSet(cli.like)) return runLike(cli, backend);
    if (cli.parser.isSet(cli.commentLike)) return runCommentLike(cli, backend);
    if (cli.parser.isSet(cli.searchUsers) || cli.parser.isSet(cli.searchRadios)) return runSearch(cli, backend);
    if (cli.parser.isSet(cli.mv)) return runMv(cli, backend);
    if (cli.parser.isSet(cli.artistSongs)) return runArtistSongs(cli, backend);
    if (cli.parser.isSet(cli.comments)) return runComments(cli, backend);
    if (cli.parser.isSet(cli.detail)) return runDetail(cli, backend);
    if (cli.parser.isSet(cli.subscribeSelfTest)) return runSubscribeSelfTest(backend);
    if (cli.parser.isSet(cli.playlistSelfTest)) return runPlaylistSelfTest(backend);
    if (cli.parser.isSet(cli.soakAudio)) return runSoak(cli, app, backend);
    if (cli.parser.isSet(cli.storeKey))
        return runRequestPrint(backend, cli.parser.value(cli.storeKey), "store request failed", [](Store &s) {
            return QJsonObject{{"data", QJsonObject::fromVariantMap(s.data())}, {"personal", QJsonObject::fromVariantMap(s.personal())}};
        });
    if (cli.parser.isSet(cli.inbox)) {
        if (!client.hasMusicU()) { std::fprintf(stderr, "not logged in\n"); return 1; }
        const QString uid = cli.parser.value(cli.inbox);
        return runRequestPrint(backend, uid.isEmpty() ? QStringLiteral("inbox") : QStringLiteral("inboxThread:") + uid, "inbox failed", [](Store &s) {
            return QJsonObject{{"inbox", QJsonObject::fromVariantMap(s.data().value("inbox").toMap())},
                               {"inboxThread", QJsonObject::fromVariantMap(s.data().value("inboxThread").toMap())}};
        });
    }
    if (cli.parser.isSet(cli.smokeAudio)) {
        if (cli.parser.isSet(cli.audioQuality)) audio.setQuality(cli.parser.value(cli.audioQuality));
        const int rc = audio.smokeTest(cli.parser.value(cli.smokeAudio).toDouble(), 6);
        return rc != 0 ? rc : app.exec();
    }
    if (cli.parser.isSet(cli.listenTogetherSelfTest)) return runListenTogetherSelfTest(backend);
    if (cli.parser.isSet(cli.refreshSession)) return runRefreshSession(backend);
    if (cli.parser.isSet(cli.downloadSelfTest)) return runDownloadSelfTest(cli, backend);
    return runGui(cli, app, backend);
}
} // namespace Cli
