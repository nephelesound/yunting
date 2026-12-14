#include "sdk/search_suggest.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;
using namespace ncm::test;

class SdkSearchSuggestTest : public QObject {
    Q_OBJECT
    static QJsonObject artistObject()
    {
        return {{"id", 1}, {"name", "歌手甲"}, {"picUrl", "http://p1.music.126.net/artist.jpg"},
                {"alias", QJsonArray{QStringLiteral("Alias A")}}, {"albumSize", 12}, {"picId", 123}};
    }

private slots:
    void parsesSuggestions()
    {
        const QJsonObject song{{"id", 11}, {"name", "歌曲甲"}, {"alias", QJsonArray{QStringLiteral("副标题")}},
            {"artists", QJsonArray{QJsonObject{{"id", 1}, {"name", "歌手甲"}, {"picUrl", QJsonValue::Null}}, QJsonObject{{"id", 2}, {"name", "歌手乙"}}}},
            {"album", QJsonObject{{"id", 21}, {"name", "专辑甲"}, {"artist", QJsonObject{{"id", 3}, {"name", "专辑歌手"}}}, {"picId", 456}}},
            {"duration", 215500}, {"fee", 1}, {"mvid", 789}};
        const QJsonObject album{{"id", 21}, {"name", "专辑甲"}, {"artist", QJsonObject{{"id", 1}, {"name", "歌手甲"}}}, {"publishTime", 1700000000000.0}, {"size", 10}, {"picId", 456}};
        const QJsonObject playlist{{"id", 31}, {"name", "歌单甲"}, {"coverImgUrl", "http://p1.music.126.net/playlist.jpg"},
            {"description", "歌单简介"}, {"trackCount", 20}, {"playCount", 100}, {"userId", 41}, {"creator", QJsonValue::Null}, {"specialType", 0}};
        const auto parsed = parseSearchSuggestions({{"code", 200}, {"result", QJsonObject{
            {"order", QJsonArray{"songs", "artists", "albums", "playlists"}}, {"artists", QJsonArray{artistObject()}},
            {"songs", QJsonArray{song}}, {"albums", QJsonArray{album}}, {"playlists", QJsonArray{playlist}}}}}, QStringLiteral("歌手"));
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        const SearchSuggestions &o = *parsed.value;
        QVERIFY(o.query == "歌手" && o.order == (QStringList{"songs", "artists", "albums", "playlists"})
                && o.artists.size() == 1 && o.artists.first().id == 1 && o.artists.first().name == "歌手甲"
                && o.artists.first().cover == "http://p1.music.126.net/artist.jpg" && o.artists.first().alias == QStringList{QStringLiteral("Alias A")}
                && o.songs.size() == 1 && o.songs.first().id == 11 && o.songs.first().name == "歌曲甲"
                && o.songs.first().artists == (QStringList{"歌手甲", "歌手乙"}) && o.songs.first().alias == QStringList{QStringLiteral("副标题")}
                && o.songs.first().albumId == 21 && o.songs.first().albumName == "专辑甲" && o.songs.first().duration == 215
                && o.albums.size() == 1 && o.albums.first().id == 21 && o.albums.first().artistId == 1
                && o.albums.first().publishTime == 1700000000000LL && o.albums.first().size == 10
                && o.playlists.size() == 1 && o.playlists.first().id == 31 && o.playlists.first().cover == "http://p1.music.126.net/playlist.jpg"
                && o.playlists.first().description == "歌单简介" && o.playlists.first().trackCount == 20 && o.playlists.first().playCount == 100
                && o.playlists.first().creatorId == 41);
    }

    void emptyResultsAreSuccess()
    {
        for (const QJsonObject &res : {QJsonObject{}, QJsonObject{{"artists", QJsonArray{}}, {"songs", QJsonArray{}}, {"albums", QJsonArray{}}, {"playlists", QJsonArray{}}, {"order", QJsonArray{}}}}) {
            const auto parsed = parseSearchSuggestions({{"code", 200}, {"result", res}});
            QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
            QVERIFY(parsed.value->artists.isEmpty() && parsed.value->songs.isEmpty() && parsed.value->albums.isEmpty() && parsed.value->playlists.isEmpty() && parsed.value->order.isEmpty());
        }
    }

    void parseErrorsRejectInvalidShapes()
    {
        QJsonObject badArtist = artistObject(); badArtist.insert(QStringLiteral("id"), QStringLiteral("1"));
        checkParseError(parseSearchSuggestions({{"code", 200}, {"result", QJsonObject{{"songs", QJsonArray{7}}}}}), "api/search/suggest/web", "searchSuggest.result.songs[0]", "expected object");
        checkParseError(parseSearchSuggestions({{"code", 200}}), "api/search/suggest/web", "searchSuggest.result", "missing object");
        checkParseError(parseSearchSuggestions({{"code", 200}, {"result", QJsonArray{}}}), "api/search/suggest/web", "searchSuggest.result", "expected object");
        checkParseError(parseSearchSuggestions({{"code", 200}, {"result", QJsonObject{{"artists", QJsonArray{badArtist}}}}}), "api/search/suggest/web", "searchSuggest.result.artists[0]", "expected number");
        checkParseError(parseSearchSuggestions({{"code", 200}, {"result", QJsonObject{{"albums", QJsonObject{}}}}}), "api/search/suggest/web", "searchSuggest.result.albums", "expected array");
    }
};

QTEST_GUILESS_MAIN(SdkSearchSuggestTest)
#include "sdk_search_suggest_test.moc"
