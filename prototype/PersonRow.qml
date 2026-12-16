// 人物行
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

AbstractButton {
    id: row
    property bool pooled
    ListView.onPooled: { row.pooled = true; row.focus = false; }
    ListView.onReused: row.pooled = false
    GridView.onPooled: row.focus = false

    property string avatar
    property string pendant
    property string vipLevel
    property string name
    property string detail
    property var tags: []
    property string meta
    property int unread
    property bool current

    implicitHeight: Tokens.trackRow; leftPadding: Tokens.space1; rightPadding: Tokens.space3
    hoverEnabled: true; Accessible.name: row.name

    background: Rectangle {
        radius: Tokens.radius
        color: Qt.alpha(Kirigami.Theme.highlightColor,
                        row.down ? Tokens.tintPressed : row.current ? (row.hovered ? Tokens.tonalHover : Tokens.tonal) : row.hovered ? Tokens.tintHover : 0)
        border.width: row.visualFocus ? Tokens.lineStrong : 0; border.color: Kirigami.Theme.highlightColor
        Behavior on color {
            enabled: !row.pooled && (!row.ListView.view || !row.ListView.view.moving) && (!row.GridView.view || !row.GridView.view.moving)
            ColorAnimation { duration: Tokens.motionFast }
        }
    }

    contentItem: RowLayout {
        spacing: Tokens.space3
        PersonAvatar { implicitWidth: Tokens.height10; implicitHeight: Tokens.height10; name: row.name; source: row.avatar; pendant: row.pendant }
        ColumnLayout {
            Layout.fillWidth: true; Layout.preferredWidth: 0; spacing: 0
            RowLayout {
                Layout.fillWidth: true; spacing: Tokens.space2
                ListLabel {
                    Layout.fillWidth: true; Layout.maximumWidth: Math.ceil(implicitWidth); text: row.name
                    font.pixelSize: Tokens.textBase; font.weight: row.unread > 0 ? Font.DemiBold : Font.Normal; elide: Text.ElideRight
                }
                VipTag { level: row.vipLevel }
                Repeater { model: row.tags; delegate: Tag { required property var modelData; text: modelData.text; muted: modelData.muted === true } }
                Item { Layout.fillWidth: true }
                Label { visible: text.length > 0; text: row.meta; font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            }
            RowLayout {
                Layout.fillWidth: true; visible: row.detail.length > 0 || row.unread > 0; spacing: Tokens.space2
                ListLabel { Layout.fillWidth: true; text: row.detail; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight; maximumLineCount: 1 }
                Label { visible: row.unread > 0; text: row.unread > 99 ? "99+" : row.unread; font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            }
        }
    }
}
