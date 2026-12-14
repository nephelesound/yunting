// 页头提示条
import QtQuick
import org.kde.kirigami as Kirigami

Item {
    id: toast
    property string message
    property string actionText
    property var action: null
    property bool failure: false

    function show(message, timeout, actionText, action, failure) {
        toast.message = message; toast.actionText = actionText || ""; toast.action = action || null;
        toast.failure = failure === true;
        hide.interval = typeof timeout === "number" ? timeout : (timeout === "long" || toast.failure) ? 6000 : 3500;
        bar.visible = true; hide.restart();
    }

    Timer { id: hide; running: bar.visible && !hover.hovered; onTriggered: bar.visible = false }
    TextMetrics { id: messageWidth; font: Kirigami.Theme.defaultFont; text: toast.message }
    TextMetrics { id: actionWidth; font: Kirigami.Theme.defaultFont; text: toast.actionText }

    Kirigami.InlineMessage {
        id: bar; anchors.horizontalCenter: parent.horizontalCenter
        y: Tokens.space4 + Math.max(0, (Tokens.height12 - height) / 2)
        width: Math.min(Math.ceil(messageWidth.advanceWidth) + Tokens.iconMd + Tokens.height8 + 4 * Tokens.space3
                        + (toast.actionText ? Math.ceil(actionWidth.advanceWidth) + 2 * Tokens.space4 + Tokens.space2 : 0),
                        parent.width - 2 * Tokens.pageMargin)
        visible: false; type: toast.failure ? Kirigami.MessageType.Error : Kirigami.MessageType.Information
        text: toast.message; showCloseButton: true
        actions: Kirigami.Action {
            visible: toast.actionText.length > 0; text: toast.actionText
            onTriggered: { bar.visible = false; if (toast.action) toast.action(); }
        }
        HoverHandler { id: hover }
    }
}
