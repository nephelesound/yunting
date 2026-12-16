import QtQuick
import QtTest
import ".."

Item {
    id: root
    Component { id: snapshotComponent; Snapshot { fixture: "worst" } }
    Component {
        id: storeComponent
        QtObject {
            property var data; property var personal; property bool online: true; property bool sessionExpired: false
            property var requested: []; property bool failRequests: true
            function request(key) { requested = requested.concat([key]); if (failRequests) Qt.callLater(() => Source.markRequestFailed(key, "服务器拒绝")); }
            function refresh() {}
        }
    }
    Component { id: readerComponent; Item { property var artist: Source.artist(4242); property var user: Source.user(4343) } }
    Component { id: keyedReaderComponent; Item { property double artistId: 0; property var artist: Source.artist(artistId) } }
    Component {
        id: keyedStoreComponent
        QtObject {
            property var data: ({ artist: {} }); property var personal: ({}); property bool online: true; property bool sessionExpired: false
            property var requested: []; property bool scheduled: false
            function request(key) { requested = requested.concat([key]); if (scheduled) return; scheduled = true; Qt.callLater(deliver); }
            function deliver() {
                scheduled = false; const artist = Object.assign({}, data.artist);
                for (const key of requested) { const id = Number(key.slice(7)); if (id > 0) artist[String(id)] = { id, name: "A" + id, cover: "", alias: "", description: "", musicSize: 0, albumSize: 0, tracks: [], albums: [] }; }
                data = Object.assign({}, data, { artist });
            }
            function refresh() {}
        }
    }
    Component { id: commentsComponent; CommentsPane { width: 400; height: 400 } }
    Component { id: artistPageComponent; ArtistPage { width: 960; height: 650; artistId: 42 } }

    TestCase {
        name: "Requests"; when: windowShown
        property var store: null
        function init() {
            const snap = createTemporaryObject(snapshotComponent, root);
            store = createTemporaryObject(storeComponent, root, { data: Object.assign({}, snap.data, { artist: {}, user: {} }), personal: snap.personal });
            Source.live = store;
        }
        function cleanup() { Source.live = null; Source.failedAt = ({}); Source.requestFailures = ({}); }
        function count(key) { return store.requested.filter(k => k === key).length; }
        function countIn(s, key) { return s.requested.filter(k => k === key).length; }

        function test_twoArtistReadersDoNotReplaceEachOther() {
            const fake = createTemporaryObject(keyedStoreComponent, root);
            fake.data = Object.assign({}, store.data, { artist: {} }); fake.personal = store.personal; Source.live = fake;
            const first = createTemporaryObject(keyedReaderComponent, root, { artistId: 101 }), second = createTemporaryObject(keyedReaderComponent, root, { artistId: 202 });
            tryVerify(() => first.artist.name === "A101" && second.artist.name === "A202"); wait(300);
            compare(countIn(fake, "artist:101"), 1); compare(countIn(fake, "artist:202"), 1); compare(first.artist.id, 101); compare(second.artist.id, 202); Source.live = store;
        }
        function test_artistFollowWaitsForDetails() {
            const page = createTemporaryObject(artistPageComponent, root), button = findChild(page, "artistFollowButton"); verify(!button.enabled);
            store.data = Object.assign({}, store.data, { artist: { 42: { id: 42, name: "歌手", cover: "", description: "", tracks: [], albums: [], followed: true } } });
            verify(button.enabled); compare(button.text, "已关注");
        }
        function test_failedReadIsNotRequestedAgainByItsOwnBinding() {
            const reader = createTemporaryObject(readerComponent, root);
            tryVerify(() => Source.failure("artist:4242") !== "" && Source.failure("user:4343") !== "");
            const artists = count("artist:4242"), users = count("user:4343"); wait(300);
            compare(count("artist:4242"), artists); compare(count("user:4343"), users); verify(artists <= 2 && users <= 2 && reader.artist.failed);
        }
        function test_scrollingCommentsPrefetchesOnePageWhilePreviousRowsRemain() {
            store.failRequests = false;
            const songId = 4242, saved = Source.latestComments.song;
            store.data = Object.assign({}, store.data, { comments: { songId, total: 1000, items: [] } });
            const items = Array.from({ length: 40 }, (_, i) => ({ id: i + 1, user: "听众", time: i, content: "评论" + i }));
            try {
                Source.setLatest("song", { owner: songId, items, next: 40, pageSize: 20, total: 1000, loading: false, more: true });
                const pane = createTemporaryObject(commentsComponent, root, { thread: Source.commentThread("song", songId) });
                const key = "comments:" + songId + ":40";
                tryVerify(() => pane.contentHeight > 4 * pane.height);
                wait(30); compare(count(key), 0);
                pane.positionViewAtIndex(25, ListView.Beginning);
                tryVerify(() => pane.latest.loading);
                tryVerify(() => count(key) === 1);
                verify(pane.originY + pane.contentHeight - pane.contentY > 2 * pane.height, [pane.originY, pane.contentHeight, pane.contentY].join(", "));
                pane.positionViewAtEnd(); wait(50); compare(count(key), 1);
            } finally { Source.setLatest("song", saved); }
        }
        function test_openCommentsRestartAfterAccountSwitch() {
            const songId = Source.d.comments.songId, pane = createTemporaryObject(commentsComponent, root, { thread: Source.commentThread("song", songId) });
            tryVerify(() => pane.latest !== null); wait(100);
            const pages = count("comments:" + songId + ":0"); verify(pages >= 1); Source.failedAt = ({});
            Source.latestComments = ({ song: { owner: 0, items: [], total: 0, more: false, next: 0, loading: false }, playlist: { owner: 0, items: [], total: 0, more: false, next: 0, loading: false } });
            tryVerify(() => count("comments:" + songId + ":0") === pages + 1, 1000); wait(200); compare(count("comments:" + songId + ":0"), pages + 1);
        }
        function test_retryAsksOnceMore() {
            createTemporaryObject(readerComponent, root); tryVerify(() => Source.failure("artist:4242") !== ""); wait(50);
            const before = count("artist:4242"); Source.retryKey("artist:4242"); tryVerify(() => count("artist:4242") > before);
            wait(300); compare(count("artist:4242"), before + 1);
        }
        function test_leftListIsNotRequestedAgain() {
            store.failRequests = false;
            const window = Qt.createComponent("../main.qml").createObject(root, { backend: null, fixture: "worst" });
            Source.live = store; window.open("list", "playlist:777"); tryVerify(() => count("playlist:777") >= 1);
            window.open("user", "", { userId: 42 }); wait(100); const before = count("playlist:777");
            store.data = Object.assign({}, store.data); wait(100); compare(count("playlist:777"), before); window.close();
        }
        function test_linksOpenPagesAndPlaySongs() {
            store.failRequests = false;
            const window = Qt.createComponent("../main.qml").createObject(root, { backend: null, fixture: "worst" });
            Source.live = store; window.history = []; window.openLink("album", 5);
            compare(window.page, "list"); compare(window.listKey, "album:5");
            const queued = Source.hotChart.tracks.slice(0, 3); window.play(queued, 0);
            const linked = Object.assign({}, queued[1], { id: 99, name: "链接里的歌" });
            window.openLink("song", 99); tryVerify(() => count("song:99") === 1);
            store.data = Object.assign({}, store.data, { song: { "99": linked } });
            tryVerify(() => window.currentTrack !== null && window.currentTrack.id === 99);
            compare(window.queue.slice(0, 4).map(t => t.id), [queued[0].id, 99, queued[1].id, queued[2].id]); window.close();
        }
        function test_morePagesFollowTheCursor() {
            Source.morePeople("userFollows", { more: true, pending: false, userId: 5, next: 7, items: [{ id: 1 }, { id: 2 }] });
            store.data = Object.assign({}, store.data, { inbox: { more: true, next: 9, unread: 0, items: [{ key: "1" }] } });
            Source.moreInbox(); tryVerify(() => count("userFollows:5:7") === 1 && count("inbox:9") === 1);
        }
        function test_loadingMoreIgnoresTheCooldown() {
            Source.failedAt["artistSongs:9:2"] = Date.now(); Source.moreArtistSongs(9, [{ id: 1 }, { id: 2 }]);
            tryVerify(() => count("artistSongs:9:2") === 1, 1000);
        }
    }
}
