// 排行榜 / 新歌 / 新碟 / 精品歌单 / MV / 播客发现页
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ScreenFrame {
    id: page
    kept: ["pane", "category"]
    scroller: page.pane === "newSongs" || page.pane === "programs" ? songList : page.pane === "charts" ? charts : grid
    property real currentId; property string pane: "charts"; property string category: "全部"
    signal toplistOpened(int index); signal trackActivated(int index)
    heading: "发现"; parentText: "推荐"

    readonly property var songs: page.pane === "newSongs" ? Source.discover("newSongs") : page.pane === "programs" ? Source.discover("recommendedPrograms") : null
    readonly property var tiles: page.pane === "newAlbums" ? Source.discover("newAlbums") : page.pane === "mvs" ? Source.discover("recommendedMvs") : page.pane === "highquality" ? Source.highquality(page.category) : null
    readonly property var tags: page.pane === "highquality" ? Source.discover("highqualityTags").items : []
    readonly property int pivotBlock: Tokens.height10 + Tokens.space3
    readonly property var official: Source.toplists.filter(t => t.preview.length > 0)
    readonly property var others: Source.toplists.filter(t => t.preview.length === 0)
    readonly property int pitch: Tokens.trackRow + Tokens.space2
    readonly property int headerHeight: Tokens.height10 + Tokens.space3
    readonly property int moreWidth: 4 * (Tokens.tileSm + Tokens.space2) - Tokens.space2
    readonly property bool wide: body.width >= 2 * (2 * Tokens.tileLg) + Tokens.space2 + Tokens.space6 + page.moreWidth
    readonly property int officialColumns: page.wide ? 2 : 1
    readonly property int moreColumns: page.wide ? 4 : 2
    readonly property int bandRows: Math.max(1, Math.ceil(page.official.length / page.officialColumns), Math.ceil(page.others.length / page.moreColumns))
    readonly property int bandHeight: 2 * page.bandRows * page.pitch - Tokens.space2
    readonly property int hotRows: Math.max(0, Math.floor((charts.height - Tokens.space6 - page.headerHeight - page.bandHeight - Tokens.space6 - page.headerHeight + Tokens.space2) / page.pitch))
    readonly property int hotColumns: Math.max(1, Math.min(3, Math.floor((body.width + Tokens.space6) / (Tokens.trackColumn + Tokens.space6))))

    Pivot {
        x: Tokens.pageMargin; current: page.pane; onActivated: key => page.pane = key
        items: [{ key: "charts", text: "排行榜" }, { key: "newSongs", text: "新歌" }, { key: "newAlbums", text: "新碟" }, { key: "highquality", text: "精品歌单" }, { key: "mvs", text: "MV" }, { key: "programs", text: "播客" }]
    }

    ListView {
        id: songList; visible: page.songs !== null
        anchors.fill: parent; anchors.topMargin: page.pivotBlock; anchors.leftMargin: Tokens.pageMargin
        rightMargin: Tokens.pageMargin; bottomMargin: Tokens.space6; spacing: Tokens.space2
        clip: true; cacheBuffer: 960; reuseItems: true; currentIndex: -1; boundsBehavior: Flickable.StopAtBounds
        model: page.songs ? page.songs.items : []; ScrollBar.vertical: AppScrollBar {} WheelScroll { flickable: songList }
        delegate: TrackTile { width: songList.width - songList.rightMargin; current: modelData.id === page.currentId; onActivated: index => Actions.play(page.songs.items, index) }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent; width: parent.width - Tokens.pageMargin; visible: songList.count === 0
            text: page.songs && page.songs.pending ? "正在取回…" : page.songs && page.songs.failed ? "没取到" : !Source.live ? "原型数据里没有这一栏" : page.pane === "programs" ? "暂时没有推荐的节目" : "暂时没有新歌"
            helpfulAction: Kirigami.Action { enabled: page.songs !== null && page.songs.failed; text: "重试"; icon.name: "view-refresh"; onTriggered: Source.retryKey(page.pane === "programs" ? "discover:programs" : "discover:newSongs") }
        }
    }

    ColumnLayout {
        visible: page.tiles !== null; anchors.fill: parent; anchors.topMargin: page.pivotBlock; anchors.leftMargin: Tokens.pageMargin; spacing: Tokens.space3
        Pivot {
            visible: page.pane === "highquality" && page.tags.length > 0
            items: [{ key: "全部", text: "全部" }].concat(page.tags.filter(t => t.hot).concat(page.tags.filter(t => !t.hot)).slice(0, 11).map(t => ({ key: t.name, text: t.name })))
            current: page.category; rowHeight: Tokens.height8; fontSize: Tokens.textBase; spacing: Tokens.space4; onActivated: key => page.category = key
        }
        TileGrid {
            id: grid; Layout.fillWidth: true; Layout.fillHeight: true; list: page.tiles
            captionOf: item => page.pane === "highquality" ? (item.count > 0 ? item.count + " 首" : "") : item.artist || ""
            emptyIcon: "media-optical-audio"; emptyText: !Source.live ? "原型数据里没有这一栏" : "这里暂时是空的"
            onOpened: item => page.pane === "newAlbums" ? Actions.openAlbum(item.id) : page.pane === "mvs" ? Actions.openMv(item.id) : Actions.openPlaylist(item.id)
            onMenuRequested: item => { if (page.pane === "highquality") Actions.playlistMenuRequested(item); }
        }
    }

    Flickable {
        id: charts; visible: page.pane === "charts"; anchors.fill: parent; anchors.topMargin: page.pivotBlock
        contentHeight: body.implicitHeight + Tokens.space6; clip: true; boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: AppScrollBar {} WheelScroll { flickable: charts }
        ColumnLayout {
            id: body; x: Tokens.pageMargin; width: charts.width - 2 * Tokens.pageMargin; spacing: Tokens.space6
            RowLayout {
                objectName: "chartsBand"; Layout.fillWidth: true; Layout.preferredHeight: page.headerHeight + page.bandHeight; spacing: Tokens.space6
                ColumnLayout {
                    Layout.fillWidth: true; Layout.alignment: Qt.AlignTop; spacing: 0; GroupHeader { text: "官方榜" }
                    GridLayout {
                        Layout.fillWidth: true; columns: page.officialColumns; columnSpacing: Tokens.space2; rowSpacing: Tokens.space2
                        Repeater { model: page.official; delegate: ChartCard { required property var modelData; Layout.fillWidth: true; Layout.preferredWidth: 1; chart: modelData; onClicked: page.toplistOpened(Source.toplists.indexOf(modelData)) } }
                    }
                }
                ColumnLayout {
                    readonly property int gridWidth: page.moreColumns * (Tokens.tileSm + Tokens.space2) - Tokens.space2
                    Layout.alignment: Qt.AlignTop; Layout.fillWidth: false; Layout.preferredWidth: gridWidth; Layout.maximumWidth: gridWidth; spacing: 0
                    GroupHeader { text: "更多榜单" }
                    Grid { columns: page.moreColumns; spacing: Tokens.space2; Repeater { model: page.others; delegate: CoverTile { required property var modelData; width: Tokens.tileSm; height: Tokens.tileSm; cover: modelData.cover; name: modelData.name; detail: modelData.update; onClicked: page.toplistOpened(Source.toplists.indexOf(modelData)) } } }
                }
            }
            ColumnLayout {
                objectName: "hotBand"; Layout.fillWidth: true; visible: page.hotRows > 0; spacing: 0
                GroupHeader { text: Source.hotChart.name; actionText: "全部 " + Source.hotChart.count + " 首"; onActionTriggered: Actions.openPlaylist(Source.d.playlist.id) }
                Grid {
                    id: hot; readonly property int tileWidth: Math.floor((body.width - (page.hotColumns - 1) * Tokens.space6) / page.hotColumns)
                    rows: page.hotRows; flow: Grid.TopToBottom; rowSpacing: Tokens.space2; columnSpacing: Tokens.space6
                    Repeater { model: Source.hotChart.tracks.slice(0, page.hotRows * page.hotColumns); delegate: TrackTile { width: hot.tileWidth; ranked: true; current: modelData.id === page.currentId; onActivated: index => page.trackActivated(index) } }
                }
            }
        }
    }
}
