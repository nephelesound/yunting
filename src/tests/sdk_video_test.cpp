#include "sdk/video.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;
using ncm::test::expectParseError;

namespace {
QJsonObject creatorObject() { return {{"userId", 42}, {"nickname", "创作者"}, {"avatarUrl", "http://avatar"}, {"signature", "签名"}}; }
QJsonArray groupArray() { return {QJsonObject{{"id", 1}, {"name", "音乐"}}, QJsonObject{{"id", 2}, {"name", "现场"}}}; }
QJsonArray resolutionArray() { return {QJsonObject{{"resolution", 480}, {"size", 1000}}, QJsonObject{{"resolution", 1080}, {"size", 2000}}}; }
} // namespace

class SdkVideoTest : public QObject {
    Q_OBJECT
private slots:
    void parsesTimelineDetailAndPlayUrls()
    {
        const QJsonObject tlData{
            {"vid", "A1B2C3D4"}, {"threadId", "R_VI_62_A1B2C3D4"}, {"title", "视频标题"}, {"description", "视频简介"},
            {"coverUrl", "http://cover"}, {"durationms", 213999.0}, {"previewDurationms", 5999}, {"playTime", 12345.0},
            {"praisedCount", 7}, {"commentCount", 8}, {"shareCount", 9}, {"praised", true}, {"subscribed", true},
            {"hasRelatedGameAd", false}, {"width", 1920}, {"height", 1080}, {"previewUrl", "http://preview"},
            {"creator", creatorObject()}, {"videoGroup", groupArray()}, {"resolutions", resolutionArray()},
            {"urlInfo", QJsonObject{{"id", "A1B2C3D4"}, {"url", "http://vod.example/video.mp4?token=a&sign=b"},
                                    {"size", 45648236.0}, {"validityTime", 1200}, {"needPay", false}, {"r", 1080}}},
        };
        const auto tl = parseRecommendedVideos({{"code", 200}, {"hasmore", true}, {"msg", "发现了更多新内容"},
            {"datas", QJsonArray{QJsonObject{{"type", 1}, {"displayed", false}, {"alg", "special_first_page_rcmd"}, {"data", tlData}}}}});
        QVERIFY2(tl.ok(), qPrintable(tl.error.message));
        const Video &v = tl.value->items.first();
        QVERIFY(tl.value->more && tl.value->offset == 0 && tl.value->items.size() == 1
                && v.vid == "A1B2C3D4" && v.title == "视频标题" && v.duration == 213 && v.previewDuration == 5 && v.playCount == 12345
                && v.praised && v.subscribed && !v.hasRelatedGameAd && v.width == 1920 && v.height == 1080
                && v.creator.nickname == "创作者" && v.groups.size() == 2 && v.resolutions.at(1).resolution == 1080
                && v.urlInfo.url == "http://vod.example/video.mp4?token=a&sign=b" && v.urlInfo.size == 45648236 && v.urlInfo.resolution == 1080);

        const auto min = parseRecommendedVideos({{"code", 200}, {"datas", QJsonArray{QJsonObject{{"data", QJsonObject{{"vid", "MINIMAL"}, {"title", "只有标题"}}}}}}});
        const auto skip = parseRecommendedVideos({{"code", 200}, {"datas", QJsonArray{QJsonObject{{"type", 9}, {"data", QJsonObject{}}}}}});
        const auto detail = parseVideoDetail({{"code", 200}, {"message", "success"}, {"data", QJsonObject{
            {"vid", "A1B2C3D4"}, {"title", "详情标题"}, {"description", "详情简介"}, {"coverUrl", "http://detail-cover"},
            {"threadId", "R_VI_62_A1B2C3D4"}, {"durationms", 213999.0}, {"publishTime", 1700000000000.0},
            {"playTime", 88}, {"praisedCount", 11}, {"commentCount", 12}, {"shareCount", 13}, {"subscribeCount", 14},
            {"hasRelatedGameAd", true}, {"authType", 1}, {"width", 1920}, {"height", 1080},
            {"creator", creatorObject()}, {"videoGroup", groupArray()}, {"resolutions", resolutionArray()}}}});
        const auto urls = parseVideoUrls({{"code", 200}, {"urls", QJsonArray{QJsonObject{
            {"id", "A1B2C3D4"}, {"url", "http://vod.example/video.mp4?token=abc&sign=def"}, {"size", 45648236.0}, {"validityTime", 1200}, {"needPay", true}, {"r", 720}}}}});
        const auto emptyUrls = parseVideoUrls({{"code", 200}, {"urls", QJsonArray{}}});
        QVERIFY(min.ok() && !min.value->more && min.value->items.first().vid == "MINIMAL" && min.value->items.first().urlInfo.url.isEmpty()
                && skip.ok() && skip.value->items.isEmpty()
                && detail.ok() && detail.value->title == "详情标题" && detail.value->publishTime == 1700000000000LL
                && detail.value->subscribeCount == 14 && detail.value->hasRelatedGameAd && detail.value->urlInfo.url.isEmpty()
                && urls.ok() && urls.value->size() == 1 && urls.value->first().url == "http://vod.example/video.mp4?token=abc&sign=def"
                && urls.value->first().needPay && urls.value->first().resolution == 720 && emptyUrls.ok() && emptyUrls.value->isEmpty());
    }

    void rejectsMalformedInputs()
    {
        const QString tlEp = QStringLiteral("videotimeline/get"), dtEp = QStringLiteral("cloudvideo/v1/video/detail"), urlEp = QStringLiteral("cloudvideo/playurl");
        expectParseError(parseRecommendedVideos, {{"code", 200}}, tlEp, "video.timeline.datas", "missing array");
        expectParseError(parseRecommendedVideos, {{"code", 200}, {"datas", "not-an-array"}}, tlEp, "video.timeline.datas", "expected array");
        expectParseError(parseRecommendedVideos, {{"code", 200}, {"datas", QJsonArray{QJsonObject{{"type", 1}, {"data", "not-an-object"}}}}}, {}, "video.timeline.datas[0]", "video.timeline.datas[0].data");
        expectParseError(parseRecommendedVideos, {{"code", 200}, {"datas", QJsonArray{QJsonObject{{"data", QJsonObject{{"vid", "A1B2C3D4"}, {"creator", "not-an-object"}}}}}}}, {}, "video.timeline.datas[0].data", "creator");
        expectParseError(parseRecommendedVideos, {{"code", 200}, {"datas", QJsonArray{QJsonObject{{"data", QJsonObject{{"vid", "A1B2C3D4"}, {"resolutions", QJsonArray{"bad"}}}}}}}}, {}, "video.timeline.datas[0].data.resolutions[0]", "expected object");

        expectParseError(parseVideoDetail, {{"code", 200}, {"data", QJsonObject{{"title", "没有 id"}}}}, {}, "video.detail.data.vid");
        expectParseError(parseVideoDetail, {{"code", 200}}, dtEp, "video.detail.data", "missing object");
        expectParseError(parseVideoDetail, {{"code", 200}, {"data", "not-an-object"}}, {}, "video.detail.data", "expected object");
        expectParseError(parseVideoDetail, {{"code", 200}, {"data", QJsonObject{{"vid", 1234}}}}, dtEp, "video.detail.data", "data.vid");

        expectParseError(parseVideoUrls, {{"code", 200}}, urlEp, "video.playUrls.urls", "missing array");
        expectParseError(parseVideoUrls, {{"code", 200}, {"urls", QJsonObject{}}}, {}, "video.playUrls.urls", "expected array");
        expectParseError(parseVideoUrls, {{"code", 200}, {"urls", QJsonArray{"bad"}}}, {}, "video.playUrls.urls[0]", "expected object");
        expectParseError(parseVideoUrls, {{"code", 200}, {"urls", QJsonArray{QJsonObject{{"id", "A1B2C3D4"}, {"url", 42}, {"r", 720}}}}}, {}, "video.playUrls.urls[0]", ".url");
    }
};

QTEST_GUILESS_MAIN(SdkVideoTest)
#include "sdk_video_test.moc"
