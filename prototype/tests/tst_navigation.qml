import QtQuick
import QtTest
import ".."

Item {
    id: root
    width: 800; height: 600
    Component { id: snapshotComponent; Snapshot {} }

    TestCase {
        name: "Navigation"; when: windowShown
        function initTestCase() { Source.snapshot = snapshotComponent.createObject(root); }
        function makeWindow(extra) {
            const component = Qt.createComponent("../main.qml");
            verify(component.status === Component.Ready, component.errorString());
            const window = component.createObject(root, Object.assign({ backend: null }, extra || {}));
            verify(window !== null); return window;
        }
        function closeButton(dialog) {
            const stack = [dialog.header];
            while (stack.length > 0) {
                const item = stack.pop();
                if (item.icon && String(item.icon.name).indexOf("window-close") === 0) return item;
                for (let i = 0; i < item.children.length; i++) stack.push(item.children[i]);
            }
            return null;
        }

        function test_coverReturnsAfterInterruptedTransition() {
            const window = makeWindow({ fixture: "worst" });
            tryVerify(() => window.visible && window.footer.coverItem.width > 0);
            const track = Object.assign({}, window.currentTrack, { cover: Qt.resolvedUrl("../icons/heart-filled.svg").toString() });
            window.play([track], 0, "test");
            window.toggleNowPlaying();
            if (Tokens.motionBase > 0) verify(window.nowPlayingView().coverHidden);
            window.toggleNowPlaying();
            compare(window.page, "home");
            window.toggleNowPlaying();
            const page = window.nowPlayingView();
            tryCompare(page, "coverHidden", false);
            compare(page.coverItem.opacity, 1);
            window.toggleNowPlaying();
            window.toggleNowPlaying();
            const next = window.nowPlayingView();
            if (Tokens.motionBase > 0) verify(next.coverHidden);
            window.play([Object.assign({}, track, { id: 904 })], 0, "test");
            verify(!next.coverHidden);
            compare(next.coverItem.opacity, 1);
            window.close();
        }
        function test_fullscreenReturnsToTheSameLyricsPage() {
            const window = makeWindow({ fixture: "worst" });
            window.open("nowplaying");
            const page = window.pageStack.currentItem;
            tryCompare(page, "visible", true);
            window.setFullscreen(true); tryCompare(page, "visible", false);
            window.setFullscreen(false); tryCompare(page, "visible", true);
            compare(window.pageStack.currentItem, page);
            window.close();
        }
        function test_repeated_same_route_does_not_grow_history() {
            const window = makeWindow(); window.history = []; window.page = "user"; window.userId = 42;
            for (let i = 0; i < 3; i++) window.open("user", "", { userId: 42 });
            compare(window.history.length, 0); compare(window.page, "user"); compare(window.userId, 42); window.close();
        }
        function test_history_is_capped() {
            const window = makeWindow(); window.page = "list"; window.listKey = "route:0";
            for (let i = 1; i <= 100; i++) window.open("list", "route:" + i);
            compare(window.history.length, window.maxHistory); compare(window.listKey, "route:100"); window.close();
        }
        function test_pageOwnsRouteParams() {
            const window = makeWindow(); window.open("user", "", { userId: 42 });
            tryVerify(() => window.pageStack.currentItem !== null && window.page === "user");
            const page = window.pageStack.currentItem; compare(page.userId, 42);
            window.userId = 0; compare(page.userId, 42); window.close();
        }
        function test_switching_user_replaces_content_not_history_depth() {
            const window = makeWindow(); window.open("user", "", { userId: 42 }); window.history = [];
            window.open("user", "", { userId: 7 }); compare(window.userId, 7); compare(window.page, "user"); compare(window.history.length, 1);
            tryCompare(window.pageStack.currentItem, "userId", 7); window.goBack();
            tryCompare(window.pageStack.currentItem, "userId", 42); window.close();
        }
        function test_switching_artist_shows_the_new_artist() {
            const window = makeWindow(); window.open("artist", "artist:6452"); window.open("artist", "artist:3684");
            tryCompare(window.pageStack.currentItem, "artistId", 3684); window.goBack();
            tryCompare(window.pageStack.currentItem, "artistId", 6452); window.close();
        }
        function test_shareDialogCloses() {
            const window = makeWindow({ fixture: "worst" }); window.show();
            const dialog = findChild(window, "shareDialog"); verify(dialog !== null);
            window.shareTrack(Source.heartTracks[0]); tryVerify(() => dialog.opened);
            const close = closeButton(dialog); verify(close !== null && close.visible && close.enabled);
            mouseClick(close); tryVerify(() => !dialog.visible, 2000);
            window.shareTrack(Source.heartTracks[0]); tryVerify(() => dialog.opened);
            keyClick(Qt.Key_Escape); tryVerify(() => !dialog.visible, 2000);
            window.close(); Source.snapshot.fixture = "";
        }
        function test_tallDialogStaysInsideTheWindow() {
            const window = makeWindow({ fixture: "worst", height: 680 }); window.show();
            const tall = Qt.createQmlObject("import QtQuick; Item { implicitWidth: 100; implicitHeight: 2000 }", window);
            const dialog = Qt.createComponent("../AppDialog.qml").createObject(window, { title: "高", body: [tall] });
            dialog.open(); tryVerify(() => dialog.opened);
            verify(dialog.y >= 0 && dialog.y + dialog.height <= window.height);
            const close = closeButton(dialog); verify(close !== null && close.visible);
            verify(dialog.contentItem.contentHeight > dialog.contentItem.height);
            mouseClick(close); tryVerify(() => !dialog.visible, 2000); window.close(); Source.snapshot.fixture = "";
        }
        function test_heartEntryStartsTheStream() {
            const window = makeWindow({ fixture: "worst" }); verify(window.loggedIn);
            window.history = []; window.page = "home"; window.openEntry("heart");
            compare(window.page, "nowplaying"); compare(window.currentTrack.id, Source.heartTracks[0].id);
            window.close(); Source.snapshot.fixture = "";
        }
    }
}
