// 智能续播：本地口味档与队列尾部补歌
pragma ComponentBehavior: Bound
import QtQuick
import QtCore

QtObject {
    id: smart

    required property var player; required property var source
    property bool persist: false; property bool enabled: true; readonly property int maxAppend: 5
    property var profile: ({ tracks: {}, artists: {}, updated: 0 })
    property var lastTrack: null; property bool lastStarted: false; property real lastPosition: 0; property bool lastFinished: false
    property var lastAppendAt: 0; property string lastReason: ""; property bool restored: false
    property Component settingsComponent: Component { Settings { category: "smartQueue"; property bool enabled: true; property string taste: "{}" } }
    property var saved: null

    Component.onCompleted: {
        if (smart.persist) {
            smart.saved = smart.settingsComponent.createObject(smart); smart.enabled = smart.saved.enabled;
            try { const parsed = JSON.parse(smart.saved.taste); if (parsed && typeof parsed === "object") smart.profile = smart.normalizeProfile(parsed); } catch (e) {}
        }
        smart.restored = true; smart.lastTrack = smart.player.current ? Object.assign({}, smart.player.current) : null;
        smart.lastStarted = false; smart.lastPosition = 0; smart.lastFinished = false;
        smart.prefetchNext(); smart.maybeExtend();
    }

    property Binding enabledBinding: Binding { when: smart.persist && smart.restored; target: saved; property: "enabled"; value: smart.enabled }
    property Binding tasteBinding: Binding { when: smart.persist && smart.restored; target: saved; property: "taste"; value: JSON.stringify(smart.profile) }

    function normalizeProfile(raw) {
        return { tracks: raw && typeof raw.tracks === "object" && raw.tracks !== null ? raw.tracks : {},
                 artists: raw && typeof raw.artists === "object" && raw.artists !== null ? raw.artists : {}, updated: Number(raw && raw.updated) || 0 };
    }
    function artistScore(name) { return Number(smart.profile.artists[name] || 0); }
    function bumpArtist(name, delta) {
        if (!name) return;
        const artists = Object.assign({}, smart.profile.artists);
        artists[name] = Math.max(-8, Math.min(20, smart.artistScore(name) + delta));
        smart.profile = { tracks: smart.profile.tracks, artists, updated: Date.now() };
    }
    function _saveTrack(id, stats) { const tracks = Object.assign({}, smart.profile.tracks); tracks[id] = stats; smart.profile = { tracks, artists: smart.profile.artists, updated: Date.now() }; }
    function recordStart(track) {
        if (!track || !track.id) return;
        const id = String(track.id), old = smart.profile.tracks[id] || {};
        const stats = Object.assign({}, old, { plays: (Number(old.plays) || 0) + 1, finishes: Number(old.finishes) || 0, skips: Number(old.skips) || 0,
                                               artist: track.artist || old.artist || "", name: track.name || old.name || "", last: Date.now() });
        smart._saveTrack(id, stats); smart.bumpArtist(stats.artist, 0.35);
    }
    function recordEnd(track, position, duration, finished) {
        if (!track || !track.id) return;
        const id = String(track.id), old = smart.profile.tracks[id]; if (!old) return;
        const total = Number(duration) || Number(track.dur) || 0, pos = Number(position) || 0;
        const ratio = total > 0 ? Math.min(1, pos / total) : (finished ? 1 : 0);
        const skipped = !finished && ratio < 0.5 && pos < 30, completed = finished || ratio >= 0.9;
        const stats = Object.assign({}, old, { last: Date.now() });
        if (completed) stats.finishes = (Number(old.finishes) || 0) + 1;
        if (skipped) stats.skips = (Number(old.skips) || 0) + 1;
        smart._saveTrack(id, stats);
        if (completed) smart.bumpArtist(stats.artist, 0.25); else if (skipped) smart.bumpArtist(stats.artist, -0.2);
    }

    function addPool(out, list, weight) { for (let i = 0; list && i < list.length; i++) if (list[i] && list[i].id) out.push({ track: list[i], weight }); }
    function candidatePool() {
        const p = smart.source.pe || {}, out = [];
        for (const [list, w] of [[(p.daily || {}).tracks, 0.55], [(p.radar || {}).tracks, 0.5], [(p.similar || {}).tracks, 0.45],
                                 [(p.heart || {}).tracks, 0.4], [(p.liked || {}).tracks, 0.35], [smart.source.fmTracks, 0.45],
                                 [(smart.source.recent || {}).tracks, 0.15], [(smart.source.hotChart || {}).tracks, -0.1]])
            smart.addPool(out, list, w);
        return out;
    }
    function score(track, weight) {
        const stats = smart.profile.tracks[String(track.id)] || {}, plays = Number(stats.plays) || 0;
        const completion = plays > 0 ? (Number(stats.finishes) || 0) / plays : 0, skipRate = plays > 0 ? (Number(stats.skips) || 0) / plays : 0;
        const recency = Math.exp(-Math.max(0, stats.last ? (Date.now() - stats.last) / 86400000 : 999) / 10);
        const liked = smart.source.isLiked && smart.source.isLiked(track.id) ? 1.3 : 0;
        const sameArtist = smart.player.current && smart.player.current.artist && track.artist === smart.player.current.artist ? 0.35 : 0;
        return (Number(weight) || 0) + smart.artistScore(track.artist) * 0.55 + completion * 1.6 + liked + sameArtist
            + (plays === 0 ? 0.75 : 0) - recency * 1.1 - skipRate * 1.4;
    }
    function reasonFor(track) {
        const stats = smart.profile.tracks[String(track.id)] || {};
        if (smart.source.isLiked && smart.source.isLiked(track.id)) return "你点过红心";
        if (smart.artistScore(track.artist) > 1.0) return "常听 " + track.artist;
        return (Number(stats.plays) || 0) > 0 ? "最近常听" : "换换口味";
    }
    function rankCandidates(pool, limit, exclude) {
        const entries = [], seen = {};
        for (const raw of pool || []) {
            const track = raw && raw.track ? raw.track : raw, weight = raw && raw.track ? raw.weight : 0;
            if (!track || !track.id) continue;
            const id = String(track.id); if (seen[id] || (exclude && exclude[id])) continue;
            seen[id] = true; entries.push({ track, weight, score: smart.score(track, weight) });
        }
        entries.sort((a, b) => b.score - a.score || String(a.track.id).localeCompare(String(b.track.id)));
        const picked = [], artistCount = {};
        for (let pass = 0; pass < 2 && picked.length < limit; pass++)
            for (const entry of entries) {
                if (picked.length >= limit) break;
                if (picked.indexOf(entry) >= 0) continue;
                const artist = entry.track.artist || "";
                if (pass === 0 && artistCount[artist]) continue;
                artistCount[artist] = (artistCount[artist] || 0) + 1; picked.push(entry);
            }
        return picked.map(entry => { const reason = smart.reasonFor(entry.track); return Object.assign({}, entry.track, { smartReason: reason, reason }); });
    }
    function playable(track) { return smart.player.playable ? smart.player.playable(track) : (track.fee !== 4 && (track.fee !== 1 || smart.player.vip)); }
    function prefetchNext() {
        const next = (smart.player.queue || [])[smart.player.index + 1];
        if (next && smart.player.engine && typeof smart.player.engine.prefetch === "function") smart.player.engine.prefetch(next.id);
    }
    function maybeExtend() {
        if (!smart.enabled || !smart.player.current || smart.player.origin === "fm" || smart.player.origin === "heart") return;
        if (smart.player.queue.length - smart.player.index - 1 > 2) return;
        const now = Date.now(); if (now - smart.lastAppendAt < 8000) return;
        const queued = {}; for (const t of smart.player.queue) queued[String(t.id)] = true;
        const picks = smart.rankCandidates(smart.candidatePool().filter(e => !queued[String(e.track.id)] && smart.playable(e.track)), smart.maxAppend, queued);
        if (!picks.length) return;
        smart.player.append(picks); smart.lastAppendAt = now; smart.lastReason = picks[0].smartReason || ""; smart.prefetchNext();
    }

    readonly property Connections _engine: Connections {
        target: smart.player.engine
        function onPositionChanged() { smart.lastPosition = smart.player.engine.position; }
        function onPlayingChanged() {
            if (!smart.player.engine.playing || smart.lastStarted || !smart.player.current) return;
            smart.lastTrack = Object.assign({}, smart.player.current); smart.lastStarted = true;
            smart.lastPosition = 0; smart.lastFinished = false; smart.recordStart(smart.player.current);
        }
        function onFinished() { smart.lastFinished = true; smart.lastPosition = Number(smart.player.engine.duration) || smart.lastPosition; }
        function onTrackChanged() {
            if (smart.lastTrack && smart.lastStarted) smart.recordEnd(smart.lastTrack, smart.lastPosition, smart.lastTrack.dur, smart.lastFinished);
            smart.lastTrack = smart.player.current ? Object.assign({}, smart.player.current) : null;
            smart.lastStarted = !!smart.player.current; smart.lastPosition = 0; smart.lastFinished = false;
            if (smart.player.current) smart.recordStart(smart.player.current);
            smart.prefetchNext(); smart.maybeExtend();
        }
    }
    readonly property Connections _queue: Connections { target: smart.player; function onIndexChanged() { smart.prefetchNext(); smart.maybeExtend(); } }
    onEnabledChanged: smart.maybeExtend()
}
