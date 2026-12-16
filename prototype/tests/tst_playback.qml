import QtQuick
import QtTest
import ".."

Item {
    id: root
    width: 400; height: 300
    Component { id: engineComponent; SimEngine {} }
    Component { id: playbackComponent; Playback {} }

    TestCase {
        name: "Playback"; when: windowShown
        function test_singleTrackListLoopRepeats() {
            const engine = createTemporaryObject(engineComponent, root), player = createTemporaryObject(playbackComponent, root, { engine, vip: false });
            player.play([{ id: 1, name: "Only", artist: "A", album: "", dur: 200, fee: 0, cover: "" }], 0);
            compare(player.current.id, 1); verify(engine.playing);
            engine.finished(); compare(player.current.id, 1); verify(engine.playing); compare(engine.position, 0);
        }
        function test_shuffleRespectsAvailabilityAndVipChanges() {
            const engine = createTemporaryObject(engineComponent, root);
            const player = createTemporaryObject(playbackComponent, root, { engine, mode: 2 });
            const tracks = Array.from({ length: 200 }, (_, i) => ({ id: i + 1, dur: 100, playable: i === 0, blockedBy: i === 99 ? "vip" : "unavailable" }));
            player.play(tracks, 0); player.next(); compare(player.index, 0);
            player.vip = true; player.next(); compare(player.index, 99);
            player.previous(); compare(player.index, 0);
        }
        function test_requeueKeepsTheCurrentTrack() {
            const engine = createTemporaryObject(engineComponent, root), player = createTemporaryObject(playbackComponent, root, { engine, vip: false });
            const t = id => ({ id, name: "T" + id, artist: "A", album: "", dur: 200, fee: 0, cover: "" }), liked = [t(1), t(2), t(3)];
            player.play(liked, 1, "liked"); engine.position = 42;
            player.requeue([t(20), t(21)], "heart");
            compare(player.origin, "heart"); compare(player.queue.map(x => x.id), [2, 20, 21]); compare(player.index, 0); compare(engine.position, 42);
            player.requeue(liked, "liked");
            compare(player.origin, "liked"); compare(player.index, 1); compare(engine.position, 42);
        }
    }
}
