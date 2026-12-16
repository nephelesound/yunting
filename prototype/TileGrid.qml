// 方形磁贴分页网格
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import org.kde.kirigami as Kirigami

GridView {
    id: grid
    property var list: null
    property var captionOf: item => ""
    property bool round
    property string emptyIcon
    property string emptyText
    property string emptyExplanation
    property string doneText
    signal opened(var item)
    signal menuRequested(var item)

    readonly property int usable: width - Tokens.pageMargin
    readonly property int columns: Math.max(1, Math.floor((usable + Tokens.space4) / (Tokens.tileLg + Tokens.space4)))
    cellWidth: (usable + Tokens.space4) / columns
    cellHeight: cellWidth - Tokens.space4 + Tokens.space2 + Tokens.height12 + Tokens.space4
    bottomMargin: Tokens.space6; clip: true; cacheBuffer: Math.ceil(2 * cellHeight); reuseItems: true; currentIndex: -1
    boundsBehavior: Flickable.StopAtBounds; model: grid.list ? grid.list.items : []
    ScrollBar.vertical: AppScrollBar {}
    WheelScroll { flickable: grid }
    PageAhead { view: grid; paging: grid.list; onRequested: Source.morePaged(grid.list) }

    delegate: MediaTile {
        required property var modelData
        width: grid.cellWidth - Tokens.space4; title: modelData.name; caption: grid.captionOf(modelData)
        cover: modelData.cover; round: grid.round
        onClicked: grid.opened(modelData); onMenuRequested: grid.menuRequested(modelData)
    }
    footer: PagingFooter {
        width: grid.usable
        paging: grid.list ? { items: grid.list.items, more: grid.list.more, loading: false, failed: grid.list.moreFailed || false } : null
        doneText: grid.doneText; onRetryRequested: Source.morePaged(grid.list)
    }
    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent; width: parent.width - 2 * Tokens.pageMargin; visible: grid.count === 0
        icon.name: grid.list && (grid.list.pending || grid.list.failed) ? "" : grid.emptyIcon
        text: grid.list && grid.list.pending ? "正在取回…" : grid.list && grid.list.failed ? "没取到" : grid.emptyText
        explanation: grid.list && (grid.list.pending || grid.list.failed) ? "" : grid.emptyExplanation
        helpfulAction: Kirigami.Action { enabled: grid.list !== null && (grid.list.failed || false); text: "重试"; icon.name: "view-refresh"; onTriggered: Source.retryKey(grid.list.key) }
    }
}
