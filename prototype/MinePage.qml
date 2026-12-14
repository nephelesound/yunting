// 我的页：我的音乐 + 最近播放 + 收藏切换
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ScreenFrame {
    id: page
    currentPivot: "mine"; kept: ["collection"]
    property real currentId; property string collection: "playlists"
    signal entryOpened(string key); signal playlistOpened(int index); signal recentActivated(int index)
    signal allPlaylistsRequested(); signal allSavedRequested(string kind)

    readonly property var saved: page.collection === "playlists" ? ({ items: [], count: 0, pending: false, failed: false, key: "" }) : Source.saved(page.collection)
    readonly property var collectionItems: page.collection === "playlists" ? Source.myPlaylists : page.collection === "mvs" ? page.saved.items.filter(m => m.kind === "mv") : page.saved.items
    readonly property int collectionCount: page.collection === "playlists" ? Source.myPlaylists.length : page.saved.count || 0
    function caption(item) {
        if (page.collection === "playlists") return item.owned ? (item.count > 0 ? item.count + " 首" : "空歌单") : "收藏的歌单";
        if (page.collection === "artists") return item.albums > 0 ? item.albums + " 张专辑" : "";
        return item.artist || "";
    }

    readonly property int textBlock: Tokens.space2 + Tokens.height12
    readonly property int headerBlock: Tokens.height10 + Tokens.space3
    readonly property int tileByHeight: Math.floor((body.height - Tokens.space6 - 2 * headerBlock - 2 * textBlock) / 2 / Tokens.space2) * Tokens.space2
    readonly property int columns: Math.max(6, Math.ceil((body.width + Tokens.space2) / (page.tileByHeight + Tokens.space2)))
    readonly property int tile: Math.floor((body.width - (columns - 1) * Tokens.space2) / columns)
    readonly property int recentRows: Math.max(1, Math.floor((page.tile + page.textBlock + Tokens.space2) / (Tokens.trackRow + Tokens.space2)))
    readonly property var cloud: Source.cloudHeader()
    readonly property var recentTracks: Source.recentSlice(page.recentRows)
    readonly property int recentTotal: Source.recentTotal()
    readonly property var entries: [
        { key: "liked", title: "我喜欢的音乐", cover: Source.list("liked").cover, symbol: "love-symbolic", caption: Source.likedCount > 0 ? Source.likedCount + " 首" : "还没有红心歌曲" },
        { key: "cloud", title: "音乐云盘", symbol: "folder-cloud-symbolic",
          caption: page.cloud.count === 0 ? "还没有上传的歌" : page.cloud.maxSize > 0 ? page.cloud.count + " 首  已用 " + Source.fileSize(page.cloud.size) + " / " + Source.fileSize(page.cloud.maxSize) : page.cloud.count + " 首" },
    ].concat(Source.downloads ? [{ key: "downloads", title: "本地下载", symbol: "folder-download-symbolic", caption: Source.downloaded.length > 0 ? Source.downloaded.length + " 首" : "还没有下载的歌" }] : [])

    ColumnLayout {
        id: body; anchors.fill: parent; anchors.leftMargin: Tokens.pageMargin; anchors.rightMargin: Tokens.pageMargin; anchors.bottomMargin: Tokens.space6; spacing: Tokens.space6

        RowLayout {
            Layout.fillWidth: true; spacing: Tokens.space2
            ColumnLayout {
                readonly property int gridWidth: page.entries.length * (page.tile + Tokens.space2) - Tokens.space2
                Layout.alignment: Qt.AlignTop; Layout.fillWidth: false; Layout.preferredWidth: gridWidth; Layout.maximumWidth: gridWidth; spacing: 0
                GroupHeader { text: "我的音乐" }
                Row {
                    spacing: Tokens.space2
                    Repeater { model: page.entries; delegate: MediaTile { required property var modelData; width: page.tile; title: modelData.title; caption: modelData.caption; cover: modelData.cover || ""; symbol: modelData.symbol; onClicked: page.entryOpened(modelData.key) } }
                }
            }
            ColumnLayout {
                Layout.alignment: Qt.AlignTop; Layout.fillWidth: true; spacing: 0
                GroupHeader { text: "最近播放"; actionText: page.recentTotal > 0 ? "全部 " + page.recentTotal + " 首" : ""; onActionTriggered: page.entryOpened("recent") }
                Repeater { model: page.recentTracks; delegate: TrackTile { Layout.fillWidth: true; Layout.bottomMargin: Tokens.space2; hangingMarker: false; current: modelData.id === page.currentId; onActivated: index => page.recentActivated(index) } }
                Label { visible: page.recentTracks.length === 0; text: "还没有播放记录"; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            }
        }

        ColumnLayout {
            spacing: 0
            GroupHeader {
                pivots: [{ key: "playlists", text: "歌单" }, { key: "artists", text: "歌手" }, { key: "albums", text: "专辑" }, { key: "mvs", text: "MV" }]
                current: page.collection; onPivotActivated: key => page.collection = key
                actionText: page.collectionCount > 0 ? "全部 " + page.collectionCount + " 个" : page.collection === "playlists" ? "新建歌单" : ""
                onActionTriggered: page.collection !== "playlists" ? page.allSavedRequested(page.collection) : Source.myPlaylists.length > 0 ? page.allPlaylistsRequested() : Actions.newPlaylistRequested()
            }
            Row {
                spacing: Tokens.space2
                Repeater {
                    model: page.collectionItems.slice(0, page.columns)
                    delegate: MediaTile {
                        required property var modelData; required property int index; width: page.tile; title: modelData.name; caption: page.caption(modelData); cover: modelData.cover; round: page.collection === "artists"
                        onClicked: page.collection === "playlists" ? page.playlistOpened(index) : page.collection === "artists" ? Actions.openArtist(modelData.id) : page.collection === "albums" ? Actions.openAlbum(modelData.id) : Actions.openMv(modelData.id)
                        onMenuRequested: if (page.collection === "playlists") Actions.playlistMenuRequested(modelData)
                    }
                }
            }
            Label {
                visible: page.collectionItems.length === 0
                text: page.collection === "playlists" ? "还没有创建或收藏的歌单" : page.saved.pending ? "正在取回…" : page.saved.failed ? "没取到，点此重试"
                    : { artists: "还没有关注的歌手", albums: "还没有收藏的专辑", mvs: "还没有收藏的 MV" }[page.collection]
                font.pixelSize: Tokens.textSm; font.underline: page.saved.failed && savedRetry.hovered; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                HoverHandler { id: savedRetry; enabled: page.saved.failed; cursorShape: Qt.PointingHandCursor }
                TapHandler { enabled: page.saved.failed; onTapped: Source.retryKey(page.saved.key) }
            }
        }
        Item { Layout.fillHeight: true }
    }
}
