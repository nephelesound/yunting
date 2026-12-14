import QtQuick
import QtTest
import ".."

Item {
    id: root
    readonly property var tracks: [
        { id: 1, name: "一", artist: "A", album: "", dur: 200, fee: 0, cover: "" },
        { id: 2, name: "二", artist: "A", album: "", dur: 200, fee: 0, cover: "" },
        { id: 3, name: "三", artist: "A", album: "", dur: 200, fee: 0, cover: "" },
    ]
    Component { id: engineComponent; SimEngine {} }
    Component { id: playbackComponent; Playback {} }
    Component {
        id: roomComponent
        QtObject {
            property bool inRoom: true; property bool host: true; property var tracks: []
            property var synced: []; property var applyingLog: []
            signal stateChanged(); signal commandReceived(string kind, real songId, real progressMs, bool playing)
            function syncQueue(ids) { synced = synced.concat([ids]); }
            function setRemoteApplying(applying) { applyingLog = applyingLog.concat([applying]); }
        }
    }
    Component { id: linkComponent; ListenTogetherLink {} }

    TestCase {
        name: "ListenTogether"
        function make(host) {
            const engine = engineComponent.createObject(root), playback = playbackComponent.createObject(root, { engine }),
                  room = roomComponent.createObject(root, { host }), link = linkComponent.createObject(root, { room, playback });
            playback.holdAtEnd = Qt.binding(() => link.followingPairHost);
            return { engine, playback, room };
        }
        function test_hostQueueIsShared() {
            const t = make(true); t.playback.play(root.tracks, 0);
            tryVerify(() => t.room.synced.length === 1, 1000); compare(t.room.synced[0], [1, 2, 3]);
        }
        function test_guestQueueIsNotShared() {
            const t = make(false); t.playback.play(root.tracks, 0); wait(50); compare(t.room.synced.length, 0);
        }
        function test_roomTracksBecomeTheQueue() {
            const t = make(true); t.playback.play([root.tracks[1]], 0); tryVerify(() => t.room.synced.length === 1, 1000);
            t.room.tracks = root.tracks; compare(t.playback.queue.map(x => x.id), [1, 2, 3]); compare(t.playback.current.id, 2);
            wait(50); compare(t.room.synced.length, 1);
        }
        function test_remoteGotoPlaysTheTrack() {
            const t = make(false); t.room.tracks = root.tracks; t.room.commandReceived("goto", 3, 42000, true);
            compare(t.playback.current.id, 3); compare(t.engine.position, 42); verify(t.engine.playing); compare(t.room.applyingLog, [true, false]);
        }
        function test_guestWaitsForHostAtEndOfTrack() {
            const t = make(false); t.playback.play(root.tracks, 0); t.engine.seek(199);
            tryCompare(t.engine, "playing", false, 2000); compare(t.playback.current.id, 1); compare(t.engine.position, 200);
            t.room.commandReceived("goto", 2, 3000, true);
            compare(t.playback.current.id, 2); compare(t.engine.position, 3); verify(t.engine.playing);
        }
        function test_hostStillAdvancesAtEndOfTrack() {
            const t = make(true); t.playback.play(root.tracks, 0); t.engine.finished();
            compare(t.playback.current.id, 2); verify(t.engine.playing);
        }
        function test_guestCanStillSkipManually() {
            const t = make(false); t.playback.play(root.tracks, 0); t.playback.next();
            compare(t.playback.current.id, 2); verify(t.engine.playing);
        }
        function test_remoteGotoUsesExactPosition() {
            const t = make(false); t.playback.play(root.tracks, 1); t.room.commandReceived("goto", 1, 1500, true);
            compare(t.playback.current.id, 1); compare(t.engine.position, 1.5); verify(t.engine.playing);
        }
        function test_unavailableRemoteTargetDoesNotSeekOrResumeOldTrack() {
            const t = make(false); t.playback.play(root.tracks, 0); t.engine.seek(10); t.room.commandReceived("goto", 4, 42000, true);
            compare(t.playback.current.id, 1); compare(t.engine.position, 10); verify(!t.engine.playing);
        }
        function test_remoteProgressSeeksWithoutChangingPlaybackState_data() { return [{ tag: "playing", playing: true }, { tag: "paused", playing: false }]; }
        function test_remoteProgressSeeksWithoutChangingPlaybackState(data) {
            const t = make(false); t.playback.play(root.tracks, 0); t.engine.playing = data.playing; t.engine.seek(10);
            t.room.commandReceived("progress", 1, 11000, !data.playing);
            compare(t.engine.position, 11); compare(t.engine.playing, data.playing); compare(t.room.applyingLog, [true, false]);
        }
        function test_remoteProgressForPreviousTrackIsIgnored() {
            const t = make(false); t.playback.play(root.tracks, 1); t.engine.seek(10); t.room.commandReceived("progress", 1, 42000, true);
            compare(t.playback.current.id, 2); compare(t.engine.position, 10); compare(t.room.applyingLog, []);
        }
        function test_remotePauseStopsWithoutJumping() {
            const t = make(false); t.room.tracks = root.tracks; t.playback.play(root.tracks, 0); t.engine.seek(10);
            t.room.commandReceived("pause", 1, 11000, false); verify(!t.engine.playing); compare(t.engine.position, 10);
        }
    }
}
