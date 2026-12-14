// 搜索页：无输入展示热门搜索，有输入左栏单曲、右栏分页/网格结果
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

ScreenFrame {
    id: page
    scroller: collections; kept: ["query", "collection"]; findsInPage: true; currentPivot: "search"

    property string query; onQueryChanged: Source.search(page.query); Component.onCompleted: Source.search(page.query)
    property real currentId; property var shownSuggestions: []; property string collection: "artists"
    signal trackActivated(int index); signal allSongsRequested()
    function showSuggestions() { Source.suggest(field.text.trim()); suggestions.dismissed = false; }

    readonly property var result: Source.searchFor(page.query)
    readonly property var suggestionRows: {
        const s = Source.suggestions(field.text.trim()); if (!s) return [];
        const groups = { songs: "单曲", artists: "歌手", albums: "专辑", playlists: "歌单" }, rows = [];
        for (const kind of s.order.filter(k => groups[k] !== undefined))
            for (const item of (s[kind] || []).slice(0, 3))
                rows.push({ group: groups[kind], kind, id: item.id, name: item.name, detail: kind === "songs" || kind === "albums" ? item.artist || "" : "" });
        return rows.slice(0, 10);
    }
    onSuggestionRowsChanged: if (page.suggestionRows.length > 0 || field.text.trim().length === 0) page.shownSuggestions = page.suggestionRows

    readonly property int half: Math.floor((body.width - Tokens.space6) / 2)
    readonly property int listHeight: body.height - Tokens.height10 - Tokens.space6 - (Tokens.height10 + Tokens.space3)
    readonly property int songRows: Math.max(1, Math.floor((page.listHeight + Tokens.space2) / (Tokens.trackRow + Tokens.space2)))
    readonly property int hotRows: Math.ceil(Math.min(20, Source.hotSearches.length) / 2)
    readonly property var separate: page.collection === "radios" ? Source.searchSeparate("searchRadios", page.query) : page.collection === "users" ? Source.searchSeparate("searchUsers", page.query) : null
    readonly property var collectionItems: page.separate ? page.separate.items : page.result[page.collection] || []
    readonly property int rightWidth: body.width - page.half - Tokens.space6
    readonly property int tileColumns: Math.max(1, Math.floor((page.rightWidth + Tokens.space2) / (Tokens.tileSm + Tokens.space2)))
    readonly property int tileWidth: Math.floor((page.rightWidth - (page.tileColumns - 1) * Tokens.space2) / page.tileColumns)
    readonly property int tileHeight: page.tileWidth + Tokens.space2 + Tokens.height12
    readonly property var _emptyText: ({ artists: "没有找到相关歌手", albums: "没有找到相关专辑", mvs: "没有找到相关 MV", radios: "没有找到相关电台", users: "没有找到相关用户", playlists: "没有找到相关歌单" })

    function caption(item) {
        if (page.collection === "artists") return item.albums > 0 ? item.albums + " 张专辑" : "";
        if (page.collection === "albums") return item.artist || "";
        if (page.collection === "mvs") return item.playCount > 0 ? Format.count(item.playCount) + " 次播放" : "";
        if (page.collection === "radios") return item.host || "";
        if (page.collection === "users") return item.fans > 0 ? Format.count(item.fans) + " 粉丝" : "";
        return item.count > 0 ? item.count + " 首" : "";
    }

    ColumnLayout {
        id: body; anchors.fill: parent; anchors.leftMargin: Tokens.pageMargin; anchors.rightMargin: Tokens.pageMargin; anchors.bottomMargin: Tokens.space6; spacing: Tokens.space6

        Kirigami.SearchField {
            id: field; readonly property var suggested: Source.defaultSearch(); readonly property string suggestedQuery: field.suggested ? field.suggested.realKeyword || "" : ""
            Layout.preferredWidth: page.half; implicitHeight: Tokens.height10; focus: true; autoAccept: false
            placeholderText: field.suggested && field.suggested.showKeyword ? field.suggested.showKeyword : "搜索歌曲、歌手、专辑、歌单"; text: page.query
            onTextEdited: { typing.restart(); suggesting.restart(); suggestions.dismissed = false; }
            onAccepted: {
                typing.stop();
                if (suggestions.opened && suggestionList.currentIndex >= 0) { suggestions.pick(page.shownSuggestions[suggestionList.currentIndex]); return; }
                suggestions.dismissed = true; const cleared = field.text.trim() === "" && page.query.length > 0;
                if (!cleared && field.text.trim() === "" && field.suggestedQuery.length > 0) field.text = field.suggestedQuery;
                page.query = field.text.trim();
            }
            Keys.onDownPressed: if (suggestions.opened) suggestionList.incrementCurrentIndex()
            Keys.onUpPressed: if (suggestions.opened) suggestionList.decrementCurrentIndex()
            Keys.onEscapePressed: event => { event.accepted = suggestions.opened; suggestions.dismissed = true; }
            Timer { id: typing; interval: 500; onTriggered: page.query = field.text.trim() }
            Timer { id: suggesting; interval: 200; onTriggered: Source.suggest(field.text.trim()) }

            Popup {
                id: suggestions; property bool dismissed: true; readonly property bool wanted: field.activeFocus && !suggestions.dismissed && page.shownSuggestions.length > 0
                onWantedChanged: suggestions.wanted ? suggestions.open() : suggestions.close(); onClosed: suggestions.dismissed = true
                y: field.height + Tokens.space1; width: field.width; padding: Tokens.space1; closePolicy: Popup.CloseOnPressOutsideParent
                function pick(row) {
                    suggestions.dismissed = true;
                    if (row.kind === "artists") Actions.openArtist(row.id);
                    else if (row.kind === "albums") Actions.openAlbum(row.id);
                    else if (row.kind === "playlists") Actions.openPlaylist(row.id);
                    else { field.text = row.name; typing.stop(); page.query = row.name; }
                }
                contentItem: ListView {
                    id: suggestionList; implicitHeight: contentHeight; interactive: false; currentIndex: -1; model: page.shownSuggestions
                    onModelChanged: currentIndex = -1; section.property: "group"
                    section.delegate: Label { required property string section; width: ListView.view.width; leftPadding: Tokens.space2; topPadding: Tokens.space1; bottomPadding: Tokens.space1; text: section; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                    delegate: ItemDelegate {
                        id: suggestion; required property var modelData; required property int index
                        width: ListView.view.width; leftPadding: Tokens.space2; highlighted: ListView.isCurrentItem; text: suggestion.modelData.name; onClicked: suggestions.pick(suggestion.modelData)
                        contentItem: RowLayout {
                            spacing: Tokens.space2
                            Label { Layout.fillWidth: true; Layout.maximumWidth: Math.ceil(implicitWidth); text: suggestion.modelData.name; font.pixelSize: Tokens.textBase; elide: Text.ElideRight }
                            Label { Layout.fillWidth: true; visible: text.length > 0; text: suggestion.modelData.detail; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight }
                        }
                    }
                }
            }
        }

        ColumnLayout {
            visible: page.query.length === 0; Layout.fillWidth: true; spacing: 0
            GroupHeader { text: "热门搜索" }
            Grid {
                rows: page.hotRows; flow: Grid.TopToBottom; columnSpacing: Tokens.space6
                Repeater {
                    model: Source.hotSearches.slice(0, 20)
                    delegate: AbstractButton {
                        id: hot; required property int index; required property var modelData
                        width: page.half; height: Tokens.height10; hoverEnabled: true; onClicked: page.query = modelData.word
                        background: Rectangle { radius: Tokens.radius; color: Qt.alpha(Kirigami.Theme.highlightColor, hot.down ? Tokens.tintPressed : hot.hovered ? Tokens.tintHover : 0) }
                        contentItem: RowLayout {
                            spacing: Tokens.space3
                            Label { Layout.preferredWidth: Tokens.height8; horizontalAlignment: Text.AlignRight; text: hot.index + 1; font.pixelSize: Tokens.textBase; font.features: { "tnum": 1 }; font.weight: hot.index < 3 ? Font.DemiBold : Font.Normal; color: hot.index < 3 ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                            Label { text: hot.modelData.word; font.pixelSize: Tokens.textBase; elide: Text.ElideRight; Layout.maximumWidth: page.half / 2 }
                            Label { Layout.fillWidth: true; text: hot.modelData.note; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight }
                        }
                    }
                }
            }
            Label { visible: Source.hotSearches.length === 0; text: "暂时没有热门搜索"; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
        }

        RowLayout {
            visible: page.query.length > 0; Layout.fillWidth: true; Layout.fillHeight: true; spacing: Tokens.space6

            ColumnLayout {
                Layout.alignment: Qt.AlignTop; Layout.preferredWidth: page.half; Layout.maximumWidth: page.half; Layout.fillWidth: false; spacing: 0
                GroupHeader { text: "单曲"; actionText: page.result.songs.length > page.songRows ? "全部 " + page.result.songs.length + " 首" : ""; onActionTriggered: page.allSongsRequested() }
                Repeater { model: page.result.songs.slice(0, page.songRows); delegate: TrackTile { Layout.fillWidth: true; Layout.bottomMargin: Tokens.space2; current: modelData.id === page.currentId; onActivated: index => page.trackActivated(index) } }
                Label {
                    id: searchEmpty; visible: page.result.songs.length === 0; text: page.result.failed ? "搜索失败，点此重试" : page.result.pending ? "正在搜索…" : "没有找到相关单曲"
                    font.pixelSize: Tokens.textSm; font.underline: page.result.failed; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                    HoverHandler { enabled: page.result.failed === true; cursorShape: Qt.PointingHandCursor }
                    TapHandler { enabled: page.result.failed === true; onTapped: Source.retryKey("search:" + page.query) }
                }
            }

            ColumnLayout {
                Layout.alignment: Qt.AlignTop; Layout.fillWidth: true; Layout.fillHeight: true; spacing: 0
                Pivot { Layout.bottomMargin: Tokens.space3; items: [{ key: "artists", text: "歌手" }, { key: "albums", text: "专辑" }, { key: "playlists", text: "歌单" }, { key: "mvs", text: "MV" }, { key: "radios", text: "电台" }, { key: "users", text: "用户" }]; current: page.collection; onActivated: key => page.collection = key }
                GridView {
                    id: collections; Layout.fillWidth: true; Layout.fillHeight: true; Layout.rightMargin: -Tokens.pageMargin
                    cellWidth: page.tileWidth + Tokens.space2; cellHeight: page.tileHeight + Tokens.space4
                    clip: true; cacheBuffer: 960; reuseItems: true; currentIndex: -1; boundsBehavior: Flickable.StopAtBounds
                    model: page.collectionItems; ScrollBar.vertical: AppScrollBar {} WheelScroll { flickable: collections }
                    delegate: MediaTile {
                        required property var modelData; width: page.tileWidth; title: modelData.name; caption: page.caption(modelData); cover: modelData.cover
                        round: page.collection === "artists" || page.collection === "users"; pendant: page.collection === "users" ? modelData.avatarPendant || "" : ""
                        onClicked: page.collection === "artists" ? Actions.openArtist(modelData.id) : page.collection === "users" ? Actions.openUser(modelData.id) : page.collection === "albums" ? Actions.openAlbum(modelData.id) : page.collection === "mvs" ? Actions.openMv(modelData.id) : page.collection === "radios" ? Actions.openRadio(modelData.id) : Actions.openPlaylist(modelData.id)
                        onMenuRequested: if (page.collection === "playlists") Actions.playlistMenuRequested(modelData)
                    }
                }
                Label { visible: page.collectionItems.length === 0; text: (page.separate ? page.separate.pending : page.result.pending) ? "正在搜索…" : (page._emptyText[page.collection] || "没有找到相关歌单"); font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            }
        }

        Item { visible: page.query.length === 0; Layout.fillHeight: true }
    }
}
