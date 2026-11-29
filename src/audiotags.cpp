#include "audiotags.h"

#include <taglib/fileref.h>
#include <taglib/tfilestream.h>
#include <taglib/tpropertymap.h>
#include <taglib/tvariant.h>

namespace {
TagLib::String toTagString(const QString &text)
{
    return TagLib::String(text.toStdString(), TagLib::String::UTF8);
}

TagLib::String imageMimeType(const QByteArray &image)
{
    return image.startsWith("\x89PNG") ? TagLib::String("image/png") : TagLib::String("image/jpeg");
}
} // namespace

bool writeTrackTags(const QString &path, const TrackTags &tags)
{
    TagLib::FileStream stream(path.toLocal8Bit().constData());
    if (!stream.isOpen() || stream.readOnly())
        return false;
    // 从流打开时 TagLib 先按名字、再按内容识别格式；.part 名字认不出，内容可以
    TagLib::FileRef file(&stream, false);
    if (file.isNull() || !file.tag())
        return false;

    TagLib::Tag *tag = file.tag();
    tag->setTitle(toTagString(tags.title));
    tag->setArtist(toTagString(tags.artist));
    tag->setAlbum(toTagString(tags.album));
    // PICTURE 是 TagLib 跨格式的封面接口：ID3v2 的 APIC、FLAC 的 PICTURE 块、MP4 的 covr 都走它
    if (!tags.cover.isEmpty()) {
        file.setComplexProperties("PICTURE", {{
            {"data", TagLib::ByteVector(tags.cover.constData(), static_cast<unsigned>(tags.cover.size()))},
            {"mimeType", imageMimeType(tags.cover)},
            {"pictureType", "Front Cover"},
            {"description", ""},
        }});
    }
    return file.save();
}
