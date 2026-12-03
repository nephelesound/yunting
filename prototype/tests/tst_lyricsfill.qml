// 逐字歌词填色跟着折行走：折成几行的当前句，唱过的行整行填色，正在唱的那行填到唱到的位置（#6）
import QtQuick
import QtTest
import ".."

Item {
    id: root
    width: 1000
    height: 700

    Component { id: snapshotComponent; Snapshot {} }
    Component { id: pageComponent; NowPlayingPage { width: root.width; height: root.height } }
    Component { id: frameSampler; FrameAnimation { running: true } }

    TestCase {
        name: "LyricsFill"
        when: windowShown

        function initTestCase() {
            Source.snapshot = snapshotComponent.createObject(root, { fixture: "worst" });
        }
        function cleanupTestCase() {
            Source.snapshot.fixture = "";
        }

        function test_wrappedLineFillsRowByRow() {
            // 第 2 句从 10 秒唱到 18 秒：14 秒时唱了一半
            const page = createTemporaryObject(pageComponent, root, {
                track: { id: 903, name: "歌", artist: "歌手", cover: "", dur: 300 }, elapsed: 14 });
            const view = findChild(page, "lyrics");
            tryVerify(() => view.count > 3 && view.itemAtIndex(1) !== null);
            compare(page.lyricIndex, 1);
            fuzzyCompare(page.fill, 0.5, 0.01);

            const text = findChild(view.itemAtIndex(1), "lyricText");
            tryVerify(() => text.lineCount > 2, 2000, "这句在半屏里要折成至少三行，行数 " + text.lineCount);
            const rows = sungRows(text);
            compare(rows.length, text.lineCount, "每行一个填色裁剪");
            // 按行依次填：前面若干行整行，至多一行填一段，后面都空；填的总量是唱过的那一半
            const widths = rows.map(r => Math.round(r.sung));
            // f = 整行，p = 一段，n = 空
            const state = rows.map(r => r.sung >= r.modelData.width - 0.5 ? "f" : r.sung > 0.5 ? "p" : "n").join("");
            verify(/^f+p?n+$/.test(state), "填色顺序：" + state + " " + widths);
            const total = rows.reduce((sum, r) => sum + r.modelData.width, 0);
            const filled = rows.reduce((sum, r) => sum + r.sung, 0);
            fuzzyCompare(filled, total * page.fill, 1, "填了唱过的那一半");
            verify(rows[1].y > rows[0].y, "各行上下排开，不叠在第一行");
            // 填色时原文不画：强调色字底下没有正文色的字，边缘不透白；唱过的部分用 Active 组的强调色，窗口失焦也不变灰
            compare(text.color, Qt.rgba(0, 0, 0, 0));
            compare(findChild(rows[0], "sungCopy").color, Tokens.accent);
            compare(findChild(rows[rows.length - 1], "restCopy").color, text.ink);

            // 换到下一句（单行）再换回来：只有当前句收集行，填色跟着当前句走
            page.elapsed = 22;
            tryCompare(page, "lyricIndex", 2);
            const next = findChild(view.itemAtIndex(2), "lyricText");
            tryVerify(() => sungRows(next).length === 1 && sungRows(next)[0].sung > 0, 2000, "下一句填上了");
            compare(sungRows(text).length, 0, "上一句不再填色");
            page.elapsed = 14;
            tryCompare(page, "lyricIndex", 1);
            tryVerify(() => sungRows(text).length === text.lineCount, 2000, "回到长句，每行一个裁剪");
            fuzzyCompare(sungRows(text).reduce((sum, r) => sum + r.sung, 0), total * page.fill, 1);
            compare(next.color, next.ink, "不再是当前句：原文照常画");
        }

        // 换句时当前句换成大字号、长句多折几行，上一句缩回：列表要一路滑过去，不能某一帧整段跳；
        // 停下来时当前句的中心落在中线那一行（#18）
        function test_followGlidesWhenLinesRewrap() {
            const page = createTemporaryObject(pageComponent, root, {
                track: { id: 903, name: "歌", artist: "歌手", cover: "", dur: 300 }, elapsed: 5 });
            const view = findChild(page, "lyrics");
            tryVerify(() => view.count > 3 && view.itemAtIndex(2) !== null);
            compare(page.lyricIndex, 0);
            wait(Tokens.motionSlow * 2);

            for (const step of [{ elapsed: 14, index: 1 }, { elapsed: 22, index: 2 }]) {
                // 新当前句顶边在屏上的位置：从换句前那一刻起逐帧比
                const top = () => view.itemAtIndex(step.index).y - view.contentY;
                const start = top();
                let last = start;
                let jump = 0;
                const sampler = frameSampler.createObject(root);
                sampler.triggered.connect(() => {
                    const now = top();
                    jump = Math.max(jump, Math.abs(now - last));
                    last = now;
                });
                page.elapsed = step.elapsed;
                compare(page.lyricIndex, step.index);
                wait(Tokens.motionSlow * 3);
                sampler.destroy();
                // 滑动最快的一帧也远小于全程（直接跳过去时一帧就是全程）
                const travel = Math.abs(top() - start);
                verify(jump < Math.max(page.pitch, travel / 2),
                       "第 " + step.index + " 句一帧挪了 " + Math.round(jump) + "px，全程 " + Math.round(travel) + "px");
                const item = view.itemAtIndex(step.index);
                const text = findChild(item, "lyricText");
                const center = item.y - view.contentY + text.height / 2;
                fuzzyCompare(center, view.focusOffset + page.pitch / 2, 1, "第 " + step.index + " 句停在中线");
            }
        }

        function sungRows(text) {
            const layer = findChild(text, "fillLayer");
            const rows = [];
            for (let i = 0; i < layer.children.length; ++i)
                if (layer.children[i].objectName === "sungRow")
                    rows.push(layer.children[i]);
            return rows;
        }
    }
}
