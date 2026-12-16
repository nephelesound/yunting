// 通用资源行（封面 + 名称 + 说明）
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

AbstractButton {
    id: row
    property string cover
    property string title
    property string detail
    property real aspect: 1
    property bool round

    implicitHeight: Tokens.trackRow; leftPadding: Tokens.space1; rightPadding: Tokens.space3
    hoverEnabled: row.enabled; Accessible.name: row.title

    background: Rectangle {
        radius: Tokens.radius
        color: Qt.alpha(Kirigami.Theme.highlightColor, row.down ? Tokens.tintPressed : row.hovered ? Tokens.tintHover : 0)
        border.width: row.visualFocus ? Tokens.lineStrong : 0; border.color: Kirigami.Theme.highlightColor
        Behavior on color { ColorAnimation { duration: Tokens.motionFast } }
    }
    contentItem: RowLayout {
        spacing: Tokens.space3
        Cover {
            Layout.preferredHeight: Tokens.height10; Layout.preferredWidth: Math.round(Tokens.height10 * row.aspect)
            source: Source.sized(row.cover, 160); pixelSize: 160; radius: row.round ? Tokens.height10 / 2 : Tokens.radius
        }
        ColumnLayout {
            Layout.fillWidth: true; Layout.preferredWidth: 0; spacing: 0
            ListLabel { Layout.fillWidth: true; text: row.title; font.pixelSize: Tokens.textBase; elide: Text.ElideRight }
            ListLabel { Layout.fillWidth: true; visible: text.length > 0; text: row.detail; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight }
        }
    }
}
