// 封面与占位
import QtQuick
import org.kde.kirigami as Kirigami

Item {
    id: cover
    property alias source: image.source; property int pixelSize: 300; property int radius: Tokens.radius
    property bool shadowed: false; property bool waited: false
    function watchLoading() { if (image.status === Image.Loading) { cover.waited = false; patience.restart(); } else patience.stop(); }
    Component.onCompleted: cover.watchLoading()
    Timer { id: patience; interval: Tokens.motionFast; onTriggered: cover.waited = true }

    Rectangle {
        anchors.fill: parent; radius: cover.radius; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.placeholder); visible: image.status !== Image.Ready
        Kirigami.Icon { anchors.centerIn: parent; width: cover.width < Tokens.height12 * 2 ? Tokens.iconSm : Tokens.iconLg; height: width; source: "emblem-music-symbolic"; color: Kirigami.Theme.textColor; isMask: true; opacity: Tokens.faded }
    }
    Image { id: image; anchors.fill: parent; sourceSize: Qt.size(cover.pixelSize, cover.pixelSize); fillMode: Image.PreserveAspectCrop; asynchronous: true; visible: false; onStatusChanged: cover.watchLoading(); onSourceChanged: { cover.waited = false; cover.watchLoading(); } }
    Kirigami.ShadowedTexture {
        objectName: "coverTexture"; anchors.fill: parent; source: image.status === Image.Ready ? image : null; radius: cover.radius; color: "transparent"
        shadow.size: cover.shadowed ? Tokens.contactShadowSize : 0; shadow.yOffset: cover.shadowed ? Tokens.contactShadowY : 0
        shadow.color: Qt.alpha("black", Tokens.contactShadowOpacity); opacity: image.status === Image.Ready ? 1 : 0
        Behavior on opacity { enabled: cover.waited && image.status === Image.Ready; OpacityAnimator { duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
    }
}
