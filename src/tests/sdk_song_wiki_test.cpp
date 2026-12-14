// Typed Song Wiki SDK contract: parse a representative multi-block response,
// reject a malformed wiki root, and freeze the frontend-facing map keys.
#include "sdk/song_wiki.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;

class SdkSongWikiTest : public QObject {
    Q_OBJECT

    static QJsonObject fixture()
    {
        const auto sub = [](const char *code, const QJsonArray &vos) {
            return QJsonObject{{"blockCode", code}, {"blockInfo", QJsonObject{{"wikiSubElementVos", vos}}}};
        };
        const QJsonArray subBlocks{
            QJsonObject{{"blockCode", "wikiSubBlockSongInfoVo"}, {"blockInfo", QJsonObject{{"desc", "百科简介"}}}},
            sub("wikiSubBlockBaseInfoVo", {
                QJsonObject{{"title", "语种"}, {"content", "日语"}},
                QJsonObject{{"title", "曲风"}, {"wikiSubMetaVos", QJsonArray{
                    QJsonObject{{"text", "原声带"}}, QJsonObject{{"text", "动画"}}}}}}),
            sub("wikiSubBlockMvInfoVo", {QJsonObject{
                {"title", "MV 名"}, {"artists", "歌手"}, {"imgUrl", "http://cover"},
                {"duration", 221000}, {"publishTime", "2022-08-03"}, {"playNum", 2750}, {"jumpUrl", "orpheus://mv/123"}}}),
            sub("wikiSubBlockSongCommentVo", {QJsonObject{
                {"content", "乐评正文"}, {"commenter", "评论者"}, {"likes", 7}, {"typeName", "精选乐评"}}}),
            sub("wikiSubBlockSheetInfoVo", {QJsonObject{
                {"id", 9}, {"name", "吉他谱"}, {"difficulty", "简单"}, {"musicKey", "B"},
                {"bpm", 89}, {"totalPageSize", 12}, {"type", QJsonArray{QJsonObject{{"name", "吉他"}}}}}}),
            sub("wikiSubBlockAwardRecordVo", {QJsonObject{
                {"title", "第1届测试奖"}, {"subTitle", "最佳歌曲"}, {"content", "获"},
                {"imgUrl", "http://award"}, {"jumpUrl", "https://award"}}}),
        };
        const QJsonObject memory{
            {"firstListen", QJsonObject{{"period", "深夜"}, {"season", "仲夏"}, {"time", "01:25"}, {"timestamp", 1234}}},
            {"totalPlay", QJsonObject{{"playCount", 99}, {"text", "累计"}}}};
        const QJsonObject detail{
            {"songName", "歌曲"}, {"albumName", "专辑"}, {"artistName", "歌手"},
            {"coverImage", "http://cover"}, {"blocks", subBlocks}};
        return {{"code", 200}, {"data", QJsonObject{{"blocks", QJsonArray{
            QJsonObject{{"rnData", memory}}, QJsonObject{{"rnData", detail}}}}}}};
    }

    static QJsonObject creators()
    {
        return {{"code", 200}, {"data", QJsonObject{{"songCreatorsRoleVos", QJsonArray{QJsonObject{
            {"roleName", "作词"},
            {"creatorMetaVOS", QJsonArray{QJsonObject{{"artistId", 42}, {"artistName", "作者"},
                                                     {"artistPic", "http://creator"}, {"isSub", true}}}}}}}}}};
    }

    static QJsonObject chorus()
    {
        return {{"code", 200}, {"chorus", QJsonArray{QJsonObject{
            {"id", 7}, {"startTime", 42402}, {"endTime", 80866}, {"ugcLocked", 0}}}}};
    }

private slots:
    void parsesTypedBlocksAndContracts()
    {
        const Result<SongWiki> result = SongWiki::fromApi(fixture(), creators(), chorus(), 7);
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        const SongWiki &wiki = *result.value;
        QVERIFY(wiki.songId == 7 && wiki.songName == QStringLiteral("歌曲") && wiki.description == QStringLiteral("百科简介")
                && wiki.basic.size() == 2 && wiki.basic.at(1).tags == (QStringList{QStringLiteral("原声带"), QStringLiteral("动画")})
                && wiki.creators.size() == 1 && wiki.creators.first().people.first().artistId == 42
                && wiki.mvs.first().id == 123 && wiki.mvs.first().duration == 221
                && wiki.reviews.first().likes == 7 && wiki.sheets.first().types == (QStringList{QStringLiteral("吉他")})
                && wiki.awards.first().title == QStringLiteral("第1届测试奖") && wiki.awards.first().awardName == QStringLiteral("最佳歌曲")
                && wiki.awards.first().result == QStringLiteral("获") && wiki.memory.playCount == 99
                && wiki.chorus.start == 42.402 && wiki.chorus.valid() && !wiki.empty);

        const QVariantMap map = wiki.toVariantMap();
        for (const char *key : {"songId", "loaded", "empty", "songName", "albumName", "artistName", "cover",
                                "description", "memory", "chorus", "basic", "creators", "mvs", "reviews", "sheets", "entertainments", "awards"})
            QVERIFY(map.contains(QLatin1String(key)));
        QVERIFY(map.value("loaded").toBool() && map.value("mvs").toList().first().toMap().value("id").toLongLong() == 123
                && map.value("chorus").toMap().value("start").toDouble() == 42.402);

        const auto missing = SongWiki::fromApi({{"code", 200}, {"data", QJsonObject{}}}, {}, {}, 7);
        QVERIFY(!missing.ok() && missing.error.kind == ErrorKind::Parse && missing.error.path == "wiki.data.blocks"
                && missing.error.endpoint.contains("link/page"));

        const auto optCreators = SongWiki::fromApi(fixture(), {}, {}, 7);
        QVERIFY(optCreators.ok() && optCreators.value->creators.isEmpty());

        const auto locked = SongWiki::fromApi(fixture(), {}, {{"code", 200}, {"chorus", QJsonArray{QJsonObject{
            {"id", 7}, {"startTime", 0}, {"endTime", 1000}, {"ugcLocked", 1}}}}}, 7);
        QVERIFY(locked.ok() && locked.value->chorus.valid() && locked.value->chorus.start == 0.0 && locked.value->chorus.locked);

        const auto shell = SongWiki::fromApi({{"code", 200}, {"data", QJsonObject{{"blocks", QJsonArray{
            QJsonObject{{"rnData", QJsonObject{{"simSongs", QJsonArray{}}}}}, QJsonObject{{"rnData", QJsonObject{{"simPlaylist", QJsonArray{}}}}}}}}}}, {}, {}, 7);
        QVERIFY(shell.ok() && shell.value->empty);
    }
};

QTEST_GUILESS_MAIN(SdkSongWikiTest)
#include "sdk_song_wiki_test.moc"
