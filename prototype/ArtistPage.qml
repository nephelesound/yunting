// 歌手页：左侧详情与主动作，右侧歌曲/专辑切换
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

ScreenFrame {
    id: page
    scroller: page.pane === "songs" ? tracks : albums
    kept: ["pane"]; background: PageAmbience { cover: page.artist.cover || "" }

    property real artistId; property real currentId; property bool vip; property string pane: "songs"
    signal activated(int index); signal playAllRequested(); signal shuffleRequested(); signal followToggled(real id, bool followed)

    readonly property var artist: Source.artist(page.artistId)
    readonly property bool followed: page.artist.followed === true
    readonly property var songs: Source.artistSongs.owner === page.artistId ? Source.artistSongs.items : page.artist.tracks
    readonly property var paging: Source.artistSongs.owner === page.artistId ? Source.artistSongs : null
    heading: page.artist.name

    RowLayout {
        anchors.fill: parent; anchors.leftMargin: Tokens.pageMargin; spacing: Tokens.space6

        ColumnLayout {
            Layout.alignment: Qt.AlignTop; Layout.preferredWidth: Tokens.trackColumn; Layout.maximumWidth: Tokens.trackColumn; spacing: 0
            Cover { Layout.preferredWidth: Tokens.trackColumn; Layout.preferredHeight: Tokens.trackColumn; source: page.artist.cover; pixelSize: 560; radius: Tokens.trackColumn / 2 }
            Facts { Layout.fillWidth: true; Layout.topMargin: Tokens.space4; items: (page.artist.musicSize > 0 ? [{ value: String(page.artist.musicSize), label: "首单曲" }] : []).concat(page.artist.albumSize > 0 ? [{ value: String(page.artist.albumSize), label: "张专辑" }] : []) }
            Blurb { Layout.fillWidth: true; Layout.topMargin: Tokens.space2; title: page.artist.name; text: page.artist.alias && !page.artist.description.includes(page.artist.alias) ? page.artist.alias + "。" + page.artist.description : page.artist.description }
            RowLayout {
                Layout.topMargin: Tokens.space4; spacing: Tokens.space2
                AccentButton { enabled: page.songs.length > 0; icon.name: "media-playback-start"; text: "播放"; onClicked: page.playAllRequested() }
                IconButton { enabled: page.songs.length > 1; icon.name: "media-playlist-shuffle"; text: "随机播放"; onClicked: page.shuffleRequested() }
                Button { objectName: "artistFollowButton"; enabled: page.artist.name.length > 0; implicitHeight: Tokens.height8; flat: true; icon.name: page.followed ? "bookmark-remove" : "bookmark-new"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm; text: page.followed ? "已关注" : "关注"; onClicked: page.followToggled(page.artistId, !page.followed) }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: Tokens.space3
            Pivot { items: [{ key: "songs", text: page.artist.musicSize > 0 ? "歌曲 " + page.artist.musicSize : "歌曲" }, { key: "albums", text: page.artist.albums.length > 0 ? "专辑 " + page.artist.albums.length : "专辑" }]; current: page.pane; onActivated: key => page.pane = key }
            ListView {
                id: tracks; visible: page.pane === "songs"; Layout.fillWidth: true; Layout.fillHeight: true
                rightMargin: Tokens.pageMargin; bottomMargin: Tokens.space6; spacing: Tokens.space2
                clip: true; cacheBuffer: 960; reuseItems: true; boundsBehavior: Flickable.StopAtBounds
                model: songsFeed.model; currentIndex: -1; ScrollBar.vertical: AppScrollBar {}
                GrowingModel { id: songsFeed; values: page.songs } WheelScroll { flickable: tracks }
                LocateCurrent { parent: tracks; view: tracks; index: page.currentId > 0 ? page.songs.findIndex(t => t.id === page.currentId) : -1 }
                onAtYEndChanged: if (atYEnd && page.artist.tracks.length > 0) Source.moreArtistSongs(page.artistId, page.artist.tracks)
                footer: PagingFooter { width: ListView.view.width - ListView.view.rightMargin; paging: page.paging; loadingText: "正在取回更多歌曲…"; doneText: "已经是全部 " + page.songs.length + " 首"; onRetryRequested: Source.moreArtistSongs(page.artistId, page.artist.tracks) }
                delegate: TrackTile { modelData: page.songs[index] || ({ id: 0, name: "", artist: "", dur: 0, fee: 0, cover: "" }); width: tracks.width - tracks.rightMargin; ranked: false; current: modelData.id === page.currentId; locked: Format.blockedBy(modelData, page.vip) !== ""; onActivated: index => page.activated(index) }
                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent; width: parent.width - 2 * Tokens.pageMargin; visible: tracks.count === 0; icon.name: "view-media-artist"
                    text: page.artist.failed ? "歌手的歌取不到，点此重试" : Source.live ? "正在取回歌手的歌…" : "这位歌手的歌还没取到"
                    HoverHandler { enabled: page.artist.failed === true; cursorShape: Qt.PointingHandCursor }
                    TapHandler { enabled: page.artist.failed === true; onTapped: Source.retryKey("artist:" + page.artistId) }
                }
            }
            GridView {
                id: albums; visible: page.pane === "albums"; Layout.fillWidth: true; Layout.fillHeight: true
                readonly property int usable: width - Tokens.pageMargin
                readonly property int columns: Math.max(1, Math.floor((usable + Tokens.space4) / (Tokens.tileLg + Tokens.space4)))
                cellWidth: (usable + Tokens.space4) / columns; cellHeight: cellWidth - Tokens.space4 + Tokens.space2 + Tokens.height12 + Tokens.space4
                bottomMargin: Tokens.space6; clip: true; cacheBuffer: 960; reuseItems: true; currentIndex: -1; boundsBehavior: Flickable.StopAtBounds
                model: page.artist.albums; ScrollBar.vertical: AppScrollBar {} WheelScroll { flickable: albums }
                delegate: MediaTile { required property var modelData; width: albums.cellWidth - Tokens.space4; title: modelData.name; cover: modelData.cover; caption: [modelData.year > 0 ? modelData.year : "", modelData.count > 0 ? modelData.count + " 首" : ""].filter(s => s !== "").join("  "); onClicked: Actions.openAlbum(modelData.id) }
                Kirigami.PlaceholderMessage { anchors.centerIn: parent; width: parent.width - Tokens.pageMargin; visible: albums.count === 0; icon.name: "view-media-album-cover"; text: page.artist.name === "" && Source.live ? "正在取回专辑…" : "还没有专辑" }
            }
        }
    }
}
