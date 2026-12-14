// SystemSleep：每次睡眠只报一次醒来，不论是 logind 报的还是时钟发现的
#include "systemsleep.h"

#include <QSignalSpy>
#include <QTest>

class SystemSleepTest : public QObject {
    Q_OBJECT

private slots:
    void clockFindsEachSleepOnce()
    {
        qint64 suspended = 500;
        SystemSleep sleep(nullptr, [&suspended] { return suspended; });
        QSignalSpy resumed(&sleep, &SystemSleep::resumed);
        suspended += 300; QMetaObject::invokeMethod(&sleep, "checkClock"); QCOMPARE(resumed.count(), 0);
        suspended += 30 * 60 * 1000;
        QMetaObject::invokeMethod(&sleep, "checkClock"); QMetaObject::invokeMethod(&sleep, "checkClock");
        QCOMPARE(resumed.count(), 1);
    }

    void logindAndClockDeduplicateWake_data()
    {
        QTest::addColumn<bool>("clockFirst");
        QTest::newRow("logind-first") << false;
        QTest::newRow("clock-first") << true;
    }

    void logindAndClockDeduplicateWake()
    {
        QFETCH(bool, clockFirst);
        qint64 suspended = 0;
        SystemSleep sleep(nullptr, [&suspended] { return suspended; });
        QSignalSpy before(&sleep, &SystemSleep::aboutToSleep), resumed(&sleep, &SystemSleep::resumed);
        QMetaObject::invokeMethod(&sleep, "onPrepareForSleep", Q_ARG(bool, true));
        QCOMPARE(before.count(), 1);
        suspended += 60 * 1000;
        if (clockFirst) {
            QMetaObject::invokeMethod(&sleep, "checkClock");
            QMetaObject::invokeMethod(&sleep, "onPrepareForSleep", Q_ARG(bool, false));
        } else {
            QMetaObject::invokeMethod(&sleep, "onPrepareForSleep", Q_ARG(bool, false));
            QMetaObject::invokeMethod(&sleep, "checkClock");
        }
        QCOMPARE(resumed.count(), 1);
    }
};

QTEST_GUILESS_MAIN(SystemSleepTest)
#include "systemsleep_test.moc"
