#include "sdk/download.h"

#include "sdk/sdk_json.h"
#include "clientidentity.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrlQuery>
#include <utility>

namespace ncm::sdk {
namespace {

constexpr auto DownloadPath = "api/song/enhance/download/url/v1";

} // namespace

Result<SongDownload> parseSongDownload(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("songDownload");
    QString itemPath = rootPath + QStringLiteral(".data");
    const QJsonValue data = root.value(QStringLiteral("data"));
    QJsonValue first;
    if (data.isObject()) {
        first = data;
    } else if (data.isArray()) {
        const QJsonArray rows = data.toArray();
        first = rows.isEmpty() ? QJsonValue() : rows.at(0);
        itemPath = rootPath + QStringLiteral(".data[0]");
    } else if (data.isUndefined() || data.isNull()) {
        return missingFailure<SongDownload>(QString::fromLatin1(DownloadPath), itemPath, QStringLiteral("object or array"));
    } else {
        return itemTypeFailure<SongDownload>(QString::fromLatin1(DownloadPath), itemPath);
    }
    if (!first.isObject())
        return missingFailure<SongDownload>(QString::fromLatin1(DownloadPath), itemPath, QStringLiteral("object"));

    JsonReader r(first.toObject(), itemPath);
    SongDownload download{r.integer("id"), r.string("url"), r.integer("size"), r.integer("br"),
                          r.string("md5"), r.string("type"), r.string("level"), r.integer("expi")};
    if (!r.ok()) return parseFailure<SongDownload>(QString::fromLatin1(DownloadPath), r, itemPath);
    if (download.id <= 0)
        return Result<SongDownload>::failure(endpointError(
            ErrorKind::Parse, QString::fromLatin1(DownloadPath),
            itemPath + QStringLiteral(".id: must be positive"), itemPath + QStringLiteral(".id")));
    return Result<SongDownload>::success(std::move(download));
}

void fetchSongDownload(NcmClient &client, qint64 songId, QString level, QObject *context, SongDownloadCallback callback)
{
    if (!callback) return;
    if (songId <= 0) return callback(invalidFailure<SongDownload>(QString::fromLatin1(DownloadPath), QStringLiteral("songId must be positive")));
    if (level.isEmpty()) level = QStringLiteral("lossless");
    // The download entitlement endpoint rejects the default Linux context (code -120).
    postFormJson(client, context, QString::fromLatin1(DownloadPath),
        buildForm({{"id", QString::number(songId)}, {"level", level}, {"immerseType", QStringLiteral("c51")}}),
        [callback = std::move(callback)](Result<QJsonObject> root) {
            callback(root ? parseSongDownload(*root.value) : Result<SongDownload>::failure(root.error));
        }, true, ncm::client::windowsDesktopCookieContext());
}

} // namespace ncm::sdk
