#include "sdk/video.h"

#include "ncmclient.h"
#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <algorithm>
#include <utility>

namespace ncm::sdk {
namespace {
constexpr auto TimelinePath = "videotimeline/get", DetailPath = "cloudvideo/v1/video/detail", PlayUrlPath = "cloudvideo/playurl";

Result<VideoPlayUrl> playUrlFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader r(obj, path);
    VideoPlayUrl out{r.string("id"), r.string("url"), r.integer("size"), r.integer("validityTime"), r.boolean("needPay"), int(r.integer("r"))};
    return r.ok() ? Result<VideoPlayUrl>::success(out) : parseFailure<VideoPlayUrl>(ep, r, path);
}

Result<Video> videoFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader r(obj, path);
    Video out;
    out.vid = r.string("vid"); out.title = r.string("title"); out.description = r.string("description");
    out.cover = r.string("coverUrl"); out.threadId = r.string("threadId");
    out.duration = r.integer("durationms") / 1000; out.previewDuration = r.integer("previewDurationms") / 1000;
    out.publishTime = r.integer("publishTime"); out.playCount = r.integer("playTime");
    out.praisedCount = r.integer("praisedCount"); out.commentCount = r.integer("commentCount");
    out.shareCount = r.integer("shareCount"); out.subscribeCount = r.integer("subscribeCount");
    out.praised = r.boolean("praised"); out.subscribed = r.boolean("subscribed"); out.hasRelatedGameAd = r.boolean("hasRelatedGameAd");
    out.authType = int(r.integer("authType")); out.width = int(r.integer("width")); out.height = int(r.integer("height")); out.previewUrl = r.string("previewUrl");
    const QJsonObject creator = r.object("creator"), urlInfo = r.object("urlInfo");
    const QJsonArray groupValues = r.array("videoGroup"), resolutionValues = r.array("resolutions");
    if (!r.ok()) return parseFailure<Video>(ep, r, path);

    const QString creatorPath = fieldPath(path, "creator");
    JsonReader cr(creator, creatorPath);
    out.creator = {cr.integer("userId"), cr.string("nickname"), cr.string("avatarUrl"), cr.string("signature")};
    if (!cr.ok()) return parseFailure<Video>(ep, cr, creatorPath);

    auto groups = parseObjectArray<VideoGroup>(groupValues, fieldPath(path, "videoGroup"), QString::fromLatin1(ep),
        [ep](const QJsonObject &o, const QString &p) { JsonReader gr(o, p); VideoGroup g{gr.integer("id"), gr.string("name")}; return gr.ok() ? Result<VideoGroup>::success(g) : parseFailure<VideoGroup>(ep, gr, p); });
    if (!groups) return Result<Video>::failure(groups.error);
    out.groups = std::move(*groups.value);

    auto res = parseObjectArray<VideoResolution>(resolutionValues, fieldPath(path, "resolutions"), QString::fromLatin1(ep),
        [ep](const QJsonObject &o, const QString &p) { JsonReader rr(o, p); VideoResolution vr{int(rr.integer("resolution")), rr.integer("size")}; return rr.ok() ? Result<VideoResolution>::success(vr) : parseFailure<VideoResolution>(ep, rr, p); });
    if (!res) return Result<Video>::failure(res.error);
    out.resolutions = std::move(*res.value);

    if (!urlInfo.isEmpty()) {
        const auto parsed = playUrlFrom(urlInfo, fieldPath(path, "urlInfo"), ep);
        if (!parsed) return Result<Video>::failure(parsed.error);
        out.urlInfo = *parsed.value;
    }
    return Result<Video>::success(out);
}
} // namespace

Result<VideoTimelinePage> parseRecommendedVideos(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("video.timeline");
    const auto items = requireArray(root, "datas", rootPath, TimelinePath);
    if (!items) return Result<VideoTimelinePage>::failure(items.error);
    JsonReader reader(root, rootPath); VideoTimelinePage page; page.more = reader.boolean("hasmore");
    if (!reader.ok()) return parseFailure<VideoTimelinePage>(TimelinePath, reader, fieldPath(rootPath, "hasmore"));

    for (qsizetype i = 0; i < items.value->size(); ++i) {
        const QString itemPath = indexedPath(fieldPath(rootPath, "datas"), i);
        if (!items.value->at(i).isObject()) return itemTypeFailure<VideoTimelinePage>(TimelinePath, itemPath);
        JsonReader item(items.value->at(i).toObject(), itemPath);
        const QJsonObject data = item.object("data");
        if (!item.ok()) return parseFailure<VideoTimelinePage>(TimelinePath, item, itemPath);
        if (data.isEmpty()) continue;
        auto parsed = videoFrom(data, fieldPath(itemPath, "data"), TimelinePath);
        if (!parsed) return Result<VideoTimelinePage>::failure(parsed.error);
        if (parsed.value->vid.isEmpty()) continue;
        parsed.value->type = int(item.integer("type"));
        if (!item.ok()) return parseFailure<VideoTimelinePage>(TimelinePath, item, itemPath);
        page.items.append(*parsed.value);
    }
    return Result<VideoTimelinePage>::success(page);
}

Result<Video> parseVideoDetail(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("video.detail");
    const auto data = requireObject(root, "data", rootPath, DetailPath);
    if (!data) return Result<Video>::failure(data.error);
    if (data.value->isEmpty()) return missingFailure<Video>(DetailPath, fieldPath(rootPath, "data"), QStringLiteral("object"));
    auto parsed = videoFrom(*data.value, fieldPath(rootPath, "data"), DetailPath);
    if (!parsed) return parsed;
    if (parsed.value->vid.isEmpty())
        return Result<Video>::failure(endpointError(ErrorKind::Parse, DetailPath, QStringLiteral("video.detail.data: missing vid"), QStringLiteral("video.detail.data.vid")));
    return parsed;
}

Result<QList<VideoPlayUrl>> parseVideoUrls(const QJsonObject &root)
{
    return parseListEndpoint<VideoPlayUrl>(root, "urls", QStringLiteral("video.playUrls"), PlayUrlPath,
        [](const QJsonObject &o, const QString &p) { return playUrlFrom(o, p, PlayUrlPath); });
}

void fetchRecommendedVideos(NcmClient &client, int offset, QObject *context, VideoTimelineCallback cb)
{
    const int pageOffset = std::max(0, offset);
    const QJsonObject payload{{QStringLiteral("offset"), pageOffset}, {QStringLiteral("filterLives"), QStringLiteral("[]")},
                              {QStringLiteral("withProgramInfo"), QStringLiteral("true")}, {QStringLiteral("needUrl"), QStringLiteral("1")}, {QStringLiteral("resolution"), QStringLiteral("480")}};
    fetchPostWeapi<VideoTimelinePage>(client, context, QString::fromLatin1(TimelinePath), payload, true,
        [pageOffset](const QJsonObject &root) { auto p = parseRecommendedVideos(root); if (p) p.value->offset = pageOffset; return p; }, std::move(cb));
}

void fetchVideoDetail(NcmClient &client, QString vid, QObject *context, VideoDetailCallback cb)
{
    if (!cb) return;
    if (vid.isEmpty()) return cb(invalidFailure<Video>(DetailPath, QStringLiteral("vid must not be empty")));
    fetchPostWeapi<Video>(client, context, QString::fromLatin1(DetailPath), {{QStringLiteral("id"), vid}}, true, parseVideoDetail, std::move(cb));
}

void fetchVideoUrls(NcmClient &client, QString vid, int resolution, QObject *context, VideoPlayUrlsCallback cb)
{
    if (!cb) return;
    if (vid.isEmpty() || resolution <= 0)
        return cb(invalidFailure<QList<VideoPlayUrl>>(PlayUrlPath, vid.isEmpty() ? QStringLiteral("vid must not be empty") : QStringLiteral("resolution must be positive")));
    const QByteArray ids = QJsonDocument(QJsonArray{QJsonValue(vid)}).toJson(QJsonDocument::Compact);
    fetchPostWeapi<QList<VideoPlayUrl>>(client, context, QString::fromLatin1(PlayUrlPath),
        {{QStringLiteral("ids"), QString::fromUtf8(ids)}, {QStringLiteral("resolution"), resolution}}, true, parseVideoUrls, std::move(cb));
}
} // namespace ncm::sdk
