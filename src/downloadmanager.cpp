#include "downloadmanager.h"

#include "audiotags.h"
#include "downloadpaths.h"
#include "ncmclient.h"
#include "sdk/download.h"
#include "sdk/track.h"
#include "sdk/track_service.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <utility>

namespace {
constexpr int DownloadTimeoutMs = 30 * 1000, CoverTimeoutMs = 10 * 1000;
const QString DirectoryKey = QStringLiteral("downloads/directory");

qint64 variantId(const QVariant &v) { bool ok = false; const qint64 id = v.toLongLong(&ok); return ok ? id : qRound64(v.toDouble()); }

QVariantMap normalizeTrack(const QVariantMap &t)
{
    return {{"id", double(variantId(t.value(QStringLiteral("id"))))}, {"name", t.value(QStringLiteral("name")).toString()},
            {"artist", t.value(QStringLiteral("artist")).toString()}, {"album", t.value(QStringLiteral("album")).toString()},
            {"cover", t.value(QStringLiteral("cover")).toString()}, {"dur", t.value(QStringLiteral("dur")).toDouble()}};
}

QString defaultDirectory()
{
    const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    return music.isEmpty() ? QDir::homePath() : music;
}

QString safeExtension(const QString &type)
{
    const QString ext = (type.startsWith(u'.') ? type.mid(1) : type).toLower();
    return (!ext.isEmpty() && std::ranges::all_of(ext, [](QChar c) { return c.isLetterOrNumber(); })) ? ext : QStringLiteral("mp3");
}

// 「歌手 - 歌名」：去掉文件系统非法字符，按 UTF-8 字节截到 200 以内（保留代理对完整性）
QString libraryBaseName(const QVariantMap &meta)
{
    const QString name = meta.value(QStringLiteral("name")).toString().trimmed();
    const QString artist = meta.value(QStringLiteral("artist")).toString().trimmed();
    static const QRegularExpression unsafe(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]"));
    QString base = (artist.isEmpty() || name.isEmpty() ? artist + name : artist + QStringLiteral(" - ") + name).replace(unsafe, QStringLiteral(" ")).simplified();
    while (base.startsWith(u'.')) base.remove(0, 1);
    while (base.toUtf8().size() > 200) base.chop(base.size() >= 2 && base.back().isLowSurrogate() ? 2 : 1);
    return base.trimmed();
}

QString libraryPath(const QString &dirPath, const QVariantMap &meta, qint64 songId, const QString &ext)
{
    const QDir dir(dirPath);
    const QString base = libraryBaseName(meta), id = QString::number(songId);
    if (base.isEmpty()) return dir.filePath(id + u'.' + ext);
    const QString plain = dir.filePath(base + u'.' + ext);
    return QFileInfo::exists(plain) ? dir.filePath(base + QStringLiteral(" (") + id + QStringLiteral(").") + ext) : plain;
}

QString moveIntoLibrary(const QString &part, const QString &dirPath, const QVariantMap &meta, qint64 songId, const QString &ext, const QByteArray &cover)
{
    if (!writeTrackTags(part, {meta.value(QStringLiteral("name")).toString(), meta.value(QStringLiteral("artist")).toString(),
                               meta.value(QStringLiteral("album")).toString(), cover}))
        qWarning() << "download: could not write tags to" << part;
    QDir().mkpath(dirPath);
    const QString target = libraryPath(dirPath, meta, songId, ext);
    QFile::remove(target);
    if (!QFile::rename(part, target)) { QFile::remove(part); return {}; }
    return target;
}

QNetworkRequest downloadRequest(const QUrl &url, int timeoutMs, bool referer)
{
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(timeoutMs);
    if (referer) {
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (X11; Linux x86_64)"));
        req.setRawHeader("Referer", "https://music.163.com/");
    }
    return req;
}

template <typename Job>
void abortJobResources(Job &job, QObject *receiver = nullptr)
{
    if (job.reply) { if (receiver) job.reply->disconnect(receiver); job.reply->abort(); }
    delete job.file;
    if (!job.part.isEmpty()) QFile::remove(job.part);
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
    const QHash<qint64, Job> jobs = std::exchange(m_jobs, {});
    for (Job job : jobs) abortJobResources(job, this);
}

QVariantList DownloadManager::active() const
{
    QVariantList items; items.reserve(m_jobs.size());
    for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it) {
        const Job &job = it.value();
        items.append(QVariantMap{{"id", double(it.key())}, {"name", job.meta.value(QStringLiteral("name")).toString()},
                                 {"artist", job.meta.value(QStringLiteral("artist")).toString()},
                                 {"progress", job.total > 0 ? double(job.received) / double(job.total) : 0.0},
                                 {"level", job.meta.value(QStringLiteral("level")).toString()}});
    }
    return items;
}

QString DownloadManager::directoryPath() const { return m_chosenDirectory.isEmpty() ? defaultDirectory() : m_chosenDirectory; }

void DownloadManager::setDirectory(const QUrl &folder)
{
    const QString chosen = folder.isLocalFile() ? QDir::cleanPath(folder.toLocalFile()) : QString();
    if (chosen == m_chosenDirectory) return;
    m_chosenDirectory = chosen;
    QSettings settings;
    if (chosen.isEmpty()) settings.remove(DirectoryKey);
    else settings.setValue(DirectoryKey, chosen);
    emit directoryChanged();
}

void DownloadManager::rebuildIndex()
{
    m_indexById.clear(); m_indexById.reserve(m_downloads.size());
    for (qsizetype i = 0; i < m_downloads.size(); ++i)
        if (const qint64 id = variantId(m_downloads.at(i).toMap().value(QStringLiteral("id"))); id > 0 && !m_indexById.contains(id))
            m_indexById.insert(id, int(i));
}

int DownloadManager::indexOf(double songId) const { return m_indexById.value(qint64(songId), -1); }
bool DownloadManager::isDownloaded(double songId) const { return !localPath(songId).isEmpty(); }

QString DownloadManager::localPath(double songId) const
{
    const int index = indexOf(songId);
    if (index < 0) return {};
    const QString path = m_downloads.at(index).toMap().value(QStringLiteral("path")).toString();
    return !path.isEmpty() && QFileInfo::exists(path) ? path : QString();
}

void DownloadManager::load()
{
    QFile file(yuntingDownloadsDir() + QStringLiteral("/downloads.json"));
    if (!file.open(QIODevice::ReadOnly)) return;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isArray()) return;
    QVariantList items;
    for (const QJsonValue &value : doc.array()) {
        QVariantMap item = value.toObject().toVariantMap();
        if (variantId(item.value(QStringLiteral("id"))) > 0) {
            item.insert(QStringLiteral("dur"), item.value(QStringLiteral("dur")).toDouble());
            items.append(item);
        }
    }
    m_downloads = items;
    rebuildIndex();
}

void DownloadManager::save()
{
    QSaveFile file(yuntingDownloadsDir() + QStringLiteral("/downloads.json"));
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(QJsonDocument(QJsonArray::fromVariantList(m_downloads)).toJson(QJsonDocument::Compact));
    file.commit();
}

void DownloadManager::setDownloads(QVariantList downloads)
{
    if (downloads == m_downloads) return;
    m_downloads = std::move(downloads);
    rebuildIndex(); save(); emit downloadsChanged();
}

void DownloadManager::download(double songId, const QString &level) { start({{"id", songId}}, level); }
void DownloadManager::downloadTrack(const QVariantMap &track, const QString &level) { start(track, level); }

void DownloadManager::start(const QVariantMap &track, const QString &level)
{
    const qint64 songId = variantId(track.value(QStringLiteral("id")));
    if (songId <= 0 || m_jobs.contains(songId)) return;
    if (isDownloaded(songId)) return void(emit finished(songId, localPath(songId)));

    const QString requestedLevel = level.isEmpty() ? QStringLiteral("lossless") : level;
    const quint64 token = ++m_nextJobToken;
    Job job; job.token = token; job.meta = normalizeTrack(track); job.meta.insert(QStringLiteral("level"), requestedLevel);
    m_jobs.insert(songId, job);
    emit activeChanged();
    if (track.value(QStringLiteral("dur")).toDouble() > 0) return begin(track, requestedLevel, token);

    ncm::sdk::fetchSongDetails(*m_client, {songId}, false, this,
        [this, track, requestedLevel, songId, token](ncm::sdk::Result<QList<ncm::sdk::Track>> result) {
        auto it = m_jobs.find(songId);
        if (it == m_jobs.end() || it->token != token) return;
        QVariantMap resolved = track;
        if (result && !result.value->isEmpty()) {
            const QVariantMap details = ncm::sdk::trackToVariantMap(result.value->first(), {}, 0);
            resolved.insert(QStringLiteral("dur"), details.value(QStringLiteral("dur")));
            for (const char *key : {"name", "artist", "album", "cover"})
                if (const QString f = QString::fromLatin1(key); resolved.value(f).toString().isEmpty()) resolved.insert(f, details.value(f));
        }
        begin(resolved, requestedLevel, token);
    });
}

void DownloadManager::begin(const QVariantMap &rawTrack, const QString &level, quint64 token)
{
    const QVariantMap track = normalizeTrack(rawTrack);
    const qint64 songId = variantId(track.value(QStringLiteral("id")));
    auto it = m_jobs.find(songId);
    if (it == m_jobs.end() || it->token != token) return;
    it->meta = track; it->meta.insert(QStringLiteral("level"), level); emit activeChanged();

    ncm::sdk::fetchSongDownload(*m_client, songId, level, this,
        [this, songId, level, token](ncm::sdk::Result<ncm::sdk::SongDownload> result) {
        auto it = m_jobs.find(songId);
        if (it == m_jobs.end() || it->token != token) return;
        if (!result) {
            if (dropJob(songId, token))
                emit failed(songId, result.error.kind == ncm::sdk::ErrorKind::Network
                    ? QStringLiteral("网络不可用，无法下载") : QStringLiteral("取不到下载地址"));
            return;
        }
        const ncm::sdk::SongDownload &info = *result.value;
        if (info.url.isEmpty()) { if (dropJob(songId, token)) emit failed(songId, QStringLiteral("这首歌没有可用的下载地址")); return; }
        const QString ext = safeExtension(info.type), part = yuntingDownloadsDir() + u'/' + QString::number(songId) + QStringLiteral(".part");
        auto *file = new QFile(part, this);
        if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            delete file; if (dropJob(songId, token)) emit failed(songId, QStringLiteral("无法写入下载目录")); return;
        }
        QNetworkReply *reply = m_network->get(downloadRequest(QUrl(info.url), DownloadTimeoutMs, true));
        it->reply = reply; it->file = file; it->part = part; it->ext = ext;
        it->meta.insert(QStringLiteral("size"), double(info.size));
        it->meta.insert(QStringLiteral("type"), ext);
        it->meta.insert(QStringLiteral("md5"), info.md5);
        const QString actualLevel = info.level.isEmpty() ? level : info.level;
        if (it->meta.value(QStringLiteral("level")).toString() != actualLevel) { it->meta.insert(QStringLiteral("level"), actualLevel); emit activeChanged(); }
        QObject::connect(reply, &QNetworkReply::readyRead, this, [this, reply, songId, token] {
            if (auto c = m_jobs.find(songId); c != m_jobs.end() && c->token == token && c->file) c->file->write(reply->readAll());
        });
        QObject::connect(reply, &QNetworkReply::downloadProgress, this, [this, songId, token](qint64 received, qint64 total) {
            auto c = m_jobs.find(songId);
            if (c == m_jobs.end() || c->token != token) return;
            c->received = received; c->total = total; emit activeChanged(); emit progress(songId, received, total);
        });
        QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, songId, token] {
            reply->deleteLater();
            auto c = m_jobs.find(songId);
            if (c == m_jobs.end() || c->token != token) return;
            c->reply = nullptr; c->file->write(reply->readAll()); c->file->close(); delete std::exchange(c->file, nullptr);
            const QString p = c->part;
            if (reply->error() != QNetworkReply::NoError || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() >= 400 || QFileInfo(p).size() <= 0) {
                QFile::remove(p); dropJob(songId, token); emit failed(songId, QStringLiteral("下载中断，请重试")); return;
            }
            fetchCover(songId, token);
        });
    });
}

void DownloadManager::fetchCover(qint64 songId, quint64 token)
{
    auto it = m_jobs.find(songId);
    if (it == m_jobs.end() || it->token != token) return;
    QString cover = it->meta.value(QStringLiteral("cover")).toString();
    if (cover.isEmpty()) return complete(songId, token, {});
    cover.remove(QRegularExpression(QStringLiteral("\\?.*$")));
    QNetworkReply *reply = m_network->get(downloadRequest(QUrl(cover + QStringLiteral("?param=1000y1000")), CoverTimeoutMs, false));
    it->reply = reply;
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, songId, token] {
        reply->deleteLater();
        auto c = m_jobs.find(songId);
        if (c == m_jobs.end() || c->token != token) return;
        c->reply = nullptr;
        const bool ok = reply->error() == QNetworkReply::NoError && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() < 400;
        complete(songId, token, ok ? reply->readAll() : QByteArray());
    });
}

void DownloadManager::complete(qint64 songId, quint64 token, const QByteArray &cover)
{
    const Job job = m_jobs.value(songId);
    auto *watcher = new QFutureWatcher<QString>(this);
    QObject::connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, songId, token, meta = job.meta] {
        watcher->deleteLater();
        const QString path = watcher->result();
        if (!dropJob(songId, token)) { if (!path.isEmpty()) QFile::remove(path); return; }
        if (path.isEmpty()) return void(emit failed(songId, QStringLiteral("无法保存下载文件")));
        QVariantMap record = meta;
        record.insert(QStringLiteral("path"), path);
        record.insert(QStringLiteral("completedAt"), double(QDateTime::currentSecsSinceEpoch()));
        QVariantList items = m_downloads;
        if (const int index = indexOf(songId); index >= 0) items[index] = record; else items.prepend(record);
        setDownloads(items);
        emit finished(songId, path);
    });
    watcher->setFuture(QtConcurrent::run(moveIntoLibrary, job.part, directoryPath(), job.meta, songId, job.ext, cover));
}

bool DownloadManager::dropJob(qint64 songId, quint64 token)
{
    auto it = m_jobs.find(songId);
    if (it == m_jobs.end() || it->token != token) return false;
    m_jobs.erase(it); emit activeChanged(); return true;
}

void DownloadManager::cancel(double songId)
{
    auto it = m_jobs.find(qint64(songId));
    if (it == m_jobs.end()) return;
    Job job = it.value(); m_jobs.erase(it); emit activeChanged(); abortJobResources(job);
}

void DownloadManager::remove(double songId)
{
    const qint64 id = qint64(songId);
    cancel(songId);
    if (const QString path = localPath(id); !path.isEmpty()) QFile::remove(path);
    if (const int index = indexOf(id); index >= 0) { QVariantList items = m_downloads; items.removeAt(index); setDownloads(items); }
}
