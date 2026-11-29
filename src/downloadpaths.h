#pragma once
// The download index lives outside the cache so clearing the query cache does not
// forget the user's downloads. The audio files themselves are in the music folder
// DownloadManager writes to; each index record carries its file's absolute path.
#include <QStandardPaths>
#include <QString>

inline QString yuntingDownloadsDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/downloads");
}
