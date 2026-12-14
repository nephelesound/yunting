// 评论语音胶囊
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

AbstractButton {
    id: button
    property var voice: ({})
    readonly property bool playing: Voice.source !== "" && Voice.source === (button.voice.url || "")
    readonly property real progress: button.playing && button.voice.seconds > 0 ? Math.min(1, Voice.position / button.voice.seconds) : 0

    implicitWidth: Math.round(Tokens.voiceClipMin + (Tokens.voiceClipMax - Tokens.voiceClipMin) * Math.min(button.voice.seconds || 0, 60) / 60)
    implicitHeight: Tokens.height8; leftPadding: Tokens.space2; rightPadding: Tokens.space3; hoverEnabled: true
    Accessible.name: (button.playing ? "停止语音 " : "播放语音 ") + Format.duration(button.voice.seconds)
    onClicked: Voice.toggle(button.voice.url)

    background: Rectangle {
        radius: height / 2; color: Qt.alpha(Kirigami.Theme.highlightColor, button.hovered ? Tokens.tonalHover : Tokens.tonal)
        border.width: button.visualFocus ? Tokens.lineStrong : 0; border.color: Kirigami.Theme.highlightColor
        Rectangle { visible: button.playing; width: Math.max(parent.height, parent.width * button.progress); height: parent.height; radius: parent.radius; color: Qt.alpha(Kirigami.Theme.highlightColor, Tokens.tonal) }
    }
    contentItem: RowLayout {
        spacing: Tokens.space2
        Kirigami.Icon { implicitWidth: Tokens.iconSm; implicitHeight: Tokens.iconSm; source: button.playing ? "media-playback-stop" : "media-playback-start"; color: Kirigami.Theme.highlightColor; isMask: true }
        Label { text: button.playing ? Format.elapsed(Voice.position) : Format.duration(button.voice.seconds); font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 } }
        Item { Layout.fillWidth: true }
    }
}
