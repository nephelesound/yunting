// 桌面歌词：无边框透明窗口，支持 Wayland layer-shell / X11 拖动与样式持久化
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Window
import QtCore
import org.kde.kirigami as Kirigami

Window {
    id: lyricsWindow

    property var track: null; property real elapsed; property bool playing; property var layerShell: null; property bool persist: false
    property bool locked: false; property int sizeStep: 1; property bool darkInk: false; property int colorIndex: 0
    property int shadowLevel: 0; property bool showSecond: true; property int left: -1; property int bottomGap: 2 * Tokens.height12
    signal closeRequested()

    readonly property var lines: lyricsWindow.track ? Source.lyrics(lyricsWindow.track.id) : []
    property real clock: 0
    onElapsedChanged: if (!lyricsWindow.playing || Math.abs(lyricsWindow.elapsed - lyricsWindow.clock) > 0.35) lyricsWindow.clock = lyricsWindow.elapsed
    onPlayingChanged: lyricsWindow.clock = lyricsWindow.elapsed
    FrameAnimation { running: lyricsWindow.visible && lyricsWindow.playing && lyricsWindow.current !== null; onTriggered: lyricsWindow.clock += frameTime }

    readonly property int index: Source.lyricIndex(lyricsWindow.lines, lyricsWindow.clock)
    readonly property var current: lyricsWindow.index >= 0 ? lyricsWindow.lines[lyricsWindow.index] : null
    readonly property var next: lyricsWindow.index >= 0 && lyricsWindow.index + 1 < lyricsWindow.lines.length ? lyricsWindow.lines[lyricsWindow.index + 1] : null
    readonly property real fill: Source.lineFill(lyricsWindow.current, lyricsWindow.next, lyricsWindow.track ? lyricsWindow.track.dur || 0 : 0, lyricsWindow.clock)
    readonly property string second: !lyricsWindow.showSecond || !lyricsWindow.current ? "" : lyricsWindow.current.tr ? lyricsWindow.current.tr : lyricsWindow.next ? lyricsWindow.next.text : ""
    readonly property color ink: lyricsWindow.darkInk ? "black" : "white"
    readonly property color backing: lyricsWindow.darkInk ? "white" : "black"
    readonly property color accent: Tokens.accent
    readonly property var fills: [lyricsWindow.ink, Qt.hsla(lyricsWindow.accent.hslHue, Math.max(0.7, lyricsWindow.accent.hslSaturation), Math.max(0.5, Math.min(0.6, lyricsWindow.accent.hslLightness)), 1)].concat(Tokens.desktopLyricColors)
    readonly property var fillNames: [lyricsWindow.darkInk ? "黑色（与字同色）" : "白色（与字同色）", "系统强调色", "蓝色", "红色", "绿色", "橙色"]
    readonly property color fillColor: lyricsWindow.fills[lyricsWindow.colorIndex]
    readonly property var sizes: Tokens.desktopLyricSizes[lyricsWindow.sizeStep]
    readonly property int screenWidth: lyricsWindow.screen ? lyricsWindow.screen.width : 1920
    readonly property int screenHeight: lyricsWindow.screen ? lyricsWindow.screen.height : 1080
    readonly property int maxLeft: Math.max(0, lyricsWindow.screenWidth - lyricsWindow.width)
    readonly property int maxBottomGap: Math.max(0, lyricsWindow.screenHeight - lyricsWindow.height)
    property bool dragging: false; property real dragLeft; property real dragBottomGap

    title: "桌面歌词 — 云听"; transientParent: null; color: "transparent"
    width: Math.min(2 * Tokens.trackColumn + Tokens.measureMax, lyricsWindow.screenWidth - 2 * Tokens.space6)
    height: Tokens.space1 + tools.implicitHeight + Tokens.space2 + textColumn.implicitHeight
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool | (lyricsWindow.locked ? Qt.WindowTransparentForInput : 0)

    function place(left, bottomGap) {
        lyricsWindow.left = Math.round(Math.max(0, Math.min(lyricsWindow.maxLeft, left)));
        lyricsWindow.bottomGap = Math.round(Math.max(0, Math.min(lyricsWindow.maxBottomGap, bottomGap)));
        if (lyricsWindow.layerShell) lyricsWindow.layerShell.placeOverlay(lyricsWindow, 2 | 4, lyricsWindow.left, 0, 0, lyricsWindow.bottomGap);
    }
    function placeDefault() { lyricsWindow.place((lyricsWindow.screenWidth - lyricsWindow.width) / 2, 2 * Tokens.height12); }
    function placeSaved() { if (lyricsWindow.left < 0) lyricsWindow.placeDefault(); else lyricsWindow.place(lyricsWindow.left, lyricsWindow.bottomGap); }
    function beginDrag(moved) {
        if (!lyricsWindow.layerShell || !lyricsWindow.layerShell.beginRelativeDrag()) return false;
        lyricsWindow.dragging = true; lyricsWindow.dragLeft = lyricsWindow.left; lyricsWindow.dragBottomGap = lyricsWindow.bottomGap;
        lyricsWindow.dragBy(moved.x, moved.y); return true;
    }
    function dragBy(dx, dy) {
        lyricsWindow.dragLeft = Math.max(0, Math.min(lyricsWindow.maxLeft, lyricsWindow.dragLeft + dx));
        lyricsWindow.dragBottomGap = Math.max(0, Math.min(lyricsWindow.maxBottomGap, lyricsWindow.dragBottomGap - dy));
        lyricsWindow.place(lyricsWindow.dragLeft, lyricsWindow.dragBottomGap);
    }
    function endDrag() { if (lyricsWindow.dragging) { lyricsWindow.dragging = false; lyricsWindow.layerShell.endRelativeDrag(); } }
    Connections { target: lyricsWindow.layerShell; enabled: lyricsWindow.dragging; function onRelativeMotion(dx, dy) { lyricsWindow.dragBy(dx, dy); } }

    onVisibleChanged: {
        if (lyricsWindow.visible && lyricsWindow.layerShell) { lyricsWindow.layerShell.makeOverlay(lyricsWindow, 2 | 4, 0, false, "yunting-lyrics"); lyricsWindow.placeSaved(); }
        if (!lyricsWindow.visible) lyricsWindow.endDrag();
    }
    onHeightChanged: if (lyricsWindow.visible) lyricsWindow.placeSaved()

    Loader {
        active: lyricsWindow.persist
        sourceComponent: Item {
            id: persisted; property bool restored: false
            Settings {
                id: saved; category: "desktopLyrics"
                property int sizeStep: 1; property bool darkInk: false; property int colorIndex: 0; property int shadowLevel: 0
                property bool showSecond: true; property bool locked: false; property int left: -1; property int bottomGap: 2 * Tokens.height12
            }
            Component.onCompleted: {
                lyricsWindow.sizeStep = Math.max(0, Math.min(Tokens.desktopLyricSizes.length - 1, saved.sizeStep)); lyricsWindow.darkInk = saved.darkInk;
                lyricsWindow.colorIndex = Math.max(0, Math.min(lyricsWindow.fills.length - 1, saved.colorIndex));
                lyricsWindow.shadowLevel = Math.max(0, Math.min(Tokens.desktopShadows.length - 1, saved.shadowLevel));
                lyricsWindow.showSecond = saved.showSecond; lyricsWindow.locked = saved.locked;
                lyricsWindow.left = saved.left; lyricsWindow.bottomGap = saved.bottomGap; persisted.restored = true;
            }
            Binding { when: persisted.restored; target: saved; property: "sizeStep"; value: lyricsWindow.sizeStep }
            Binding { when: persisted.restored; target: saved; property: "darkInk"; value: lyricsWindow.darkInk }
            Binding { when: persisted.restored; target: saved; property: "colorIndex"; value: lyricsWindow.colorIndex }
            Binding { when: persisted.restored; target: saved; property: "shadowLevel"; value: lyricsWindow.shadowLevel }
            Binding { when: persisted.restored; target: saved; property: "showSecond"; value: lyricsWindow.showSecond }
            Binding { when: persisted.restored; target: saved; property: "locked"; value: lyricsWindow.locked }
            Binding { when: persisted.restored; target: saved; property: "left"; value: lyricsWindow.left }
            Binding { when: persisted.restored; target: saved; property: "bottomGap"; value: lyricsWindow.bottomGap }
        }
    }

    Item {
        id: stage; anchors.fill: parent; readonly property bool active: hover.hovered || drag.active || styleMenu.visible
        HoverHandler { id: hover; enabled: !lyricsWindow.locked }
        DragHandler {
            id: drag; enabled: !lyricsWindow.locked; target: null
            onActiveChanged: {
                if (!drag.active) lyricsWindow.endDrag();
                else if (!lyricsWindow.beginDrag(Qt.point(drag.centroid.scenePosition.x - drag.centroid.scenePressPosition.x,
                                                          drag.centroid.scenePosition.y - drag.centroid.scenePressPosition.y)))
                    lyricsWindow.startSystemMove();
            }
        }

        component LyricText: Label { horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight }
        component Tool: ToolButton {
            id: tool; property string iconName; property color tint: lyricsWindow.ink; flat: true; display: AbstractButton.IconOnly
            implicitWidth: Tokens.height8; implicitHeight: Tokens.height8; ToolTip.text: text; ToolTip.visible: hovered; ToolTip.delay: 600
            contentItem: Item { Kirigami.Icon { anchors.centerIn: parent; width: Tokens.iconSm; height: Tokens.iconSm; source: tool.iconName; color: tool.tint; isMask: true } }
        }

        Rectangle { visible: stage.active; anchors.fill: parent; color: Qt.alpha(lyricsWindow.backing, Tokens.desktopPlate) }

        RowLayout {
            id: tools; anchors.horizontalCenter: parent.horizontalCenter; anchors.top: parent.top; anchors.topMargin: Tokens.space1; visible: stage.active; spacing: 0
            Tool { iconName: "format-font-size-less"; text: "字号缩小"; enabled: lyricsWindow.sizeStep > 0; onClicked: lyricsWindow.sizeStep-- }
            Tool { iconName: "format-font-size-more"; text: "字号放大"; enabled: lyricsWindow.sizeStep < Tokens.desktopLyricSizes.length - 1; onClicked: lyricsWindow.sizeStep++ }
            Item { implicitWidth: Tokens.space4 }
            Tool {
                id: styleButton; iconName: "format-text-color"; text: "样式（字色、唱到的字、阴影）"
                Accessible.role: Accessible.ButtonMenu; down: styleMenu.visible; onClicked: styleMenu.popup(styleButton, 0, styleButton.height)
                Menu {
                    id: styleMenu; objectName: "styleMenu"; popupType: Popup.Window; Kirigami.Theme.colorSet: Kirigami.Theme.Window; Kirigami.Theme.inherit: false
                    MenuItem { text: "白字（暗壁纸）"; checkable: true; checked: !lyricsWindow.darkInk; onTriggered: lyricsWindow.darkInk = false }
                    MenuItem { text: "黑字（亮壁纸）"; checkable: true; checked: lyricsWindow.darkInk; onTriggered: lyricsWindow.darkInk = true }
                    MenuSeparator {}
                    Menu {
                        id: fillMenu; objectName: "fillMenu"; title: "唱到的字"; popupType: Popup.Window
                        Instantiator {
                            objectName: "fillItems"; model: lyricsWindow.fillNames
                            delegate: MenuItem {
                                id: fillItem; required property int index; required property string modelData
                                text: modelData; checkable: true; checked: lyricsWindow.colorIndex === index; onTriggered: lyricsWindow.colorIndex = index
                                contentItem: RowLayout {
                                    spacing: Tokens.space2
                                    Rectangle { implicitWidth: Tokens.iconSm; implicitHeight: Tokens.iconSm; radius: width / 2; color: lyricsWindow.fills[fillItem.index]; border.width: Tokens.line; border.color: Qt.alpha(Kirigami.Theme.textColor, 0.35) }
                                    Label { Layout.fillWidth: true; text: fillItem.modelData; elide: Text.ElideRight; verticalAlignment: Text.AlignVCenter }
                                }
                            }
                            onObjectAdded: (index, object) => fillMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => fillMenu.removeItem(object)
                        }
                    }
                    Menu {
                        id: shadowMenu; title: "文字阴影"; popupType: Popup.Window
                        Instantiator {
                            model: ["无", "柔和", "浓"]
                            delegate: MenuItem { required property int index; required property string modelData; text: modelData; checkable: true; checked: lyricsWindow.shadowLevel === index; onTriggered: lyricsWindow.shadowLevel = index }
                            onObjectAdded: (index, object) => shadowMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => shadowMenu.removeItem(object)
                        }
                    }
                }
            }
            Tool { iconName: "view-list-text"; tint: lyricsWindow.showSecond ? Tokens.accent : lyricsWindow.ink; text: lyricsWindow.showSecond ? "只显示当前句" : "显示译文或下一句"; onClicked: lyricsWindow.showSecond = !lyricsWindow.showSecond }
            Item { implicitWidth: Tokens.space4 }
            Tool { iconName: "edit-reset-symbolic"; text: "回到默认位置"; visible: lyricsWindow.layerShell !== null; onClicked: lyricsWindow.placeDefault() }
            Tool { iconName: "object-locked-symbolic"; text: "锁定（鼠标穿透；从托盘解锁）"; onClicked: lyricsWindow.locked = true }
            Tool { iconName: "window-close-symbolic"; text: "关闭桌面歌词"; onClicked: lyricsWindow.closeRequested() }
        }

        Column {
            id: shadowColumn; readonly property var level: Tokens.desktopShadows[lyricsWindow.shadowLevel]; visible: lyricsWindow.shadowLevel > 0
            anchors.left: textColumn.left; anchors.right: textColumn.right; anchors.bottom: textColumn.bottom; anchors.bottomMargin: -Tokens.line
            spacing: textColumn.spacing; opacity: level[0]; layer.enabled: visible
            layer.effect: MultiEffect { blurEnabled: true; blur: shadowColumn.level[1]; blurMax: Tokens.space4 }
            LyricText { anchors.horizontalCenter: parent.horizontalCenter; width: lineBox.width; text: base.text; font: base.font; color: "black" }
            LyricText { width: parent.width; visible: secondLine.visible; text: secondLine.text; font: secondLine.font; color: "black" }
        }

        Column {
            id: textColumn; anchors.bottom: parent.bottom; width: parent.width; spacing: Tokens.space1
            Item {
                id: lineBox; anchors.horizontalCenter: parent.horizontalCenter; width: Math.min(Math.ceil(base.implicitWidth), textColumn.width); height: base.implicitHeight
                LyricText { id: base; width: parent.width; text: lyricsWindow.current ? lyricsWindow.current.text : lyricsWindow.track ? lyricsWindow.track.name + " — " + lyricsWindow.track.artist : "云听"; font.pixelSize: lyricsWindow.sizes[0]; font.weight: Font.DemiBold; color: lyricsWindow.current ? Qt.alpha(lyricsWindow.ink, Tokens.desktopInk) : lyricsWindow.ink }
                Item { width: parent.width * lyricsWindow.fill; height: parent.height; clip: true; LyricText { width: lineBox.width; text: base.text; font: base.font; color: lyricsWindow.fillColor } }
            }
            LyricText { id: secondLine; width: textColumn.width; visible: text.length > 0; text: lyricsWindow.second; font.pixelSize: lyricsWindow.sizes[1]; font.weight: Font.Medium; color: Qt.alpha(lyricsWindow.ink, Tokens.desktopInk) }
        }
    }
}
