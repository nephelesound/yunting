import QtQuick

QtObject {
    id: history
    property var settings: null
    property var tracks: Object.create(null)
    property var artists: Object.create(null)
    // 旧版的 taste 只作初始值，升级时不必一次重写所有历史。
    readonly property var legacy: {
        const raw = history.settings?.value("taste", "");
        if (!raw) return null;
        try { return JSON.parse(raw); } catch (e) { return null; }
    }
    onSettingsChanged: { history.tracks = Object.create(null); history.artists = Object.create(null); }

    function trackStats(id) {
        if (!(id in history.tracks)) {
            const raw = history.settings?.value("tracks/" + id, "");
            let stats = history.legacy?.tracks?.[id] || null;
            if (raw) {
                try { stats = JSON.parse(raw); } catch (e) {}
            }
            history.tracks[id] = stats;
        }
        return history.tracks[id];
    }
    function artistScore(name) {
        if (!(name in history.artists)) {
            const initial = Number(history.legacy?.artists?.[name]) || 0;
            history.artists[name] = history.settings ? Number(history.settings.value("artists/" + encodeURIComponent(name), initial)) : initial;
        }
        return history.artists[name];
    }
    function record(id, stats, delta) {
        history.tracks[id] = stats;
        if (history.settings) history.settings.setValue("tracks/" + id, JSON.stringify(stats));
        if (!stats.artist || !delta) return;
        const score = Math.max(-8, Math.min(20, history.artistScore(stats.artist) + delta));
        history.artists[stats.artist] = score;
        if (history.settings) history.settings.setValue("artists/" + encodeURIComponent(stats.artist), score);
    }
    function recordStart(track) {
        if (!track || !track.id) return;
        const id = String(track.id), old = history.trackStats(id) || {};
        const stats = Object.assign({}, old, { plays: (Number(old.plays) || 0) + 1, finishes: Number(old.finishes) || 0, skips: Number(old.skips) || 0,
                                               artist: track.artist || old.artist || "", name: track.name || old.name || "", last: Date.now() });
        history.record(id, stats, 0.35);
    }
    function recordEnd(track, position, duration, finished) {
        if (!track || !track.id) return;
        const id = String(track.id), old = history.trackStats(id); if (!old) return;
        const total = Number(duration) || Number(track.dur) || 0, pos = Number(position) || 0;
        const ratio = total > 0 ? Math.min(1, pos / total) : (finished ? 1 : 0);
        const skipped = !finished && ratio < 0.5 && pos < 30, completed = finished || ratio >= 0.9;
        const stats = Object.assign({}, old, { last: Date.now() });
        if (completed) stats.finishes = (Number(old.finishes) || 0) + 1;
        if (skipped) stats.skips = (Number(old.skips) || 0) + 1;
        history.record(id, stats, completed ? 0.25 : skipped ? -0.2 : 0);
    }
}
