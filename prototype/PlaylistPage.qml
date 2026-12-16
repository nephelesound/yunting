// Playlist / chart / album / daily / radio list screen: fixed info pane + track list or comments.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

ScreenFrame {
    id: page
    scroller: page.pane === "comments" && page.commentThread !== null ? comments : tracks
    background: PageAmbience { cover: page.list.cover }

    property var list; property real currentId; property bool vip; property string listKey
    property bool reordering: false; property string pane: "tracks"; property string filter: ""
    kept: ["pane", "listKey", "filter"]
    readonly property string trackListKey: (page.list && page.list.trackListKey) || ""
    property var _liveTracks: null
    onTrackListKeyChanged: {
        if (page._liveTracks) { page._liveTracks.destroy(); page._liveTracks = null; }
        if (page.trackListKey !== "") { page._liveTracks = Source.createTrackList(page.trackListKey, page); if (page._liveTracks) page._liveTracks.filter = page.reordering ? "" : page.filter; }
    }
    onFilterChanged: if (page._liveTracks) page._liveTracks.filter = page.reordering ? "" : page.filter
    readonly property bool filterable: !page.list.paging && page.totalCount > 0
    readonly property var filterWords: !page._liveTracks && page.filterable ? page.filter.toLowerCase().split(/\s+/).filter(w => w !== "") : []
    readonly property var filteredIndices: {
        if (page._liveTracks || page.filterWords.length === 0) return null;
        const indices = [];
        page.list.tracks.forEach((t, i) => { const text = [t.name, t.alias, t.artist, t.album].join("\n").toLowerCase(); if (page.filterWords.every(w => text.includes(w))) indices.push(i); });
        return indices;
    }
    readonly property var shownTracks: page._liveTracks ? [] : (page.filteredIndices ? page.filteredIndices.map(i => page.list.tracks[i]) : page.list.tracks || [])
    readonly property int trackCount: page._liveTracks ? page._liveTracks.count : page.shownTracks.length
    readonly property int totalCount: page._liveTracks ? page._liveTracks.fullCount : (page.list.tracks || []).length
    function activeTracks() { return page._liveTracks ? page._liveTracks.shownTracks() : page.shownTracks; }
    findsInPage: filterField.visible && filterField.enabled
    onReorderingChanged: { if (page.reordering) page.filter = ""; if (page._liveTracks) page._liveTracks.filter = page.reordering ? "" : page.filter; }
    readonly property var commentThread: (page.list.listId || 0) > 0 && !page.list.isAlbum && !page.list.paging ? Source.commentThread("playlist", page.list.listId) : null
    readonly property int commentCount: page.commentThread ? Source.commentTotal(page.commentThread) : 0

    signal activated(int index); signal playAllRequested(); signal shuffleRequested()
    signal renameRequested(real id, string name); signal describeRequested(real id, string description)
    signal deleteRequested(real id, string name); signal privacyToggled(real id, bool makePrivate)
    signal tagsRequested(real id, var tags); signal subscribeToggled(var playlist, bool subscribed)
    signal albumSubscriptionToggled(real id, bool subscribed); signal shareRequested(string kind, real id, string title, string cover)

    readonly property bool hasListActions: (page.list.listId || 0) > 0 && page.loggedIn
    readonly property real shareId: page.list.isAlbum ? (page.list.albumId || 0) : (page.list.listId || 0)
    function share() { page.shareRequested(page.list.isAlbum ? "album" : "playlist", page.shareId, page.list.heading, page.list.cover); }
    readonly property bool canReorder: page.loggedIn && (page.list.owned || false) && (page.list.listId || 0) > 0 && page.totalCount > 1
    heading: page.list.heading

    component FlatBtn: Button { implicitHeight: Tokens.height8; flat: true; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm }

    RowLayout {
        anchors.fill: parent; anchors.leftMargin: Tokens.pageMargin; spacing: Tokens.space6

        ColumnLayout {
            Layout.alignment: Qt.AlignTop; Layout.preferredWidth: Tokens.trackColumn; Layout.maximumWidth: Tokens.trackColumn; spacing: 0
            Cover { Layout.preferredWidth: Tokens.trackColumn; Layout.preferredHeight: Tokens.trackColumn; source: page.list.cover; pixelSize: 560 }
            Facts { Layout.fillWidth: true; Layout.topMargin: Tokens.space4; items: page.listKey === "liked" ? [Source.songs(Source.likedCount)] : page.list.facts }
            Label { objectName: "listMeta"; readonly property var parts: (page.list.privateList ? ["私密歌单"] : []).concat(page.list.tags || []); visible: parts.length > 0; Layout.fillWidth: true; Layout.topMargin: Tokens.space1; text: parts.join(" · "); font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight }
            Blurb { Layout.fillWidth: true; Layout.topMargin: Tokens.space2; text: page.list.description || ""; title: page.list.heading }

            RowLayout {
                objectName: "listActions"; Layout.topMargin: Tokens.space4; spacing: Tokens.space2
                AccentButton { enabled: page.trackCount > 0; icon.name: "media-playback-start"; text: "播放"; onClicked: page.playAllRequested() }
                IconButton { enabled: page.trackCount > 1; icon.name: "media-playlist-shuffle"; text: "随机播放"; onClicked: page.shuffleRequested() }
                FlatBtn { visible: page.list.isAlbum || false; icon.name: page.list.subscribed ? "bookmark-remove" : "bookmark-new"; text: page.list.subscribed ? "已收藏" : "收藏"; onClicked: page.albumSubscriptionToggled(page.list.albumId, !page.list.subscribed) }
                FlatBtn { visible: page.canReorder; icon.name: page.reordering ? "dialog-ok" : "view-sort-ascending"; text: page.reordering ? "完成" : "排序"; onClicked: page.reordering = !page.reordering }
                FlatBtn { objectName: "cloudUpload"; visible: page.list.uploadable || false; enabled: Source.cloudUpload === null; icon.name: "cloud-upload"; text: "上传"; onClicked: uploadDialog.open() }
                FileDialog { id: uploadDialog; title: "上传到云盘"; nameFilters: ["音频文件 (*.mp3 *.flac *.m4a *.aac *.ogg *.opus *.wav *.ape *.wma)"]; onAccepted: Source.uploadToCloud(selectedFile) }
                FlatBtn { objectName: "downloadFolder"; visible: String(page.list.folder || "") !== ""; icon.name: "folder-open"; text: "文件夹"; onClicked: folderMenu.popup(this, 0, height) }
                Menu {
                    id: folderMenu
                    MenuItem { enabled: page.totalCount > 0; icon.name: "folder-open"; text: "打开文件夹"; onTriggered: Qt.openUrlExternally(page.list.folder) }
                    MenuItem { icon.name: "document-open-folder"; text: "更改文件夹…"; onTriggered: folderDialog.open() }
                }
                FolderDialog { id: folderDialog; title: "下载的歌存到哪里"; currentFolder: page.list.folder || ""; onAccepted: Source.setDownloadFolder(selectedFolder) }
                IconButton { objectName: "shareList"; visible: page.shareId > 0 && !page.hasListActions; icon.name: "document-share"; text: "分享"; onClicked: page.share() }
                IconButton { visible: page.hasListActions; icon.name: "overflow-menu"; text: "更多"; onClicked: listMenu.popup(this, 0, height) }
                Menu {
                    id: listMenu
                    MenuItem { icon.name: "document-share"; text: "分享…"; onTriggered: page.share() }
                    MenuItem { visible: page.list.owned || false; height: visible ? implicitHeight : 0; icon.name: "edit-rename"; text: "重命名…"; onTriggered: page.renameRequested(page.list.listId, page.list.heading) }
                    MenuItem { visible: page.list.owned || false; height: visible ? implicitHeight : 0; icon.name: "document-edit"; text: "编辑简介…"; onTriggered: page.describeRequested(page.list.listId, page.list.description || "") }
                    MenuItem { visible: page.list.owned || false; height: visible ? implicitHeight : 0; icon.name: "tag"; text: "编辑标签…"; onTriggered: page.tagsRequested(page.list.listId, page.list.tags || []) }
                    MenuItem { visible: page.list.owned || false; height: visible ? implicitHeight : 0; icon.name: page.list.privateList ? "view-visible" : "view-private"; text: page.list.privateList ? "设为公开歌单" : "设为私密歌单"; onTriggered: page.privacyToggled(page.list.listId, !page.list.privateList) }
                    MenuItem { visible: page.list.owned || false; height: visible ? implicitHeight : 0; icon.name: "edit-delete"; text: "删除歌单…"; onTriggered: page.deleteRequested(page.list.listId, page.list.heading) }
                    MenuItem { visible: !(page.list.owned || false); height: visible ? implicitHeight : 0; icon.name: page.list.subscribed ? "bookmark-remove" : "bookmark-new"; text: page.list.subscribed ? "取消收藏" : "收藏歌单"; onTriggered: page.subscribeToggled(page.list.card, !page.list.subscribed) }
                }
            }

            ColumnLayout {
                id: uploadRow; objectName: "cloudUploadProgress"; readonly property var upload: Source.cloudUpload
                readonly property real fraction: upload && upload.total > 0 ? upload.sent / upload.total : 0
                visible: (page.list.uploadable || false) && upload !== null; Layout.fillWidth: true; Layout.topMargin: Tokens.space3; spacing: Tokens.space1
                Label { Layout.fillWidth: true; readonly property int percent: Math.floor(100 * uploadRow.fraction); text: uploadRow.upload ? "正在上传「" + uploadRow.upload.name + "」" + (percent > 0 ? "  " + percent + "%" : "") : ""; font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; elide: Text.ElideMiddle }
                RowLayout {
                    Layout.fillWidth: true; spacing: Tokens.space2
                    ProgressBar { Layout.fillWidth: true; from: 0; to: 1; indeterminate: uploadRow.fraction <= 0; value: uploadRow.fraction }
                    Button { implicitHeight: Tokens.height8; flat: true; text: "取消"; font.pixelSize: Tokens.textSm; onClicked: Source.cancelCloudUpload() }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: Tokens.space3

            GridLayout {
                id: listBar
                readonly property bool crowded: listBar.width < (tracksPivot.visible ? tracksPivot.implicitWidth + listBar.columnSpacing : 0) + (days.visible ? days.implicitWidth + listBar.columnSpacing : 0) + Tokens.tileLg
                visible: page.commentThread !== null || (page.list.days || []).length > 1 || page.filterable
                Layout.fillWidth: true; Layout.maximumWidth: Number.POSITIVE_INFINITY; Layout.rightMargin: Tokens.pageMargin
                columns: listBar.crowded ? 1 : 4; columnSpacing: Tokens.space4; rowSpacing: Tokens.space2

                Pivot { id: tracksPivot; visible: page.commentThread !== null; current: page.pane; onActivated: key => page.pane = key; items: [{ key: "tracks", text: "曲目" }, { key: "comments", text: page.commentCount > 0 ? "评论 " + Format.count(page.commentCount) : "评论" }] }
                Pivot { id: days; objectName: "dailyDays"; visible: (page.list.days || []).length > 1; items: page.list.days || []; current: page.listKey; rowHeight: Tokens.height8; fontSize: Tokens.textBase; spacing: Tokens.space4; onActivated: key => page.listKey = key }
                Item { visible: !listBar.crowded; Layout.fillWidth: true }
                Kirigami.SearchField {
                    id: filterField; objectName: "listFilter"; readonly property bool open: filterField.activeFocus || filterField.text !== ""
                    property real openWidth: filterField.open ? Tokens.trackColumn : Tokens.tileLg
                    Behavior on openWidth { NumberAnimation { duration: Tokens.motionFast; easing.type: Easing.OutCubic } }
                    visible: page.filterable; enabled: !page.reordering; opacity: filterField.enabled ? 1 : Tokens.fadedHover
                    Layout.alignment: Qt.AlignRight; Layout.fillWidth: true; Layout.preferredWidth: filterField.openWidth; Layout.maximumWidth: filterField.openWidth; implicitHeight: Tokens.height8
                    placeholderTextColor: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                    background: Rectangle { radius: Tokens.radius; color: Qt.alpha(Kirigami.Theme.textColor, filterField.hovered && !filterField.activeFocus ? Tokens.tonalHover : Tokens.tonal); border.width: filterField.activeFocus ? Tokens.line : 0; border.color: Kirigami.Theme.highlightColor }
                    placeholderText: "筛选歌曲"; autoAccept: false; text: page.filter; onTextChanged: page.filter = text; onTextEdited: page.pane = "tracks"
                    Keys.onShortcutOverride: event => event.accepted = event.key === Qt.Key_Escape && filterField.text !== ""
                    Keys.onEscapePressed: filterField.clear()
                }
            }

            ListView {
                id: tracks; objectName: "trackList"; visible: page.pane === "tracks" || page.commentThread === null
                Layout.fillWidth: true; Layout.fillHeight: true; rightMargin: Tokens.pageMargin; bottomMargin: Tokens.space6
                spacing: Tokens.space2; clip: true; cacheBuffer: 6 * (Tokens.trackRow + spacing); reuseItems: true; boundsBehavior: Flickable.StopAtBounds
                model: page._liveTracks ? page._liveTracks : (page.filterWords.length > 0 ? page.shownTracks.length : fullList.model)
                GrowingModel { id: fullList; values: page._liveTracks ? [] : page.list.tracks }
                currentIndex: -1; ScrollBar.vertical: AppScrollBar {} WheelScroll { flickable: tracks }
                PageAhead { view: tracks; paging: page.list.paging || null; onRequested: Source.morePaged(page.list.paging) }
                footer: PagingFooter { width: tracks.width - tracks.rightMargin; paging: page.list.paging ? { items: page.list.tracks, more: page.list.paging.more, loading: false, failed: page.list.paging.moreFailed } : null; doneText: "没有更早的了"; onRetryRequested: Source.morePaged(page.list.paging) }
                LocateCurrent { parent: tracks; view: tracks; index: page.currentId > 0 ? (page._liveTracks ? page._liveTracks.rowOfId(page.currentId) : page.shownTracks.findIndex(t => t.id === page.currentId)) : -1 }
                delegate: TrackTile {
                    modelData: page._liveTracks ? page._liveTracks.at(index) : (page.shownTracks[index] || ({ id: 0, name: "", artist: "", dur: 0, fee: 0, cover: "" }))
                    width: tracks.width - tracks.rightMargin; ranked: page.list.ranked || false
                    rank: (page._liveTracks ? page._liveTracks.originalIndex(index) : (page.filteredIndices?.[index] ?? index)) + 1
                    current: modelData.id === page.currentId; showReason: page.list.showReason || false
                    showAlbum: !(page.list.isAlbum || false) && page.list.showAlbum !== false
                    locked: Format.blockedBy(modelData, page.vip) !== ""; menuContext: ({ playlistId: page.list.playlistId || 0 })
                    reordering: page.reordering; canMoveDown: index < page.totalCount - 1
                    onActivated: index => page.activated(index); onMoveRequested: (index, delta) => page.moveTrack(index, delta)
                }
                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent; width: parent.width - 2 * Tokens.pageMargin; visible: tracks.count === 0
                    icon.name: page.filter.trim() !== "" && page.filterable ? "edit-find" : "view-media-playlist"
                    text: page.filter.trim() !== "" && page.filterable ? "列表里没有" + Source.quoted(page.filter.trim()) : page.list.failed ? "曲目取不到，点此重试" : (page.list.emptyText || "这里还没有歌")
                    HoverHandler { enabled: page.list.failed === true; cursorShape: Qt.PointingHandCursor }
                    TapHandler { enabled: page.list.failed === true; onTapped: Source.retryKey(page.listKey || "") }
                }
            }

            CommentsPane {
                id: comments; visible: page.pane === "comments" && page.commentThread !== null
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.leftMargin: -comments.pendantRoom; Layout.rightMargin: Tokens.pageMargin
                thread: page.commentThread; active: comments.visible; loggedIn: page.loggedIn; onLoginRequested: page.loginRequested()
                Kirigami.PlaceholderMessage { anchors.centerIn: parent; width: parent.width - Tokens.pageMargin; visible: comments.count === 0; icon.name: "dialog-messages"; text: !Source.live ? "原型数据里没有这个歌单的评论" : comments.hot.loaded && comments.latest && !comments.latest.more ? "还没有评论" : "正在取回评论…" }
            }
        }
    }

    function moveTrack(index, delta) {
        const target = index + delta, source = page._liveTracks ? page._liveTracks.allTracks() : (page.list.tracks || []);
        if (target < 0 || target >= source.length) return;
        const ordered = source.slice(), moved = ordered.splice(index, 1)[0];
        ordered.splice(target, 0, moved); page.reordering = false;
        Source.reorderPlaylistTracks(page.list.listId, ordered.map(t => t.id));
    }
}
