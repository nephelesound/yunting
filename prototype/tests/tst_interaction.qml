import QtQuick
import QtQuick.Controls
import QtTest
import ".."
import "../Format.js" as Format

Item {
    id: root; width: 1000; height: 700
    readonly property var track: ({ id: 900001, name: "晴天", artist: "周杰伦 / 费玉清", artistId: 7, artists: [{ id: 7, name: "周杰伦" }, { id: 8, name: "费玉清" }], album: "叶惠美", albumId: 70, dur: 269, fee: 0, cover: "" })

    Component { id: linkComponent; LinkText { font.pixelSize: Tokens.textSm } }
    Component { id: tileComponent; TrackTile { width: 900 } }
    Component { id: timelineComponent; LyricTimeline {} }
    Component { id: nowPlayingComponent; NowPlayingPage { width: root.width; height: root.height; timeline: LyricTimeline {} } }
    Component { id: inboxComponent; InboxPage { width: root.width; height: root.height } }
    Component { id: listenPopupComponent; ListenPopup { active: true } }
    Component { id: spyComponent; SignalSpy {} }
    Component { id: queueComponent; QueuePanel {} }
    Component { id: gridComponent; TileGrid { width: 640; height: 500 } }
    Component { id: roomComponent; SimListenTogether {} }
    Component { id: barComponent; PlayerBar { width: root.width } }
    Component { id: listPageComponent; PlaylistPage { width: root.width; height: root.height } }
    Component { id: lyricsComponent; DesktopLyrics { id: desktop; timeline: LyricTimeline { animate: desktop.visible } } }
    Component { id: trackMenuComponent; TrackMenu {} }
    Component { id: shareTargetsComponent; ShareTargets {} }
    Component { id: commentRowComponent; CommentRow { width: 600 } }
    Component { id: commentsComponent; CommentsPane { width: 600; height: 500 } }
    Component {
        id: locateComponent
        ListView { id: longList; width: 400; height: 300; model: 200; delegate: Text { required property int index; width: 400; height: 30; text: "第 " + index + " 行" } LocateCurrent { objectName: "locate"; parent: longList; view: longList; index: 150 } }
    }
    Component {
        id: pagedComponent
        ListView { id: paged; property var items: []; width: 300; height: 200; model: pagedFeed.model; GrowingModel { id: pagedFeed; values: paged.items } delegate: Text { required property int index; width: 300; height: 20; text: (paged.items[index] || { name: "" }).name } }
    }

    Component {
        id: scrollComponent
        Flickable {
            id: view
            width: 300; height: 200; contentHeight: 1600; topMargin: 10; bottomMargin: 20
            property var paging: null
            property int requests: 0
            WheelScroll { flickable: view; verticalStepSize: 60 }
            PageAhead { view: view; paging: view.paging; onRequested: view.requests++ }
        }
    }

    QtObject {
        id: fakeLayerShell; property var margins: null; property int anchors: 0; property bool relativeDrag: false; signal relativeMotion(real dx, real dy)
        function makeOverlay(w, a, m, k, s) {}
        function placeOverlay(w, a, l, t, r, b) { fakeLayerShell.anchors = a; fakeLayerShell.margins = [l, t, r, b]; }
        function beginRelativeDrag() { fakeLayerShell.relativeDrag = true; return true; }
        function endRelativeDrag() { fakeLayerShell.relativeDrag = false; }
    }
    TextEdit { id: pasteTarget; visible: false }
    SignalSpy { id: artistSpy; target: Actions; signalName: "artistRequested" }
    SignalSpy { id: likeSpy; target: Actions; signalName: "likeToggleRequested" }

    TestCase {
        name: "Interaction"; when: windowShown
        function initTestCase() { Source.snapshot = Qt.createComponent("../Snapshot.qml").createObject(root); }
        function init() { artistSpy.clear(); likeSpy.clear(); }

        function spy(target, signalName) { return createTemporaryObject(spyComponent, root, { target, signalName }); }
        function withSnapshot(patchData, patchPersonal, fn) {
            const saved = Source.snapshot;
            Source.snapshot = { data: patchData ? Object.assign({}, saved.data, patchData) : saved.data, personal: patchPersonal ? Object.assign({}, saved.personal, patchPersonal) : saved.personal };
            try { fn(); } finally { Source.snapshot = saved; }
        }
        function scrollUntilMoved(view, item, maxSteps, stepY, stopFn) {
            for (let i = 1; i <= maxSteps; ++i) { view.contentY += stepY; view.forceLayout(); if (stopFn(i)) break; }
        }
        function nowPlaying(props) {
            const page = createTemporaryObject(nowPlayingComponent, root);
            Object.assign(page.timeline, props);
            return page;
        }
        function lyricsPage() {
            const page = nowPlaying({ track: { id: Number(Object.keys(Source.d.lyrics)[0]), name: "歌", artist: "歌手", cover: "", dur: 300 }, elapsed: 0 });
            const view = findChild(page, "lyrics"); tryVerify(() => view.count > 3 && view.height > 0); wait(50); return { page, view };
        }
        function listenPanel(state, host) {
            const room = createTemporaryObject(roomComponent, root, { state, host }), panel = createTemporaryObject(queueComponent, root, { room, queue: [], currentIndex: -1 });
            panel.listenEndRequested.connect(room.leaveRoom); panel.open();
            const end = findChild(panel, "listenEnd"); tryVerify(() => end.visible && end.width > 0); return { room, panel, end };
        }
        function desktopLyrics(props) {
            const track = { id: Number(Object.keys(Source.d.lyrics)[0]), name: "歌", artist: "歌手", cover: "", dur: 300 };
            const w = createTemporaryObject(lyricsComponent, root, { layerShell: fakeLayerShell });
            Object.assign(w.timeline, { track }, props);
            tryVerify(() => w.timeline.lines.length > 3); return w;
        }

        function test_linkTextHoversAndOpensThePartUnderThePointer() {
            const link = createTemporaryObject(linkComponent, root, { parts: Format.artistLinks(root.track) });
            mouseMove(link, link.width - 2, link.height / 2); compare(link.hoveredPart, 1); verify(link.text.indexOf("<u>") > 0);
            mouseClick(link, link.width - 2, link.height / 2); compare(artistSpy.count, 1); compare(artistSpy.signalArguments[0][0], 8);
        }
        function test_partWithoutIdIsPlainText() {
            const link = createTemporaryObject(linkComponent, root, { parts: [{ text: "群星", artistId: 0 }] });
            mouseMove(link, 2, link.height / 2); compare(link.hoveredPart, -1); compare(link.text.indexOf("<u>"), -1);
            mouseClick(link, 2, link.height / 2); compare(artistSpy.count, 0);
        }
        function test_artistLinkInARowDoesNotPlayTheRow() {
            const tile = createTemporaryObject(tileComponent, root, { index: 0, modelData: root.track }), played = spy(tile, "activated"), artist = findChild(tile, "artistLinks");
            mouseClick(artist, 2, artist.height / 2); compare(artistSpy.count, 1); compare(artistSpy.signalArguments[0][0], 7); compare(played.count, 0);
            mouseMove(artist, 2, artist.height / 2); verify(tile.hovered);
            wait(Qt.styleHints.mouseDoubleClickInterval + 50); mouseClick(artist, artist.width - 2, artist.height / 2); compare(played.count, 1);
        }
        function test_likeColumnAppearsOnHoverAndToggles() {
            const tile = createTemporaryObject(tileComponent, root, { index: 0, modelData: root.track }), like = findChild(tile, "likeButton");
            verify(!like.visible); mouseMove(tile, tile.width / 2, tile.height / 2); tryVerify(() => like.visible);
            mouseClick(like); compare(likeSpy.count, 1); compare(likeSpy.signalArguments[0][0].id, root.track.id);
        }
        function test_queueChangesKeepOtherRows() {
            const song = (id, name) => ({ id, name, artist: "歌手", album: "", dur: 200, fee: 0, cover: "" });
            const a = song(1, "A"), b = song(2, "B"), c = song(3, "C"), d = song(4, "D"), x = song(5, "X");
            const panel = createTemporaryObject(queueComponent, root, { queue: [a, b, c, d], currentIndex: 0 });
            panel.open(); const list = findChild(panel, "queueList"); tryVerify(() => list.count === 3 && list.itemAtIndex(2) !== null);
            const names = () => Array.from({ length: list.count }, (_, i) => { const it = list.itemAtIndex(i); return it ? it.track.name : "?"; }).join("");
            compare(names(), "BCD"); const rowB = list.itemAtIndex(0), rowD = list.itemAtIndex(2);
            panel.queue = [a, b, d]; compare(list.count, 2); tryVerify(() => names() === "BD"); verify(list.itemAtIndex(0) === rowB && list.itemAtIndex(1) === rowD);
            panel.queue = [a, b, x, d]; tryVerify(() => names() === "BXD"); verify(list.itemAtIndex(0) === rowB && list.itemAtIndex(2) === rowD);
            panel.currentIndex = 1; tryVerify(() => names() === "XD"); verify(list.itemAtIndex(1) === rowD);
            panel.currentIndex = 0; tryVerify(() => names() === "BXD"); verify(list.itemAtIndex(2) === rowD);
            panel.currentIndex = 3; tryCompare(list, "count", 0);
            panel.currentIndex = 0; tryVerify(() => names() === "BXD");
        }
        function test_queueScrollAndReopenAfterSkipping() {
            const tracks = Array.from({ length: 100 }, (_, i) => Object.assign({}, root.track, { id: i + 1 }));
            const panel = createTemporaryObject(queueComponent, root, { queue: tracks, currentIndex: 0 }), list = findChild(panel, "queueList");
            panel.open(); tryVerify(() => panel.opened && list.itemAtIndex(0) !== null); tryCompare(list.itemAtIndex(0), "opacity", 1);
            const first = list.itemAtIndex(0); first.focusTile();
            scrollUntilMoved(list, first, 60, Tokens.trackRow + list.spacing, () => !first || first.index > 0);
            verify(first && first.index > 0); compare(first.track.id, tracks[first.index + 1].id); compare(first.opacity, 1);
            list.positionViewAtBeginning(); panel.close(); tryCompare(panel, "visible", false);
            panel.currentIndex = 23; panel.queue = tracks.slice(0, 70); panel.open();
            tryCompare(list, "count", 46); tryVerify(() => panel.opened && list.itemAtIndex(0) !== null); compare(list.itemAtIndex(0).track.id, tracks[24].id);
            const moved = spy(panel, "moveRequested"); list.itemAtIndex(0).focusTile();
            keyClick(Qt.Key_Down, Qt.AltModifier); compare(moved.count, 1); compare(Array.from(moved.signalArguments[0]), [24, 25]);
        }
        function test_scrubbingSeeksOnceOnRelease() {
            const bar = createTemporaryObject(barComponent, root, { track: root.track, elapsed: 10 });
            const seeks = spy(bar, "seekRequested"), area = findChild(bar, "progressArea"), y = area.height / 2;
            mousePress(area, area.width * 0.2, y); mouseMove(area, area.width * 0.4, y); mouseMove(area, area.width * 0.6, y);
            compare(seeks.count, 0); fuzzyCompare(bar.shownElapsed, root.track.dur * 0.6, 1);
            mouseRelease(area, area.width * 0.6, y); compare(seeks.count, 1); fuzzyCompare(seeks.signalArguments[0][0], root.track.dur * 0.6, 1); compare(bar.shownElapsed, 10);
        }
        function test_hostEndAsksInPlaceWhileFriendIsThere() {
            const p = listenPanel("together", true), slot = findChild(p.panel, "listenHintSlot"), height = slot.height;
            mouseClick(p.end); verify(p.room.inRoom && slot.height === height);
            const cancel = findChild(p.panel, "listenEndCancel"); tryVerify(() => cancel.visible && cancel.opacity === 1); mouseClick(cancel);
            verify(!p.panel.confirmingEnd && p.room.inRoom); tryVerify(() => p.end.enabled && p.end.opacity === 1); mouseClick(p.end);
            const confirm = findChild(p.panel, "listenEndConfirm"); tryVerify(() => confirm.visible && confirm.opacity === 1); mouseClick(confirm); verify(!p.room.inRoom);
        }
        function test_closingTheQueueCancelsTheEndQuestion() {
            const p = listenPanel("together", true); mouseClick(p.end); verify(p.panel.confirmingEnd);
            p.panel.close(); tryVerify(() => !p.panel.confirmingEnd); verify(p.room.inRoom);
        }
        function test_endWithoutFriendOrAsGuestLeavesAtOnce() {
            const waiting = listenPanel("waiting", true); mouseClick(waiting.end); verify(!waiting.room.inRoom);
            const guest = listenPanel("together", false); mouseClick(guest.end); verify(!guest.room.inRoom);
        }
        function test_desktopLyricsFillFollowsTheLine() {
            const probe = desktopLyrics({}), w = desktopLyrics({ elapsed: (probe.timeline.lines[2].t + probe.timeline.lines[3].t) / 2, playing: false });
            compare(w.timeline.index, 2); fuzzyCompare(w.timeline.fill, 0.5, 0.01);
        }
        function test_desktopLyricsFillMovesBetweenEngineUpdates() {
            const probe = desktopLyrics({}), w = desktopLyrics({ elapsed: probe.timeline.lines[2].t, playing: false });
            w.visible = true; const before = w.timeline.fill; w.timeline.playing = true; tryVerify(() => w.timeline.fill > before + 0.01, 2000); w.timeline.playing = false; fuzzyCompare(w.timeline.clock, w.timeline.elapsed, 0.001);
        }
        function test_desktopLyricsPlacementStaysOnScreen() {
            const w = desktopLyrics({}); w.placeDefault(); fuzzyCompare(w.left, (w.screenWidth - w.width) / 2, 1);
            w.place(-5000, 99999); compare(w.left, 0); compare(w.bottomGap, w.screenHeight - w.height); compare(fakeLayerShell.margins, [0, 0, 0, w.screenHeight - w.height]);
        }
        function test_desktopLyricsDragFollowsRelativeMotion() {
            const w = desktopLyrics({}); w.visible = true; verify(w.maxLeft >= 16 && w.maxBottomGap >= 214);
            w.place(0, 200); const size = Qt.size(w.width, w.height); verify(w.beginDrag(Qt.point(6, -4)) && fakeLayerShell.relativeDrag);
            compare(fakeLayerShell.margins, [6, 0, 0, 204]); for (let i = 0; i < 40; ++i) fakeLayerShell.relativeMotion(0.25, -0.25); compare(fakeLayerShell.margins, [16, 0, 0, 214]);
            fakeLayerShell.relativeMotion(-99999, 0); fakeLayerShell.relativeMotion(3, 0);
            compare(w.left, 3); compare(Qt.size(w.width, w.height), size); compare(fakeLayerShell.anchors, 2 | 4);
            w.endDrag(); verify(!fakeLayerShell.relativeDrag); fakeLayerShell.relativeMotion(50, 0); compare(w.left, 3);
        }
        function test_pagingKeepsScrollPosition() {
            const page = n => Array.from({ length: n }, (_, i) => ({ id: i + 1, name: "第 " + (i + 1) + " 条" }));
            const view = createTemporaryObject(pagedComponent, root, { items: page(30) }); compare(view.count, 30);
            view.positionViewAtEnd(); const bottom = view.contentY; verify(bottom > 0); const firstRow = view.itemAtIndex(29);
            view.items = page(60); verify(view.count === 60 && view.contentY === bottom && view.itemAtIndex(29) === firstRow);
            view.items = page(60); verify(view.contentY === bottom && view.itemAtIndex(29) === firstRow);
            view.items = [{ id: 999, name: "另一首歌的评论" }]; compare(view.count, 1);
            tryVerify(() => view.itemAtIndex(0) !== null && view.itemAtIndex(0).text === "另一首歌的评论");
        }
        function test_navigationReturnsWhereItCameFrom() {
            const win = createTemporaryObject(Qt.createComponent("../main.qml"), root, { visible: false }); verify(win !== null);
            win.open("user", "", { userId: 11 }); win.open("user", "", { userId: 22 }); compare(win.history.length, 2); verify(win.parentName.length > 0);
            win.open("user", "", { userId: 22 }); compare(win.history.length, 2);
            win.goBack(); verify(win.page === "user" && win.userId === 11); win.goBack(); compare(win.page, "home");
            win.open("mv", "", { mvId: 5 }); win.history = []; win.goBack(); compare(win.page, "home");
        }
        function test_backToNowPlayingNamesTheCurrentSong() {
            const win = createTemporaryObject(Qt.createComponent("../main.qml"), root, { visible: false });
            const tracks = [{ id: 1, name: "第一首", artist: "歌手", cover: "", dur: 100 }, { id: 2, name: "第二首", artist: "歌手", cover: "", dur: 100 }];
            win.play(tracks, 0); win.open("nowplaying"); win.open("user", "", { userId: 11 }); compare(win.parentName, "第一首");
            win.play(tracks, 1); compare(win.parentName, "第二首"); win.goBack(); compare(win.page, "nowplaying");
        }
        function test_lineFillFollowsWords() {
            const line = { t: 1, text: "abcd", words: [{ t: 1, d: 1, text: "ab" }, { t: 2, d: 2, text: "cd" }] };
            const fill = createTemporaryObject(timelineComponent, root).lineProgress(line, null, 0);
            compare(fill(0.5), 0); fuzzyCompare(fill(1.5), 0.25, 0.001);
            fuzzyCompare(fill(3), 0.75, 0.001); compare(fill(9), 1); compare(fill(2), 0.5);
            fuzzyCompare(createTemporaryObject(timelineComponent, root).lineProgress({ t: 10, text: "x" }, { t: 20 }, 0)(15), 0.5, 0.001);
        }
        function test_lyricGapsAndOverlappingWords() {
            const fill = createTemporaryObject(timelineComponent, root).lineProgress({ words: [
                { t: 1, d: 2, text: "ab" }, { t: 2, d: 0.5, text: "c" }, { t: 5, d: 0, text: "d" }
            ] }, null, 0);
            compare(fill(2.5), 0.375); compare(fill(3), 0.75); compare(fill(4.9), 0.75);
            compare(fill(5), 1); compare(fill(1), 0);
        }
        function test_peoplePrivacyIsInlineState() {
            Source.markRequestRestricted("userFolloweds:4242", "用户隐私无权限查看");
            const people = Source.people("userFolloweds", 4242);
            verify(people.restricted === true && !people.pending && !people.failed); compare(people.restrictedMessage, "用户隐私无权限查看");
        }
        function test_profileUpdateKeepsPlaylistScrollPosition() {
            const cards = Array.from({ length: 100 }, (_, i) => ({ id: i + 1, name: "歌单" + i, cover: "", count: 1 }));
            const user = Object.assign(Source.emptyUser(42, false), { name: "用户", playlists: cards });
            withSnapshot({ user: { "42": user } }, null, () => {
                const page = createTemporaryObject(Qt.createComponent("../UserPage.qml"), root, { userId: 42, width: root.width, height: root.height });
                const grid = page.scroller;
                tryVerify(() => grid.contentHeight > 1500);
                grid.contentY = 700; grid.forceLayout();
                const index = grid.indexAt(5, grid.contentY + 10);
                const tile = grid.itemAtIndex(index);
                verify(tile !== null);
                const updated = cards.slice();
                updated[index] = Object.assign({}, updated[index], { name: "新标题" });
                withSnapshot({ user: { "42": Object.assign({}, user, { playlists: updated }) } }, null, () => {
                    grid.forceLayout();
                    compare(grid.contentY, 700);
                    compare(grid.itemAtIndex(index), tile);
                    compare(tile.title, "新标题");
                });
            });
        }
        function test_userPageShowsPrivacyInline() {
            Source.markRequestRestricted("userFolloweds:4242", "用户隐私无权限查看");
            const page = createTemporaryObject(Qt.createComponent("../UserPage.qml"), root, { userId: 4242, width: root.width, height: root.height });
            verify(page !== null); page.pane = "fans"; const message = findChild(page, "peopleMessage:fans");
            verify(message !== null && message.restricted && !message.failed && message.text.indexOf("隐私") >= 0);
        }
        function test_zeroIdsDoNotRequest() {
            const saved = Source.live, calls = []; Source.live = { request: key => calls.push(key) };
            Source.user(0); Source.artist(0); Source.album(0); Source.mv(0); Source.list("playlist:0");
            Source.live = saved; compare(calls.length, 0);
        }
        function test_wheelAccumulatesDetentsAndRespectsExternalNavigation() {
            const view = createTemporaryObject(scrollComponent, root, { contentY: 200 });
            function turn(delta) { mouseWheel(view, 100, 100, 0, delta); }
            turn(-120); turn(-120); turn(-60);
            tryCompare(view, "contentY", 350);
            turn(120); tryCompare(view, "contentY", 290);
            turn(-120); view.contentY = 600;
            wait(300); compare(view.contentY, 600);
            turn(-2400); tryCompare(view, "contentY", 1420);
            turn(3600); tryCompare(view, "contentY", -10);
        }
        function test_wheelChangesDirectionFromVisiblePosition() {
            const view = createTemporaryObject(scrollComponent, root, { contentY: 200 });
            mouseWheel(view, 100, 100, 0, -360);
            tryVerify(() => view.contentY > 200);
            const start = view.contentY, positions = [start];
            view.contentYChanged.connect(() => positions.push(view.contentY));
            mouseWheel(view, 100, 100, 0, 120);
            tryCompare(view, "contentY", start - 60);
            for (let i = 1; i < positions.length; ++i)
                verify(positions[i] <= positions[i - 1] && positions[i] >= start - 60);
        }
        function test_prefetchOncePerCursorBeforeBottom() {
            const first = { key: "userEvents:42", items: [{ id: 1 }], next: 1, more: true };
            const view = createTemporaryObject(scrollComponent, root, { paging: first });
            wait(30); compare(view.requests, 0);
            view.contentY = 1250; verify(!view.atYEnd);
            tryCompare(view, "requests", 1);
            view.contentY = 400; view.contentY = 1300;
            wait(30); compare(view.requests, 1);
            view.visible = false;
            view.paging = Object.assign({}, first, { next: 2 });
            wait(30); compare(view.requests, 1);
            view.visible = true; tryCompare(view, "requests", 2);
            view.paging = Object.assign({}, first, { next: 3, moreFailed: true });
            wait(30); compare(view.requests, 2);
            view.paging = Object.assign({}, first, { next: 4, more: false });
            wait(30); compare(view.requests, 2);
        }
        function test_pagedListsAskForFirstThenNextPage() {
            const saved = Source.live, calls = [];
            Source.live = { data: { highquality: { cat: "全部", more: true, next: 777, items: [{ id: 1 }] } }, personal: {}, request: key => calls.push(key) };
            const list = Source.highquality("全部"); compare(list.items.length, 1); Source.morePaged(list); Source.saved("artists");
            tryVerify(() => calls.indexOf("discover:highquality:全部:777") >= 0, 1000); tryVerify(() => calls.indexOf("library:artists") >= 0, 1000);
            Source.live = saved;
        }
        function test_mentionedSongPlaysFromItsId() {
            const s = spy(Actions, "playRequested");
            verify(Actions.canOpen({ kind: "song", id: 5, name: "歌", artist: "人" }) && !Actions.canOpen({ kind: "video", id: 0, vid: "A1" }));
            Actions.openResource({ kind: "song", id: 5, name: "歌", artist: "人", cover: "" });
            compare(s.count, 1); const t = s.signalArguments[0][0][0]; verify(t.id === 5 && t.name === "歌" && t.artist === "人");
        }
        function test_commentLikeForwardsToLive() {
            const calls = [], saved = Source.live; Source.live = { setCommentLiked: (k, o, c, l) => calls.push([k, o, c, l]) };
            Source.setCommentLiked(Source.commentThread("playlist", 24381616), 9667509659, true);
            Source.live = saved; compare(calls, [["playlist", 24381616, 9667509659, true]]);
        }
        function test_albumPageSharesAndShowsTheFullDescription() {
            const description = "这张专辑收录了十首歌。".repeat(40);
            const page = createTemporaryObject(listPageComponent, root, { loggedIn: false, list: { heading: "专辑名", cover: "", facts: [], description, tracks: [], isAlbum: true, albumId: 32311, listId: 0 } });
            const share = findChild(page, "shareList"); verify(share.visible);
            const s = spy(page, "shareRequested"); share.clicked(); compare(s.count, 1); compare(s.signalArguments[0][0], "album"); compare(s.signalArguments[0][1], 32311);
            const more = findChild(page, "blurbMore"); tryVerify(() => more.visible, 1000); more.activated(0);
            const dialog = findChild(page, "blurbDialog"); tryVerify(() => dialog.opened); compare(dialog.message, description); dialog.close();
        }
        function test_listActionsFitThePane() {
            const tracks = [root.track, Object.assign({}, root.track, { id: 900002 })], tooWide = [];
            for (const c of [{ loggedIn: true, list: { isAlbum: true, albumId: 1, listId: 0, subscribed: false } },
                             { loggedIn: true, list: { isAlbum: true, albumId: 1, listId: 0, subscribed: true } },
                             { loggedIn: false, list: { isAlbum: true, albumId: 1, listId: 0, subscribed: false } },
                             { loggedIn: true, list: { listId: 2, owned: true } }, { loggedIn: true, list: { listId: 2, owned: true }, reordering: true },
                             { loggedIn: true, list: { listId: 2, subscribed: true } }, { loggedIn: false, list: { listId: 2 } }]) {
                const page = createTemporaryObject(listPageComponent, root, { loggedIn: c.loggedIn, list: Object.assign({ heading: "名", cover: "", facts: [], description: "", tracks }, c.list), reordering: c.reordering || false });
                const row = findChild(page, "listActions"); if (row.implicitWidth > Tokens.trackColumn) tooWide.push(JSON.stringify(c) + " 宽 " + row.implicitWidth);
            }
            compare(tooWide, []);
        }
        function test_gridScrollOpensTheNewItem() {
            const items = Array.from({ length: 120 }, (_, i) => ({ id: i + 1, name: "歌单" + i, cover: "" }));
            const grid = createTemporaryObject(gridComponent, root, { list: { items, more: false } }), opened = spy(grid, "opened");
            tryVerify(() => grid.itemAtIndex(0) !== null); const tile = grid.itemAtIndex(0); tile.forceActiveFocus();
            scrollUntilMoved(grid, tile, 25, grid.cellHeight, () => tile && tile.modelData.id > 1 && tile.y >= grid.contentY && tile.y < grid.contentY + grid.height);
            verify(tile && tile.modelData.id > 1 && !tile.activeFocus);
            mouseClick(tile, 10, 10); compare(opened.count, 1); compare(opened.signalArguments[0][0].id, tile.modelData.id);
        }
        function test_cloudScrollReusesRowsWithoutKeepingFocus() {
            const tracks = Array.from({ length: 900 }, (_, i) => Object.assign({}, root.track, { id: root.track.id + i, name: "云盘曲目 " + (i + 1) }));
            const page = createTemporaryObject(listPageComponent, root, { listKey: "cloud", list: { heading: "音乐云盘", cover: "", facts: [], description: "", tracks, uploadable: true }, currentId: tracks[0].id });
            const view = findChild(page, "trackList"); tryCompare(view, "count", tracks.length); tryVerify(() => view.itemAtIndex(0) !== null);
            const firstRow = view.itemAtIndex(0); firstRow.forceActiveFocus(); verify(firstRow.activeFocus);
            const activated = spy(page, "activated"); mousePress(firstRow, Tokens.trackRow / 2, firstRow.height / 2); verify(firstRow.pressed);
            scrollUntilMoved(view, firstRow, 60, Tokens.trackRow + view.spacing, () => firstRow && firstRow.index > 0 && firstRow.y >= view.contentY && firstRow.y + firstRow.height <= view.contentY + view.height);
            verify(firstRow && firstRow.index > 0 && !firstRow.activeFocus && !firstRow.pressed); compare(firstRow.background.color.a, 0);
            mouseRelease(firstRow, Tokens.trackRow / 2, firstRow.height / 2); compare(activated.count, 0);
            const last = tracks.length - 1; page.currentId = tracks[last].id; view.positionViewAtIndex(last, ListView.Contain);
            tryVerify(() => view.itemAtIndex(last) !== null); const row = view.itemAtIndex(last);
            verify(row.modelData.id === tracks[last].id && row.current); mouseClick(row, Tokens.trackRow / 2, row.height / 2); compare(activated.count, 1); compare(activated.signalArguments[0][0], last);
        }
        function test_filterNarrowsWhatPlays() {
            const tracks = [root.track, Object.assign({}, root.track, { id: 900002, name: "稻香", album: "魔杰座", alias: "Rice Field" }), Object.assign({}, root.track, { id: 900003, name: "江南", artist: "林俊杰", album: "第二天堂" })];
            const page = createTemporaryObject(listPageComponent, root, { loggedIn: true, list: { heading: "音乐云盘", cover: "", facts: [], description: "", tracks, listId: 2, owned: true, ranked: true } });
            const field = findChild(page, "listFilter"); verify(field.visible); tryCompare(field, "width", Tokens.tileLg, 1000);
            field.forceActiveFocus(); tryCompare(field, "width", Tokens.trackColumn, 1000); keyClick(Qt.Key_R); keyClick(Qt.Key_I); compare(page.shownTracks.map(t => t.id), [900002]);
            page.filter = "周杰伦  叶惠美"; compare(field.text, page.filter); compare(page.shownTracks.map(t => t.id), [900001]);
            findChild(page, "trackList").forceActiveFocus(); wait(Tokens.motionFast * 2); compare(field.width, Tokens.trackColumn); field.forceActiveFocus();
            page.filter = "不存在"; compare(page.shownTracks, []); keyClick(Qt.Key_Escape); compare(page.filter, ""); compare(page.shownTracks.length, 3);
            page.filter = "江南"; compare(field.text, "江南"); const row = findChild(page, "trackList").itemAtIndex(0);
            verify(row.modelData.id === 900003 && row.rank === 3 && page.findsInPage);
            page.reordering = true; verify(page.shownTracks.length === 3 && !page.findsInPage && field.opacity < 1);
        }
        function test_thumbnailsRespectSourceAndCacheSize() {
            const cdn = "https://p1.music.126.net/path/cover.jpg?param=";
            compare(Source.thumbnail(cdn + "300y300", 48), Source.thumbnail(cdn + "300y300", 56));
            compare(Source.thumbnail(cdn + "300y300", 96), cdn + "96y96");
            compare(Source.thumbnail(cdn + "120y120", 180), cdn + "120y120");
            for (const url of ["file:///tmp/cover.png", cdn + "300y300&signature=test", cdn + "300y200",
                               "https://example.com/cover.jpg?param=300y300"])
                compare(Source.thumbnail(url, 48), url);
        }
        function test_cachedCoverAppearsWithoutFade() {
            const props = { width: 96, height: 96, pixelSize: 96, source: Qt.resolvedUrl("../../data/io.github.nephelesound.Yunting.svg") };
            const first = createTemporaryObject(Qt.createComponent("../Cover.qml"), root, props); tryVerify(() => findChild(first, "coverTexture").source !== null, 2000); first.destroy();
            const cover = createTemporaryObject(Qt.createComponent("../Cover.qml"), root, Object.assign({}, props, { pixelSize: 95 }));
            const texture = findChild(cover, "coverTexture"); tryVerify(() => texture.source !== null, 2000); compare(texture.opacity, 1);
        }
        function test_filterWrapsBelowCrowdedDays() {
            const days = ["今天", "10月16日", "10月15日", "10月9日", "10月8日", "12月31日"].map((text, i) => ({ key: i === 0 ? "daily" : "dailyHistory:" + i, text }));
            const page = createTemporaryObject(listPageComponent, root, { width: 800, loggedIn: true, listKey: "daily", list: { heading: "每日推荐", cover: "", facts: [], description: "", tracks: [root.track], days } });
            const field = findChild(page, "listFilter"), dayRow = findChild(page, "dailyDays");
            tryVerify(() => dayRow.width > 0 && field.width > 0); verify(field.width >= Tokens.tileLg && field.mapToItem(page, 0, 0).y >= dayRow.mapToItem(page, 0, dayRow.height).y);
            page.width = 1280; tryVerify(() => Math.abs(field.mapToItem(page, 0, 0).y - dayRow.mapToItem(page, 0, 0).y) < Tokens.height8, 1000);
        }
        function test_downloadStateFollowsManagerActive() {
            const manager = Qt.createQmlObject(`import QtQuick\nQtObject { property var downloads: []; property var active: []; property var started: []\n signal finished(real songId, string path); signal failed(real songId, string message)\n function downloadTrack(track, level) { started = started.concat([track.id]); active = active.concat([{ id: track.id, name: track.name, artist: "", progress: 0, level }]); }\n function cancel(songId) { active = active.filter(a => a.id !== songId); } }`, root);
            const saved = Source.downloads; Source.downloads = manager;
            Source.download({ id: 77, name: "歌" }, "lossless"); const afterStart = Source.downloadState(77); Source.download({ id: 77, name: "歌" }, "lossless");
            manager.active = [{ id: 77, name: "歌", artist: "", progress: 0.5, level: "lossless" }];
            const progress = Source.downloading[77]; Source.cancelDownload(77); const afterCancel = Source.downloadState(77);
            Source.downloads = saved; verify(afterStart === "active" && progress === 0.5 && afterCancel === "none"); compare(manager.started, [77]); manager.destroy();
        }
        function test_commentPagesAppendOnlyNewRows() {
            const saved = Source.latestComments.song;
            const comment = id => ({ id, user: "听众", time: id, content: "评论" + id, replyCount: 1 });
            const page = (offset, ids) => ({ songId: 42, offset, items: ids.map(comment), total: 100, more: true });
            try {
                withSnapshot({ comments: { songId: 42, items: [comment(1)], total: 100 } }, null, () => {
                    Source.setLatest("song", { owner: 42, items: [], next: 0, loading: true });
                    const view = createTemporaryObject(commentsComponent, root, { thread: Source.commentThread("song", 42) });
                    Source.appendComments("song", page(0, Array.from({ length: 20 }, (_, i) => i + 1)));
                    tryCompare(view, "count", 20);
                    const index = 7;
                    view.positionViewAtIndex(index, ListView.Beginning); view.forceLayout();
                    const y = view.contentY, row = view.itemAtIndex(index);
                    verify(y > 0);
                    verify(row !== null);
                    const changed = spy(row, "modelDataChanged");
                    Source.appendComments("song", page(20, [20, 21, 21, 22]));
                    tryCompare(view, "count", 22);
                    compare(view.latest.next, 24);
                    compare(view.itemAtIndex(index), row);
                    compare(changed.count, 0);
                    compare(view.contentY, y);
                    Source.appendComments("song", page(20, [23]));
                    Source.appendComments("song", Object.assign(page(24, [24]), { songId: 43 }));
                    compare(view.latest.next, 24); compare(view.count, 22);
                    view.positionViewAtEnd(); view.forceLayout();
                    tryVerify(() => view.itemAtIndex(21) !== null);
                    compare(view.itemAtIndex(21).modelData.id, 22);
                });
            } finally { Source.setLatest("song", saved); }
        }
        function test_commentMenuClosesWhenRowReused() {
            const row = createTemporaryObject(commentRowComponent, root, { comment: { id: 1, user: "甲", content: "短评", time: 1 } });
            row.openMenu(row, 0, 0);
            tryVerify(() => row.commentMenu.visible);
            row.resetForReuse();
            tryVerify(() => !row.commentMenu.visible);
        }
        function test_commentPagesKeepExpandedReplies() {
            const latest = Source.latestComments.song, hot = { id: 1, user: "甲", content: "热评", time: 1, replyCount: 2 }, reply = { id: 2, user: "乙", content: "回复".repeat(200), time: 2 }, other = { id: 3, user: "丙", content: "最新", time: 3 };
            const patch = items => ({ comments: { songId: 42, items: [hot], total: 2 }, commentReplies: { songId: 42, commentId: hot.id, items, more: items.length < 2 } });
            try {
                withSnapshot(patch([reply]), null, () => {
                    Source.setLatest("song", { owner: 42, items: [hot, other], total: 2, more: false, loading: false });
                    const view = createTemporaryObject(commentsComponent, root, { thread: Source.commentThread("song", 42) });
                    tryCompare(view, "count", 2); tryVerify(() => view.itemAtIndex(1) !== null); compare(view.itemAtIndex(1).modelData.id, other.id);
                    const first = view.itemAtIndex(0), height = first.height; view.toggleThread(hot.id); tryVerify(() => first.height > height);
                    const row = findChild(first, "replyRow"), expand = findChild(row, "expandLink"); tryVerify(() => expand.visible);
                    waitForRendering(view); mouseClick(expand, 4, expand.height / 2); verify(row.expanded); waitForRendering(view); const expandedHeight = first.height;
                    Source.snapshot = { personal: Source.snapshot.personal, data: Object.assign({}, Source.snapshot.data, patch([reply, other])) };
                    tryVerify(() => first.height > expandedHeight); verify(row === findChild(first, "replyRow") && row.expanded);
                    view.toggleThread(hot.id); tryCompare(first, "height", height);
                });
            } finally { Source.setLatest("song", latest); }
        }
        function test_commentScrollReusesRowsWithoutCarryingState() {
            const items = Array.from({ length: 80 }, (_, i) => ({ id: 1000 + i, user: "作者" + i, time: i, replyCount: 2, content: i === 0 ? "很长的一段话，".repeat(45) : "评论" + i }));
            const saved = Source.latestComments.song; Source.setLatest("song", { owner: 42, items, total: items.length, more: false, loading: false });
            try {
                const view = createTemporaryObject(commentsComponent, root, { thread: Source.commentThread("song", 42) });
                tryVerify(() => view.itemAtIndex(0) !== null); const first = view.itemAtIndex(0), expand = findChild(first, "expandLink");
                tryVerify(() => expand.visible); waitForRendering(view); mouseClick(expand, 4, expand.height / 2);
                verify(expand.text.includes("收起")); expand.forceActiveFocus(); verify(expand.activeFocus);
                scrollUntilMoved(view, first, 60, 50, () => first && first.index > 0 && first.y + first.height <= view.contentY + view.height);
                verify(first && first.index > 0 && !expand.visible && !expand.activeFocus); waitForRendering(view);
                const thread = findChild(first, "threadLink"); mouseClick(thread, 4, thread.height / 2); compare(view.openThread, items[first.index].id);
            } finally { Source.setLatest("song", saved); }
        }
        function test_commentRowRepliesQuoteAndExpand() {
            const row = createTemporaryObject(commentRowComponent, root, { comment: { id: 2, user: "乙", userId: 6, content: "短", likes: 1, time: 0, replyCount: 3, beReplied: [{ id: 1, user: "甲", userId: 5, content: "原话" }] } });
            const toggled = spy(row, "threadToggled"); verify(row.quoted !== null); row.threadOf = 1; verify(row.quoted === null);
            const link = findChild(row, "threadLink"); mouseClick(link, 4, link.height / 2); compare(toggled.count, 1);
            const long = createTemporaryObject(commentRowComponent, root, { comment: { id: 3, user: "丙", content: Array(40).fill("很长的一段话，").join(""), likes: 0, time: 0 } });
            const expand = findChild(long, "expandLink"); tryVerify(() => expand.visible, 2000); waitForRendering(long); mouseClick(expand, 4, expand.height / 2); verify(long.expanded);
        }
        function test_blockedByFollowsPrivilege() {
            for (const [t, vip, exp] of [[{ playable: true, fee: 1 }, false, ""], [{ playable: false, blockedBy: "vip" }, false, "vip"], [{ playable: false, blockedBy: "vip" }, true, ""], [{ playable: false, blockedBy: "paid" }, true, "paid"], [{ playable: false, blockedBy: "unavailable" }, true, "unavailable"], [null, false, ""]])
                compare(Format.blockedBy(t, vip), exp);
        }
        function test_shareTargetsUseLinkSchemes() {
            const targets = createTemporaryObject(shareTargetsComponent, root, { url: "https://music.163.com/song?id=42", title: "歌 & 名", text: "分享歌曲" }), telegram = targets.telegramUrl();
            verify(telegram.startsWith("https://t.me/share/url?url=https%3A%2F%2Fmusic.163.com%2Fsong%3Fid%3D42") && telegram.indexOf("text=%E5%88%86%E4%BA%AB%E6%AD%8C%E6%9B%B2") > 0);
            verify(targets.mailUrl().startsWith("mailto:?subject=") && targets.mailUrl().indexOf("https%3A%2F%2Fmusic.163.com%2Fsong%3Fid%3D42") > 0);
        }
        function test_trackMenuOffersEveryArtist() {
            const m = createTemporaryObject(trackMenuComponent, root, { player: ({}) }); m.show(root.track, {}); tryVerify(() => m.opened);
            const texts = Array.from({ length: m.count }, (_, i) => m.itemAt(i).text || ""), first = texts.indexOf("歌手：周杰伦"), second = texts.indexOf("歌手：费玉清");
            verify(first >= 0 && second === first + 1, texts.join(" | ")); compare(texts[second + 1], "专辑：叶惠美"); m.close();
        }
        function test_pagesKeepFullTrackIds() {
            const id = 18478568150, extra = { PlaylistPage: { list: Source.list("daily"), listKey: "daily" } };
            for (const name of ["ChartsPage", "MinePage", "PlaylistPage", "ArtistPage", "SearchPage"]) {
                const page = createTemporaryObject(Qt.createComponent("../" + name + ".qml"), root, Object.assign({ currentId: id }, extra[name] || {}));
                verify(page !== null && page.currentId === id, name);
            }
        }
        function test_locateCurrentAppearsOnlyWhenOutOfView() {
            const list = createTemporaryObject(locateComponent, root), locate = findChild(list, "locate");
            tryCompare(locate, "opacity", 1); mouseClick(locate); tryVerify(() => list.itemAtIndex(150) !== null && locate.inView);
            tryCompare(locate, "opacity", 0); list.positionViewAtBeginning(); tryCompare(locate, "opacity", 1);
        }
        function test_wheelBrowsesThenFollowResumes() {
            const p = lyricsPage(), before = p.view.contentY; mouseWheel(p.view, p.view.width / 2, p.view.height / 2, 0, -360);
            verify(p.view.browsing); tryVerify(() => p.view.contentY !== before); tryVerify(() => !p.view.browsing, 5000); tryCompare(p.view, "contentY", before, 2000);
        }
        function test_clickALineSeeksToIt() {
            const p = lyricsPage(), seeks = spy(p.page, "seekRequested"), line = p.view.itemAtIndex(2); verify(line !== null);
            mouseClick(line, line.width / 4, line.height / 2); compare(seeks.count, 1); compare(seeks.signalArguments[0][0], p.page.lines[2].t);
        }
        function test_copyALine() {
            const p = lyricsPage(), line = p.view.itemAtIndex(1); mouseClick(line, line.width / 4, line.height / 2, Qt.RightButton);
            const copy = findChild(p.page, "copyLine"); verify(copy !== null); tryVerify(() => copy.menu.opened, 1000);
            copy.triggered(); pasteTarget.text = ""; pasteTarget.paste(); verify(pasteTarget.text.indexOf(p.page.lines[1].text) === 0);
        }
        function test_longLyricWrapsInsteadOfEliding() {
            const longText = "很长的一句歌词，要在半屏宽度里折成两行".repeat(4);
            withSnapshot({ lyrics: { "9090": { lines: [{ t: 0, text: longText }], pureMusic: false } } }, null, () => {
                const page = nowPlaying({ track: { id: 9090, name: "歌", artist: "歌手", cover: "", dur: 300 }, elapsed: 0 });
                const view = findChild(page, "lyrics"); tryVerify(() => view.count === 1 && view.itemAtIndex(0) !== null);
                const line = view.itemAtIndex(0), text = findChild(line, "lyricText"); verify(text !== null && line.textHeight > page.pitch && text.lineCount > 1);
            });
        }
        function test_wrappedCurrentLineStaysCentered() {
            const longText = "很长的一句歌词，要在半屏宽度里折成两行".repeat(4);
            withSnapshot({ lyrics: { "9091": { lines: [{ t: 0, text: longText }], pureMusic: false } } }, null, () => {
                const page = nowPlaying({ track: { id: 9091, name: "歌", artist: "歌手", cover: "", dur: 300 }, elapsed: 0 });
                const view = findChild(page, "lyrics"); tryVerify(() => view.count === 1 && view.itemAtIndex(0) !== null);
                const text = findChild(view.itemAtIndex(0), "lyricText"), focusCenter = view.mapToItem(page, 0, 0).y + view.focusOffset + page.pitch / 2;
                tryVerify(() => Math.abs(text.mapToItem(page, 0, text.height / 2).y - focusCenter) <= 2, 1000);
            });
        }
        function test_lyricHoverPlateStaysInsideTheList() {
            const p = lyricsPage(), line = p.view.itemAtIndex(2); verify(line !== null);
            const plate = findChild(line, "linePlate"); verify(plate !== null && plate.mapToItem(p.view, 0, 0).x >= -0.5);
        }
        function test_coverHasASteadySoftShadow() {
            const page = nowPlaying({ track: { id: 1, name: "歌", artist: "歌手", cover: "", dur: 300 }, elapsed: 0, playing: true });
            const cover = page.coverItem, y = cover.y; verify(cover.radius > 0 && cover.shadowed); page.timeline.playing = false; wait(300); verify(cover.shadowed && cover.y === y);
        }
        function test_switchingConversationLogsNothing() {
            const msg = (id, text) => ({ key: String(id), id, fromUserId: 5, fromName: "Jo", fromAvatar: "", mine: false, time: 1700000000000 + id, batchId: "", message: { kind: "text", text } });
            withSnapshot({
                inbox: { unread: 0, more: false, items: [{ key: "5", userId: 5, name: "Jo", avatar: "", lastText: "三", lastTime: 1, unread: 0 }, { key: "6", userId: 6, name: "Al", avatar: "", lastText: "", lastTime: 1, unread: 0 }] },
                inboxThread: { userId: 5, before: 0, more: false, items: [msg(1, "一"), msg(2, "二"), msg(3, "三")] },
            }, null, () => {
                failOnWarning(/Unable to assign|TypeError/);
                const page = createTemporaryObject(inboxComponent, root, { peer: 5 }); tryVerify(() => page.thread.items.length === 3); wait(100); page.peer = 6; wait(100); compare(page.thread.items.length, 0);
            });
        }
        function test_clickingAListenFriendInvitesThem() {
            withSnapshot({ friendsListening: { items: [{ userId: 5, name: "Jo", avatar: "", online: true, inRoom: false, lastTime: 0, lastListen: 0 }] } }, null, () => {
                const popup = createTemporaryObject(listenPopupComponent, root); popup.open();
                const invites = spy(popup, "friendInviteRequested"), list = findChild(popup, "listenFriends");
                tryVerify(() => popup.visible && list.count === 1 && list.itemAtIndex(0) !== null);
                const row = list.itemAtIndex(0); mouseClick(row, row.width / 2, row.height / 2); compare(invites.count, 1); verify(invites.signalArguments[0][0] === 5 && invites.signalArguments[0][1] === "Jo");
            });
        }
        function test_clickingAListenInviteJoinsTheRoom() {
            const invite = { key: "9", id: 9, fromUserId: 5, fromName: "Jo", fromAvatar: "", mine: false, time: 1700000000000, batchId: "", message: { kind: "listen", text: "一起听", listen: { roomId: "room-1", inviterId: "5", title: "加入一起听", cover: "", subtitle: "" } } };
            const joins = spy(Actions, "listenJoinRequested");
            withSnapshot({ inbox: { unread: 0, more: false, items: [{ key: "5", userId: 5, name: "Jo", avatar: "", lastText: "一起听", lastTime: 1, unread: 0 }] }, inboxThread: { userId: 5, before: 0, more: false, items: [invite] } }, null, () => {
                const page = createTemporaryObject(inboxComponent, root, { peer: 5, loggedIn: true }); tryVerify(() => page.thread.items.length === 1);
                let card = null; tryVerify(() => { card = findChild(page, "messageCard"); return card !== null && card.width > 0 && card.height > 0 && card.visible; });
                mouseClick(card, card.width / 2, card.height / 2); compare(joins.count, 1); verify(joins.signalArguments[0][0] === "room-1" && joins.signalArguments[0][1] === "5");
            });
        }
        function test_pureMusicSaysSoInsteadOfNoLyrics() {
            Source.markRequestFailed("lyrics:8080", "旧的失败");
            try {
                withSnapshot({ lyrics: { "8080": { lines: [], pureMusic: true } } }, null, () => {
                    const page = nowPlaying({ track: { id: 8080, name: "纯音乐", artist: "A", cover: "", dur: 100 }, elapsed: 0 });
                    const empty = findChild(page, "lyricsEmpty"); tryVerify(() => empty !== null && empty.visible); compare(empty.parts[0].text, "纯音乐，请欣赏");
                });
            } finally { Source.clearRequestFailure("lyrics:8080"); delete Source.failedAt["lyrics:8080"]; }
        }
    }
}
