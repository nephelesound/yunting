#include "sdk/search_default.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

namespace ncm::sdk {

Result<DefaultSearch> parseDefaultSearch(const QJsonObject &root)
{
    const QString endpoint = QStringLiteral("api/search/defaultkeyword/get");
    const QString dataPath = QStringLiteral("defaultSearch.data");
    JsonReader rr(root, QStringLiteral("defaultSearch"));
    const QJsonObject data = rr.object("data");
    if (!rr.ok()) return parseFailure<DefaultSearch>(endpoint, rr, dataPath);
    if (data.isEmpty()) return missingFailure<DefaultSearch>(endpoint, dataPath, QStringLiteral("object"));

    JsonReader r(data, dataPath);
    DefaultSearch out{r.string("showKeyword"), r.string("realkeyword"), static_cast<int>(r.integer("searchType")),
                      static_cast<int>(r.integer("action")), r.string("alg"), r.string("imageUrl")};
    if (!r.ok()) return parseFailure<DefaultSearch>(endpoint, r, dataPath);
    return Result<DefaultSearch>::success(std::move(out));
}

} // namespace ncm::sdk
