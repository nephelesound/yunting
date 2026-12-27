import QtQuick
import QtTest
import ".."

Item {
    id: root; width: 1000; height: 700

    SignalSpy { id: albumSpy; target: Actions; signalName: "albumRequested" }
    Component { id: snapshotComponent; Snapshot {} }
    Component { id: factsComponent; Facts { width: 220 } }
    Component { id: nowPlayingComponent; NowPlayingPage { width: root.width; height: root.height; timeline: LyricTimeline {} } }

    TestCase {
        name: "FactsOverflow"; when: windowShown
        function initTestCase() { Source.snapshot = snapshotComponent.createObject(root, { fixture: "worst" }); }
        function cleanupTestCase() { Source.snapshot.fixture = ""; }

        function longAlbum() {
            return "TVアニメ「Re: ゼロから始める異世界生活」エンディングテーマ「STYX HELIX」歌：MYTH & ROID 読み：STYX HELIX＝ステュクス ヘリックス";
        }

        function test_longAlbumStaysInsideTheColumn() {
            const facts = createTemporaryObject(factsComponent, root, { items: [{ label: longAlbum(), albumId: 70 }] });
            const fact = findChild(facts, "fact");
            const slot = findChild(fact, "factLink");
            const link = findChild(slot, "factLinkText");
            tryVerify(() => fact.width > 0 && slot.width > 0 && link.width > 0);
            compare(fact.width, facts.width);
            verify(slot.width <= facts.width);
            verify(slot.overflowing);
            verify(link.implicitWidth > link.width);
            compare(link.elide, Text.ElideRight);
        }

        function test_shortFactsStillShareARow() {
            const facts = createTemporaryObject(factsComponent, root, { items: [{ value: "12", label: "关注" }, { value: "34", label: "粉丝" }, { value: "56", label: "歌单" }] });
            const rows = [];
            for (let i = 0; i < facts.children.length; ++i) if (facts.children[i].objectName === "fact") rows.push(facts.children[i]);
            compare(rows.length, 3);
            tryVerify(() => rows[0].width > 0 && rows[1].width > 0);
            compare(rows[1].y, rows[0].y);
            verify(rows[1].x > rows[0].x + rows[0].width - 1);
            verify(rows[2].width > 0);
        }

        function test_nowPlayingKeepsLongAlbumInsideTheCoverColumn() {
            const page = createTemporaryObject(nowPlayingComponent, root);
            page.timeline.track = { id: 1, name: "STYX HELIX", artist: "MYTH & ROID", artists: [{ id: 7, name: "MYTH & ROID" }], album: longAlbum(), albumId: 70, dur: 300, cover: "" };
            const facts = findChild(page, "facts");
            tryVerify(() => facts && facts.width > 0 && facts.children.length > 2);
            var checked = 0;
            for (let i = 0; i < facts.children.length; ++i) {
                const fact = facts.children[i];
                if (fact.objectName !== "fact") continue;
                ++checked;
                verify(fact.width <= facts.width + 0.5);
                const slot = findChild(fact, "factLink");
                if (slot && slot.visible) verify(slot.width <= facts.width + 0.5 && slot.mapToItem(facts, slot.width, 0).x <= facts.width + 0.5);
            }
            compare(checked, 2);
        }

        function test_hoveringLongAlbumScrollsAndStaysClickable() {
            const facts = createTemporaryObject(factsComponent, root, { items: [{ label: longAlbum(), albumId: 70 }] });
            const slot = findChild(facts, "factLink");
            const link = findChild(slot, "factLinkText");
            tryVerify(() => slot.width > 0 && slot.overflowing);
            compare(link.width, slot.width);
            mouseMove(slot, slot.width / 2, slot.height / 2);
            tryVerify(() => link.hovered, 1000);
            tryVerify(() => slot.marqueeActive && link.width > slot.width, 1000);
            tryVerify(() => link.x < -2, 2000);
            albumSpy.clear();
            mouseClick(slot, slot.width / 2, slot.height / 2);
            tryVerify(() => albumSpy.count === 1, 1000);
            compare(albumSpy.signalArguments[0][0], 70);
            mouseMove(root, root.width - 10, root.height - 10);
            tryVerify(() => !link.hovered, 1000);
            tryVerify(() => Math.abs(link.x) < 0.5 && !slot.marqueeActive && Math.abs(link.width - slot.width) < 0.5, 2000);
        }
    }
}
