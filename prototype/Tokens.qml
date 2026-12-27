// 全局设计令牌
pragma Singleton
import QtQuick
import org.kde.kirigami as Kirigami

QtObject {
    readonly property SystemPalette activePalette: SystemPalette { colorGroup: SystemPalette.Active }
    readonly property color accent: activePalette.highlight

    readonly property int space1: 4;  readonly property int space2: 8;  readonly property int space3: 12
    readonly property int space4: 16; readonly property int space6: 24
    readonly property int height7: 28; readonly property int height8: 32; readonly property int height10: 40; readonly property int height12: 48
    readonly property int radiusSm: 2; readonly property int radius: 4; readonly property int radiusMd: 6; readonly property int radiusLg: 8
    readonly property int pendantRoom: space3
    readonly property int contactShadowSize: 4; readonly property int contactShadowY: 2; readonly property real contactShadowOpacity: 0.3

    readonly property real muted: 0.65; readonly property real tintHover: 0.1; readonly property real tintPressed: 0.15
    readonly property real tonal: 0.1; readonly property real tonalHover: 0.15; readonly property real tonalStrong: 0.35
    readonly property real placeholder: 0.05; readonly property real track: 0.15
    readonly property real scrollHandle: 0.25; readonly property real scrollHandleActive: 0.5
    readonly property real faded: 0.25; readonly property real fadedHover: 0.5
    readonly property real navInactive: 0.5; readonly property real navHover: 0.75
    readonly property real ambienceScrim: 0.85; readonly property real coverScrim: 0.6; readonly property real videoScrim: 0.45
    readonly property real desktopInk: 0.8; readonly property real desktopPlate: 0.5
    readonly property var desktopShadows: [[0, 0], [0.5, 0.5], [0.85, 0.8]]
    readonly property color shareBlank: "#505050"; readonly property int shareCardWidth: 360; readonly property real shareScrim: 0.45
    readonly property var desktopLyricSizes: [[text2xl, textBase], [text4xl, text2xl], [48, text4xl]]
    readonly property var desktopLyricColors: ["#1e88e5", "#e53935", "#43a047", "#ef6c00"]

    readonly property int motionFast: Kirigami.Units.shortDuration
    readonly property int motionBase: Kirigami.Units.longDuration
    readonly property int motionSlow: Kirigami.Units.veryLongDuration
    readonly property var easeOut: [0.23, 1, 0.32, 1, 1, 1]
    readonly property var easeInOut: [0.77, 0, 0.175, 1, 1, 1]

    readonly property int text4xl: 36; readonly property int text2xl: 24; readonly property int textBase: 16
    readonly property int textSm: 14; readonly property int textXs: 12
    readonly property int line2xl: 32; readonly property int lineBase: 24; readonly property int lineSm: 22; readonly property int lineXs: 18

    readonly property int iconSm: 16; readonly property int iconMd: 22; readonly property int iconLg: 32
    readonly property url likedIcon: Qt.resolvedUrl("icons/heart-filled.svg")
    readonly property color liked: "#da4453"
    readonly property url upvoteIcon: Qt.resolvedUrl("icons/thumb-like-16-regular.svg")
    readonly property url upvotedIcon: Qt.resolvedUrl("icons/thumb-like-16-filled.svg")
    readonly property url logoutIcon: Qt.resolvedUrl("icons/arrow-exit-16-regular.svg")
    readonly property url queueIcon: Qt.resolvedUrl("icons/text-bullet-list-16-regular.svg")
    readonly property url miniIcon: Qt.resolvedUrl("icons/picture-in-picture-16-regular.svg")
    readonly property url aboutIcon: Qt.resolvedUrl("icons/info-16-regular.svg")
    readonly property url repeatAllIcon: Qt.resolvedUrl("icons/arrow-repeat-all-16-regular.svg")
    readonly property url repeatOneIcon: Qt.resolvedUrl("icons/arrow-repeat-1-16-regular.svg")
    readonly property url shuffleIcon: Qt.resolvedUrl("icons/arrow-shuffle-16-regular.svg")

    readonly property int line: 1; readonly property int lineStrong: 2
    readonly property int pageMargin: space6; readonly property int hudHeight: height12 + 2 * space4
    readonly property int trackRow: height12; readonly property int trackColumn: 280
    readonly property int dialogWidth: 440; readonly property int measureMax: 400
    readonly property int wideRow: 480; readonly property int albumColumn: 160
    readonly property int voiceClipMin: 96; readonly property int voiceClipMax: 208
    readonly property int tileSm: 104; readonly property int tileLg: 160
}
