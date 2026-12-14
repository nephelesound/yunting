#pragma once
/**
 * Video SDK: typed read models and parsers for cloud-video timeline, detail, and signed play URLs.
 */
#include "sdk/sdk_result.h"

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <functional>

class NcmClient;

namespace ncm::sdk {

struct VideoResolution { int resolution = 0; qint64 size = 0; };
struct VideoCreator { qint64 userId = 0; QString nickname, avatarUrl, signature; };
struct VideoGroup { qint64 id = 0; QString name; };
struct VideoPlayUrl { QString vid, url; qint64 size = 0, validityTime = 0; bool needPay = false; int resolution = 0; };

struct Video {
    QString vid; int type = 0; QString title, description, cover, threadId;
    qint64 duration = 0, previewDuration = 0, publishTime = 0, playCount = 0;
    qint64 praisedCount = 0, commentCount = 0, shareCount = 0, subscribeCount = 0;
    bool praised = false, subscribed = false, hasRelatedGameAd = false;
    int authType = 0, width = 0, height = 0; QString previewUrl;
    VideoCreator creator; QList<VideoGroup> groups; QList<VideoResolution> resolutions; VideoPlayUrl urlInfo;
};
struct VideoTimelinePage { QList<Video> items; bool more = false; int offset = 0; };

using VideoTimelineCallback = std::function<void(Result<VideoTimelinePage>)>;
using VideoDetailCallback = std::function<void(Result<Video>)>;
using VideoPlayUrlsCallback = std::function<void(Result<QList<VideoPlayUrl>>)>;

void fetchRecommendedVideos(NcmClient &client, int offset, QObject *context, VideoTimelineCallback callback);
void fetchVideoDetail(NcmClient &client, QString vid, QObject *context, VideoDetailCallback callback);
void fetchVideoUrls(NcmClient &client, QString vid, int resolution, QObject *context, VideoPlayUrlsCallback callback);

Result<VideoTimelinePage> parseRecommendedVideos(const QJsonObject &root);
Result<Video> parseVideoDetail(const QJsonObject &root);
Result<QList<VideoPlayUrl>> parseVideoUrls(const QJsonObject &root);

} // namespace ncm::sdk
