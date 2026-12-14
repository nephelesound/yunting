import QtQuick
import QtTest
import ".."

Item {
    id: root
    width: 1400; height: 900
    Component { id: snapshotComponent; Snapshot {} }

    TestCase {
        name: "Charts"; when: windowShown
        function initTestCase() { Source.snapshot = snapshotComponent.createObject(root, { fixture: "worst" }); }
        function cleanupTestCase() { Source.snapshot.fixture = ""; }
        function test_bandHoldsEveryChart_data() { return [{ tag: "wide", width: 1400, height: 900 }, { tag: "narrow", width: 700, height: 900 }, { tag: "short", width: 700, height: 500 }]; }
        function test_bandHoldsEveryChart(data) {
            const page = createTemporaryObject(Qt.createComponent("../ChartsPage.qml"), root, { width: data.width, height: data.height });
            verify(page.official.length > 4 && page.others.length > 8);
            const band = findChild(page, "chartsBand"), hot = findChild(page, "hotBand"); waitForRendering(page);
            for (let i = 0; i < band.children.length; ++i) {
                const column = band.children[i];
                verify(column.implicitHeight <= page.headerHeight + page.bandHeight);
                verify(page.scroller.contentHeight >= band.y + column.implicitHeight);
                if (hot.visible) verify(hot.y >= band.y + column.implicitHeight);
            }
        }
    }
}
