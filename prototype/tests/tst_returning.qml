import QtQuick
import QtTest
import ".."

Item {
    id: root
    width: 1280; height: 800
    Component { id: snapshotComponent; Snapshot {} }

    TestCase {
        name: "Returning"; when: windowShown
        function initTestCase() { Source.snapshot = snapshotComponent.createObject(root); }
        function makeWindow(fixture) {
            const c = Qt.createComponent("../main.qml"); verify(c.status === Component.Ready, c.errorString());
            const w = c.createObject(root, { backend: null, fixture: fixture || "", width: 1280, height: 800, visible: true });
            verify(w !== null); return w;
        }
        function frame(w) { return w.pageStack.currentItem as ScreenFrame; }
        function offset(f) { return f.contentY - f.originY; }

        function test_back_restores_the_scroll_position() {
            const window = makeWindow(); window.open("list", "hot"); const list = frame(window).scroller; verify(list !== null);
            tryVerify(() => list.contentHeight > list.height + 1500, 5000); list.contentY = list.originY + 1200;
            window.open("artist", "artist:1"); compare(window.page, "artist"); window.goBack(); compare(window.page, "list");
            tryVerify(() => frame(window).scroller !== null && Math.abs(offset(frame(window).scroller) - 1200) < 1, 5000);
            window.close();
        }
        function test_pivot_round_trip_keeps_the_search_query() {
            const window = makeWindow(); window.switchPivot("search"); frame(window).query = "晴天";
            window.switchPivot("home"); compare(window.page, "home");
            window.switchPivot("search"); compare(frame(window).query, "晴天"); window.close();
        }
        function test_daily_day_survives_a_round_trip() {
            const window = makeWindow("worst"); window.open("list", "daily");
            const days = findChild(frame(window), "dailyDays"); tryVerify(() => days.visible);
            const tab = days.children.find(c => c.text === "10月16日"); verify(tab !== undefined);
            mouseClick(tab); tryVerify(() => frame(window).list.tracks.length === 10);
            window.open("artist", "artist:1"); window.goBack();
            tryCompare(frame(window), "listKey", "dailyHistory:2026-10-16"); compare(frame(window).list.tracks.length, 10);
            window.close(); Source.snapshot.fixture = "";
        }
        function test_user_scroll_cancels_a_pending_restore() {
            const window = makeWindow(); window.open("list", "hot"); const f = frame(window);
            f.restoreView({ props: {}, y: 999999 }); verify(f.pendingY > 0);
            f.scroller.movementStarted(); compare(f.pendingY, -1); window.close();
        }
        function test_expired_session_banner_is_visible_and_opens_login() {
            const window = makeWindow();
            window.simulateExpired = true;
            const banner = findChild(frame(window), "sessionExpiredBanner");
            verify(banner !== null);
            tryVerify(() => banner.visible);
            banner.actions[0].triggered();
            const dialog = findChild(window, "loginDialog");
            verify(dialog !== null);
            tryVerify(() => dialog.opened);
            dialog.close();
            window.simulateExpired = false;
            window.close();
        }
    }
}
