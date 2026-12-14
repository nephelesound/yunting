#include "sdk/account_feed.h"
#include "test_http.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

using namespace ncm::sdk;
using ncm::test::expectParseError;

namespace {
QJsonObject toplistRow(qint64 id, const QString &name)
{
    return {{"id", id}, {"name", name}, {"coverImgUrl", "http://p1.music.126.net/cover.jpg"}, {"updateFrequency", "weekly"}, {"trackCount", 100},
            {"tracks", QJsonArray{QJsonObject{{"first", "song-a"}, {"second", "artist-a"}}, QJsonObject{{"first", "song-b"}, {"second", "artist-b"}}}},
            {"unknownField", "ignored"}};
}
QJsonObject hotSearchRow(qint64 score, const QString &word) { return {{"searchWord", word}, {"content", "note"}, {"score", score}, {"unknownField", true}}; }
} // namespace

class AccountFeedTest : public QObject {
    Q_OBJECT
private slots:
    void parsesAndCapsToplists()
    {
        const auto parsed = parseToplists({{"code", 200}, {"list", QJsonArray{toplistRow(42, "Chart A"), toplistRow(7, "Chart B")}}});
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        const Toplist &first = parsed.value->first();
        QVERIFY(parsed.value->size() == 2 && first.id == 42.0 && first.name == "Chart A" && first.count == 100.0 && first.preview.size() == 2
                && first.cover == "http://p1.music.126.net/cover.jpg" && first.update == "weekly"
                && first.preview.at(0).name == "song-a" && first.preview.at(1).artist == "artist-b" && parsed.value->at(1).id == 7.0);

        QJsonArray rows{toplistRow(42, "first"), toplistRow(7, "second")};
        for (int i = 0; i < 10; ++i) rows.append(toplistRow(100 + i, QStringLiteral("row-%1").arg(i)));
        rows.append(QJsonObject{{"id", "bad"}}); rows.append(toplistRow(999, "ignored"));
        const auto capped = parseToplists({{"code", 200}, {"list", rows}});
        QVERIFY(capped.ok() && capped.value->size() == 12 && capped.value->at(0).id == 42.0 && capped.value->at(11).id == 109.0);

        for (const QJsonObject &r : {QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"list", QJsonValue::Null}}, QJsonObject{{"code", 200}, {"list", QJsonArray{}}}})
            QVERIFY(parseToplists(r).value->isEmpty());
        const QJsonObject nulls{{"id", QJsonValue::Null}, {"name", QJsonValue::Null}, {"coverImgUrl", QJsonValue::Null},
                                {"updateFrequency", QJsonValue::Null}, {"trackCount", QJsonValue::Null}, {"tracks", QJsonValue::Null}};
        for (const QJsonObject &item : {QJsonObject{}, nulls}) {
            const auto d = parseToplists({{"code", 200}, {"list", QJsonArray{item}}}).value->first();
            QVERIFY(d.id == 0.0 && d.name.isEmpty() && d.cover.isEmpty() && d.update.isEmpty() && d.count == 0.0 && d.preview.isEmpty());
        }
    }

    void toplistErrors()
    {
        const QString ep = QStringLiteral("api/toplist/detail");
        expectParseError(parseToplists, {{"code", 200}, {"list", "nope"}}, ep, "toplists.list", "expected array");
        expectParseError(parseToplists, {{"code", 200}, {"list", QJsonArray{42}}}, ep, "toplists.list[0]", "expected object");
        for (const auto &[field, val, path] : std::initializer_list<std::tuple<QString, QJsonValue, QString>>{
                 {"id", "42", "toplists.list[0].id"}, {"name", 42, "toplists.list[0].name"}, {"coverImgUrl", 42, "toplists.list[0].coverImgUrl"},
                 {"updateFrequency", 42, "toplists.list[0].updateFrequency"}, {"trackCount", "many", "toplists.list[0].trackCount"}, {"tracks", QJsonObject{}, "toplists.list[0].tracks"}}) {
            QJsonObject row = toplistRow(42, "Chart"); row.insert(field, val);
            expectParseError(parseToplists, {{"code", 200}, {"list", QJsonArray{row}}}, ep, path);
        }
        QJsonObject badPrev = toplistRow(42, "Chart"); badPrev.insert("tracks", QJsonArray{42});
        expectParseError(parseToplists, {{"code", 200}, {"list", QJsonArray{badPrev}}}, {}, "toplists.list[0].tracks[0]", "expected object");
        badPrev.insert("tracks", QJsonArray{QJsonObject{{"first", "song"}, {"second", 42}}});
        expectParseError(parseToplists, {{"code", 200}, {"list", QJsonArray{badPrev}}}, {}, "toplists.list[0].tracks[0].second", "expected string");
    }

    void parsesHotSearchesAndLikedIds()
    {
        const auto hs = parseHotSearches({{"code", 200}, {"data", QJsonArray{hotSearchRow(999, "first"), hotSearchRow(7, "second")}}});
        QVERIFY(hs.ok() && hs.value->size() == 2 && hs.value->at(0).word == "first" && hs.value->at(0).note == "note"
                && hs.value->at(0).score == 999.0 && hs.value->at(1).score == 7.0);

        QJsonArray hsRows; for (int i = 0; i < 20; ++i) hsRows.append(hotSearchRow(1000 - i, QStringLiteral("word-%1").arg(i)));
        hsRows.append(QJsonObject{{"searchWord", 42}});
        const auto hsCap = parseHotSearches({{"code", 200}, {"data", hsRows}});
        QVERIFY(hsCap.ok() && hsCap.value->size() == 20 && hsCap.value->last().word == "word-19" && hsCap.value->last().score == 981.0);

        for (const QJsonObject &r : {QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"data", QJsonValue::Null}}, QJsonObject{{"code", 200}, {"data", QJsonArray{}}}})
            QVERIFY(parseHotSearches(r).value->isEmpty());
        for (const QJsonObject &item : {QJsonObject{}, QJsonObject{{"searchWord", QJsonValue::Null}, {"content", QJsonValue::Null}, {"score", QJsonValue::Null}}}) {
            const auto d = parseHotSearches({{"code", 200}, {"data", QJsonArray{item}}}).value->first();
            QVERIFY(d.word.isEmpty() && d.note.isEmpty() && d.score == 0.0);
        }

        const QString hsEp = QStringLiteral("api/hotsearchlist/get");
        expectParseError(parseHotSearches, {{"code", 200}, {"data", QJsonObject{}}}, hsEp, "hotSearches.data", "expected array");
        expectParseError(parseHotSearches, {{"code", 200}, {"data", QJsonArray{"x"}}}, {}, "hotSearches.data[0]", "expected object");
        for (const auto &[field, val, path] : std::initializer_list<std::tuple<QString, QJsonValue, QString>>{
                 {"searchWord", 42, "hotSearches.data[0].searchWord"}, {"content", true, "hotSearches.data[0].content"}, {"score", "hot", "hotSearches.data[0].score"}}) {
            QJsonObject row = hotSearchRow(42, "word"); row.insert(field, val);
            expectParseError(parseHotSearches, {{"code", 200}, {"data", QJsonArray{row}}}, hsEp, path);
        }

        const auto liked = parseLikedIds({{"code", 200}, {"ids", QJsonArray{42, 7, 1001}}});
        QVERIFY(liked.ok() && liked.value->ids == (QList<double>{42.0, 7.0, 1001.0}));
        for (const QJsonObject &r : {QJsonObject{{"code", 200}}, QJsonObject{{"code", 200}, {"ids", QJsonValue::Null}}, QJsonObject{{"code", 200}, {"ids", QJsonArray{}}}})
            QVERIFY(parseLikedIds(r).value->ids.isEmpty());

        const QString likeEp = QStringLiteral("api/song/like/get");
        expectParseError(parseLikedIds, {{"code", 200}, {"ids", "42"}}, likeEp, "likedIds.ids", "expected array");
        for (const QJsonValue &bad : {QJsonValue("7"), QJsonValue(QJsonValue::Null), QJsonValue(QJsonObject{})})
            expectParseError(parseLikedIds, {{"code", 200}, {"ids", QJsonArray{42, bad}}}, likeEp, "likedIds.ids[1]", "expected number");
    }
};

QTEST_GUILESS_MAIN(AccountFeedTest)
#include "account_feed_test.moc"
