// 列表页（每日推荐、心动模式、私人雷达、相似歌曲、我喜欢的音乐、榜单共用）：辅助窗格布局。
// 左＝固定窗格（封面 280、事实、说明、主动作），不滚动；右＝单列曲目列表，宽度够时显示专辑列。
// 只有榜单显示名次（ranked）；页名只出现在页头面包屑里。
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

    // { heading, cover, facts: [{ value, label }], description, tracks, ranked }
    property var list
    property real currentId   // 正在播放的曲目 id；不在本列表里就没有高亮
    property bool vip
    property string listKey   // 这一页显示的列表（失败时用它重试）；每日推荐切换日期时就地换成那一天的
    // 自己的歌单可以进入排序模式：每行固定显示上移 / 下移，提交一次后退出
    property bool reordering: false
    property string pane: "tracks"   // tracks | comments（只有歌单有评论）
    // 在这一列里找：歌名、别名、歌手、专辑都算，空格分开的几个词都要对上（不分大小写）
    property string filter: ""
    kept: ["pane", "listKey", "filter"]
    readonly property string trackListKey: (page.list && page.list.trackListKey) || ""
    property var _liveTracks: null
    onTrackListKeyChanged: {
        if (page._liveTracks) {
            page._liveTracks.destroy();
            page._liveTracks = null;
        }
        if (page.trackListKey !== "") {
            page._liveTracks = Source.createTrackList(page.trackListKey, page);
            if (page._liveTracks)
                page._liveTracks.filter = page.reordering ? "" : page.filter;
        }
    }
    onFilterChanged: if (page._liveTracks) page._liveTracks.filter = page.reordering ? "" : page.filter
    // 分页的列表（电台）只取到一部分，在里面找会漏，不给找
    readonly property bool filterable: !page.list.paging && page.totalCount > 0
    readonly property var filterWords: !page._liveTracks && page.filterable
        ? page.filter.toLowerCase().split(/\s+/).filter(word => word !== "") : []
    // 筛选时保留原位置，滚动到每一行时就不用再遍历整张榜单找名次。
    readonly property var filteredIndices: {
        if (page._liveTracks || page.filterWords.length === 0)
            return null;
        const indices = [];
        page.list.tracks.forEach((t, i) => {
            const text = [t.name, t.alias, t.artist, t.album].join("\n").toLowerCase();
            if (page.filterWords.every(word => text.includes(word)))
                indices.push(i);
        });
        return indices;
    }
    // 播放、随机播放、定位都对着屏幕上这份曲目。
    readonly property var shownTracks: page._liveTracks
        ? []
        : (page.filteredIndices ? page.filteredIndices.map(i => page.list.tracks[i]) : page.list.tracks || [])
    readonly property int trackCount: page._liveTracks ? page._liveTracks.count : page.shownTracks.length
    readonly property int totalCount: page._liveTracks ? page._liveTracks.fullCount : (page.list.tracks || []).length
    function activeTracks() {
        return page._liveTracks ? page._liveTracks.shownTracks() : page.shownTracks;
    }
    findsInPage: filterField.visible && filterField.enabled
    // 排序按完整顺序提交，排序时不筛选
    onReorderingChanged: {
        if (page.reordering)
            page.filter = "";
        if (page._liveTracks)
            page._liveTracks.filter = page.reordering ? "" : page.filter;
    }
    // 歌单（含榜单、红心、雷达这些本身就是歌单的）才有评论；专辑、电台、每日推荐没有
    readonly property var commentThread: (page.list.listId || 0) > 0 && !page.list.isAlbum && !page.list.paging
        ? Source.commentThread("playlist", page.list.listId) : null
    readonly property int commentCount: page.commentThread ? Source.commentTotal(page.commentThread) : 0

    signal activated(int index)
    signal playAllRequested()
    signal shuffleRequested()
    signal renameRequested(real id, string name)
    signal describeRequested(real id, string description)
    signal deleteRequested(real id, string name)
    signal privacyToggled(real id, bool makePrivate)
    signal tagsRequested(real id, var tags)
    signal subscribeToggled(var playlist, bool subscribed)   // playlist：这一页的歌单卡片（list.card）
    signal albumSubscriptionToggled(real id, bool subscribed)
    signal shareRequested(string kind, real id, string title, string cover)

    // 歌单才有操作：自己建的（「我喜欢的音乐」除外）改名/删除，别人的收藏/取消收藏
    readonly property bool hasListActions: (page.list.listId || 0) > 0 && page.loggedIn
    readonly property real shareId: page.list.isAlbum ? (page.list.albumId || 0) : (page.list.listId || 0)
    function share() {
        page.shareRequested(page.list.isAlbum ? "album" : "playlist", page.shareId, page.list.heading, page.list.cover);
    }
    readonly property bool canReorder: page.loggedIn && (page.list.owned || false)
        && (page.list.listId || 0) > 0 && page.totalCount > 1

    heading: page.list.heading

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Tokens.pageMargin
        spacing: Tokens.space6

        // 左：固定窗格
        ColumnLayout {
            Layout.alignment: Qt.AlignTop
            Layout.preferredWidth: Tokens.trackColumn
            Layout.maximumWidth: Tokens.trackColumn
            spacing: 0

            Cover {
                Layout.preferredWidth: Tokens.trackColumn
                Layout.preferredHeight: Tokens.trackColumn
                source: page.list.cover
                pixelSize: 560
            }

            Facts {
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space4
                items: page.listKey === "liked" ? [Source.songs(Source.likedCount)] : page.list.facts
            }
            // 私密与标签：一行弱化的说明，跟在数字下面；都没有就不占地方
            Label {
                objectName: "listMeta"
                readonly property var parts: (page.list.privateList ? ["私密歌单"] : []).concat(page.list.tags || [])
                visible: parts.length > 0
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space1
                text: parts.join(" · ")
                font.pixelSize: Tokens.textSm
                color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                elide: Text.ElideRight
            }

            Blurb {
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space2
                text: page.list.description || ""
                title: page.list.heading
            }

            RowLayout {
                objectName: "listActions"
                Layout.topMargin: Tokens.space4
                spacing: Tokens.space2

                AccentButton {
                    enabled: page.trackCount > 0
                    icon.name: "media-playback-start"
                    text: "播放"   // 在曲目列表上方，放的就是这一列；窗格 280 宽，留给后面带状态的动作
                    onClicked: page.playAllRequested()
                }
                // 与歌手页同一排：随机播放只留图标（悬停有提示），窗格 280 宽放得下其余带状态的动作
                IconButton {
                    enabled: page.trackCount > 1
                    icon.name: "media-playlist-shuffle"
                    text: "随机播放"
                    onClicked: page.shuffleRequested()
                }
                Button {
                    visible: page.list.isAlbum || false
                    implicitHeight: Tokens.height8
                    flat: true
                    icon.name: page.list.subscribed ? "bookmark-remove" : "bookmark-new"
                    icon.width: Tokens.iconSm
                    icon.height: Tokens.iconSm
                    text: page.list.subscribed ? "已收藏" : "收藏"   // 与歌手页的「关注 / 已关注」同一种写法
                    onClicked: page.albumSubscriptionToggled(page.list.albumId, !page.list.subscribed)
                }
                Button {
                    visible: page.canReorder
                    implicitHeight: Tokens.height8
                    flat: true
                    icon.name: page.reordering ? "dialog-ok" : "view-sort-ascending"
                    icon.width: Tokens.iconSm
                    icon.height: Tokens.iconSm
                    text: page.reordering ? "完成" : "排序"
                    onClicked: page.reordering = !page.reordering
                }
                // 云盘：把本机的歌传上来（一次一首；在传时按钮让位给下面的进度）
                Button {
                    objectName: "cloudUpload"
                    visible: page.list.uploadable || false
                    implicitHeight: Tokens.height8
                    flat: true
                    enabled: Source.cloudUpload === null
                    icon.name: "cloud-upload"
                    icon.width: Tokens.iconSm
                    icon.height: Tokens.iconSm
                    text: "上传"
                    onClicked: uploadDialog.open()
                }
                FileDialog {
                    id: uploadDialog
                    title: "上传到云盘"
                    nameFilters: ["音频文件 (*.mp3 *.flac *.m4a *.aac *.ogg *.opus *.wav *.ape *.wma)"]
                    onAccepted: Source.uploadToCloud(selectedFile)
                }
                // 本地下载：打开文件夹交给文件管理器；更改只影响之后的下载（还没下过时文件夹可能还不存在）
                Button {
                    objectName: "downloadFolder"
                    visible: String(page.list.folder || "") !== ""
                    implicitHeight: Tokens.height8
                    flat: true
                    icon.name: "folder-open"
                    icon.width: Tokens.iconSm
                    icon.height: Tokens.iconSm
                    text: "文件夹"
                    onClicked: folderMenu.popup(this, 0, height)
                }
                Menu {
                    id: folderMenu
                    MenuItem {
                        enabled: page.totalCount > 0
                        icon.name: "folder-open"
                        text: "打开文件夹"
                        onTriggered: Qt.openUrlExternally(page.list.folder)
                    }
                    MenuItem {
                        icon.name: "document-open-folder"
                        text: "更改文件夹…"
                        onTriggered: folderDialog.open()
                    }
                }
                FolderDialog {
                    id: folderDialog
                    title: "下载的歌存到哪里"
                    currentFolder: page.list.folder || ""
                    onAccepted: Source.setDownloadFolder(selectedFolder)
                }
                // 分享不要账号，歌单与专辑都有（专辑的 id 在 albumId，listId 是 0）。
                // 有「更多」（登录后的歌单）就放进它；没有就直接摆出来，不做只有一项的菜单
                IconButton {
                    objectName: "shareList"
                    visible: page.shareId > 0 && !page.hasListActions
                    icon.name: "document-share"
                    text: "分享"
                    onClicked: page.share()
                }
                IconButton {
                    visible: page.hasListActions
                    icon.name: "overflow-menu"
                    text: "更多"
                    onClicked: listMenu.popup(this, 0, height)
                }
                Menu {
                    id: listMenu
                    MenuItem {
                        icon.name: "document-share"
                        text: "分享…"
                        onTriggered: page.share()
                    }
                    MenuItem {
                        visible: page.list.owned || false
                        height: visible ? implicitHeight : 0
                        icon.name: "edit-rename"
                        text: "重命名…"
                        onTriggered: page.renameRequested(page.list.listId, page.list.heading)
                    }
                    MenuItem {
                        visible: page.list.owned || false
                        height: visible ? implicitHeight : 0
                        icon.name: "document-edit"
                        text: "编辑简介…"
                        onTriggered: page.describeRequested(page.list.listId, page.list.description || "")
                    }
                    MenuItem {
                        visible: page.list.owned || false
                        height: visible ? implicitHeight : 0
                        icon.name: "tag"
                        text: "编辑标签…"
                        onTriggered: page.tagsRequested(page.list.listId, page.list.tags || [])
                    }
                    MenuItem {
                        visible: page.list.owned || false
                        height: visible ? implicitHeight : 0
                        icon.name: page.list.privateList ? "view-visible" : "view-private"
                        text: page.list.privateList ? "设为公开歌单" : "设为私密歌单"
                        onTriggered: page.privacyToggled(page.list.listId, !page.list.privateList)
                    }
                    MenuItem {
                        visible: page.list.owned || false
                        height: visible ? implicitHeight : 0
                        icon.name: "edit-delete"
                        text: "删除歌单…"
                        onTriggered: page.deleteRequested(page.list.listId, page.list.heading)
                    }
                    MenuItem {
                        visible: !(page.list.owned || false)
                        height: visible ? implicitHeight : 0
                        icon.name: page.list.subscribed ? "bookmark-remove" : "bookmark-new"
                        text: page.list.subscribed ? "取消收藏" : "收藏歌单"
                        onTriggered: page.subscribeToggled(page.list.card, !page.list.subscribed)
                    }
                }
            }

            // 正在上传到云盘：哪一首、传了多少；可以取消
            ColumnLayout {
                id: uploadRow
                objectName: "cloudUploadProgress"
                readonly property var upload: Source.cloudUpload
                readonly property real fraction: upload && upload.total > 0 ? upload.sent / upload.total : 0
                visible: (page.list.uploadable || false) && upload !== null
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space3
                spacing: Tokens.space1
                Label {
                    Layout.fillWidth: true
                    readonly property int percent: Math.floor(100 * uploadRow.fraction)
                    text: uploadRow.upload ? "正在上传「" + uploadRow.upload.name + "」" + (percent > 0 ? "  " + percent + "%" : "") : ""
                    font.pixelSize: Tokens.textSm
                    font.features: { "tnum": 1 }
                    elide: Text.ElideMiddle   // 文件名的不同多在末尾：中间省略，不把扩展名和百分比截掉
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Tokens.space2
                    ProgressBar {
                        Layout.fillWidth: true
                        from: 0
                        to: 1
                        // 还没收到进度时是不确定的条，不是停在 0
                        indeterminate: uploadRow.fraction <= 0
                        value: uploadRow.fraction
                    }
                    Button {
                        implicitHeight: Tokens.height8
                        flat: true
                        text: "取消"
                        font.pixelSize: Tokens.textSm
                        onClicked: Source.cancelCloudUpload()
                    }
                }
            }
        }

        // 右：歌单有评论时上面一排枢轴「曲目 | 评论」；专辑、电台、每日推荐只有曲目
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Tokens.space3

            // 列表上方一排：左边枢轴（曲目 | 评论，或日推的日子），右边在列表里找，右缘对齐列表右缘。
            // 窄窗里日子占满一排时，筛选框换到下一行靠右，不被挤成一条
            GridLayout {
                id: listBar
                readonly property bool crowded: listBar.width < (tracksPivot.visible ? tracksPivot.implicitWidth + listBar.columnSpacing : 0)
                    + (days.visible ? days.implicitWidth + listBar.columnSpacing : 0) + Tokens.tileLg
                visible: page.commentThread !== null || (page.list.days || []).length > 1 || page.filterable
                Layout.fillWidth: true
                // 单列时子项都有上限，推出来的最大宽会把这一排卡窄，crowded 就再也变不回 false
                Layout.maximumWidth: Number.POSITIVE_INFINITY
                Layout.rightMargin: Tokens.pageMargin
                columns: listBar.crowded ? 1 : 4
                columnSpacing: Tokens.space4
                rowSpacing: Tokens.space2

                Pivot {
                    id: tracksPivot
                    visible: page.commentThread !== null
                    items: [{ key: "tracks", text: "曲目" },
                            { key: "comments", text: page.commentCount > 0 ? "评论 " + Format.count(page.commentCount) : "评论" }]
                    current: page.pane
                    onActivated: key => page.pane = key
                }
                // 每日推荐：今天与历史日推（黑胶 VIP 才有）。只有今天时没有可选的，不显示。
                // 换的是同一份列表的日子，与听歌排行的「一周 / 一月」同一档小筛选（窄窗也放得下 6 项）
                Pivot {
                    id: days
                    objectName: "dailyDays"
                    visible: (page.list.days || []).length > 1
                    items: page.list.days || []
                    current: page.listKey
                    rowHeight: Tokens.height8
                    fontSize: Tokens.textBase
                    spacing: Tokens.space4
                    onActivated: key => page.listKey = key
                }
                Item { visible: !listBar.crowded; Layout.fillWidth: true }
                // 边输入边筛；Esc 先清空，空着再按才返回。Ctrl+F 用 SearchField 自带的（见 findsInPage）
                // 筛选是偶尔用的：平时窄、与这排枢轴同高，不抢日子的位置；在输入或筛着时才展开到左栏宽
                Kirigami.SearchField {
                    id: filterField
                    objectName: "listFilter"
                    readonly property bool open: filterField.activeFocus || filterField.text !== ""
                    property real openWidth: filterField.open ? Tokens.trackColumn : Tokens.tileLg
                    Behavior on openWidth { NumberAnimation { duration: Tokens.motionFast; easing.type: Easing.OutCubic } }
                    visible: page.filterable
                    enabled: !page.reordering
                    opacity: filterField.enabled ? 1 : Tokens.fadedHover   // 淡色调面不随 enabled 变，排序时得看得出用不了
                    Layout.alignment: Qt.AlignRight
                    Layout.fillWidth: true
                    // 不设最小宽：它会撑宽整排，crowded 就永远算不出来；放不下 160 时由 crowded 换行
                    Layout.preferredWidth: filterField.openWidth
                    Layout.maximumWidth: filterField.openWidth
                    implicitHeight: Tokens.height8
                    // 桌面样式给的是 disabledTextColor，在淡色调面上太淡；放大镜跟着它
                    placeholderTextColor: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                    // Breeze 的输入框是实心白底（桌面样式写死 View 配色，palette 改不动），在封面氛围色上像贴上去的一块；
                    // 换成与中性标签同一种淡色调面，聚焦时加 Breeze 焦点框同粗的强调色边（聚焦时还会展开，不靠加粗边框指示）
                    background: Rectangle {
                        radius: Tokens.radius
                        color: Qt.alpha(Kirigami.Theme.textColor, filterField.hovered && !filterField.activeFocus ? Tokens.tonalHover : Tokens.tonal)
                        border.width: filterField.activeFocus ? Tokens.line : 0
                        border.color: Kirigami.Theme.highlightColor
                    }
                    placeholderText: "筛选歌曲"   // 收起时只有 160 宽；歌名、歌手、专辑都能对上
                    autoAccept: false
                    text: page.filter
                    onTextChanged: page.filter = text
                    onTextEdited: page.pane = "tracks"   // 在评论里打字也是要找歌
                    Keys.onShortcutOverride: event => event.accepted = event.key === Qt.Key_Escape && filterField.text !== ""
                    Keys.onEscapePressed: filterField.clear()
                }
            }

            ListView {
                id: tracks
                objectName: "trackList"
                visible: page.pane === "tracks" || page.commentThread === null
                Layout.fillWidth: true
                Layout.fillHeight: true
                // 列表右边缘 = 页边线；滚动条落在页边距里，不占内容宽度
                rightMargin: Tokens.pageMargin
                bottomMargin: Tokens.space6
                spacing: Tokens.space2
                clip: true
                // 长列表滚动时复用已有的曲目行，避免反复创建封面、链接和按钮。
                reuseItems: true
                boundsBehavior: Flickable.StopAtBounds
                // 与歌手页 / 评论区同一种模型：列表更新只增量追加，滚回顶部不会发生。
                // 筛选不是追加：筛着时直接按行数重建一次，GrowingModel 照旧跟着完整的列
                model: page._liveTracks ? page._liveTracks : (page.filterWords.length > 0 ? page.shownTracks.length : fullList.model)
                GrowingModel { id: fullList; values: page._liveTracks ? [] : page.list.tracks }
                currentIndex: -1
                ScrollBar.vertical: AppScrollBar {}
                WheelScroll { flickable: tracks }
                // 分页的列表（电台的节目）：滚到底接着取
                onAtYEndChanged: if (atYEnd && page.list.paging && count > 0) Source.morePaged(page.list.paging)
                footer: PagingFooter {
                    width: tracks.width - tracks.rightMargin
                    paging: page.list.paging ? { items: page.list.tracks, more: page.list.paging.more, loading: false,
                                                 failed: page.list.paging.moreFailed } : null
                    doneText: "没有更早的了"
                    onRetryRequested: Source.morePaged(page.list.paging)
                }
                LocateCurrent {
                    parent: tracks
                    view: tracks
                    index: page.currentId > 0
                        ? (page._liveTracks ? page._liveTracks.rowOfId(page.currentId) : page.shownTracks.findIndex(t => t.id === page.currentId))
                        : -1
                }

                delegate: TrackTile {
                    modelData: page._liveTracks
                        ? page._liveTracks.at(index)
                        : (page.shownTracks[index] || ({ id: 0, name: "", artist: "", dur: 0, fee: 0, cover: "" }))
                    width: tracks.width - tracks.rightMargin
                    ranked: page.list.ranked || false
                    rank: (page._liveTracks ? page._liveTracks.originalIndex(index) : (page.filteredIndices?.[index] ?? index)) + 1
                    current: modelData.id === page.currentId
                    showReason: page.list.showReason || false
                    showAlbum: !(page.list.isAlbum || false) && page.list.showAlbum !== false
                    locked: Format.blockedBy(modelData, page.vip) !== ""
                    menuContext: ({ playlistId: page.list.playlistId || 0 })
                    reordering: page.reordering
                    canMoveDown: index < page.totalCount - 1
                    onActivated: index => page.activated(index)
                    onMoveRequested: (index, delta) => page.moveTrack(index, delta)
                }

                // 空列表：说明为什么空，而不是留一片空白
                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    width: parent.width - 2 * Tokens.pageMargin
                    visible: tracks.count === 0
                    icon.name: page.filter.trim() !== "" && page.filterable ? "edit-find" : "view-media-playlist"
                    text: page.filter.trim() !== "" && page.filterable ? "列表里没有" + Source.quoted(page.filter.trim())
                        : page.list.failed ? "曲目取不到，点此重试" : (page.list.emptyText || "这里还没有歌")
                    HoverHandler { enabled: page.list.failed === true; cursorShape: Qt.PointingHandCursor }
                    TapHandler {
                        enabled: page.list.failed === true
                        onTapped: Source.retryKey(page.listKey || "")
                    }
                }
            }

            // 歌单评论：与正在播放页同一个评论区；歌单评论接口只读，不能点赞
            CommentsPane {
                id: comments
                visible: page.pane === "comments" && page.commentThread !== null
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.leftMargin: -comments.pendantRoom
                Layout.rightMargin: Tokens.pageMargin
                thread: page.commentThread
                active: comments.visible
                loggedIn: page.loggedIn
                onLoginRequested: page.loginRequested()

                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    width: parent.width - Tokens.pageMargin
                    visible: comments.count === 0
                    icon.name: "dialog-messages"
                    text: !Source.live ? "原型数据里没有这个歌单的评论"
                        : comments.hot.loaded && comments.latest && !comments.latest.more ? "还没有评论" : "正在取回评论…"
                }
            }
        }
    }

    // 上移 / 下移一次就提交完整顺序；Store 成功后会重建列表，所以一次只挪一步
    function moveTrack(index, delta) {
        const target = index + delta;
        const source = page._liveTracks ? page._liveTracks.allTracks() : (page.list.tracks || []);
        if (target < 0 || target >= source.length)
            return;
        const ordered = source.slice();
        const moved = ordered.splice(index, 1)[0];
        ordered.splice(target, 0, moved);
        page.reordering = false;
        Source.reorderPlaylistTracks(page.list.listId, ordered.map(t => t.id));
    }
}
