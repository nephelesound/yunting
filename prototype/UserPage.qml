// User profile page: fixed profile column + playlists/events/rank/follows/fans tabs.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

ScreenFrame {
    id: page
    property Flickable peopleView: null
    scroller: page.pane === "playlists" ? playlists : page.pane === "events" ? eventList : page.pane === "rank" ? rankList : page.peopleView
    kept: ["pane"]; background: PageAmbience { cover: page.user.avatar || "" }

    property real userId; property real currentId; property string pane: "playlists"; property string rankType: "week"
    readonly property var user: Source.user(page.userId)
    readonly property bool restricted: page.user.restricted === true
    readonly property bool own: page.userId > 0 && Source.account !== null && Source.account.id === page.userId
    readonly property var rank: Source.listenRank(page.rankType)
    readonly property var follows: Source.people("userFollows", page.userId)
    readonly property var fans: Source.people("userFolloweds", page.userId)
    readonly property var level: page.own ? Source.level : null
    readonly property var events: page.pane === "events" ? Source.events(page.userId) : null
    readonly property bool followed: page.user.followed === true
    readonly property bool mine: Source.account !== null && page.userId === Source.account.id
    heading: page.user.name || "用户"

    signal forwardEventRequested(var event); signal deleteEventRequested(var event)

    function load() {
        if (!(page.userId > 0)) return;
        if (page.pane === "rank" && page.own && Source.listenRank(page.rankType).pending) Source.need("listenRank:" + page.rankType);
        else if (page.pane === "follows" && page.follows.pending) Source.need("userFollows:" + page.userId);
        else if (page.pane === "fans" && page.fans.pending) Source.need("userFolloweds:" + page.userId);
    }
    function loadOwn() { if (page.own) { Source.need("listen:total"); Source.need("userLevel"); Source.need("notifications"); } }
    onPaneChanged: page.load(); onRankTypeChanged: page.load(); onOwnChanged: page.loadOwn()
    onUserIdChanged: { page.pane = "playlists"; page.load(); }
    Component.onCompleted: { page.load(); page.loadOwn(); }

    component PaneMessage: Kirigami.PlaceholderMessage {
        id: message
        property bool pending; property bool failed; property bool restricted
        property string restrictedText; property string retryKey; property string emptyText
        anchors.centerIn: parent; width: parent.width - Tokens.pageMargin
        text: message.restricted ? message.restrictedText : message.failed ? "没取到，点此重试" : message.pending && Source.live ? "正在取回…" : message.emptyText
        HoverHandler { enabled: message.failed && !message.restricted; cursorShape: Qt.PointingHandCursor }
        TapHandler { enabled: message.failed && !message.restricted; onTapped: Source.retryKey(message.retryKey) }
    }

    RowLayout {
        anchors.fill: parent; anchors.leftMargin: Tokens.pageMargin; spacing: Tokens.space6

        ColumnLayout {
            Layout.alignment: Qt.AlignTop; Layout.preferredWidth: Tokens.trackColumn; Layout.maximumWidth: Tokens.trackColumn; spacing: 0

            Item {
                readonly property bool framed: profilePendant.status === Image.Ready; property int pendantRetry: 0
                readonly property string pendantBase: page.user ? (page.user.avatarPendant || "") : ""
                readonly property string pendantSource: pendantBase.length === 0 ? "" : pendantRetry <= 0 ? pendantBase : pendantBase + (pendantBase.indexOf("?") >= 0 ? "&" : "?") + "_retry=" + pendantRetry
                onPendantBaseChanged: { pendantRetry = 0; profilePendantRetry.stop(); }
                Layout.preferredWidth: Tokens.trackColumn; Layout.preferredHeight: Tokens.trackColumn
                PersonAvatar { anchors.centerIn: parent; width: parent.framed ? parent.width / 1.5 : parent.width; height: width; decodeSize: 2 * Tokens.trackColumn; name: page.user.name; source: page.user.avatar }
                Image {
                    id: profilePendant; anchors.fill: parent; visible: status === Image.Ready; source: parent.pendantSource
                    sourceSize.width: 2 * width; sourceSize.height: 2 * height; fillMode: Image.PreserveAspectFit; asynchronous: true
                    onStatusChanged: if (status === Image.Error && parent.pendantRetry < 2) profilePendantRetry.restart()
                }
                Timer { id: profilePendantRetry; interval: 1500; onTriggered: if (profilePendant.status === Image.Error && parent.pendantRetry < 2) parent.pendantRetry++ }
            }

            RowLayout {
                Layout.fillWidth: true; Layout.topMargin: Tokens.space4; spacing: Tokens.space2
                Label { Layout.fillWidth: true; font.pixelSize: Tokens.text2xl; font.weight: Font.Light; elide: Text.ElideRight; text: page.user.name || (page.restricted ? "该用户设置了隐私" : Source.live ? "正在取回用户…" : "用户") }
                VipTag { Layout.alignment: Qt.AlignVCenter; level: page.user.vipLevel || "" }
                Tag { visible: (page.user.level || 0) > 0; text: "Lv." + page.user.level; muted: true; Layout.alignment: Qt.AlignVCenter }
            }

            Label {
                Layout.fillWidth: true; Layout.topMargin: Tokens.space2; visible: text.length > 0; text: page.user.signature
                font.pixelSize: Tokens.textSm; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineSm
                color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); wrapMode: Text.Wrap; maximumLineCount: 3; elide: Text.ElideRight
            }

            Facts {
                Layout.fillWidth: true; Layout.topMargin: Tokens.space4; onActivated: key => page.pane = key
                items: [{ value: Format.count(page.user.follows || 0), label: "关注", key: "follows" },
                        { value: Format.count(page.user.followeds || 0), label: "粉丝", key: "fans" },
                        { value: String(page.user.playlistCount || 0), label: "歌单", key: "playlists" }]
            }
            Facts {
                Layout.fillWidth: true; Layout.topMargin: Tokens.space2; visible: items.length > 0
                items: ((page.user.listenSongs || 0) > 0 ? [{ value: Format.count(page.user.listenSongs), label: "首累计听歌" }] : [])
                    .concat(page.own && Source.listenSeconds >= 3600 ? [{ value: Format.count(Math.round(Source.listenSeconds / 3600)), label: "小时听歌时长" }] : [])
            }
            Label { Layout.topMargin: Tokens.space4; visible: !page.own && page.followed; text: "已关注"; font.pixelSize: Tokens.textBase }
            Label {
                Layout.fillWidth: true; Layout.topMargin: Tokens.space2
                readonly property int songs: page.level ? page.level.nextPlayCount - page.level.nowPlayCount : 0
                readonly property int days: page.level ? page.level.nextLoginCount - page.level.nowLoginCount : 0
                visible: page.level !== null && (songs > 0 || days > 0)
                text: "再听 " + Math.max(0, songs) + " 首歌、登录 " + Math.max(0, days) + " 天升到 Lv." + ((page.level ? page.level.level : 0) + 1)
                font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); wrapMode: Text.Wrap
            }
            RowLayout {
                Layout.topMargin: Tokens.space4; visible: page.own; spacing: Tokens.space2
                LinkText { parts: [{ text: "私信", link: true }]; font.pixelSize: Tokens.textBase; color: Kirigami.Theme.textColor; onActivated: Actions.openInbox() }
                Label { visible: Source.unreadMessages > 0; text: Format.count(Source.unreadMessages) + " 条未读"; font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
            }
            LinkText { Layout.topMargin: Tokens.space2; visible: page.own; parts: [{ text: "退出登录…", link: true }]; font.pixelSize: Tokens.textBase; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); onActivated: Actions.logoutRequested() }
        }

        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: Tokens.space3

            Pivot {
                current: page.pane; onActivated: key => page.pane = key
                items: [{ key: "playlists", text: (page.user.playlistCount || 0) > 0 ? "歌单 " + page.user.playlistCount : "歌单" }, { key: "events", text: "动态" }]
                    .concat(page.own ? [{ key: "rank", text: "听歌排行" }] : [])
                    .concat([{ key: "follows", text: (page.user.follows || 0) > 0 ? "关注 " + Format.count(page.user.follows) : "关注" },
                             { key: "fans", text: (page.user.followeds || 0) > 0 ? "粉丝 " + Format.count(page.user.followeds) : "粉丝" }])
            }

            AppGridView {
                id: playlists; visible: page.pane === "playlists"; Layout.fillWidth: true; Layout.fillHeight: true
                readonly property int usable: width - Tokens.pageMargin
                readonly property int columns: Math.max(1, Math.floor((usable + Tokens.space4) / (Tokens.tileLg + Tokens.space4)))
                cellWidth: (usable + Tokens.space4) / columns; cellHeight: cellWidth - Tokens.space4 + Tokens.space2 + Tokens.height12 + Tokens.space4
                readonly property var cards: page.user.playlists || []
                bottomMargin: Tokens.space6; cacheBuffer: Math.ceil(2 * cellHeight); model: playlists.cards.length
                delegate: MediaTile {
                    required property int index
                    readonly property var modelData: playlists.cards[index] || ({ id: 0, name: "", cover: "", count: 0 })
                    width: playlists.cellWidth - Tokens.space4; title: modelData.name
                    caption: modelData.count > 0 ? modelData.count + " 首" : "空歌单"; cover: modelData.cover; onClicked: Actions.openPlaylist(modelData.id)
                }
                PaneMessage {
                    visible: playlists.count === 0; icon.name: "view-media-playlist"; pending: !page.restricted && (page.user.id <= 0 || page.user.name === "")
                    failed: page.user.failed === true && !page.restricted; restricted: page.restricted
                    restrictedText: "对方设置了隐私，无法查看公开歌单"; retryKey: "user:" + page.userId; emptyText: "还没有公开歌单"
                }
            }

            AppListView {
                id: eventList; visible: page.pane === "events"; Layout.fillWidth: true; Layout.fillHeight: true
                rightMargin: Tokens.pageMargin; bottomMargin: Tokens.space6; spacing: Tokens.space6; cacheBuffer: Math.round(height / 2); model: eventsFeed.model
                GrowingModel { id: eventsFeed; values: page.events ? page.events.items : []; keyOf: e => e.id }
                PageAhead { view: eventList; paging: page.events; onRequested: Source.morePaged(page.events) }

                delegate: ColumnLayout {
                    id: event
                    ListView.onPooled: { eventMenu.close(); Actions.clearFocusWithin(event); }
                    required property int index
                    readonly property var entry: page.events ? page.events.items[event.index] || ({}) : ({})
                    readonly property var resource: event.entry.resource || ({ kind: "other" })
                    width: eventList.width - eventList.rightMargin; spacing: Tokens.space2

                    RowLayout {
                        Layout.fillWidth: true; spacing: Tokens.space4
                        Label { Layout.fillWidth: true; text: event.entry.action || "动态"; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); elide: Text.ElideRight }
                        Label {
                            readonly property var level: page.mine && (event.entry.privacySetting || 0) !== 0 ? Source.eventPrivacyLevels.find(l => l.value === event.entry.privacySetting) : null
                            text: Format.commentTime(event.entry.time || 0) + (level ? " · " + level.text : "")
                            font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                        }
                        IconButton { visible: Source.account !== null && (event.entry.id || 0) > 0; implicitWidth: Tokens.height7; implicitHeight: Tokens.height7; icon.name: "overflow-menu"; text: "更多"; onClicked: eventMenu.popup(this, 0, height) }
                        Menu {
                            id: eventMenu
                            MenuItem { icon.name: "document-share"; text: "转发…"; onTriggered: page.forwardEventRequested(event.entry) }
                            Menu {
                                enabled: page.mine; title: "可见范围"; icon.name: "view-private"
                                Repeater {
                                    model: Source.eventPrivacyLevels
                                    delegate: MenuItem { required property var modelData; text: modelData.text; checkable: true; autoExclusive: true; checked: (event.entry.privacySetting || 0) === modelData.value; onTriggered: Source.setEventPrivacy(event.entry.id, modelData.value) }
                                }
                            }
                            MenuItem { visible: page.mine; height: visible ? implicitHeight : 0; icon.name: "edit-delete"; text: "删除动态…"; onTriggered: page.deleteEventRequested(event.entry) }
                        }
                    }
                    ListLabel { Layout.fillWidth: true; visible: text.length > 0; text: event.entry.text || ""; font.pixelSize: Tokens.textBase; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineBase; wrapMode: Text.Wrap }
                    ResourceRow {
                        Layout.fillWidth: true; Layout.leftMargin: -Tokens.space1; visible: event.resource.kind !== "other" && (event.resource.name || "").length > 0
                        enabled: Actions.canOpen(event.resource); aspect: event.resource.kind === "mv" || event.resource.kind === "video" ? 16 / 9 : 1
                        round: event.resource.kind === "artist"; cover: event.resource.cover || ""; title: event.resource.name || ""; detail: event.resource.artist || ""
                        onClicked: Actions.openResource(event.resource)
                    }
                    Label {
                        Layout.fillWidth: true
                        readonly property var counts: [(event.entry.likes || 0) > 0 ? Format.count(event.entry.likes) + " 赞" : "", (event.entry.comments || 0) > 0 ? Format.count(event.entry.comments) + " 评论" : ""]
                        visible: text.length > 0; text: counts.filter(s => s.length > 0).join("   "); font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                    }
                }
                footer: PagingFooter {
                    width: eventList.width - eventList.rightMargin; doneText: "没有更早的动态了"; onRetryRequested: Source.morePaged(page.events)
                    paging: page.events ? { items: page.events.items, more: page.events.more, loading: false, failed: page.events.moreFailed } : null
                }
                PaneMessage {
                    visible: eventList.count === 0; icon.name: "view-list-text"; pending: page.events !== null && page.events.pending
                    failed: page.events !== null && page.events.failed; restricted: page.events !== null && page.events.restricted
                    restrictedText: "对方设置了隐私，无法查看动态"; retryKey: page.events ? page.events.key : ""; emptyText: page.own ? "还没有发过动态" : "还没有动态"
                }
            }

            ColumnLayout {
                visible: page.pane === "rank"; Layout.fillWidth: true; Layout.fillHeight: true; spacing: Tokens.space3
                RowLayout {
                    Layout.rightMargin: Tokens.pageMargin; spacing: Tokens.space1
                    Pivot { items: [{ key: "week", text: "最近一周" }, { key: "month", text: "最近一月" }]; current: page.rankType; rowHeight: Tokens.height8; fontSize: Tokens.textBase; spacing: Tokens.space4; onActivated: key => page.rankType = key }
                    Item { Layout.fillWidth: true }
                    Label { visible: page.rank.songCount > 0; text: "听了 " + Format.count(page.rank.songCount) + " 首歌"; font.pixelSize: Tokens.textSm; font.features: { "tnum": 1 }; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                }
                AppListView {
                    id: rankList; Layout.fillWidth: true; Layout.fillHeight: true; rightMargin: Tokens.pageMargin; bottomMargin: Tokens.space6; spacing: Tokens.space2; model: page.rank.tracks
                    delegate: TrackTile { width: rankList.width - rankList.rightMargin; ranked: true; current: modelData.id === page.currentId; endText: modelData.plays > 0 ? Format.count(modelData.plays) + " 次" : ""; onActivated: index => Actions.play(page.rank.tracks, index) }
                    PaneMessage { visible: rankList.count === 0; icon.name: "view-media-chart"; pending: page.rank.pending; failed: page.rank.failed; retryKey: "listenRank:" + page.rankType; emptyText: page.rankType === "week" ? "最近一周还没有听歌记录" : "最近一月还没有听歌记录" }
                }
            }

            Repeater {
                model: [{ key: "follows", kind: "userFollows", empty: "还没有关注任何人", priv: "对方设置了隐私，无法查看关注列表" },
                        { key: "fans", kind: "userFolloweds", empty: "还没有粉丝", priv: "对方设置了隐私，无法查看粉丝列表" }]
                delegate: AppGridView {
                    id: people; required property var modelData
                    readonly property var list: people.modelData.key === "follows" ? page.follows : page.fans
                    visible: page.pane === people.modelData.key
                    onVisibleChanged: if (visible) page.peopleView = people; Component.onCompleted: if (visible) page.peopleView = people
                    Layout.fillWidth: true; Layout.fillHeight: true; Layout.leftMargin: -Tokens.pendantRoom; leftMargin: Tokens.pendantRoom
                    readonly property int usable: width - Tokens.pendantRoom - Tokens.pageMargin
                    readonly property int columns: Math.max(1, Math.floor((usable + Tokens.space4) / (Tokens.measureMax + Tokens.space4)))
                    cellWidth: (usable + Tokens.space4) / columns; cellHeight: Tokens.trackRow + Tokens.space2; bottomMargin: Tokens.space6; cacheBuffer: Math.ceil(6 * cellHeight); model: peopleFeed.model
                    GrowingModel { id: peopleFeed; values: people.list.items }
                    PageAhead { view: people; paging: people.list; onRequested: Source.morePeople(people.modelData.kind, people.list) }
                    footer: LinkText {
                        visible: people.list.moreFailed === true; height: visible ? Tokens.height10 : 0; verticalAlignment: Text.AlignVCenter
                        parts: [{ text: "后面的没取到，点此重试", link: true }]; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                        onActivated: Source.morePeople(people.modelData.kind, people.list)
                    }
                    delegate: PersonRow {
                        required property int index; readonly property var modelData: people.list.items[index] || ({ id: 0, avatar: "", name: "", signature: "" })
                        width: people.cellWidth - Tokens.space4; avatar: modelData.avatar; pendant: modelData.avatarPendant || ""
                        vipLevel: modelData.vipLevel || ""; name: modelData.name; detail: modelData.signature
                        tags: modelData.mutual ? [{ text: "互相关注", muted: true }] : []; onClicked: Actions.openUser(modelData.id)
                    }
                    PaneMessage {
                        objectName: "peopleMessage:" + people.modelData.key; visible: people.count === 0; icon.name: "system-users"
                        pending: people.list.pending === true; failed: people.list.failed === true; restricted: people.list.restricted === true
                        restrictedText: people.modelData.priv; retryKey: people.modelData.kind + ":" + page.userId; emptyText: people.modelData.empty
                    }
                }
            }
        }
    }
}
