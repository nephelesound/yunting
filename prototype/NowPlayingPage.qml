// 正在播放：密度最低的一屏。版面按 48 的行距排：封面边长、封面顶边、右栏各行都是 48 的整数倍。
// 左半屏居中放封面与歌手/专辑；右半屏第一行是「歌词 评论」枢轴，下面是所选的内容：
//   歌词：唯一的视觉焦点是当前句（36，其余 24 弱化），当前句与封面中线同高；有译文的句子占两行，译文在下
//   评论：网易云的热门评论，阅读模式，不对齐歌词网格
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

ScreenFrame {
    id: page
    scroller: page.pane === "comments" ? commentList : page.pane === "wiki" ? wikiPane
        : page.pane === "similar" ? similarPane : null
    kept: ["pane"]

    property var track
    property real elapsed
    property bool playing
    property string pane: "lyrics"   // lyrics | comments | wiki | similar

    // 逐字填色要逐帧走（引擎的进度更新得没那么勤）：播放时每帧前进，与引擎偏差大或暂停时对齐（与桌面歌词同一做法）
    property real clock: 0
    onElapsedChanged: if (!page.playing || Math.abs(page.elapsed - page.clock) > 0.35) page.clock = page.elapsed
    onPlayingChanged: page.clock = page.elapsed
    FrameAnimation {
        running: page.visible && page.playing && page.pane === "lyrics" && page.timed
        onTriggered: page.clock += frameTime
    }
    // 这首有逐字时间吗；有才给当前句填色（只按时间比例填是猜的，在应用里不画）
    readonly property bool timed: page.lines.length > 0 && page.lines[0].words !== undefined
    readonly property real fill: page.timed
        ? Source.lineFill(page.lines[page.lyricIndex], page.lines[page.lyricIndex + 1] || null, page.track ? page.track.dur || 0 : 0, page.clock)
        : 0

    signal seekRequested(real seconds)   // 点了某句歌词：跳到这句开始
    // 共享封面转场的一端：main 读它的位置，飞行期间 coverHidden
    property bool coverHidden: false
    readonly property Item coverItem: pageCover

    heading: page.track ? page.track.name : ""

    // 只铺页面区域（含页头），播放条保持原底色：进度线仍是唯一的分界
    background: CoverAmbience {
        cover: page.track ? page.track.cover : ""
    }

    readonly property int pitch: Tokens.height12
    readonly property int rows: Math.floor((areaHeight - Tokens.space6) / pitch)
    readonly property int areaHeight: rightHalf.parent ? rightHalf.parent.height : 0
    // 评论、百科、相似是往下读的文档，不是按行的节拍：一直铺到进度线（与列表页的曲目表一样），
    // 末尾的留白在各栏自己的滚动里。只有歌词守着行格：当前句停在封面中线，上下对称，底下剩的是格子的边距
    readonly property int readingHeight: page.areaHeight - page.pitch
    // 封面占奇数行，中线正好穿过某一行的中心，当前句就停在那一行；留两行给封面下方的事实
    readonly property int coverRows: { const n = Math.min(7, page.rows - 2); return n % 2 ? n : n - 1; }
    readonly property int coverTopRow: Math.max(1, Math.floor((page.rows - page.coverRows - 1) / 2))
    readonly property int focusRow: page.coverTopRow + Math.floor(page.coverRows / 2)

    readonly property var lines: page.track ? Source.lyrics(page.track.id) : []
    // 百科只在打开这一栏时取
    readonly property var wiki: page.track && page.pane === "wiki" ? Source.wiki(page.track.id) : null
    // 相似也只在打开这一栏时取
    readonly property var similar: page.track && page.pane === "similar" ? Source.similarTo(page.track.id) : null
    readonly property int lyricIndex: Source.lyricIndex(page.lines, page.elapsed)


    // 左半：封面与事实。这一屏是「左封面、右歌词」的两栏构图：封面在左半栏水平居中是有意的构图轴
    //（不贴页边线），事实行与封面左缘对齐；右栏从中线开始
    ColumnLayout {
        x: Math.round((parent.width / 2 - width) / 2)
        y: page.coverTopRow * page.pitch
        width: page.coverRows * page.pitch
        spacing: Tokens.space4

        Cover {
            id: pageCover
            Layout.preferredWidth: page.coverRows * page.pitch
            Layout.preferredHeight: Layout.preferredWidth
            source: page.track ? Source.sized(page.track.cover, 800) : ""
            pixelSize: 800
            // 共享封面转场飞行时隐藏，落地后再显示：屏上永远只有一张封面
            opacity: page.coverHidden ? 0 : 1
            // 微圆角、接触阴影（见 Tokens.contactShadow*）。不随播放 / 暂停动：状态播放条已经说了
            radius: Tokens.radiusLg
            shadowed: true

            // 动态封面（登录后，少数歌有的循环小视频）：盖在封面上，不出声。只在这一页、正在放歌时才转，
            // 暂停、换歌或离开就把播放器拆掉（不在后台解码）；没有动态封面时就是普通封面。
            // 与静态封面交叉淡化：第一帧出来之前渲染面是黑的，等 hasFrame 再淡入；不要了先淡出再拆。
            // 换歌时旧画面先淡出到新歌的封面，再加载新地址（就地换地址，mpv 会先停成黑帧）
            Loader {
                id: dynamicCover
                readonly property string url: page.track && Source.live ? Source.dynamicCover(page.track.id) : ""
                readonly property bool wanted: dynamicCover.url.length > 0 && page.visible && page.playing && !page.coverHidden
                property string loaded: ""   // 播放器正在放的地址：只在完全淡出时换
                readonly property var player: dynamicCover.item   // MvVideo 只在应用里注册（与 MvPage 同一写法）
                readonly property bool shown: dynamicCover.wanted && dynamicCover.loaded === dynamicCover.url
                    && dynamicCover.player !== null && dynamicCover.player.hasFrame === true
                function swap() { if (dynamicCover.opacity === 0) dynamicCover.loaded = dynamicCover.url; }
                onUrlChanged: dynamicCover.swap()
                onOpacityChanged: dynamicCover.swap()
                Component.onCompleted: dynamicCover.swap()
                anchors.fill: parent
                active: dynamicCover.wanted || dynamicCover.opacity > 0
                opacity: dynamicCover.shown ? 1 : 0
                Behavior on opacity {
                    NumberAnimation { duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut }
                }
                sourceComponent: Qt.createComponent("org.nephelesound.yunting", "MvVideo")
                Binding {
                    when: dynamicCover.item !== null
                    target: dynamicCover.item
                    property: "ambient"
                    value: true
                }
                Binding {
                    when: dynamicCover.item !== null
                    target: dynamicCover.item
                    property: "source"
                    value: dynamicCover.loaded
                }
            }
            // 视频画面是方的：先画进一张纹理，再按封面的圆角贴上去，四角不露出来
            ShaderEffectSource {
                id: dynamicTexture
                sourceItem: dynamicCover.item as Item
                hideSource: true
                visible: false
            }
            Kirigami.ShadowedTexture {
                anchors.fill: parent
                visible: dynamicCover.item !== null
                source: dynamicCover.item !== null ? dynamicTexture : null
                radius: pageCover.radius
                color: "transparent"
                opacity: dynamicCover.opacity
            }
        }
        Facts {
            Layout.fillWidth: true
            // 歌手、专辑都可点：去歌手页 / 专辑页
            items: page.track ? [{ artists: Format.artistLinks(page.track) },
                                 { label: page.track.album, albumId: page.track.albumId || 0 }] : []
        }
    }

    // 右半
    Item {
        id: rightHalf
        x: parent.width / 2
        width: parent.width / 2 - Tokens.pageMargin
        height: page.rows * page.pitch

        // 第 0 行：枢轴，与页头枢轴同一种语言（淡出的可点）
        Pivot {
            rowHeight: page.pitch
            items: [{ key: "lyrics", text: "歌词" }, { key: "comments", text: "评论" }, { key: "wiki", text: "百科" },
                    { key: "similar", text: "相似" }]
            current: page.pane
            onActivated: key => page.pane = key
        }

        // 歌词：自动跟随当前句（当前句停在封面中线那一行）；用户滚动时暂停跟随，3 秒不动后平滑回到当前句。
        // 点一句跳到那里播放；右键可复制这句 / 全部歌词。
        // 跟随不用 StrictlyEnforceRange（它会把当前句钉死，用户滚不动），而是自己算目标位置再缓动过去
        ListView {
            id: lyrics
            objectName: "lyrics"
            visible: page.pane === "lyrics"
            y: page.pitch
            width: parent.width
            height: (page.rows - 1) * page.pitch
            clip: true
            model: page.lines
            // 上下留出余量，第一句和最后一句也能停在中线那一行
            readonly property real focusOffset: (page.focusRow - 1) * page.pitch
            topMargin: lyrics.focusOffset
            bottomMargin: lyrics.height - lyrics.focusOffset - page.pitch
            boundsBehavior: Flickable.StopAtBounds

            property bool browsing: false      // 用户在手动看别处

            // 目标位置：让当前句的顶边落在中线那一行，交给动画。折成几行的句子比一个行格高：
            // 把多出来的高度对半分，原文的中心仍停在中线那一行（译文挂在下面，不参与对齐）。
            // 直接按这句的 y 算，不借 positionViewAtIndex 停到顶上再量：靠近末尾时那样量会被列表的下界夹住
            function follow(animated) {
                if (lyrics.browsing || lyrics.count === 0 || !lyrics.visible || page.lyricIndex < 0)
                    return;
                // 各句刚变的高度要到下一帧才排进位置：先排完再量，否则量到的是旧位置
                lyrics.forceLayout();
                const from = lyrics.contentY;
                let current = lyrics.itemAtIndex(page.lyricIndex) as LyricLine;
                if (!current) {
                    // 离得远、还没建出来（例如拖到很后面）：先跳过去把它建出来，量完再回到原处
                    lyrics.positionViewAtIndex(page.lyricIndex, ListView.Center);
                    current = lyrics.itemAtIndex(page.lyricIndex) as LyricLine;
                }
                const to = current.y - lyrics.focusOffset + Math.max(0, (current.textHeight - page.pitch) / 2);
                lyrics.contentY = from;
                followAnimation.stop();
                if (!animated) {
                    lyrics.contentY = to;
                    return;
                }
                followAnimation.to = to;
                followAnimation.start();
            }
            // 换句后各句换字号要重新排版：当前句放大、长句多折几行，上一句缩回，高度陆续变。每变一次都按新的高度
            // 重新瞄准，正在滑就接着滑（只在开头量一次会停偏，变高时直接跳过去会丢掉滑动）。
            // 当前句上面、屏上看得见的句子变高变矮时，把 contentY 挪同样多：下面的字留在原处，不跟着跳一下
            property bool glidePending: false
            function lineResized(item, oldHeight) {
                if (lyrics.browsing || item.index > page.lyricIndex)
                    return;
                lyrics.glidePending = lyrics.glidePending || followAnimation.running;
                followAnimation.stop();
                if (item.index < page.lyricIndex && item.y + oldHeight > lyrics.contentY)
                    lyrics.contentY = Math.max(lyrics.originY - lyrics.topMargin, lyrics.contentY + item.height - oldHeight);
                Qt.callLater(lyrics.retarget);
            }
            function retarget() {
                const animated = lyrics.glidePending;
                lyrics.glidePending = false;
                lyrics.follow(animated);
            }
            NumberAnimation {
                id: followAnimation
                target: lyrics
                property: "contentY"
                // 换句时列表平滑上移（屏上移动 → ease-in-out）；歌词是被动观看的环境运动，所以用最慢的一档
                duration: Tokens.motionSlow
                easing.type: Easing.BezierSpline
                easing.bezierCurve: Tokens.easeInOut
            }
            // 只认真实的输入算「用户在看别处」：滚轮 / 触控板（下面 WheelScroll 的 wheel）、触屏拖动（moving）。
            // 不能用 contentY 变化来判断：留白、排版、窗口尺寸变化都会挪动它
            function userScrolled() {
                followAnimation.stop();
                lyrics.browsing = true;
                resumeTimer.restart();
            }
            onMovingChanged: if (moving) lyrics.userScrolled()
            Timer {
                id: resumeTimer
                interval: 3000
                onTriggered: lyrics.resume()
            }
            function resume() {
                resumeTimer.stop();
                lyrics.browsing = false;
                lyrics.follow(true);
            }
            Connections {
                target: page
                function onLyricIndexChanged() { lyrics.follow(true); }
                function onLinesChanged() {
                    lyrics.browsing = false;
                    Qt.callLater(() => lyrics.follow(false));
                }
            }
            onVisibleChanged: if (visible) Qt.callLater(() => lyrics.follow(false))
            onHeightChanged: Qt.callLater(() => lyrics.follow(false))
            Component.onCompleted: Qt.callLater(() => lyrics.follow(false))

            WheelScroll {
                flickable: lyrics
                onWheel: lyrics.userScrolled()
            }

            // 右键菜单：一个实例，打开时记下是哪一句
            Menu {
                id: lyricMenu
                property var line: null
                MenuItem {
                    icon.name: "media-playback-start"
                    text: "从这句开始播放"
                    onTriggered: page.seekRequested(lyricMenu.line.t)
                }
                MenuSeparator {}
                MenuItem {
                    objectName: "copyLine"
                    icon.name: "edit-copy"
                    text: "复制这句"
                    onTriggered: Clipboard.copy(lyricMenu.line.tr ? lyricMenu.line.text + "\n" + lyricMenu.line.tr : lyricMenu.line.text)
                }
                MenuItem {
                    icon.name: "edit-copy"
                    text: "复制全部歌词"
                    onTriggered: Clipboard.copy(page.lines.map(l => l.tr ? l.text + "\n" + l.tr : l.text).join("\n"))
                }
            }

            delegate: LyricLine {}
            component LyricLine: Item {
                id: line
                required property int index
                required property var modelData
                readonly property bool current: index === page.lyricIndex
                readonly property string translation: modelData.tr || ""
                width: ListView.view.width
                // 原文按需折行（36px 的两行正好是两个行格），译文再占自己的行格：
                // 窄窗、宽字体或低分屏下，长句不再被省略号截掉后半句
                readonly property real textHeight: Math.max(page.pitch, original.implicitHeight)
                readonly property real translationHeight:
                    line.translation.length > 0 ? Math.max(page.pitch, translationLabel.implicitHeight) : 0
                height: line.textHeight + line.translationHeight
                // 换字号后的高度变化交给列表重新对准；刚建出来的那次不算
                property real laidHeight: -1
                onHeightChanged: {
                    const old = line.laidHeight;
                    line.laidHeight = line.height;
                    if (old >= 0)
                        lyrics.lineResized(line, old);
                }

                // 可点：悬停时整行淡色调 + 右侧这句的时间；点击跳到这句，右键出菜单。
                // 没有时间轴的歌词（t < 0）无处可跳：不响应悬停与点击
                readonly property bool seekable: line.modelData.t >= 0
                HoverHandler { id: lineHover; enabled: line.seekable; cursorShape: Qt.PointingHandCursor }
                TapHandler {
                    enabled: line.seekable
                    onTapped: {
                        page.seekRequested(line.modelData.t);
                        lyrics.resume();
                    }
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: {
                        lyricMenu.line = line.modelData;
                        lyricMenu.popup();
                    }
                }
                Rectangle {
                    objectName: "linePlate"
                    anchors.fill: parent
                    radius: Tokens.radius
                    color: Qt.alpha(Kirigami.Theme.highlightColor, lineHover.hovered ? Tokens.tintHover : 0)
                    Behavior on color { ColorAnimation { duration: Tokens.motionFast } }
                }
                Label {
                    anchors.right: parent.right
                    anchors.rightMargin: Tokens.space2
                    y: (page.pitch - height) / 2
                    visible: lineHover.hovered
                    text: Format.duration(Math.max(1, line.modelData.t))
                    font.pixelSize: Tokens.textSm
                    font.features: { "tnum": 1 }
                    color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                }

                // 字号直接切换，不用 scale 缩小：36px 的字光栅化后缩到 24px，低分屏上笔画会糊
                //（字体的 hinting 按 36px 算，再按 0.67 重采样）。当前句 36、其余 24 与设计一致。
                // 长句折行，不再用省略号截掉后半句。
                Label {
                    id: original
                    objectName: "lyricText"
                    width: parent.width
                    height: line.textHeight
                    verticalAlignment: line.translation.length > 0 ? Text.AlignBottom : Text.AlignVCenter
                    text: line.modelData.text
                    font.pixelSize: line.current ? Tokens.text4xl : Tokens.text2xl
                    // 常规字重：当前句靠字号与颜色突出。Medium 在各家字体里差别最大（HarmonyOS Sans 的 Medium 很轻，
                    // Noto Sans CJK 的 Medium 接近粗体），换台机器整页歌词就显得发黑
                    font.weight: Font.Normal
                    // 没有时间轴的歌词没有「当前句」可比，整篇按正文色读
                    property color ink: line.current || !line.seekable ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                    Behavior on ink { ColorAnimation { duration: Tokens.motionBase } }
                    // 填色时原文只管排版，字由填色层画：原文还画在底下的话，强调色字的抗锯齿边缘会透出它的白边
                    color: original.filling ? "transparent" : original.ink
                    wrapMode: Text.Wrap

                    // 逐字歌词：唱过的宽度 = fill × 各行字宽之和，按行依次分下去：前面的行整行唱过，
                    // 正在唱的行唱过一段。折成几行的长句也跟着换行走
                    readonly property bool singing: line.current && page.timed
                    readonly property bool filling: original.singing && original.rows.length > 0
                    // 每行排出来的位置与字宽，排版时收集。只有当前句要用：成为当前句时字号变大，必然重排一次。
                    // 几何没变就不换数组，免得下面的副本整批重建
                    property var rows: []
                    property var laying: []
                    onLineLaidOut: row => {
                        if (!line.current)
                            return;
                        if (row.number === 0)
                            original.laying = [];
                        original.laying.push({ y: row.y, height: row.height, width: row.implicitWidth });
                        if (row.isLast && JSON.stringify(original.laying) !== JSON.stringify(original.rows))
                            original.rows = original.laying;
                    }
                    // 与 Text 自己放文字的算法一致：在去掉上下内边距的区域里按竖直对齐放
                    readonly property real rowsTop: {
                        const room = original.height - original.topPadding - original.bottomPadding - original.contentHeight;
                        return original.topPadding + (original.verticalAlignment === Text.AlignBottom ? room : room / 2);
                    }
                    readonly property real sungWidth: page.fill * original.rows.reduce((sum, r) => sum + r.width, 0)
                    // 填色层：每行一条横带，带内在唱到的位置一分为二，左边强调色、右边正文色，两份副本互补拼出整句。
                    // 横带上下接到相邻的行，首末两行与左右两头再放出半个字高：伸出行框的笔画（斜体、降部）不被裁掉
                    Item {
                        id: fillLayer
                        objectName: "fillLayer"
                        width: original.width
                        height: original.height
                        readonly property real bleed: original.font.pixelSize / 2
                        Repeater {
                            model: original.filling ? original.rows : []
                            delegate: Item {
                                id: band
                                required property var modelData
                                required property int index
                                readonly property bool last: index === original.rows.length - 1
                                readonly property real before: original.rows.slice(0, index).reduce((sum, r) => sum + r.width, 0)
                                // 这一行唱过的宽度
                                readonly property real sung: Math.max(0, Math.min(modelData.width, original.sungWidth - before))
                                // 分界：整行唱完连行尾伸出的笔画一起归强调色，还没唱到的从行首之前就归正文色
                                readonly property real split: band.sung >= modelData.width ? fillLayer.width + fillLayer.bleed
                                    : band.sung <= 0 ? -fillLayer.bleed : band.sung
                                readonly property real rowTop: original.rowsTop + modelData.y
                                objectName: "sungRow"
                                y: band.index === 0 ? band.rowTop - fillLayer.bleed : band.rowTop
                                height: (band.last ? band.rowTop + modelData.height + fillLayer.bleed
                                                   : original.rowsTop + original.rows[band.index + 1].y) - band.y
                                width: fillLayer.width
                                // 两半各是一份与原文同样排版的副本，外面套裁剪只露出自己那一段
                                Repeater {
                                    model: 2   // 0：唱过的（强调色），1：没唱的（正文色）
                                    delegate: Item {
                                        id: half
                                        required property int index
                                        readonly property bool sung: half.index === 0
                                        x: half.sung ? -fillLayer.bleed : band.split
                                        width: half.sung ? band.split + fillLayer.bleed
                                                         : Math.max(0, fillLayer.width + fillLayer.bleed - band.split)
                                        height: band.height
                                        clip: true
                                        Label {
                                            objectName: half.sung ? "sungCopy" : "restCopy"
                                            x: -half.x
                                            y: -band.y
                                            width: original.width
                                            height: original.height
                                            verticalAlignment: original.verticalAlignment
                                            wrapMode: original.wrapMode
                                            text: original.text
                                            font: original.font
                                            color: half.sung ? Tokens.accent : original.ink
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                Label {
                    id: translationLabel
                    visible: line.translation.length > 0
                    y: line.textHeight
                    width: parent.width
                    height: line.translationHeight
                    topPadding: Tokens.space1
                    text: line.translation
                    font.pixelSize: Tokens.textBase
                    color: Qt.alpha(Kirigami.Theme.textColor, line.current ? 1 : Tokens.muted)
                    wrapMode: Text.Wrap
                    Behavior on color { ColorAnimation { duration: Tokens.motionBase } }
                }
            }
        }

        // 手动滚动时：立刻回到当前句（否则 3 秒后自动回去）
        Button {
            anchors.right: parent.right
            y: page.rows * page.pitch - height
            visible: page.pane === "lyrics" && lyrics.browsing
            implicitHeight: Tokens.height8
            flat: true
            icon.name: "go-jump"
            icon.width: Tokens.iconSm
            icon.height: Tokens.iconSm
            text: "回到当前句"
            font.pixelSize: Tokens.textSm
            onClicked: lyrics.resume()
        }

        // 没有歌词时说清楚是哪种：没取到（可点重试）/ 还在取 / 纯音乐 / 这首真的没有
        LinkText {
            objectName: "lyricsEmpty"
            readonly property var entry: page.track ? Source.lyricsEntry(page.track.id) : null
            // 取到了就以取到的为准：冷却后自动重取成功时，旧的失败标记还在
            readonly property bool failed: page.track !== null && entry === null && Boolean(Source.failure("lyrics:" + page.track.id))
            readonly property bool loading: page.track !== null && Source.live !== null && entry === null
            readonly property bool pureMusic: entry !== null && entry.pureMusic === true
            y: page.focusRow * page.pitch
            height: page.pitch
            visible: page.pane === "lyrics" && page.lines.length === 0
            verticalAlignment: Text.AlignVCenter
            parts: [{ text: !page.track ? "还没有在播放的歌" : failed ? "歌词没取到，点此重试"
                          : loading ? "正在取回歌词…" : pureMusic ? "纯音乐，请欣赏" : "暂无歌词",
                      link: failed }]
            font.pixelSize: Tokens.text2xl
            color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
            onActivated: Source.retryKey("lyrics:" + page.track.id)
        }

        // 评论：阅读模式，头像、名字、内容、赞数（与歌单页共用 CommentsPane）
        CommentsPane {
            id: commentList
            visible: page.pane === "comments"
            x: -commentList.pendantRoom
            y: page.pitch
            width: parent.width + commentList.pendantRoom
            height: page.readingHeight
            thread: page.track ? Source.commentThread("song", page.track.id) : null
            active: page.pane === "comments"
            loggedIn: page.loggedIn
            onLoginRequested: page.loginRequested()
        }

        WikiPane {
            id: wikiPane
            visible: page.pane === "wiki" && page.wiki !== null && !page.wiki.empty
            y: page.pitch
            width: parent.width
            height: page.readingHeight
            topMargin: Tokens.space3
            wiki: page.wiki || ({})
            onSeekRequested: seconds => page.seekRequested(seconds)
        }

        SimilarPane {
            id: similarPane
            readonly property bool filled: page.similar !== null
                && (page.similar.songs.length > 0 || page.similar.playlists.length > 0)
            visible: page.pane === "similar" && similarPane.filled
            y: page.pitch
            width: parent.width
            height: page.readingHeight
            topMargin: Tokens.space3
            similar: page.similar || ({ songs: [], playlists: [] })
            currentId: page.track ? page.track.id : 0
        }

        // 相似空着时：在取 / 没取到（可点重试）/ 没找到 / 原型数据里没有
        Label {
            id: similarEmpty
            readonly property bool failed: page.similar !== null && page.similar.failed
            y: page.focusRow * page.pitch
            height: page.pitch
            visible: page.pane === "similar" && !similarPane.filled
            verticalAlignment: Text.AlignVCenter
            text: !page.track ? "还没有在播放的歌" : similarEmpty.failed ? "相似的歌没取到，点此重试"
                : !Source.live ? "原型数据里没有相似的歌" : page.similar && page.similar.pending ? "正在找相似的歌…"
                : "没找到和这首相似的歌"
            font.pixelSize: Tokens.text2xl
            font.underline: similarEmpty.failed && similarRetryHover.hovered
            color: similarEmpty.failed ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
            HoverHandler { id: similarRetryHover; enabled: similarEmpty.failed; cursorShape: Qt.PointingHandCursor }
            TapHandler {
                enabled: similarEmpty.failed
                onTapped: {
                    Source.retryKey("similarSongs:" + page.track.id);
                    Source.retryKey("similarPlaylists:" + page.track.id);
                }
            }
        }

        // 百科空着时：在取 / 没取到（可点重试）/ 这首没有百科 / 原型数据里没有
        Label {
            id: wikiEmpty
            readonly property bool failed: page.wiki !== null && page.wiki.failed
            y: page.focusRow * page.pitch
            height: page.pitch
            visible: page.pane === "wiki" && (page.wiki === null || page.wiki.empty)
            verticalAlignment: Text.AlignVCenter
            text: !page.track ? "还没有在播放的歌" : wikiEmpty.failed ? "百科没取到，点此重试"
                : page.wiki && page.wiki.pending ? "正在取回百科…"
                : Source.live ? "这首歌还没有百科" : "原型数据里没有这首歌的百科"
            font.pixelSize: Tokens.text2xl
            font.underline: wikiEmpty.failed && wikiRetryHover.hovered
            color: wikiEmpty.failed ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
            HoverHandler { id: wikiRetryHover; enabled: wikiEmpty.failed; cursorShape: Qt.PointingHandCursor }
            TapHandler {
                enabled: wikiEmpty.failed
                onTapped: Source.retryKey("wiki:" + page.track.id)
            }
        }

        // 评论空着时：在取（10 秒内）/ 没取到（可点重试）/ 原型里就是没有。Store 失败不回调，只能靠超时判断
        Label {
            id: commentsEmpty
            readonly property bool waiting: page.pane === "comments" && commentList.rows.length === 0 && Source.live && page.track !== null
            property bool timedOut: false
            onWaitingChanged: {
                commentsEmpty.timedOut = false;
                if (commentsEmpty.waiting)
                    commentsTimeout.restart();
            }
            Timer { id: commentsTimeout; interval: 10000; onTriggered: commentsEmpty.timedOut = commentsEmpty.waiting }

            y: page.focusRow * page.pitch
            height: page.pitch
            visible: page.pane === "comments" && commentList.rows.length === 0
            verticalAlignment: Text.AlignVCenter
            text: !page.track ? "还没有在播放的歌" : !Source.live ? "暂无评论"
                : commentsEmpty.timedOut ? "没取到评论，点此重试" : "正在取回评论…"
            font.pixelSize: Tokens.text2xl
            font.underline: commentsEmpty.timedOut && retryHover.hovered
            color: commentsEmpty.timedOut ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
            HoverHandler { id: retryHover; enabled: commentsEmpty.timedOut; cursorShape: Qt.PointingHandCursor }
            TapHandler {
                enabled: commentsEmpty.timedOut
                onTapped: {
                    commentsEmpty.timedOut = false;
                    commentsTimeout.restart();
                    Source.retryKey("comments:" + page.track.id);
                    // 等热评落地后由 commentsReady 触发最新页，不能在这里抢先排序。
                }
            }
        }
    }
}
