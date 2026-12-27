import QtQuick
import QtTest
import ".."
import "../Data.js" as Data

Item {
    id: root
    width: 1280; height: 800
    function song(id) { return { id, name: "歌" + id, artist: "A", album: "", dur: 200, fee: 0, cover: "" }; }

    Component {
        id: storeComponent
        QtObject {
            property var data: Data
            property var personal: ({ account: { id: 1, name: "测试", vip: false, avatar: "" }, playlists: [],
                                      liked: { id: 100, count: 3, tracks: [root.song(1), root.song(2), root.song(3)] }, likedIds: [1, 2, 3] })
            property bool online: true; property bool sessionExpired: false; property var requested: []
            function request(key) { requested = requested.concat([key]); }
            function refresh() {}
            function answerHeart(seed, ids) { data = Object.assign({}, data, { heartFrom: { seed, tracks: ids.map(root.song) } }); }
            function setHomeHeart(seed, ids) { personal = Object.assign({}, personal, { heart: { seed: root.song(seed), tracks: ids.map(root.song) } }); }
        }
    }

    TestCase {
        name: "HeartMode"; when: windowShown
        function makeWindow(store) {
            const win = createTemporaryObject(Qt.createComponent("../main.qml"), root, { backend: null, width: 1280, height: 800, visible: true });
            verify(win !== null); Source.live = store; return win;
        }
        function cleanup() { Source.live = null; }
        function ids(tracks) { return tracks.map(t => t.id); }
        function heartRequests(store) { return store.requested.filter(k => k.startsWith("heart:")); }

        function test_likedListStepsIntoHeartModeAndBack() {
            const store = createTemporaryObject(storeComponent, root), win = makeWindow(store), mode = findChild(win.footer, "playMode");
            verify(mode !== null); win.open("list", "liked");
            tryVerify(() => win.pageStack.currentItem !== null && win.pageStack.currentItem.listKey === "liked");
            compare(ids(win.pageStack.currentItem.shownTracks), [1, 2, 3]);
            win.pageStack.currentItem.activated(1); compare(win.currentTrack.id, 2);
            compare(mode.text, "列表循环"); mouseClick(mode); mouseClick(mode); compare(mode.text, "随机播放"); compare(heartRequests(store), []);
            mouseClick(mode); tryVerify(() => heartRequests(store).join() === "heart:from:2");
            compare(mode.text, "列表循环"); compare(ids(win.queue).slice(0, 3), [1, 2, 3]);
            store.answerHeart(2, [20, 2, 21]); tryCompare(mode, "text", "心动模式");
            compare(ids(win.queue), [2, 20, 21]); compare(win.currentTrack.id, 2);
            store.setHomeHeart(1, [10, 11]); compare(ids(win.queue), [2, 20, 21]);
            win.footer.nextRequested(); compare(win.currentTrack.id, 20);
            tryVerify(() => heartRequests(store).includes("heart:from:20"));
            store.answerHeart(20, [22, 21]); tryVerify(() => ids(win.queue).join() === "2,20,21,22");
            mouseClick(mode); compare(mode.text, "列表循环"); compare(ids(win.queue).slice(0, 4), [20, 1, 2, 3]); compare(win.currentTrack.id, 20);
        }
        function test_laterModeClickWinsOverPendingHeart() {
            const store = createTemporaryObject(storeComponent, root), win = makeWindow(store), mode = findChild(win.footer, "playMode");
            win.open("list", "liked"); tryVerify(() => win.pageStack.currentItem !== null && win.pageStack.currentItem.listKey === "liked");
            win.pageStack.currentItem.activated(0); mouseClick(mode); mouseClick(mode); mouseClick(mode);
            tryVerify(() => heartRequests(store).join() === "heart:from:1");
            mouseClick(mode); compare(mode.text, "单曲循环"); store.answerHeart(1, [10, 1, 11]); wait(50);
            compare(mode.text, "单曲循环"); compare(ids(win.queue).slice(0, 3), [1, 2, 3]);
        }
        function test_otherListsCycleThreeModes() {
            const store = createTemporaryObject(storeComponent, root), win = makeWindow(store), mode = findChild(win.footer, "playMode");
            win.play([root.song(5), root.song(6)], 0); mouseClick(mode); mouseClick(mode); mouseClick(mode);
            compare(mode.text, "列表循环"); compare(heartRequests(store), []);
        }
        function test_modeIconsAreDistinct() {
            const store = createTemporaryObject(storeComponent, root), win = makeWindow(store), mode = findChild(win.footer, "playMode");
            win.play([root.song(5), root.song(6)], 0);
            tryVerify(() => mode.text === "列表循环" && mode.icon.name === "" && String(mode.icon.source) !== "");
            const sources = [];
            for (let i = 0; i < 3; ++i) {
                compare(mode.icon.name, "");
                sources.push(String(mode.icon.source));
                mouseClick(mode);
            }
            compare(mode.text, "列表循环");
            verify(sources[0] !== sources[1] && sources[1] !== sources[2] && sources[0] !== sources[2]);
        }
    }
}
