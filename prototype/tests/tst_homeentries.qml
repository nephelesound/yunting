import QtQuick
import QtTest
import ".."

Item {
    id: root
    Component { id: snapshotComponent; Snapshot {} }
    TestCase {
        name: "HomeEntries"
        function initTestCase() { Source.snapshot = snapshotComponent.createObject(root, { fixture: "worst" }); }
        function cleanupTestCase() { Source.snapshot.fixture = ""; }
        function image(url) { return (url || "").split("?")[0]; }
        function test_tileAndPageShowTheSameCover() {
            const listed = ["daily", "radar", "similar", "liked"], entries = Source.homeEntries(true).filter(e => listed.indexOf(e.key) >= 0 && e.cover);
            verify(entries.length >= 3);
            for (const entry of entries) compare(image(Source.list(entry.key).cover), image(entry.cover), entry.key);
        }
        function test_heartCoverSkipsTheSeed() {
            const heart = Source.homeEntries(true).find(e => e.key === "heart");
            verify(image(heart.cover) !== image(Source.pe.heart.seed.cover));
        }
    }
}
