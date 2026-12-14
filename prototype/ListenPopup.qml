// 一起听浮层面板
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

Popup {
    id: popup
    property bool active
    property bool busy
    signal startRequested()
    signal joinRequested()
    signal friendInviteRequested(double userId, string name)

    readonly property int shownRows: 6
    width: Tokens.trackColumn + 2 * Tokens.space3; padding: Tokens.space2; margins: Tokens.space2
    onAboutToShow: Source.refreshFriendsListening()

    background: Kirigami.ShadowedRectangle {
        color: Kirigami.Theme.backgroundColor; radius: Tokens.radiusLg; border.width: Tokens.line
        border.color: Qt.alpha(Kirigami.Theme.textColor, Tokens.tonal); shadow.size: Tokens.space4; shadow.yOffset: Tokens.space1
        shadow.color: Qt.alpha("black", Tokens.track)
    }

    function status(f) {
        if (f.inRoom) return "正在一起听";
        if (f.online) return f.description || "在线";
        return f.lastListen && f.lastTime > 0 ? "上次一起听 · " + Format.ago(f.lastTime) : f.description;
    }

    contentItem: ColumnLayout {
        spacing: 0
        ItemDelegate { Layout.fillWidth: true; enabled: popup.active && !popup.busy; icon.name: "group-symbolic"; text: "开始一起听"; onClicked: { popup.close(); popup.startRequested(); } }
        ItemDelegate { Layout.fillWidth: true; enabled: !popup.busy; icon.name: "insert-link-symbolic"; text: "用链接加入…"; onClicked: { popup.close(); popup.joinRequested(); } }
        Label {
            visible: Source.friendsListening.length > 0; Layout.fillWidth: true; Layout.topMargin: Tokens.space3
            Layout.bottomMargin: Tokens.space1; Layout.leftMargin: Tokens.space2; text: "好友"
            font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
        }
        ListView {
            id: friends; objectName: "listenFriends"; visible: count > 0; Layout.fillWidth: true
            Layout.preferredHeight: Math.min(count, popup.shownRows) * Tokens.trackRow
            clip: true; reuseItems: true; currentIndex: -1; boundsBehavior: Flickable.StopAtBounds
            model: Source.friendsListening; ScrollBar.vertical: AppScrollBar {}
            delegate: PersonRow {
                required property var modelData
                width: ListView.view.width; avatar: modelData.avatar || ""; pendant: modelData.avatarPendant || ""
                vipLevel: modelData.vipLevel || ""; name: modelData.name || ""; detail: popup.status(modelData)
                onClicked: { popup.close(); popup.friendInviteRequested(modelData.userId, modelData.name || ""); }
            }
        }
    }
}
