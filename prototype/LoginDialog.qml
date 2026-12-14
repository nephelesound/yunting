// 扫码 / Cookie 登录对话框
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.kde.prison as Prison

AppDialog {
    id: dialog
    required property var session
    readonly property string state: dialog.session.state
    readonly property bool webMode: dialog.session.loginMode === "web"
    property bool cookieOpen: false; property string cookieError: ""; property bool cookiePending: false

    title: "扫码登录"
    onOpened: { dialog.cookieError = ""; dialog.cookiePending = false; if (dialog.state === "idle" || dialog.state === "done" || dialog.state === "error") dialog.session.start(); }
    onClosed: { cookieText.text = ""; dialog.cookieOpen = false; if (dialog.state !== "done") dialog.session.cancel(); }
    onStateChanged: if (dialog.state === "done") dialog.close()
    Connections { target: dialog.session; function onLoginFailed(message) { dialog.cookiePending = false; dialog.cookieError = message; } }

    ColumnLayout {
        Layout.fillWidth: true; Layout.margins: Tokens.space3; spacing: Tokens.space4

        Item {
            Layout.alignment: Qt.AlignHCenter; Layout.preferredWidth: Tokens.tileLg + Tokens.space6 * 2; Layout.preferredHeight: Layout.preferredWidth
            Rectangle { anchors.fill: parent; radius: Tokens.radiusLg; color: "white" }
            Prison.Barcode { anchors.fill: parent; anchors.margins: Tokens.space6; visible: dialog.session.qrContent.length > 0; barcodeType: Prison.Barcode.QRCode; content: dialog.session.qrContent; opacity: dialog.state === "expired" ? Tokens.faded : 1 }
            BusyIndicator { anchors.centerIn: parent; running: visible; visible: dialog.session.qrContent.length === 0 && dialog.state !== "expired" && dialog.state !== "error" }
            Button { anchors.centerIn: parent; visible: dialog.state === "expired" || dialog.state === "error"; icon.name: "view-refresh-symbolic"; text: dialog.state === "error" ? "重新获取" : "刷新二维码"; onClicked: dialog.session.start() }
        }

        Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; font.pixelSize: Tokens.textBase; font.weight: Font.Medium; text: dialog.state === "scanned" ? "已扫码，请在手机上确认登录" : dialog.state === "expired" ? "二维码已过期" : dialog.state === "error" ? "二维码获取失败" : "打开网易云音乐 App，扫一扫" }
        Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); wrapMode: Text.Wrap; text: dialog.state === "scanned" ? "确认后这里会自动完成登录" : dialog.state === "expired" ? "每个二维码只在几分钟内有效" : dialog.state === "error" ? "检查网络后重试" : "登录后可播放 VIP 曲目，并同步每日推荐与红心歌曲" }

        RowLayout {
            Layout.alignment: Qt.AlignHCenter; spacing: Tokens.space2
            ButtonGroup { id: loginModeGroup; exclusive: true }
            Button { id: loginModeClient; objectName: "loginModeClient"; text: "客户端扫码"; checkable: true; checked: !dialog.webMode; ButtonGroup.group: loginModeGroup; onClicked: dialog.session.loginMode = "client" }
            Button { id: loginModeWeb; objectName: "loginModeWeb"; text: "网页扫码"; checkable: true; checked: dialog.webMode; ButtonGroup.group: loginModeGroup; onClicked: dialog.session.loginMode = "web" }
        }

        Button {
            objectName: "cookieLoginToggle"; Layout.alignment: Qt.AlignHCenter; flat: true; text: dialog.cookieOpen ? "收起 Cookie 登录" : "用 Cookie 登录"
            onClicked: { dialog.cookieOpen = !dialog.cookieOpen; dialog.cookieError = ""; if (dialog.cookieOpen) cookieText.forceActiveFocus(); }
        }
        FormCard.FormPasswordFieldDelegate { id: cookieText; objectName: "cookieLoginField"; visible: dialog.cookieOpen; label: "Cookie"; placeholderText: "MUSIC_U 或整段 Cookie" }
        Label {
            Layout.fillWidth: true; visible: dialog.cookieOpen && dialog.cookieError.length === 0
            text: "粘贴浏览器里的 Cookie（MUSIC_U=…; __csrf=…），或只粘贴 MUSIC_U 的值。Cookie 等同于账号密码：只粘贴你自己的，也不要发给任何人"
            font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); wrapMode: Text.Wrap
        }
        RowLayout {
            visible: dialog.cookieOpen; Layout.fillWidth: true; spacing: Tokens.space2
            Label { objectName: "cookieLoginError"; Layout.fillWidth: true; visible: dialog.cookieError.length > 0; text: dialog.cookieError; color: Kirigami.Theme.negativeTextColor; font.pixelSize: Tokens.textSm; wrapMode: Text.Wrap }
            Button {
                objectName: "cookieLoginButton"; Layout.alignment: Qt.AlignRight; text: dialog.cookiePending ? "登录中…" : "登录"
                enabled: cookieText.text.trim().length > 0 && !dialog.cookiePending
                onClicked: { dialog.cookieError = ""; dialog.cookiePending = true; dialog.session.loginWithCookie(cookieText.text); }
            }
        }
    }
}
