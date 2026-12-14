// 推荐首页
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

ScreenFrame {
    id: page
    signal entryOpened(string key)
    signal playlistOpened(int index)
    currentPivot: "home"

    readonly property var entries: Source.homeEntries(page.loggedIn)
    readonly property int textBlock: Tokens.space2 + Tokens.height12
    readonly property int columns: 6
    readonly property int tileByWidth: Math.floor((body.width - (columns - 1) * Tokens.space2) / columns)
    readonly property int tileByHeight: Math.floor((body.height - Tokens.space6 - Tokens.height10 - Tokens.space3 - 2 * textBlock) / 2 / Tokens.space2) * Tokens.space2
    readonly property int tile: Math.min(tileByWidth, tileByHeight)

    ColumnLayout {
        id: body; anchors.fill: parent; anchors.leftMargin: Tokens.pageMargin; anchors.rightMargin: Tokens.pageMargin
        anchors.bottomMargin: Tokens.space6; spacing: Tokens.space6

        Row {
            spacing: Tokens.space2
            Repeater {
                model: page.entries.slice(0, page.columns)
                delegate: MediaTile {
                    required property var modelData
                    width: page.tile; title: modelData.title; caption: modelData.caption
                    cover: modelData.cover || ""; symbol: modelData.symbol || ""; locked: modelData.locked || false
                    onClicked: page.entryOpened(modelData.key)
                }
            }
        }
        ColumnLayout {
            spacing: 0
            GroupHeader { text: "推荐歌单" }
            Row {
                spacing: Tokens.space2
                Repeater {
                    model: Source.playlists.slice(0, page.columns - (page.loggedIn ? 1 : 0))
                    delegate: MediaTile {
                        required property var modelData
                        required property int index
                        width: page.tile; title: modelData.name; cover: modelData.cover
                        caption: modelData.reason || (modelData.count > 0 ? modelData.count + " 首" : "")
                        onClicked: page.playlistOpened(index)
                    }
                }
                MediaTile {
                    visible: page.loggedIn; width: page.tile; title: "发现"
                    caption: Source.chartsCaption; symbol: "compass-symbolic"; onClicked: page.entryOpened("charts")
                }
            }
        }
        Item { Layout.fillHeight: true }
    }
}
