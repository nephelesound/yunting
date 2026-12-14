#pragma once
/**
 * Song Wiki SDK: typed models and parsers for music encyclopedia (`construct/info`, `creators`, `chorus`).
 * Raw URLs are kept unsized; unknown blocks/fields are ignored.
 */
#include "sdk/sdk_result.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace ncm::sdk {

struct SongWikiBasicRow { QString title, content; QStringList tags; };
struct SongWikiReview { qint64 id = 0; QString type, content, user; qint64 likes = 0; };
struct SongWikiMv {
    qint64 id = 0; QString jumpUrl, name, artist, cover; qint64 duration = 0; QString publishTime; qint64 playCount = 0;
};
struct SongWikiSheet {
    qint64 id = 0; QString name; QStringList types; QString difficulty, key; qint64 bpm = 0, pages = 0; QString cover;
};
struct SongWikiEntertainment { QString title, type, resourceType, cover; };
struct SongWikiAward { QString title, awardName, result, cover, jumpUrl; };
struct SongWikiMemory { QString period, season, time; qint64 timestamp = 0, playCount = 0; QString text; };
struct SongWikiChorus {
    double start = 0, end = 0; bool locked = false;
    bool valid() const { return start >= 0 && end > start; }
};
struct SongWikiCreator { qint64 artistId = 0; QString name, avatar; bool subscribed = false; };
struct SongWikiCreatorRole { QString role; QList<SongWikiCreator> people; };

struct SongWiki {
    qint64 songId = 0;
    bool empty = false;
    QString songName, albumName, artistName, cover, description;
    SongWikiMemory memory;
    SongWikiChorus chorus;
    QList<SongWikiBasicRow> basic;
    QList<SongWikiCreatorRole> creators;
    QList<SongWikiMv> mvs;
    QList<SongWikiReview> reviews;
    QList<SongWikiSheet> sheets;
    QList<SongWikiEntertainment> entertainments;
    QList<SongWikiAward> awards;

    static Result<SongWiki> fromApi(const QJsonObject &wikiRoot, const QJsonObject &creatorsRoot, const QJsonObject &chorusRoot, qint64 songId);
    QVariantMap toVariantMap() const;
    QJsonObject toJson() const;
};

} // namespace ncm::sdk
