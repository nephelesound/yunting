// Typed notification-counter SDK contract: GET /api/pl/count.
#include "sdk/notify.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

using namespace ncm::sdk;

class NotifyTest : public QObject {
    Q_OBJECT

private slots:
    void parsesCountersAndHandlesPartialOrBadPayloads()
    {
        const auto all = parseNotificationCount({
            {"code", 200}, {"msg", 2}, {"comment", 3}, {"event", 4}, {"follow", 5},
            {"notice", 6}, {"forward", 7}, {"newProgramCount", 42},
        });
        QVERIFY2(all.ok(), qPrintable(all.error.message));
        QVERIFY(all.value->msg == 2 && all.value->comment == 3 && all.value->event == 4 && all.value->follow == 5
                && all.value->notice == 6 && all.value->forward == 7 && all.value->newProgramCount == 42);

        const auto empty = parseNotificationCount(QJsonObject{});
        QVERIFY(empty.ok() && empty.value->msg == 0 && empty.value->comment == 0 && empty.value->event == 0
                && empty.value->follow == 0 && empty.value->notice == 0 && empty.value->forward == 0 && empty.value->newProgramCount == 0);

        const auto part = parseNotificationCount({{"msg", 7}, {"notice", QJsonValue::Null}, {"newProgramCount", 42}});
        QVERIFY(part.ok() && part.value->msg == 7 && part.value->comment == 0 && part.value->notice == 0 && part.value->newProgramCount == 42);

        const auto badMsg = parseNotificationCount(QJsonObject{{"msg", QStringLiteral("2")}});
        QVERIFY(!badMsg.ok() && badMsg.error.kind == ErrorKind::Parse && badMsg.error.endpoint == "api/pl/count"
                && badMsg.error.path == "msg" && badMsg.error.message.contains("msg: expected number"));

        const auto badLater = parseNotificationCount({{"msg", 1}, {"newProgramCount", true}});
        QVERIFY(!badLater.ok() && badLater.error.kind == ErrorKind::Parse && badLater.error.path == "newProgramCount"
                && badLater.error.message.contains("newProgramCount: expected number"));
    }
};

QTEST_GUILESS_MAIN(NotifyTest)
#include "notify_test.moc"
