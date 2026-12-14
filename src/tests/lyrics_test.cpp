#include "sdk/lyrics.h"
#include "test_http.h"

#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;
using ncm::test::checkParseError;

class LyricsTest : public QObject {
    Q_OBJECT

    static QJsonObject lyricObject(const QString &text) { return {{"version", 1}, {"lyric", text}}; }

private slots:
    void parsesAllRawLyricTexts()
    {
        const QString lrc = QStringLiteral("[00:01.00]la la\n[00:05.50]na na\n");
        const QString tlyric = QStringLiteral("[00:01.00]啦啦\n[00:05.50]呐呐\n");
        const QString yrc = QStringLiteral("{\"t\":0,\"c\":[{\"tx\":\"作词: \"}]}\n[1000,1200](1000,200,0)la (1200,300,0)la\n");
        const QString ytlrc = QStringLiteral("[1000,1200]啦啦\n");
        const auto parsed = parseSongLyrics({
            {"code", 200}, {"lrc", lyricObject(lrc)}, {"tlyric", lyricObject(tlyric)},
            {"yrc", lyricObject(yrc)}, {"ytlrc", lyricObject(ytlrc)},
            {"klyric", lyricObject("ignored")}, {"romalrc", lyricObject("ignored")},
        }, 42);
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        const SongLyrics &l = *parsed.value;
        QCOMPARE(l.songId, qint64(42));
        QCOMPARE(l.lrc, lrc); QCOMPARE(l.tlyric, tlyric); QCOMPARE(l.yrc, yrc); QCOMPARE(l.ytlrc, ytlrc);
    }

    void missingEmptyAndErrors()
    {
        const auto part = parseSongLyrics({
            {"code", 200}, {"lrc", lyricObject("[00:02.00]fallback")},
            {"tlyric", lyricObject("[00:02.00]译文")}, {"yrc", lyricObject({})},
        }, 7);
        QVERIFY(part.ok() && part.value->songId == 7 && part.value->lrc == "[00:02.00]fallback"
                && part.value->tlyric == "[00:02.00]译文" && part.value->yrc.isEmpty() && part.value->ytlrc.isEmpty());

        const auto empty = parseSongLyrics({{"code", 200}}, 7);
        QVERIFY(empty.ok() && empty.value->songId == 7 && empty.value->lrc.isEmpty() &&
                empty.value->tlyric.isEmpty() && empty.value->yrc.isEmpty() && empty.value->ytlrc.isEmpty());
        const auto nulls = parseSongLyrics({
            {"code", 200}, {"lrc", QJsonValue::Null}, {"tlyric", QJsonObject{{"lyric", QJsonValue::Null}}},
            {"yrc", QJsonObject{}}, {"ytlrc", QJsonObject{{"version", 1}}},
        }, 7);
        QVERIFY(nulls.ok() && nulls.value->lrc.isEmpty() && nulls.value->tlyric.isEmpty() &&
                nulls.value->yrc.isEmpty() && nulls.value->ytlrc.isEmpty());

        checkParseError(parseSongLyrics({{"code", 200}, {"lrc", "not-an-object"}}, 7), "api/song/lyric/v1", "lrc", "expected object");
        checkParseError(parseSongLyrics({{"code", 200}, {"yrc", QJsonObject{{"lyric", 7}}}}, 7), "api/song/lyric/v1", "yrc.lyric", "expected string");

        const auto apiErr = parseSongLyrics({{"code", 301}}, 7);
        QVERIFY(!apiErr.ok() && apiErr.error.kind == ErrorKind::Api && apiErr.error.endpoint == "api/song/lyric/v1" && apiErr.error.code == 301);
        const auto noCode = parseSongLyrics({}, 7);
        QVERIFY(!noCode.ok() && noCode.error.kind == ErrorKind::Api && noCode.error.code == 0);

        const auto direct = parseSongLyrics({{"code", 200}, {"lrc", lyricObject({})}, {"tlyric", lyricObject({})}, {"pureMusic", true}}, 7);
        const auto legacy = parseSongLyrics({{"code", 200}, {"lrc", lyricObject({})}, {"nolyric", true}}, 7);
        const auto normal = parseSongLyrics({{"code", 200}, {"lrc", lyricObject("[00:01.00]x")}}, 7);
        const auto uncollected = parseSongLyrics({{"code", 200}, {"uncollected", true}, {"lrc", lyricObject({})}}, 7);
        QVERIFY(direct.ok() && direct.value->pureMusic && legacy.ok() && legacy.value->pureMusic
                && normal.ok() && !normal.value->pureMusic && !normal.value->uncollected
                && uncollected.ok() && !uncollected.value->pureMusic && uncollected.value->uncollected);
    }
};

QTEST_GUILESS_MAIN(LyricsTest)
#include "lyrics_test.moc"
