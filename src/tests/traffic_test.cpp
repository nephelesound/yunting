// TrafficMeter：网络出口的流量计。时间由测试直接给，规则不依赖真实时钟。
#include "../traffic.h"

#include <QRegularExpression>
#include <QTest>

class TrafficTest : public QObject {
    Q_OBJECT

private slots:
    void repeatedReadIsRefusedWithinASecond()
    {
        TrafficMeter meter;
        for (int i = 0; i < TrafficMeter::RepeatLimit; ++i)
            QVERIFY(meter.admit("GET", "api/song/lyric", "id=1", 100 + i));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("refused GET api/song/lyric"));
        QVERIFY(!meter.admit("GET", "api/song/lyric", "id=1", 200));
        QVERIFY(!meter.admit("GET", "api/song/lyric", "id=1", 300));
        QVERIFY(meter.admit("GET", "api/song/lyric", "id=2", 300));
        QVERIFY(meter.admit("GET", "api/song/lyric", "id=1", 1200));
        QVERIFY(meter.summary(1200).contains(QStringLiteral("拒绝 2 个重复请求")));
    }

    void pollingAndRetriesPass()
    {
        TrafficMeter meter;
        for (int s = 0; s < 30; ++s) QVERIFY(meter.admit("GET", "api/listen/together/sync/list/get", "roomId=r", s * 1000));
        for (const qint64 at : {0, 500, 1500, 3500}) QVERIFY(meter.admit("GET", "api/v6/playlist/detail", "id=7", 100000 + at));
    }

    void writesAreCountedNotRefused()
    {
        TrafficMeter meter;
        for (int i = 0; i < 10; ++i) QVERIFY(meter.admit("POST", "/weapi/song/like", {}, 50 + i));
        QVERIFY(meter.summary(100).contains(QStringLiteral("POST /weapi/song/like ×10")));
    }

    void burstAndWindowDecay()
    {
        TrafficMeter meter;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("request burst: 41 requests within 1 s"));
        for (int i = 0; i <= TrafficMeter::BurstPerSecond; ++i)
            QVERIFY(meter.admit("GET", "api/song/detail", QStringLiteral("id=%1").arg(i), 10 + i));
        QVERIFY(meter.summary(100).contains(QStringLiteral("峰值 41 个/秒")));

        TrafficMeter m2;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("refused GET api/song/lyric"));
        for (int i = 0; i <= TrafficMeter::RepeatLimit; ++i) m2.admit("GET", "api/song/lyric", "id=1", 10 + i);
        QVERIFY(m2.summary(100).contains(QStringLiteral("拒绝 1 个重复请求")));
        m2.admit("GET", "api/hot", {}, 70000);
        const QString later = m2.summary(70000);
        QVERIFY2(later.contains(QStringLiteral("峰值 1 个/秒")) && later.contains(QStringLiteral("拒绝 0 个重复请求")), qPrintable(later));
    }

    void summaryNamesPathsOnlyAndForgets()
    {
        TrafficMeter meter;
        meter.admit("GET", "api/search/get", "s=secret-words", 0);
        meter.admit("GET", "api/search/get", "s=other", 10);
        const QString now = meter.summary(20);
        QVERIFY(now.contains(QStringLiteral("最近一分钟 2 个请求")) && now.contains(QStringLiteral("GET api/search/get ×2"))
                && !now.contains(QStringLiteral("secret")));
        meter.admit("GET", "api/hot", {}, 70000);
        QVERIFY(meter.summary(70000).contains(QStringLiteral("最近一分钟 1 个请求")));
    }
};

QTEST_GUILESS_MAIN(TrafficTest)
#include "traffic_test.moc"
