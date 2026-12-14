#include "downloadmanager.h"

#include "audiotags.h"
#include "downloadpaths.h"
#include "ncmclient.h"
#include "sdk/download.h"
#include "sdk/track.h"
#include "sdk/track_service.h"

#include <QDateTime>
#include <QDebug>
#include <QFutureWatcher>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>
#include <QUrl>
#include <algorithm>
#include <utility>

namespace {
constexpr int DownloadTimeoutMs = 30 * 1000;
constexpr int CoverTimeoutMs = 10 * 1000;
const QString DirectoryKey = QStringLiteral("downloads/directory");

qint64 variantId(const QVariant &value)
{
    bool ok = false;
    const qint64 id = value.toLongLong(&ok);
    return ok ? id : static_cast<qint64>(qRound64(value.toDouble()));
}

QVariantMap normalizeTrack(const QVariantMap &track)
{
    QVariantMap meta;
    meta.insert(QStringLiteral("id"), static_cast<double>(variantId(track.value(QStringLiteral("id")))));
    meta.insert(QStringLiteral("name"), track.value(QStringLiteral("name")).toString());
    meta.insert(QStringLiteral("artist"), track.value(QStringLiteral("artist")).toString());
    meta.insert(QStringLiteral("album"), track.value(QStringLiteral("album")).toString());
    meta.insert(QStringLiteral("cover"), track.value(QStringLiteral("cover")).toString());
    meta.insert(QStringLiteral("dur"), track.value(QStringLiteral("dur")).toDouble());
    return meta;
}

QString defaultDirectory()
{
    const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    return music.isEmpty() ? QDir::homePath() : music;
}

QString safeExtension(const QString &type)
{
    QString ext = type.toLower();
    if (ext.startsWith(u'.'))
        ext.remove(0, 1);
    for (QChar c : std::as_const(ext)) {
        if (!c.isLetterOrNumber())
            return QStringLiteral("mp3");
    }
    return ext.isEmpty() ? QStringLiteral("mp3") : ext;
}

// 「歌手 - 歌名」：去掉文件系统与常见文件管理器不接受的字符（歌手之间的 " / " 也在内），
// 去掉开头的点（否则成了隐藏文件），按 UTF-8 字节截到 200 以内（多数文件系统上限 255）
QString libraryBaseName(const QVariantMap &meta)
{
    const QString name = meta.value(QStringLiteral("name")).toString().trimmed();
    const QString artist = meta.value(QStringLiteral("artist")).toString().trimmed();
    QString base = artist.isEmpty() || name.isEmpty() ? artist + name : artist + QStringLiteral(" - ") + name;
    static const QRegularExpression unsafe(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]"));
    base.replace(unsafe, QStringLiteral(" "));
    base = base.simplified();
    while (base.startsWith(u'.'))
        base.remove(0, 1);
    while (base.toUtf8().size() > 200)
        base.chop(base.size() >= 2 && base.back().isLowSurrogate() ? 2 : 1);   // 不切开 emoji 这类代理对
    return base.trimmed();
}

// 新文件的完整路径：「歌手 - 歌名.ext」空着就用它；被占了（同名的另一首歌、或用户自己的文件）
// 就在名字里带上歌曲 id。带 id 的名字若已存在，那只能是同一首歌以前的文件，可以替换
QString libraryPath(const QString &directory, const QVariantMap &meta, qint64 songId, const QString &ext)
{
    const QDir dir(directory);
    const QString base = libraryBaseName(meta);
    const QString id = QString::number(songId);
    const QString plain = dir.filePath(base + QLatin1Char('.') + ext);
    if (base.isEmpty())
        return dir.filePath(id + QLatin1Char('.') + ext);
    if (!QFileInfo::exists(plain))
        return plain;
    return dir.filePath(base + QStringLiteral(" (") + id + QStringLiteral(").") + ext);
}

// 在工作线程里跑：写标签，再把 .part 搬进音乐文件夹（不同文件系统时 rename 退回复制，可能要几秒）。
// 返回最终路径，失败返回空串（.part 已删）。标签写不上不算失败：文件照样能放
QString moveIntoLibrary(const QString &part, const QString &directory, const QVariantMap &meta,
                        qint64 songId, const QString &ext, const QByteArray &cover)
{
    const TrackTags tags{
        meta.value(QStringLiteral("name")).toString(),
        meta.value(QStringLiteral("artist")).toString(),
        meta.value(QStringLiteral("album")).toString(),
        cover,
    };
    if (!writeTrackTags(part, tags))
        qWarning() << "download: could not write tags to" << part;
    QDir().mkpath(directory);
    const QString target = libraryPath(directory, meta, songId, ext);
    QFile::remove(target);   // 只会是带 id 的旧文件，见 libraryPath
    if (!QFile::rename(part, target)) {
        QFile::remove(part);
        return {};
    }
    return target;
}

// 封面地址常带着列表用的小尺寸（?param=120y120）；写进文件的要 1000 见方
QUrl coverUrl(const QString &cover)
{
    QString url = cover;
    url.remove(QRegularExpression(QStringLiteral("\\?.*$")));
    return QUrl(url + QStringLiteral("?param=1000y1000"));
}
} // namespace

DownloadManager::DownloadManager(NcmClient *client, QObject *parent)
    : QObject(parent), m_client(client), m_network(new QNetworkAccessManager(this)),
      m_chosenDirectory(QSettings().value(DirectoryKey).toString())
{
    QDir().mkpath(yuntingDownloadsDir());
    load();
}

DownloadManager::~DownloadManager()
{
    // 先清空任务再 abort：abort 可能同步触发 finished，回调不该在析构中再改状态
    const QHash<qint64, Job> jobs = std::exchange(m_jobs, {});
    for (const Job &job : jobs) {
        if (job.reply) {
            job.reply->disconnect(this);
            job.reply->abort();
        }
        delete job.file;
        if (!job.part.isEmpty())
            QFile::remove(job.part);
    }
}

QVariantList DownloadManager::active() const
{
    QVariantList items;
    items.reserve(m_jobs.size());
    for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it) {
        const Job &job = it.value();
        items.append(QVariantMap{
            {QStringLiteral("id"), static_cast<double>(it.key())},
            {QStringLiteral("name"), job.meta.value(QStringLiteral("name")).toString()},
            {QStringLiteral("artist"), job.meta.value(QStringLiteral("artist")).toString()},
            {QStringLiteral("progress"), job.total > 0
                 ? static_cast<double>(job.received) / static_cast<double>(job.total)
                 : 0.0},
            {QStringLiteral("level"), job.meta.value(QStringLiteral("level")).toString()},
        });
    }
    return items;
}

QString DownloadManager::directoryPath() const
{
    return m_chosenDirectory.isEmpty() ? defaultDirectory() : m_chosenDirectory;
}

void DownloadManager::setDirectory(const QUrl &folder)
{
    const QString chosen = folder.isLocalFile() ? QDir::cleanPath(folder.toLocalFile()) : QString();
    if (chosen == m_chosenDirectory)
        return;
    m_chosenDirectory = chosen;
    QSettings settings;
    if (chosen.isEmpty())
        settings.remove(DirectoryKey);
    else
        settings.setValue(DirectoryKey, chosen);
    emit directoryChanged();
}

void DownloadManager::rebuildIndex()
{
    m_indexById.clear();
    m_indexById.reserve(m_downloads.size());
    for (qsizetype i = 0; i < m_downloads.size(); ++i) {
        const qint64 id = variantId(m_downloads.at(i).toMap().value(QStringLiteral("id")));
        if (id > 0 && !m_indexById.contains(id))
            m_indexById.insert(id, static_cast<int>(i));
    }
}

int DownloadManager::indexOf(double songId) const
{
    return m_indexById.value(qint64(songId), -1);
}

bool DownloadManager::isDownloaded(double songId) const
{
    return !localPath(songId).isEmpty();
}

QString DownloadManager::localPath(double songId) const
{
    const int index = indexOf(songId);
    if (index < 0)
        return {};
    const QString path = m_downloads.at(index).toMap().value(QStringLiteral("path")).toString();
    return !path.isEmpty() && QFileInfo::exists(path) ? path : QString();
}

void DownloadManager::load()
{
    QFile file(yuntingDownloadsDir() + QStringLiteral("/downloads.json"));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isArray())
        return;
    QVariantList items;
    for (const QJsonValue &value : doc.array()) {
        QVariantMap item = value.toObject().toVariantMap();
        const qint64 id = variantId(item.value(QStringLiteral("id")));
        if (id > 0) {
            // 旧记录没有 dur：补 0，前端读 map 时不必区分缺失与 0
            item.insert(QStringLiteral("dur"),
                        item.value(QStringLiteral("dur")).toDouble());
            items.append(item);
        }
    }
    m_downloads = items;
    rebuildIndex();
}

void DownloadManager::save()
{
    QSaveFile file(yuntingDownloadsDir() + QStringLiteral("/downloads.json"));
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonArray::fromVariantList(m_downloads)).toJson(QJsonDocument::Compact));
    file.commit();
}

void DownloadManager::setDownloads(QVariantList downloads)
{
    if (downloads == m_downloads)
        return;
    m_downloads = std::move(downloads);
    rebuildIndex();
    save();
    emit downloadsChanged();
}

void DownloadManager::download(double songId, const QString &level)
{
    QVariantMap track;
    track.insert(QStringLiteral("id"), songId);
    start(track, level);
}

void DownloadManager::downloadTrack(const QVariantMap &track, const QString &level)
{
    start(track, level);
}

void DownloadManager::start(const QVariantMap &track, const QString &level)
{
    const qint64 songId = variantId(track.value(QStringLiteral("id")));
    if (songId <= 0)
        return;
    if (isDownloaded(songId)) {
        emit finished(songId, localPath(songId));
        return;
    }
    if (m_jobs.contains(songId))
        return;

    const QString requestedLevel = level.isEmpty() ? QStringLiteral("lossless") : level;
    const quint64 token = ++m_nextJobToken;
    // 从接受到这个 id 起任务就在 m_jobs 里：取详情、等地址的阶段也出现在 active 中。
    Job job;
    job.token = token;
    job.meta = normalizeTrack(track);
    job.meta.insert(QStringLiteral("level"), requestedLevel);
    m_jobs.insert(songId, job);
    emit activeChanged();

    if (track.value(QStringLiteral("dur")).toDouble() > 0) {
        begin(track, requestedLevel, token);
        return;
    }

    // 只给了 id（下载菜单直接按 id 取地址）时先取歌曲详情，补时长与展示信息；
    // 取不到也照常下载，记录里的 dur 落 0。
    ncm::sdk::fetchSongDetails(*m_client, {songId}, false, this,
        [this, track, requestedLevel, songId, token](
            ncm::sdk::Result<QList<ncm::sdk::Track>> result) {
        auto it = m_jobs.find(songId);
        if (it == m_jobs.end() || it->token != token)
            return;  // 已取消，或同一 id 已开始新任务
        QVariantMap resolved = track;
        if (result && !result.value->isEmpty()) {
            const QVariantMap details =
                ncm::sdk::trackToVariantMap(result.value->first(), {}, 0);
            resolved.insert(QStringLiteral("dur"), details.value(QStringLiteral("dur")));
            for (const char *key : {"name", "artist", "album", "cover"}) {
                const QString field = QString::fromLatin1(key);
                if (resolved.value(field).toString().isEmpty())
                    resolved.insert(field, details.value(field));
            }
        }
        begin(resolved, requestedLevel, token);
    });
}

void DownloadManager::begin(const QVariantMap &rawTrack, const QString &level, quint64 token)
{
    // 参数、已下载与在途检查只在 start() 做一次；begin 只负责取地址并落盘。
    const QVariantMap track = normalizeTrack(rawTrack);
    const qint64 songId = variantId(track.value(QStringLiteral("id")));
    auto it = m_jobs.find(songId);
    if (it == m_jobs.end() || it->token != token)
        return;

    // 展示字段可能刚被详情补全；active 读的是这份 meta
    it->meta = track;
    it->meta.insert(QStringLiteral("level"), level);
    emit activeChanged();

    ncm::sdk::fetchSongDownload(*m_client, songId, level, this,
        [this, songId, level, token](ncm::sdk::Result<ncm::sdk::SongDownload> result) {
        auto it = m_jobs.find(songId);
        if (it == m_jobs.end() || it->token != token)
            return;  // 等待地址时被取消：迟到的回复不能再落盘
        if (!result) {
            if (!dropJob(songId, token))
                return;
            emit failed(songId, result.error.kind == ncm::sdk::ErrorKind::Network
                ? QStringLiteral("网络不可用，无法下载")
                : QStringLiteral("取不到下载地址"));
            return;
        }
        const ncm::sdk::SongDownload &info = *result.value;
        if (info.url.isEmpty()) {
            if (!dropJob(songId, token))
                return;
            emit failed(songId, QStringLiteral("这首歌没有可用的下载地址"));
            return;
        }

        const QString ext = safeExtension(info.type);
        const QString part = yuntingDownloadsDir() + QLatin1Char('/') + QString::number(songId)
            + QStringLiteral(".part");
        auto *file = new QFile(part, this);
        if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            delete file;
            if (!dropJob(songId, token))
                return;
            emit failed(songId, QStringLiteral("无法写入下载目录"));
            return;
        }

        QNetworkRequest request(QUrl(info.url));
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::NoLessSafeRedirectPolicy);
        request.setTransferTimeout(DownloadTimeoutMs);
        request.setHeader(QNetworkRequest::UserAgentHeader,
                          QStringLiteral("Mozilla/5.0 (X11; Linux x86_64)"));
        request.setRawHeader("Referer", "https://music.163.com/");
        QNetworkReply *reply = m_network->get(request);

        it->reply = reply;
        it->file = file;
        it->part = part;
        it->ext = ext;
        it->meta.insert(QStringLiteral("size"), static_cast<double>(info.size));
        it->meta.insert(QStringLiteral("type"), ext);
        it->meta.insert(QStringLiteral("md5"), info.md5);
        const QString actualLevel = info.level.isEmpty() ? level : info.level;
        if (it->meta.value(QStringLiteral("level")).toString() != actualLevel) {
            it->meta.insert(QStringLiteral("level"), actualLevel);
            emit activeChanged();
        }

        QObject::connect(reply, &QNetworkReply::readyRead, this, [this, reply, songId, token] {
            auto current = m_jobs.find(songId);
            if (current == m_jobs.end() || current->token != token || !current->file)
                return;
            current->file->write(reply->readAll());
        });
        QObject::connect(reply, &QNetworkReply::downloadProgress, this,
                         [this, songId, token](qint64 received, qint64 total) {
            auto current = m_jobs.find(songId);
            if (current == m_jobs.end() || current->token != token)
                return;
            current->received = received;
            current->total = total;
            emit activeChanged();
            emit progress(songId, received, total);
        });
        QObject::connect(reply, &QNetworkReply::finished, this,
                         [this, reply, songId, token] {
            reply->deleteLater();
            auto it = m_jobs.find(songId);
            if (it == m_jobs.end() || it->token != token)
                return;
            it->reply = nullptr;
            it->file->write(reply->readAll());
            it->file->close();
            delete std::exchange(it->file, nullptr);

            const QString part = it->part;
            const bool ok = reply->error() == QNetworkReply::NoError
                && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() < 400
                && QFileInfo(part).size() > 0;
            if (!ok) {
                QFile::remove(part);
                dropJob(songId, token);
                emit failed(songId, QStringLiteral("下载中断，请重试"));
                return;
            }
            fetchCover(songId, token);
        });
    });
}

// 音频下完后取封面，取不到也照常收尾（只是文件里没有封面）。这一段仍算在途：可以取消，active 里还在
void DownloadManager::fetchCover(qint64 songId, quint64 token)
{
    auto it = m_jobs.find(songId);
    if (it == m_jobs.end() || it->token != token)
        return;
    const QString cover = it->meta.value(QStringLiteral("cover")).toString();
    if (cover.isEmpty()) {
        complete(songId, token, {});
        return;
    }
    QNetworkRequest request(coverUrl(cover));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(CoverTimeoutMs);
    QNetworkReply *reply = m_network->get(request);
    it->reply = reply;
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, songId, token] {
        reply->deleteLater();
        auto current = m_jobs.find(songId);
        if (current == m_jobs.end() || current->token != token)
            return;
        current->reply = nullptr;
        const bool ok = reply->error() == QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() < 400;
        complete(songId, token, ok ? reply->readAll() : QByteArray());
    });
}

// 标签与搬移在工作线程里做（整份重写或跨盘复制会卡住界面），回来再记进索引。
// 这一段仍算在途；期间被取消，搬好的文件随之删掉
void DownloadManager::complete(qint64 songId, quint64 token, const QByteArray &cover)
{
    const Job job = m_jobs.value(songId);
    auto *watcher = new QFutureWatcher<QString>(this);
    QObject::connect(watcher, &QFutureWatcher<QString>::finished, this,
                     [this, watcher, songId, token, meta = job.meta] {
        watcher->deleteLater();
        const QString path = watcher->result();
        if (!dropJob(songId, token)) {
            if (!path.isEmpty())
                QFile::remove(path);
            return;
        }
        if (path.isEmpty()) {
            emit failed(songId, QStringLiteral("无法保存下载文件"));
            return;
        }
        QVariantMap record = meta;
        record.insert(QStringLiteral("path"), path);
        record.insert(QStringLiteral("completedAt"),
                      static_cast<double>(QDateTime::currentSecsSinceEpoch()));
        QVariantList items = m_downloads;
        const int index = indexOf(songId);
        if (index >= 0)
            items[index] = record;
        else
            items.prepend(record);
        setDownloads(items);
        emit finished(songId, path);
    });
    watcher->setFuture(QtConcurrent::run(moveIntoLibrary, job.part, directoryPath(), job.meta,
                                         songId, job.ext, cover));
}

bool DownloadManager::dropJob(qint64 songId, quint64 token)
{
    auto it = m_jobs.find(songId);
    if (it == m_jobs.end() || it->token != token)
        return false;
    m_jobs.erase(it);
    emit activeChanged();
    return true;
}

void DownloadManager::cancel(double songId)
{
    const qint64 id = static_cast<qint64>(songId);
    auto it = m_jobs.find(id);
    if (it == m_jobs.end())
        return;
    // 各阶段（详情、地址、音频、封面、搬移）的清理相同：先去掉在途记录，迟到的回复再按 token 作废。
    Job job = it.value();
    m_jobs.erase(it);
    emit activeChanged();
    if (job.reply)
        job.reply->abort();
    delete job.file;
    if (!job.part.isEmpty())
        QFile::remove(job.part);
    // 用户自己取消不是失败，不发 failed；调用方看 active 消失即可。
}

void DownloadManager::remove(double songId)
{
    cancel(songId);
    const qint64 id = static_cast<qint64>(songId);
    const QString path = localPath(id);
    if (!path.isEmpty())
        QFile::remove(path);
    QVariantList items = m_downloads;
    const int index = indexOf(id);
    if (index >= 0) {
        items.removeAt(index);
        setDownloads(items);
    }
}
