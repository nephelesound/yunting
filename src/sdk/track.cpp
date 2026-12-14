#include "sdk/track.h"

#include "sdk/sdk_json.h"

#include <QDebug>
#include <QHash>
#include <QJsonValue>
#include <QStringList>
#include <cmath>
#include <utility>

namespace ncm::sdk {
namespace {
Error parseError(const JsonReader &r, const QString &path) { return {ErrorKind::Parse, {}, path, 0, 0, r.error()}; }

Result<Track> trackFrom(const QJsonObject &song, const QJsonObject &privilege, const QString &pathPrefix, qsizetype index)
{
    const auto fullPath = [&pathPrefix, index](const QString &suffix = {}) -> QString {
        const QString base = index >= 0 ? pathPrefix + u'[' + QString::number(index) + u']' : pathPrefix;
        return suffix.isEmpty() ? base : base + suffix;
    };

    JsonReader reader(song, {});
    Track out; out.id = reader.integer("id"); out.name = reader.string("name");

    const QJsonValue ar = song.value(QStringLiteral("ar"));
    const QJsonArray artistValues = ar.isArray() ? ar.toArray() : song.value(QStringLiteral("artists")).toArray();
    out.artists.reserve(artistValues.size());
    for (qsizetype i = 0; i < artistValues.size(); ++i) {
        JsonReader arReader(artistValues.at(i).toObject(), {});
        TrackArtist artist{arReader.integer("id"), arReader.string("name")};
        if (!arReader.ok()) return Result<Track>::failure(parseError(arReader, fullPath(QStringLiteral(".artists[%1].%2").arg(i).arg(arReader.error()))));
        out.artists.append(artist);
    }

    const QJsonValue al = song.value(QStringLiteral("al"));
    JsonReader albumReader(al.isObject() ? al.toObject() : song.value(QStringLiteral("album")).toObject(), {});
    out.albumId = albumReader.integer("id"); out.albumName = albumReader.string("name"); out.cover = albumReader.string("picUrl");

    const double dt = reader.number("dt"), mv = reader.number("mv");
    out.duration = qint64(std::floor((dt != 0 ? dt : reader.number("duration")) / 1000));
    out.fee = reader.number("fee");
    for (const char *key : {"alia", "alias", "tns", "transNames"})
        if (const QStringList aliases = reader.stringList(key); !aliases.isEmpty()) { out.alias = aliases.first(); break; }
    out.quality = reader.truthy("hr") || reader.truthy("hrMusic") ? QStringLiteral("hires")
        : reader.truthy("sq") || reader.truthy("sqMusic") ? QStringLiteral("lossless") : QString();
    out.mv = qint64(mv != 0 ? mv : reader.number("mvid"));

    if (!reader.ok()) return Result<Track>::failure(parseError(reader, fullPath() + u'.' + reader.error()));
    if (!albumReader.ok()) return Result<Track>::failure(parseError(albumReader, fullPath(QStringLiteral(".album")) + u'.' + albumReader.error()));

    if (const QJsonObject po = !privilege.isEmpty() ? privilege : song.value(QStringLiteral("privilege")).toObject(); !po.isEmpty()) {
        JsonReader pr(po, {});
        out.privilege = {true, pr.has("fee"), pr.number("fee"), pr.number("st"), pr.truthy("cs"), pr.number("pl"), pr.truthy("payed")};
        if (!pr.ok()) return Result<Track>::failure(parseError(pr, fullPath(QStringLiteral(".privilege")) + u'.' + pr.error()));
    }
    return Result<Track>::success(std::move(out));
}

Result<PlaylistCard> cardFrom(const QJsonObject &playlist, const char *coverKey, const QString &path)
{
    JsonReader r(playlist, path), cr(r.object("creator"), path + QStringLiteral(".creator"));
    PlaylistCard out{r.integer("id"), r.string("name"), r.string(coverKey), r.integer("trackCount"),
                     r.string("description").section(u'\n', 0, 0), r.integer("playCount"),
                     cr.integer("userId"), cr.string("nickname"), r.integer("updateTime"),
                     r.boolean("subscribed"), int(r.integer("privacy")), r.stringList("tags"), r.string("copywriter")};
    if (!r.ok() || !cr.ok()) return Result<PlaylistCard>::failure(parseError(r.ok() ? cr : r, r.ok() ? cr.path() : r.path()));
    return Result<PlaylistCard>::success(std::move(out));
}
} // namespace

Result<Track> parseTrack(const QJsonObject &song, const QJsonObject &privilege) { return trackFrom(song, privilege, QStringLiteral("song"), -1); }

Result<QList<Track>> parseTracks(const QJsonArray &songs, const QJsonArray &privileges)
{
    QHash<double, QJsonObject> byId; byId.reserve(privileges.size());
    for (const QJsonValue &v : privileges) if (const QJsonObject p = v.toObject(); !p.isEmpty()) byId.insert(p.value(QStringLiteral("id")).toDouble(), p);
    QList<Track> out; out.reserve(songs.size());
    for (qsizetype i = 0; i < songs.size(); ++i) {
        const QJsonObject song = songs.at(i).toObject();
        const auto parsed = trackFrom(song, byId.value(song.value(QStringLiteral("id")).toDouble()), QStringLiteral("songs"), i);
        if (!parsed) { qWarning().noquote() << "skipped malformed song at" << parsed.error.path << parsed.error.message; continue; }
        out.append(*parsed.value);
    }
    return Result<QList<Track>>::success(std::move(out));
}

TrackPlayability playability(const Track &track)
{
    if (!track.privilege.present) {
        if (track.fee == 4) return {false, QStringLiteral("paid")};
        if (track.fee == 1) return {false, QStringLiteral("vip")};
        return {true, QString()};
    }
    const TrackPrivilege &p = track.privilege;
    const double fee = p.hasFee ? p.fee : track.fee;
    if (p.st < 0) return {false, QStringLiteral("unavailable")};
    if (p.cloud || p.pl > 0) return {true, QString()};
    if (fee == 1) return {false, QStringLiteral("vip")};
    if (fee == 4 && !p.payed) return {false, QStringLiteral("paid")};
    return {false, QStringLiteral("unavailable")};
}

Result<PlaylistCard> parsePlaylistCard(const QJsonObject &playlist, const char *coverKey) { return cardFrom(playlist, coverKey, QStringLiteral("playlist")); }

Result<QList<PlaylistCard>> parsePlaylistCards(const QJsonArray &playlists, const char *coverKey)
{
    QList<PlaylistCard> out; out.reserve(playlists.size());
    for (qsizetype i = 0; i < playlists.size(); ++i) {
        const auto parsed = cardFrom(playlists.at(i).toObject(), coverKey, QStringLiteral("playlists[%1]").arg(i));
        if (!parsed) { qWarning().noquote() << "skipped malformed playlist card at" << parsed.error.path << parsed.error.message; continue; }
        out.append(*parsed.value);
    }
    return Result<QList<PlaylistCard>>::success(std::move(out));
}

QString sizedUrl(const QString &url, int px) { return url.isEmpty() ? QString() : url + QStringLiteral("?param=%1y%2").arg(px).arg(px); }

QVariantMap trackToVariantMap(const Track &track, const QString &reason, int coverPx)
{
    QStringList names; QVariantList artistList; artistList.reserve(track.artists.size());
    for (const TrackArtist &a : track.artists) { names.append(a.name); artistList.append(QVariantMap{{"id", double(a.id)}, {"name", a.name}}); }
    const TrackPlayability play = playability(track);
    return {
        {"id", double(track.id)}, {"name", track.name}, {"artist", names.join(QStringLiteral(" / "))},
        {"artistId", track.artists.isEmpty() ? 0.0 : double(track.artists.first().id)},
        {"artists", artistList}, {"albumId", double(track.albumId)}, {"album", track.albumName},
        {"dur", double(track.duration)}, {"fee", track.fee}, {"cover", coverPx > 0 ? sizedUrl(track.cover, coverPx) : track.cover},
        {"alias", track.alias}, {"quality", track.quality}, {"mv", double(track.mv)},
        {"playable", play.playable}, {"blockedBy", play.blockedBy}, {"reason", reason},
    };
}

QVariantList tracksToVariantList(const QList<Track> &tracks)
{
    QVariantList out; out.reserve(tracks.size()); for (const Track &t : tracks) out.append(trackToVariantMap(t)); return out;
}

QVariantMap playlistCardToVariantMap(const PlaylistCard &card)
{
    return {
        {"id", double(card.id)}, {"name", card.name}, {"cover", sizedUrl(card.cover, 300)}, {"count", double(card.count)},
        {"description", card.description}, {"playCount", double(card.playCount)}, {"creatorId", double(card.creatorId)},
        {"creatorName", card.creatorName}, {"updateTime", double(card.updateTime)}, {"subscribed", card.subscribed},
        {"privacy", double(card.privacy)}, {"tags", QVariantList(card.tags.cbegin(), card.tags.cend())}, {"reason", card.reason},
    };
}
} // namespace ncm::sdk
