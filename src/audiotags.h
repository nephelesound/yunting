#pragma once
// 给下载好的音频写标签：标题、歌手、专辑与封面，别的播放器和音乐库扫描才认得出这首歌。
// 按文件内容而不是扩展名识别格式，所以写进还没改名的 .part 文件也可以。
#include <QByteArray>
#include <QString>

struct TrackTags {
    QString title;
    QString artist;
    QString album;
    QByteArray cover;   // JPEG 或 PNG 原始字节；为空时不动文件里已有的封面
};

// 失败（格式不认识、文件不可写）返回 false，文件内容不变
bool writeTrackTags(const QString &path, const TrackTags &tags);
