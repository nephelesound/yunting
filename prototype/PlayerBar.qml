// 播放条（HUD）
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

Item {
    id: bar
    Kirigami.Theme.colorSet: Kirigami.Theme.View; Kirigami.Theme.inherit: false

    property var track; property bool playing; property real elapsed; property bool liked; property bool nowPlayingShown
    property int mode: 0; property bool heart; property bool heartAvailable; property real volume: 0.7; property bool muted: false
    property string quality: "auto"; property var audio: null
    property bool desktopLyricsShown; property bool canListen; property bool listenBusy; property bool together; property string togetherText
    readonly property Item coverItem: coverButton
    readonly property var modes: [
        { source: Tokens.repeatAllIcon, text: "列表循环" },
        { source: Tokens.repeatOneIcon, text: "单曲循环" },
        { source: Tokens.shuffleIcon, text: "随机播放" },
    ]

    signal playPauseRequested(); signal nextRequested(); signal previousRequested(); signal seekRequested(real seconds)
    signal likeToggled(); signal nowPlayingToggled(); signal queueRequested(); signal modeRequested(int mode)
    signal heartRequested(bool on); signal volumeRequested(real volume); signal muteToggled(); signal qualityRequested(string quality)
    signal desktopLyricsToggled(); signal miniRequested(); signal shareRequested(); signal commentsRequested(); signal fullscreenRequested()
    signal listenStartRequested(); signal listenJoinRequested(); signal listenFriendInviteRequested(real userId, string name)

    function openEqualizer() { eqPanel.showAt(bar); }
    function openListenPopup() { listenPopup.anchorItem = hud.compact ? moreButton : listenButton; listenPopup.open(); }
    function openQualityMenu() { qualityMenu.popup(qualityButton, 0, -qualityMenu.implicitHeight - Tokens.space2); }

    ListenPopup {
        id: listenPopup; property Item anchorItem: listenButton
        x: { let left = 0; for (let item = anchorItem; item && item !== bar; item = item.parent) left += item.x; return left; }
        y: -height - Tokens.space2; readonly property bool usable: bar.canListen && anchorItem.visible
        onUsableChanged: if (!usable) close()
        active: bar.active; busy: bar.listenBusy
        onStartRequested: bar.listenStartRequested(); onJoinRequested: bar.listenJoinRequested()
        onFriendInviteRequested: (userId, name) => bar.listenFriendInviteRequested(userId, name)
    }

    readonly property real duration: bar.track ? bar.track.dur : 0
    readonly property bool active: !!bar.track
    property real scrubTo: -1
    readonly property real shownElapsed: bar.scrubTo >= 0 ? bar.scrubTo : bar.elapsed
    implicitHeight: Tokens.lineStrong + Tokens.hudHeight

    Rectangle {
        id: progressTrack; anchors.top: parent.top; width: parent.width; height: Tokens.lineStrong
        color: Qt.alpha(Kirigami.Theme.textColor, Tokens.track)
        Rectangle { width: bar.duration > 0 ? parent.width * Math.min(1, bar.shownElapsed / bar.duration) : 0; height: parent.height; color: Kirigami.Theme.highlightColor }
    }
    MouseArea {
        enabled: bar.duration > 0; anchors.left: parent.left; anchors.right: parent.right
        anchors.verticalCenter: progressTrack.verticalCenter; height: Tokens.space4; cursorShape: Qt.PointingHandCursor; objectName: "progressArea"
        function at(x) { return bar.duration * Math.max(0, Math.min(1, x / width)); }
        onPressed: m => bar.scrubTo = at(m.x); onPositionChanged: m => { if (pressed) bar.scrubTo = at(m.x); }
        onReleased: { bar.seekRequested(bar.scrubTo); bar.scrubTo = -1; } onCanceled: bar.scrubTo = -1
    }

    Item {
        id: hud
        anchors.top: progressTrack.bottom; anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
        anchors.leftMargin: Tokens.pageMargin; anchors.rightMargin: Tokens.pageMargin
        readonly property real fullRightWidth: qualityButton.implicitWidth + timeLabel.implicitWidth + Tokens.space3 + 4 * Tokens.height8 + 5 * Tokens.space1
        readonly property bool compact: fullRightWidth > (width - transport.width) / 2 - Tokens.space6

        RowLayout {
            anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; width: Math.min(Tokens.measureMax, transport.x - Tokens.space6); spacing: Tokens.space3
            CoverButton {
                id: coverButton; enabled: bar.active; source: bar.track ? bar.track.cover : ""
                hintIcon: bar.nowPlayingShown ? "go-down-symbolic" : "go-up-symbolic"; hint: bar.nowPlayingShown ? "收起正在播放" : "正在播放与歌词"
                onClicked: bar.nowPlayingToggled()
            }
            ColumnLayout {
                Layout.fillWidth: true; Layout.preferredWidth: 0; spacing: 0
                LinkText {
                    Layout.fillWidth: true; parts: [{ text: bar.active ? bar.track.name : "未在播放", link: bar.active }]
                    font.pixelSize: Tokens.textBase; font.weight: bar.active ? Font.Medium : Font.Normal
                    color: bar.active ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); onActivated: bar.nowPlayingToggled()
                }
                LinkText { Layout.fillWidth: true; visible: bar.active; parts: Format.artistLinks(bar.track); font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            }
            IconButton { enabled: bar.active; icon.name: bar.liked ? "" : "love-symbolic"; icon.source: bar.liked ? Tokens.likedIcon : ""; icon.color: bar.liked ? Tokens.liked : Kirigami.Theme.textColor; text: bar.liked ? "取消喜欢" : "喜欢"; onClicked: bar.likeToggled() }
            IconButton { visible: !hud.compact; enabled: bar.active; icon.name: "document-share"; text: "分享"; onClicked: bar.shareRequested() }
            ToolButton {
                id: commentsButton; readonly property string count: bar.active ? Format.corner(Source.commentTotal(Source.commentThread("song", bar.track.id))) : ""
                visible: !hud.compact; enabled: bar.active; implicitHeight: Tokens.height8; icon.name: "comment-symbolic"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm
                display: commentsButton.count ? AbstractButton.TextBesideIcon : AbstractButton.IconOnly; text: commentsButton.count
                font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; Accessible.name: "评论"; ToolTip.text: "评论"; ToolTip.visible: hovered; ToolTip.delay: 600
                onClicked: bar.commentsRequested()
            }
            IconButton {
                id: listenButton; visible: !hud.compact && bar.canListen; icon.name: "group-symbolic"
                icon.color: bar.together ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
                text: bar.together ? bar.togetherText : "和好友一起听"; onClicked: bar.together ? bar.queueRequested() : bar.openListenPopup()
            }
        }

        RowLayout {
            id: transport; enabled: bar.active; anchors.centerIn: parent; spacing: Tokens.space4
            IconButton {
                objectName: "playMode"; readonly property var shown: bar.heart ? ({ name: "love-symbolic", text: "心动模式" }) : bar.modes[bar.mode]
                icon.name: shown.name || ""; icon.source: shown.source || ""; text: shown.text
                onClicked: bar.heart ? bar.heartRequested(false)
                    : (bar.heartAvailable && bar.mode === bar.modes.length - 1) ? bar.heartRequested(true)
                    : bar.modeRequested((bar.mode + 1) % bar.modes.length)
            }
            IconButton { icon.name: "media-skip-backward"; text: "上一首"; onClicked: bar.previousRequested() }
            RoundButton {
                id: play; implicitWidth: Tokens.height10; implicitHeight: Tokens.height10; scale: play.down ? 0.95 : 1
                Behavior on scale { NumberAnimation { duration: Tokens.motionFast; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
                text: bar.active && bar.playing ? "暂停" : "播放"; display: AbstractButton.IconOnly
                icon.name: bar.active && bar.playing ? "media-playback-pause" : "media-playback-start"
                icon.width: Tokens.iconMd; icon.height: Tokens.iconMd; icon.color: Kirigami.Theme.highlightedTextColor
                opacity: enabled ? 1 : Tokens.fadedHover; hoverEnabled: true; onClicked: bar.playPauseRequested()
                background: Rectangle {
                    radius: height / 2
                    color: Qt.tint(Kirigami.Theme.highlightColor, Qt.alpha(Kirigami.Theme.highlightedTextColor, play.down ? Tokens.tintPressed : play.hovered ? Tokens.tintHover : 0))
                    Rectangle { anchors.fill: parent; anchors.margins: -2 * Tokens.lineStrong; visible: play.visualFocus; radius: height / 2; color: "transparent"; border.width: Tokens.lineStrong; border.color: Kirigami.Theme.highlightColor }
                }
                ToolTip.text: text; ToolTip.visible: hovered; ToolTip.delay: 600
            }
            IconButton { icon.name: "media-skip-forward"; text: "下一首"; onClicked: bar.nextRequested() }
            IconButton { icon.source: Tokens.queueIcon; text: "播放队列"; onClicked: bar.queueRequested() }
        }

        RowLayout {
            anchors.right: parent.right; anchors.rightMargin: -Tokens.space2; anchors.verticalCenter: parent.verticalCenter; spacing: Tokens.space1
            Button {
                id: qualityButton; visible: !hud.compact; implicitHeight: Tokens.height8; flat: true; text: Format.qualityLevel(bar.quality)
                font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; Accessible.name: "音质：" + text; ToolTip.text: "播放音质"; ToolTip.visible: hovered; ToolTip.delay: 600
                onClicked: qualityMenu.popup(qualityButton, 0, -qualityMenu.implicitHeight - Tokens.space2)
                QualityMenu { id: qualityMenu; quality: bar.quality; audio: bar.audio; onQualityRequested: q => bar.qualityRequested(q); onEqualizerRequested: eqPanel.showAt(bar) }
            }
            Label { id: timeLabel; Layout.rightMargin: Tokens.space3; visible: bar.duration > 0; text: Format.elapsed(bar.shownElapsed) + " / " + Format.duration(bar.duration); font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            IconButton { icon.name: "view-media-lyrics"; icon.color: bar.nowPlayingShown ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor; text: bar.nowPlayingShown ? "关闭正在播放" : "正在播放与歌词"; onClicked: bar.nowPlayingToggled() }
            IconButton { visible: !hud.compact; glyph: "词"; icon.color: bar.desktopLyricsShown ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor; text: bar.desktopLyricsShown ? "关闭桌面歌词" : "桌面歌词"; onClicked: bar.desktopLyricsToggled() }
            IconButton { visible: !hud.compact; icon.source: Tokens.miniIcon; text: "迷你播放器"; onClicked: bar.miniRequested() }
            IconButton {
                id: moreButton; visible: hud.compact; icon.name: "overflow-menu"; text: "更多"
                onClicked: moreMenu.popup(moreButton, 0, -moreMenu.implicitHeight - Tokens.space2)
                Menu {
                    id: moreMenu
                    QualityMenu { quality: bar.quality; audio: bar.audio; onQualityRequested: q => bar.qualityRequested(q); onEqualizerRequested: eqPanel.showAt(bar) }
                    MenuItem { icon.name: "draw-text"; text: "桌面歌词"; checkable: true; checked: bar.desktopLyricsShown; onTriggered: bar.desktopLyricsToggled() }
                    MenuItem { icon.name: "window-minimize-pip"; text: "迷你播放器"; onTriggered: bar.miniRequested() }
                    MenuItem { icon.name: "document-share"; text: "分享当前歌曲"; onTriggered: bar.shareRequested() }
                    MenuItem { enabled: bar.active; icon.name: "comment-symbolic"; text: "评论"; onTriggered: bar.commentsRequested() }
                    MenuItem { visible: bar.canListen; height: visible ? implicitHeight : 0; icon.name: "group-symbolic"; text: bar.together ? bar.togetherText : "和好友一起听…"; onTriggered: bar.together ? bar.queueRequested() : bar.openListenPopup() }
                    MenuItem { icon.name: "view-fullscreen"; text: "全屏封面"; onTriggered: bar.fullscreenRequested() }
                }
            }
            IconButton {
                id: volumeButton
                icon.name: bar.muted || bar.volume === 0 ? "audio-volume-muted" : bar.volume < 0.34 ? "audio-volume-low" : bar.volume < 0.67 ? "audio-volume-medium" : "audio-volume-high"
                text: bar.muted ? "音量（已静音）" : "音量 " + Math.round(bar.volume * 100) + "%"; down: volumePopup.visible || pressed
                onClicked: volumePopup.visible ? volumePopup.close() : volumePopup.open()
                WheelHandler { onWheel: e => bar.volumeRequested(Math.max(0, Math.min(1, bar.volume + (e.angleDelta.y > 0 ? 0.05 : -0.05)))) }
                Popup {
                    id: volumePopup; x: volumeButton.width - width; y: -height - Tokens.space2; padding: Tokens.space2
                    contentItem: RowLayout {
                        spacing: Tokens.space2
                        IconButton { icon.name: bar.muted ? "audio-volume-muted" : "audio-volume-high"; text: bar.muted ? "取消静音" : "静音"; onClicked: bar.muteToggled() }
                        Slider { Layout.preferredWidth: Tokens.tileLg; from: 0; to: 1; value: bar.muted ? 0 : bar.volume; onMoved: bar.volumeRequested(value) }
                        Label { Layout.preferredWidth: Tokens.height10; horizontalAlignment: Text.AlignRight; text: bar.muted ? "静音" : Math.round(bar.volume * 100) + "%"; font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                    }
                }
            }
        }
    }

    EqualizerPanel { id: eqPanel; audio: bar.audio }
}
