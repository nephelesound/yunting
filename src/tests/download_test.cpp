#include "downloadmanager.h"
#include "downloadpaths.h"
#include "ncmclient.h"
#include "sdk/download.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QPointer>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <functional>

#include <taglib/fileref.h>
#include <taglib/tvariant.h>

using namespace ncm::sdk;

namespace {

// 一个本地假接口：同时扮演 music.163.com（POST 下载地址、GET 歌曲详情）与 CDN。
// 慢速音频由测试自己控制写包时间，用来观察 downloadProgress 与取消。
class FakeApi : public QTcpServer {
public:
    struct Request {
        QByteArray method;
        QByteArray path;
        QByteArray query;
        QByteArray body;
    };

    explicit FakeApi(QObject *parent = nullptr) : QTcpServer(parent)
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *sock = nextPendingConnection()) {
                auto *buffer = new QByteArray;
                connect(sock, &QTcpSocket::readyRead, this, [this, sock, buffer] {
                    buffer->append(sock->readAll());
                    const qsizetype headerEnd = buffer->indexOf("\r\n\r\n");
                    if (headerEnd < 0)
                        return;
                    const QByteArray head = buffer->left(headerEnd);
                    const QByteArray rest = buffer->mid(headerEnd + 4);
                    int contentLength = 0;
                    for (const QByteArray &line : head.split('\n')) {
                        const QByteArray text = line.trimmed();
                        if (text.toLower().startsWith("content-length:"))
                            contentLength = text.mid(15).trimmed().toInt();
                    }
                    if (rest.size() < contentLength)
                        return;
                    buffer->clear();

                    Request request;
                    const QByteArray firstLine = head.left(head.indexOf('\n')).trimmed();
                    const QList<QByteArray> first = firstLine.split(' ');
                    request.method = first.value(0);
                    const QByteArray target = first.value(1);
                    const qsizetype q = target.indexOf('?');
                    request.path = q < 0 ? target : target.left(q);
                    request.query = q < 0 ? QByteArray() : target.mid(q + 1);
                    request.body = rest.left(contentLength);
                    requests.append(request);

                    if (handler)
                        handler(request, sock);
                    else
                        respond(sock, 404, "not found", "text/plain");
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QTcpSocket::deleteLater);
                connect(sock, &QTcpSocket::disconnected, this, [buffer] { delete buffer; });
            }
        });
    }

    static void respond(QTcpSocket *sock, int status, const QByteArray &body,
                        const QByteArray &type = "application/json")
    {
        if (!sock)
            return;
        sock->write("HTTP/1.1 " + QByteArray::number(status)
                    + " x\r\nContent-Type: " + type
                    + "\r\nContent-Length: " + QByteArray::number(body.size())
                    + "\r\nConnection: close\r\n\r\n" + body);
        sock->flush();
        sock->disconnectFromHost();
    }

    static void respondJson(QTcpSocket *sock, int status, const QJsonObject &object)
    {
        respond(sock, status,
                QJsonDocument(object).toJson(QJsonDocument::Compact));
    }

    std::function<void(const Request &, QTcpSocket *)> handler;
    QList<Request> requests;
};

bool waitFor(const std::function<bool()> &condition, int timeoutMs = 5000)
{
    QDeadlineTimer deadline(timeoutMs);
    while (!condition() && !deadline.hasExpired())
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return condition();
}

} // namespace

class DownloadTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_home;
    FakeApi *m_api = nullptr;
    NcmClient *m_client = nullptr;

    static QString audioUrl(const FakeApi &api, double songId)
    {
        return QStringLiteral("http://127.0.0.1:%1/audio/%2.flac")
            .arg(api.serverPort())
            .arg(songId, 0, 'f', 0);
    }

    QStringList musicFiles() const
    {
        return QDir(m_home.filePath("music")).entryList(QDir::Files);
    }

    // 下到一半的文件在私有目录里，从不出现在音乐文件夹
    static QStringList partFiles()
    {
        return QDir(yuntingDownloadsDir()).entryList(QStringList{QStringLiteral("*.part")}, QDir::Files);
    }

    // 最小的合法 FLAC（只有 STREAMINFO）：TagLib 认得，标签能写进去
    static QByteArray minimalFlac()
    {
        QByteArray info(34, '\0');
        info[0] = 0x10; info[2] = 0x10;   // 最小 / 最大块 4096
        const quint64 packed = (quint64(44100) << 44) | (quint64(1) << 41) | (quint64(15) << 36);
        for (int i = 0; i < 8; ++i)
            info[10 + i] = char(packed >> (56 - 8 * i));
        return QByteArray("fLaC\x80\x00\x00\x22", 8) + info;
    }

    // 下载地址 / 音频 / 封面三条路由；封面请求的查询串记在 coverQuery
    void serveLibrary(double songId, QByteArray *coverQuery = nullptr)
    {
        const QString url = audioUrl(*m_api, songId);
        m_api->handler = [songId, url, coverQuery](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1") {
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            } else if (request.path.startsWith("/audio/")) {
                FakeApi::respond(sock, 200, minimalFlac(), "audio/flac");
            } else if (request.path == "/cover.jpg") {
                if (coverQuery)
                    *coverQuery = request.query;
                FakeApi::respond(sock, 200, QByteArray("\xff\xd8\xff\xe0" "fakejpeg", 12), "image/jpeg");
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };
    }

    QVariantMap libraryTrack(double songId) const
    {
        return QVariantMap{
            {"id", songId},
            {"name", "晴天"},
            {"artist", "歌手甲 / 歌手乙"},
            {"album", "叶惠美"},
            {"cover", QStringLiteral("http://127.0.0.1:%1/cover.jpg?param=120y120").arg(m_api->serverPort())},
            {"dur", 269.0},
        };
    }

    static QJsonObject downloadUrl(double songId, const QString &url)
    {
        return QJsonObject{
            {"code", 200},
            {"data", QJsonArray{QJsonObject{
                {"id", songId},
                {"url", url},
                {"size", 4},
                {"type", "flac"},
                {"level", "lossless"},
            }}},
        };
    }

private slots:
    void initTestCase()
    {
        qputenv("XDG_DATA_HOME", m_home.filePath("data").toUtf8());
        qputenv("XDG_CACHE_HOME", m_home.filePath("cache").toUtf8());
        // 下载写进「音乐」文件夹：指到临时目录，测试碰不到真实的 ~/Music
        qputenv("XDG_CONFIG_HOME", m_home.filePath("config").toUtf8());
        QVERIFY(QDir().mkpath(m_home.filePath("config")));
        QFile dirs(m_home.filePath("config/user-dirs.dirs"));
        QVERIFY(dirs.open(QIODevice::WriteOnly));
        dirs.write("XDG_MUSIC_DIR=\"" + m_home.filePath("music").toUtf8() + "\"\n");
        qputenv("YUNTING_KEYCHAIN_SERVICE", "yunting-test");
    }

    void init()
    {
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
        QDir(yuntingDownloadsDir()).removeRecursively();
        QDir(m_home.filePath("music")).removeRecursively();
        QSettings().remove(QStringLiteral("downloads"));

        m_api = new FakeApi(this);
        QVERIFY(m_api->listen(QHostAddress::LocalHost));
        m_client = new NcmClient(nullptr, false);
        m_client->setApiBase(QStringLiteral("http://127.0.0.1:%1/").arg(m_api->serverPort()));
    }

    void cleanup()
    {
        delete m_client;
        m_client = nullptr;
        delete m_api;
        m_api = nullptr;
    }

    void storesAndReloadsDuration()
    {
        const double songId = 910001;
        const QString url = audioUrl(*m_api, songId);
        m_api->handler = [songId, url](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1")
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            else if (request.path.startsWith("/audio/"))
                FakeApi::respond(sock, 200, "abcd", "audio/flac");
            else
                FakeApi::respond(sock, 404, "not found", "text/plain");
        };

        DownloadManager first(m_client);
        QSignalSpy finished(&first, &DownloadManager::finished);
        first.downloadTrack(QVariantMap{
                                {"id", songId},
                                {"name", "下载曲"},
                                {"artist", "下载歌手"},
                                {"dur", 269.0},
                            },
                            QStringLiteral("lossless"));
        QVERIFY(waitFor([&] { return finished.count() > 0; }));
        QCOMPARE(first.downloads().size(), 1);
        const QVariantMap record = first.downloads().at(0).toMap();
        QCOMPARE(record.value("id").toDouble(), songId);
        QCOMPARE(record.value("dur").toDouble(), 269.0);
        QVERIFY(first.active().isEmpty());

        DownloadManager reloaded(m_client);
        QCOMPARE(reloaded.downloads().size(), 1);
        QCOMPARE(reloaded.downloads().at(0).toMap().value("dur").toDouble(), 269.0);
    }

    void savesTaggedFileNamedAfterArtistAndTitle()
    {
        const double songId = 920001;
        QByteArray coverQuery;
        serveLibrary(songId, &coverQuery);

        DownloadManager manager(m_client);
        QCOMPARE(manager.directory(), QUrl::fromLocalFile(m_home.filePath("music")));
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.downloadTrack(libraryTrack(songId));
        QVERIFY(waitFor([&] { return finished.count() > 0; }));

        // 歌手之间的 " / " 不能成为路径分隔符
        const QString expected = m_home.filePath(QStringLiteral("music/歌手甲 歌手乙 - 晴天.flac"));
        QCOMPARE(finished.at(0).at(1).toString(), expected);
        QCOMPARE(manager.localPath(songId), expected);
        QCOMPARE(musicFiles(), QStringList{QFileInfo(expected).fileName()});
        // 列表用的小图换成 1000 见方
        QCOMPARE(coverQuery, QByteArray("param=1000y1000"));

        TagLib::FileRef file(expected.toLocal8Bit().constData());
        QVERIFY(!file.isNull());
        QCOMPARE(QString::fromStdString(file.tag()->title().to8Bit(true)), QStringLiteral("晴天"));
        QCOMPARE(QString::fromStdString(file.tag()->artist().to8Bit(true)), QStringLiteral("歌手甲 / 歌手乙"));
        QCOMPARE(QString::fromStdString(file.tag()->album().to8Bit(true)), QStringLiteral("叶惠美"));
        const auto pictures = file.complexProperties("PICTURE");
        QCOMPARE(pictures.size(), 1u);
        QCOMPARE(pictures.front()["mimeType"].toString(), TagLib::String("image/jpeg"));
    }

    void nameClashKeepsTheOtherFile()
    {
        const double songId = 920002;
        serveLibrary(songId);
        const QString theirs = m_home.filePath(QStringLiteral("music/歌手甲 歌手乙 - 晴天.flac"));
        QVERIFY(QDir().mkpath(m_home.filePath("music")));
        QFile other(theirs);
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.write("not ours");
        other.close();

        DownloadManager manager(m_client);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.downloadTrack(libraryTrack(songId));
        QVERIFY(waitFor([&] { return finished.count() > 0; }));

        QCOMPARE(manager.localPath(songId),
                 m_home.filePath(QStringLiteral("music/歌手甲 歌手乙 - 晴天 (920002).flac")));
        QVERIFY(other.open(QIODevice::ReadOnly));
        QCOMPARE(other.readAll(), QByteArray("not ours"));
    }

    void changedDirectoryTakesNewDownloadsOnly()
    {
        const double first = 920003;
        serveLibrary(first);
        DownloadManager manager(m_client);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.downloadTrack(libraryTrack(first));
        QVERIFY(waitFor([&] { return finished.count() == 1; }));
        const QString firstPath = manager.localPath(first);

        const QString elsewhere = m_home.filePath("elsewhere");
        manager.setDirectory(QUrl::fromLocalFile(elsewhere));
        QCOMPARE(manager.directory(), QUrl::fromLocalFile(elsewhere));
        const double second = 920004;
        serveLibrary(second);
        QVariantMap track = libraryTrack(second);
        track.insert("name", "七里香");
        manager.downloadTrack(track);
        QVERIFY(waitFor([&] { return finished.count() == 2; }));

        QVERIFY(manager.localPath(second).startsWith(elsewhere + QLatin1Char('/')));
        QCOMPARE(manager.localPath(first), firstPath);
        // 选择存进配置文件，下次启动还在
        QCOMPARE(DownloadManager(m_client).directory(), QUrl::fromLocalFile(elsewhere));
        // 回到默认时不把默认路径写死：系统「音乐」文件夹以后变了也跟着变
        manager.setDirectory(QUrl());
        QCOMPARE(manager.directory(), QUrl::fromLocalFile(m_home.filePath("music")));
        QVERIFY(!QSettings().contains(QStringLiteral("downloads/directory")));
        QDir(elsewhere).removeRecursively();
    }

    void legacyRecordPlaysFromItsRecordedPath()
    {
        // 0.6.41 及以前的下载：文件按 id 命名，放在数据目录里；记录里的 path 指向它
        const double songId = 920005;
        QVERIFY(QDir().mkpath(yuntingDownloadsDir()));
        const QString legacy = yuntingDownloadsDir() + QStringLiteral("/920005.flac");
        QFile audio(legacy);
        QVERIFY(audio.open(QIODevice::WriteOnly));
        audio.write("abcd");
        audio.close();
        QFile index(yuntingDownloadsDir() + QStringLiteral("/downloads.json"));
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.write(QJsonDocument(QJsonArray{QJsonObject{
                                      {"id", songId}, {"name", "旧下载"}, {"path", legacy},
                                  }})
                        .toJson(QJsonDocument::Compact));
        index.close();

        DownloadManager manager(m_client);
        QVERIFY(manager.isDownloaded(songId));
        QCOMPARE(manager.localPath(songId), legacy);
        manager.remove(songId);
        QVERIFY(!QFile::exists(legacy));
        QVERIFY(manager.downloads().isEmpty());
    }

    void cancelWhileFetchingCoverLeavesNoFile()
    {
        const double songId = 920007;
        const QString url = audioUrl(*m_api, songId);
        bool coverAsked = false;
        m_api->handler = [&coverAsked, songId, url](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1")
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            else if (request.path.startsWith("/audio/"))
                FakeApi::respond(sock, 200, minimalFlac(), "audio/flac");
            else if (request.path == "/cover.jpg")
                coverAsked = true;   // 不回：封面一直在路上
            else
                FakeApi::respond(sock, 404, "not found", "text/plain");
        };
        DownloadManager manager(m_client);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.downloadTrack(libraryTrack(songId));
        QVERIFY(waitFor([&] { return coverAsked; }));
        QCOMPARE(manager.active().size(), 1);   // 取封面仍算在途

        manager.cancel(songId);
        QVERIFY(manager.active().isEmpty());
        QVERIFY(musicFiles().isEmpty());
        QVERIFY(partFiles().isEmpty());
        QTest::qWait(50);
        QCOMPARE(finished.count(), 0);
        QVERIFY(manager.downloads().isEmpty());
    }

    void unreadableAudioStillCompletes()
    {
        // 标签写不进去（格式认不出）不算失败：文件照样存下、能放
        const double songId = 920006;
        const QString url = audioUrl(*m_api, songId);
        m_api->handler = [songId, url](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1")
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            else if (request.path.startsWith("/audio/"))
                FakeApi::respond(sock, 200, "abcd", "audio/flac");
            else
                FakeApi::respond(sock, 404, "not found", "text/plain");
        };
        DownloadManager manager(m_client);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        QSignalSpy failed(&manager, &DownloadManager::failed);
        manager.downloadTrack(libraryTrack(songId));   // 封面 404
        QVERIFY(waitFor([&] { return finished.count() > 0; }));
        QCOMPARE(failed.count(), 0);
        QFile file(manager.localPath(songId));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("abcd"));
    }

    void legacyRecordWithoutDurationLoadsZero()
    {
        const double songId = 910002;
        QVERIFY(QDir().mkpath(yuntingDownloadsDir()));
        QFile file(yuntingDownloadsDir() + QStringLiteral("/downloads.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(QJsonArray{QJsonObject{
                                     {"id", songId},
                                     {"name", "旧记录"},
                                 }})
                       .toJson(QJsonDocument::Compact));
        file.close();

        DownloadManager manager(m_client);
        QCOMPARE(manager.downloads().size(), 1);
        const QVariantMap record = manager.downloads().at(0).toMap();
        QVERIFY(record.contains(QStringLiteral("dur")));
        QCOMPARE(record.value("dur").toDouble(), 0.0);
    }

    void idOnlyDownloadUsesSongDetailDuration()
    {
        const double songId = 910003;
        const QString url = audioUrl(*m_api, songId);
        int detailRequests = 0;
        m_api->handler = [&detailRequests, songId, url](const FakeApi::Request &request,
                                                        QTcpSocket *sock) {
            if (request.path == "/api/v3/song/detail") {
                ++detailRequests;
                FakeApi::respondJson(sock, 200, QJsonObject{
                    {"code", 200},
                    {"songs", QJsonArray{QJsonObject{
                        {"id", songId},
                        {"name", "详情歌"},
                        {"dt", 215000.0},
                        {"ar", QJsonArray{QJsonObject{{"id", 7}, {"name", "详情歌手"}}}},
                        {"al", QJsonObject{{"id", 8}, {"name", "详情专辑"}}},
                    }}},
                    {"privileges", QJsonArray{}},
                });
            } else if (request.path == "/api/song/enhance/download/url/v1") {
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            } else if (request.path.startsWith("/audio/")) {
                FakeApi::respond(sock, 200, "abcd", "audio/flac");
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };

        DownloadManager manager(m_client);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.download(songId);
        QVERIFY(waitFor([&] { return finished.count() > 0; }));

        QCOMPARE(detailRequests, 1);
        QCOMPARE(manager.downloads().size(), 1);
        const QVariantMap record = manager.downloads().at(0).toMap();
        QCOMPARE(record.value("dur").toDouble(), 215.0);
        QCOMPARE(record.value("name").toString(), QStringLiteral("详情歌"));
        QCOMPARE(record.value("artist").toString(), QStringLiteral("详情歌手"));
    }

    void idOnlyDownloadSurvivesDetailFailure()
    {
        const double songId = 910007;
        const QString url = audioUrl(*m_api, songId);
        m_api->handler = [songId, url](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/v3/song/detail")
                FakeApi::respond(sock, 500, "no", "text/plain");
            else if (request.path == "/api/song/enhance/download/url/v1")
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            else if (request.path.startsWith("/audio/"))
                FakeApi::respond(sock, 200, "abcd", "audio/flac");
            else
                FakeApi::respond(sock, 404, "not found", "text/plain");
        };

        DownloadManager manager(m_client);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.download(songId);
        QVERIFY(waitFor([&] { return finished.count() > 0; }));
        QCOMPARE(manager.downloads().size(), 1);
        QCOMPARE(manager.downloads().at(0).toMap().value("dur").toDouble(), 0.0);
    }

    void activeListTracksProgressAndClearsOnFinish()
    {
        const double songId = 910004;
        const QString url = audioUrl(*m_api, songId);
        m_api->handler = [this, songId, url](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1") {
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            } else if (request.path.startsWith("/audio/")) {
                // 分三块慢慢写：中间态 progress 必须落在 (0,1) 而不是 0 或 1
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: audio/flac\r\n"
                            "Content-Length: 24576\r\nConnection: close\r\n\r\n");
                sock->write(QByteArray(8192, 'a'));
                sock->flush();
                QPointer<QTcpSocket> guard(sock);
                QTimer::singleShot(100, this, [guard] {
                    if (guard) {
                        guard->write(QByteArray(8192, 'b'));
                        guard->flush();
                    }
                });
                QTimer::singleShot(200, this, [guard] {
                    if (!guard)
                        return;
                    guard->write(QByteArray(8192, 'c'));
                    guard->flush();
                    guard->disconnectFromHost();
                });
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };

        DownloadManager manager(m_client);
        QSignalSpy activeChanged(&manager, &DownloadManager::activeChanged);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.downloadTrack(QVariantMap{
                                  {"id", songId},
                                  {"name", "进度曲"},
                                  {"artist", "进度歌手"},
                                  {"dur", 3.0},
                              },
                              QStringLiteral("lossless"));

        QVERIFY(waitFor([&] { return !manager.active().isEmpty(); }));
        const QVariantMap active = manager.active().at(0).toMap();
        QCOMPARE(active.value("id").toDouble(), songId);
        QCOMPARE(active.value("name").toString(), QStringLiteral("进度曲"));
        QCOMPARE(active.value("artist").toString(), QStringLiteral("进度歌手"));
        QCOMPARE(active.value("level").toString(), QStringLiteral("lossless"));
        QVERIFY(active.value("progress").toDouble() >= 0.0);
        QVERIFY(active.value("progress").toDouble() <= 1.0);

        QVERIFY(waitFor([&] {
            const QVariantList items = manager.active();
            if (items.isEmpty())
                return false;
            const double progress = items.at(0).toMap().value("progress").toDouble();
            return progress > 0.0 && progress < 1.0;
        }));
        QVERIFY(activeChanged.count() >= 2);

        QVERIFY(waitFor([&] { return finished.count() > 0; }));
        QVERIFY(manager.active().isEmpty());
        QCOMPARE(manager.downloads().size(), 1);
    }

    void activeListClearsOnFailure()
    {
        const double songId = 910005;
        const QString url = audioUrl(*m_api, songId);
        m_api->handler = [this, songId, url](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1") {
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            } else if (request.path.startsWith("/audio/")) {
                QPointer<QTcpSocket> guard(sock);
                QTimer::singleShot(150, this, [guard] {
                    FakeApi::respond(guard, 500, "no", "text/plain");
                });
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };

        DownloadManager manager(m_client);
        QSignalSpy failed(&manager, &DownloadManager::failed);
        manager.downloadTrack(QVariantMap{
                                  {"id", songId},
                                  {"name", "失败曲"},
                                  {"artist", "失败歌手"},
                                  {"dur", 3.0},
                              },
                              QStringLiteral("lossless"));

        QVERIFY(waitFor([&] { return !manager.active().isEmpty(); }));
        QVERIFY(waitFor([&] { return failed.count() > 0; }));
        QVERIFY(manager.active().isEmpty());
        QVERIFY(manager.downloads().isEmpty());
    }

    void activeListClearsOnCancel()
    {
        const double songId = 910006;
        const QString url = audioUrl(*m_api, songId);
        m_api->handler = [this, songId, url](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1") {
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            } else if (request.path.startsWith("/audio/")) {
                // 写到一半就停住：任务仍在 streaming，测试在中途取消
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: audio/flac\r\n"
                            "Content-Length: 24576\r\nConnection: close\r\n\r\n");
                sock->write(QByteArray(8192, 'a'));
                sock->flush();
                QPointer<QTcpSocket> guard(sock);
                QTimer::singleShot(100, this, [guard] {
                    if (guard) {
                        guard->write(QByteArray(8192, 'b'));
                        guard->flush();
                    }
                });
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };

        DownloadManager manager(m_client);
        QSignalSpy failed(&manager, &DownloadManager::failed);
        manager.downloadTrack(QVariantMap{
                                  {"id", songId},
                                  {"name", "取消曲"},
                                  {"artist", "取消歌手"},
                                  {"dur", 3.0},
                              },
                              QStringLiteral("lossless"));

        QVERIFY(waitFor([&] {
            const QVariantList items = manager.active();
            return !items.isEmpty()
                && items.at(0).toMap().value("progress").toDouble() > 0.0;
        }));
        manager.cancel(songId);
        QVERIFY(manager.active().isEmpty());
        // 用户自己取消不是失败：调用方已知道结果，不能再收到 failed
        QCOMPARE(failed.count(), 0);
        QVERIFY(manager.downloads().isEmpty());
        QVERIFY(musicFiles().isEmpty());
    }

    void activeListShowsDownloadBeforeUrlAnswer()
    {
        const double songId = 910008;
        const QString url = audioUrl(*m_api, songId);
        bool urlRequested = false;
        QTcpSocket *urlSocket = nullptr;
        m_api->handler = [&](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1") {
                urlRequested = true;
                urlSocket = sock;
            } else if (request.path.startsWith("/audio/")) {
                FakeApi::respond(sock, 200, "abcd", "audio/flac");
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };

        DownloadManager manager(m_client);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.downloadTrack(QVariantMap{
                                  {"id", songId},
                                  {"name", "等待曲"},
                                  {"artist", "等待歌手"},
                                  {"dur", 3.0},
                              },
                              QStringLiteral("lossless"));

        // 地址请求还没回：任务已在 active 里，进度 0
        QCOMPARE(manager.active().size(), 1);
        const QVariantMap active = manager.active().at(0).toMap();
        QCOMPARE(active.value("id").toDouble(), songId);
        QCOMPARE(active.value("name").toString(), QStringLiteral("等待曲"));
        QCOMPARE(active.value("artist").toString(), QStringLiteral("等待歌手"));
        QCOMPARE(active.value("level").toString(), QStringLiteral("lossless"));
        QCOMPARE(active.value("progress").toDouble(), 0.0);
        QVERIFY(waitFor([&] { return urlRequested; }));
        QCOMPARE(manager.active().size(), 1);

        FakeApi::respondJson(urlSocket, 200, downloadUrl(songId, url));
        QVERIFY(waitFor([&] { return finished.count() > 0; }));
    }

    void secondStartWhileWaitingForUrlSendsNoSecondRequest()
    {
        const double songId = 910009;
        const QString url = audioUrl(*m_api, songId);
        int urlRequests = 0;
        QTcpSocket *urlSocket = nullptr;
        m_api->handler = [&](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1") {
                ++urlRequests;
                urlSocket = sock;
            } else if (request.path.startsWith("/audio/")) {
                FakeApi::respond(sock, 200, "abcd", "audio/flac");
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };

        DownloadManager manager(m_client);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        const QVariantMap track{
            {"id", songId},
            {"name", "重复曲"},
            {"artist", "重复歌手"},
            {"dur", 3.0},
        };
        manager.downloadTrack(track, QStringLiteral("lossless"));
        QVERIFY(waitFor([&] { return urlRequests == 1; }));

        manager.downloadTrack(track, QStringLiteral("lossless"));
        manager.download(songId);
        QTest::qWait(200);

        QCOMPARE(urlRequests, 1);
        QCOMPARE(manager.active().size(), 1);

        FakeApi::respondJson(urlSocket, 200, downloadUrl(songId, url));
        QVERIFY(waitFor([&] { return finished.count() > 0; }));
    }

    void cancelWhileWaitingForUrlLeavesNoFileOrRecord()
    {
        const double songId = 910010;
        const QString url = audioUrl(*m_api, songId);
        bool urlRequested = false;
        QTcpSocket *urlSocket = nullptr;
        m_api->handler = [&](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/song/enhance/download/url/v1") {
                urlRequested = true;
                urlSocket = sock;
            } else if (request.path.startsWith("/audio/")) {
                FakeApi::respond(sock, 200, "abcd", "audio/flac");
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };

        DownloadManager manager(m_client);
        QSignalSpy activeChanged(&manager, &DownloadManager::activeChanged);
        QSignalSpy failed(&manager, &DownloadManager::failed);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.downloadTrack(QVariantMap{
                                  {"id", songId},
                                  {"name", "取消等待曲"},
                                  {"artist", "取消等待歌手"},
                                  {"dur", 3.0},
                              },
                              QStringLiteral("lossless"));
        QVERIFY(waitFor([&] { return urlRequested; }));
        const int changesBeforeCancel = activeChanged.count();

        manager.cancel(songId);
        QVERIFY(manager.active().isEmpty());
        QVERIFY(activeChanged.count() > changesBeforeCancel);

        // 迟到的地址回复不能复活任务
        FakeApi::respondJson(urlSocket, 200, downloadUrl(songId, url));
        QTest::qWait(200);

        QCOMPARE(failed.count(), 0);
        QCOMPARE(finished.count(), 0);
        QVERIFY(manager.downloads().isEmpty());
        QVERIFY(musicFiles().isEmpty());
        QVERIFY(partFiles().isEmpty());
    }

    void cancelWhileResolvingDetailsSendsNoUrlRequest()
    {
        const double songId = 910011;
        const QString url = audioUrl(*m_api, songId);
        int detailRequests = 0;
        int urlRequests = 0;
        QTcpSocket *detailSocket = nullptr;
        m_api->handler = [&](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/v3/song/detail") {
                ++detailRequests;
                detailSocket = sock;
            } else if (request.path == "/api/song/enhance/download/url/v1") {
                ++urlRequests;
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            } else if (request.path.startsWith("/audio/")) {
                FakeApi::respond(sock, 200, "abcd", "audio/flac");
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };

        DownloadManager manager(m_client);
        QSignalSpy failed(&manager, &DownloadManager::failed);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.download(songId);
        QVERIFY(waitFor([&] { return detailRequests == 1; }));
        QCOMPARE(manager.active().size(), 1);
        QCOMPARE(manager.active().at(0).toMap().value("progress").toDouble(), 0.0);

        manager.cancel(songId);
        QVERIFY(manager.active().isEmpty());

        // 详情迟到也不能继续取地址、落盘或记一条下载
        FakeApi::respondJson(detailSocket, 200, QJsonObject{
            {"code", 200},
            {"songs", QJsonArray{QJsonObject{
                {"id", songId},
                {"name", "取消详情曲"},
                {"dt", 215000.0},
                {"ar", QJsonArray{QJsonObject{{"id", 7}, {"name", "取消详情歌手"}}}},
                {"al", QJsonObject{{"id", 8}, {"name", "取消详情专辑"}}},
            }}},
            {"privileges", QJsonArray{}},
        });
        QTest::qWait(200);

        QCOMPARE(urlRequests, 0);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(finished.count(), 0);
        QVERIFY(manager.downloads().isEmpty());
        QVERIFY(musicFiles().isEmpty());
    }

    void activeListUpdatesNameWhenDetailsResolve()
    {
        const double songId = 910012;
        const QString url = audioUrl(*m_api, songId);
        bool detailRequested = false;
        QTcpSocket *detailSocket = nullptr;
        m_api->handler = [&](const FakeApi::Request &request, QTcpSocket *sock) {
            if (request.path == "/api/v3/song/detail") {
                detailRequested = true;
                detailSocket = sock;
            } else if (request.path == "/api/song/enhance/download/url/v1") {
                FakeApi::respondJson(sock, 200, downloadUrl(songId, url));
            } else if (request.path.startsWith("/audio/")) {
                FakeApi::respond(sock, 200, "abcd", "audio/flac");
            } else {
                FakeApi::respond(sock, 404, "not found", "text/plain");
            }
        };

        DownloadManager manager(m_client);
        QSignalSpy activeChanged(&manager, &DownloadManager::activeChanged);
        QSignalSpy finished(&manager, &DownloadManager::finished);
        manager.download(songId);
        QVERIFY(waitFor([&] { return detailRequested; }));
        QCOMPARE(manager.active().size(), 1);
        QVERIFY(manager.active().at(0).toMap().value("name").toString().isEmpty());

        FakeApi::respondJson(detailSocket, 200, QJsonObject{
            {"code", 200},
            {"songs", QJsonArray{QJsonObject{
                {"id", songId},
                {"name", "补全曲"},
                {"dt", 215000.0},
                {"ar", QJsonArray{QJsonObject{{"id", 7}, {"name", "补全歌手"}}}},
                {"al", QJsonObject{{"id", 8}, {"name", "补全专辑"}}},
            }}},
            {"privileges", QJsonArray{}},
        });
        QVERIFY(waitFor([&] {
            const QVariantList items = manager.active();
            return !items.isEmpty()
                && items.at(0).toMap().value("name").toString() == QStringLiteral("补全曲");
        }));
        QCOMPARE(manager.active().at(0).toMap().value("artist").toString(),
                 QStringLiteral("补全歌手"));
        // 开始 + 详情补全，两次都让 active 的读法变了
        QVERIFY(activeChanged.count() >= 2);
        QVERIFY(waitFor([&] { return finished.count() > 0; }));
    }

    void parsesDownload()
    {
        const QJsonObject root{
            {"code", 200},
            {"data", QJsonArray{QJsonObject{
                {"id", 42}, {"url", "https://cdn.example/a.flac"}, {"size", 1234},
                {"br", 999000}, {"md5", "abc"}, {"type", "flac"}, {"level", "lossless"},
                {"expi", 1200},
            }}},
        };
        const auto parsed = parseSongDownload(root);
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        QCOMPARE(parsed.value->id, qint64(42));
        QCOMPARE(parsed.value->url, QStringLiteral("https://cdn.example/a.flac"));
        QCOMPARE(parsed.value->size, qint64(1234));
        QCOMPARE(parsed.value->type, QStringLiteral("flac"));
        QCOMPARE(parsed.value->level, QStringLiteral("lossless"));
        QCOMPARE(parsed.value->expires, qint64(1200));
    }

    void parsesObjectData()
    {
        const auto parsed = parseSongDownload(QJsonObject{
            {"data", QJsonObject{{"id", 7}, {"url", "https://cdn.example/a.mp3"},
                                 {"size", 1}, {"type", "mp3"}}},
        });
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        QCOMPARE(parsed.value->id, qint64(7));
        QCOMPARE(parsed.value->type, QStringLiteral("mp3"));
    }

    void emptyDataIsParseError()
    {
        const auto parsed = parseSongDownload(QJsonObject{{"data", QJsonArray{}}});
        QVERIFY(!parsed.ok());
        QCOMPARE(parsed.error.kind, ErrorKind::Parse);
    }

    void wrongTypeIsParseError()
    {
        const auto parsed = parseSongDownload(QJsonObject{
            {"data", QJsonArray{QJsonObject{{"id", 42}, {"url", 7}}}},
        });
        QVERIFY(!parsed.ok());
        QCOMPARE(parsed.error.kind, ErrorKind::Parse);
        QVERIFY(parsed.error.path.contains(QStringLiteral("data[0]")));
    }
};

QTEST_GUILESS_MAIN(DownloadTest)
#include "download_test.moc"
