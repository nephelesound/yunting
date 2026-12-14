// Mailbox & notifications page: conversations + message thread, comment replies, @me, notices.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

ScreenFrame {
    id: page
    scroller: page.pane === "messages" ? list : noticeList
    kept: ["peer", "pane"]; heading: "消息"

    property real currentId; property real peer: 0; property string pane: "messages"; property bool sending: false
    function sendMessage() {
        const text = composer.text.trim();
        if (!page.loggedIn || page.sending || text.length === 0) return;
        page.sending = true; if (!Source.sendInboxMessage(page.peer, text)) page.sending = false;
    }
    function shareCurrentSong() {
        if (!page.loggedIn || page.sending || page.currentId <= 0) return;
        page.sending = true; if (!Source.shareInboxSong(page.peer, page.currentId, composer.text.trim())) page.sending = false;
    }
    Connections {
        target: Source.live; ignoreUnknownSignals: true
        function onInboxMessageSent(userId) { if (userId === page.peer) { composer.text = ""; page.sending = false; } }
        function onInboxMessageFailed(userId, message) { if (userId === page.peer) page.sending = false; }
    }

    readonly property var counts: Source.d.notifications || ({})
    function labelled(text, n) { return n > 0 ? text + " " + Format.count(n) : text; }
    readonly property var notices: page.pane === "messages" || !page.loggedIn ? null : Source.notices(page.pane)
    readonly property var conversations: Source.inbox
    readonly property var thread: Source.thread(page.peer)
    readonly property var peerItem: page.conversations.items.find(c => c.userId === page.peer) || null
    readonly property real firstPeer: page.conversations.items.length > 0 ? page.conversations.items[0].userId : 0

    Component.onCompleted: if (page.loggedIn) Source.need("inbox")
    Component.onDestruction: if (page.loggedIn) Source.need("notifications")
    onPeerChanged: { if (page.peer > 0 && page.thread.pending) Source.need("inboxThread:" + page.peer); composer.text = ""; page.sending = false; }
    onFirstPeerChanged: if (page.peer === 0) page.peer = page.firstPeer

    component SharedItem: AbstractButton {
        id: shared; property string cover; property string title; property string caption
        implicitHeight: Tokens.trackRow; rightPadding: Tokens.space3; hoverEnabled: true
        background: Rectangle { radius: Tokens.radius; color: Qt.alpha(Kirigami.Theme.highlightColor, shared.down ? Tokens.tintPressed : shared.hovered ? Tokens.tintHover : 0); Behavior on color { ColorAnimation { duration: Tokens.motionFast } } }
        contentItem: RowLayout {
            spacing: Tokens.space3
            Cover { Layout.preferredWidth: Tokens.trackRow; Layout.preferredHeight: Tokens.trackRow; source: shared.cover; pixelSize: 96 }
            ColumnLayout {
                Layout.fillWidth: true; Layout.preferredWidth: 0; spacing: 0
                Label { Layout.fillWidth: true; text: shared.title; font.pixelSize: Tokens.textBase; elide: Text.ElideRight }
                Label { Layout.fillWidth: true; text: shared.caption; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight }
            }
        }
    }

    Pivot {
        x: Tokens.pageMargin; visible: page.loggedIn; current: page.pane; onActivated: key => page.pane = key
        items: [{ key: "messages", text: page.labelled("私信", page.counts.msg) }, { key: "comments", text: page.labelled("评论", page.counts.comment) },
                { key: "forwards", text: page.labelled("@我", page.counts.forward) }, { key: "notices", text: page.labelled("通知", page.counts.notice) }]
    }

    RowLayout {
        anchors.fill: parent; anchors.topMargin: Tokens.height10 + Tokens.space3; anchors.leftMargin: Tokens.pageMargin; anchors.bottomMargin: Tokens.space6
        spacing: Tokens.space6; visible: page.loggedIn && page.pane === "messages"

        AppListView {
            id: list
            Layout.preferredWidth: Math.round(Math.max(Tokens.measureMax, Math.min(Tokens.wideRow, page.width / 3))) + Tokens.pendantRoom
            Layout.leftMargin: -Tokens.pendantRoom; Layout.fillHeight: true; leftMargin: Tokens.pendantRoom; rightMargin: Tokens.space3; spacing: Tokens.space1
            model: conversationsFeed.model
            GrowingModel { id: conversationsFeed; values: page.conversations.items; keyOf: c => c.key }
            onAtYEndChanged: if (atYEnd) Source.moreInbox()
            footer: LinkText { visible: page.conversations.moreFailed; height: visible ? Tokens.height10 : 0; verticalAlignment: Text.AlignVCenter; parts: [{ text: "后面的没取到，点此重试", link: true }]; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); onActivated: Source.moreInbox() }
            delegate: PersonRow {
                required property int index
                readonly property var conversation: page.conversations.items[index] || ({ userId: 0, name: "", avatar: "", lastText: "", lastTime: 0, unread: 0 })
                width: ListView.view.width - ListView.view.leftMargin - ListView.view.rightMargin
                avatar: conversation.avatar; pendant: conversation.avatarPendant || ""; name: conversation.name
                detail: conversation.lastText; meta: Format.commentTime(conversation.lastTime); unread: conversation.unread; current: conversation.userId === page.peer
                onClicked: page.peer = conversation.userId
            }
            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent; width: parent.width; visible: list.count === 0; icon.name: "dialog-messages"
                text: Source.failure("inbox") ? "私信取不到，点此重试" : page.conversations.pending && Source.live ? "正在取回私信…" : "还没有私信"
                HoverHandler { enabled: Boolean(Source.failure("inbox")); cursorShape: Qt.PointingHandCursor }
                TapHandler { enabled: Boolean(Source.failure("inbox")); onTapped: Source.retryKey("inbox") }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: Tokens.space3; visible: page.peer > 0

            LinkText { Layout.rightMargin: Tokens.pageMargin; parts: page.peerItem ? [{ text: page.peerItem.name, link: true }] : []; font.pixelSize: Tokens.text2xl; font.weight: Font.Light; color: Kirigami.Theme.textColor; onActivated: Actions.openUser(page.peer) }

            AppListView {
                id: messages
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.leftMargin: -Tokens.pendantRoom
                leftMargin: Tokens.pendantRoom; rightMargin: Tokens.pageMargin; spacing: Tokens.space6; cacheBuffer: 1200
                verticalLayoutDirection: ListView.BottomToTop; model: threadFeed.model
                GrowingModel { id: threadFeed; values: page.thread.items; keyOf: m => m.key }
                onAtYBeginningChanged: if (atYBeginning && count > 0) Source.moreThread(page.thread)
                footer: LinkText { visible: page.thread.moreFailed; height: visible ? Tokens.height10 : 0; verticalAlignment: Text.AlignVCenter; parts: [{ text: "更早的消息没取到，点此重试", link: true }]; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); onActivated: Source.moreThread(page.thread) }
                delegate: RowLayout {
                    id: message
                    ListView.onPooled: { messageText.deselect(); Actions.clearFocusWithin(message); songTile.pooled = true; }
                    ListView.onReused: songTile.pooled = false
                    required property int index
                    readonly property var messageData: page.thread.items[index] || ({ fromName: "", fromAvatar: "", mine: false, time: 0, message: { kind: "", text: "" } })
                    width: ListView.view.width - ListView.view.leftMargin - ListView.view.rightMargin; spacing: Tokens.space3

                    PersonAvatar { Layout.alignment: Qt.AlignTop; implicitWidth: Tokens.height8; implicitHeight: Tokens.height8; name: message.messageData.fromName; source: message.messageData.fromAvatar; pendant: message.messageData.fromAvatarPendant || "" }
                    ColumnLayout {
                        Layout.fillWidth: true; Layout.alignment: Qt.AlignLeft | Qt.AlignTop; spacing: Tokens.space1
                        RowLayout {
                            spacing: Tokens.space2
                            Label { text: message.messageData.mine ? "我" : message.messageData.fromName; font.pixelSize: Tokens.textSm }
                            Label { text: Format.commentTime(message.messageData.time); font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                        }
                        TextEdit {
                            id: messageText; Layout.fillWidth: true; visible: text.length > 0; readOnly: true; selectByMouse: true
                            readonly property var shared: message.messageData.message[message.messageData.message.kind] || null
                            text: message.messageData.message.text !== (shared ? shared.name || shared.title || null : null) ? message.messageData.message.text : ""
                            font.pixelSize: Tokens.textBase; color: Kirigami.Theme.textColor; selectionColor: Kirigami.Theme.highlightColor; selectedTextColor: Kirigami.Theme.highlightedTextColor; wrapMode: Text.Wrap
                        }
                        Item {
                            readonly property var picture: message.messageData.message.image || null
                            Layout.fillWidth: true; implicitHeight: picture ? pictureTile.height : 0; visible: picture !== null
                            Image {
                                id: pictureTile; readonly property var picture: parent.picture
                                readonly property real naturalWidth: picture && picture.width > 0 ? picture.width : 240
                                readonly property real naturalHeight: picture && picture.height > 0 ? picture.height : naturalWidth
                                width: Math.min(parent.width, Tokens.measureMax, Math.min(naturalWidth, picture && picture.emojiGroupId > 0 ? 96 : 320))
                                height: width * naturalHeight / naturalWidth; source: picture ? picture.url : ""
                                sourceSize.width: width * 2; sourceSize.height: height * 2; fillMode: Image.PreserveAspectFit; asynchronous: true; smooth: true
                            }
                        }
                        Item {
                            readonly property var song: message.messageData.message.song || null
                            Layout.fillWidth: true; implicitHeight: songTile.height; visible: song !== null
                            TrackTile {
                                id: songTile; width: Math.min(parent.width, Tokens.measureMax); index: 0
                                modelData: parent.song || ({ id: 0, name: "", artist: "", dur: 0, fee: 0, cover: "" })
                                hangingMarker: false; current: parent.song !== null && parent.song.id === page.currentId; onActivated: Actions.play([parent.song], 0)
                            }
                        }
                        Item {
                            readonly property string kind: message.messageData.message.kind
                            readonly property var item: kind === "album" || kind === "playlist" || kind === "mv" ? message.messageData.message[kind] || null : null
                            Layout.fillWidth: true; implicitHeight: sharedTile.height; visible: item !== null
                            SharedItem {
                                id: sharedTile; readonly property var item: parent.item; readonly property string kind: parent.kind
                                width: Math.min(parent.width, Tokens.measureMax); cover: item ? item.cover : ""; title: item ? item.name : ""
                                caption: !item ? "" : kind === "playlist" ? "歌单" + (item.count > 0 ? "，" + item.count + " 首" : "") : (kind === "album" ? "专辑" : "MV") + (item.artist ? "，" + item.artist : "")
                                onClicked: kind === "album" ? Actions.openAlbum(item.id) : kind === "playlist" ? Actions.openPlaylist(item.id) : Actions.openMv(item.id)
                            }
                        }
                        Item {
                            readonly property bool invite: message.messageData.message.kind === "listen"
                            readonly property var card: message.messageData.message.card || message.messageData.message.listen || null
                            Layout.fillWidth: true; implicitHeight: cardTile.height; visible: card !== null
                            SharedItem {
                                id: cardTile; objectName: "messageCard"; readonly property var card: parent.card; readonly property bool invite: parent.invite
                                width: Math.min(parent.width, Tokens.measureMax); enabled: card !== null && (invite || Boolean(card.openKind) || Boolean(card.web))
                                cover: card ? card.cover : ""; title: card ? card.title : ""; caption: !card ? "" : invite ? "一起听，点击加入" : card.subtitle
                                onClicked: invite ? Actions.joinListen(card.roomId, card.inviterId) : card.openKind ? Actions.openLink(card.openKind, card.openId) : Qt.openUrlExternally(card.web)
                            }
                        }
                    }
                }
                LinkText { anchors.centerIn: parent; visible: messages.count === 0; parts: [{ text: page.thread.failed ? "对话没取到，点此重试" : page.thread.pending && Source.live ? "正在取回对话…" : "这段对话还没有消息", link: page.thread.failed }]; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); onActivated: Source.retryKey("inboxThread:" + page.peer) }
            }

            RowLayout {
                Layout.fillWidth: true; Layout.rightMargin: Tokens.pageMargin; spacing: Tokens.space2
                TextField { id: composer; objectName: "inboxComposer"; Layout.fillWidth: true; placeholderText: page.peerItem ? "发私信给 " + page.peerItem.name : "发私信"; font.pixelSize: Tokens.textBase; enabled: page.loggedIn; onAccepted: page.sendMessage(); onTextChanged: if (text.length === 0) page.sending = false }
                ToolButton { objectName: "inboxShareSong"; visible: page.currentId > 0; implicitWidth: Tokens.height8; implicitHeight: Tokens.height8; icon.name: "document-share"; icon.width: Tokens.iconSm; icon.height: Tokens.iconSm; enabled: page.loggedIn && !page.sending; ToolTip.text: "分享正在播放的歌曲"; ToolTip.visible: hovered; ToolTip.delay: 600; onClicked: page.shareCurrentSong() }
                Button { objectName: "inboxSend"; implicitHeight: Tokens.height8; flat: true; icon.name: "document-send"; text: "发送"; font.pixelSize: Tokens.textSm; enabled: page.loggedIn && !page.sending && composer.text.trim().length > 0; onClicked: page.sendMessage() }
            }
        }
    }

    AppListView {
        id: noticeList; visible: page.loggedIn && page.pane !== "messages"
        x: Tokens.pageMargin - Tokens.pendantRoom; y: Tokens.height10 + Tokens.space3
        width: Math.min(parent.width - 2 * Tokens.pageMargin, Tokens.measureMax + Tokens.space6 + Tokens.wideRow) + Tokens.pendantRoom
        height: parent.height - y - Tokens.space6; leftMargin: Tokens.pendantRoom; rightMargin: Tokens.space3; spacing: Tokens.space6; cacheBuffer: 1200; model: noticesFeed.model
        GrowingModel { id: noticesFeed; values: page.notices ? page.notices.items : []; keyOf: n => String(n.id) }
        onAtYEndChanged: if (atYEnd && page.notices && count > 0) Source.morePaged(page.notices)
        delegate: NoticeRow {
            id: notice; ListView.onPooled: Actions.clearFocusWithin(notice); required property int index
            readonly property var entry: page.notices ? page.notices.items[notice.index] || ({}) : ({})
            width: noticeList.width - noticeList.leftMargin - noticeList.rightMargin
            user: notice.entry.user || ({}); time: notice.entry.time || 0; text: notice.entry.content || notice.entry.message || notice.entry.text || ""
            quote: notice.entry.repliedContent || ""; resource: notice.entry.resource || null
        }
        footer: PagingFooter { width: noticeList.width - noticeList.leftMargin - noticeList.rightMargin; paging: page.notices ? { items: page.notices.items, more: page.notices.more, loading: false, failed: page.notices.moreFailed } : null; doneText: "没有更早的了"; onRetryRequested: Source.morePaged(page.notices) }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent; width: parent.width; visible: noticeList.count === 0; icon.name: page.notices && (page.notices.pending || page.notices.failed) ? "" : "notifications"
            text: page.notices && page.notices.pending ? "正在取回…" : page.notices && page.notices.failed ? "没取到" : ({ comments: "还没有人回复你的评论", forwards: "还没有人 @ 你", notices: "还没有通知" })[page.pane] || ""
            helpfulAction: Kirigami.Action { enabled: page.notices !== null && page.notices.failed; text: "重试"; icon.name: "view-refresh"; onTriggered: Source.retryKey(page.notices.key) }
        }
    }

    Kirigami.PlaceholderMessage { anchors.centerIn: parent; visible: !page.loggedIn; icon.name: "dialog-messages"; text: "登录后可以查看消息" }
}
