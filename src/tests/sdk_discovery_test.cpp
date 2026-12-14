// Typed Discovery SDK contract: songs, albums, playlists and tags.
#include "sdk/discovery.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;

class SdkDiscoveryTest : public QObject {
    Q_OBJECT

private slots:
    void parsesNewSongs()
    {
        const auto result = parseNewSongs({{"code", 200}, {"result", QJsonArray{QJsonObject{
            {"id", 1}, {"picUrl", "http://fallback"}, {"song", QJsonObject{
                {"id", 1}, {"name", "新歌"}, {"duration", 210500}, {"fee", 1}, {"mv", 77},
                {"artists", QJsonArray{QJsonObject{{"id", 3}, {"name", "歌手"}}}},
                {"album", QJsonObject{{"id", 4}, {"name", "专辑"}, {"picUrl", "http://cover"}}},
                {"alia", QJsonArray{QStringLiteral("别名")}}, {"sq", QJsonObject{{"br", 999000}}}}}}}}});
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        QCOMPARE(result.value->size(), 1);
        const NewSong &out = result.value->first();
        QVERIFY(out.songId == 1 && out.name == QStringLiteral("新歌") && out.artists.size() == 1
                && out.artists.first().id == 3 && out.artists.first().name == QStringLiteral("歌手")
                && out.albumId == 4 && out.cover == QStringLiteral("http://cover") && out.duration == 210
                && out.fee == 1 && out.alias == QStringLiteral("别名") && out.quality == QStringLiteral("lossless") && out.mv == 77);

        const Track track = trackFromNewSong(out);
        QVERIFY(track.id == 1 && track.cover == QStringLiteral("http://cover"));
        const QVariantMap map = trackToVariantMap(track, QString(), 0);
        QVERIFY(map.value("cover") == "http://cover" && !map.value("playable").toBool()
                && map.value("blockedBy") == "vip" && map.size() == 16);
    }

    void parsesAlbums()
    {
        const QJsonObject artist{{"id", 8}, {"name", "主歌手"}};
        const auto result = parseNewAlbums({{"code", 200}, {"albums", QJsonArray{QJsonObject{
            {"id", 2}, {"name", "新碟"}, {"picUrl", "http://album"}, {"publishTime", 1700000000000.0},
            {"artist", artist}, {"artists", QJsonArray{artist}}, {"size", 10}}}}});
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        QVERIFY(result.value->first().id == 2 && result.value->first().artistName == QStringLiteral("主歌手")
                && result.value->first().publishTime == 1700000000000 && result.value->first().size == 10);
    }

    void parsesPlaylistPage()
    {
        const auto result = parseHighQualityPlaylists({{"code", 200}, {"more", true}, {"lasttime", 777},
            {"playlists", QJsonArray{QJsonObject{
                {"id", 5}, {"name", "精品"}, {"coverImgUrl", "http://p"}, {"description", "desc"},
                {"trackCount", 12}, {"playCount", 34}, {"subscribedCount", 56},
                {"creator", QJsonObject{{"userId", 9}, {"nickname", "歌单主"}}}, {"updateTime", 1234}}}}});
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        QVERIFY(result.value->more && result.value->lasttime == 777);
        const HighQualityPlaylist &out = result.value->items.first();
        QVERIFY(out.id == 5 && out.creatorId == 9 && out.creatorName == QStringLiteral("歌单主") && out.trackCount == 12);
    }

    void parsesTagsAndCatalogueAndBanners()
    {
        const auto tags = parseHighQualityTags({{"code", 200}, {"tags", QJsonArray{QJsonObject{{"id", 1}, {"name", "华语"}, {"type", 0}, {"category", 1}, {"hot", true}}}}});
        QVERIFY(tags.ok() && tags.value->first().name == QStringLiteral("华语") && tags.value->first().hot);

        const auto cat = parsePlaylistCatalogue({{"code", 200}, {"all", QJsonObject{{"name", "全部歌单"}, {"resourceCount", 1000}}},
            {"sub", QJsonArray{QJsonObject{{"name", "流行"}, {"category", 1}, {"resourceCount", 919}, {"hot", true}}}}});
        QVERIFY(cat.ok() && cat.value->allName == QStringLiteral("全部歌单") && cat.value->tags.size() == 1
                && cat.value->tags.first().name == QStringLiteral("流行") && cat.value->tags.first().category == 1
                && cat.value->tags.first().count == 919 && cat.value->tags.first().hot);

        const auto ban = parseBanners({{"code", 200}, {"banners", QJsonArray{QJsonObject{
            {"typeTitle", "新碟"}, {"imageUrl", "http://banner"}, {"url", "orpheus://album/1"}, {"targetType", 10}, {"targetId", 1}}}}});
        QVERIFY(ban.ok() && ban.value->size() == 1 && ban.value->first().targetType == 10 && ban.value->first().targetId == 1);
    }

    void missingArrayIsParseError()
    {
        const auto result = parseNewSongs(QJsonObject{{"code", 200}});
        QVERIFY(!result.ok());
        QCOMPARE(result.error.kind, ErrorKind::Parse);
        QVERIFY(result.error.message.contains(QStringLiteral("result")));
    }
};

QTEST_GUILESS_MAIN(SdkDiscoveryTest)
#include "sdk_discovery_test.moc"
