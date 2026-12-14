#pragma once
// Shared SDK transport seam: HTTP result classification, JSON envelope checks, and QObject callback lifetime.
#include "sdk/sdk_result.h"
#include "sdk/sdk_json.h"

#include <QJsonObject>
#include <QObject>
#include <QUrlQuery>
#include <functional>
#include <type_traits>
#include <utility>

class NcmClient;

namespace ncm::sdk {

Error endpointError(ErrorKind kind, QString endpoint, QString message, QString path = {}, int code = 0, int httpStatus = 0);

template <typename T>
Result<T> parseFailure(QString endpoint, const JsonReader &reader, QString path = {})
{
    return Result<T>::failure(endpointError(ErrorKind::Parse, std::move(endpoint), reader.error(), path.isEmpty() ? reader.errorPath() : std::move(path)));
}
template <typename T>
Result<T> missingFailure(QString endpoint, QString path, QString what = QStringLiteral("array"))
{
    return Result<T>::failure(endpointError(ErrorKind::Parse, std::move(endpoint), path + QStringLiteral(": missing ") + what, path));
}
template <typename T>
Result<T> itemTypeFailure(QString endpoint, QString path)
{
    return Result<T>::failure(endpointError(ErrorKind::Parse, std::move(endpoint), path + QStringLiteral(": expected object"), path));
}
template <typename T>
Result<T> invalidFailure(QString endpoint, QString message)
{
    return Result<T>::failure(endpointError(ErrorKind::InvalidRequest, std::move(endpoint), std::move(message)));
}

template <typename Item, typename Fn, typename Pred = std::nullptr_t>
Result<QList<Item>> parseObjectArray(const QJsonArray &array, const QString &arrayPath, const QString &endpoint, Fn &&parseItem, Pred &&keep = nullptr)
{
    QList<Item> out; out.reserve(array.size());
    for (qsizetype i = 0; i < array.size(); ++i) {
        const QString itemPath = indexedPath(arrayPath, i);
        const QJsonValue v = array.at(i);
        if (!v.isObject()) return itemTypeFailure<QList<Item>>(endpoint, itemPath);
        auto item = parseItem(v.toObject(), itemPath);
        if (!item) return Result<QList<Item>>::failure(std::move(item.error));
        if constexpr (std::is_same_v<std::decay_t<Pred>, std::nullptr_t>) out.append(std::move(*item.value));
        else if (keep(*item.value)) out.append(std::move(*item.value));
    }
    return Result<QList<Item>>::success(std::move(out));
}

inline Result<QJsonArray> requireArray(const QJsonObject &object, const char *key, const QString &objectPath, const QString &endpoint)
{
    JsonReader r(object, objectPath); const QJsonArray arr = r.array(key); const QString path = fieldPath(objectPath, key);
    if (!r.ok()) return parseFailure<QJsonArray>(endpoint, r, path);
    if (!r.has(key)) return missingFailure<QJsonArray>(endpoint, path, QStringLiteral("array"));
    return Result<QJsonArray>::success(arr);
}
inline Result<QJsonObject> requireObject(const QJsonObject &object, const char *key, const QString &objectPath, const QString &endpoint)
{
    JsonReader r(object, objectPath); const QJsonObject obj = r.object(key); const QString path = fieldPath(objectPath, key);
    if (!r.ok()) return parseFailure<QJsonObject>(endpoint, r, path);
    if (!r.has(key)) return missingFailure<QJsonObject>(endpoint, path, QStringLiteral("object"));
    return Result<QJsonObject>::success(obj);
}

template <typename Page, typename Item, typename FillHeader, typename ParseItem>
Result<Page> parsePagedObject(const QJsonObject &root, const char *arrayKey, const QString &rootPath,
                              const char *endpoint, FillHeader &&fillHeader, ParseItem &&parseItem)
{
    const auto items = requireArray(root, arrayKey, rootPath, endpoint);
    if (!items) return Result<Page>::failure(items.error);
    JsonReader r(root, rootPath); Page page; fillHeader(r, page);
    if (!r.ok()) return parseFailure<Page>(endpoint, r, rootPath);
    auto parsed = parseObjectArray<Item>(*items.value, fieldPath(rootPath, arrayKey), QString::fromLatin1(endpoint), std::forward<ParseItem>(parseItem));
    if (!parsed) return Result<Page>::failure(parsed.error);
    page.items = std::move(*parsed.value);
    return Result<Page>::success(std::move(page));
}

template <typename T, typename Fn, typename Pred = std::nullptr_t>
Result<QList<T>> parseListEndpoint(const QJsonObject &root, const char *rootKey, const QString &rootPath,
                                   const QString &endpoint, Fn &&parseItem, Pred &&keep = nullptr)
{
    const auto items = requireArray(root, rootKey, rootPath, endpoint);
    if (!items) return Result<QList<T>>::failure(items.error);
    return parseObjectArray<T>(*items.value, fieldPath(rootPath, rootKey), endpoint, std::forward<Fn>(parseItem), std::forward<Pred>(keep));
}

inline QUrlQuery buildForm(std::initializer_list<std::pair<const char *, QString>> items, const QString &csrf = {})
{
    QUrlQuery form;
    for (const auto &[k, v] : items) if (!v.isEmpty()) form.addQueryItem(QString::fromLatin1(k), v);
    if (!csrf.isEmpty()) form.addQueryItem(QStringLiteral("csrf_token"), csrf);
    return form;
}

using JsonObjectCallback = std::function<void(Result<QJsonObject>)>;

/** GET music.163.com/<endpoint>?<query>; response without business code succeeds. */
void getJson(NcmClient &client, QObject *context, QString endpoint, QUrlQuery query, bool personal, JsonObjectCallback callback);
/** POST plaintext /api form; drops callback when context dies; non-200 code is Api error. */
void postFormJson(NcmClient &client, QObject *context, QString endpoint, QUrlQuery form, JsonObjectCallback callback,
                  bool personal = false, QString cookieContext = {});
/** POST weapi encrypted form with optional MUSIC_U cookie. */
void postWeapiJson(NcmClient &client, QObject *context, QString endpoint, QJsonObject payload, bool personal, JsonObjectCallback callback);

namespace detail {
template <typename T, typename Parser, typename Callback>
JsonObjectCallback wrapJsonParser(Parser &&parser, Callback &&callback)
{
    return [parser = std::forward<Parser>(parser), callback = std::forward<Callback>(callback)](Result<QJsonObject> root) {
        if (!root) { callback(Result<T>::failure(std::move(root.error))); return; }
        callback(parser(*root.value));
    };
}
} // namespace detail

template <typename T, typename Parser, typename Callback>
void fetchGet(NcmClient &client, QObject *context, QString endpoint, QUrlQuery query, bool personal, Parser &&parser, Callback &&callback)
{
    if (callback) getJson(client, context, std::move(endpoint), std::move(query), personal,
                          detail::wrapJsonParser<T>(std::forward<Parser>(parser), std::forward<Callback>(callback)));
}
template <typename T, typename Parser, typename Callback>
void fetchPostWeapi(NcmClient &client, QObject *context, QString endpoint, QJsonObject payload, bool personal, Parser &&parser, Callback &&callback)
{
    if (callback) postWeapiJson(client, context, std::move(endpoint), std::move(payload), personal,
                               detail::wrapJsonParser<T>(std::forward<Parser>(parser), std::forward<Callback>(callback)));
}
template <typename T, typename Parser, typename Callback>
void fetchPostForm(NcmClient &client, QObject *context, QString endpoint, QUrlQuery form, bool personal, Parser &&parser, Callback &&callback, QString cookieContext = {})
{
    if (callback) postFormJson(client, context, std::move(endpoint), std::move(form),
                               detail::wrapJsonParser<T>(std::forward<Parser>(parser), std::forward<Callback>(callback)),
                               personal, std::move(cookieContext));
}

} // namespace ncm::sdk
