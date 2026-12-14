#include "../normalize.h"
#include "../sdk/comment.h"

#include <QJsonObject>
#include <QTest>

class NormalizeTest : public QObject {
    Q_OBJECT
private slots:
    void mvSearchUsesSeconds()
    {
        const QVariantMap m = ncmSearchMv({{"id", 522365}, {"name", "美人鱼"}, {"cover", "http://p1.music.126.net/mv.jpg"},
                                           {"artistName", "林俊杰"}, {"artistId", 3684}, {"duration", 249610}, {"playCount", 7938464}});
        QVERIFY(m.value("duration").toDouble() == 249 && m.value("artistId").toDouble() == 3684 && m.value("cover") == "http://p1.music.126.net/mv.jpg?param=300y300");
    }
    void cloudFallbackHasStableShape()
    {
        const QVariantMap t = ncmCloudTrack({{"songId", 7}, {"songName", "上传的歌"}, {"artist", "某人"}, {"album", "某专辑"}});
        QVERIFY(t.value("artistId").toDouble() == 0 && t.value("albumId").toDouble() == 0 && t.value("name") == "上传的歌" && t.contains("quality"));
    }
    void cloudTrackAlwaysPlayable()
    {
        const QVariantMap c = ncmCloudTrack({{"songId", 5}, {"songName", "上传的歌"}, {"fee", 4}});
        QVERIFY(c.value("playable").toBool() && c.value("blockedBy").toString().isEmpty());
    }
    void commentMapPreservesLegacyShape()
    {
        const QVariantMap m = commentToVariantMap({
            .user = QStringLiteral("u"), .userId = 7, .avatar = QStringLiteral("http://cover/u.jpg"), .vipLevel = QStringLiteral("svip"),
            .content = QStringLiteral("hi"), .likes = 3, .time = 10, .id = 42, .liked = true, .parentId = 1,
            .beReplied = {ncm::sdk::RepliedComment{9, QStringLiteral("old"), 8, QStringLiteral("v")}}, .replyCount = 14,
        });
        QCOMPARE(m.keys(), (QStringList{"avatar", "avatarPendant", "beReplied", "content", "id", "identityIcon",
                                         "liked", "likes", "parentId", "replyCount", "time", "user", "userId", "vipLevel", "voice"}));
        const QVariantList rep = m.value("beReplied").toList();
        const QVariantMap empty = commentToVariantMap(ncm::sdk::Comment{});
        const QVariantMap clip = commentToVariantMap({.voiceUrl = QStringLiteral("http://audio/v.m4a"), .voiceMs = 25495, .voiceText = QStringLiteral("唱的那句")}).value("voice").toMap();
        QVERIFY(m.value("user") == "u" && m.value("userId").toDouble() == 7.0 && m.value("avatar") == "http://cover/u.jpg?param=96y96"
                && m.value("content") == "hi" && m.value("likes").toDouble() == 3.0 && m.value("time").toDouble() == 10.0
                && m.value("id").toDouble() == 42.0 && m.value("liked").toBool() && m.value("parentId").toDouble() == 1.0
                && m.value("replyCount").toDouble() == 14.0 && m.value("vipLevel") == "svip"
                && rep.size() == 1 && rep.first().toMap().value("id").toDouble() == 9.0 && rep.first().toMap().value("content") == "old"
                && rep.first().toMap().value("userId").toDouble() == 8.0 && rep.first().toMap().value("user") == "v"
                && empty.contains("avatar") && empty.value("avatar").toString().isEmpty() && empty.value("replyCount").toDouble() == 0.0
                && empty.value("beReplied").toList().isEmpty() && empty.value("voice").toMap().value("url").toString().isEmpty()
                && clip.value("url") == "http://audio/v.m4a" && clip.value("seconds").toDouble() == 25.0 && clip.value("text") == "唱的那句");
    }
    void profileMapExposesVipLevel()
    {
        const QVariantMap m = ncmProfile({{"userId", 7}, {"nickname", "u"}, {"vipType", 11},
            {"vipRights", QJsonObject{{"associator", QJsonObject{{"rights", true}}}, {"redplus", QJsonObject{{"rights", true}}}}}}, 96, 1200);
        QVERIFY(m.value("vipLevel") == "svip" && m.value("vipType").toDouble() == 11.0 && !m.contains("vipRights"));
    }
    void lrcTranslationMatchesTimestamp()
    {
        const QVariantList lines = ncmParseLrc(QStringLiteral("[00:01.00]hello\n[00:03.50]world\n"), QStringLiteral("[00:01.00]你好\n[00:03.50]世界\n"));
        QVERIFY(lines.size() == 2 && lines.at(0).toMap().value("tr") == "你好" && lines.at(1).toMap().value("t").toDouble() == 3.5);
    }
    void lrcMergedTimestampsExpandAndSort()
    {
        const QVariantList lines = ncmParseLrc(
            QStringLiteral("[ar:歌手]\n{\"t\":0,\"c\":[{\"tx\":\"作词: \"},{\"tx\":\"某人\"}]}\n[00:10.00]开头\n[01:22.68][00:36.19]We got a little problem\r\n"
                           "[00:50:50]冒号小数\n[00:60.00]<00:60.00>逐<00:60.40>字\n"), QStringLiteral("[01:22.68][00:36.19]我们碰到了点小事\n"));
        QStringList texts; QList<double> times;
        for (const QVariant &v : lines) { texts.append(v.toMap().value("text").toString()); times.append(v.toMap().value("t").toDouble()); }
        QVERIFY(texts == (QStringList{"开头", "We got a little problem", "冒号小数", "逐字", "We got a little problem"})
                && times == (QList<double>{10, 36.19, 50.5, 60, 82.68})
                && lines.at(1).toMap().value("tr") == "我们碰到了点小事" && lines.at(4).toMap().value("tr") == "我们碰到了点小事");
    }
    void untimedLyricsKeepTheirLines()
    {
        const QVariantList lines = ncmParseLrc(QStringLiteral("{\"c\":[{\"tx\":\"作词: \"},{\"tx\":\"某人\"}]}\n致还能动的身体\n致还能跳的心\n\n  致黑夜与天明 \n"), {});
        QStringList texts;
        for (const QVariant &v : lines) { texts.append(v.toMap().value("text").toString()); QCOMPARE(v.toMap().value("t").toDouble(), -1.0); }
        QVERIFY(texts == (QStringList{"致还能动的身体", "致还能跳的心", "致黑夜与天明"})
                && ncmLyricsToLrc(lines) == "致还能动的身体\n致还能跳的心\n致黑夜与天明\n"
                && ncmParseLrc(QStringLiteral("[00:01.00]一句\n没有时间的行\n"), {}).size() == 1);
    }
    void lyricsToLrcRoundTrips()
    {
        const QVariantList lines = ncmParseLrc(QStringLiteral("[00:10.00]开头\n[01:22.68]We got a little problem\n[03:05.40]结尾\n"), QStringLiteral("[01:22.68]我们碰到了点小事\n"));
        const QString written = ncmLyricsToLrc(lines);
        QVERIFY(written.contains(QStringLiteral("[01:22.68]We got a little problem\n[01:22.68]我们碰到了点小事\n")));
        QString orig, tr, prev;
        for (const QString &row : written.split(u'\n', Qt::SkipEmptyParts)) {
            const QString stamp = row.left(10); (stamp == prev ? tr : orig) += row + u'\n'; prev = stamp;
        }
        QCOMPARE(ncmParseLrc(orig, tr), lines);
    }
    void playedLevelComesFromTheUrlResponse()
    {
        const NcmPlayedLevel played = ncmPlayedLevel({{"level", "higher"}, {"br", 192000}}, QStringLiteral("lossless"));
        const NcmPlayedLevel fallback = ncmPlayedLevel({}, QStringLiteral("hires"));
        QVERIFY(played.level == "higher" && played.bitrate == 192000 && fallback.level == "hires" && fallback.bitrate == 999000);
    }
    void yrcParsesWordsAndTranslation()
    {
        const QVariantList lines = ncmParseYrc(
            QStringLiteral("{\"t\":0,\"c\":[{\"tx\":\"作词: \"},{\"tx\":\"某人\"}]}\n[7880,2310](7880,150,0)I've (8030,300,0)been (8330,570,0)reading\n"
                           "[10310,2160](10310,210,0)The (10520,820,0)legends (11640,90,0)and (11730,740,0)the (12470,0,0)myths\n"
                           "[12710,2100](12710,960,0)Achilles (13670,270,0)and (13940,180,0)his\r\n"),
            QStringLiteral("[00:07.88]我曾饱览\n[00:12.71]阿喀琉斯\n"));
        QCOMPARE(lines.size(), 3);
        const QVariantMap f = lines.at(0).toMap(), s = lines.at(1).toMap();
        const QVariantList fw = f.value("words").toList(), sw = s.value("words").toList();
        QVERIFY(f.value("t").toDouble() == 7.88 && f.value("text") == "I've been reading" && f.value("tr") == "我曾饱览"
                && fw.size() == 3 && fw.at(0).toMap().value("t").toDouble() == 7.88 && fw.at(0).toMap().value("d").toDouble() == 0.15
                && fw.at(0).toMap().value("text") == "I've " && fw.at(2).toMap().value("t").toDouble() == 8.33 && fw.at(2).toMap().value("d").toDouble() == 0.57
                && s.value("text") == "The legends and the myths" && s.value("tr").toString().isEmpty()
                && sw.size() == 5 && sw.at(4).toMap().value("d").toDouble() == 0.0
                && lines.at(2).toMap().value("t").toDouble() == 12.71 && lines.at(2).toMap().value("tr") == "阿喀琉斯");
    }
};

QTEST_GUILESS_MAIN(NormalizeTest)
#include "normalize_test.moc"
