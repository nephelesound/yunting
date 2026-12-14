#include "sdk/search_people.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonValue>
#include <utility>

namespace ncm::sdk {
namespace {

constexpr auto CloudsearchPath = "api/cloudsearch/pc";

Result<SearchUser> userFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path);
    SearchUser u{r.integer("userId"), r.string("nickname"), r.string("avatarUrl"),
                 r.object("pendantData").value(QStringLiteral("imageUrl")).toString(),
                 r.object("avatarDetail").value(QStringLiteral("identityIconUrl")).toString(),
                 r.boolean("followed"), r.integer("followeds"), r.integer("follows"),
                 r.integer("playlistCount"), r.string("signature")};
    return r.ok() ? Result<SearchUser>::success(u) : parseFailure<SearchUser>(QString::fromLatin1(CloudsearchPath), r, path);
}

Result<SearchRadio> radioFrom(const QJsonObject &object, const QString &path)
{
    JsonReader r(object, path);
    SearchRadio radio{r.integer("id"), r.string("name"), r.string("picUrl"), r.string("desc"),
                      {}, r.integer("programCount"), r.integer("subCount"), r.integer("playCount")};
    if (!r.ok()) return parseFailure<SearchRadio>(QString::fromLatin1(CloudsearchPath), r, path);
    const QString djPath = fieldPath(path, "dj");
    JsonReader dj(r.object("dj"), djPath);
    if (!r.ok()) return parseFailure<SearchRadio>(QString::fromLatin1(CloudsearchPath), r, djPath);
    radio.host = dj.string("nickname");
    return dj.ok() ? Result<SearchRadio>::success(radio) : parseFailure<SearchRadio>(QString::fromLatin1(CloudsearchPath), dj, djPath);
}

template <typename Out, typename Item, typename Fn>
Result<Out> parseSearchPage(const QJsonObject &root, const QString &rootName, const char *key, QString query, Fn &&fn)
{
    const QString resultPath = fieldPath(rootName, "result"), listPath = fieldPath(resultPath, key);
    JsonReader rootReader(root, rootName);
    const QJsonObject result = rootReader.object("result");
    if (!rootReader.ok()) return parseFailure<Out>(QString::fromLatin1(CloudsearchPath), rootReader, resultPath);
    JsonReader resultReader(result, resultPath);
    const QJsonArray rows = resultReader.array(key);
    if (!resultReader.ok()) return parseFailure<Out>(QString::fromLatin1(CloudsearchPath), resultReader, listPath);
    auto parsed = parseObjectArray<Item>(rows, listPath, QString::fromLatin1(CloudsearchPath), fn);
    return parsed ? Result<Out>::success({std::move(query), std::move(*parsed.value)}) : Result<Out>::failure(parsed.error);
}

} // namespace

Result<SearchUsers> parseSearchUsers(const QJsonObject &root, QString query)
{
    return parseSearchPage<SearchUsers, SearchUser>(
        root, QStringLiteral("searchUsers"), "userprofiles", std::move(query), userFrom);
}

Result<SearchRadios> parseSearchRadios(const QJsonObject &root, QString query)
{
    return parseSearchPage<SearchRadios, SearchRadio>(
        root, QStringLiteral("searchRadios"), "djRadios", std::move(query), radioFrom);
}

} // namespace ncm::sdk
