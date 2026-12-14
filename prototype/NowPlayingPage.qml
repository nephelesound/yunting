// Now Playing screen: left column cover & facts; right column lyrics/comments/wiki/similar panes.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

ScreenFrame {
    id: page
    scroller: page.pane === "comments" ? commentList : page.pane === "wiki" ? wikiPane : page.pane === "similar" ? similarPane : null
    kept: ["pane"]

    property var track; property real elapsed; property bool playing
    property string pane: "lyrics"; property real clock: 0
    onElapsedChanged: if (!page.playing || Math.abs(page.elapsed - page.clock) > 0.35) page.clock = page.elapsed
    onPlayingChanged: page.clock = page.elapsed
    FrameAnimation { running: page.visible && page.playing && page.pane === "lyrics" && page.timed; onTriggered: page.clock += frameTime }

    readonly property bool timed: page.lines.length > 0 && page.lines[0].words !== undefined
    readonly property real fill: page.timed ? Source.lineFill(page.lines[page.lyricIndex], page.lines[page.lyricIndex + 1] || null, page.track ? page.track.dur || 0 : 0, page.clock) : 0
    signal seekRequested(real seconds)
    property bool coverHidden: false
    readonly property Item coverItem: pageCover
    heading: page.track ? page.track.name : ""
    background: CoverAmbience { cover: page.track ? page.track.cover : "" }

    readonly property int pitch: Tokens.height12
    readonly property int areaHeight: rightHalf.parent ? rightHalf.parent.height : 0
    readonly property int rows: Math.floor((areaHeight - Tokens.space6) / pitch)
    readonly property int readingHeight: page.areaHeight - page.pitch
    readonly property int coverRows: { const n = Math.min(7, page.rows - 2); return n % 2 ? n : n - 1; }
    readonly property int coverTopRow: Math.max(1, Math.floor((page.rows - page.coverRows - 1) / 2))
    readonly property int focusRow: page.coverTopRow + Math.floor(page.coverRows / 2)

    readonly property var lines: page.track ? Source.lyrics(page.track.id) : []
    readonly property var wiki: page.track && page.pane === "wiki" ? Source.wiki(page.track.id) : null
    readonly property var similar: page.track && page.pane === "similar" ? Source.similarTo(page.track.id) : null
    readonly property int lyricIndex: Source.lyricIndex(page.lines, page.elapsed)

    ColumnLayout {
        x: Math.round((parent.width / 2 - width) / 2); y: page.coverTopRow * page.pitch
        width: page.coverRows * page.pitch; spacing: Tokens.space4

        Cover {
            id: pageCover; Layout.preferredWidth: page.coverRows * page.pitch; Layout.preferredHeight: Layout.preferredWidth
            source: page.track ? Source.sized(page.track.cover, 800) : ""; pixelSize: 800
            opacity: page.coverHidden ? 0 : 1; radius: Tokens.radiusLg; shadowed: true

            Loader {
                id: dynamicCover
                readonly property string url: page.track && Source.live ? Source.dynamicCover(page.track.id) : ""
                readonly property bool wanted: dynamicCover.url.length > 0 && page.visible && page.playing && !page.coverHidden
                property string loaded: ""
                readonly property var player: dynamicCover.item
                readonly property bool shown: dynamicCover.wanted && dynamicCover.loaded === dynamicCover.url && dynamicCover.player !== null && dynamicCover.player.hasFrame === true
                function swap() { if (dynamicCover.opacity === 0) dynamicCover.loaded = dynamicCover.url; }
                onUrlChanged: dynamicCover.swap(); onOpacityChanged: dynamicCover.swap(); Component.onCompleted: dynamicCover.swap()
                anchors.fill: parent; active: dynamicCover.wanted || dynamicCover.opacity > 0; opacity: dynamicCover.shown ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut } }
                sourceComponent: Qt.createComponent("org.nephelesound.yunting", "MvVideo")
                Binding { when: dynamicCover.item !== null; target: dynamicCover.item; property: "ambient"; value: true }
                Binding { when: dynamicCover.item !== null; target: dynamicCover.item; property: "source"; value: dynamicCover.loaded }
            }
            ShaderEffectSource { id: dynamicTexture; sourceItem: dynamicCover.item as Item; hideSource: true; visible: false }
            Kirigami.ShadowedTexture {
                anchors.fill: parent; visible: dynamicCover.item !== null; source: dynamicCover.item !== null ? dynamicTexture : null
                radius: pageCover.radius; color: "transparent"; opacity: dynamicCover.opacity
            }
        }
        Facts { Layout.fillWidth: true; items: page.track ? [{ artists: Format.artistLinks(page.track) }, { label: page.track.album, albumId: page.track.albumId || 0 }] : [] }
    }

    Item {
        id: rightHalf
        x: parent.width / 2; width: parent.width / 2 - Tokens.pageMargin; height: page.rows * page.pitch

        Pivot {
            rowHeight: page.pitch; current: page.pane; onActivated: key => page.pane = key
            items: [{ key: "lyrics", text: "歌词" }, { key: "comments", text: "评论" }, { key: "wiki", text: "百科" }, { key: "similar", text: "相似" }]
        }

        ListView {
            id: lyrics; objectName: "lyrics"
            visible: page.pane === "lyrics"; y: page.pitch; width: parent.width; height: (page.rows - 1) * page.pitch
            clip: true; model: page.lines; boundsBehavior: Flickable.StopAtBounds
            readonly property real focusOffset: (page.focusRow - 1) * page.pitch
            topMargin: lyrics.focusOffset; bottomMargin: lyrics.height - lyrics.focusOffset - page.pitch
            property bool browsing: false; property bool glidePending: false

            function follow(animated) {
                if (lyrics.browsing || lyrics.count === 0 || !lyrics.visible || page.lyricIndex < 0) return;
                lyrics.forceLayout();
                const from = lyrics.contentY;
                let current = lyrics.itemAtIndex(page.lyricIndex) as LyricLine;
                if (!current) { lyrics.positionViewAtIndex(page.lyricIndex, ListView.Center); current = lyrics.itemAtIndex(page.lyricIndex) as LyricLine; }
                const to = current.y - lyrics.focusOffset + Math.max(0, (current.textHeight - page.pitch) / 2);
                lyrics.contentY = from; followAnimation.stop();
                if (!animated) { lyrics.contentY = to; return; }
                followAnimation.to = to; followAnimation.start();
            }
            function lineResized(item, oldHeight) {
                if (lyrics.browsing || item.index > page.lyricIndex) return;
                lyrics.glidePending = lyrics.glidePending || followAnimation.running;
                followAnimation.stop();
                if (item.index < page.lyricIndex && item.y + oldHeight > lyrics.contentY)
                    lyrics.contentY = Math.max(lyrics.originY - lyrics.topMargin, lyrics.contentY + item.height - oldHeight);
                Qt.callLater(lyrics.retarget);
            }
            function retarget() { const anim = lyrics.glidePending; lyrics.glidePending = false; lyrics.follow(anim); }
            NumberAnimation { id: followAnimation; target: lyrics; property: "contentY"; duration: Tokens.motionSlow; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeInOut }
            function userScrolled() { followAnimation.stop(); lyrics.browsing = true; resumeTimer.restart(); }
            onMovingChanged: if (moving) lyrics.userScrolled()
            Timer { id: resumeTimer; interval: 3000; onTriggered: lyrics.resume() }
            function resume() { resumeTimer.stop(); lyrics.browsing = false; lyrics.follow(true); }
            Connections {
                target: page
                function onLyricIndexChanged() { lyrics.follow(true); }
                function onLinesChanged() { lyrics.browsing = false; Qt.callLater(() => lyrics.follow(false)); }
            }
            onVisibleChanged: if (visible) Qt.callLater(() => lyrics.follow(false))
            onHeightChanged: Qt.callLater(() => lyrics.follow(false))
            Component.onCompleted: Qt.callLater(() => lyrics.follow(false))
            WheelScroll { flickable: lyrics; onWheel: lyrics.userScrolled() }

            Menu {
                id: lyricMenu; property var line: null
                MenuItem { icon.name: "media-playback-start"; text: "从这句开始播放"; onTriggered: page.seekRequested(lyricMenu.line.t) }
                MenuSeparator {}
                MenuItem { objectName: "copyLine"; icon.name: "edit-copy"; text: "复制这句"; onTriggered: Clipboard.copy(lyricMenu.line.tr ? lyricMenu.line.text + "\n" + lyricMenu.line.tr : lyricMenu.line.text) }
                MenuItem { icon.name: "edit-copy"; text: "复制全部歌词"; onTriggered: Clipboard.copy(page.lines.map(l => l.tr ? l.text + "\n" + l.tr : l.text).join("\n")) }
            }

            delegate: LyricLine {}
            component LyricLine: Item {
                id: line
                required property int index; required property var modelData
                readonly property bool current: index === page.lyricIndex
                readonly property string translation: modelData.tr || ""
                readonly property real textHeight: Math.max(page.pitch, original.implicitHeight)
                readonly property real translationHeight: line.translation.length > 0 ? Math.max(page.pitch, translationLabel.implicitHeight) : 0
                readonly property bool seekable: line.modelData.t >= 0
                width: ListView.view.width; height: line.textHeight + line.translationHeight
                property real laidHeight: -1
                onHeightChanged: { const old = line.laidHeight; line.laidHeight = line.height; if (old >= 0) lyrics.lineResized(line, old); }

                HoverHandler { id: lineHover; enabled: line.seekable; cursorShape: Qt.PointingHandCursor }
                TapHandler { enabled: line.seekable; onTapped: { page.seekRequested(line.modelData.t); lyrics.resume(); } }
                TapHandler { acceptedButtons: Qt.RightButton; onTapped: { lyricMenu.line = line.modelData; lyricMenu.popup(); } }
                Rectangle {
                    objectName: "linePlate"; anchors.fill: parent; radius: Tokens.radius
                    color: Qt.alpha(Kirigami.Theme.highlightColor, lineHover.hovered ? Tokens.tintHover : 0)
                    Behavior on color { ColorAnimation { duration: Tokens.motionFast } }
                }
                Label {
                    anchors.right: parent.right; anchors.rightMargin: Tokens.space2; y: (page.pitch - height) / 2; visible: lineHover.hovered
                    text: Format.duration(Math.max(1, line.modelData.t)); font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                }

                Label {
                    id: original; objectName: "lyricText"; width: parent.width; height: line.textHeight
                    verticalAlignment: line.translation.length > 0 ? Text.AlignBottom : Text.AlignVCenter
                    text: line.modelData.text; font.pixelSize: line.current ? Tokens.text4xl : Tokens.text2xl; font.weight: Font.Normal
                    property color ink: line.current || !line.seekable ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                    Behavior on ink { ColorAnimation { duration: Tokens.motionBase } }
                    color: original.filling ? "transparent" : original.ink; wrapMode: Text.Wrap
                    readonly property bool singing: line.current && page.timed
                    readonly property bool filling: original.singing && original.rows.length > 0
                    property var rows: []; property var laying: []
                    onLineLaidOut: row => {
                        if (!line.current) return;
                        if (row.number === 0) original.laying = [];
                        original.laying.push({ y: row.y, height: row.height, width: row.implicitWidth });
                        if (row.isLast && JSON.stringify(original.laying) !== JSON.stringify(original.rows)) original.rows = original.laying;
                    }
                    readonly property real rowsTop: original.topPadding + (original.verticalAlignment === Text.AlignBottom ? 1 : 0.5) * (original.height - original.topPadding - original.bottomPadding - original.contentHeight)
                    readonly property real sungWidth: page.fill * original.rows.reduce((sum, r) => sum + r.width, 0)
                    Item {
                        id: fillLayer; objectName: "fillLayer"; width: original.width; height: original.height
                        readonly property real bleed: original.font.pixelSize / 2
                        Repeater {
                            model: original.filling ? original.rows : []
                            delegate: Item {
                                id: band; required property var modelData; required property int index
                                readonly property bool last: index === original.rows.length - 1
                                readonly property real before: original.rows.slice(0, index).reduce((sum, r) => sum + r.width, 0)
                                readonly property real sung: Math.max(0, Math.min(modelData.width, original.sungWidth - before))
                                readonly property real split: band.sung >= modelData.width ? fillLayer.width + fillLayer.bleed : band.sung <= 0 ? -fillLayer.bleed : band.sung
                                readonly property real rowTop: original.rowsTop + modelData.y
                                objectName: "sungRow"; width: fillLayer.width
                                y: band.index === 0 ? band.rowTop - fillLayer.bleed : band.rowTop
                                height: (band.last ? band.rowTop + modelData.height + fillLayer.bleed : original.rowsTop + original.rows[band.index + 1].y) - band.y
                                Repeater {
                                    model: 2
                                    delegate: Item {
                                        id: half; required property int index; readonly property bool sung: half.index === 0
                                        x: half.sung ? -fillLayer.bleed : band.split
                                        width: half.sung ? band.split + fillLayer.bleed : Math.max(0, fillLayer.width + fillLayer.bleed - band.split)
                                        height: band.height; clip: true
                                        Label {
                                            objectName: half.sung ? "sungCopy" : "restCopy"; x: -half.x; y: -band.y; width: original.width; height: original.height
                                            verticalAlignment: original.verticalAlignment; wrapMode: original.wrapMode; text: original.text; font: original.font
                                            color: half.sung ? Tokens.accent : original.ink
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                Label {
                    id: translationLabel; visible: line.translation.length > 0; y: line.textHeight; width: parent.width; height: line.translationHeight
                    topPadding: Tokens.space1; text: line.translation; font.pixelSize: Tokens.textBase
                    color: Qt.alpha(Kirigami.Theme.textColor, line.current ? 1 : Tokens.muted); wrapMode: Text.Wrap
                    Behavior on color { ColorAnimation { duration: Tokens.motionBase } }
                }
            }
        }

        Button {
            anchors.right: parent.right; y: page.rows * page.pitch - height; visible: page.pane === "lyrics" && lyrics.browsing
            implicitHeight: Tokens.height8; flat: true; icon.name: "go-jump"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm
            text: "回到当前句"; font.pixelSize: Tokens.textSm; onClicked: lyrics.resume()
        }

        LinkText {
            objectName: "lyricsEmpty"
            readonly property var entry: page.track ? Source.lyricsEntry(page.track.id) : null
            readonly property bool failed: page.track !== null && entry === null && Boolean(Source.failure("lyrics:" + page.track.id))
            readonly property bool loading: page.track !== null && Source.live !== null && entry === null
            readonly property bool pureMusic: entry !== null && entry.pureMusic === true
            y: page.focusRow * page.pitch; height: page.pitch; visible: page.pane === "lyrics" && page.lines.length === 0
            verticalAlignment: Text.AlignVCenter; font.pixelSize: Tokens.text2xl; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
            parts: [{ text: !page.track ? "还没有在播放的歌" : failed ? "歌词没取到，点此重试" : loading ? "正在取回歌词…" : pureMusic ? "纯音乐，请欣赏" : "暂无歌词", link: failed }]
            onActivated: Source.retryKey("lyrics:" + page.track.id)
        }

        CommentsPane {
            id: commentList; visible: page.pane === "comments"; x: -commentList.pendantRoom; y: page.pitch
            width: parent.width + commentList.pendantRoom; height: page.readingHeight
            thread: page.track ? Source.commentThread("song", page.track.id) : null
            active: page.pane === "comments"; loggedIn: page.loggedIn; onLoginRequested: page.loginRequested()
        }
        WikiPane {
            id: wikiPane; visible: page.pane === "wiki" && page.wiki !== null && !page.wiki.empty; y: page.pitch
            width: parent.width; height: page.readingHeight; topMargin: Tokens.space3; wiki: page.wiki || ({}); onSeekRequested: seconds => page.seekRequested(seconds)
        }
        SimilarPane {
            id: similarPane; readonly property bool filled: page.similar !== null && (page.similar.songs.length > 0 || page.similar.playlists.length > 0)
            visible: page.pane === "similar" && similarPane.filled; y: page.pitch; width: parent.width; height: page.readingHeight
            topMargin: Tokens.space3; similar: page.similar || ({ songs: [], playlists: [] }); currentId: page.track ? page.track.id : 0
        }

        component PaneEmpty: Label {
            id: paneEmptyRoot; property bool canRetry: false; signal retryTriggered()
            y: page.focusRow * page.pitch; height: page.pitch; verticalAlignment: Text.AlignVCenter; font.pixelSize: Tokens.text2xl
            font.underline: paneEmptyRoot.canRetry && retryHover.hovered
            color: paneEmptyRoot.canRetry ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
            HoverHandler { id: retryHover; enabled: paneEmptyRoot.canRetry; cursorShape: Qt.PointingHandCursor }
            TapHandler { enabled: paneEmptyRoot.canRetry; onTapped: paneEmptyRoot.retryTriggered() }
        }
        PaneEmpty {
            readonly property bool failed: page.similar !== null && page.similar.failed; canRetry: failed; visible: page.pane === "similar" && !similarPane.filled
            text: !page.track ? "还没有在播放的歌" : failed ? "相似的歌没取到，点此重试" : !Source.live ? "原型数据里没有相似的歌" : page.similar && page.similar.pending ? "正在找相似的歌…" : "没找到和这首相似的歌"
            onRetryTriggered: { Source.retryKey("similarSongs:" + page.track.id); Source.retryKey("similarPlaylists:" + page.track.id); }
        }
        PaneEmpty {
            readonly property bool failed: page.wiki !== null && page.wiki.failed; canRetry: failed; visible: page.pane === "wiki" && (page.wiki === null || page.wiki.empty)
            text: !page.track ? "还没有在播放的歌" : failed ? "百科没取到，点此重试" : page.wiki && page.wiki.pending ? "正在取回百科…" : Source.live ? "这首歌还没有百科" : "原型数据里没有这首歌的百科"
            onRetryTriggered: Source.retryKey("wiki:" + page.track.id)
        }
        PaneEmpty {
            id: commentsEmpty
            readonly property bool waiting: page.pane === "comments" && commentList.rows.length === 0 && Source.live && page.track !== null
            property bool timedOut: false
            onWaitingChanged: { commentsEmpty.timedOut = false; if (commentsEmpty.waiting) commentsTimeout.restart(); }
            Timer { id: commentsTimeout; interval: 10000; onTriggered: commentsEmpty.timedOut = commentsEmpty.waiting }
            canRetry: commentsEmpty.timedOut; visible: page.pane === "comments" && commentList.rows.length === 0
            text: !page.track ? "还没有在播放的歌" : !Source.live ? "暂无评论" : commentsEmpty.timedOut ? "没取到评论，点此重试" : "正在取回评论…"
            onRetryTriggered: { commentsEmpty.timedOut = false; commentsTimeout.restart(); Source.retryKey("comments:" + page.track.id); }
        }
    }
}
