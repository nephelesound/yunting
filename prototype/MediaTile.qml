// 媒体磁贴
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

AbstractButton {
    id: tile
    GridView.onPooled: tile.focus = false

    property string cover
    property string title
    property string caption
    property string symbol
    property bool locked
    property bool round
    property string pendant
    readonly property real inset: pendantImage.status === Image.Ready ? tile.size / 6 : 0
    readonly property real corner: tile.round ? tile.size / 2 : Tokens.radius
    readonly property int size: width

    implicitHeight: tile.width + Tokens.space2 + Tokens.height12
    hoverEnabled: true; focusPolicy: Qt.StrongFocus; Accessible.name: tile.title

    signal menuRequested()
    TapHandler { acceptedButtons: Qt.RightButton; onTapped: tile.menuRequested() }
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) { tile.menuRequested(); event.accepted = true; }
    }

    contentItem: ColumnLayout {
        spacing: Tokens.space2
        Item {
            Layout.preferredWidth: tile.size; Layout.preferredHeight: tile.size
            readonly property bool emblem: tile.cover.length === 0 && (tile.locked || tile.symbol.length > 0)
            Cover {
                anchors.fill: parent; anchors.margins: tile.inset; visible: !parent.emblem; radius: tile.corner
                // 同一屏幕用固定缩略图规格，避免布局和挂件改变尺寸时取消并重发请求。
                pixelSize: Math.min(400, Math.ceil(192 * Screen.devicePixelRatio))
                source: Source.thumbnail(tile.cover, pixelSize)
            }
            Rectangle {
                anchors.fill: parent; visible: parent.emblem; radius: tile.corner
                color: Qt.alpha(Kirigami.Theme.highlightColor, tile.hovered ? Tokens.tonalHover : Tokens.tonal)
                Kirigami.Icon {
                    anchors.centerIn: parent; width: Tokens.iconLg; height: Tokens.iconLg
                    source: tile.locked ? "object-locked-symbolic" : tile.symbol
                    color: tile.locked ? Kirigami.Theme.disabledTextColor : Kirigami.Theme.highlightColor; isMask: true
                }
            }
            Rectangle {
                anchors.fill: parent; anchors.margins: tile.inset; visible: !parent.emblem; radius: tile.corner
                color: Qt.alpha(Kirigami.Theme.highlightColor, tile.down ? Tokens.tintPressed : tile.hovered ? Tokens.tintHover : 0)
                Behavior on color { enabled: !tile.GridView.view || !tile.GridView.view.moving; ColorAnimation { duration: Tokens.motionFast } }
            }
            Image {
                id: pendantImage; anchors.fill: parent; visible: tile.pendant.length > 0 && status === Image.Ready
                source: tile.pendant; sourceSize.width: 2 * tile.size; sourceSize.height: 2 * tile.size; fillMode: Image.PreserveAspectFit; asynchronous: true
            }
            Rectangle {
                anchors.fill: parent; radius: tile.corner; color: "transparent"
                border.width: Tokens.lineStrong; border.color: Kirigami.Theme.highlightColor; visible: tile.visualFocus
            }
        }
        ColumnLayout {
            Layout.preferredWidth: tile.size; Layout.preferredHeight: Tokens.height12; spacing: 0
            ListLabel {
                Layout.fillWidth: true; text: tile.title.replace(/\s+/g, " ").trim()
                horizontalAlignment: tile.round ? Text.AlignHCenter : Text.AlignLeft
                font.pixelSize: Tokens.textBase; font.weight: Font.Medium; color: Kirigami.Theme.textColor; elide: Text.ElideRight
            }
            ListLabel {
                Layout.fillWidth: true; text: tile.caption.replace(/\s+/g, " ").trim()
                horizontalAlignment: tile.round ? Text.AlignHCenter : Text.AlignLeft
                font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight
            }
            Item { Layout.fillHeight: true }
        }
    }
}
