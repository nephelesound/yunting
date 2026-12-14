// 区块枢轴标签行
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

Row {
    id: pivot
    property var items: []
    property string current
    property int rowHeight: Tokens.height10
    property int fontSize: Tokens.text2xl
    signal activated(string key)

    spacing: Tokens.space6
    Repeater {
        model: pivot.items
        delegate: Label {
            id: tab
            required property var modelData
            readonly property bool active: modelData.key === pivot.current
            height: pivot.rowHeight; verticalAlignment: Text.AlignVCenter; text: modelData.text
            font.pixelSize: pivot.fontSize; font.weight: Font.Light
            activeFocusOnTab: !tab.active; font.underline: tab.activeFocus
            opacity: active ? 1 : hover.hovered || tab.activeFocus ? Tokens.navHover : Tokens.navInactive
            Behavior on opacity { NumberAnimation { duration: Tokens.motionFast; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
            Accessible.role: Accessible.PageTab; Accessible.name: text
            Keys.onReturnPressed: pivot.activated(tab.modelData.key)
            Keys.onSpacePressed: pivot.activated(tab.modelData.key)
            HoverHandler { id: hover; enabled: !tab.active; cursorShape: Qt.PointingHandCursor }
            TapHandler { enabled: !tab.active; onTapped: pivot.activated(tab.modelData.key) }
        }
    }
}
