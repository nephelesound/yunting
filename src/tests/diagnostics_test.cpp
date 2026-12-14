// 诊断信息：只留警告以上与本应用的 info，最多 200 条，报告里有版本与日志
#include "../diagnostics.h"

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QTest>

Q_LOGGING_CATEGORY(testUi, "yunting.ui")
Q_LOGGING_CATEGORY(testOther, "qt.other")

class DiagnosticsTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QCoreApplication::setApplicationName(QStringLiteral("yunting"));
        Diagnostics::install();
    }

    void keepsAndReportsLogs()
    {
        qCWarning(testOther) << "decoder stalled";
        qCInfo(testUi) << "like queued";
        qCInfo(testOther) << "noise";
        qCDebug(testUi) << "debug noise";
        const QStringList log = Diagnostics::recent();
        QVERIFY(log.last().contains(QStringLiteral("yunting.ui: like queued"))
                && log.at(log.size() - 2).contains(QStringLiteral("warning qt.other: decoder stalled")));
        for (const QString &line : log) QVERIFY(!line.contains(QStringLiteral("noise")));

        for (int i = 0; i < 250; ++i)
            Diagnostics::record(QtWarningMsg, "yunting.test", QStringLiteral("line %1").arg(i));
        const QStringList capped = Diagnostics::recent();
        QVERIFY(capped.size() == 200 && capped.last().endsWith("line 249") && capped.first().endsWith("line 50"));

        Diagnostics diagnostics;
        QVERIFY(diagnostics.report().startsWith("yunting ") && diagnostics.report().contains("line 249")
                && !diagnostics.report().contains("流量："));
        diagnostics.traffic = [] { return QStringLiteral("最近一分钟 3 个请求"); };
        QVERIFY(diagnostics.report().contains("流量：最近一分钟 3 个请求"));
    }
};

QTEST_GUILESS_MAIN(DiagnosticsTest)
#include "diagnostics_test.moc"
