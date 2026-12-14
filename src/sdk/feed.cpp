#include "sdk/feed.h"

#include "ncmclient.h"
#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrlQuery>

namespace ncm::sdk {
namespace {
constexpr auto PersonalizedMvsPath = "api/personalized/mv", PrivateContentsPath = "api/personalized/privatecontent", HomepagePath = "api/homepage/block/page";

template <typename T>
Result<QJsonObject> subObject(JsonReader &parent, const char *key, const QString &failPath, const char *ep)
{
    const QJsonObject child = parent.object(key);
    return parent.ok() ? Result<QJsonObject>::success(child) : Result<QJsonObject>::failure(parseFailure<T>(ep, parent, failPath).error);
}

Result<PersonalizedMv> mvFrom(const QJsonObject &obj, const QString &path)
{
    JsonReader r(obj, path);
    PersonalizedMv mv{r.integer("id"), int(r.integer("type")), r.string("name"), r.string("copywriter"), r.string("picUrl"),
                      r.integer("duration") / 1000, r.integer("playCount"), r.integer("artistId"), r.string("artistName"),
                      objectNameList(r.array("artists")), r.string("alg")};
    return r.ok() ? Result<PersonalizedMv>::success(mv) : parseFailure<PersonalizedMv>(PersonalizedMvsPath, r, path);
}

Result<PrivateContent> privateContentFrom(const QJsonObject &obj, const QString &path)
{
    JsonReader r(obj, path);
    PrivateContent c{r.integer("id"), int(r.integer("type")), r.string("name"), r.string("copywriter"),
                     r.string("picUrl"), r.string("sPicUrl"), r.string("url"), r.string("alg")};
    return r.ok() ? Result<PrivateContent>::success(c) : parseFailure<PrivateContent>(PrivateContentsPath, r, path);
}

Result<HomepageCard> bannerFrom(const QJsonObject &obj, const QString &path)
{
    JsonReader r(obj, path);
    HomepageCard c;
    c.id = numericId(obj, "bannerId"); c.type = QStringLiteral("banner");
    c.title = r.string("typeTitle"); c.subtitle = r.string("mainTitle"); c.cover = r.string("pic"); c.action = r.string("url");
    return r.ok() ? Result<HomepageCard>::success(c) : parseFailure<HomepageCard>(HomepagePath, r, path);
}

Result<QString> readUiTitle(JsonReader &uiReader, const QString &uiPath, const char *key, bool fallbackDesc, const QString &errPath)
{
    const auto obj = subObject<QString>(uiReader, key, errPath, HomepagePath);
    if (!obj) return Result<QString>::failure(obj.error);
    JsonReader r(*obj.value, fieldPath(uiPath, key));
    QString title = r.string("title");
    if (fallbackDesc && title.isEmpty()) title = r.string("titleDesc");
    return r.ok() ? Result<QString>::success(title) : parseFailure<QString>(HomepagePath, r, errPath);
}

Result<HomepageCard> cardFrom(const QJsonObject &obj, const QString &path, const QString &section)
{
    JsonReader reader(obj, path);
    HomepageCard card; card.section = section; card.id = numericId(obj, "resourceId"); card.type = reader.string("resourceType");
    card.action = reader.string("action"); if (card.action.isEmpty()) card.action = reader.string("resourceUrl");
    const auto ui = subObject<HomepageCard>(reader, "uiElement", path, HomepagePath);
    if (!ui) return Result<HomepageCard>::failure(ui.error);

    const QString uiPath = fieldPath(path, "uiElement");
    JsonReader uiReader(*ui.value, uiPath);
    const auto title = readUiTitle(uiReader, uiPath, "mainTitle", true, path);
    if (!title) return Result<HomepageCard>::failure(title.error);
    const auto subtitle = readUiTitle(uiReader, uiPath, "subTitle", false, path);
    if (!subtitle) return Result<HomepageCard>::failure(subtitle.error);
    const auto image = subObject<HomepageCard>(uiReader, "image", path, HomepagePath);
    if (!image) return Result<HomepageCard>::failure(image.error);
    JsonReader imageReader(*image.value, fieldPath(uiPath, "image"));
    card.title = *title.value; card.subtitle = *subtitle.value; card.cover = imageReader.string("imageUrl"); card.labels = uiReader.stringList("labelTexts");
    if (!imageReader.ok()) return parseFailure<HomepageCard>(HomepagePath, imageReader, path);
    if (!uiReader.ok()) return parseFailure<HomepageCard>(HomepagePath, uiReader, path);

    const auto ext = subObject<HomepageCard>(reader, "resourceExtInfo", path, HomepagePath);
    if (!ext) return Result<HomepageCard>::failure(ext.error);
    JsonReader extReader(*ext.value, fieldPath(path, "resourceExtInfo"));
    card.playCount = extReader.integer("playCount"); card.artists = objectNameList(extReader.array("artists"));
    if (!extReader.ok()) return parseFailure<HomepageCard>(HomepagePath, extReader, path);
    if (card.artists.isEmpty()) {
        const auto song = subObject<HomepageCard>(extReader, "songData", path, HomepagePath);
        if (!song) return Result<HomepageCard>::failure(song.error);
        JsonReader songReader(*song.value, fieldPath(path, "resourceExtInfo.songData"));
        card.artists = objectNameList(songReader.array("artists"));
        if (!songReader.ok()) return parseFailure<HomepageCard>(HomepagePath, songReader, path);
    }
    return Result<HomepageCard>::success(card);
}

Result<HomepageBlock> blockFrom(const QJsonObject &obj, const QString &path)
{
    JsonReader reader(obj, path);
    HomepageBlock block; block.blockCode = reader.string("blockCode"); block.showType = reader.string("showType");
    const auto ext = subObject<HomepageBlock>(reader, "extInfo", path, HomepagePath);
    if (!ext) return Result<HomepageBlock>::failure(ext.error);
    JsonReader extReader(*ext.value, fieldPath(path, "extInfo"));
    const QJsonArray banners = extReader.array("banners");
    if (!extReader.ok()) return parseFailure<HomepageBlock>(HomepagePath, extReader, path);
    auto parsedBanners = parseObjectArray<HomepageCard>(banners, fieldPath(path, "extInfo.banners"), HomepagePath,
        [](const QJsonObject &o, const QString &p) { return bannerFrom(o, p); },
        [](const HomepageCard &c) { return !c.title.isEmpty() || !c.cover.isEmpty(); });
    if (!parsedBanners) return Result<HomepageBlock>::failure(parsedBanners.error);
    block.cards.append(*parsedBanners.value);

    const QJsonArray creatives = reader.array("creatives");
    if (!reader.ok()) return parseFailure<HomepageBlock>(HomepagePath, reader, path);
    for (qsizetype c = 0; c < creatives.size(); ++c) {
        const QString creativePath = indexedPath(fieldPath(path, "creatives"), c);
        if (!creatives.at(c).isObject()) return itemTypeFailure<HomepageBlock>(HomepagePath, creativePath);
        JsonReader cr(creatives.at(c).toObject(), creativePath);
        const auto cui = subObject<HomepageBlock>(cr, "uiElement", creativePath, HomepagePath);
        if (!cui) return Result<HomepageBlock>::failure(cui.error);
        JsonReader uiReader(*cui.value, fieldPath(creativePath, "uiElement"));
        const auto section = readUiTitle(uiReader, fieldPath(creativePath, "uiElement"), "mainTitle", false, creativePath);
        if (!section) return Result<HomepageBlock>::failure(section.error);
        const QJsonArray resources = cr.array("resources");
        if (!cr.ok()) return parseFailure<HomepageBlock>(HomepagePath, cr, creativePath);
        auto cards = parseObjectArray<HomepageCard>(resources, fieldPath(creativePath, "resources"), HomepagePath,
            [&](const QJsonObject &o, const QString &p) { return cardFrom(o, p, *section.value); },
            [](const HomepageCard &card) { return !card.title.isEmpty() || !card.cover.isEmpty(); });
        if (!cards) return Result<HomepageBlock>::failure(cards.error);
        block.cards.append(*cards.value);
    }
    return Result<HomepageBlock>::success(block);
}
} // namespace

Result<QList<PersonalizedMv>> parsePersonalizedMvs(const QJsonObject &root)
{
    return parseListEndpoint<PersonalizedMv>(root, "result", {}, PersonalizedMvsPath, mvFrom, [](const PersonalizedMv &m) { return m.id > 0; });
}

Result<QList<PrivateContent>> parsePrivateContents(const QJsonObject &root)
{
    return parseListEndpoint<PrivateContent>(root, "result", {}, PrivateContentsPath, privateContentFrom, [](const PrivateContent &c) { return c.id > 0; });
}

Result<HomepageBlockPage> parseHomepageBlockPage(const QJsonObject &root)
{
    const auto data = requireObject(root, "data", {}, HomepagePath);
    if (!data) return Result<HomepageBlockPage>::failure(data.error);
    const auto blocks = requireArray(*data.value, "blocks", QStringLiteral("data"), HomepagePath);
    if (!blocks) return Result<HomepageBlockPage>::failure(blocks.error);
    JsonReader r(*data.value, QStringLiteral("data"));
    HomepageBlockPage page{{}, r.string("cursor"), r.boolean("hasMore")};
    if (!r.ok()) return parseFailure<HomepageBlockPage>(HomepagePath, r, QStringLiteral("data"));
    auto parsed = parseObjectArray<HomepageBlock>(*blocks.value, QStringLiteral("data.blocks"), HomepagePath, blockFrom,
        [](const HomepageBlock &b) { return !b.blockCode.isEmpty(); });
    if (!parsed) return Result<HomepageBlockPage>::failure(parsed.error);
    page.blocks = std::move(*parsed.value);
    return Result<HomepageBlockPage>::success(std::move(page));
}

void fetchPersonalizedMvs(NcmClient &client, QObject *context, PersonalizedMvsCallback cb)
{
    fetchPostForm<QList<PersonalizedMv>>(client, context, QString::fromLatin1(PersonalizedMvsPath), {}, client.hasMusicU(), parsePersonalizedMvs, std::move(cb));
}

void fetchPrivateContents(NcmClient &client, QObject *context, PrivateContentsCallback cb)
{
    fetchPostForm<QList<PrivateContent>>(client, context, QString::fromLatin1(PrivateContentsPath), {}, client.hasMusicU(), parsePrivateContents, std::move(cb));
}

void fetchHomepageBlockPage(NcmClient &client, bool refresh, QString cursor, QObject *context, HomepageBlockPageCallback cb)
{
    fetchPostForm<HomepageBlockPage>(client, context, QString::fromLatin1(HomepagePath),
        buildForm({{"refresh", refresh ? QStringLiteral("true") : QStringLiteral("false")}, {"cursor", cursor}}),
        client.hasMusicU(), parseHomepageBlockPage, std::move(cb));
}
} // namespace ncm::sdk
