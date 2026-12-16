// 评论区：精彩评论 + 按时间分页 + 楼中楼
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

ListView {
    id: pane
    property var thread: null; property bool active: true; property bool loggedIn; property real openThread: 0
    signal loginRequested()

    function canHug(comment) { const me = Source.account ? Source.account.id : 0; return pane.loggedIn && pane.thread !== null && (comment.id || 0) > 0 && (comment.userId || 0) > 0 && comment.userId !== me; }
    function key(c) { return c.user + "\n" + c.time + "\n" + c.content; }
    readonly property var hot: pane.thread && pane.active ? Source.hotComments(pane.thread) : ({ loaded: false, items: [], total: 0 })
    readonly property var latest: pane.thread && pane.active ? Source.latestFor(pane.thread) : null
    readonly property var hotShown: pane.hot.items.slice(0, 3)
    property var rows: []
    property var renderedItems: null
    property int renderedCount: 0
    function syncRows(reset) {
        const items = pane.latest ? pane.latest.items : null;
        reset = reset || items !== pane.renderedItems;
        if (!reset && (!items || items.length === pane.renderedCount)) return;
        const rows = reset ? pane.hotShown.slice() : pane.rows;
        const hotKeys = new Set(pane.hotShown.map(pane.key));
        if (items) {
            for (let i = reset ? 0 : pane.renderedCount; i < items.length; ++i)
                if (!hotKeys.has(pane.key(items[i]))) rows.push(items[i]);
        }
        pane.renderedItems = items;
        pane.renderedCount = items ? items.length : 0;
        if (reset) pane.rows = rows;
        else rowsFeed.sync();
    }
    onHotShownChanged: pane.syncRows(true)
    readonly property bool hotLoaded: Boolean(pane.hot) && pane.hot.loaded

    function start() { if (pane.thread && pane.active && pane.latest === null && pane.hotLoaded) Source.moreComments(pane.thread); }
    onActiveChanged: pane.start(); onThreadChanged: { pane.openThread = 0; pane.start(); }
    onHotLoadedChanged: pane.start()
    onLatestChanged: {
        pane.syncRows(false);
        if (pane.latest === null) Qt.callLater(pane.start);
    }
    Component.onCompleted: pane.start()

    function toggleThread(commentId) {
        if (pane.openThread === commentId) { pane.openThread = 0; return; }
        pane.openThread = commentId;
        const replies = Source.replies(pane.thread, commentId); if (replies.pending) Source.retryKey(replies.key);
    }

    readonly property int pendantRoom: Tokens.pendantRoom
    clip: true; cacheBuffer: Math.round(height / 2); reuseItems: true; currentIndex: -1; leftMargin: pane.pendantRoom
    spacing: Tokens.space6; topMargin: Tokens.space3; bottomMargin: Tokens.space6; boundsBehavior: Flickable.StopAtBounds
    model: rowsFeed.model; ScrollBar.vertical: AppScrollBar {}
    GrowingModel { id: rowsFeed; values: pane.rows; keyOf: c => c.id || pane.key(c) }
    WheelScroll { flickable: pane }
    PageAhead {
        view: pane; paging: pane.latest
        // 评论行高度不一。开始滚动后，按上一页的条数和平均行高提前一页取数。
        lookahead: pane.count > 0 && pane.contentY > pane.originY && pane.latest?.pageSize
                   ? Math.max(pane.height, pane.latest.pageSize * pane.contentHeight / pane.count + pane.cacheBuffer)
                   : pane.height
        onRequested: Source.moreComments(pane.thread)
    }

    footer: PagingFooter { width: ListView.view.width - pane.pendantRoom - Tokens.space4; paging: pane.latest; loadingText: "正在取回更多评论…"; doneText: "没有更多评论了"; onRetryRequested: Source.moreComments(pane.thread) }

    delegate: ColumnLayout {
        id: entry; required property int index
        readonly property var modelData: pane.rows[entry.index] || ({ id: 0, user: "", userId: 0, avatar: "", content: "", time: 0, likes: 0, liked: false, replyCount: 0, beReplied: null })
        width: ListView.view.width - pane.pendantRoom - Tokens.space4; spacing: Tokens.space3
        ListView.onPooled: { commentRow.resetForReuse(); Actions.clearFocusWithin(entry); }

        Label { visible: entry.index === 0 || entry.index === pane.hotShown.length; Layout.topMargin: entry.index === 0 ? 0 : Tokens.space6; text: entry.index < pane.hotShown.length ? "精彩评论" : "最新评论" + (pane.latest && pane.latest.total > 0 ? " " + Format.count(pane.latest.total) : ""); font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
        CommentRow {
            id: commentRow; Layout.fillWidth: true; comment: entry.modelData; threadOpen: pane.openThread === entry.modelData.id; huggable: pane.canHug(entry.modelData)
            onHugRequested: Source.hugComment(pane.thread, entry.modelData)
            onLikeRequested: liked => pane.loggedIn ? Source.setCommentLiked(pane.thread, entry.modelData.id, liked) : pane.loginRequested()
            onThreadToggled: pane.toggleThread(entry.modelData.id)
        }
        Loader {
            active: pane.thread !== null && pane.openThread === entry.modelData.id && entry.modelData.id > 0
            visible: active; Layout.fillWidth: true; Layout.leftMargin: Tokens.height8 + Tokens.space3
            sourceComponent: ColumnLayout {
                id: replies; readonly property var thread: Source.replies(pane.thread, entry.modelData.id); spacing: Tokens.space4
                GrowingModel { id: repliesFeed; values: replies.thread.items }
                Repeater { model: repliesFeed.model; delegate: CommentRow { objectName: "replyRow"; required property int index; Layout.fillWidth: true; comment: replies.thread.items[index] || ({}); likeable: false; threadOf: entry.modelData.id; huggable: pane.canHug(comment); onHugRequested: Source.hugComment(pane.thread, comment) } }
                LinkText {
                    visible: replies.thread.more || replies.thread.pending || replies.thread.failed
                    parts: [{ text: replies.thread.failed ? "回复没取到，点此重试" : replies.thread.pending ? "正在取回回复…" : "更多回复", link: !replies.thread.pending || replies.thread.failed }]
                    font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                    onActivated: replies.thread.failed ? Source.retryKey(replies.thread.key) : Source.moreReplies(replies.thread)
                }
            }
        }
    }
}
