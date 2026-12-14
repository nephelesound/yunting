// 分享图（3:4 竖图）
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.prison as Prison

Item {
    id: card
    property string title; property string subtitle; property string cover; property string url; property var lines: []
    readonly property int maxLines: 3; readonly property int pad: 2 * Tokens.space4; readonly property color inkSecondary: Qt.alpha("white", Tokens.desktopInk)

    implicitWidth: Tokens.shareCardWidth; implicitHeight: Tokens.shareCardWidth * 4 / 3; clip: true
    Rectangle { anchors.fill: parent; color: Tokens.shareBlank }
    Image { anchors.fill: parent; source: card.cover ? Source.sized(card.cover, 8) : ""; sourceSize.width: 8; sourceSize.height: 8; fillMode: Image.PreserveAspectCrop; smooth: true; asynchronous: true }
    Rectangle { anchors.fill: parent; color: Qt.alpha("black", Tokens.shareScrim) }

    ColumnLayout {
        anchors.fill: parent; anchors.margins: card.pad; spacing: Tokens.space4

        Cover { visible: card.lines.length === 0; Layout.preferredWidth: 32 * Tokens.space2; Layout.preferredHeight: 32 * Tokens.space2; source: card.cover ? Source.sized(card.cover, 1024) : ""; pixelSize: 1024 }
        ColumnLayout {
            visible: card.lines.length === 0; Layout.fillWidth: true; spacing: Tokens.space1
            Label { Layout.fillWidth: true; text: card.title; color: "white"; font.pixelSize: Tokens.text2xl; font.weight: Font.DemiBold; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.line2xl; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
            Label { Layout.fillWidth: true; visible: text.length > 0; text: card.subtitle; color: card.inkSecondary; font.pixelSize: Tokens.textBase; elide: Text.ElideRight }
        }

        RowLayout {
            visible: card.lines.length > 0; Layout.fillWidth: true; spacing: Tokens.space3
            Cover { Layout.preferredWidth: Tokens.height12; Layout.preferredHeight: Tokens.height12; source: card.cover ? Source.sized(card.cover, 192) : ""; pixelSize: 192 }
            ColumnLayout {
                Layout.fillWidth: true; spacing: 0
                Label { Layout.fillWidth: true; text: card.title; color: "white"; font.pixelSize: Tokens.textBase; font.weight: Font.DemiBold; elide: Text.ElideRight }
                Label { Layout.fillWidth: true; visible: text.length > 0; text: card.subtitle; color: card.inkSecondary; font.pixelSize: Tokens.textSm; elide: Text.ElideRight }
            }
        }
        ColumnLayout {
            visible: card.lines.length > 0; Layout.fillWidth: true; Layout.fillHeight: true; spacing: Tokens.space4
            Item { Layout.fillHeight: true }
            Repeater {
                model: card.lines
                ColumnLayout {
                    id: lyric; required property var modelData; Layout.fillWidth: true; spacing: Tokens.space1
                    Label { Layout.fillWidth: true; text: lyric.modelData.text; color: "white"; font.pixelSize: Tokens.text2xl; font.weight: Font.DemiBold; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.line2xl; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
                    Label { Layout.fillWidth: true; visible: text.length > 0; text: lyric.modelData.tr || ""; color: card.inkSecondary; font.pixelSize: Tokens.textSm; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineSm; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight }
                }
            }
            Item { Layout.fillHeight: true }
        }

        Item { visible: card.lines.length === 0; Layout.fillHeight: true }

        RowLayout {
            Layout.fillWidth: true; spacing: Tokens.space3
            ColumnLayout { Layout.fillWidth: true; Layout.alignment: Qt.AlignBottom; spacing: 0; Label { text: "云听"; color: "white"; font.pixelSize: Tokens.textSm; font.weight: Font.DemiBold } Label { visible: qr.visible; text: "扫码收听"; color: card.inkSecondary; font.pixelSize: Tokens.textXs } }
            Rectangle {
                id: qr; visible: card.url.length > 0; Layout.preferredWidth: Tokens.height12; Layout.preferredHeight: Tokens.height12; radius: Tokens.radius; color: "white"
                Prison.Barcode { anchors.fill: parent; anchors.margins: Tokens.space1; barcodeType: Prison.Barcode.QRCode; content: card.url; textureSize: Qt.size(240, 240); smooth: false }
            }
        }
    }
}
