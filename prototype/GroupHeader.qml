// 分组标题行
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: header
    property string text
    property string actionText
    property var pivots: []
    property string current
    signal actionTriggered()
    signal pivotActivated(string key)

    Layout.fillWidth: true; Layout.bottomMargin: Tokens.space3; implicitHeight: Tokens.height10

    Label {
        visible: header.pivots.length === 0
        anchors.left: parent.left; anchors.right: action.visible ? action.left : parent.right
        anchors.rightMargin: action.visible ? Tokens.space4 : 0; anchors.verticalCenter: parent.verticalCenter
        text: header.text; font.pixelSize: Tokens.text2xl; font.weight: Font.Light; elide: Text.ElideRight
    }
    Pivot { visible: header.pivots.length > 0; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; items: header.pivots; current: header.current; onActivated: key => header.pivotActivated(key) }
    Button {
        id: action; anchors.right: parent.right; anchors.rightMargin: -Tokens.space2; anchors.verticalCenter: parent.verticalCenter
        visible: header.actionText.length > 0; implicitHeight: Tokens.height8; flat: true
        text: header.actionText; font.pixelSize: Tokens.textSm; onClicked: header.actionTriggered()
    }
}
