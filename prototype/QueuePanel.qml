// 播放队列：右侧浮层抽屉
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

Kirigami.OverlayDrawer {
    id: panel

    property var queue: []
    property int currentIndex: -1
    property bool vip
    property bool smartEnabled: false
    property var room: null
    property bool confirmingEnd: false
    onClosed: panel.confirmingEnd = false
    onOpened: if (panel.room) Source.refreshFriendsListening()

    signal activated(int index)
    signal listenEndRequested()
    signal listenLinkCopied()
    signal listenInviteRequested(real userId, string name)
    signal nowPlayingRequested()
    signal smartToggled(bool enabled)
    signal removeRequested(int index)
    signal clearRequested()
    signal moveRequested(int from, int to)

    readonly property var current: panel.currentIndex >= 0 && panel.currentIndex < panel.queue.length ? panel.queue[panel.currentIndex] : null
    property var upcoming: []
    ListModel { id: order }

    function sync() {
        if (!panel.visible) return;
        const upcoming = panel.queue.slice(panel.currentIndex + 1), next = upcoming.map(t => t.id), shown = [];
        for (let i = 0; i < order.count; i++) shown.push(panel.upcoming[order.get(i).src].id);
        const same = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]), without = (a, k) => a.slice(0, k).concat(a.slice(k + 1));
        let k = 0;
        while (k < shown.length && k < next.length && shown[k] === next[k]) k++;
        if (same(shown, next)) {
        } else if (shown.length === next.length + 1 && same(without(shown, k), next)) {
            const leaving = list.itemAtIndex(k);
            if (leaving) leaving.frozen = panel.upcoming[order.get(k).src];
            order.remove(k);
        } else if (next.length === shown.length + 1 && same(without(next, k), shown)) {
            order.insert(k, { src: k });
        } else {
            order.clear();
            for (let i = 0; i < next.length; i++) order.append({ src: i });
        }
        for (let i = 0; i < order.count; i++) if (order.get(i).src !== i) order.setProperty(i, "src", i);
        panel.upcoming = upcoming;
    }
    onVisibleChanged: panel.sync(); onQueueChanged: panel.sync(); onCurrentIndexChanged: panel.sync()

    function commitMove(src, to, keepFocus) {
        if (src !== to) panel.moveRequested(panel.currentIndex + 1 + src, panel.currentIndex + 1 + to);
        else panel.sync();
        if (keepFocus) Qt.callLater(() => { const row = list.itemAtIndex(to); if (row) row.focusTile(); });
    }

    edge: Qt.RightEdge; modal: true; handleVisible: false; width: Tokens.measureMax
    leftPadding: 0; rightPadding: 0; topPadding: 0; bottomPadding: 0; handle.visible: false
    Kirigami.Theme.colorSet: Kirigami.Theme.View; Kirigami.Theme.inherit: false

    function locked(track) { return Format.blockedBy(track, panel.vip) !== ""; }
    function roomNote(track) {
        const ids = panel.room && panel.room.inRoom ? panel.room.unplayableIds || [] : [];
        return track && ids.indexOf(track.id) >= 0 ? "对方不能播放" : "";
    }

    component SectionLabel: Label {
        Layout.leftMargin: Tokens.pageMargin; Layout.preferredHeight: Tokens.height8
        verticalAlignment: Text.AlignVCenter; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
    }

    contentItem: ColumnLayout {
        spacing: 0

        RowLayout {
            Layout.fillWidth: true; Layout.topMargin: Tokens.space4; Layout.leftMargin: Tokens.pageMargin
            Layout.rightMargin: Tokens.pageMargin - Tokens.space2; Layout.preferredHeight: Tokens.height12; spacing: Tokens.space3
            Label { text: "播放队列"; font.pixelSize: Tokens.text2xl; font.weight: Font.Light }
            Label { Layout.alignment: Qt.AlignBaseline; visible: panel.queue.length > 0; text: panel.queue.length + " 首"; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            Switch {
                checked: panel.smartEnabled; text: "智能续播"; font.pixelSize: Tokens.textSm; onToggled: panel.smartToggled(checked)
                ToolTip.text: panel.smartEnabled ? "智能续播已开启：按本机播放/跳过/红心记录补充队列" : "开启智能续播：按本机口味补充队列，不上传数据"
                ToolTip.visible: hovered; ToolTip.delay: 600
            }
            Item { Layout.fillWidth: true }
            Button {
                implicitHeight: Tokens.height8; flat: true; enabled: panel.upcoming.length > 0; icon.name: "edit-clear-history-symbolic"
                icon.width: Tokens.iconSm; icon.height: Tokens.iconSm; text: "清空"; font.pixelSize: Tokens.textSm; onClicked: panel.clearRequested()
            }
        }

        ColumnLayout {
            id: listenSection
            visible: panel.room !== null && panel.room.inRoom
            Layout.fillWidth: true; Layout.leftMargin: Tokens.pageMargin; Layout.rightMargin: Tokens.pageMargin; Layout.topMargin: Tokens.space2; spacing: Tokens.space3
            readonly property var users: panel.room ? panel.room.users || [] : []
            readonly property bool waiting: users.length < 2

            Connections { target: panel.room; ignoreUnknownSignals: true; function onLeftRoom() { panel.confirmingEnd = false; } }

            RowLayout {
                Layout.fillWidth: true; spacing: Tokens.space3
                Repeater {
                    model: listenSection.users
                    delegate: RowLayout {
                        id: member; required property var modelData; required property int index; spacing: Tokens.space2
                        PersonAvatar { implicitWidth: Tokens.height8; implicitHeight: Tokens.height8; name: member.modelData.name || ""; source: member.modelData.avatar || ""; pendant: member.modelData.avatarPendant || "" }
                        Label { Layout.maximumWidth: Tokens.albumColumn - Tokens.height8; text: member.modelData.name || ""; font.pixelSize: Tokens.textBase; elide: Text.ElideRight }
                        VipTag { level: member.modelData.vipLevel || "" }
                    }
                }
                Label { visible: listenSection.waiting; text: "等好友加入…"; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "listenEnd"; implicitHeight: Tokens.height8; flat: true; opacity: panel.confirmingEnd ? 0 : 1
                    Behavior on opacity { NumberAnimation { duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
                    enabled: !panel.confirmingEnd && (!panel.room || !panel.room.busy)
                    text: panel.room && panel.room.host ? "结束" : "退出"; font.pixelSize: Tokens.textSm
                    onClicked: panel.room.host && !listenSection.waiting ? panel.confirmingEnd = true : panel.listenEndRequested()
                }
            }

            Label {
                readonly property var stats: panel.room ? panel.room.statistics || ({}) : ({})
                visible: !listenSection.waiting && text.length > 0; Layout.fillWidth: true
                text: stats.listenCount > 0 ? "一起听过 " + stats.listenCount + " 次" + (stats.totalSeconds > 0 ? "，共 " + Format.spoken(stats.totalSeconds) : "") : ""
                font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
            }

            RowLayout {
                visible: listenSection.waiting; Layout.fillWidth: true; spacing: Tokens.space4
                QrCode { Layout.alignment: Qt.AlignTop; maxSide: Tokens.tileLg; content: panel.room ? panel.room.shareUrl : "" }
                ColumnLayout {
                    Layout.fillWidth: true; Layout.alignment: Qt.AlignTop; spacing: Tokens.space2
                    Label { Layout.fillWidth: true; text: "用网易云音乐 App 扫码，或把链接发给好友"; font.pixelSize: Tokens.textSm; wrapMode: Text.Wrap }
                    Button {
                        implicitHeight: Tokens.height8; icon.name: "edit-copy-symbolic"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm
                        text: "复制邀请链接"; font.pixelSize: Tokens.textSm; onClicked: { Clipboard.copy(panel.room.shareUrl); panel.listenLinkCopied(); }
                    }
                }
            }

            ColumnLayout {
                id: inviteFriends
                readonly property var candidates: (Source.friendsListening || []).filter(f => !listenSection.users.some(u => u.userId === f.userId))
                visible: listenSection.waiting && candidates.length > 0; Layout.fillWidth: true; spacing: Tokens.space1
                Label { Layout.fillWidth: true; text: "邀请好友"; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                Repeater {
                    model: inviteFriends.candidates.slice(0, 4)
                    delegate: PersonRow {
                        required property var modelData; Layout.fillWidth: true; width: parent.width
                        avatar: modelData.avatar || ""; pendant: modelData.avatarPendant || ""; name: modelData.name || ""
                        detail: modelData.online ? (modelData.description || "在线") : modelData.lastTime > 0 ? "上次一起听 · " + Format.ago(modelData.lastTime) : ""
                        onClicked: panel.listenInviteRequested(modelData.userId, modelData.name || "")
                    }
                }
            }

            Item {
                objectName: "listenHintSlot"; Layout.fillWidth: true; implicitHeight: Math.max(roomHint.implicitHeight, endConfirm.implicitHeight)
                Label {
                    id: roomHint; anchors.left: parent.left; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    opacity: panel.confirmingEnd ? 0 : 1; visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
                    text: panel.room && panel.room.host ? "你放的歌会同步给好友，两人都能切歌和暂停" : "歌单由房主决定，两人都能切歌和暂停"
                    font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); wrapMode: Text.Wrap
                }
                RowLayout {
                    id: endConfirm; anchors.left: parent.left; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    spacing: Tokens.space2; opacity: panel.confirmingEnd ? 1 : 0; visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
                    Label { Layout.fillWidth: true; text: "好友那边也会停止播放"; font.pixelSize: Tokens.textSm; wrapMode: Text.Wrap }
                    Button { objectName: "listenEndConfirm"; implicitHeight: Tokens.height8; text: "结束一起听"; font.pixelSize: Tokens.textSm; enabled: panel.confirmingEnd && (!panel.room || !panel.room.busy); onClicked: { panel.confirmingEnd = false; panel.listenEndRequested(); } }
                    Button { objectName: "listenEndCancel"; implicitHeight: Tokens.height8; flat: true; text: "取消"; font.pixelSize: Tokens.textSm; enabled: panel.confirmingEnd; onClicked: panel.confirmingEnd = false }
                }
            }

            Kirigami.InlineMessage { Layout.fillWidth: true; visible: text.length > 0; type: Kirigami.MessageType.Error; text: panel.room ? panel.room.error || "" : "" }
        }

        SectionLabel { Layout.topMargin: Tokens.space4; visible: panel.current !== null; text: "正在播放" }
        TrackTile {
            Layout.fillWidth: true; Layout.leftMargin: Tokens.pageMargin; Layout.rightMargin: Tokens.pageMargin
            visible: panel.current !== null; index: panel.currentIndex
            modelData: panel.current || { name: "", artist: "", album: "", dur: 0, fee: 0, cover: "" }
            current: true; showReason: !!modelData.smartReason; note: panel.roomNote(panel.current); onActivated: panel.nowPlayingRequested()
        }

        SectionLabel { Layout.topMargin: Tokens.space4; visible: panel.upcoming.length > 0; text: "接下来播放" }
        AppListView {
            id: list; objectName: "queueList"
            Layout.fillWidth: true; Layout.fillHeight: true; leftMargin: Tokens.pageMargin; rightMargin: Tokens.pageMargin; bottomMargin: Tokens.space6
            spacing: Tokens.space2; model: order
            moveDisplaced: Transition { NumberAnimation { property: "y"; duration: Tokens.motionFast; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
            remove: Transition { enabled: panel.opened; NumberAnimation { property: "opacity"; to: 0; duration: Tokens.motionFast; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
            add: Transition { enabled: panel.opened; NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
            displaced: Transition {
                enabled: panel.opened
                NumberAnimation { property: "y"; duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut }
                NumberAnimation { property: "opacity"; to: 1; duration: Tokens.motionBase }
            }

            delegate: Item {
                id: row; required property int index; required property int src; property var frozen: null
                readonly property var track: row.frozen || panel.upcoming[row.src] || { name: "", artist: "", album: "", dur: 0, fee: 0, cover: "" }
                width: list.width - list.leftMargin - list.rightMargin; implicitHeight: tile.implicitHeight
                function focusTile() { tile.forceActiveFocus(); }
                ListView.onPooled: Actions.clearFocusWithin(row)
                ListView.onReused: { row.frozen = null; row.opacity = 1; }

                Kirigami.ListItemDragHandle {
                    anchors.right: tile.left; anchors.rightMargin: Tokens.space1; anchors.verticalCenter: tile.verticalCenter
                    implicitWidth: Tokens.iconSm; implicitHeight: Tokens.iconSm; listItem: row; listView: list
                    onMoveRequested: (oldIndex, newIndex) => order.move(oldIndex, newIndex, 1)
                    HoverHandler { id: handleHover }
                    ToolTip.visible: handleHover.hovered; ToolTip.delay: 600; ToolTip.text: "拖动调整顺序（也可聚焦后按 Alt+↑/↓）"
                    onDropped: panel.commitMove(row.src, row.index)
                }
                TrackTile {
                    id: tile; width: parent.width; index: row.index; modelData: row.track; showReason: !!row.track.smartReason
                    removable: true; hangingMarker: false; locked: panel.locked(row.track); note: panel.roomNote(row.track)
                    onActivated: i => panel.activated(panel.currentIndex + 1 + i)
                    onRemoveRequested: i => panel.removeRequested(panel.currentIndex + 1 + i)
                    Keys.onUpPressed: e => { if ((e.modifiers & Qt.AltModifier) && row.index > 0) panel.commitMove(row.src, row.index - 1, true); else e.accepted = false; }
                    Keys.onDownPressed: e => { if ((e.modifiers & Qt.AltModifier) && row.index < order.count - 1) panel.commitMove(row.src, row.index + 1, true); else e.accepted = false; }
                }
            }

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent; width: parent.width - 2 * Tokens.pageMargin; visible: panel.upcoming.length === 0
                icon.name: "view-media-playlist"; text: panel.current ? "这是队列里最后一首" : "队列是空的"
                explanation: "在任意列表里点一首歌，它所在的列表会成为新的队列"
            }
        }
    }
}
