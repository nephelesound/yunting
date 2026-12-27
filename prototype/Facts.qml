// 事实行
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import org.kde.kirigami as Kirigami

Flow {
    id: facts
    property var items: []
    signal activated(string key)
    spacing: Tokens.space4

    Repeater {
        model: facts.items
        delegate: Row {
            id: fact
            required property var modelData
            readonly property real valueWidth: value.visible ? value.implicitWidth + fact.spacing : 0
            objectName: "fact"
            spacing: Tokens.space1
            width: Math.min(implicitWidth, facts.width)
            Label {
                id: value; visible: text.length > 0; text: fact.modelData.value || ""; font.pixelSize: Tokens.textBase; font.weight: Font.Medium; font.features: { "tnum": 1 }
            }
            Item {
                id: linkSlot
                objectName: "factLink"
                readonly property real available: Math.max(0, facts.width - fact.valueWidth)
                readonly property real fullWidth: linkText.implicitWidth
                readonly property bool overflowing: linkText.visible && linkSlot.fullWidth > linkSlot.available
                readonly property real maxOffset: Math.max(0, linkSlot.fullWidth - linkSlot.width)
                readonly property int travel: Math.max(600, Math.round(linkSlot.maxOffset / 0.07))
                property bool marqueeActive: false
                visible: linkText.visible
                width: Math.min(linkSlot.fullWidth, linkSlot.available)
                height: linkText.implicitHeight
                clip: true

                onOverflowingChanged: if (!linkSlot.overflowing) {
                    marquee.stop(); returnAnim.stop(); linkText.x = 0; linkSlot.marqueeActive = false;
                }

                LinkText {
                    id: linkText
                    objectName: "factLinkText"
                    width: linkSlot.marqueeActive ? linkSlot.fullWidth : linkSlot.width
                    readonly property bool link: (fact.modelData.artistId || 0) > 0 || (fact.modelData.albumId || 0) > 0
                    parts: fact.modelData.artists || (fact.modelData.label ? [{ text: fact.modelData.label, artistId: fact.modelData.artistId, albumId: fact.modelData.albumId, link: Boolean(fact.modelData.key) }] : [])
                    font.pixelSize: Tokens.textBase
                    color: link || fact.modelData.artists ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                    onActivated: facts.activated(fact.modelData.key)
                }

                Connections {
                    target: linkText
                    function onHoveredChanged() {
                        if (linkText.hovered && linkSlot.overflowing) { returnAnim.stop(); marquee.restart(); }
                        else if (!linkText.hovered) {
                            marquee.stop();
                            if (linkText.x !== 0) returnAnim.restart(); else linkSlot.marqueeActive = false;
                        }
                    }
                }

                SequentialAnimation {
                    id: marquee; loops: Animation.Infinite
                    ScriptAction { script: linkSlot.marqueeActive = true }
                    NumberAnimation { target: linkText; property: "x"; from: 0; to: -linkSlot.maxOffset; duration: linkSlot.travel; easing.type: Easing.Linear }
                    PauseAnimation { duration: 800 }
                    NumberAnimation { target: linkText; property: "x"; from: -linkSlot.maxOffset; to: 0; duration: linkSlot.travel; easing.type: Easing.Linear }
                    ScriptAction { script: linkSlot.marqueeActive = false }
                    PauseAnimation { duration: 500 }
                }
                NumberAnimation {
                    id: returnAnim; target: linkText; property: "x"; to: 0; duration: 160; easing.type: Easing.OutCubic
                    onFinished: linkSlot.marqueeActive = false
                }
            }
        }
    }
}
