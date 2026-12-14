#pragma once
/**
 * Discovery SDK: typed models and parsers for new songs/albums, high-quality playlists/tags, banners, and catalogue.
 */
#include "sdk/sdk_result.h"
#include "sdk/track.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class NcmClient;

namespace ncm::sdk {

struct NewSongArtist { qint64 id = 0; QString name; };
struct NewSong {
    qint64 songId = 0; QString name; QList<NewSongArtist> artists; qint64 albumId = 0; QString albumName, cover;
    qint64 duration = 0; int fee = 0; QString alias, quality; qint64 mv = 0;
};
Track trackFromNewSong(const NewSong &song);

struct NewAlbum {
    qint64 id = 0; QString name, cover; qint64 publishTime = 0, artistId = 0; QString artistName; QStringList artists; qint64 size = 0;
};
struct HighQualityPlaylist {
    qint64 id = 0; QString name, cover, description; qint64 trackCount = 0, playCount = 0, subscribedCount = 0, creatorId = 0;
    QString creatorName; qint64 updateTime = 0;
};
struct Banner { QString typeTitle, imageUrl, url; int targetType = 0; qint64 targetId = 0; };
struct HighQualityTag { qint64 id = 0; QString name; int type = 0, category = 0; bool hot = false; };
struct PlaylistCatalogueTag { QString name; int category = 0; qint64 count = 0; bool hot = false; };
struct PlaylistCatalogue { QString allName; QList<PlaylistCatalogueTag> tags; };
struct HighQualityPlaylistPage { QList<HighQualityPlaylist> items; bool more = false; qint64 lasttime = 0; };

using NewSongsCallback = std::function<void(Result<QList<NewSong>>)>;
using NewAlbumsCallback = std::function<void(Result<QList<NewAlbum>>)>;
using HighQualityPlaylistsCallback = std::function<void(Result<HighQualityPlaylistPage>)>;
using HighQualityTagsCallback = std::function<void(Result<QList<HighQualityTag>>)>;
using BannersCallback = std::function<void(Result<QList<Banner>>)>;
using PlaylistCatalogueCallback = std::function<void(Result<PlaylistCatalogue>)>;

void fetchNewSongs(NcmClient &client, int limit, QObject *context, NewSongsCallback callback);
void fetchNewAlbums(NcmClient &client, int limit, int offset, QString area, QObject *context, NewAlbumsCallback callback);
void fetchHighQualityPlaylists(NcmClient &client, QString cat, int limit, qint64 before, QObject *context, HighQualityPlaylistsCallback callback);
void fetchHighQualityTags(NcmClient &client, QObject *context, HighQualityTagsCallback callback);
void fetchBanners(NcmClient &client, QObject *context, BannersCallback callback);
void fetchPlaylistCatalogue(NcmClient &client, QObject *context, PlaylistCatalogueCallback callback);

Result<QList<NewSong>> parseNewSongs(const QJsonObject &root);
Result<QList<NewAlbum>> parseNewAlbums(const QJsonObject &root);
Result<HighQualityPlaylistPage> parseHighQualityPlaylists(const QJsonObject &root);
Result<QList<HighQualityTag>> parseHighQualityTags(const QJsonObject &root);
Result<QList<Banner>> parseBanners(const QJsonObject &root);
Result<PlaylistCatalogue> parsePlaylistCatalogue(const QJsonObject &root);

} // namespace ncm::sdk
