import QtQuick
import QtQuick.Window
import QtTest
import ".."

Item {
    id: root
    width: 900; height: 600
    Window {
        id: host; width: 900; height: 600; visible: true
        DesktopLyrics { id: lyrics; persist: false; visible: true; timeline: LyricTimeline { track: ({ id: 1, name: "晴天", artist: "周杰伦", dur: 269 }); playing: true; animate: lyrics.visible } }
    }

    TestCase {
        name: "DesktopLyrics"; when: windowShown
        function test_notTransientForTheMainWindow() { compare(lyrics.transientParent, null); }
        function test_lockSurvivesHiding() {
            lyrics.locked = true; lyrics.visible = false; wait(50); verify(lyrics.locked); lyrics.visible = true;
        }
        function test_fillMenuDotsUseTheirOwnColors() {
            const items = findChild(lyrics, "fillItems"); verify(items !== null);
            tryVerify(() => items.count === lyrics.fills.length, 1000);
            for (let i = 0; i < items.count; ++i) {
                const item = items.objectAt(i); verify(item !== null);
                const dot = item.contentItem.children[0]; verify(dot !== null && dot.radius > 0);
                verify(Qt.colorEqual(dot.color, lyrics.fills[i]));
            }
        }
    }
}
