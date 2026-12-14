// 展示标题行（枢轴与面包屑）
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls

Row {
    id: title
    property string text
    property var pivots: []
    property string current
    property string parentText
    signal pivotActivated(string key)
    signal parentActivated()

    readonly property var items: title.parentText.length > 0 ? [{ key: "..", text: title.parentText }, { key: "", text: title.text }]
        : title.pivots.length > 0 ? title.pivots : [{ key: "", text: title.text }]
    readonly property real naturalWidth: {
        void metrics.font;
        return title.items.reduce((w, it) => w + Math.ceil(metrics.advanceWidth(it.text)), 0) + title.spacing * (title.items.length - 1);
    }
    FontMetrics { id: metrics; font.pixelSize: Tokens.text4xl; font.weight: Font.Light }
    spacing: Tokens.space6; clip: true

    Repeater {
        model: title.items
        delegate: Label {
            id: item
            required property var modelData
            required property int index
            readonly property bool active: modelData.key === title.current || modelData.key === ""
            width: Math.max(0, Math.min(implicitWidth, title.width - item.x))
            anchors.baseline: title.top; anchors.baselineOffset: metrics.ascent
            text: modelData.text; font.pixelSize: Tokens.text4xl; font.weight: Font.Light; elide: Text.ElideRight
            activeFocusOnTab: !item.active; font.underline: item.activeFocus
            opacity: active ? 1 : hover.hovered || item.activeFocus ? Tokens.navHover : Tokens.navInactive
            Behavior on opacity { NumberAnimation { duration: Tokens.motionFast; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
            Accessible.role: item.modelData.key === ".." ? Accessible.Link : Accessible.PageTab
            Accessible.name: item.modelData.text
            function activate() { if (item.modelData.key === "..") title.parentActivated(); else title.pivotActivated(item.modelData.key); }
            Keys.onReturnPressed: item.activate()
            Keys.onSpacePressed: item.activate()
            HoverHandler { id: hover; enabled: !item.active; cursorShape: Qt.PointingHandCursor }
            TapHandler { enabled: !item.active; onTapped: item.activate() }
        }
    }
}
