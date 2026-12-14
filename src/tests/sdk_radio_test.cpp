// Typed Radio/Podcast SDK contract.
#include "sdk/radio.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;

class SdkRadioTest : public QObject {
    Q_OBJECT

    static QJsonObject radioObject()
    {
        QJsonObject dj{{"userId", 99}, {"nickname", "主播"}, {"avatarUrl", "http://avatar"}};
        return QJsonObject{{"id", 7}, {"name", "电台"}, {"picUrl", "http://radio"},
                           {"desc", "简介"}, {"playCount", 12}, {"programCount", 3},
                           {"subCount", 4}, {"dj", dj}};
    }

    static QJsonObject programObject()
    {
        QJsonObject mainSong{{"id", 55}, {"name", "节目歌"}, {"duration", 65000},
                             {"fee", 0},
                             {"artists", QJsonArray{QJsonObject{{"name", "歌手"}}}}};
        return QJsonObject{{"id", 66}, {"name", "节目"}, {"description", "节目简介"},
                           {"createTime", 1700000000000.0}, {"duration", 794000},
                           {"serialNum", 31}, {"coverUrl", "http://program"},
                           {"mainSong", mainSong}, {"radio", radioObject()}};
    }

private slots:
    void parsesStation()
    {
        const auto result = parseRadioStation({{"code", 200}, {"data", radioObject()}});
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        QVERIFY(result.value->id == 7 && result.value->djName == QStringLiteral("主播") && result.value->programCount == 3);
    }

    void parsesProgram()
    {
        const auto result = parseRadioProgram({{"code", 200}, {"program", programObject()}});
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        const RadioProgram &out = *result.value;
        QVERIFY(out.id == 66 && out.duration == 794 && out.mainSongId == 55 && out.mainSongDuration == 65
                && out.artists == QStringList{QStringLiteral("歌手")} && out.cover == QStringLiteral("http://program")
                && out.radio.name == QStringLiteral("电台"));

        const QVariantMap map = programToVariantMap(out);
        QCOMPARE(map.value("id").toDouble(), 55.0); QCOMPARE(map.value("name").toString(), QStringLiteral("节目"));
        QCOMPARE(map.value("artist").toString(), QStringLiteral("主播")); QCOMPARE(map.value("album").toString(), QStringLiteral("电台"));
        QCOMPARE(map.value("cover").toString(), QStringLiteral("http://program")); QCOMPARE(map.value("dur").toDouble(), 65.0);
        QCOMPARE(map.value("playable").toBool(), true); QCOMPARE(map.value("programId").toDouble(), 66.0);
        QCOMPARE(map.value("radioId").toDouble(), 7.0); QCOMPARE(map.value("serial").toDouble(), 31.0);
        QCOMPARE(map.value("createTime").toDouble(), 1700000000000.0); QCOMPARE(map.value("description").toString(), QStringLiteral("节目简介"));
        QCOMPARE(map.size(), 21);
    }

    void fallsBackToMainTrackId()
    {
        const auto result = parseRadioProgram({{"code", 200}, {"program", QJsonObject{{"id", 66}, {"name", "节目"}, {"mainTrackId", 55}}}});
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        QCOMPARE(result.value->mainSongId, qint64(55));
    }

    void parsesRecommendationsAndPage()
    {
        const auto rec = parseRecommendedPrograms({{"code", 200}, {"result", QJsonArray{QJsonObject{{"id", 66}, {"program", programObject()}}}}});
        QVERIFY(rec.ok() && rec.value->size() == 1 && rec.value->first().radio.id == 7);
        const auto page = parseRadioProgramPage({{"code", 200}, {"count", 1}, {"more", true}, {"programs", QJsonArray{programObject()}}});
        QVERIFY(page.ok() && page.value->count == 1 && page.value->more && page.value->items.first().name == QStringLiteral("节目"));
    }

    void missingStationDataIsParseError()
    {
        const auto result = parseRadioStation(QJsonObject{{"code", 200}});
        QVERIFY(!result.ok());
        QCOMPARE(result.error.kind, ErrorKind::Parse);
        QVERIFY(result.error.message.contains(QStringLiteral("data")));
    }
};

QTEST_GUILESS_MAIN(SdkRadioTest)
#include "sdk_radio_test.moc"
