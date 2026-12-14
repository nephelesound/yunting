#include "sdk/lyrics.h"

#include "sdk/sdk_json.h"
#include "sdk/service.h"

#include <QJsonObject>
#include <utility>

namespace ncm::sdk {
namespace {

constexpr auto LyricsPath = "api/song/lyric/v1";

// One `<format>.lyric` string. The container and the string are both optional
// (missing/null means this format is not available); only a wrong JSON type is
// an error, reported with the path of the offending field.
Result<QString> lyricText(const QJsonObject &root, const char *key)
{
    JsonReader rr(root);
    const QJsonObject obj = rr.object(key);
    if (!rr.ok()) return parseFailure<QString>(QString::fromLatin1(LyricsPath), rr, QString::fromLatin1(key));
    JsonReader lr(obj, QString::fromLatin1(key));
    const QString text = lr.string("lyric");
    if (!lr.ok()) return parseFailure<QString>(QString::fromLatin1(LyricsPath), lr, QString::fromLatin1(key) + QStringLiteral(".lyric"));
    return Result<QString>::success(text);
}
} // namespace

Result<SongLyrics> parseSongLyrics(const QJsonObject &root, qint64 songId)
{
    // Store issues this via plain GET, so envelope check lives here.
    JsonReader rr(root);
    const qint64 code = rr.integer("code");
    if (!rr.ok()) return parseFailure<SongLyrics>(QString::fromLatin1(LyricsPath), rr, QStringLiteral("code"));
    if (code != 200)
        return Result<SongLyrics>::failure(endpointError(
            ErrorKind::Api, QString::fromLatin1(LyricsPath), QStringLiteral("code %1").arg(code), {}, static_cast<int>(code)));

    SongLyrics lyrics;
    lyrics.songId = songId;
    const std::pair<const char *, QString *> fields[] = {
        {"lrc", &lyrics.lrc}, {"tlyric", &lyrics.tlyric}, {"yrc", &lyrics.yrc}, {"ytlrc", &lyrics.ytlrc},
    };
    for (const auto &[key, out] : fields) {
        const auto res = lyricText(root, key);
        if (!res) return Result<SongLyrics>::failure(res.error);
        *out = *res.value;
    }

    JsonReader flags(root);
    lyrics.pureMusic = flags.boolean("pureMusic") || flags.boolean("nolyric");
    lyrics.uncollected = flags.boolean("uncollected");
    if (!flags.ok()) return parseFailure<SongLyrics>(QString::fromLatin1(LyricsPath), flags, QStringLiteral("pureMusic/nolyric/uncollected"));
    return Result<SongLyrics>::success(std::move(lyrics));
}

} // namespace ncm::sdk
