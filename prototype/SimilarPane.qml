// 相似推荐
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Flickable {
    id: pane
    property var similar
    property real currentId
    readonly property int columns: Math.max(1, Math.floor((column.width + Tokens.space2) / (Tokens.tileSm + Tokens.space2)))
    readonly property real tile: (column.width - (pane.columns - 1) * Tokens.space2) / pane.columns

    contentHeight: column.implicitHeight + Tokens.space6; clip: true; boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: AppScrollBar {}
    WheelScroll { flickable: pane }
    component GroupLabel: Label { Layout.fillWidth: true; Layout.bottomMargin: Tokens.space2; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }

    ColumnLayout {
        id: column; width: pane.width - Tokens.space4; spacing: Tokens.space6
        ColumnLayout {
            visible: pane.similar.songs.length > 0; Layout.fillWidth: true; spacing: 0
            GroupLabel { text: "相似歌曲" }
            Repeater {
                model: pane.similar.songs
                delegate: TrackTile { Layout.fillWidth: true; Layout.bottomMargin: Tokens.space2; current: modelData.id === pane.currentId; showAlbum: false; onActivated: Actions.playNowRequested(modelData) }
            }
        }
        ColumnLayout {
            visible: pane.similar.playlists.length > 0; Layout.fillWidth: true; spacing: 0
            GroupLabel { text: "相似歌单" }
            Flow {
                Layout.fillWidth: true; spacing: Tokens.space2
                Repeater {
                    model: pane.similar.playlists
                    delegate: MediaTile {
                        required property var modelData
                        width: pane.tile; title: modelData.name; caption: modelData.count > 0 ? modelData.count + " 首" : ""
                        cover: modelData.cover; onClicked: Actions.playlistRequested(modelData.id)
                    }
                }
            }
        }
    }
}
