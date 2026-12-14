#include "sdk/mv_page.h"
#include "test_http.h"

#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;
using namespace ncm::test;

class MvPageTest : public QObject {
    Q_OBJECT

    static QJsonObject detailObject()
    {
        return {{"id", 42}, {"name", "MV 甲"}, {"cover", "http://p1.music.126.net/mv.jpg"},
                {"artistName", "歌手甲"}, {"artistId", 7}, {"duration", 213999},
                {"playCount", 123}, {"subCount", 45}, {"shareCount", 6}, {"commentCount", 8},
                {"publishTime", "2024-01-02"}, {"desc", "MV 简介"}, {"br", 1080}};
    }

    static QJsonObject rootWith(const QJsonObject &data) { return {{"code", 200}, {"data", data}, {"subed", true}}; }

private slots:
    void parsesDetail()
    {
        const auto parsed = parseMvDetail(rootWith(detailObject()));
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        const MvDetail &d = *parsed.value;
        QCOMPARE(d.id, qint64(42)); QCOMPARE(d.name, QStringLiteral("MV 甲"));
        QCOMPARE(d.cover, QStringLiteral("http://p1.music.126.net/mv.jpg"));
        QCOMPARE(d.artist, QStringLiteral("歌手甲")); QCOMPARE(d.artistId, qint64(7));
        QCOMPARE(d.duration, qint64(213)); QCOMPARE(d.playCount, qint64(123));
        QCOMPARE(d.subCount, qint64(45)); QCOMPARE(d.shareCount, qint64(6));
        QCOMPARE(d.commentCount, qint64(8)); QCOMPARE(d.publishTime, QStringLiteral("2024-01-02"));
        QCOMPARE(d.description, QStringLiteral("MV 简介")); QCOMPARE(d.subscribed, true);
    }

    void durationIsFlooredToWholeSeconds()
    {
        for (const auto &[ms, sec] : std::initializer_list<std::pair<double, qint64>>{
                 {0, 0}, {999, 0}, {1000, 1}, {1999, 1}, {215999, 215}, {213999.9, 213}}) {
            QJsonObject data = detailObject();
            data.insert("duration", ms);
            const auto parsed = parseMvDetail(rootWith(data));
            QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
            QCOMPARE(parsed.value->duration, sec);
        }
    }

    void subscribedComesFromRoot()
    {
        QJsonObject data = detailObject();
        data.insert("subscribed", true);
        const auto sFalse = parseMvDetail({{"code", 200}, {"data", data}, {"subed", false}});
        const auto sAbsent = parseMvDetail({{"code", 200}, {"data", data}});
        QVERIFY(sFalse.ok() && !sFalse.value->subscribed && sAbsent.ok() && !sAbsent.value->subscribed);
    }

    void missingAndNullFieldsUseDefaults()
    {
        const auto parsed = parseMvDetail(rootWith({{"id", 42}}));
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        const MvDetail &d = *parsed.value;
        QVERIFY(d.id == 42 && d.name.isEmpty() && d.cover.isEmpty() && d.artist.isEmpty() &&
                d.artistId == 0 && d.duration == 0 && d.playCount == 0 && d.subCount == 0 &&
                d.shareCount == 0 && d.commentCount == 0 && d.publishTime.isEmpty() &&
                d.description.isEmpty() && d.subscribed);

        QJsonObject nulls{{"id", 42}};
        for (const char *k : {"name", "cover", "artistName", "artistId", "duration", "playCount",
                              "subCount", "shareCount", "commentCount", "publishTime", "desc"})
            nulls.insert(k, QJsonValue::Null);
        const auto nullParsed = parseMvDetail(rootWith(nulls));
        QVERIFY(nullParsed.ok() && nullParsed.value->artistId == 0 && nullParsed.value->duration == 0 &&
                nullParsed.value->publishTime.isEmpty());
    }

    void rejectsMalformedPayloads()
    {
        expectParseError(parseMvDetail, {{"code", 200}, {"subed", true}}, "v1/mv/detail", "mv.detail.data", "missing object");
        expectParseError(parseMvDetail, {{"code", 200}, {"data", QJsonValue::Null}}, {}, "mv.detail.data");
        expectParseError(parseMvDetail, {{"code", 200}, {"data", QJsonObject{}}}, {}, "mv.detail.data");
        expectParseError(parseMvDetail, {{"code", 200}, {"data", 7}}, {}, "mv.detail.data", "expected object");

        auto withField = [](const char *k, const QJsonValue &v) {
            QJsonObject d = detailObject(); d.insert(k, v); return rootWith(d);
        };
        expectParseError(parseMvDetail, withField("duration", "213999"), {}, "mv.detail.data", "duration: expected number");
        expectParseError(parseMvDetail, withField("publishTime", 1700000000000.0), {}, "mv.detail.data", "publishTime: expected string");
        expectParseError(parseMvDetail, {{"code", 200}, {"data", detailObject()}, {"subed", "true"}}, {}, "mv.detail.subed", "subed: expected boolean");
    }
};

QTEST_GUILESS_MAIN(MvPageTest)
#include "mv_page_test.moc"
