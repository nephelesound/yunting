#include "sdk/feed.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

using namespace ncm::sdk;
using ncm::test::expectParseError;

class SdkFeedTest : public QObject {
    Q_OBJECT

private slots:
    void parsesFeedsAndHomepageBlocks()
    {
        const QJsonObject mv{
            {"id", 10973299}, {"type", 5}, {"name", "Mute"}, {"copywriter", "编辑推荐：孟美岐全新个人EP主打歌"},
            {"picUrl", "http://cover/mv.jpg"}, {"duration", 184000}, {"playCount", 3348950},
            {"artistId", 12098023}, {"artistName", "孟美岐"},
            {"artists", QJsonArray{QJsonObject{{"id", 12098023}, {"name", "孟美岐"}}}}, {"alg", "featured"}, {"canDislike", false},
        };
        const auto mvs = parsePersonalizedMvs({{"code", 200}, {"category", 3}, {"result", QJsonArray{mv}}});
        QVERIFY2(mvs.ok(), qPrintable(mvs.error.message));
        QCOMPARE(mvs.value->size(), 1);
        const PersonalizedMv &firstMv = mvs.value->first();
        QCOMPARE(firstMv.id, qint64(10973299));
        QCOMPARE(firstMv.name, QStringLiteral("Mute"));
        QCOMPARE(firstMv.duration, qint64(184));
        QCOMPARE(firstMv.playCount, qint64(3348950));
        QCOMPARE(firstMv.artists, QStringList{QStringLiteral("孟美岐")});

        const auto contents = parsePrivateContents({{"code", 200}, {"name", "独家放送"}, {"result", QJsonArray{QJsonObject{
            {"id", 14514232}, {"type", 5}, {"name", "《超级面对面》第254期 keshi"},
            {"picUrl", "http://cover/private.jpg"}, {"sPicUrl", "http://cover/private-small.jpg"},
            {"url", "orpheus://private/14514232"}, {"alg", "featured"},
        }}}});
        QVERIFY(contents.ok() && contents.value->size() == 1);
        QCOMPARE(contents.value->first().id, qint64(14514232));
        QCOMPARE(contents.value->first().smallCover, QStringLiteral("http://cover/private-small.jpg"));

        const QJsonObject bannerBlock{
            {"blockCode", "HOMEPAGE_BANNER"}, {"showType", "BANNER"},
            {"extInfo", QJsonObject{{"banners", QJsonArray{QJsonObject{
                {"bannerId", "1717750651205666"}, {"typeTitle", "独家策划"}, {"mainTitle", QJsonValue::Null},
                {"pic", "http://cover/banner.jpg"}, {"url", "https://example.test/banner"}, {"targetType", 3000}}}}}},
        };
        const QJsonObject playlistBlock{
            {"blockCode", "HOMEPAGE_BLOCK_PLAYLIST_RCMD"}, {"showType", "HOMEPAGE_SLIDE_PLAYLIST"},
            {"creatives", QJsonArray{QJsonObject{{"creativeType", "list"}, {"uiElement", QJsonObject{{"mainTitle", QJsonObject{{"title", "歌单推荐"}}}}},
                {"resources", QJsonArray{QJsonObject{
                    {"resourceId", "17837791376"}, {"resourceType", "list"}, {"action", "orpheus://playlist/17837791376"},
                    {"uiElement", QJsonObject{{"mainTitle", QJsonObject{{"title", "私人雷达"}}}, {"subTitle", QJsonObject{{"title", "为你推荐"}}},
                                              {"image", QJsonObject{{"imageUrl", "http://cover/playlist.jpg"}}}, {"labelTexts", QJsonArray{QStringLiteral("流行"), QStringLiteral("夜晚")}}}},
                    {"resourceExtInfo", QJsonObject{{"playCount", 4899152}}}}}}}}},
        };
        const QJsonObject songBlock{
            {"blockCode", "HOMEPAGE_BLOCK_NEW_ALBUM_NEW_SONG"}, {"showType", "HOMEPAGE_NEW_SONG_NEW_ALBUM"},
            {"creatives", QJsonArray{QJsonObject{{"creativeType", "NEW_SONG_HOMEPAGE"}, {"uiElement", QJsonObject{{"mainTitle", QJsonObject{{"title", "新歌"}}}}},
                {"resources", QJsonArray{QJsonObject{
                    {"resourceId", "3447033086"}, {"resourceType", "song"}, {"action", "orpheus://song/3447033086"},
                    {"uiElement", QJsonObject{{"mainTitle", QJsonObject{{"title", "Thanks For The Lesson"}}}, {"image", QJsonObject{{"imageUrl", "http://cover/song.jpg"}}}}},
                    {"resourceExtInfo", QJsonObject{{"playCount", 1234}, {"songData", QJsonObject{{"artists", QJsonArray{QJsonObject{{"name", "Rosy赵露思"}}, QJsonObject{{"name", "Bia"}}}}}}}}}}}}}},
        };
        const QJsonObject unknownBlock{{"blockCode", "HOMEPAGE_VOICEBOOK_RCMD"}, {"showType", "SLIDE_RCMDLIKE_VOICELIST"}, {"dslData", QJsonObject{{"items", QJsonArray{}}}}};
        const auto hp = parseHomepageBlockPage({{"code", 200}, {"data", QJsonObject{
            {"cursor", "next-cursor"}, {"hasMore", true}, {"blocks", QJsonArray{bannerBlock, playlistBlock, songBlock, unknownBlock}}}}});
        QVERIFY2(hp.ok(), qPrintable(hp.error.message));
        QVERIFY(hp.value->cursor == QStringLiteral("next-cursor") && hp.value->hasMore && hp.value->blocks.size() == 4);
        QCOMPARE(hp.value->blocks.at(0).cards.first().title, QStringLiteral("独家策划"));
        QCOMPARE(hp.value->blocks.at(1).cards.first().labels, (QStringList{QStringLiteral("流行"), QStringLiteral("夜晚")}));
        QCOMPARE(hp.value->blocks.at(2).cards.first().artists, (QStringList{QStringLiteral("Rosy赵露思"), QStringLiteral("Bia")}));
        QVERIFY(hp.value->blocks.at(3).cards.isEmpty());

        const auto descFallback = parseHomepageBlockPage({{"code", 200}, {"data", QJsonObject{{"hasMore", false}, {"blocks", QJsonArray{QJsonObject{
            {"blockCode", "HOMEPAGE_BLOCK_NEW_HOT_COMMENT"}, {"showType", "NEW_HOT_COMMENT_WHITE_SKIN"},
            {"creatives", QJsonArray{QJsonObject{{"creativeType", "COMMENT_DETAIL"}, {"resources", QJsonArray{QJsonObject{
                {"resourceId", "52991590"}, {"resourceType", "orpheus"},
                {"uiElement", QJsonObject{{"mainTitle", QJsonObject{{"title", ""}, {"titleDesc", "人生何处不相逢"}}}, {"image", QJsonObject{{"imageUrl", "http://cover/comment.jpg"}}}}}}}}}}}}}}}}});
        QVERIFY(descFallback.ok() && descFallback.value->blocks.first().cards.first().title == QStringLiteral("人生何处不相逢"));

        QVERIFY(parsePersonalizedMvs({{"code", 200}, {"result", QJsonArray{}}}).value->isEmpty());
        QVERIFY(parsePrivateContents({{"code", 200}, {"result", QJsonArray{}}}).value->isEmpty());
        QVERIFY(parseHomepageBlockPage({{"code", 200}, {"data", QJsonObject{{"blocks", QJsonArray{}}}}}).value->blocks.isEmpty());
    }

    void rejectsMalformedInputs()
    {
        expectParseError(parsePersonalizedMvs, {{"code", 200}}, QStringLiteral("api/personalized/mv"), QStringLiteral("result"), QStringLiteral("missing array"));
        expectParseError(parsePersonalizedMvs, {{"code", 200}, {"result", QJsonArray{QJsonObject{{"id", "not-a-number"}}}}}, QStringLiteral("api/personalized/mv"), QStringLiteral("result[0]"), QStringLiteral("result[0].id"));
        expectParseError(parsePersonalizedMvs, {{"code", 200}, {"result", QJsonArray{42}}}, {}, QStringLiteral("result[0]"));
        expectParseError(parsePrivateContents, {{"code", 200}}, QStringLiteral("api/personalized/privatecontent"), QStringLiteral("result"), QStringLiteral("missing array"));
        expectParseError(parseHomepageBlockPage, {{"code", 200}}, QStringLiteral("api/homepage/block/page"), QStringLiteral("data"), QStringLiteral("missing object"));
        expectParseError(parseHomepageBlockPage, {{"code", 200}, {"data", QJsonObject{{"hasMore", false}}}}, QStringLiteral("api/homepage/block/page"), QStringLiteral("data.blocks"), QStringLiteral("missing array"));
        expectParseError(parseHomepageBlockPage, {{"code", 200}, {"data", QJsonObject{{"blocks", QStringLiteral("not-an-array")}}}}, QStringLiteral("api/homepage/block/page"), QStringLiteral("data.blocks"), QStringLiteral("expected array"));
    }
};

QTEST_GUILESS_MAIN(SdkFeedTest)
#include "sdk_feed_test.moc"
