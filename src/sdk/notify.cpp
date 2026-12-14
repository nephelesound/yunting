#include "sdk/notify.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonObject>
#include <QString>

namespace ncm::sdk {
namespace {

constexpr auto NotificationCountPath = "api/pl/count";
} // namespace

// JsonReader keeps the first field error; remember which field produced it so
// Error::path names the offending JSON key, not just the endpoint.
Result<NotificationCount> parseNotificationCount(const QJsonObject &root)
{
    JsonReader r(root);
    QString badPath;
    auto take = [&](const char *key) {
        const int v = static_cast<int>(r.integer(key));
        if (!r.ok() && badPath.isEmpty()) badPath = QString::fromLatin1(key);
        return v;
    };
    NotificationCount count{take("msg"), take("comment"), take("event"), take("follow"),
                            take("notice"), take("forward"), take("newProgramCount")};
    if (!r.ok()) return parseFailure<NotificationCount>(NotificationCountPath, r, badPath);
    return Result<NotificationCount>::success(count);
}

} // namespace ncm::sdk
