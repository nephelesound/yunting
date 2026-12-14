// 音频引擎原型模拟
import QtQuick

Item {
    id: engine
    property var track: null
    property bool playing: false
    property real position: 0
    property real volume: 0.7
    property bool muted: false
    property string quality: "auto"
    readonly property var qualities: ["auto", "standard", "higher", "exhigh", "lossless", "hires"]
    property string scrobbleMode: "legacy"
    property bool eqAvailable: false
    property var eqGains: [0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    property real bassBoost: 0
    property real stereoWidth: 1
    property string outputDevice: ""
    readonly property real duration: engine.track ? engine.track.dur : 0

    signal finished()
    signal failed(string reason)

    onTrackChanged: engine.position = 0
    function toggle() { engine.playing = !engine.playing; }
    function seek(seconds) { engine.position = Math.max(0, Math.min(engine.duration, seconds)); }

    Timer {
        interval: 1000; repeat: true; running: engine.playing && engine.track !== null
        onTriggered: {
            engine.position = Math.min(engine.position + 1, engine.duration);
            if (engine.duration > 0 && engine.position >= engine.duration) { engine.playing = false; engine.finished(); }
        }
    }
}
