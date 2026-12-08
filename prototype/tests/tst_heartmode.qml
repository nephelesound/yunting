// 放「我喜欢的音乐」时，播放条的播放模式按钮多一档心动模式（#22）：切进去这首不断、后面换成推荐，
// 切出来回到红心列表里这首的位置。替身 Store 记下请求，按真 Store 的写法整批换掉 heart。
// 短队列会被智能续播接上几首，所以只核对队列开头。
import QtQuick
import QtTest
import ".."
import "../Data.js" as Data

Item {
    id: root
    width: 1280
    height: 800

    function song(id) { return { id: id, name: "歌" + id, artist: "A", album: "", dur: 200, fee: 0, cover: "" }; }

    Component {
        id: storeComponent
        QtObject {
            property var data: Data
            property var personal: ({
                account: { id: 1, name: "测试", vip: false, avatar: "" },
                playlists: [],
                liked: { id: 100, count: 3, tracks: [root.song(1), root.song(2), root.song(3)] },
                likedIds: [1, 2, 3],
            })
            property bool online: true
            property bool sessionExpired: false
            property var requested: []
            function request(key) { requested = requested.concat([key]); }
            function refresh() {}
            function answerHeart(seed, ids) {
                data = Object.assign({}, data, { heartFrom: { seed: seed, tracks: ids.map(root.song) } });
            }
            function setHomeHeart(seed, ids) {
                personal = Object.assign({}, personal, { heart: { seed: root.song(seed), tracks: ids.map(root.song) } });
            }
        }
    }

    TestCase {
        name: "HeartMode"
        when: windowShown

        function makeWindow(store) {
            const win = createTemporaryObject(Qt.createComponent("../main.qml"), root,
                                              { backend: null, width: 1280, height: 800, visible: true });
            verify(win !== null);
            Source.live = store;   // main 启动时按 backend 设过一次 live
            return win;
        }
        function cleanup() { Source.live = null; }
        function ids(tracks) { return tracks.map(t => t.id); }
        function heartRequests(store) { return store.requested.filter(k => k.startsWith("heart:")); }

        function test_likedListStepsIntoHeartModeAndBack() {
            const store = createTemporaryObject(storeComponent, root);
            const win = makeWindow(store);
            const mode = findChild(win.footer, "playMode");
            verify(mode !== null);

            win.open("list", "liked");
            tryVerify(() => win.pageStack.currentItem !== null && win.pageStack.currentItem.listKey === "liked");
            compare(ids(win.pageStack.currentItem.shownTracks), [1, 2, 3]);
            win.pageStack.currentItem.activated(1);   // 在红心列表里点第二首
            compare(win.currentTrack.id, 2);

            // 列表循环 → 单曲 → 随机 → 心动：前几档只换模式，不发请求
            compare(mode.text, "列表循环");
            mouseClick(mode);
            mouseClick(mode);
            compare(mode.text, "随机播放");
            compare(heartRequests(store), []);
            // 点到心动：先回到列表循环（取不到推荐也不会卡在随机），推荐回来之前队列不动
            mouseClick(mode);
            tryVerify(() => heartRequests(store).join() === "heart:from:2");
            compare(mode.text, "列表循环");
            compare(ids(win.queue).slice(0, 3), [1, 2, 3]);

            store.answerHeart(2, [20, 2, 21]);
            tryCompare(mode, "text", "心动模式");
            compare(ids(win.queue), [2, 20, 21]);
            compare(win.currentTrack.id, 2, "正在放的这首不断");

            // 首页入口那条流换了（刷新、点了红心）：不接进这条心动队列
            store.setHomeHeart(1, [10, 11]);
            compare(ids(win.queue), [2, 20, 21]);

            // 快放完时从正在放的这首续取，接在队尾
            win.footer.nextRequested();
            compare(win.currentTrack.id, 20);
            tryVerify(() => heartRequests(store).includes("heart:from:20"));
            store.answerHeart(20, [22, 21]);
            tryVerify(() => ids(win.queue).join() === "2,20,21,22");

            // 推荐里的这首不在红心里：切出来时它排在红心列表前面，按列表循环继续
            mouseClick(mode);
            compare(mode.text, "列表循环");
            compare(ids(win.queue).slice(0, 4), [20, 1, 2, 3]);
            compare(win.currentTrack.id, 20);
        }

        // 推荐还没回来又点了模式：以后点的为准，晚到的推荐不再把队列换掉
        function test_laterModeClickWinsOverPendingHeart() {
            const store = createTemporaryObject(storeComponent, root);
            const win = makeWindow(store);
            const mode = findChild(win.footer, "playMode");
            win.open("list", "liked");
            tryVerify(() => win.pageStack.currentItem !== null && win.pageStack.currentItem.listKey === "liked");
            win.pageStack.currentItem.activated(0);
            mouseClick(mode);
            mouseClick(mode);
            mouseClick(mode);   // 随机 → 心动（在路上）
            tryVerify(() => heartRequests(store).join() === "heart:from:1");
            mouseClick(mode);   // 列表循环 → 单曲
            compare(mode.text, "单曲循环");
            store.answerHeart(1, [10, 1, 11]);
            wait(50);
            compare(mode.text, "单曲循环");
            compare(ids(win.queue).slice(0, 3), [1, 2, 3]);
        }

        // 别的列表里放的歌没有心动这一档：随机之后回到列表循环
        function test_otherListsCycleThreeModes() {
            const store = createTemporaryObject(storeComponent, root);
            const win = makeWindow(store);
            const mode = findChild(win.footer, "playMode");
            win.play([root.song(5), root.song(6)], 0);
            mouseClick(mode);
            mouseClick(mode);
            mouseClick(mode);
            compare(mode.text, "列表循环");
            compare(heartRequests(store), []);
        }
    }
}
