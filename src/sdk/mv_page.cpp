#include "sdk/mv_page.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <cmath>

namespace ncm::sdk {
namespace {

constexpr auto DetailPath = "v1/mv/detail";
constexpr auto DetailRoot = "mv.detail";

} // namespace

Result<MvDetail> parseMvDetail(const QJsonObject &root)
{
    const QString rootPath = QString::fromLatin1(DetailRoot);
    const QString dataPath = rootPath + QStringLiteral(".data");
    JsonReader rr(root, rootPath);
    const QJsonObject data = rr.object("data");
    if (!rr.ok()) return parseFailure<MvDetail>(QString::fromLatin1(DetailPath), rr, dataPath);
    if (!rr.has("data") || data.isEmpty()) return missingFailure<MvDetail>(QString::fromLatin1(DetailPath), dataPath, QStringLiteral("object"));

    JsonReader r(data, dataPath), sr(root, rootPath);
    MvDetail detail{r.integer("id"), r.string("name"), r.string("cover"), r.string("artistName"),
                    r.integer("artistId"), static_cast<qint64>(std::floor(r.number("duration") / 1000.0)),
                    r.integer("playCount"), r.integer("subCount"), r.integer("shareCount"),
                    r.integer("commentCount"), r.string("publishTime"), r.string("desc"),
                    sr.boolean("subed")};
    if (!r.ok()) return parseFailure<MvDetail>(QString::fromLatin1(DetailPath), r, dataPath);
    if (!sr.ok()) return parseFailure<MvDetail>(QString::fromLatin1(DetailPath), sr, rootPath + QStringLiteral(".subed"));
    return Result<MvDetail>::success(detail);
}

} // namespace ncm::sdk
