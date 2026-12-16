// 封面氛围背景（8px 预模糊交叉淡化 + 系统底色遮罩）
import QtQuick
import org.kde.kirigami as Kirigami

Rectangle {
    id: ambience
    color: Kirigami.Theme.backgroundColor
    // 封面只有 8 像素，渐变只沿纵向变化。合成后放大，滚动时不再逐层混合整屏。
    layer.enabled: true
    layer.textureSize: Qt.size(64, 256)
    layer.smooth: true
    property string cover
    Kirigami.Theme.colorSet: Kirigami.Theme.Header
    Kirigami.Theme.inherit: false
    readonly property string tinySource: ambience.cover ? Source.sized(ambience.cover, 8) : ""
    property bool frontIsA: true

    onTinySourceChanged: { (ambience.frontIsA ? layerB : layerA).source = ambience.tinySource; }
    function show(front, back) { front.opacity = 1; back.opacity = 0; ambience.frontIsA = front === layerA; }

    component Layer: Image {
        anchors.fill: parent; sourceSize.width: 8; sourceSize.height: 8
        fillMode: Image.PreserveAspectCrop; smooth: true; asynchronous: true; opacity: 0
        Behavior on opacity { NumberAnimation { duration: Tokens.motionSlow; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeInOut } }
    }
    Layer { id: layerA; onStatusChanged: if (status === Image.Ready && String(source) === ambience.tinySource) ambience.show(layerA, layerB) }
    Layer { id: layerB; onStatusChanged: if (status === Image.Ready && String(source) === ambience.tinySource) ambience.show(layerB, layerA) }

    Rectangle { anchors.fill: parent; color: Qt.alpha(Kirigami.Theme.backgroundColor, Tokens.ambienceScrim) }
    Rectangle {
        anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: Tokens.height12 * 2
        Kirigami.Theme.colorSet: Kirigami.Theme.Header; Kirigami.Theme.inherit: false
        gradient: Gradient {
            GradientStop { position: 0; color: Kirigami.Theme.backgroundColor }
            GradientStop { position: 1; color: Qt.alpha(Kirigami.Theme.backgroundColor, 0) }
        }
    }
}
