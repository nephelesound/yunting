import QtQuick

QtObject {
    id: ahead
    required property Flickable view
    required property var paging
    property real lookahead: ahead.view.height
    signal requested()

    property string requestedKey: ""
    readonly property string nextKey: {
        const p = ahead.paging;
        if (!p || !p.more || p.loading || p.pending || p.failed || p.moreFailed || !p.items.length) return "";
        return (p.key ?? p.userId ?? p.owner) + ":" + p.next;
    }
    readonly property bool nearEnd: ahead.view.visible && ahead.view.height > 0 && ahead.view.contentHeight > 0
                                    && ahead.view.contentY + ahead.view.height + ahead.lookahead >= ahead.view.originY + ahead.view.contentHeight
    function check() {
        if (!ahead.nearEnd || !ahead.nextKey || ahead.nextKey === ahead.requestedKey) return;
        ahead.requestedKey = ahead.nextKey;
        ahead.requested();
    }
    onNearEndChanged: if (ahead.nearEnd) Qt.callLater(ahead.check)
    onNextKeyChanged: {
        if (!ahead.nextKey) ahead.requestedKey = "";
        else Qt.callLater(ahead.check);
    }
}
