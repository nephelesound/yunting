// 圆形人物头像与挂件
import QtQuick
import org.kde.kirigami as Kirigami

Item {
    id: avatar
    property string name
    property string source
    property string pendant
    property int pendantMinSize: Tokens.height8
    property int pendantRetry: 0
    readonly property string pendantSource: {
        if (avatar.pendant.length === 0 || avatar.width < avatar.pendantMinSize) return "";
        if (avatar.pendantRetry <= 0) return avatar.pendant;
        return avatar.pendant + (avatar.pendant.indexOf("?") >= 0 ? "&" : "?") + "_retry=" + avatar.pendantRetry;
    }
    onPendantChanged: { avatar.pendantRetry = 0; pendantRetryTimer.stop(); }
    property int decodeSize: 2 * Math.max(avatar.width, avatar.height)
    readonly property bool hasImage: image.status === Image.Ready
    Accessible.role: Accessible.Graphic; Accessible.name: avatar.name

    Rectangle {
        anchors.fill: parent; radius: width / 2; visible: !avatar.hasImage; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.tonal)
        Kirigami.Icon {
            anchors.centerIn: parent; width: parent.width / 2; height: width
            source: "avatar-default-symbolic"; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); isMask: true
        }
    }
    Kirigami.ShadowedImage {
        id: image; anchors.fill: parent; visible: avatar.hasImage; radius: width / 2; source: avatar.source
        sourceSize.width: avatar.decodeSize; sourceSize.height: avatar.decodeSize; fillMode: Image.PreserveAspectCrop; asynchronous: true
    }
    Image {
        id: pendantImage; objectName: "pendant"; anchors.centerIn: parent; width: 1.5 * avatar.width; height: width
        visible: avatar.pendant.length > 0 && avatar.width >= avatar.pendantMinSize && status === Image.Ready
        source: avatar.pendantSource; sourceSize.width: 2 * width; sourceSize.height: 2 * height
        fillMode: Image.PreserveAspectFit; asynchronous: true
        onStatusChanged: if (status === Image.Error && avatar.pendantRetry < 2) pendantRetryTimer.restart()
    }
    Timer {
        id: pendantRetryTimer; interval: 1500; repeat: false
        onTriggered: if (pendantImage.status === Image.Error && avatar.pendantRetry < 2) avatar.pendantRetry++
    }
}
