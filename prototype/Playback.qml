// 播放队列、当前位置与播放模式管理
import QtQuick
import "Format.js" as Format

QtObject {
    id: playback
    required property var engine; property bool vip; property bool holdAtEnd: false
    property var queue: []; property int index: -1; property int mode: 0; property string origin
    readonly property var current: playback.index >= 0 && playback.index < playback.queue.length ? playback.queue[playback.index] : null
    signal blocked(var track, string reason)

    function playable(track) { return Format.blockedBy(track, playback.vip) === ""; }
    function play(tracks, i, origin) {
        if (i < 0 || i >= tracks.length) return;
        const track = tracks[i];
        if (!playback.playable(track)) { playback.blocked(track, Format.blockedBy(track, playback.vip)); return; }
        if (tracks !== playback.queue) { playback.origin = origin || ""; playback.queue = tracks; }
        playback.index = i; playback.engine.track = track; playback.engine.playing = true;
    }
    function step(delta) {
        const n = playback.queue.length; if (n === 0) return;
        if (playback.mode === 2) {
            // 先均匀抽样，受限曲目太多时再枚举，以免一直抽不到。
            for (let attempt = 0; attempt < 8; ++attempt) {
                const k = Math.floor(Math.random() * n);
                if (k !== playback.index && playback.playable(playback.queue[k])) {
                    playback.play(playback.queue, k);
                    return;
                }
            }
            const c = []; for (let k = 0; k < n; k++) if (k !== playback.index && playback.playable(playback.queue[k])) c.push(k);
            if (c.length > 0) playback.play(playback.queue, c[Math.floor(Math.random() * c.length)]);
            return;
        }
        let i = playback.index; do { i = (i + delta + n) % n; } while (!playback.playable(playback.queue[i]) && i !== playback.index);
        if (i !== playback.index) playback.play(playback.queue, i);
    }
    function next() { playback.step(1); }
    function previous() { playback.step(-1); }
    function insert(track, at) {
        if (playback.current === null) { playback.play([track], 0); return; }
        if (playback.current.id === track.id) return;
        const q = playback.queue.filter(t => t.id !== track.id), index = q.findIndex(t => t.id === playback.current.id);
        q.splice(at === "next" ? index + 1 : q.length, 0, track); playback.queue = q; playback.index = index;
    }
    function append(tracks) {
        const ids = {}; for (const t of playback.queue) ids[t.id] = true;
        const fresh = tracks.filter(t => !ids[t.id]); if (fresh.length > 0) playback.queue = playback.queue.concat(fresh);
    }
    function playNext(track) { playback.insert(track, "next"); }
    function enqueue(track) { playback.insert(track, "end"); }
    function move(from, to) {
        if (from === to || from < 0 || to < 0 || from >= playback.queue.length || to >= playback.queue.length) return;
        const q = playback.queue.slice(), playingId = playback.current ? playback.current.id : null;
        q.splice(to, 0, q.splice(from, 1)[0]); playback.queue = q; playback.index = q.findIndex(t => t.id === playingId);
    }
    function remove(i) { const q = playback.queue.slice(); q.splice(i, 1); if (i < playback.index) playback.index--; playback.queue = q; }
    function clearUpcoming() { playback.queue = playback.queue.slice(0, playback.index + 1); }
    function requeue(tracks, origin) {
        const track = playback.current; if (track === null) return;
        let i = tracks.findIndex(t => t.id === track.id); if (i < 0) { tracks = [track].concat(tracks); i = 0; }
        playback.origin = origin; playback.queue = tracks; playback.index = i;
    }
    function restore(tracks, i) { playback.queue = tracks; playback.index = Math.min(i, tracks.length - 1); playback.engine.track = playback.current; }

    readonly property Connections _engine: Connections {
        target: playback.engine
        function onFinished() {
            if (playback.holdAtEnd) return;
            if (playback.mode === 1 || playback.queue.length === 1) { playback.engine.seek(0); playback.engine.playing = true; }
            else playback.next();
        }
    }
}
