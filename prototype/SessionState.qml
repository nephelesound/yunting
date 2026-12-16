// 会话状态持久化（QtCore.Settings）
import QtQuick
import QtCore

Item {
    id: persisted
    required property var window
    required property var player
    readonly property int maxQueue: 500
    readonly property var pivots: ["home", "mine", "search"]
    property bool restored: false

    Settings {
        id: saved; category: "session"
        property string queue: "[]"; property int index: -1; property string origin: ""; property real position: 0
        property real volume: 0.7; property bool muted: false; property string quality: "auto"
        property string scrobbleMode: "legacy"; property int mode: 0; property string page: "home"
        property int width: 0; property int height: 0; property bool maximized: false
    }

    Component.onCompleted: {
        const engine = persisted.player.engine;
        engine.volume = saved.volume; engine.muted = saved.muted; engine.quality = saved.quality;
        if (saved.scrobbleMode === "legacy" || saved.scrobbleMode === "ncbl") engine.scrobbleMode = saved.scrobbleMode;
        persisted.player.mode = saved.mode;
        let queue = [];
        try { queue = JSON.parse(saved.queue); } catch (e) { queue = []; }
        if (queue.length > 0 && saved.index >= 0) {
            persisted.player.restore(queue, saved.index); persisted.player.origin = saved.origin;
            engine.playing = false; engine.seek(saved.position);
        }
        if (persisted.pivots.includes(saved.page)) persisted.window.switchPivot(saved.page);
        if (saved.width > 0 && saved.height > 0) { persisted.window.width = saved.width; persisted.window.height = saved.height; }
        if (saved.maximized) persisted.window.showMaximized();
        persisted.restored = true; persisted.queueDirty = true; Qt.callLater(persisted.saveQueue);
    }

    // 顺序播放只更新索引。离开已保存的范围才移动窗口，正常退出时仍按当前曲目居中。
    property int windowStart: 0
    property bool queueDirty: false
    function saveQueue(center) {
        const index = persisted.player.index, queue = persisted.player.queue;
        const start = Math.max(0, Math.min(index - persisted.maxQueue / 2, queue.length - persisted.maxQueue));
        if (persisted.queueDirty || index < persisted.windowStart || index >= persisted.windowStart + persisted.maxQueue
                || (center && start !== persisted.windowStart)) {
            persisted.windowStart = start;
            saved.queue = JSON.stringify(queue.slice(start, start + persisted.maxQueue));
            persisted.queueDirty = false;
        }
        saved.index = index - persisted.windowStart;
    }
    Connections {
        target: persisted.player; enabled: persisted.restored
        function onQueueChanged() { persisted.queueDirty = true; Qt.callLater(persisted.saveQueue); }
        function onIndexChanged() { Qt.callLater(persisted.saveQueue); }
    }
    Binding { when: persisted.restored; target: saved; property: "origin"; value: persisted.player.origin }
    Connections {
        target: Qt.application
        function onAboutToQuit() {
            persisted.saveQueue(true);
            saved.position = Math.floor(persisted.player.engine.position);
        }
    }
    Binding { when: persisted.restored; target: saved; property: "volume"; value: persisted.player.engine.volume }
    Binding { when: persisted.restored; target: saved; property: "muted"; value: persisted.player.engine.muted }
    Binding { when: persisted.restored; target: saved; property: "quality"; value: persisted.player.engine.quality }
    Binding { when: persisted.restored; target: saved; property: "scrobbleMode"; value: persisted.player.engine.scrobbleMode }
    Binding { when: persisted.restored; target: saved; property: "mode"; value: persisted.player.mode }
    Binding { when: persisted.restored && persisted.pivots.includes(persisted.window.page); target: saved; property: "page"; value: persisted.window.page }
    Binding { when: persisted.restored; target: saved; property: "maximized"; value: persisted.window.visibility === Window.Maximized }
    Binding { when: persisted.restored && persisted.window.visibility === Window.Windowed; target: saved; property: "width"; value: persisted.window.width }
    Binding { when: persisted.restored && persisted.window.visibility === Window.Windowed; target: saved; property: "height"; value: persisted.window.height }
}
