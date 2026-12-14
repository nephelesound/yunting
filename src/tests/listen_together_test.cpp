#include "sdk/listen_together.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

using namespace ncm::sdk;

namespace {
const QString CreateEp = QStringLiteral("api/listen/together/room/create"), StatusEp = QStringLiteral("api/listen/together/status/get"),
              CheckEp = QStringLiteral("api/listen/together/room/check"), SyncEp = QStringLiteral("api/listen/together/sync/playlist/get"),
              PrivEp = QStringLiteral("api/listen/together/privilege/get"), StatsEp = QStringLiteral("api/listen/together/relation/statistics/get/v2"),
              ResultEp = QStringLiteral("api/listen/together");

QJsonObject envelope(const QJsonObject &data) { return {{QStringLiteral("code"), 200}, {QStringLiteral("data"), data}}; }
QJsonObject userJson(qint64 id, const QString &nick)
{
    return {{"userId", id}, {"nickname", nick}, {"avatarUrl", QStringLiteral("https://cdn.example/%1.jpg").arg(id)},
            {"identityName", "member"}, {"vipType", 0}, {"vipRights", QJsonObject{{"associator", QJsonObject{{"rights", true}}}}}};
}
QJsonObject roomInfo() { return {{"roomId", "room-42"}, {"creatorId", 7}, {"roomUsers", QJsonArray{userJson(7, QStringLiteral("Alice")), userJson(42, QStringLiteral("Bob"))}}}; }

template <typename Fn>
void expectParseError(Fn fn, const QJsonObject &doc, const QString &ep, const QString &path)
{
    const auto res = fn(doc);
    QVERIFY(!res.ok() && res.error.kind == ErrorKind::Parse && (ep.isEmpty() || res.error.endpoint == ep) && res.error.path == path);
}
} // namespace

class ListenTogetherTest : public QObject {
    Q_OBJECT
private slots:
    void parsesRoomCreate()
    {
        const auto result = parseRoomCreate(envelope({{"roomInfo", roomInfo()}}));
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        const auto &u0 = result.value->users.at(0);
        QVERIFY(result.value->valid() && result.value->roomId == "room-42" && result.value->creatorId == 7 && result.value->users.size() == 2
                && u0.userId == 7 && u0.nickname == "Alice" && u0.avatar == "https://cdn.example/7.jpg" && u0.identity == "member" && u0.vipLevel == "vip"
                && result.value->users.at(1).userId == 42);
        const auto minimal = parseRoomCreate(envelope({{"roomInfo", QJsonObject{{"roomId", "room-7"}}}}));
        QVERIFY2(minimal.ok(), qPrintable(minimal.error.message));
        QVERIFY(minimal.value->valid() && minimal.value->creatorId == 0 && minimal.value->users.isEmpty());
    }

    void roomCreateRejectsMalformedInputs_data()
    {
        QTest::addColumn<QJsonObject>("doc"); QTest::addColumn<QString>("path");
        QTest::newRow("missing-data") << QJsonObject{{"code", 200}} << "listenTogether.create.data";
        QTest::newRow("null-data") << QJsonObject{{"code", 200}, {"data", QJsonValue::Null}} << "listenTogether.create.data";
        QTest::newRow("str-data") << QJsonObject{{"code", 200}, {"data", "bad"}} << "listenTogether.create.data";
        QTest::newRow("missing-room") << envelope({}) << "listenTogether.create.data.roomInfo";
        QTest::newRow("empty-id") << envelope({{"roomInfo", QJsonObject{{"roomId", ""}}}}) << "listenTogether.create.data.roomInfo.roomId";
        QTest::newRow("int-id") << envelope({{"roomInfo", QJsonObject{{"roomId", 42}}}}) << "listenTogether.create.data.roomInfo.roomId";
        QTest::newRow("bad-users") << envelope({{"roomInfo", QJsonObject{{"roomId", "room-42"}, {"roomUsers", "bad"}}}}) << "listenTogether.create.data.roomInfo.roomUsers";
        QTest::newRow("bad-user-item") << envelope({{"roomInfo", QJsonObject{{"roomId", "room-42"}, {"roomUsers", QJsonArray{QJsonObject{}, "bad"}}}}}) << "listenTogether.create.data.roomInfo.roomUsers[1]";
        QTest::newRow("str-creator") << envelope({{"roomInfo", QJsonObject{{"roomId", "room-42"}, {"creatorId", "7"}}}}) << "listenTogether.create.data.roomInfo.creatorId";
    }
    void roomCreateRejectsMalformedInputs() { QFETCH(QJsonObject, doc); QFETCH(QString, path); expectParseError(parseRoomCreate, doc, CreateEp, path); }

    void parsesRoomStatusAndCheck()
    {
        const auto status = parseRoomStatus(envelope({{"inRoom", true}, {"roomInfo", roomInfo()}, {"status", "PLAYING"}}));
        QVERIFY2(status.ok(), qPrintable(status.error.message));
        QVERIFY(status.value->inRoom && status.value->status == "PLAYING" && status.value->room.roomId == "room-42" && status.value->room.users.size() == 2);
        const auto notIn = parseRoomStatus(envelope({{"inRoom", false}, {"roomInfo", QJsonValue::Null}}));
        QVERIFY2(notIn.ok(), qPrintable(notIn.error.message));
        QVERIFY(!notIn.value->inRoom && notIn.value->status.isEmpty() && !notIn.value->room.valid());
        expectParseError(parseRoomStatus, {{"code", 200}}, StatusEp, QStringLiteral("listenTogether.status.data"));
        expectParseError(parseRoomStatus, envelope({{"inRoom", "yes"}}), StatusEp, QStringLiteral("listenTogether.status.data.inRoom"));
        expectParseError(parseRoomStatus, envelope({{"inRoom", true}, {"roomInfo", "bad"}}), StatusEp, QStringLiteral("listenTogether.status.data.roomInfo"));
        const auto check = parseRoomCheck(envelope({{"joinable", true}, {"type", "song"}, {"status", "PLAYING"}, {"copywriting", "join now"}}));
        QVERIFY2(check.ok(), qPrintable(check.error.message));
        QVERIFY(check.value->joinable && check.value->type == "song" && check.value->status == "PLAYING" && check.value->copywriting == "join now");
        const auto nullCopy = parseRoomCheck(envelope({{"joinable", false}, {"copywriting", QJsonValue::Null}}));
        QVERIFY2(nullCopy.ok(), qPrintable(nullCopy.error.message));
        QVERIFY(!nullCopy.value->joinable && nullCopy.value->copywriting.isEmpty());
        expectParseError(parseRoomCheck, {{"code", 200}}, CheckEp, QStringLiteral("listenTogether.check.data"));
        expectParseError(parseRoomCheck, envelope({{"joinable", "true"}}), CheckEp, QStringLiteral("listenTogether.check.data.joinable"));
    }

    void parsesSyncPlaylistVariants()
    {
        for (const QJsonObject &doc : {envelope({}), envelope({{"playCommand", QJsonValue::Null}, {"playlist", QJsonValue::Null}})}) {
            const auto empty = parseSyncPlaylist(doc);
            QVERIFY2(empty.ok(), qPrintable(empty.error.message));
            QVERIFY(!empty.value->command.has_value() && empty.value->playlist.displayList.isEmpty() && empty.value->playlist.randomList.isEmpty() && !empty.value->playlist.replaced);
        }
        const auto act = parseSyncPlaylist(envelope({
            {"playCommand", QJsonObject{{"userId", 7}, {"commandType", "PLAY"}, {"progress", 1500}, {"playStatus", "PLAYING"}, {"formerSongId", "42"}, {"targetSongId", 7}, {"clientSeq", 3}, {"serverSeq", 4}}},
            {"playlist", QJsonObject{{"displayList", QJsonObject{{"result", QJsonArray{"42", 7, "0"}}}}, {"randomList", QJsonArray{"7", 42}}, {"replaced", true}}}}));
        QVERIFY2(act.ok(), qPrintable(act.error.message));
        const ListenTogetherCommand &parsed = *act.value->command;
        QVERIFY(act.value->command.has_value() && parsed.userId == 7 && parsed.commandType == "PLAY" && parsed.progress == 1500
                && parsed.playStatus == "PLAYING" && parsed.formerSongId == 42 && parsed.targetSongId == 7 && parsed.clientSeq == 3 && parsed.serverSeq == 4
                && act.value->playlist.displayList == (QList<qint64>{42, 7, 0}) && act.value->playlist.randomList == (QList<qint64>{7, 42}) && act.value->playlist.replaced);
        const auto official = parseSyncPlaylist(envelope({{"playlist", QJsonObject{
            {"replace", true}, {"displayList", QJsonObject{{"changed", true}, {"result", QJsonArray{101, "102"}}}},
            {"randomList", QJsonObject{{"changed", false}, {"result", QJsonArray{"102", 101}}}},
            {"version", QJsonArray{QJsonObject{{"userId", 7}, {"version", 5}}, QJsonObject{{"userId", 42}, {"version", 9}}}}, {"playMode", "SINGLE_LOOP"}}}}));
        QVERIFY2(official.ok(), qPrintable(official.error.message));
        QVERIFY(official.value->playlist.replaced && official.value->playlist.displayChanged && !official.value->playlist.randomChanged
                && official.value->playlist.displayList == (QList<qint64>{101, 102}) && official.value->playlist.randomList == (QList<qint64>{102, 101})
                && official.value->playlist.playMode == "SINGLE_LOOP" && official.value->playlist.versions.size() == 2
                && official.value->playlist.versions.at(0).userId == 7 && official.value->playlist.versions.at(0).version == 5
                && official.value->playlist.versions.at(1).userId == 42 && official.value->playlist.versions.at(1).version == 9);
        const auto nullIds = parseSyncPlaylist(envelope({{"playCommand", QJsonObject{{"userId", 7}, {"formerSongId", QJsonValue::Null}}}}));
        QVERIFY2(nullIds.ok(), qPrintable(nullIds.error.message)); QVERIFY(nullIds.value->command->formerSongId == 0 && nullIds.value->command->targetSongId == 0);
    }

    void syncPlaylistRejectsMalformedInputs_data()
    {
        QTest::addColumn<QJsonObject>("doc"); QTest::addColumn<QString>("path");
        QTest::newRow("missing-data") << QJsonObject{{"code", 200}} << "listenTogether.sync.data";
        QTest::newRow("former-str") << envelope({{"playCommand", QJsonObject{{"userId", 7}, {"formerSongId", "abc"}}}}) << "listenTogether.sync.data.playCommand.formerSongId";
        QTest::newRow("target-str") << envelope({{"playCommand", QJsonObject{{"targetSongId", "not-a-number"}}}}) << "listenTogether.sync.data.playCommand.targetSongId";
        QTest::newRow("bad-cmd") << envelope({{"playCommand", "bad"}}) << "listenTogether.sync.data.playCommand";
        QTest::newRow("str-prog") << envelope({{"playCommand", QJsonObject{{"progress", "1500"}}}}) << "listenTogether.sync.data.playCommand.progress";
        QTest::newRow("bad-pl") << envelope({{"playlist", "bad"}}) << "listenTogether.sync.data.playlist";
        QTest::newRow("bad-disp") << envelope({{"playlist", QJsonObject{{"displayList", "bad"}}}}) << "listenTogether.sync.data.playlist.displayList";
        QTest::newRow("bad-disp-res") << envelope({{"playlist", QJsonObject{{"displayList", QJsonObject{{"result", "bad"}}}}}}) << "listenTogether.sync.data.playlist.displayList.result";
        QTest::newRow("bad-rand-res") << envelope({{"playlist", QJsonObject{{"randomList", QJsonObject{{"result", "bad"}}}}}}) << "listenTogether.sync.data.playlist.randomList.result";
        QTest::newRow("str-repl") << envelope({{"playlist", QJsonObject{{"replaced", "yes"}}}}) << "listenTogether.sync.data.playlist.replaced";
        QTest::newRow("bool-id") << envelope({{"playlist", QJsonObject{{"displayList", QJsonObject{{"result", QJsonArray{true}}}}}}}) << "listenTogether.sync.data.playlist.displayList.result[0]";
        QTest::newRow("bad-rand-id") << envelope({{"playlist", QJsonObject{{"randomList", QJsonArray{"42", "x"}}}}}) << "listenTogether.sync.data.playlist.randomList[1]";
    }
    void syncPlaylistRejectsMalformedInputs() { QFETCH(QJsonObject, doc); QFETCH(QString, path); expectParseError(parseSyncPlaylist, doc, SyncEp, path); }

    void classifiesCommandTypes()
    {
        using K = ListenTogetherCommandKind;
        for (const auto &[s, expected] : std::initializer_list<std::pair<const char *, K>>{
                 {"GOTO", K::Goto}, {"NEXT", K::Next}, {"PREVIOUS", K::Previous}, {"PREV", K::Previous}, {"seek", K::Seek},
                 {"PROGRESS", K::Progress}, {"play", K::Play}, {"PAUSE", K::Pause}, {"REPLACE", K::Unknown}, {"", K::Unknown}})
            QCOMPARE(commandKind(QString::fromLatin1(s)), expected);
    }

    void parsesPrivilegesAndStatistics()
    {
        const auto result = parsePrivileges(envelope({{"result", QJsonArray{
            QJsonObject{{"songId", "101"}, {"playable", false}, {"unplayableType", "vip"}, {"unplayableUserIds", QJsonArray{7, "42"}}, {"unplayableOuterIds", QJsonArray{"9"}}},
            QJsonObject{{"songId", 102}, {"playable", true}}}}}));
        QVERIFY2(result.ok(), qPrintable(result.error.message));
        QVERIFY(result.value->size() == 2 && result.value->at(0).songId == 101 && !result.value->at(0).playable
                && result.value->at(0).unplayableType == "vip" && result.value->at(0).unplayableUserIds == (QList<qint64>{7, 42})
                && result.value->at(0).unplayableOuterIds == (QList<qint64>{9}) && result.value->at(1).songId == 102 && result.value->at(1).playable && result.value->at(1).unplayableUserIds.isEmpty());
        for (const QJsonObject &doc : {envelope({}), envelope({{"result", QJsonValue::Null}})}) {
            const auto empty = parsePrivileges(doc); QVERIFY2(empty.ok(), qPrintable(empty.error.message)); QVERIFY(empty.value->isEmpty());
        }
        expectParseError(parsePrivileges, {{"code", 200}}, PrivEp, QStringLiteral("listenTogether.privileges.data"));
        expectParseError(parsePrivileges, envelope({{"result", "bad"}}), PrivEp, QStringLiteral("listenTogether.privileges.data.result"));
        expectParseError(parsePrivileges, envelope({{"result", QJsonArray{"bad"}}}), PrivEp, QStringLiteral("listenTogether.privileges.data.result[0]"));
        expectParseError(parsePrivileges, envelope({{"result", QJsonArray{QJsonObject{{"playable", "yes"}}}}}), PrivEp, QStringLiteral("listenTogether.privileges.data.result[0].playable"));
        expectParseError(parsePrivileges, envelope({{"result", QJsonArray{QJsonObject{{"playable", true}, {"unplayableUserIds", "bad"}}}}}), PrivEp, QStringLiteral("listenTogether.privileges.data.result[0].unplayableUserIds"));

        const auto stats = parseRelationStatistics(envelope({{"listenCount", 12}, {"totalConnectionTime", 345}}));
        QVERIFY2(stats.ok(), qPrintable(stats.error.message)); QVERIFY(stats.value->listenCount == 12 && stats.value->totalConnectionTime == 345);
        const auto emptyStats = parseRelationStatistics(envelope({}));
        QVERIFY2(emptyStats.ok(), qPrintable(emptyStats.error.message)); QVERIFY(emptyStats.value->listenCount == 0 && emptyStats.value->totalConnectionTime == 0);
        expectParseError(parseRelationStatistics, {{"code", 200}}, StatsEp, QStringLiteral("listenTogether.statistics.data"));
        expectParseError(parseRelationStatistics, envelope({{"listenCount", "12"}}), StatsEp, QStringLiteral("listenTogether.statistics.data.listenCount"));
        expectParseError(parseRelationStatistics, envelope({{"totalConnectionTime", true}}), StatsEp, QStringLiteral("listenTogether.statistics.data.totalConnectionTime"));
    }

    void parsesActionAndListenResults()
    {
        const auto rootMsg = parseActionResult({{"code", 200}, {"message", "invited"}}), dataMsg = parseActionResult({{"code", 200}, {"data", QJsonObject{{"message", "gifted"}}}});
        QVERIFY(rootMsg.ok() && rootMsg.value->success && rootMsg.value->message == "invited" && dataMsg.ok() && dataMsg.value->message == "gifted");
        expectParseError(parseActionResult, {{"code", 200}, {"message", 42}}, {}, QStringLiteral("listenTogether.action.message"));
        expectParseError(parseActionResult, {{"code", 200}, {"data", "bad"}}, {}, QStringLiteral("listenTogether.action.data"));

        const auto viaResult = parseListenResult(envelope({{"result", true}, {"message", "ok"}})), viaSuccess = parseListenResult(envelope({{"success", true}}));
        const auto rootListen = parseListenResult({{"code", 200}, {"data", QJsonObject{{"result", true}}}, {"message", "done"}}),
                   innerListen = parseListenResult({{"code", 200}, {"data", QJsonObject{{"result", true}, {"message", "inner"}}}, {"message", "outer"}}),
                   failListen = parseListenResult(envelope({{"result", false}, {"message", "room closed"}}));
        QVERIFY(viaResult.ok() && viaResult.value->success && viaResult.value->message == "ok" && viaSuccess.ok() && viaSuccess.value->success
                && rootListen.ok() && rootListen.value->message == "done" && innerListen.ok() && innerListen.value->message == "inner"
                && failListen.ok() && !failListen.value->success && failListen.value->message == "room closed");

        for (const auto &[doc, path] : std::initializer_list<std::pair<QJsonObject, const char *>>{
                 {{{"code", 200}}, "listenTogether.result.data"}, {envelope({}), "listenTogether.result.data"},
                 {{{"code", 200}, {"data", "bad"}}, "listenTogether.result.data"}, {envelope({{"result", "true"}}), "listenTogether.result.data.result"},
                 {envelope({{"success", 1}}), "listenTogether.result.data.success"}, {envelope({{"result", true}, {"message", 42}}), "listenTogether.result.data.message"}})
            expectParseError(parseListenResult, doc, ResultEp, QString::fromLatin1(path));
    }
};

QTEST_GUILESS_MAIN(ListenTogetherTest)
#include "listen_together_test.moc"
