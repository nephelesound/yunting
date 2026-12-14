// 32x32 图标按钮
import QtQuick
import QtQuick.Controls
import org.kde.kirigami as Kirigami

ToolButton {
    id: button
    property string glyph
    implicitWidth: Tokens.height8; implicitHeight: Tokens.height8; padding: Tokens.space2
    icon.width: Tokens.iconSm; icon.height: Tokens.iconSm; display: AbstractButton.IconOnly

    background: Rectangle {
        radius: Tokens.radius
        color: Qt.alpha(Kirigami.Theme.highlightColor, button.down ? Tokens.tintPressed : button.hovered ? Tokens.tintHover : 0)
        border.width: button.visualFocus ? Tokens.lineStrong : 0; border.color: Kirigami.Theme.highlightColor
        Behavior on color { ColorAnimation { duration: Tokens.motionFast } }
    }
    contentItem: Item {
        implicitWidth: Tokens.iconSm; implicitHeight: Tokens.iconSm
        Kirigami.Icon {
            anchors.fill: parent; visible: button.glyph === ""
            source: button.icon.name !== "" ? button.icon.name : button.icon.source; isMask: button.icon.name === ""
            color: button.icon.color.a > 0 ? button.icon.color : Kirigami.Theme.textColor
        }
        Label {
            anchors.centerIn: parent; visible: button.glyph !== ""; text: button.glyph
            font.pixelSize: Tokens.textSm; font.weight: Font.DemiBold
            color: button.icon.color.a > 0 ? button.icon.color : Kirigami.Theme.textColor
        }
    }
    ToolTip.text: text; ToolTip.visible: hovered; ToolTip.delay: 600
}
