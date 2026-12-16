import QtQuick
import QtTest
import ".."

Item {
    id: root
    width: 1000; height: 700
    Component { id: snapshotComponent; Snapshot {} }
    Component { id: pageComponent; NowPlayingPage { width: root.width; height: root.height; timeline: LyricTimeline { track: ({ id: 903, name: "歌", artist: "歌手", cover: "", dur: 300 }) } } }
    Component { id: frameSampler; FrameAnimation { running: true } }

    TestCase {
        name: "LyricsFill"; when: windowShown
        function initTestCase() { Source.snapshot = snapshotComponent.createObject(root, { fixture: "worst" }); }
        function cleanupTestCase() { Source.snapshot.fixture = ""; }
        function sungRows(text) {
            const layer = findChild(text, "fillLayer"), rows = [];
            for (let i = 0; i < layer.children.length; ++i) if (layer.children[i].objectName === "sungRow") rows.push(layer.children[i]);
            return rows;
        }
        function test_wrappedLineFillsRowByRow() {
            const page = createTemporaryObject(pageComponent, root); page.timeline.elapsed = 14;
            const view = findChild(page, "lyrics"); tryVerify(() => view.count > 3 && view.itemAtIndex(1) !== null);
            compare(page.lyricIndex, 1); fuzzyCompare(page.timeline.fill, 0.5, 0.01);
            const text = findChild(view.itemAtIndex(1), "lyricText"); tryVerify(() => text.lineCount > 2, 2000);
            const rows = sungRows(text); compare(rows.length, text.lineCount);
            const state = rows.map(r => r.sung >= r.modelData.width - 0.5 ? "f" : r.sung > 0.5 ? "p" : "n").join("");
            verify(/^f+p?n+$/.test(state), state);
            const total = rows.reduce((s, r) => s + r.modelData.width, 0), filled = rows.reduce((s, r) => s + r.sung, 0);
            fuzzyCompare(filled, total * page.timeline.fill, 1); verify(rows[1].y > rows[0].y);
            compare(text.color, Qt.rgba(0, 0, 0, 0)); compare(findChild(rows[0], "sungCopy").color, Tokens.accent);
            compare(findChild(rows[rows.length - 1], "restCopy").color, text.ink);

            page.timeline.elapsed = 22; tryCompare(page, "lyricIndex", 2);
            const next = findChild(view.itemAtIndex(2), "lyricText");
            tryVerify(() => sungRows(next).length === 1 && sungRows(next)[0].sung > 0, 2000); compare(sungRows(text).length, 0);
            page.timeline.elapsed = 14; tryCompare(page, "lyricIndex", 1); tryVerify(() => sungRows(text).length === text.lineCount, 2000);
            fuzzyCompare(sungRows(text).reduce((s, r) => s + r.sung, 0), total * page.timeline.fill, 1); compare(next.color, next.ink);
        }
        function test_followGlidesWhenLinesRewrap() {
            const page = createTemporaryObject(pageComponent, root); page.timeline.elapsed = 5;
            const view = findChild(page, "lyrics"); tryVerify(() => view.count > 3 && view.itemAtIndex(2) !== null);
            compare(page.lyricIndex, 0); wait(Tokens.motionSlow * 2);
            for (const step of [{ elapsed: 14, index: 1 }, { elapsed: 22, index: 2 }]) {
                const top = () => view.itemAtIndex(step.index).y - view.contentY, start = top();
                let last = start, jump = 0; const sampler = frameSampler.createObject(root);
                sampler.triggered.connect(() => { const now = top(); jump = Math.max(jump, Math.abs(now - last)); last = now; });
                page.timeline.elapsed = step.elapsed; compare(page.lyricIndex, step.index); wait(Tokens.motionSlow * 3); sampler.destroy();
                verify(jump < Math.max(page.pitch, Math.abs(top() - start) / 2));
                const item = view.itemAtIndex(step.index), text = findChild(item, "lyricText");
                fuzzyCompare(item.y - view.contentY + text.height / 2, view.focusOffset + page.pitch / 2, 1);
            }
        }
    }
}
