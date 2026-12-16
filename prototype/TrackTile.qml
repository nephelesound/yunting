// 曲目行
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

AbstractButton {
    id: tile

    required property int index; required property var modelData
    property bool current; property bool ranked; property int rank: tile.index + 1; property bool locked
    property string note; property bool removable; property bool reordering; property bool canMoveDown: true
    readonly property bool liked: Source.isLiked(tile.modelData.id)
    property bool showReason; property string endText; property bool showAlbum: true
    readonly property string alias: tile.modelData.alias || ""
    property bool hangingMarker: true; property var menuContext: ({}); property bool pooled

    ListView.onPooled: { tile.pooled = true; Actions.clearFocusWithin(tile); }
    ListView.onReused: tile.pooled = false

    signal activated(int index); signal removeRequested(int index); signal moveRequested(int index, int delta)

    implicitHeight: Tokens.trackRow; leftPadding: 0; rightPadding: Tokens.space3; hoverEnabled: true; focusPolicy: Qt.StrongFocus
    onClicked: tile.activated(tile.index); Keys.onReturnPressed: tile.activated(tile.index)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
            Actions.trackMenu(tile.modelData, tile.menuContext); event.accepted = true;
        }
    }
    TapHandler { acceptedButtons: Qt.RightButton; onTapped: Actions.trackMenu(tile.modelData, tile.menuContext) }
    Accessible.name: tile.modelData.name + "，" + tile.modelData.artist

    background: Rectangle {
        radius: Tokens.radius
        color: Qt.alpha(Kirigami.Theme.highlightColor, tile.down ? Tokens.tintPressed : tile.current ? (tile.hovered ? Tokens.tonalHover : Tokens.tonal) : tile.hovered ? Tokens.tintHover : 0)
        border.width: tile.visualFocus ? Tokens.lineStrong : 0; border.color: Kirigami.Theme.highlightColor
        Behavior on color { enabled: !tile.pooled && (!tile.ListView.view || !tile.ListView.view.moving); ColorAnimation { duration: Tokens.motionFast } }
        Rectangle { visible: tile.current && !tile.ranked && tile.hangingMarker; width: Tokens.space1; height: Tokens.space6; radius: Tokens.radiusSm; color: Kirigami.Theme.highlightColor; anchors.verticalCenter: parent.verticalCenter; anchors.right: parent.left; anchors.rightMargin: Tokens.space2 }
    }

    contentItem: RowLayout {
        spacing: Tokens.space3

        Item {
            visible: tile.ranked; Layout.preferredWidth: Tokens.height8; Layout.fillHeight: true
            Label { anchors.fill: parent; visible: !tile.current; text: tile.rank; horizontalAlignment: Text.AlignRight; verticalAlignment: Text.AlignVCenter; font.pixelSize: Tokens.textBase; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            Kirigami.Icon { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; visible: tile.current; width: Tokens.iconSm; height: Tokens.iconSm; source: "media-playback-start"; color: Kirigami.Theme.highlightColor; isMask: true }
        }

        Cover {
            Layout.preferredWidth: Tokens.trackRow; Layout.preferredHeight: Tokens.trackRow
            pixelSize: Math.ceil(Tokens.trackRow * Screen.devicePixelRatio)
            source: tile.pooled ? "" : Source.thumbnail(tile.modelData.cover, pixelSize)
        }

        ColumnLayout {
            Layout.fillWidth: true; Layout.preferredWidth: 0; spacing: 0
            Item {
                id: titleRow; Layout.fillWidth: true; implicitHeight: title.implicitHeight
                readonly property real availableWidth: titleRow.width - (marks.width > 0 ? marks.width + Tokens.space2 : 0)
                Label { id: title; width: Math.min(implicitWidth, titleRow.availableWidth); text: tile.modelData.name; textFormat: Text.PlainText; font.pixelSize: Tokens.textBase; font.weight: tile.current ? Font.DemiBold : Font.Normal; elide: Text.ElideRight }
                Label {
                    id: aliasLabel; readonly property real room: titleRow.availableWidth - title.width
                    visible: tile.alias.length > 0 && room > 0; x: title.width; width: Math.min(implicitWidth, Math.max(0, room))
                    text: visible ? "（" + tile.alias + "）" : ""; textFormat: Text.PlainText; font.pixelSize: Tokens.textBase
                    font.weight: tile.current ? Font.DemiBold : Font.Normal; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight
                }
                Row {
                    id: marks; x: title.width + (aliasLabel.visible ? aliasLabel.width : 0) + Tokens.space2; anchors.verticalCenter: title.verticalCenter; spacing: Tokens.space1
                    Tag { id: restrictionTag; text: Format.restriction(tile.modelData.fee); muted: tile.locked }
                    Tag { id: qualityTag; text: Format.quality(tile.modelData.quality || "") }
                    Tag {
                        readonly property real room: titleRow.width - title.implicitWidth - (aliasLabel.visible ? aliasLabel.implicitWidth : 0) - Tokens.space2 - (restrictionTag.visible ? restrictionTag.width + Tokens.space1 : 0) - (qualityTag.visible ? qualityTag.width + Tokens.space1 : 0)
                        text: tile.showReason && room >= Tokens.space6 * 2 ? tile.modelData.reason || "" : ""; muted: true; maximumWidth: Math.min(Tokens.albumColumn, room)
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: Tokens.space2
                Tag { id: noteTag; text: tile.note; muted: true }
                LinkText { objectName: "artistLinks"; Layout.fillWidth: true; parts: Format.artistLinks(tile.modelData); font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            }
        }

        Item {
            Layout.preferredWidth: Tokens.albumColumn; Layout.fillHeight: true; visible: tile.width >= Tokens.wideRow
            LinkText {
                readonly property real radioId: tile.modelData.radioId || 0
                anchors.verticalCenter: parent.verticalCenter; width: Math.min(implicitWidth, parent.width)
                parts: !tile.showAlbum || !tile.modelData.album || tile.modelData.album === tile.modelData.name ? [] : radioId > 0 ? [{ text: tile.modelData.album, link: true }] : [{ text: tile.modelData.album, albumId: tile.modelData.albumId }]
                font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); onActivated: Actions.openRadio(radioId)
            }
        }

        Item {
            Layout.preferredWidth: Tokens.height8; Layout.fillHeight: true
            IconButton {
                objectName: "likeButton"; anchors.centerIn: parent; visible: tile.liked || tile.hovered || tile.visualFocus || hovered
                icon.name: tile.liked ? "" : "love-symbolic"; icon.source: tile.liked ? Tokens.likedIcon : ""
                icon.color: tile.liked ? Tokens.liked : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                text: tile.liked ? "取消喜欢" : "喜欢"; onClicked: Actions.toggleLike(tile.modelData)
            }
        }

        Item {
            id: endColumn; Layout.preferredWidth: tile.reordering ? Tokens.height8 * 2 + Tokens.space1 : Math.max(durationLabel.implicitWidth, Tokens.height8); Layout.fillHeight: true
            readonly property bool showAction: (tile.hovered || tile.visualFocus) && !tile.reordering
            Label { id: durationLabel; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; visible: !endColumn.showAction; text: tile.endText || Format.duration(tile.modelData.dur); font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            Row {
                anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; visible: tile.reordering; spacing: 0
                IconButton { enabled: tile.index > 0; icon.name: "go-up-symbolic"; text: "上移"; onClicked: tile.moveRequested(tile.index, -1) }
                IconButton { enabled: tile.canMoveDown; icon.name: "go-down-symbolic"; text: "下移"; onClicked: tile.moveRequested(tile.index, 1) }
            }
            IconButton { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; visible: endColumn.showAction; icon.name: tile.removable ? "list-remove-symbolic" : "overflow-menu"; text: tile.removable ? "移出队列" : "更多"; onClicked: tile.removable ? tile.removeRequested(tile.index) : Actions.trackMenu(tile.modelData, tile.menuContext) }
        }
    }
}
