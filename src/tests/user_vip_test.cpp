// User membership level from the real vipRights/vipType shapes in
// docs/reference/official/netease-cloudmusic/assets/comment-track-demote-data-*.
#include "sdk/user_vip.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

using namespace ncm::sdk;

class UserVipTest : public QObject {
    Q_OBJECT

private slots:
    void detectsMembershipLevels()
    {
        const auto obj = [](int vipType, bool assoc, QJsonValue redplus) {
            QJsonObject r{{"associator", QJsonObject{{"vipCode", 100}, {"rights", assoc}}}, {"redplus", redplus}};
            return QJsonObject{{"vipType", vipType}, {"vipRights", r}};
        };
        const QJsonObject rpTrue = QJsonObject{{"vipCode", 300}, {"rights", true}},
                          rpFalse = QJsonObject{{"vipCode", 300}, {"rights", false}};
        QCOMPARE(vipLevel(obj(11, true, rpTrue)), QStringLiteral("svip"));
        QCOMPARE(vipLevel(obj(0, true, QJsonValue::Null)), QStringLiteral("vip"));
        QCOMPARE(vipLevel(QJsonObject{{"vipType", 11}}), QStringLiteral("vip"));
        QCOMPARE(vipLevel(obj(0, true, rpFalse)), QStringLiteral("vip"));
        QCOMPARE(vipLevel(obj(0, false, QJsonValue::Null)), QString());
        QCOMPARE(vipLevel(QJsonObject{{"userId", 7}, {"nickname", "u"}}), QString());
    }
};

QTEST_GUILESS_MAIN(UserVipTest)
#include "user_vip_test.moc"
