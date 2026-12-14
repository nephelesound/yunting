#include "downloadmanager.h"
#include "downloadpaths.h"
#include "ncmclient.h"
#include "sdk/download.h"
#include "test_http.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <taglib/fileref.h>
#include <taglib/tvariant.h>

using namespace ncm::sdk;
using namespace ncm::test;

class DownloadTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_home;
    FakeHttpServer *m_api = nullptr;
    NcmClient *m_client = nullptr;

    QString audioUrl(double id) const { return m_api->baseUrl() + QStringLiteral("audio/%1.flac").arg(id, 0, 'f', 0); }
    QStringList musicFiles() const { return QDir(m_home.filePath("music")).entryList(QDir::Files); }
    static QStringList partFiles() { return QDir(yuntingDownloadsDir()).entryList({QStringLiteral("*.part")}, QDir::Files); }
    static QByteArray minimalFlac()
    {
        QByteArray info(34, '\0'); info[0] = info[2] = 0x10;
        const quint64 packed = (quint64(44100) << 44) | (quint64(1) << 41) | (quint64(15) << 36);
        for (int i = 0; i < 8; ++i) info[10 + i] = char(packed >> (56 - 8 * i));
        return QByteArray("fLaC\x80\x00\x00\x22", 8) + info;
    }
    static QJsonObject downloadUrl(double id, const QString &url) { return {{"code", 200}, {"data", QJsonArray{QJsonObject{{"id", id}, {"url", url}, {"size", 4}, {"type", "flac"}, {"level", "lossless"}}}}}; }
    static QJsonObject songDetailJson(double id, const char *name, const char *artist, const char *album)
    {
        return {{"code", 200}, {"privileges", QJsonArray{}}, {"songs", QJsonArray{QJsonObject{{"id", id}, {"name", name}, {"dt", 215000.0}, {"ar", QJsonArray{QJsonObject{{"id", 7}, {"name", artist}}}}, {"al", QJsonObject{{"id", 8}, {"name", album}}}}}}};
    }
    QVariantMap libraryTrack(double id) const { return {{"id", id}, {"name", "晴天"}, {"artist", "歌手甲 / 歌手乙"}, {"album", "叶惠美"}, {"cover", m_api->baseUrl() + QStringLiteral("cover.jpg?param=120y120")}, {"dur", 269.0}}; }
    static QVariantMap trackMap(double id, const QString &name = QStringLiteral("下载曲"), const QString &artist = QStringLiteral("下载歌手"), double dur = 3.0)
    {
        return {{"id", id}, {"name", name}, {"artist", artist}, {"dur", dur}};
    }
    void serveSimpleAudio(double id, const QByteArray &audio = "abcd", int detailStatus = 0, QByteArray *coverQuery = nullptr)
    {
        const QString url = audioUrl(id);
        m_api->socketHandler = [=](const HttpRequest &req, QTcpSocket *sock) {
            if (req.path == "/api/v3/song/detail" && detailStatus > 0) FakeHttpServer::sendResponse(sock, detailStatus, "no", "text/plain");
            else if (req.path == "/api/song/enhance/download/url/v1") FakeHttpServer::sendResponse(sock, 200, compactJson(downloadUrl(id, url)));
            else if (req.path.startsWith("/audio/")) FakeHttpServer::sendResponse(sock, 200, audio, "audio/flac");
            else if (req.path == "/cover.jpg") { if (coverQuery) *coverQuery = req.query; FakeHttpServer::sendResponse(sock, 200, QByteArray("\xff\xd8\xff\xe0" "fakejpeg", 12), "image/jpeg"); }
            else FakeHttpServer::sendResponse(sock, 404, "not found", "text/plain");
        };
    }
    void serveChunkedAudio(double id, bool finishStream)
    {
        const QString url = audioUrl(id);
        m_api->socketHandler = [this, id, url, finishStream](const HttpRequest &req, QTcpSocket *sock) {
            if (req.path == "/api/song/enhance/download/url/v1") return FakeHttpServer::sendResponse(sock, 200, compactJson(downloadUrl(id, url)));
            if (!req.path.startsWith("/audio/")) return FakeHttpServer::sendResponse(sock, 404, "not found", "text/plain");
            sock->write("HTTP/1.1 200 OK\r\nContent-Type: audio/flac\r\nContent-Length: 24576\r\nConnection: close\r\n\r\n" + QByteArray(8192, 'a')); sock->flush();
            QPointer<QTcpSocket> g(sock);
            QTimer::singleShot(100, this, [g] { if (g) { g->write(QByteArray(8192, 'b')); g->flush(); } });
            if (finishStream) QTimer::singleShot(200, this, [g] { if (g) { g->write(QByteArray(8192, 'c')); g->flush(); g->disconnectFromHost(); } });
        };
    }
    void serveDetailAndAudio(double id, QTcpSocket **detailOut = nullptr, QTcpSocket **urlOut = nullptr,
                             const char *name = "曲", const char *artist = "歌手", const char *album = "专辑", int *detailReqs = nullptr, int *urlReqs = nullptr)
    {
        const QString url = audioUrl(id);
        m_api->socketHandler = [=](const HttpRequest &req, QTcpSocket *sock) {
            if (req.path == "/api/v3/song/detail") { if (detailReqs) ++(*detailReqs); if (detailOut) { *detailOut = sock; return; } FakeHttpServer::sendResponse(sock, 200, compactJson(songDetailJson(id, name, artist, album))); }
            else if (req.path == "/api/song/enhance/download/url/v1") { if (urlReqs) ++(*urlReqs); if (urlOut) { *urlOut = sock; return; } FakeHttpServer::sendResponse(sock, 200, compactJson(downloadUrl(id, url))); }
            else if (req.path.startsWith("/audio/")) FakeHttpServer::sendResponse(sock, 200, "abcd", "audio/flac");
            else FakeHttpServer::sendResponse(sock, 404, "not found", "text/plain");
        };
    }

private slots:
    void initTestCase()
    {
        qputenv("XDG_DATA_HOME", m_home.filePath("data").toUtf8()); qputenv("XDG_CACHE_HOME", m_home.filePath("cache").toUtf8()); qputenv("XDG_CONFIG_HOME", m_home.filePath("config").toUtf8());
        QVERIFY(QDir().mkpath(m_home.filePath("config")));
        QFile dirs(m_home.filePath("config/user-dirs.dirs")); QVERIFY(dirs.open(QIODevice::WriteOnly));
        dirs.write("XDG_MUSIC_DIR=\"" + m_home.filePath("music").toUtf8() + "\"\n");
        qputenv("YUNTING_KEYCHAIN_SERVICE", "yunting-test");
    }
    void init()
    {
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
        QDir(yuntingDownloadsDir()).removeRecursively(); QDir(m_home.filePath("music")).removeRecursively();
        QSettings().remove(QStringLiteral("downloads"));
        m_api = new FakeHttpServer(this); QVERIFY(m_api->listen(QHostAddress::LocalHost));
        m_client = new NcmClient(nullptr, false); m_client->setApiBase(m_api->baseUrl());
    }
    void cleanup() { delete m_client; m_client = nullptr; delete m_api; m_api = nullptr; }

    void storesAndReloadsDuration()
    {
        serveSimpleAudio(910001); DownloadManager first(m_client); QSignalSpy finished(&first, &DownloadManager::finished);
        first.downloadTrack(trackMap(910001, QStringLiteral("下载曲"), QStringLiteral("下载歌手"), 269.0), QStringLiteral("lossless"));
        QVERIFY(waitUntil([&] { return finished.count() > 0; }) && first.downloads().size() == 1
                && first.downloads().at(0).toMap().value("id").toDouble() == 910001.0 && first.downloads().at(0).toMap().value("dur").toDouble() == 269.0
                && first.active().isEmpty() && DownloadManager(m_client).downloads().at(0).toMap().value("dur").toDouble() == 269.0);
    }
    void savesTaggedFileNamedAfterArtistAndTitle()
    {
        const double id = 920001; QByteArray coverQuery; serveSimpleAudio(id, minimalFlac(), 0, &coverQuery);
        DownloadManager m(m_client); QCOMPARE(m.directory(), QUrl::fromLocalFile(m_home.filePath("music")));
        QSignalSpy finished(&m, &DownloadManager::finished); m.downloadTrack(libraryTrack(id)); QVERIFY(waitUntil([&] { return finished.count() > 0; }));
        const QString expected = m_home.filePath(QStringLiteral("music/歌手甲 歌手乙 - 晴天.flac"));
        QVERIFY(finished.at(0).at(1) == expected && m.localPath(id) == expected && musicFiles() == QStringList{QFileInfo(expected).fileName()} && coverQuery == "param=1000y1000");
        TagLib::FileRef file(expected.toLocal8Bit().constData()); QVERIFY(!file.isNull());
        QVERIFY(QString::fromStdString(file.tag()->title().to8Bit(true)) == "晴天" && QString::fromStdString(file.tag()->artist().to8Bit(true)) == "歌手甲 / 歌手乙"
                && QString::fromStdString(file.tag()->album().to8Bit(true)) == "叶惠美");
        const auto pics = file.complexProperties("PICTURE"); QVERIFY(pics.size() == 1u && pics.front()["mimeType"].toString() == TagLib::String("image/jpeg"));
    }
    void nameClashKeepsTheOtherFile()
    {
        const double id = 920002; serveSimpleAudio(id, minimalFlac()); QVERIFY(QDir().mkpath(m_home.filePath("music")));
        QFile other(m_home.filePath(QStringLiteral("music/歌手甲 歌手乙 - 晴天.flac"))); QVERIFY(other.open(QIODevice::WriteOnly)); other.write("not ours"); other.close();
        DownloadManager m(m_client); QSignalSpy finished(&m, &DownloadManager::finished); m.downloadTrack(libraryTrack(id)); QVERIFY(waitUntil([&] { return finished.count() > 0; }));
        QCOMPARE(m.localPath(id), m_home.filePath(QStringLiteral("music/歌手甲 歌手乙 - 晴天 (920002).flac")));
        QVERIFY(other.open(QIODevice::ReadOnly)); QCOMPARE(other.readAll(), QByteArray("not ours"));
    }
    void changedDirectoryTakesNewDownloadsOnly()
    {
        const double first = 920003, second = 920004; serveSimpleAudio(first, minimalFlac());
        DownloadManager m(m_client); QSignalSpy finished(&m, &DownloadManager::finished);
        m.downloadTrack(libraryTrack(first)); QVERIFY(waitUntil([&] { return finished.count() == 1; }));
        const QString firstPath = m.localPath(first), elsewhere = m_home.filePath("elsewhere");
        m.setDirectory(QUrl::fromLocalFile(elsewhere)); QCOMPARE(m.directory(), QUrl::fromLocalFile(elsewhere));
        serveSimpleAudio(second, minimalFlac()); QVariantMap track = libraryTrack(second); track.insert("name", "七里香");
        m.downloadTrack(track); QVERIFY(waitUntil([&] { return finished.count() == 2; }));
        QVERIFY(m.localPath(second).startsWith(elsewhere + u'/') && m.localPath(first) == firstPath && DownloadManager(m_client).directory() == QUrl::fromLocalFile(elsewhere));
        m.setDirectory(QUrl()); QVERIFY(m.directory() == QUrl::fromLocalFile(m_home.filePath("music")) && !QSettings().contains(QStringLiteral("downloads/directory")));
        QDir(elsewhere).removeRecursively();
    }
    void legacyRecordsAndAudioEdgeCases()
    {
        QVERIFY(QDir().mkpath(yuntingDownloadsDir()));
        const QString legacy = yuntingDownloadsDir() + QStringLiteral("/920005.flac");
        QFile audio(legacy); QVERIFY(audio.open(QIODevice::WriteOnly)); audio.write("abcd"); audio.close();
        QFile index(yuntingDownloadsDir() + QStringLiteral("/downloads.json")); QVERIFY(index.open(QIODevice::WriteOnly));
        index.write(compactJson(QJsonArray{QJsonObject{{"id", 920005.0}, {"name", "旧下载"}, {"path", legacy}}, QJsonObject{{"id", 910002.0}, {"name", "旧记录"}}})); index.close();
        DownloadManager loaded(m_client);
        QVERIFY(loaded.isDownloaded(920005) && loaded.localPath(920005) == legacy && loaded.downloads().size() == 2 && loaded.downloads().at(1).toMap().value("dur").toDouble() == 0.0);
        loaded.remove(920005); QVERIFY(!QFile::exists(legacy) && loaded.downloads().size() == 1);
        serveSimpleAudio(920006, "abcd"); QSignalSpy finished(&loaded, &DownloadManager::finished), failed(&loaded, &DownloadManager::failed);
        loaded.downloadTrack(libraryTrack(920006)); QVERIFY(waitUntil([&] { return finished.count() == 1; }) && failed.isEmpty());
        QFile saved(loaded.localPath(920006)); QVERIFY(saved.open(QIODevice::ReadOnly)); QCOMPARE(saved.readAll(), QByteArray("abcd"));
        serveSimpleAudio(910007, "abcd", 500); loaded.download(910007); QVERIFY(waitUntil([&] { return finished.count() == 2; }) && loaded.downloads().last().toMap().value("dur").toDouble() == 0.0);
    }
    void idOnlyDownloadUsesSongDetailDuration()
    {
        const double id = 910003; int details = 0; serveDetailAndAudio(id, nullptr, nullptr, "详情歌", "详情歌手", "详情专辑", &details);
        DownloadManager m(m_client); QSignalSpy finished(&m, &DownloadManager::finished); m.download(id); QVERIFY(waitUntil([&] { return finished.count() > 0; }) && details == 1);
        const QVariantMap r = m.downloads().at(0).toMap();
        QVERIFY(r.value("dur").toDouble() == 215.0 && r.value("name") == "详情歌" && r.value("artist") == "详情歌手");
    }
    void activeListTracksProgressAndClearsOnFinish()
    {
        const double id = 910004; serveChunkedAudio(id, true); DownloadManager m(m_client);
        QSignalSpy activeChanged(&m, &DownloadManager::activeChanged), finished(&m, &DownloadManager::finished);
        m.downloadTrack(trackMap(id, QStringLiteral("进度曲"), QStringLiteral("进度歌手")), QStringLiteral("lossless"));
        QVERIFY(waitUntil([&] { return !m.active().isEmpty(); }));
        const QVariantMap a = m.active().at(0).toMap();
        QVERIFY(a.value("id").toDouble() == id && a.value("name") == "进度曲" && a.value("artist") == "进度歌手" && a.value("level") == "lossless"
                && waitUntil([&] { const auto items = m.active(); return !items.isEmpty() && items.at(0).toMap().value("progress").toDouble() > 0.0 && items.at(0).toMap().value("progress").toDouble() < 1.0; })
                && activeChanged.count() >= 2 && waitUntil([&] { return finished.count() > 0; }) && m.active().isEmpty() && m.downloads().size() == 1);
    }
    void activeListClearsOnFailure()
    {
        const double id = 910005; const QString url = audioUrl(id);
        m_api->socketHandler = [this, id, url](const HttpRequest &req, QTcpSocket *sock) {
            if (req.path == "/api/song/enhance/download/url/v1") FakeHttpServer::sendResponse(sock, 200, compactJson(downloadUrl(id, url)));
            else if (req.path.startsWith("/audio/")) QTimer::singleShot(150, this, [g = QPointer<QTcpSocket>(sock)] { FakeHttpServer::sendResponse(g, 500, "no", "text/plain"); });
            else FakeHttpServer::sendResponse(sock, 404, "not found", "text/plain");
        };
        DownloadManager m(m_client); QSignalSpy failed(&m, &DownloadManager::failed);
        m.downloadTrack(trackMap(id, QStringLiteral("失败曲"), QStringLiteral("失败歌手")), QStringLiteral("lossless"));
        QVERIFY(waitUntil([&] { return !m.active().isEmpty(); }) && waitUntil([&] { return failed.count() > 0; }) && m.active().isEmpty() && m.downloads().isEmpty());
    }
    void activeListClearsOnCancel()
    {
        const double id = 910006; serveChunkedAudio(id, false); DownloadManager m(m_client); QSignalSpy failed(&m, &DownloadManager::failed);
        m.downloadTrack(trackMap(id, QStringLiteral("取消曲"), QStringLiteral("取消歌手")), QStringLiteral("lossless"));
        QVERIFY(waitUntil([&] { return !m.active().isEmpty() && m.active().at(0).toMap().value("progress").toDouble() > 0.0; }));
        m.cancel(id); QVERIFY(m.active().isEmpty() && failed.isEmpty() && m.downloads().isEmpty() && musicFiles().isEmpty());
    }
    void activeListShowsDownloadBeforeUrlAnswer()
    {
        const double id = 910008; QTcpSocket *urlSock = nullptr; serveDetailAndAudio(id, nullptr, &urlSock);
        DownloadManager m(m_client); QSignalSpy finished(&m, &DownloadManager::finished);
        m.downloadTrack(trackMap(id, QStringLiteral("等待曲"), QStringLiteral("等待歌手")), QStringLiteral("lossless"));
        QCOMPARE(m.active().size(), 1); const QVariantMap a = m.active().at(0).toMap();
        QVERIFY(a.value("id").toDouble() == id && a.value("name") == "等待曲" && a.value("level") == "lossless" && a.value("progress").toDouble() == 0.0 && waitUntil([&] { return urlSock != nullptr; }));
        FakeHttpServer::sendResponse(urlSock, 200, compactJson(downloadUrl(id, audioUrl(id)))); QVERIFY(waitUntil([&] { return finished.count() > 0; }));
    }
    void secondStartWhileWaitingForUrlSendsNoSecondRequest()
    {
        const double id = 910009; int urlReqs = 0; QTcpSocket *urlSock = nullptr; serveDetailAndAudio(id, nullptr, &urlSock, "曲", "歌手", "专辑", nullptr, &urlReqs);
        DownloadManager m(m_client); QSignalSpy finished(&m, &DownloadManager::finished); const QVariantMap track = trackMap(id, QStringLiteral("重复曲"), QStringLiteral("重复歌手"));
        m.downloadTrack(track, QStringLiteral("lossless")); QVERIFY(waitUntil([&] { return urlReqs == 1; }));
        m.downloadTrack(track, QStringLiteral("lossless")); m.download(id); QTest::qWait(200); QVERIFY(urlReqs == 1 && m.active().size() == 1);
        FakeHttpServer::sendResponse(urlSock, 200, compactJson(downloadUrl(id, audioUrl(id)))); QVERIFY(waitUntil([&] { return finished.count() > 0; }));
    }
    void cancelWhileWaitingForUrlLeavesNoFileOrRecord()
    {
        const double id = 910010; QTcpSocket *urlSock = nullptr; serveDetailAndAudio(id, nullptr, &urlSock);
        DownloadManager m(m_client); QSignalSpy activeChanged(&m, &DownloadManager::activeChanged), failed(&m, &DownloadManager::failed), finished(&m, &DownloadManager::finished);
        m.downloadTrack(trackMap(id, QStringLiteral("取消等待曲"), QStringLiteral("取消等待歌手")), QStringLiteral("lossless"));
        QVERIFY(waitUntil([&] { return urlSock != nullptr; })); const int before = activeChanged.count(); m.cancel(id);
        QVERIFY(m.active().isEmpty() && activeChanged.count() > before);
        FakeHttpServer::sendResponse(urlSock, 200, compactJson(downloadUrl(id, audioUrl(id)))); QTest::qWait(200);
        QVERIFY(failed.isEmpty() && finished.isEmpty() && m.downloads().isEmpty() && musicFiles().isEmpty() && partFiles().isEmpty());
    }
    void cancelWhileResolvingDetailsSendsNoUrlRequest()
    {
        const double id = 910011; int urlReqs = 0; QTcpSocket *detailSock = nullptr; serveDetailAndAudio(id, &detailSock, nullptr, "曲", "歌手", "专辑", nullptr, &urlReqs);
        DownloadManager m(m_client); QSignalSpy failed(&m, &DownloadManager::failed), finished(&m, &DownloadManager::finished);
        m.download(id); QVERIFY(waitUntil([&] { return detailSock != nullptr; }) && m.active().at(0).toMap().value("progress").toDouble() == 0.0);
        m.cancel(id); QVERIFY(m.active().isEmpty());
        FakeHttpServer::sendResponse(detailSock, 200, compactJson(songDetailJson(id, "取消详情曲", "取消详情歌手", "取消详情专辑"))); QTest::qWait(200);
        QVERIFY(urlReqs == 0 && failed.isEmpty() && finished.isEmpty() && m.downloads().isEmpty() && musicFiles().isEmpty());
    }
    void activeListUpdatesNameWhenDetailsResolve()
    {
        const double id = 910012; QTcpSocket *detailSock = nullptr; serveDetailAndAudio(id, &detailSock);
        DownloadManager m(m_client); QSignalSpy activeChanged(&m, &DownloadManager::activeChanged), finished(&m, &DownloadManager::finished);
        m.download(id); QVERIFY(waitUntil([&] { return detailSock != nullptr; }) && m.active().at(0).toMap().value("name").toString().isEmpty());
        FakeHttpServer::sendResponse(detailSock, 200, compactJson(songDetailJson(id, "补全曲", "补全歌手", "补全专辑")));
        QVERIFY(waitUntil([&] { const auto items = m.active(); return !items.isEmpty() && items.at(0).toMap().value("name") == "补全曲"; })
                && m.active().at(0).toMap().value("artist") == "补全歌手" && activeChanged.count() >= 2 && waitUntil([&] { return finished.count() > 0; }));
    }
    void parsesAndRejectsDownload()
    {
        const auto arr = parseSongDownload({{"code", 200}, {"data", QJsonArray{QJsonObject{{"id", 42}, {"url", "https://cdn.example/a.flac"}, {"size", 1234}, {"br", 999000}, {"md5", "abc"}, {"type", "flac"}, {"level", "lossless"}, {"expi", 1200}}}}});
        QVERIFY2(arr.ok(), qPrintable(arr.error.message));
        QVERIFY(arr.value->id == 42 && arr.value->url == "https://cdn.example/a.flac" && arr.value->size == 1234 && arr.value->type == "flac" && arr.value->level == "lossless" && arr.value->expires == 1200);
        const auto obj = parseSongDownload({{"data", QJsonObject{{"id", 7}, {"url", "https://cdn.example/a.mp3"}, {"size", 1}, {"type", "mp3"}}}});
        QVERIFY2(obj.ok(), qPrintable(obj.error.message)); QVERIFY(obj.value->id == 7 && obj.value->type == "mp3");
        checkParseError(parseSongDownload({{"data", QJsonArray{}}}), {}, QStringLiteral("songDownload.data[0]"));
        checkParseError(parseSongDownload({{"data", QJsonArray{QJsonObject{{"id", 42}, {"url", 7}}}}}), {}, QStringLiteral("songDownload.data[0]"));
    }
};

QTEST_GUILESS_MAIN(DownloadTest)
#include "download_test.moc"
