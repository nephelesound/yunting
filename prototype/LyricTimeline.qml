import QtQuick

QtObject {
    id: timeline
    property var track: null
    property real elapsed
    property bool playing
    property bool animate

    readonly property var lines: timeline.track ? Source.lyrics(timeline.track.id) : []
    readonly property bool timed: timeline.lines.length > 0 && timeline.lines[0].words !== undefined
    readonly property int index: {
        const lines = timeline.lines;
        if (!lines.length || lines[0].t < 0) return -1;
        let lo = 0, hi = lines.length - 1;
        while (lo < hi) {
            const mid = (lo + hi + 1) >> 1;
            if (lines[mid].t <= timeline.clock) lo = mid; else hi = mid - 1;
        }
        return lo;
    }
    readonly property var current: timeline.index >= 0 ? timeline.lines[timeline.index] : null
    readonly property var next: timeline.index >= 0 ? timeline.lines[timeline.index + 1] || null : null
    readonly property var progress: timeline.lineProgress(timeline.current, timeline.next, timeline.track?.dur || 0)
    readonly property real fill: timeline.progress(timeline.clock)

    property real clock: 0
    onElapsedChanged: if (!timeline.frames.running || Math.abs(timeline.elapsed - timeline.clock) > 0.35) timeline.clock = timeline.elapsed
    onTrackChanged: timeline.clock = timeline.elapsed
    readonly property FrameAnimation frames: FrameAnimation {
        running: timeline.animate && timeline.playing && timeline.current !== null
        onRunningChanged: timeline.clock = timeline.elapsed
        onTriggered: timeline.clock += frameTime
    }

    // 换句时计算一次字数和结束时间。按累计结束时间查找，拖回前面或字音重叠时也能定位。
    function lineProgress(line, next, songEnd) {
        if (!line) return () => 0;
        if (!line.words || !line.words.length) {
            const end = next ? next.t : Math.max(line.t + 1, songEnd);
            return time => end > line.t ? Math.max(0, Math.min(1, (time - line.t) / (end - line.t))) : Number(time >= line.t);
        }
        let total = 0, end = -Infinity;
        const words = line.words.map(w => {
            end = Math.max(end, w.t + w.d);
            const word = { start: w.t, duration: w.d, end, before: total, length: w.text.length };
            total += word.length;
            return word;
        });
        if (!total) return () => 0;
        return time => {
            let lo = 0, hi = words.length;
            while (lo < hi) {
                const mid = (lo + hi) >> 1;
                if (words[mid].end <= time) lo = mid + 1; else hi = mid;
            }
            if (lo === words.length) return 1;
            const w = words[lo];
            const fraction = time > w.start && w.duration > 0 ? (time - w.start) / w.duration : 0;
            return (w.before + w.length * fraction) / total;
        };
    }
}
