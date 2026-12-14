#include "sdk/listen_data.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

using namespace ncm::sdk;
using ncm::test::expectParseError;

namespace {

QJsonObject artistObject(qint64 id, const QString &name)
{
    return {{"artistId", id}, {"artistName", name}, {"unknownArtistField", "ignored"}};
}

QJsonObject songObject(qint64 id, const QString &name, const QJsonArray &artists)
{
    return {{"songId", id}, {"songName", name}, {"albumName", QStringLiteral("album")},
            {"picUrl", QStringLiteral("http://p1.music.126.net/cover.jpg")}, {"playCount", 17},
            {"artists", artists}, {"unknownSongField", "ignored"}};
}

} // namespace

class ListenDataTest : public QObject {
    Q_OBJECT

private slots:
    void listenTotalAndRealtime()
    {
        const auto total = parseListenTotal({{"code", 200}, {"data", QJsonObject{{"totalDuration", 7200}}}});
        QVERIFY(total.ok() && total.value->seconds == 7200);
        for (const QJsonObject &root : {QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"data", QJsonObject{}}}, QJsonObject{{"code", 200}, {"data", QJsonValue::Null}}})
            expectParseError(parseListenTotal, root, QStringLiteral("api/content/activity/listen/data/total"), QStringLiteral("listenTotal.data"));
        expectParseError(parseListenTotal, {{"code", 200}, {"data", QStringLiteral("nope")}}, {}, QStringLiteral("listenTotal.data"), QStringLiteral("expected object"));
        expectParseError(parseListenTotal, {{"code", 200}, {"data", QJsonObject{{"totalDuration", QStringLiteral("7200")}}}}, {}, QStringLiteral("listenTotal.data.totalDuration"), QStringLiteral("expected number"));

        const QJsonObject dist{{"timeDistribution", QJsonObject{{"morning", 60}, {"night", 40}}}};
        const QJsonObject friends{{"friendCount", 3}, {"rank", 2}};
        const QJsonObject today{{"playCount", 7}, {"songCount", 5}};
        const auto rt = parseListenRealtime({{"code", 200}, {"data", QJsonObject{
            {"startTime", 1750000000000.0}, {"endTime", 1750604800000.0}, {"userNickName", QStringLiteral("Listener")},
            {"listenTimeDistributionBlock", dist}, {"weekFriendsListenBlock", friends}, {"weekTodayListenBlock", today}, {"unknownDataField", true}}}});
        QVERIFY2(rt.ok(), qPrintable(rt.error.message));
        QVERIFY(rt.value->startTime == 1750000000000 && rt.value->endTime == 1750604800000
                && rt.value->userNickName == QStringLiteral("Listener")
                && rt.value->listenTimeDistribution == dist && rt.value->weekFriends == friends && rt.value->weekToday == today);

        const auto rtMin = parseListenRealtime({{"code", 200}, {"data", QJsonObject{{"startTime", 1}}}});
        QVERIFY(rtMin.ok() && rtMin.value->startTime == 1 && rtMin.value->endTime == 0 && rtMin.value->userNickName.isEmpty() && rtMin.value->weekToday.isEmpty());

        for (const QJsonObject &root : {QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"data", QJsonObject{}}}, QJsonObject{{"code", 200}, {"data", QJsonValue::Null}}})
            expectParseError(parseListenRealtime, root, QStringLiteral("api/content/activity/listen/data/realtime/report"), QStringLiteral("listenRealtime.data"));
        expectParseError(parseListenRealtime, {{"code", 200}, {"data", QJsonObject{{"weekFriendsListenBlock", QStringLiteral("nope")}}}}, {}, QStringLiteral("listenRealtime.data.weekFriendsListenBlock"), QStringLiteral("expected object"));
        expectParseError(parseListenRealtime, {{"code", 200}, {"data", QJsonObject{{"userNickName", 7}}}}, {}, QStringLiteral("listenRealtime.data.userNickName"), QStringLiteral("expected string"));
    }

    void listenRank()
    {
        const auto parsed = parseListenRank({{"code", 200}, {"data", QJsonObject{
            {"startTime", 1750000000000.0}, {"endTime", 1750604800000.0}, {"songCount", 2},
            {"songItems", QJsonArray{songObject(42, QStringLiteral("First"), QJsonArray{artistObject(7, QStringLiteral("Alice")), artistObject(8, QStringLiteral("Bob"))}),
                                     songObject(43, QStringLiteral("Second"), QJsonArray{})}}}}});
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        QVERIFY(parsed.value->startTime == 1750000000000 && parsed.value->songCount == 2 && parsed.value->items.size() == 2);
        const ListenRankSong &s0 = parsed.value->items.first();
        QVERIFY(s0.id == 42 && s0.name == QStringLiteral("First") && s0.album == QStringLiteral("album")
                && s0.cover == QStringLiteral("http://p1.music.126.net/cover.jpg") && s0.playCount == 17
                && s0.artists.size() == 2 && s0.artists.at(0).id == 7 && s0.artists.at(0).name == QStringLiteral("Alice") && s0.artists.at(1).name == QStringLiteral("Bob"));
        QVERIFY(parsed.value->items.at(1).id == 43 && parsed.value->items.at(1).artists.isEmpty());
        QVERIFY(parseListenRank({{"code", 200}, {"data", QJsonObject{{"songCount", 0}}}}).value->items.isEmpty());

        for (const QJsonObject &root : {QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"data", QJsonObject{}}}, QJsonObject{{"code", 200}, {"data", QJsonValue::Null}}})
            expectParseError(parseListenRank, root, QStringLiteral("api/content/activity/listen/data/song/play/rank"), QStringLiteral("listenRank.data"));
        expectParseError(parseListenRank, {{"code", 200}, {"data", QJsonObject{{"songItems", QStringLiteral("nope")}}}}, {}, QStringLiteral("listenRank.data.songItems"), QStringLiteral("expected array"));
        expectParseError(parseListenRank, {{"code", 200}, {"data", QJsonObject{{"songItems", QJsonArray{42}}}}}, {}, QStringLiteral("listenRank.data.songItems[0]"), QStringLiteral("expected object"));
        QJsonObject badSong = songObject(42, QStringLiteral("First"), QJsonArray{}); badSong.insert("songName", 7);
        expectParseError(parseListenRank, {{"code", 200}, {"data", QJsonObject{{"songItems", QJsonArray{badSong}}}}}, {}, QStringLiteral("listenRank.data.songItems[0].songName"), QStringLiteral("expected string"));
        expectParseError(parseListenRank, {{"code", 200}, {"data", QJsonObject{{"songItems", QJsonArray{songObject(42, QStringLiteral("First"), QJsonArray{42})}}}}}, {}, QStringLiteral("listenRank.data.songItems[0].artists[0]"), QStringLiteral("expected object"));
        expectParseError(parseListenRank, {{"code", 200}, {"data", QJsonObject{{"songItems", QJsonArray{songObject(42, QStringLiteral("First"), QJsonArray{QJsonObject{{"artistId", 7}, {"artistName", 8}}})}}}}}, {}, QStringLiteral("listenRank.data.songItems[0].artists[0].artistName"), QStringLiteral("expected string"));
        QJsonObject badArtists = songObject(42, QStringLiteral("First"), QJsonArray{}); badArtists.insert("artists", "nope");
        expectParseError(parseListenRank, {{"code", 200}, {"data", QJsonObject{{"songItems", QJsonArray{badArtists}}}}}, {}, QStringLiteral("listenRank.data.songItems[0].artists"), QStringLiteral("expected array"));
    }
};

QTEST_GUILESS_MAIN(ListenDataTest)
#include "sdk_listen_data_test.moc"
