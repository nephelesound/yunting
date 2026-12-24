// 页面骨架：页头（标题/枢轴/面包屑 + 离线/账号/关于）+ 内容区
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: screen
    Kirigami.Theme.colorSet: Kirigami.Theme.View; Kirigami.Theme.inherit: false

    property alias heading: title.text; property alias pivots: title.pivots; property alias currentPivot: title.current
    property alias parentText: title.parentText; property bool loggedIn
    default property alias content: contentArea.data
    signal pivotActivated(string key); signal leaveRequested(); signal loginRequested()

    property Flickable scroller: null; property var kept: []; property bool findsInPage: false; property real pendingY: -1

    function saveView() {
        const props = {}; for (const name of screen.kept) props[name] = screen[name];
        return { props, y: screen.scroller ? screen.scroller.contentY - screen.scroller.originY : 0 };
    }
    function restoreView(view) {
        if (!view) return;
        for (const name in view.props) screen[name] = view.props[name];
        screen.pendingY = view.y; restoreTimeout.restart(); screen.applyPendingY();
    }
    function applyPendingY() {
        const f = screen.scroller; if (screen.pendingY < 0 || !f) return;
        const room = f.contentHeight - f.height;
        if (room < screen.pendingY && restoreTimeout.running) return;
        f.contentY = f.originY + Math.max(0, Math.min(screen.pendingY, room)); screen.pendingY = -1;
    }
    onScrollerChanged: screen.applyPendingY()
    Timer { id: restoreTimeout; interval: 3000; onTriggered: screen.applyPendingY() }
    Connections {
        target: screen.scroller; enabled: screen.pendingY >= 0
        function onContentHeightChanged() { screen.applyPendingY(); }
        function onHeightChanged() { screen.applyPendingY(); }
        function onMovementStarted() { screen.pendingY = -1; }
    }

    padding: 0; background: null; globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None

    ColumnLayout {
        anchors.fill: parent; anchors.topMargin: Tokens.space4; spacing: Tokens.space6

        RowLayout {
            Layout.fillWidth: true; Layout.leftMargin: Tokens.pageMargin - 2; Layout.rightMargin: Tokens.pageMargin
            Layout.preferredHeight: Tokens.height12; spacing: Tokens.space2

            PageTitle { id: title; Layout.fillWidth: true; Layout.preferredWidth: naturalWidth; Layout.maximumWidth: naturalWidth; onPivotActivated: key => screen.pivotActivated(key); onParentActivated: screen.leaveRequested() }
            Item { Layout.fillWidth: true }

            RowLayout {
                visible: !Source.online; spacing: Tokens.space1
                Kirigami.Icon { implicitWidth: Tokens.iconSm; implicitHeight: Tokens.iconSm; source: "network-offline-symbolic"; color: Kirigami.Theme.neutralTextColor; isMask: true }
                Label { text: "离线，显示的是上次的内容"; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                Button { implicitHeight: Tokens.height8; flat: true; text: "重试"; font.pixelSize: Tokens.textSm; onClicked: Source.retry() }
            }
            Kirigami.Separator { visible: !Source.online; Layout.preferredHeight: Tokens.iconSm; Layout.leftMargin: Tokens.space2; Layout.rightMargin: Tokens.space2 }

            AbstractButton {
                id: account; readonly property bool active: screen.loggedIn && !Source.sessionExpired
                Layout.rightMargin: account.active ? -Tokens.space2 : 0
                enabled: account.active && Source.account !== null && Source.account.id > 0; hoverEnabled: true; implicitHeight: Tokens.height8
                leftPadding: account.active ? Tokens.space1 : 0; rightPadding: account.active ? Tokens.space2 : 0
                Accessible.name: "账号：" + accountName.text; onClicked: Actions.openUser(Source.account.id)
                background: Rectangle { radius: Tokens.radius; color: Qt.alpha(Kirigami.Theme.highlightColor, account.down ? Tokens.tintPressed : account.hovered ? Tokens.tintHover : 0); border.width: account.visualFocus ? Tokens.lineStrong : 0; border.color: Kirigami.Theme.highlightColor }
                contentItem: RowLayout {
                    spacing: Tokens.space2
                    PersonAvatar { visible: account.active; implicitWidth: Tokens.height7; implicitHeight: Tokens.height7; name: screen.loggedIn ? Source.account.name : ""; source: screen.loggedIn ? Source.sized(Source.account.avatar, 96) : ""; pendant: screen.loggedIn ? Source.account.avatarPendant || "" : ""; pendantMinSize: 0 }
                    Label { id: accountName; text: Source.sessionExpired ? "登录已过期" : screen.loggedIn ? Source.account.name : "未登录"; font.pixelSize: Tokens.textSm; color: Source.sessionExpired ? Kirigami.Theme.neutralTextColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                    VipTag { Layout.alignment: Qt.AlignVCenter; level: account.active ? Source.account.vipLevel || "" : "" }
                }
            }
            Button { visible: !screen.loggedIn || Source.sessionExpired; implicitHeight: Tokens.height8; flat: true; icon.name: "view-barcode-qr"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm; text: Source.sessionExpired ? "重新登录" : "扫码登录"; font.pixelSize: Tokens.textSm; onClicked: screen.loginRequested() }
            IconButton { Layout.rightMargin: -Tokens.space2; icon.source: Tokens.aboutIcon; text: "关于云听"; onClicked: Actions.openAbout() }
        }

        Kirigami.InlineMessage {
            objectName: "sessionExpiredBanner"
            Layout.fillWidth: true; Layout.leftMargin: Tokens.pageMargin; Layout.rightMargin: Tokens.pageMargin
            visible: Source.sessionExpired; type: Kirigami.MessageType.Warning
            text: "登录已过期，VIP 曲目和个人数据暂时不可用，请重新登录"
            actions: Kirigami.Action { text: "重新登录"; icon.name: "view-barcode-qr"; onTriggered: screen.loginRequested() }
        }

        Item {
            Layout.fillWidth: true; Layout.fillHeight: true
            Item {
                id: contentArea; width: parent.width; height: parent.height
                ParallelAnimation {
                    running: true
                    OpacityAnimator { target: contentArea; from: 0; to: 1; duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut }
                    YAnimator { target: contentArea; from: Tokens.space2; to: 0; duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut }
                }
            }
        }
    }
}
