#include "clouduploader.h"

#include "json_util.h"
#include "ncmclient.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrlQuery>

namespace {
constexpr qint64 MaxCloudUpload = 100 * 1024 * 1024;
constexpr auto DefaultLbs = "https://wanproxy.127.net/lbs";
constexpr auto CloudBucket = "jd-musicrep-privatecloud-audio-public";
constexpr int Bitrate = 999000;

QString failureReason(const NcmClient::Response &r)
{
    if (!r.ok) return r.networkFailure ? QStringLiteral("网络不可用")
        : (r.httpStatus > 0 ? QStringLiteral("服务器返回 HTTP %1").arg(r.httpStatus) : QStringLiteral("上传请求失败"));
    const QJsonObject obj = r.doc.object();
    const int code = obj.value(QStringLiteral("code")).toInt();
    if (code == 200 || code == 201) return {};
    for (const char *k : {"message", "msg"}) if (const QString m = obj.value(QLatin1String(k)).toString(); !m.isEmpty()) return m;
    return QStringLiteral("服务端拒绝上传（%1）").arg(code);
}

QString idText(const QJsonValue &v) { return v.isString() ? v.toString() : v.isDouble() ? QString::number(v.toInteger()) : QString(); }

QUrlQuery songsForm(const QJsonObject &song)
{
    return ncm::query({{"uploadType", "0"}, {"songs", QString::fromUtf8(QJsonDocument(QJsonArray{song}).toJson(QJsonDocument::Compact))}});
}
} // namespace

CloudUploader::CloudUploader(NcmClient *client, QObject *parent)
    : QObject(parent), m_client(client), m_lbsUrl(QUrl(QString::fromLatin1(DefaultLbs)))
{}

void CloudUploader::setTestLbs(const QUrl &lbs) { m_lbsUrl = lbs; }

QString CloudUploader::fileSuffix(const QString &p) { const QString s = QFileInfo(p).suffix().toLower(); return s.isEmpty() ? QStringLiteral("mp3") : s; }
QString CloudUploader::songNameFromPath(const QString &p) { const QString n = QFileInfo(p).completeBaseName().trimmed(); return n.isEmpty() ? QStringLiteral("未命名歌曲") : n; }
QString CloudUploader::objectNameFromPath(const QString &p)
{
    QString n = QFileInfo(p).completeBaseName(); n.remove(u' ').replace(u'.', u'_');
    return n.isEmpty() ? QStringLiteral("upload") : n;
}

QString CloudUploader::contentTypeForPath(const QString &p)
{
    const QString s = fileSuffix(p);
    for (const auto &[ext, mime] : {std::pair{"flac", "audio/flac"}, {"wav", "audio/wav"}, {"m4a", "audio/mp4"}, {"aac", "audio/mp4"}, {"ogg", "audio/ogg"}})
        if (s == QLatin1String(ext)) return QString::fromLatin1(mime);
    return QStringLiteral("audio/mpeg");
}

void CloudUploader::upload(const QString &filePath)
{
    if (m_busy) return void(emit failed(QStringLiteral("已有上传任务在进行")));
    QFileInfo info(filePath);
    if (!info.exists() || !info.isFile() || !info.isReadable()) return void(emit failed(QStringLiteral("找不到可读的音频文件")));
    if (info.size() <= 0) return void(emit failed(QStringLiteral("音频文件为空")));
    if (info.size() > MaxCloudUpload) return void(emit failed(QStringLiteral("云盘单文件上限为 100 MB")));
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) return void(emit failed(QStringLiteral("无法读取音频文件")));
    m_data = file.readAll();
    if (m_data.size() != info.size()) return void(emit failed(QStringLiteral("读取音频文件不完整")));

    m_filePath = info.absoluteFilePath(); m_filename = info.fileName(); m_ext = fileSuffix(m_filePath); m_size = info.size();
    m_md5 = QString::fromLatin1(QCryptographicHash::hash(m_data, QCryptographicHash::Md5).toHex());
    m_busy = true; ++m_generation;
    checkUpload();
}

void CloudUploader::cancel() { if (m_busy) fail(QStringLiteral("上传已取消")); }

NcmClient::ResponseCallback CloudUploader::step(const QString &failure, std::function<void(const QJsonObject &)> next)
{
    return [this, generation = m_generation, failure, next = std::move(next)](const NcmClient::Response &r) {
        if (generation != m_generation) return;
        if (const QString reason = failureReason(r); !reason.isEmpty()) return fail(QStringLiteral("%1：%2").arg(failure, reason));
        next(r.doc.object());
    };
}

void CloudUploader::checkUpload()
{
    m_client->postForm(QStringLiteral("api/cloud/upload/check"),
        ncm::query({{"bitrate", QString::number(Bitrate)}, {"ext", ""}, {"length", QString::number(m_size)},
                    {"md5", m_md5}, {"songId", "0"}, {"version", "1"}}),
        true, step(QStringLiteral("检查文件失败"), [this](const QJsonObject &body) {
            const QJsonValue needUpload = body.value("needUpload");
            if (!needUpload.isBool()) return fail(QStringLiteral("文件检查未返回上传标识"));
            if (!needUpload.toBool()) return checkImport();
            m_checkSongId = idText(body.value("songId"));
            if (m_checkSongId.isEmpty()) return fail(QStringLiteral("文件检查未返回歌曲登记标识"));
            allocateResource();
        }));
}

void CloudUploader::checkImport()
{
    m_client->postForm(QStringLiteral("api/cloud/upload/check/v2"),
        songsForm({{"md5", m_md5}, {"songId", -2}, {"bitrate", Bitrate}, {"fileSize", m_size}}),
        true, step(QStringLiteral("检查导入失败"), [this](const QJsonObject &body) {
            const QJsonArray items = body.value("data").toArray();
            const QJsonObject item = items.size() == 1 ? items.first().toObject() : QJsonObject();
            const int status = item.value("upload").toInt(-1);
            if (status == 2) return fail(QStringLiteral("服务器不允许将这首歌曲导入云盘"));
            const QString songId = idText(item.value("songId"));
            if ((status != 0 && status != 1) || songId.isEmpty()) return fail(QStringLiteral("云盘导入检查结果不完整"));
            importSong(songId);
        }));
}

void CloudUploader::importSong(const QString &songId)
{
    m_client->postForm(QStringLiteral("api/cloud/user/song/import"),
        songsForm({{"songId", songId}, {"bitrate", Bitrate}, {"song", songNameFromPath(m_filePath)},
                   {"artist", "未知艺术家"}, {"album", "未知专辑"}, {"fileName", m_filename}}),
        true, step(QStringLiteral("导入歌曲失败"), [this](const QJsonObject &body) {
            const QJsonArray imported = body.value("data").toObject().value("successSongs").toArray();
            const qint64 songId = idText((imported.isEmpty() ? QJsonObject() : imported.first().toObject())
                                             .value("song").toObject().value("songId")).toLongLong();
            if (songId <= 0) return fail(QStringLiteral("服务器未确认歌曲导入成功"));
            reset(); emit finished(songId);
        }));
}

QJsonObject CloudUploader::tokenRequest(const QString &bucket) const
{
    return {{"bucket", bucket}, {"ext", m_ext}, {"filename", objectNameFromPath(m_filePath)},
            {"local", false}, {"nos_product", 3}, {"type", "audio"}, {"md5", m_md5}};
}

void CloudUploader::allocateResource()
{
    m_client->postWeapi(QStringLiteral("nos/token/alloc"), tokenRequest({}), true,
        step(QStringLiteral("申请登记凭据失败"), [this](const QJsonObject &body) {
            m_resourceId = idText(body.value("result").toObject().value("resourceId"));
            if (m_resourceId.isEmpty()) return fail(QStringLiteral("歌曲登记凭据不完整"));
            allocateTransfer();
        }));
}

void CloudUploader::allocateTransfer()
{
    m_client->postWeapi(QStringLiteral("nos/token/alloc"), tokenRequest(QString::fromLatin1(CloudBucket)), true,
        step(QStringLiteral("申请上传凭据失败"), [this](const QJsonObject &body) {
            const QJsonObject r = body.value("result").toObject();
            m_objectKey = r.value("objectKey").toString(); m_token = r.value("token").toString();
            if (m_objectKey.isEmpty() || m_token.isEmpty()) return fail(QStringLiteral("上传凭据不完整"));
            fetchLbs();
        }));
}

void CloudUploader::fetchLbs()
{
    QUrl lbs = m_lbsUrl; lbs.setQuery(ncm::query({{"version", "1.0"}, {"bucketname", CloudBucket}}));
    const quint64 generation = m_generation;
    m_reply = m_nam.get(QNetworkRequest(lbs));
    connect(m_reply, &QNetworkReply::finished, this, [this, generation] {
        if (!m_reply || generation != m_generation) return;
        QNetworkReply *reply = std::exchange(m_reply, nullptr);
        reply->disconnect(this); reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) return fail(QStringLiteral("获取上传服务器失败：%1").arg(reply->errorString()));
        const QJsonArray upload = QJsonDocument::fromJson(reply->readAll()).object().value("upload").toArray();
        const QString host = upload.isEmpty() ? QString() : upload.first().toString();
        if (host.isEmpty()) return fail(QStringLiteral("上传服务器地址无效"));
        startUpload(host);
    });
}

void CloudUploader::startUpload(const QString &host)
{
    QString base = host; while (base.endsWith(u'/')) base.chop(1);
    QUrl target(base + u'/' + QLatin1String(CloudBucket) + u'/' + QString::fromLatin1(QUrl::toPercentEncoding(m_objectKey)));
    target.setQuery(ncm::query({{"offset", "0"}, {"complete", "true"}, {"version", "1.0"}}));
    QNetworkRequest req(target);
    req.setHeader(QNetworkRequest::ContentTypeHeader, contentTypeForPath(m_filePath));
    req.setRawHeader("x-nos-token", m_token.toUtf8()); req.setRawHeader("Content-MD5", m_md5.toUtf8());
    req.setHeader(QNetworkRequest::ContentLengthHeader, m_data.size());
    const quint64 generation = m_generation;
    m_reply = m_nam.post(req, m_data);
    connect(m_reply, &QNetworkReply::uploadProgress, this, &CloudUploader::progress);
    connect(m_reply, &QNetworkReply::finished, this, [this, generation] {
        if (!m_reply || generation != m_generation) return;
        QNetworkReply *reply = std::exchange(m_reply, nullptr);
        reply->disconnect(this); reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) return fail(QStringLiteral("文件上传失败：%1").arg(reply->errorString()));
        saveInfo();
    });
}

void CloudUploader::saveInfo()
{
    m_client->postForm(QStringLiteral("api/upload/cloud/info/v2"),
        ncm::query({{"md5", m_md5}, {"songid", m_checkSongId}, {"filename", m_filename}, {"song", songNameFromPath(m_filePath)},
                    {"album", "未知专辑"}, {"artist", "未知艺术家"}, {"bitrate", QString::number(Bitrate)}, {"resourceId", m_resourceId}}),
        true, step(QStringLiteral("登记歌曲失败"), [this](const QJsonObject &body) {
            const qint64 songId = idText(body.value("songId")).toLongLong();
            if (songId <= 0) return fail(QStringLiteral("云盘没有返回歌曲 id"));
            publish(songId);
        }));
}

void CloudUploader::publish(qint64 songId)
{
    m_client->postWeapi(QStringLiteral("cloud/pub/v2"), QJsonObject{{"songid", QString::number(songId)}}, true,
        step(QStringLiteral("发布歌曲失败"), [this, songId](const QJsonObject &) { reset(); emit finished(songId); }));
}

void CloudUploader::fail(const QString &message)
{
    if (m_reply) { QNetworkReply *r = std::exchange(m_reply, nullptr); r->disconnect(this); r->abort(); r->deleteLater(); }
    reset(); emit failed(message);
}

void CloudUploader::reset()
{
    ++m_generation; m_busy = false;
    for (QString *s : {&m_filePath, &m_filename, &m_ext, &m_md5, &m_checkSongId, &m_resourceId, &m_objectKey, &m_token}) s->clear();
    m_size = 0; m_data.clear(); m_reply = nullptr;
}
