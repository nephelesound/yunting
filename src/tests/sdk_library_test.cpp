#include "sdk/library.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

using namespace ncm::sdk;
using ncm::test::expectParseError;

class SdkLibraryTest : public QObject {
    Q_OBJECT

    static QJsonObject artistObject()
    {
        return {{"info", "新碟上架"}, {"id", 17028}, {"name", "水樹奈々"}, {"trans", "水树奈奈"},
                {"alias", QJsonArray{"Mizuki Nana"}}, {"albumSize", 89}, {"mvSize", 3},
                {"picUrl", "https://p1.music.126.net/artist.jpg"}, {"img1v1Url", "https://p2.music.126.net/artist.jpg"}};
    }

    static QJsonObject mvObject(const QString &vid)
    {
        return {{"type", 0}, {"title", "你的微笑"}, {"durationms", 265000},
                {"creator", QJsonArray{QJsonObject{{"userId", 1001}, {"userName", "示例艺人"}}}},
                {"playTime", 782783}, {"coverUrl", "https://p1.music.126.net/mv.jpg"}, {"vid", vid}};
    }

private slots:
    void parsesArtistAlbumAndMvPages()
    {
        const auto ar = parseSubscribedArtists({{"code", 200}, {"count", 2}, {"hasMore", true}, {"data", QJsonArray{artistObject()}}});
        QVERIFY2(ar.ok(), qPrintable(ar.error.message));
        QVERIFY(ar.value->count == 2 && ar.value->hasMore && ar.value->offset == 0 && ar.value->items.size() == 1);
        const SubscribedArtist &a = ar.value->items.first();
        QVERIFY(a.id == 17028 && a.name == QStringLiteral("水樹奈々") && a.trans == QStringLiteral("水树奈奈")
                && a.cover == QStringLiteral("https://p1.music.126.net/artist.jpg") && a.alias == QStringList{QStringLiteral("Mizuki Nana")}
                && a.albumSize == 89 && a.mvSize == 3 && a.latestInfo == QStringLiteral("新碟上架"));

        const auto al = parseSubscribedAlbums({{"code", 200}, {"count", 1}, {"paidCount", 1}, {"hasMore", false}, {"data", QJsonArray{QJsonObject{
            {"id", 81347636}, {"name", "戦姫絶唱シンフォギアXV キャラクターソング6"}, {"picUrl", "https://p1.music.126.net/album.jpg"},
            {"artists", QJsonArray{QJsonObject{{"id", 17028}, {"name", "水樹奈々"}}, QJsonObject{{"id", 42}, {"name", "合唱"}}}},
            {"size", 4}, {"subTime", 1568863447079.0}, {"alias", QJsonArray{"角色歌6"}}, {"msg", QJsonArray{}}, {"transNames", QJsonArray{}},
        }}}});
        QVERIFY2(al.ok(), qPrintable(al.error.message));
        QVERIFY(al.value->count == 1 && al.value->paidCount == 1 && !al.value->hasMore && al.value->items.size() == 1);
        const SubscribedAlbum &ab = al.value->items.first();
        QVERIFY(ab.id == 81347636 && ab.artistId == 17028 && ab.size == 4 && ab.subTime == 1568863447079LL);
        QCOMPARE(ab.artists, (QStringList{QStringLiteral("水樹奈々"), QStringLiteral("合唱")}));
        QCOMPARE(ab.alias, QStringList{QStringLiteral("角色歌6")});

        const auto mv = parseSubscribedMvs({{"code", 200}, {"count", 2}, {"hasMore", true},
            {"data", QJsonArray{mvObject(QStringLiteral("5307442")), mvObject(QStringLiteral("4E673ABCA5B939B889FDE4A2B148C2BD"))}}});
        QVERIFY2(mv.ok(), qPrintable(mv.error.message));
        QVERIFY(mv.value->count == 2 && mv.value->hasMore && mv.value->items.size() == 2);
        const SubscribedMv &m = mv.value->items.first();
        QVERIFY(m.id == QStringLiteral("5307442") && m.duration == 265 && m.playCount == 782783
                && m.creatorId == 1001 && m.creatorName == QStringLiteral("示例艺人"));
        QCOMPARE(mv.value->items.at(1).id, QStringLiteral("4E673ABCA5B939B889FDE4A2B148C2BD"));
    }

    void handlesEmptyNullDefaultsAndFallbacks()
    {
        for (const QJsonValue &data : {QJsonValue(QJsonArray{}), QJsonValue(QJsonValue::Null)}) {
            const QJsonObject root{{"code", 200}, {"count", 0}, {"hasMore", false}, {"data", data}};
            QVERIFY(parseSubscribedArtists(root).value->items.isEmpty());
            QVERIFY(parseSubscribedAlbums(root).value->items.isEmpty());
            QVERIFY(parseSubscribedMvs(root).value->items.isEmpty());
        }

        const auto minArtist = parseSubscribedArtists({{"code", 200}, {"data", QJsonArray{QJsonObject{{"id", 5}}}}});
        QVERIFY(minArtist.ok() && minArtist.value->items.first().id == 5 && minArtist.value->items.first().name.isEmpty());
        const auto minMv = parseSubscribedMvs({{"code", 200}, {"data", QJsonArray{QJsonObject{{"vid", "abc"}}}}});
        QVERIFY(minMv.ok() && minMv.value->items.first().id == QStringLiteral("abc") && minMv.value->items.first().duration == 0);
        const auto fallbackCover = parseSubscribedArtists({{"code", 200}, {"data", QJsonArray{QJsonObject{{"id", 9}, {"img1v1Url", "https://p2.music.126.net/avatar.jpg"}}}}});
        QCOMPARE(fallbackCover.value->items.first().cover, QStringLiteral("https://p2.music.126.net/avatar.jpg"));
    }

    void rejectsMalformedInputs()
    {
        expectParseError(parseSubscribedArtists, {{"code", 200}}, QStringLiteral("artist/sublist"), QStringLiteral("library.artists.data"), QStringLiteral("missing array"));
        expectParseError(parseSubscribedAlbums, {{"code", 200}}, QStringLiteral("album/sublist"), QStringLiteral("library.albums.data"));
        expectParseError(parseSubscribedMvs, {{"code", 200}}, QStringLiteral("cloudvideo/allvideo/sublist"), QStringLiteral("library.mvs.data"));

        const QJsonObject badItem{{"code", 200}, {"data", QJsonArray{7}}};
        expectParseError(parseSubscribedArtists, badItem, {}, QStringLiteral("library.artists.data[0]"), QStringLiteral("expected object"));
        expectParseError(parseSubscribedAlbums, badItem, {}, QStringLiteral("library.albums.data[0]"));
        expectParseError(parseSubscribedMvs, badItem, {}, QStringLiteral("library.mvs.data[0]"));

        QJsonObject badId = artistObject(); badId.insert("id", "17028");
        expectParseError(parseSubscribedArtists, {{"code", 200}, {"data", QJsonArray{badId}}}, QStringLiteral("artist/sublist"), QStringLiteral("library.artists.data[0]"), QStringLiteral("expected number"));
        expectParseError(parseSubscribedMvs, {{"code", 200}, {"data", QJsonArray{QJsonObject{{"title", "无 id"}}}}}, {}, QStringLiteral("library.mvs.data[0]"), QStringLiteral("vid"));
    }
};

QTEST_GUILESS_MAIN(SdkLibraryTest)
#include "sdk_library_test.moc"
