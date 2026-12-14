#include "sdk/radio.h"

#include "ncmclient.h"
#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrlQuery>
#include <algorithm>
#include <utility>

namespace ncm::sdk {
namespace {
constexpr auto RecommendedPath = "api/personalized/djprogram", ByRadioPath = "api/dj/program/byradio",
               ProgramPath = "api/dj/program/detail", RadioPath = "api/djradio/v2/get";

Result<RadioStation> radioFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader r(obj, path), dj(r.object("dj"), fieldPath(path, "dj"));
    RadioStation radio{r.integer("id"), r.string("name"), r.string("picUrl"), r.string("desc"),
                       r.integer("playCount"), r.integer("programCount"), r.integer("subCount"),
                       dj.integer("userId"), dj.string("nickname"), dj.string("avatarUrl")};
    return (!r.ok() || !dj.ok()) ? parseFailure<RadioStation>(ep, r.ok() ? dj : r, path) : Result<RadioStation>::success(radio);
}

Result<RadioProgram> programFrom(const QJsonObject &obj, const QString &path, const char *ep)
{
    JsonReader r(obj, path);
    RadioProgram p;
    p.id = r.integer("id"); p.name = r.string("name"); p.description = r.string("description");
    p.createTime = r.integer("createTime"); p.duration = r.integer("duration") / 1000;
    p.serialNum = int(r.integer("serialNum")); p.cover = r.string("coverUrl");
    const auto parsedSong = parseTrack(r.object("mainSong"));
    if (!parsedSong) return Result<RadioProgram>::failure(endpointError(ErrorKind::Parse, ep, parsedSong.error.message, fieldPath(path, "mainSong")));
    const Track &song = *parsedSong.value;
    p.mainSongId = song.id > 0 ? song.id : r.integer("mainTrackId");
    p.mainSongName = song.name; p.mainSongDuration = song.duration; p.fee = int(song.fee);
    for (const TrackArtist &a : song.artists) if (!a.name.isEmpty()) p.artists.append(a.name);
    if (const QJsonObject radio = r.object("radio"); !radio.isEmpty()) {
        const auto parsed = radioFrom(radio, fieldPath(path, "radio"), ep);
        if (!parsed) return Result<RadioProgram>::failure(parsed.error);
        p.radio = *parsed.value;
    }
    return r.ok() ? Result<RadioProgram>::success(p) : parseFailure<RadioProgram>(ep, r, path);
}

template <typename T, typename ParseFn>
Result<T> parseRequiredObj(const QJsonObject &root, const char *key, const QString &rootPath, const char *ep, ParseFn &&parse)
{
    const auto obj = requireObject(root, key, rootPath, ep);
    if (!obj) return Result<T>::failure(obj.error);
    return obj.value->isEmpty() ? missingFailure<T>(ep, fieldPath(rootPath, key), QStringLiteral("object"))
                                : parse(*obj.value, fieldPath(rootPath, key));
}
} // namespace

Result<QList<RadioProgram>> parseRecommendedPrograms(const QJsonObject &root)
{
    const QString rootPath = QStringLiteral("radio.recommended");
    const auto items = requireArray(root, "result", rootPath, RecommendedPath);
    if (!items) return Result<QList<RadioProgram>>::failure(items.error);
    QList<RadioProgram> programs;
    for (qsizetype i = 0; i < items.value->size(); ++i) {
        const QString path = indexedPath(fieldPath(rootPath, "result"), i);
        JsonReader item(items.value->at(i).toObject(), path);
        const QJsonObject program = item.object("program");
        if (!item.ok()) return parseFailure<QList<RadioProgram>>(RecommendedPath, item, path);
        if (program.isEmpty()) continue;
        const auto parsed = programFrom(program, fieldPath(path, "program"), RecommendedPath);
        if (!parsed) return Result<QList<RadioProgram>>::failure(parsed.error);
        programs.append(*parsed.value);
    }
    return Result<QList<RadioProgram>>::success(programs);
}

Result<RadioProgramPage> parseRadioProgramPage(const QJsonObject &root)
{
    return parsePagedObject<RadioProgramPage, RadioProgram>(root, "programs", QStringLiteral("radio.programPage"), ByRadioPath,
        [](JsonReader &r, RadioProgramPage &p) { p.count = r.integer("count"); p.more = r.boolean("more"); },
        [](const QJsonObject &o, const QString &p) { return programFrom(o, p, ByRadioPath); });
}

Result<RadioProgram> parseRadioProgram(const QJsonObject &root)
{
    return parseRequiredObj<RadioProgram>(root, "program", QStringLiteral("radio.program"), ProgramPath,
        [](const QJsonObject &o, const QString &p) { return programFrom(o, p, ProgramPath); });
}

Result<RadioStation> parseRadioStation(const QJsonObject &root)
{
    return parseRequiredObj<RadioStation>(root, "data", QStringLiteral("radio.station"), RadioPath,
        [](const QJsonObject &o, const QString &p) { return radioFrom(o, p, RadioPath); });
}

Track trackFromProgram(const RadioProgram &p, const QString &radioName, const QString &djName, const QString &radioCover)
{
    const QString cover = !p.cover.isEmpty() ? p.cover : (!p.radio.cover.isEmpty() ? p.radio.cover : radioCover);
    return {p.mainSongId, p.name, {{0, p.radio.djName.isEmpty() ? djName : p.radio.djName}}, 0,
            p.radio.name.isEmpty() ? radioName : p.radio.name, cover, p.mainSongDuration, double(p.fee), {}, {}, 0, {}};
}

QVariantMap programToVariantMap(const RadioProgram &p, const QString &radioName, const QString &djName, const QString &radioCover, qint64 radioId)
{
    QVariantMap map = trackToVariantMap(trackFromProgram(p, radioName, djName, radioCover), {}, 0);
    map.insert("programId", double(p.id)); map.insert("radioId", double(p.radio.id > 0 ? p.radio.id : radioId));
    map.insert("serial", double(p.serialNum)); map.insert("createTime", double(p.createTime)); map.insert("description", p.description);
    return map;
}

void fetchRecommendedPrograms(NcmClient &client, QObject *context, RadioProgramsCallback cb)
{ fetchPostForm<QList<RadioProgram>>(client, context, QString::fromLatin1(RecommendedPath), {}, false, parseRecommendedPrograms, std::move(cb)); }

void fetchRadioPrograms(NcmClient &client, qint64 radioId, int limit, int offset, bool asc, QObject *context, RadioProgramPageCallback cb)
{
    fetchPostForm<RadioProgramPage>(client, context, QString::fromLatin1(ByRadioPath),
        buildForm({{"radioId", QString::number(radioId)}, {"limit", QString::number(std::max(1, limit))},
                   {"offset", QString::number(std::max(0, offset))}, {"asc", asc ? QStringLiteral("true") : QStringLiteral("false")}}),
        false, [offset](const QJsonObject &root) { auto p = parseRadioProgramPage(root); if (p) p.value->offset = offset; return p; }, std::move(cb));
}

void fetchProgram(NcmClient &client, qint64 programId, QObject *context, RadioProgramCallback cb)
{ fetchPostForm<RadioProgram>(client, context, QString::fromLatin1(ProgramPath), buildForm({{"id", QString::number(programId)}}), false, parseRadioProgram, std::move(cb)); }

void fetchRadio(NcmClient &client, qint64 radioId, QObject *context, RadioStationCallback cb)
{ fetchPostForm<RadioStation>(client, context, QString::fromLatin1(RadioPath), buildForm({{"id", QString::number(radioId)}}), false, parseRadioStation, std::move(cb)); }
} // namespace ncm::sdk
