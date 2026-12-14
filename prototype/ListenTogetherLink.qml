// 一起听与本机播放的双向同步
import QtQuick

QtObject {
    id: link
    required property var room
    required property var playback
    property bool applying: false
    readonly property bool followingPairHost: link.room.inRoom && !link.room.host

    function ids(tracks) { return (tracks || []).map(t => t.id); }
    function same(a, b) { return a.length === b.length && a.every((id, i) => id === b[i]); }

    function adopt() {
        const tracks = link.room.tracks || [];
        if (!link.room.inRoom || tracks.length === 0 || link.same(link.ids(tracks), link.ids(link.playback.queue))) return;
        const current = link.playback.current, at = current ? tracks.findIndex(t => t.id === current.id) : -1;
        link.applying = true;
        if (at >= 0) { link.playback.queue = tracks; link.playback.index = at; }
        else if (current) { link.playback.queue = [current].concat(tracks); link.playback.index = 0; }
        else link.playback.restore(tracks, 0);
        link.applying = false;
    }

    function shareQueue() {
        if (link.room.inRoom && link.room.host && link.playback.queue.length > 0
                && !link.same(link.ids(link.playback.queue), link.ids(link.room.tracks)))
            link.room.syncQueue(link.ids(link.playback.queue));
    }

    function apply(kind, songId, progressMs, playing) {
        const progressOnly = kind === "progress";
        if (progressOnly && link.playback.current?.id !== songId) return;
        const engine = link.playback.engine;
        link.room.setRemoteApplying(true); link.applying = true;
        if (songId > 0 && (!link.playback.current || link.playback.current.id !== songId)) {
            let at = link.playback.queue.findIndex(t => t.id === songId);
            if (at < 0) {
                const track = (link.room.tracks || []).find(t => t.id === songId);
                if (track) { link.playback.queue = link.playback.queue.concat([track]); at = link.playback.queue.length - 1; }
            }
            if (at >= 0) link.playback.play(link.playback.queue, at);
        }
        if (songId > 0 && link.playback.current?.id !== songId) engine.playing = false;
        else {
            if (kind === "goto" || progressOnly || Math.abs(engine.position - progressMs / 1000) > 2) engine.seek(progressMs / 1000);
            if (!progressOnly) engine.playing = playing;
        }
        link.applying = false; link.room.setRemoteApplying(false);
    }

    readonly property Connections _room: Connections {
        target: link.room
        function onTracksChanged() { link.adopt(); }
        function onCommandReceived(kind, songId, progressMs, playing) { link.apply(kind, songId, progressMs, playing); }
    }
    readonly property Connections _inRoom: Connections {
        target: link.room
        function onStateChanged() { Qt.callLater(link.shareQueue); }
    }
    readonly property Connections _queue: Connections {
        target: link.playback
        function onQueueChanged() { if (!link.applying) Qt.callLater(link.shareQueue); }
    }
}
