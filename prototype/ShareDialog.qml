// 分享对话框
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore
import org.kde.kirigami as Kirigami

AppDialog {
    id: share

    property string shareTitle; property string shareSubtitle; property string shareUrl; property string shareText; property string cover
    property real trackId: 0; property string copyError; property string imageStatus; property bool imageFailed: false
    readonly property var lines: share.trackId > 0 && share.visible ? Source.lyrics(share.trackId).filter(line => line.text.length > 0) : []
    title: "分享" + Source.quoted(share.shareTitle); preferredWidth: Tokens.measureMax + Tokens.trackColumn - Tokens.space6 * 2
    onOpened: { copied.which = ""; copyError = ""; imageStatus = ""; lyricChoice.currentIndex = 0; }

    QtObject { id: copied; property string which }
    Timer { id: copiedReset; interval: 1500; onTriggered: copied.which = "" }
    function flash(which) { copied.which = which; copiedReset.restart(); }
    function copy(which, text) { if (Clipboard.copy(text)) { copyError = ""; share.flash(which); } else { copyError = "复制失败，请手动选择链接"; copied.which = ""; } }
    function localPath(location) { return decodeURIComponent(String(StandardPaths.writableLocation(location)).replace(/^file:\/\//, "")); }
    function renderTo(path, done) { card.grabToImage(result => done(result.saveToFile(path)), Qt.size(3 * card.width, 3 * card.height)); }
    function saveImage() {
        const name = ("云听 " + share.shareTitle).replace(/[\/\\:*?"<>|]/g, " ").trim() + ".png";
        share.renderTo(share.localPath(StandardPaths.PicturesLocation) + "/" + name, ok => {
            share.imageFailed = !ok; share.imageStatus = ok ? "已保存到「图片」文件夹" : "保存失败：「图片」文件夹不可写";
            if (ok) share.flash("save");
        });
    }
    function copyImage() {
        share.renderTo(share.localPath(StandardPaths.CacheLocation) + "/share-card.png", ok => {
            const done = ok && Clipboard.copyImage(share.localPath(StandardPaths.CacheLocation) + "/share-card.png");
            share.imageFailed = !done; share.imageStatus = done ? "" : "复制图片失败，可以先保存再发送";
            if (done) share.flash("image");
        });
    }

    RowLayout {
        Layout.fillWidth: true; Layout.margins: Tokens.space3; spacing: Tokens.space6

        ColumnLayout {
            Layout.alignment: Qt.AlignTop; Layout.preferredWidth: card.width / 2; Layout.maximumWidth: card.width / 2; spacing: Tokens.space3
            Item {
                implicitWidth: card.width / 2; implicitHeight: card.height / 2
                ShareCard {
                    id: card; scale: 1 / 2; transformOrigin: Item.TopLeft; title: share.shareTitle; subtitle: share.shareSubtitle
                    cover: share.cover; url: share.visible ? share.shareUrl : ""
                    lines: lyricChoice.currentIndex > 0 ? share.lines.slice(lyricChoice.currentIndex - 1, lyricChoice.currentIndex + 1) : []
                }
            }
            ComboBox { id: lyricChoice; visible: share.lines.length > 0; Layout.fillWidth: true; model: ["不放歌词"].concat(share.lines.map(line => line.text)) }
            RowLayout {
                Layout.fillWidth: true; spacing: Tokens.space2
                Button { Layout.fillWidth: true; implicitHeight: Tokens.height8; icon.name: copied.which === "save" ? "checkmark" : "document-save"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm; text: copied.which === "save" ? "已保存" : "保存图片"; font.pixelSize: Tokens.textSm; onClicked: share.saveImage() }
                Button { Layout.fillWidth: true; implicitHeight: Tokens.height8; icon.name: copied.which === "image" ? "checkmark" : "edit-copy"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm; text: copied.which === "image" ? "已复制" : "复制图片"; font.pixelSize: Tokens.textSm; onClicked: share.copyImage() }
            }
            Label { Layout.fillWidth: true; visible: text.length > 0; text: share.imageStatus; font.pixelSize: Tokens.textSm; color: share.imageFailed ? Kirigami.Theme.negativeTextColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); wrapMode: Text.Wrap }
        }

        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: Tokens.space4

            ColumnLayout {
                Layout.fillWidth: true; spacing: Tokens.space2
                AbstractButton {
                    id: linkButton; Layout.fillWidth: true; implicitHeight: Tokens.height8; hoverEnabled: true; leftPadding: Tokens.space3; rightPadding: Tokens.space3
                    Accessible.name: "复制链接 " + share.shareUrl; ToolTip.text: "点击复制链接"; ToolTip.visible: hovered && copied.which !== "link"; ToolTip.delay: 600
                    onClicked: share.copy("link", share.shareUrl)
                    background: Rectangle {
                        radius: Tokens.radius; color: Qt.alpha(Kirigami.Theme.highlightColor, linkButton.down ? Tokens.tintPressed : linkButton.hovered ? Tokens.tintHover : Tokens.placeholder)
                        border.width: linkButton.visualFocus ? Tokens.lineStrong : 0; border.color: Kirigami.Theme.highlightColor
                        Behavior on color { ColorAnimation { duration: Tokens.motionFast } }
                    }
                    contentItem: RowLayout {
                        spacing: Tokens.space2
                        Label { Layout.fillWidth: true; text: share.shareUrl; font.pixelSize: Tokens.textSm; elide: Text.ElideMiddle }
                        Kirigami.Icon { implicitWidth: Tokens.iconSm; implicitHeight: Tokens.iconSm; source: copied.which === "link" ? "checkmark" : "edit-copy"; color: copied.which === "link" ? Kirigami.Theme.positiveTextColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); isMask: true }
                    }
                }
                RowLayout {
                    spacing: Tokens.space2
                    AccentButton { icon.name: copied.which === "link" ? "checkmark" : "edit-copy"; text: copied.which === "link" ? "已复制" : "复制链接"; onClicked: share.copy("link", share.shareUrl) }
                    Button { implicitHeight: Tokens.height8; icon.name: copied.which === "info" ? "checkmark" : "edit-copy"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm; text: copied.which === "info" ? "已复制" : "复制信息"; font.pixelSize: Tokens.textSm; onClicked: share.copy("info", share.shareText + "\n" + share.shareUrl) }
                    Button { implicitHeight: Tokens.height8; icon.name: "internet-web-browser"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm; text: "在浏览器打开"; font.pixelSize: Tokens.textSm; onClicked: Qt.openUrlExternally(share.shareUrl) }
                }
                Label { Layout.fillWidth: true; visible: text.length > 0; text: share.copyError; font.pixelSize: Tokens.textSm; color: Kirigami.Theme.negativeTextColor; wrapMode: Text.Wrap }
            }

            Loader { id: targets; Layout.fillWidth: true; active: share.visible && share.shareUrl.length > 0; visible: status === Loader.Ready; source: "ShareTargets.qml" }
            Binding { target: targets.item; property: "url"; value: share.shareUrl; when: targets.status === Loader.Ready }
            Binding { target: targets.item; property: "title"; value: share.shareTitle; when: targets.status === Loader.Ready }
            Binding { target: targets.item; property: "text"; value: share.shareText; when: targets.status === Loader.Ready }

            Item {
                id: scanArea; readonly property real side: Math.max(3 * Tokens.height8, Math.min(scanArea.height, scanArea.width / 2, card.width / 2))
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: 3 * Tokens.height8
                RowLayout {
                    anchors.left: parent.left; anchors.bottom: parent.bottom; spacing: Tokens.space3
                    QrCode { maxSide: scanArea.side; content: share.visible ? share.shareUrl : "" }
                    Label { Layout.alignment: Qt.AlignVCenter; text: "用手机扫码打开"; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                }
            }
        }
    }
}
