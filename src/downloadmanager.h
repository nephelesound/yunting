#pragma once
// DownloadManager: signed-URL download -> tagged file in the user's music folder + index record.
// UI-agnostic; QML reads `downloads`/`active` and calls downloadTrack()/remove().
// `active` owns the in-flight truth from start() until finish/failure/cancel.
// The index (yuntingDownloadsDir()/downloads.json) is the only record of where each
// song's file is. Audio streams into a private .part file; once complete it is tagged
// and moved into `directory` as "歌手 - 歌名.ext" off the GUI thread. A changed
// `directory` only affects new downloads. AudioEngine asks localPath() before the network.
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

class NcmClient;
class QFile;
class QNetworkAccessManager;
class QNetworkReply;

class DownloadManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList downloads READ downloads NOTIFY downloadsChanged)
    Q_PROPERTY(QVariantList active READ active NOTIFY activeChanged)
    // 新下载存到哪里。设成空 URL 回到默认（系统「音乐」文件夹，随系统设置变化）；选择存在配置文件里
    Q_PROPERTY(QUrl directory READ directory WRITE setDirectory NOTIFY directoryChanged)
public:
    explicit DownloadManager(NcmClient *client, QObject *parent = nullptr);
    ~DownloadManager() override;

    QVariantList downloads() const { return m_downloads; }
    QVariantList active() const;
    QUrl directory() const { return QUrl::fromLocalFile(directoryPath()); }
    void setDirectory(const QUrl &folder);

    // Start from an already-known track map (name/artist/album/cover are preserved).
    Q_INVOKABLE void downloadTrack(const QVariantMap &track, const QString &level = QStringLiteral("lossless"));
    Q_INVOKABLE void download(double songId, const QString &level = QStringLiteral("lossless"));
    Q_INVOKABLE void cancel(double songId);
    Q_INVOKABLE void remove(double songId);
    Q_INVOKABLE bool isDownloaded(double songId) const;
    Q_INVOKABLE QString localPath(double songId) const;

signals:
    void downloadsChanged();
    void directoryChanged();
    void activeChanged();
    void progress(double songId, qint64 received, qint64 total);
    void finished(double songId, const QString &path);
    void failed(double songId, const QString &message);

private:
    struct Job {
        quint64 token = 0;  // 旧任务已取消又重开后，迟到的回调靠它作废
        QNetworkReply *reply = nullptr;
        QFile *file = nullptr;
        QVariantMap meta;
        QString part;   // 私有目录里的半成品；下完才搬进音乐文件夹
        QString ext;
        qint64 received = 0;
        qint64 total = 0;
    };

    void start(const QVariantMap &track, const QString &level);
    void begin(const QVariantMap &track, const QString &level, quint64 token);
    void fetchCover(qint64 songId, quint64 token);
    void complete(qint64 songId, quint64 token, const QByteArray &cover);
    QString directoryPath() const;
    bool dropJob(qint64 songId, quint64 token);
    void load();
    void save();
    void setDownloads(QVariantList downloads);
    void rebuildIndex();
    int indexOf(double songId) const;

    NcmClient *m_client;
    QNetworkAccessManager *m_network;
    QString m_chosenDirectory;   // 用户选的文件夹；空串表示默认
    QVariantList m_downloads;
    QHash<qint64, int> m_indexById;
    QHash<qint64, Job> m_jobs;
    quint64 m_nextJobToken = 0;
};
