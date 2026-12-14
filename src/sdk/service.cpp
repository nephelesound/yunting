#include "sdk/service.h"
#include "ncmclient.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <utility>

namespace ncm::sdk {

Error endpointError(ErrorKind kind, QString endpoint, QString message, QString path, int code, int httpStatus)
{
    Error error;
    error.kind = kind; error.endpoint = std::move(endpoint); error.path = std::move(path);
    error.code = code; error.httpStatus = httpStatus; error.message = std::move(message);
    return error;
}

namespace {
QString responseMessage(const QJsonObject &root) { return root.value(QStringLiteral("message")).toString(root.value(QStringLiteral("msg")).toString()); }
int responseCode(const QJsonObject &root) { return root.value(QStringLiteral("code")).isDouble() ? root.value(QStringLiteral("code")).toInt() : 0; }

Result<QJsonObject> settled(const QJsonObject &root, const QString &endpoint)
{
    const int code = responseCode(root);
    return code != 200 ? Result<QJsonObject>::failure(endpointError(ErrorKind::Api, endpoint, responseMessage(root), {}, code))
                       : Result<QJsonObject>::success(root);
}

auto makePostHandler(QObject *context, QString endpoint, JsonObjectCallback callback)
{
    QPointer<QObject> guard(context); const bool hasContext = context != nullptr;
    return [guard, hasContext, endpoint = std::move(endpoint), callback = std::move(callback)](const NcmClient::Response &res) {
        if (hasContext && guard.isNull()) return;
        if (res.networkFailure) return callback(Result<QJsonObject>::failure(endpointError(ErrorKind::Network, endpoint, QStringLiteral("request failed"))));
        const QJsonObject root = res.doc.object();
        if (!res.ok) return callback(Result<QJsonObject>::failure(endpointError(ErrorKind::Api, endpoint, responseMessage(root), {}, responseCode(root), res.httpStatus)));
        callback(settled(root, endpoint));
    };
}
} // namespace

void getJson(NcmClient &client, QObject *context, QString endpoint, QUrlQuery query, bool personal, JsonObjectCallback callback)
{
    if (!callback) return;
    QPointer<QObject> guard(context); const bool hasContext = context != nullptr;
    client.get(endpoint, query, personal, [guard, hasContext, endpoint, callback = std::move(callback)](const QJsonDocument &doc, bool ok) {
        if (hasContext && guard.isNull()) return;
        const QJsonObject root = doc.object(); const bool hasCode = root.contains(QStringLiteral("code"));
        // 失败时有业务码 = 服务器回了话（HTTP 4xx 带 JSON）；没有就是连接层失败
        if (!ok) {
            return callback(Result<QJsonObject>::failure(endpointError(
                hasCode ? ErrorKind::Api : ErrorKind::Network, endpoint, hasCode ? responseMessage(root) : QStringLiteral("request failed"), {}, responseCode(root))));
        }
        callback(hasCode ? settled(root, endpoint) : Result<QJsonObject>::success(root));
    });
}

void postFormJson(NcmClient &client, QObject *context, QString endpoint, QUrlQuery form, JsonObjectCallback callback, bool personal, QString cookieContext)
{
    if (!callback) return;
    auto handler = makePostHandler(context, endpoint, std::move(callback));
    if (cookieContext.isEmpty()) client.postForm(endpoint, form, personal, std::move(handler));
    else client.postFormWithContext(endpoint, form, personal, cookieContext, std::move(handler));
}

void postWeapiJson(NcmClient &client, QObject *context, QString endpoint, QJsonObject payload, bool personal, JsonObjectCallback callback)
{
    if (!callback) return;
    client.postWeapi(endpoint, payload, personal, makePostHandler(context, endpoint, std::move(callback)));
}

} // namespace ncm::sdk
