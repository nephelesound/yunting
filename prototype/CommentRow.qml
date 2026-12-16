// 评论行（评论区与楼中楼共用）
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

RowLayout {
    id: row
    property var comment: ({}); property bool likeable: true; property bool threadOpen
    property real threadOf: 0; property bool expanded: false; property bool huggable: false
    signal likeRequested(bool liked); signal threadToggled(); signal hugRequested()

    property Menu commentMenu: null
    function openMenu(item, x, y) {
        if (!row.commentMenu) row.commentMenu = menuComponent.createObject(row);
        row.commentMenu.popup(item, x, y);
    }
    function resetForReuse() { row.commentMenu?.close(); row.expanded = false; }

    TapHandler { acceptedButtons: Qt.RightButton; onTapped: eventPoint => row.openMenu(row, eventPoint.position.x, eventPoint.position.y) }
    HoverHandler { id: rowHover }
    Component {
        id: menuComponent
        Menu {
            MenuItem { visible: row.huggable; height: visible ? implicitHeight : 0; icon.name: "love"; text: "抱一抱"; onTriggered: row.hugRequested() }
            MenuItem { readonly property string copyText: row.comment.content || (row.voice ? row.voice.text || "" : ""); visible: copyText !== ""; height: visible ? implicitHeight : 0; icon.name: "edit-copy"; text: "复制评论"; onTriggered: Clipboard.copy(copyText) }
        }
    }

    readonly property var voice: row.comment.voice && row.comment.voice.url ? row.comment.voice : null
    readonly property var quoted: row.comment.beReplied && row.comment.beReplied.length > 0 && row.comment.beReplied[0].id !== row.threadOf ? row.comment.beReplied[0] : null
    spacing: Tokens.space3

    PersonAvatar {
        Layout.alignment: Qt.AlignTop; implicitWidth: Tokens.height8; implicitHeight: Tokens.height8
        name: row.comment.user || ""; source: row.comment.avatar || ""; pendant: row.comment.avatarPendant || ""
        HoverHandler { enabled: (row.comment.userId || 0) > 0; cursorShape: Qt.PointingHandCursor }
        TapHandler { enabled: (row.comment.userId || 0) > 0; onTapped: Actions.openUser(row.comment.userId) }
    }

    ColumnLayout {
        Layout.fillWidth: true; spacing: Tokens.space1

        RowLayout {
            Layout.fillWidth: true; spacing: Tokens.space2
            LinkText { Layout.fillWidth: true; Layout.maximumWidth: Math.ceil(implicitWidth); parts: [{ text: row.comment.user || "", link: (row.comment.userId || 0) > 0 }]; font.pixelSize: Tokens.textSm; color: Kirigami.Theme.textColor; elide: Text.ElideRight; onActivated: Actions.openUser(row.comment.userId) }
            VipTag { level: row.comment.vipLevel || "" }
            Label { text: Format.commentTime(row.comment.time); font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            Item { Layout.fillWidth: true }
            IconButton { opacity: rowHover.hovered || row.commentMenu?.visible ? 1 : 0; enabled: opacity > 0; implicitWidth: Tokens.height7; implicitHeight: Tokens.height7; icon.name: "overflow-menu"; text: "更多"; onClicked: row.openMenu(this, 0, height) }
            AbstractButton {
                id: like; readonly property bool liked: row.comment.liked === true
                enabled: row.likeable && ((row.comment.id || 0) > 0 || !Source.live)
                implicitHeight: Tokens.height7; leftPadding: Tokens.space1; rightPadding: Tokens.space1; hoverEnabled: true
                Accessible.name: like.liked ? "取消点赞评论" : "点赞评论"
                background: Rectangle { radius: Tokens.radius; color: Qt.alpha(Kirigami.Theme.highlightColor, like.down ? Tokens.tintPressed : like.hovered ? Tokens.tintHover : 0) }
                contentItem: RowLayout {
                    spacing: Tokens.space1
                    Kirigami.Icon { implicitWidth: Tokens.iconSm; implicitHeight: Tokens.iconSm; source: like.liked ? Tokens.upvotedIcon : Tokens.upvoteIcon; color: like.liked ? Tokens.liked : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); isMask: true }
                    Label { text: Format.count(row.comment.likes || 0); font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: like.liked ? Tokens.liked : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                }
                onClicked: row.likeRequested(!like.liked)
            }
        }

        LinkText { Layout.fillWidth: true; visible: row.quoted !== null; parts: row.quoted ? [{ text: "回复 @" + row.quoted.user, link: (row.quoted.userId || 0) > 0 }, { text: row.quoted.content }] : []; separator: "："; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight; onActivated: Actions.openUser(row.quoted.userId) }
        Label { id: content; Layout.fillWidth: true; visible: text !== ""; text: row.comment.content || ""; textFormat: Text.PlainText; font.pixelSize: Tokens.textBase; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineBase; wrapMode: Text.Wrap; maximumLineCount: row.expanded ? 1000 : 6; elide: Text.ElideRight }
        Loader {
            Layout.fillWidth: true; Layout.topMargin: content.visible ? Tokens.space1 : 0
            active: row.voice !== null; visible: active
            sourceComponent: RowLayout {
                spacing: Tokens.space3
                VoiceClip { voice: row.voice || {} }
                Label { Layout.fillWidth: true; visible: text !== ""; text: row.voice?.text || ""; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight }
            }
        }
        Row {
            spacing: Tokens.space4; visible: content.truncated || row.expanded || (row.comment.replyCount || 0) > 0
            LinkText { id: expandLink; objectName: "expandLink"; visible: content.truncated || row.expanded; parts: [{ text: row.expanded ? "收起" : "展开全文", link: true }]; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); onActivated: row.expanded = !row.expanded }
            LinkText { id: threadLink; objectName: "threadLink"; visible: (row.comment.replyCount || 0) > 0; parts: [{ text: row.threadOpen ? "收起回复" : Format.count(row.comment.replyCount || 0) + " 条回复", link: true }]; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); onActivated: row.threadToggled() }
        }
    }
}
