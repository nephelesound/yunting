#include "sdk/track.h"
#include "test_http.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace ncm::sdk;
using namespace ncm::test;

class SdkTrackTest : public QObject {
    Q_OBJECT

    static QJsonObject fixture()
    {
        QFile f(QFINDTESTDATA("track_golden.json"));
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject{};
    }
    static QVariant canonical(const QVariant &v)
    {
        if (v.metaType() == QMetaType::fromType<qlonglong>() || v.metaType() == QMetaType::fromType<int>()) return v.toDouble();
        if (v.metaType() == QMetaType::fromType<QVariantMap>()) {
            QVariantMap out; const QVariantMap src = v.toMap();
            for (auto it = src.cbegin(); it != src.cend(); ++it) out.insert(it.key(), canonical(it.value()));
            return out;
        }
        if (v.metaType() == QMetaType::fromType<QVariantList>()) {
            QVariantList out; for (const QVariant &item : v.toList()) out.append(canonical(item));
            return out;
        }
        return v;
    }
    static bool sameTypes(const QVariant &a, const QVariant &e)
    {
        if (a.metaType() != e.metaType()) return false;
        if (e.metaType() == QMetaType::fromType<QVariantMap>()) {
            const QVariantMap am = a.toMap(), em = e.toMap();
            return am.keys() == em.keys() && std::ranges::all_of(em.keys(), [&](const QString &k) { return sameTypes(am.value(k), em.value(k)); });
        }
        if (e.metaType() == QMetaType::fromType<QVariantList>()) {
            const QVariantList al = a.toList(), el = e.toList();
            if (al.size() != el.size()) return false;
            for (qsizetype i = 0; i < el.size(); ++i) if (!sameTypes(al.at(i), el.at(i))) return false;
        }
        return true;
    }
    template <typename Fn>
    void verifyGolden(const QJsonObject &root, const char *key, Fn &&convert)
    {
        QVERIFY(!root.isEmpty());
        for (const QJsonValue &v : root.value(key).toArray()) {
            const QJsonObject t = v.toObject();
            const QVariant actual = convert(t), expected = canonical(t.value("expected").toVariant());
            QVERIFY2(actual == expected, qPrintable(t.value("name").toString()));
            QVERIFY2(sameTypes(actual, expected), qPrintable(t.value("name").toString()));
        }
    }

private slots:
    void goldenTrackMaps()
    {
        verifyGolden(fixture(), "tracks", [](const QJsonObject &t) {
            const auto p = parseTrack(t.value("song").toObject(), t.value("privilege").toObject());
            return p ? QVariant(trackToVariantMap(*p.value, t.value("reason").toString())) : QVariant{};
        });
    }
    void goldenTrackLists()
    {
        verifyGolden(fixture(), "trackLists", [](const QJsonObject &t) {
            const auto p = parseTracks(t.value("songs").toArray(), t.value("privileges").toArray());
            return p ? QVariant(tracksToVariantList(*p.value)) : QVariant{};
        });
    }
    void goldenPlaylistCards()
    {
        verifyGolden(fixture(), "cards", [](const QJsonObject &t) {
            const QByteArray ck = t.value("coverKey").toString().toLatin1();
            const auto p = parsePlaylistCard(t.value("playlist").toObject(), ck.constData());
            return p ? QVariant(playlistCardToVariantMap(*p.value)) : QVariant{};
        });
    }
    void trackKeepsNavigationFields()
    {
        const auto parsed = parseTrack({{"id", 1}, {"name", "晴天"}, {"ar", QJsonArray{QJsonObject{{"id", 6452}, {"name", "周杰伦"}}}},
            {"al", QJsonObject{{"id", 32311}, {"name", "叶惠美"}, {"picUrl", "http://p1.music.126.net/x.jpg"}}},
            {"dt", 269000}, {"alia", QJsonArray{"晴天 (Live)"}}, {"hr", QJsonObject{{"br", 999000}}}});
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        const Track &tr = *parsed.value; const QVariantMap t = trackToVariantMap(tr);
        QVERIFY(tr.artists.size() == 1 && tr.artists.first().id == 6452 && tr.albumId == 32311 && tr.duration == 269
                && tr.alias == "晴天 (Live)" && tr.quality == "hires" && tr.cover == "http://p1.music.126.net/x.jpg"
                && t.value("artistId").toDouble() == 6452 && t.value("albumId").toDouble() == 32311 && t.value("dur").toDouble() == 269
                && t.value("alias") == "晴天 (Live)" && t.value("quality") == "hires" && t.value("cover") == "http://p1.music.126.net/x.jpg?param=120y120");
    }
    void privilegeDecidesPlayability()
    {
        for (const auto &[fee, priv, playable, blocked] : std::initializer_list<std::tuple<double, QJsonObject, bool, const char *>>{
                 {1, {{"id", 1}, {"fee", 1}, {"st", 0}, {"pl", 0}, {"cs", false}}, false, "vip"},
                 {0, {{"id", 1}, {"fee", 0}, {"st", 0}, {"pl", 0}, {"cs", true}}, true, ""},
                 {1, {{"id", 1}, {"fee", 1}, {"st", 0}, {"pl", 320000}}, true, ""},
                 {4, {{"id", 1}, {"fee", 4}, {"payed", 0}, {"st", 0}, {"pl", 0}}, false, "paid"},
                 {0, {{"id", 1}, {"fee", 0}, {"st", -200}, {"pl", 0}}, false, "unavailable"}}) {
            const auto p = parseTrack(QJsonObject{{"id", 1}, {"name", "某首歌"}, {"fee", fee}, {"privilege", priv}});
            const QVariantMap m = trackToVariantMap(*p.value);
            QVERIFY(p.ok() && m.value("playable").toBool() == playable && m.value("blockedBy").toString() == QString::fromUtf8(blocked));
        }
    }
    void tracksJoinParallelPrivilegesById()
    {
        const auto parsed = parseTracks(
            {QJsonObject{{"id", 11}, {"name", "会员曲"}, {"fee", 1}}, QJsonObject{{"id", 22}, {"name", "付费曲"}, {"fee", 4}}, QJsonObject{{"id", 33}, {"name", "无权限信息"}, {"fee", 0}}},
            {QJsonObject{{"id", 11}, {"fee", 1}, {"st", 0}, {"pl", 320000}}, QJsonObject{{"id", 22}, {"fee", 4}, {"payed", 0}, {"st", 0}, {"pl", 0}}, QJsonObject{{"id", 99}, {"fee", 1}, {"st", 0}, {"pl", 320000}}});
        QVERIFY2(parsed.ok(), qPrintable(parsed.error.message));
        const QVariantList tr = tracksToVariantList(*parsed.value);
        QVERIFY(tr.size() == 3 && tr.at(0).toMap().value("playable").toBool()
                && !tr.at(1).toMap().value("playable").toBool() && tr.at(1).toMap().value("blockedBy") == "paid" && tr.at(2).toMap().value("playable").toBool());
    }
    void missingPrivilegeFallsBackToFee()
    {
        for (const auto &[fee, playable, blocked] : std::initializer_list<std::tuple<double, bool, const char *>>{{4, false, "paid"}, {1, false, "vip"}, {0, true, ""}}) {
            const auto p = parseTrack({{"id", 2}, {"name", "某首歌"}, {"fee", fee}});
            const QVariantMap m = p ? trackToVariantMap(*p.value) : QVariantMap{};
            QVERIFY(m.value("playable").toBool() == playable && m.value("blockedBy").toString() == QString::fromUtf8(blocked));
        }
    }
    void coverPolicyKeepsDiscoveryUrlsRaw()
    {
        const auto p = parseTrack({{"id", 1}, {"name", "新歌"}, {"duration", 210500}, {"fee", 0},
                                   {"artists", QJsonArray{QJsonObject{{"id", 3}, {"name", "歌手"}}}},
                                   {"album", QJsonObject{{"id", 4}, {"name", "专辑"}, {"picUrl", "http://cover/new.jpg"}}}});
        QVERIFY(p.ok() && trackToVariantMap(*p.value, {}, 0).value("cover") == "http://cover/new.jpg"
                && trackToVariantMap(*p.value, {}, 0).value("dur").toDouble() == 210.0
                && trackToVariantMap(*p.value).value("cover") == "http://cover/new.jpg?param=120y120");
    }
    void playlistCardKeepsRawCoverAndFirstLine()
    {
        const auto p = parsePlaylistCard({{"id", 5}, {"name", "歌单"}, {"coverImgUrl", "http://cover/p.jpg"}, {"description", "第一行\n第二行"},
                                          {"trackCount", 12}, {"creator", QJsonObject{{"userId", 9}, {"nickname", "歌单主"}}}}, "coverImgUrl");
        QVERIFY2(p.ok(), qPrintable(p.error.message));
        const QVariantMap card = playlistCardToVariantMap(*p.value);
        QVERIFY(p.value->cover == "http://cover/p.jpg" && p.value->description == "第一行" && p.value->count == 12 && p.value->creatorId == 9
                && card.value("cover") == "http://cover/p.jpg?param=300y300" && card.value("description") == "第一行");
    }
    void wrongTypeIsParseError()
    {
        const auto track = parseTrack({{"id", "not-a-number"}});
        const auto card = parsePlaylistCard({{"trackCount", "many"}}, "coverImgUrl");
        QVERIFY(!track.ok() && track.error.kind == ErrorKind::Parse && track.error.message.contains("id"));
        QVERIFY(!card.ok() && card.error.kind == ErrorKind::Parse);
    }
    void malformedRowIsSkippedNotTheList()
    {
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("skipped malformed song"));
        const auto tracks = parseTracks(QJsonArray{QJsonObject{{"id", 1}, {"name", "好"}}, QJsonObject{{"id", "not-a-number"}, {"name", "坏"}}, QJsonObject{{"id", 3}, {"name", "也好"}}});
        QVERIFY(tracks.ok() && tracks.value->size() == 2 && tracks.value->at(0).id == 1 && tracks.value->at(1).id == 3);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("skipped malformed playlist card"));
        const auto cards = parsePlaylistCards(QJsonArray{QJsonObject{{"id", 1}, {"trackCount", "many"}}, QJsonObject{{"id", 2}, {"name", "好"}}}, "coverImgUrl");
        QVERIFY(cards.ok() && cards.value->size() == 1 && cards.value->at(0).id == 2);
    }
};

QTEST_GUILESS_MAIN(SdkTrackTest)
#include "sdk_track_test.moc"
