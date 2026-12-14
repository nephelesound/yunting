// MV 播放页
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Format.js" as Format

ScreenFrame {
    id: page
    property real mvId
    readonly property var mv: Source.mv(page.mvId)
    readonly property bool ready: page.mv.url !== ""
    readonly property var player: video.item
    readonly property bool videoPlaying: page.player !== null && page.player.playing

    heading: page.mv.name || "MV"
    Component.onCompleted: if (page.mvId > 0) Source.need("mv:" + page.mvId)
    Component.onDestruction: if (page.player) page.player.stop()

    Item {
        anchors.fill: parent; anchors.leftMargin: Tokens.pageMargin; anchors.rightMargin: Tokens.pageMargin; anchors.bottomMargin: Tokens.space6
        Rectangle {
            id: stage
            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: info.top
            anchors.bottomMargin: Tokens.space4; color: "black"; radius: Tokens.radius

            Loader { id: video; anchors.fill: parent; sourceComponent: Source.live ? Qt.createComponent("org.nephelesound.yunting", "MvVideo") : null }
            Binding { when: page.player !== null; target: page.player; property: "source"; value: page.mv.url }

            Label {
                anchors.centerIn: parent; visible: text.length > 0; text: page.player ? page.player.errorString : ""
                color: "white"; font.pixelSize: Tokens.textSm; wrapMode: Text.Wrap
                width: parent.width - 2 * Tokens.pageMargin; horizontalAlignment: Text.AlignHCenter
            }

            ColumnLayout {
                anchors.centerIn: parent; width: parent.width - 2 * Tokens.pageMargin; visible: !page.ready; spacing: Tokens.space2
                Label { Layout.alignment: Qt.AlignHCenter; text: page.mv.name || "MV"; font.pixelSize: Tokens.text2xl; color: "white"; elide: Text.ElideRight; Layout.maximumWidth: parent.width }
                LinkText {
                    Layout.alignment: Qt.AlignHCenter
                    readonly property bool failed: Boolean(Source.failure("mv:" + page.mvId))
                    readonly property bool unplayable: page.mv.name !== "" && page.mv.urlPending === false
                    parts: [{ text: !Source.live ? "原型数据里没有 MV 播放地址" : failed ? "MV 没取到，点此重试"
                                  : unplayable ? "这个 MV 暂时不能播放（可能需要会员，或已下架）" : "正在取回 MV…", link: failed }]
                    font.pixelSize: Tokens.textSm; color: Qt.alpha("white", Tokens.muted)
                    onActivated: Source.retryKey("mv:" + page.mvId)
                }
            }

            Rectangle {
                anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                height: Tokens.height12; radius: Tokens.radius; color: Qt.alpha("black", Tokens.videoScrim); visible: page.ready
                RowLayout {
                    anchors.fill: parent; anchors.leftMargin: Tokens.space2; anchors.rightMargin: Tokens.space3; spacing: Tokens.space2
                    IconButton {
                        icon.color: "white"; icon.name: page.videoPlaying ? "media-playback-pause" : "media-playback-start"
                        text: page.videoPlaying ? "暂停" : "播放"; onClicked: page.videoPlaying ? page.player.pause() : page.player.play()
                    }
                    Label { text: Format.elapsed(seek.value / 1000); color: "white"; font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 } }
                    Slider {
                        id: seek; Layout.fillWidth: true; from: 0; to: Math.max(1, seek.duration)
                        readonly property real duration: page.player ? page.player.duration : 0
                        onMoved: if (!seek.pressed) page.player.position = value
                        onPressedChanged: if (!seek.pressed) page.player.position = value
                        Binding { target: seek; property: "value"; value: page.player ? page.player.position : 0; when: !seek.pressed }
                    }
                    Label { text: Format.duration(seek.duration / 1000); color: "white"; font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 } }
                }
            }
        }

        ColumnLayout {
            id: info; anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; spacing: Tokens.space1
            Facts {
                Layout.fillWidth: true
                items: (page.mv.artist ? [{ label: page.mv.artist, artistId: page.mv.artistId || 0 }] : [])
                    .concat(page.mv.playCount > 0 ? [{ value: Format.count(page.mv.playCount), label: "次播放" }] : [])
            }
        }
    }
}
