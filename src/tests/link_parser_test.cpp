// 链接解析的行为测试：每个真实格式、坏 base64/JSON、未知类型与非网易域名。
#include "../link_parser.h"

#include <QTest>

class LinkParserTest : public QObject {
    Q_OBJECT

private slots:
    void parsesValidAndInvalidLinks()
    {
        struct Case { const char *url; LinkKind kind; qint64 id; };
        const Case cases[] = {
            {"orpheus://eyJ0eXBlIjoic29uZyIsImlkIjoiMTIzIiwiY21kIjoicGxheSJ9", LinkKind::Song, 123},
            {"orpheus://eyJ0eXBlIjoiYWxidW0iLCJpZCI6IjQ1NiIsImNtZCI6IiJ9", LinkKind::Album, 456},
            {"orpheus://eyJ0eXBlIjoicGxheWxpc3QiLCJpZCI6Ijc4OSJ9", LinkKind::Playlist, 789},
            {"orpheus://eyJ0eXBlIjoiYXJ0aXN0IiwiaWQiOiIyMjg1NDcifQ%3D%3D/", LinkKind::Artist, 228547},
            {"orpheus://eyJ0eXBlIjoic29uZyIsImlkIjozMjEsImNtZCI6InBsYXkifQ", LinkKind::Song, 321},
            {"orpheus://nm/artist/home?id=228547&type=artist", LinkKind::Artist, 228547},
            {"https://music.163.com/song?id=123&userid=42&uct2=abc", LinkKind::Song, 123},
            {"https://music.163.com/#/playlist?id=456&userid=42", LinkKind::Playlist, 456},
            {"https://y.music.163.com/m/album?id=789&userid=42", LinkKind::Album, 789},
            {"https://music.163.com/artist?id=228547", LinkKind::Artist, 228547},
            {"https://music.163.com/#/user/home?id=99&uct2=abc", LinkKind::User, 99},
            {"https://y.music.163.com/m/mv?id=55", LinkKind::Mv, 55},
        };
        for (const auto &c : cases) {
            const OpenLink link = parseOpenLink(QString::fromLatin1(c.url));
            QVERIFY2(link.valid(), c.url);
            QCOMPARE(link.kind, c.kind);
            QCOMPARE(link.id, c.id);
        }
        for (const char *bad : {
            "orpheus://", "orpheus://!!!not-base64!!!", "orpheus://bm90IGpzb24",
            "orpheus://eyJ0eXBlIjoicmFkaW8iLCJpZCI6IjEifQ",
            "orpheus://eyJ0eXBlIjoic29uZyIsImlkIjoiMCJ9",
            "orpheus://nm/artist/home?id=abc",
            "https://example.com/song?id=1", "https://music.163.com.evil.test/song?id=1",
            "https://music.163.com/radio?id=1", "https://music.163.com/song?id=0",
            "https://music.163.com/song?id=-1", "https://music.163.com/song", "not a link",
        }) {
            QCOMPARE(parseOpenLink(QString::fromLatin1(bad)).kind, LinkKind::None);
        }
        const struct { LinkKind k; const char *name; } kinds[] = {
            {LinkKind::Song, "song"}, {LinkKind::Playlist, "playlist"}, {LinkKind::Album, "album"},
            {LinkKind::Artist, "artist"}, {LinkKind::User, "user"}, {LinkKind::Mv, "mv"}, {LinkKind::None, ""},
        };
        for (const auto &k : kinds)
            QCOMPARE(linkKindName(k.k), QString::fromLatin1(k.name));
    }

    void findsLinksInsideShareText_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("kind");
        QTest::addColumn<qint64>("id");
        QTest::addColumn<QString>("shortUrl");
        for (const auto &[label, text, kind, id, shortUrl] : std::initializer_list<std::tuple<const char *, const char *, const char *, qint64, const char *>>{
                 {"phone share", "分享王菲的单曲《红豆》: http://163cn.tv/xLb2c3 (来自@网易云音乐)", "", 0, "http://163cn.tv/xLb2c3"},
                 {"web link in a sentence", "听听这首：https://music.163.com/song?id=186001&userid=1。", "song", 186001, ""},
                 {"trailing ascii period", "see https://y.music.163.com/m/playlist?id=24381616.", "playlist", 24381616, ""},
                 {"other site first", "https://example.com/song?id=1 https://music.163.com/#/album?id=32311", "album", 32311, ""},
                 {"no netease link", "周末一起去听音乐会吧 https://example.com/x", "", 0, ""},
                 {"web open-in-client", "orpheus://eyJ0eXBlIjoicGxheWxpc3QiLCJpZCI6IjI4NjgwMzE5MzYiLCJjbWQiOiJwbGF5IiwiY2hhbm5lbCI6IndlYnNldCJ9", "playlist", 2868031936, ""},
                 {"standard base64 with slash and padding", "orpheus://eyJ0eXBlIjoic29uZyIsImlkIjoiMTAiLCJjbWQiOiJwbGF5IiwibmFtZSI6Ing/In0=", "song", 10, ""},
                 {"in-page anchor keeps the query", "https://music.163.com/song?id=186001#comments", "song", 186001, ""},
                 {"square brackets", "[https://music.163.com/album?id=32311]", "album", 32311, ""},
                 {"backticks", "`https://music.163.com/song?id=186001`", "song", 186001, ""},
             })
            QTest::newRow(label) << QString::fromUtf8(text) << QString::fromLatin1(kind) << id << QString::fromLatin1(shortUrl);
    }
    void findsLinksInsideShareText()
    {
        QFETCH(QString, text);
        QFETCH(QString, kind);
        QFETCH(qint64, id);
        QFETCH(QString, shortUrl);
        const FoundLink found = findLink(text);
        QCOMPARE(linkKindName(found.link.kind), kind);
        QCOMPARE(found.link.id, id);
        QCOMPARE(found.shortUrl.toString(), shortUrl);
        QCOMPARE(found.found(), !kind.isEmpty() || !shortUrl.isEmpty());
    }
};

QTEST_GUILESS_MAIN(LinkParserTest)
#include "link_parser_test.moc"
