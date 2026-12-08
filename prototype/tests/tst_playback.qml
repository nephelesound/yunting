// 队列循环规则：列表循环只剩一首时，自然播完必须重播，而不是停住。
import QtQuick
import QtTest
import ".."

Item {
    id: root
    width: 400
    height: 300

    Component { id: engineComponent; SimEngine {} }
    Component { id: playbackComponent; Playback {} }

    TestCase {
        name: "Playback"
        when: windowShown

        function test_singleTrackListLoopRepeats() {
            const engine = createTemporaryObject(engineComponent, root);
            const player = createTemporaryObject(playbackComponent, root,
                { engine: engine, vip: false });
            const track = { id: 1, name: "Only", artist: "A", album: "", dur: 200, fee: 0, cover: "" };
            player.play([track], 0);
            compare(player.current.id, 1);
            verify(engine.playing);

            engine.finished();
            compare(player.current.id, 1);
            verify(engine.playing);
            compare(engine.position, 0);
        }

        // 切进 / 切出心动模式：换队列但不重新开始这首；新队列里没有这首时它排在最前
        function test_requeueKeepsTheCurrentTrack() {
            const engine = createTemporaryObject(engineComponent, root);
            const player = createTemporaryObject(playbackComponent, root,
                { engine: engine, vip: false });
            const t = id => ({ id: id, name: "T" + id, artist: "A", album: "", dur: 200, fee: 0, cover: "" });
            const liked = [t(1), t(2), t(3)];
            player.play(liked, 1, "liked");
            engine.position = 42;

            player.requeue([t(20), t(21)], "heart");
            compare(player.origin, "heart");
            compare(player.queue.map(x => x.id), [2, 20, 21]);
            compare(player.index, 0);
            compare(engine.position, 42);

            player.requeue(liked, "liked");
            compare(player.origin, "liked");
            compare(player.index, 1);
            compare(engine.position, 42);
        }
    }
}
