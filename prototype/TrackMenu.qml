// 曲目右键 / 「更多」菜单
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import "Format.js" as Format

Menu {
    id: trackMenu
    required property var player; property bool loggedIn; property var track: null; property var context: ({})
    signal loginRequested(); signal newPlaylistRequested(var track); signal addRequested(var playlist, var track)
    signal removeRequested(real playlistId, var track); signal copied(); signal shareRequested(var track)

    function show(track, context) { trackMenu.track = track; trackMenu.context = context; trackMenu.popup(); }
    readonly property bool liked: trackMenu.track !== null && Source.isLiked(trackMenu.track.id)
    function shorten(text) { return text.length > 24 ? text.slice(0, 23) + "…" : text; }
    function indexOfItem(item) { for (let i = 0; i < trackMenu.count; ++i) if (trackMenu.itemAt(i) === item) return i; return trackMenu.count; }

    MenuItem { icon.name: "media-playlist-play"; text: "下一首播放"; onTriggered: trackMenu.player.playNext(trackMenu.track) }
    MenuItem { icon.name: "media-playlist-append"; text: "加入播放队列"; onTriggered: trackMenu.player.enqueue(trackMenu.track) }
    MenuSeparator {}
    MenuItem { icon.name: trackMenu.liked ? "" : "love-symbolic"; icon.source: trackMenu.liked ? Tokens.likedIcon : ""; text: trackMenu.liked ? "取消喜欢" : "喜欢"; onTriggered: Actions.toggleLike(trackMenu.track) }
    Menu {
        id: addTo; title: "添加到歌单"; icon.name: "list-add"
        MenuItem { visible: !trackMenu.loggedIn; height: visible ? implicitHeight : 0; icon.name: "view-barcode-qr"; text: "登录后可添加到歌单…"; onTriggered: trackMenu.loginRequested() }
        Instantiator {
            model: trackMenu.loggedIn ? Source.addableLists : []
            delegate: MenuItem { required property var modelData; text: trackMenu.shorten(modelData.name); onTriggered: trackMenu.addRequested(modelData, trackMenu.track) }
            onObjectAdded: (index, object) => addTo.insertItem(index, object); onObjectRemoved: (index, object) => addTo.removeItem(object)
        }
        MenuSeparator { visible: trackMenu.loggedIn && Source.addableLists.length > 0 }
        MenuItem { visible: trackMenu.loggedIn; height: visible ? implicitHeight : 0; icon.name: "document-new"; text: "新建歌单…"; onTriggered: trackMenu.newPlaylistRequested(trackMenu.track) }
    }
    MenuItem { visible: (trackMenu.context.playlistId || 0) > 0; height: visible ? implicitHeight : 0; icon.name: "list-remove"; text: "从这个歌单中移除"; onTriggered: trackMenu.removeRequested(trackMenu.context.playlistId, trackMenu.track) }
    MenuItem {
        id: downloadItem
        readonly property real songId: trackMenu.track ? trackMenu.track.id : 0
        readonly property string phase: downloadItem.songId > 0 ? Source.downloadState(downloadItem.songId) : "none"
        visible: Source.downloads !== null && trackMenu.loggedIn && downloadItem.songId > 0; height: visible ? implicitHeight : 0
        icon.name: downloadItem.phase === "done" ? "edit-delete" : downloadItem.phase === "active" ? "dialog-cancel" : "download"
        text: downloadItem.phase === "done" ? "删除下载" : downloadItem.phase === "active" ? "正在下载 " + Math.round((Source.downloading[downloadItem.songId] || 0) * 100) + "%（点此取消）" : "下载"
        onTriggered: {
            if (downloadItem.phase === "done") Source.removeDownload(downloadItem.songId);
            else if (downloadItem.phase === "active") Source.cancelDownload(downloadItem.songId);
            else { const q = trackMenu.player.engine.quality; Source.download(trackMenu.track, q === "auto" ? "lossless" : q); }
        }
    }
    MenuSeparator {}
    Instantiator {
        model: Format.artistLinks(trackMenu.track).filter(a => a.artistId > 0)
        delegate: MenuItem { required property var modelData; icon.name: "view-media-artist"; text: "歌手：" + trackMenu.shorten(modelData.text); onTriggered: Actions.openArtist(modelData.artistId) }
        onObjectAdded: (index, object) => trackMenu.insertItem(trackMenu.indexOfItem(albumItem), object); onObjectRemoved: (index, object) => trackMenu.removeItem(object)
    }
    MenuItem { id: albumItem; enabled: trackMenu.track !== null && (trackMenu.track.albumId || 0) > 0; icon.name: "view-media-album-cover"; text: trackMenu.track && trackMenu.track.album ? "专辑：" + trackMenu.shorten(trackMenu.track.album) : "专辑"; onTriggered: Actions.openAlbum(trackMenu.track.albumId) }
    MenuItem { visible: trackMenu.track !== null && (trackMenu.track.mv || 0) > 0; height: visible ? implicitHeight : 0; icon.name: "video-symbolic"; text: "播放 MV"; onTriggered: Actions.openMv(trackMenu.track.mv) }
    MenuItem { icon.name: "document-share"; text: "分享…"; onTriggered: trackMenu.shareRequested(trackMenu.track) }
    MenuItem { icon.name: "edit-copy"; text: "复制歌曲链接"; onTriggered: { Clipboard.copy(Source.shareUrl("song", trackMenu.track.id)); trackMenu.copied(); } }
}
