import QtQuick
import QtTest
import ".."

Item {
    id: root
    width: 1000; height: 700
    Component { id: searchComponent; SearchPage { width: root.width; height: root.height } }

    function searchField(item) {
        if (item.rightActions !== undefined && item.placeholderText !== undefined) return item;
        for (const kid of item.children || []) { const found = searchField(kid); if (found) return found; }
        return null;
    }

    TestCase {
        name: "SearchClear"; when: windowShown
        property var saved: null
        function initTestCase() {
            saved = Source.snapshot;
            Source.snapshot = Qt.createComponent("../Snapshot.qml").createObject(root);
            Source.snapshot.data.defaultSearch = { showKeyword: "推荐热搜", realKeyword: "推荐热搜" };
        }
        function cleanupTestCase() { Source.snapshot = saved; }

        function test_clearKeepsTheFieldEmpty() {
            const page = createTemporaryObject(searchComponent, root, { query: "晴天" }); verify(page);
            const field = searchField(page); verify(field); compare(field.text, "晴天");
            const clear = field.rightActions[0]; verify(clear && clear.visible); clear.trigger();
            compare(field.text, ""); compare(page.query, "");
        }
        function test_enterOnEmptySearchesTheSuggestion() {
            const page = createTemporaryObject(searchComponent, root, { query: "" }); verify(page);
            const field = searchField(page); verify(field);
            field.forceActiveFocus(); field.accepted(); compare(field.text, "推荐热搜"); compare(page.query, "推荐热搜");
        }
    }
}
