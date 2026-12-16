// Application shell: top-level routing, player bar, dialogs, overlays, and C++/prototype backend wiring.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard

Kirigami.ApplicationWindow {
    id: root

    visible: true
    title: root.currentTrack ? root.currentTrack.name + " — " + root.currentTrack.artist : "云听"
    width: 1280; height: 800; minimumWidth: 800; minimumHeight: 680

    property string page: "home"
    property string listKey: "daily"
    property real mvId: 0
    property real userId: 0
    property string account: "personal"
    property string fixture: ""
    onFixtureChanged: root.applyFixture()
    property var backend: null

    LoggingCategory { id: logUi; name: "yunting.ui"; defaultLogLevel: LoggingCategory.Warning }

    readonly property bool loggedIn: root.account !== "anonymous" && Source.account != null
    readonly property bool vip: root.loggedIn && Source.account.vip
    readonly property var pivots: [{ key: "home", text: "推荐" }, { key: "mine", text: "我的" }, { key: "search", text: "搜索" }]

    SimEngine { id: simEngine }
    SimSession { id: simSession }

    property string listenState: "none"
    SimListenTogether { id: simListen; state: root.listenState }
    readonly property var listenRoom: root.backend ? root.backend.listenTogether : simListen
    readonly property string togetherText: {
        const me = Source.account ? Source.account.id : 0;
        const other = (root.listenRoom.users || []).find(u => u.userId !== me);
        return other ? "正在和 " + other.name + " 一起听" : "一起听：等好友加入";
    }
    ListenTogetherLink { id: listenLink; room: root.listenRoom; playback: playback }

    property real pendingListenInviteUid: 0
    function inviteListenFriend(userId, name) {
        if (!root.loggedIn) return root.requestLogin();
        if (userId <= 0) return;
        if (root.listenRoom.inRoom) {
            root.listenRoom.inviteUser(userId);
            return root.notify("正在邀请" + (name ? "「" + name + "」" : "好友") + "…");
        }
        root.pendingListenInviteUid = userId;
        root.listenRoom.createRoom();
        queuePanel.open();
        root.notify("正在创建一起听房间…");
    }
    Connections {
        target: root.listenRoom
        function onLeftRoom() { root.notify("一起听已结束"); }
        function onUserInvited(userId) { root.notify("邀请已发送"); }
        function onErrorChanged() {
            if (root.listenRoom.error.length > 0) { root.pendingListenInviteUid = 0; root.fail(root.listenRoom.error); }
        }
        function onStateChanged() {
            if (root.pendingListenInviteUid > 0 && root.listenRoom.inRoom) {
                const uid = root.pendingListenInviteUid; root.pendingListenInviteUid = 0;
                root.listenRoom.inviteUser(uid);
            }
        }
    }

    property bool downloadsFilled: false
    SimDownloads { id: simDownloads; filled: root.downloadsFilled }

    SimVoice { id: simVoice }
    property string voiceAt: ""
    onVoiceAtChanged: root.applyVoiceAt()
    function applyVoiceAt() {
        const at = root.voiceAt.lastIndexOf("@");
        if (root.backend || at < 0) return;
        const url = root.voiceAt.slice(0, at);
        if (simVoice.source !== url) simVoice.toggle(url);
        simVoice.position = Number(root.voiceAt.slice(at + 1));
        simVoice.frozen = true;
    }
    property var voicePausedTrack: null
    Binding { target: Voice.player; when: Voice.player !== null; property: "volume"; value: playback.engine.volume }
    Connections {
        target: Voice.player
        function onSourceChanged() {
            const engine = playback.engine;
            if (Voice.player.source !== "") {
                if (engine.playing && !root.listenRoom.inRoom) { root.voicePausedTrack = root.currentTrack; engine.playing = false; }
                return;
            }
            const paused = root.voicePausedTrack; root.voicePausedTrack = null;
            if (paused && paused === root.currentTrack && !engine.playing && !root.listenRoom.inRoom) engine.playing = true;
        }
    }
    Connections {
        target: playback.engine
        function onPlayingChanged() {
            if (playback.engine.playing && Voice.player && Voice.player.source !== "") { root.voicePausedTrack = null; Voice.stop(); }
        }
        function onFailed(reason) {
            console.warn(logUi, "playback failed:", root.currentTrack ? root.currentTrack.id : 0, reason);
            root.fail(reason);
        }
    }
    Connections {
        target: Source
        function onDownloadFinished(name) { root.notify("已下载" + Source.quoted(name)); }
        function onDownloadFailed(name, message) { root.fail("没能下载" + Source.quoted(name) + "：" + message); }
        function onCloudUploaded(name) { root.notify("已上传到云盘" + Source.quoted(name)); }
        function onCloudUploadFailed(name, message) { root.fail("没能上传" + Source.quoted(name) + "：" + message); }
        function onFmTracksChanged() { if (playback.origin === "fm") playback.append(Source.fmTracks); }
        function onHeartBatchChanged() {
            const want = root.heartWanted, batch = Source.heartBatch;
            if (!want || !batch || batch.seed !== want.seed) return;
            root.heartWanted = null;
            const track = playback.current;
            if (!want.entering) { if (playback.origin === "heart") playback.append(batch.tracks); }
            else if (track && track.id === want.seed && playback.origin === "liked")
                playback.requeue(batch.tracks.filter(t => t.id !== track.id), "heart");
        }
    }

    Playback {
        id: playback
        engine: root.backend ? root.backend.audio : simEngine
        holdAtEnd: listenLink.followingPairHost
        vip: root.vip
        onBlocked: (track, reason) => {
            if (reason === "paid") root.fail("「" + track.name + "」所在专辑需要单独购买");
            else if (reason === "unavailable") root.fail("「" + track.name + "」已下架或暂时没有版权，不能播放");
            else if (root.loggedIn) root.fail("「" + track.name + "」是 VIP 曲目，开通会员后可播放");
            else root.fail("「" + track.name + "」是 VIP 曲目，登录后可播放", "扫码登录", () => root.requestLogin());
        }
    }
    Connections {
        target: playback
        function onIndexChanged() {
            if (playback.index < playback.queue.length - 2) return;
            if (playback.origin === "fm") Source.moreFm();
            else if (playback.origin === "heart" && playback.current && !(root.heartWanted && root.heartWanted.seed === playback.current.id))
                root.wantHeart(playback.current.id, false);
        }
    }
    SmartQueue { id: smartQueue; player: playback; source: Source; persist: root.backend !== null }

    Connections {
        target: root.backend ? root.backend.mpris : null
        ignoreUnknownSignals: true
        function onNextRequested() { playback.next(); }
        function onPreviousRequested() { playback.previous(); }
        function onRaiseRequested() { root.show(); root.raise(); root.requestActivate(); }
    }
    Connections {
        target: root.backend && root.backend.tray ? root.backend.tray : null
        ignoreUnknownSignals: true
        function onNextRequested() { playback.next(); }
        function onPreviousRequested() { playback.previous(); }
        function onLikeToggleRequested() { Actions.toggleLike(root.currentTrack); }
        function onMiniRequested() { root.enterMini(); }
        function onDesktopLyricsToggleRequested() { root.desktopLyricsShown = !root.desktopLyricsShown; }
        function onDesktopLyricsLockToggleRequested() { desktopLyrics.locked = !desktopLyrics.locked; }
    }

    property bool quitting: false
    onClosing: close => { if (root.backend && root.backend.tray && !root.quitting) { close.accepted = false; root.hide(); } }
    Shortcut { sequence: StandardKey.Quit; onActivated: { root.quitting = true; Qt.quit(); } }

    readonly property var currentTrack: playback.current
    readonly property var queue: playback.queue
    readonly property real currentTrackId: root.currentTrack ? root.currentTrack.id : 0
    onCurrentTrackIdChanged: if (root.currentTrackId > 0) Source.need("lyricsNew:" + root.currentTrackId)

    Loader { active: root.backend !== null; sourceComponent: SessionState { window: root; player: playback } }

    property string nowPlayingPane: "lyrics"
    property string searchCollection: "artists"
    property string artistPane: "songs"
    property bool simulateOffline: false
    property bool simulateExpired: false
    onSimulateOfflineChanged: Source.simulateOffline = root.simulateOffline
    onSimulateExpiredChanged: Source.simulateExpired = root.simulateExpired

    function applyFixture() {
        Source.live = root.backend ? root.backend.store : null;
        Source.downloads = root.backend ? root.backend.downloads : simDownloads;
        Voice.player = root.backend ? root.backend.voice : simVoice;
        if (root.backend) return;
        if (!Source.snapshot) Source.snapshot = Qt.createComponent("Snapshot.qml").createObject(root);
        Source.snapshot.fixture = root.fixture;
        Source.snapshot.stage = root.account === "stage";
        playback.restore(Source.hotChart.tracks, 2);
        simEngine.position = Math.min(83, Math.floor(simEngine.duration / 2));
        simEngine.playing = true;
        root.applyVoiceAt();
    }

    function play(tracks, i, origin) { root.heartWanted = null; playback.play(tracks, i, origin); }
    function requestLogin() { loginDialog.open(); }
    function notify(message, timeout, actionText, action) { toast.show(message, timeout, actionText, action, false); }
    function fail(message, actionText, action) {
        toast.show(message, "long", actionText, action, true);
        if (!root.active && root.backend && root.backend.tray) root.backend.tray.notify(message);
    }
    Toast { id: toast; parent: root.overlay; anchors.fill: parent; z: 1 }
    Loader {
        id: aboutLoader; active: false
        sourceComponent: AboutWindow { diagnostics: root.backend && root.backend.diagnostics ? root.backend.diagnostics : null }
    }

    property string startOverlay: ""
    property string startPane: ""
    onStartPaneChanged: Qt.callLater(() => { const i = root.pageStack.currentItem; if (i && "pane" in i) i.pane = root.startPane; })
    property string loginState: "waiting"
    onStartOverlayChanged: root.openOverlay()

    QueuePanel {
        id: queuePanel; queue: playback.queue; currentIndex: playback.index; vip: root.vip
        smartEnabled: smartQueue.enabled
        onSmartToggled: enabled => smartQueue.enabled = enabled
        onActivated: index => playback.play(playback.queue, index)
        onNowPlayingRequested: { queuePanel.close(); if (root.page !== "nowplaying") root.toggleNowPlaying(); }
        onRemoveRequested: index => playback.remove(index)
        onClearRequested: playback.clearUpcoming()
        onMoveRequested: (from, to) => playback.move(from, to)
        room: root.loggedIn ? root.listenRoom : null
        onListenEndRequested: root.listenRoom.leaveRoom()
        onListenLinkCopied: root.notify("已复制邀请链接")
        onListenInviteRequested: (userId, name) => root.inviteListenFriend(userId, name)
    }

    LoginDialog { id: loginDialog; session: root.backend ? root.backend.session : simSession }
    ShareDialog { id: shareDialog; objectName: "shareDialog" }

    TrackMenu {
        id: trackMenu; player: playback; loggedIn: root.loggedIn
        onLoginRequested: root.requestLogin()
        onNewPlaylistRequested: track => root.askPlaylistName(0, "", track)
        onShareRequested: track => root.shareTrack(track)
        onAddRequested: (playlist, track) => { root.noteOnSuccess(playlist.id, "添加歌曲", "已添加到「" + playlist.name + "」"); Source.addToPlaylist(playlist.id, track.id); }
        onRemoveRequested: (playlistId, track) => { root.noteOnSuccess(playlistId, "移出歌单", "已从歌单移除「" + track.name + "」"); Source.removeFromPlaylist(playlistId, track.id); }
        onCopied: root.notify("已复制歌曲链接")
    }

    property var successNotes: ({})
    function noteOnSuccess(id, action, text) {
        const notes = Object.assign({}, root.successNotes);
        notes[id] = (notes[id] || []).concat([{ action: action, text: text }]);
        root.successNotes = notes;
    }
    function takeNote(match) {
        const notes = Object.assign({}, root.successNotes);
        for (const id in notes) {
            const i = notes[id].findIndex(match);
            if (i < 0) continue;
            const note = notes[id][i];
            notes[id] = notes[id].filter((_, k) => k !== i);
            if (notes[id].length === 0) delete notes[id];
            root.successNotes = notes;
            return note;
        }
        return null;
    }

    AppDialog {
        id: promptDialog
        property var cfg: ({}); property var onCommit: null
        readonly property string textValue: promptDialog.cfg.multiline ? promptArea.text : promptField.text
        function ask(cfg, onCommit) {
            promptDialog.cfg = cfg; promptDialog.onCommit = onCommit;
            const field = cfg.multiline ? promptArea : promptField;
            field.text = cfg.text || ""; promptDialog.open(); field.forceActiveFocus();
            if (cfg.selectAll) field.selectAll();
        }
        title: promptDialog.cfg.title || ""; acceptText: promptDialog.cfg.acceptText || "保存"; acceptIconName: promptDialog.cfg.acceptIconName || ""
        acceptEnabled: !promptDialog.cfg.required || promptDialog.textValue.trim().length > 0
        onAccepted: if (promptDialog.onCommit) promptDialog.onCommit(promptDialog.textValue.trim())
        FormCard.FormTextFieldDelegate {
            id: promptField; visible: !promptDialog.cfg.multiline
            label: promptDialog.cfg.label || ""; placeholderText: promptDialog.cfg.placeholder || ""; maximumLength: promptDialog.cfg.maxLength || 32767
            onAccepted: if (promptDialog.acceptEnabled) promptDialog.accept()
        }
        FormCard.FormTextAreaDelegate {
            id: promptArea; visible: !!promptDialog.cfg.multiline
            label: promptDialog.cfg.label || ""; placeholderText: promptDialog.cfg.placeholder || ""
        }
    }
    AppDialog {
        id: confirmDialog
        property var cfg: ({}); property var onCommit: null
        function ask(cfg, onCommit) { confirmDialog.cfg = cfg; confirmDialog.onCommit = onCommit; confirmDialog.open(); }
        title: confirmDialog.cfg.title || ""; message: confirmDialog.cfg.message || ""; acceptText: confirmDialog.cfg.acceptText || "确定"
        acceptIconName: confirmDialog.cfg.acceptIconName || ""; acceptIconSource: confirmDialog.cfg.acceptIconSource || ""
        onAccepted: if (confirmDialog.onCommit) confirmDialog.onCommit()
    }
    function askJoinListen() { promptDialog.ask({ title: "加入一起听", acceptText: "加入", label: "好友发来的链接", placeholder: "粘贴一起听链接或房间号", required: true }, text => root.listenRoom.joinRoom(text)); }
    function askPlaylistName(id, name, track) {
        promptDialog.ask({ title: id > 0 ? "重命名歌单" : "新建歌单", acceptText: id > 0 ? "重命名" : "创建", label: "歌单名称", text: name || "", maxLength: 40, required: true, selectAll: true }, val => {
            if (id > 0) { root.noteOnSuccess(id, "重命名歌单", "已重命名为「" + val + "」"); Source.renamePlaylist(id, val); }
            else { root.trackForNewPlaylist = track; Source.createPlaylist(val); }
        });
    }
    function askPlaylistDescription(id, description) {
        promptDialog.ask({ title: "编辑歌单简介", acceptText: "保存", label: "简介", placeholder: "介绍一下这个歌单", text: description || "", multiline: true }, text => {
            root.noteOnSuccess(id, "更新歌单描述", "已更新歌单简介"); Source.setPlaylistDescription(id, text);
        });
    }
    function askForwardEvent(event) {
        promptDialog.ask({ title: "转发动态", acceptText: "转发", acceptIconName: "document-share", label: "说点什么", placeholder: "可以不写", maxLength: 140 },
                         text => Source.forwardEvent(event, text));
    }
    function askDeleteEvent(event) {
        const text = event ? (event.text || (event.resource && event.resource.name) || "") : "";
        const excerpt = text.length > 30 ? text.slice(0, 30) + "…" : text;
        confirmDialog.ask({ title: "删除动态", acceptText: "删除", acceptIconName: "edit-delete",
                            message: (excerpt ? "删除「" + excerpt + "」？" : "删除这条动态？") + "删除后无法恢复。" }, () => Source.deleteEvent(event.id));
    }
    function askDeletePlaylist(id, name) {
        confirmDialog.ask({ title: "删除歌单", acceptText: "删除", acceptIconName: "edit-delete",
                            message: "删除「" + name + "」？歌单里的歌不会从网易云消失，但这个歌单无法恢复。" }, () => {
            root.noteOnSuccess(id, "删除歌单", "已删除歌单「" + name + "」"); Source.deletePlaylist(id);
            if (root.page === "list" && root.listKey === "playlist:" + id) root.goBack();
        });
    }
    function askLogout() {
        confirmDialog.ask({ title: "退出登录", acceptText: "退出登录", acceptIconSource: Tokens.logoutIcon,
                            message: "退出后个人推荐、红心与歌单都会隐藏，下次需要重新扫码登录。" }, () => { Source.logout(); root.switchPivot("home"); });
    }

    AppDialog {
        id: importDialog
        function ask() { importName.text = ""; importText.text = ""; importDialog.open(); importText.forceActiveFocus(); }
        title: "导入歌单"; acceptText: "导入"; acceptEnabled: importText.text.trim().length > 0
        onAccepted: Source.importPlaylist(importText.text, importName.text.trim())
        FormCard.FormTextAreaDelegate { id: importText; label: "歌曲"; placeholderText: "每行一首：歌名 - 歌手，例如\n晴天 - 周杰伦\n夜空中最亮的星 - 逃跑计划\n也可以每行粘贴一个其他平台的歌单链接" }
        FormCard.FormTextFieldDelegate { id: importName; label: "歌单名称"; placeholderText: "不填时自动命名"; maximumLength: 40 }
    }

    AppDialog {
        id: tagsDialog
        property real playlistId; property var chosen: []; readonly property int limit: 3
        function ask(id, tags) { tagsDialog.playlistId = id; tagsDialog.chosen = (tags || []).slice(0, tagsDialog.limit); tagsDialog.open(); }
        function toggle(tag) { tagsDialog.chosen = tagsDialog.chosen.indexOf(tag) >= 0 ? tagsDialog.chosen.filter(t => t !== tag) : tagsDialog.chosen.concat([tag]); }
        title: "编辑歌单标签"; acceptText: "保存"
        message: tagsDialog.chosen.length > 0 ? "已选 " + tagsDialog.chosen.length + " / " + tagsDialog.limit + "：" + tagsDialog.chosen.join("、") : "最多选 " + tagsDialog.limit + " 个"
        onAccepted: {
            root.noteOnSuccess(tagsDialog.playlistId, "更新歌单标签", tagsDialog.chosen.length > 0 ? "已更新歌单标签" : "已清除歌单标签");
            Source.setPlaylistTags(tagsDialog.playlistId, tagsDialog.chosen);
        }
        Label { visible: Source.playlistCatalogue.length === 0; Layout.fillWidth: true; Layout.margins: Tokens.space3; text: "正在取回标签…"; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
        Repeater {
            model: Source.playlistCatalogue
            delegate: ColumnLayout {
                id: tagGroup; required property var modelData
                Layout.fillWidth: true; Layout.leftMargin: Tokens.space3; Layout.rightMargin: Tokens.space3; Layout.bottomMargin: Tokens.space4; spacing: Tokens.space2
                Label { text: tagGroup.modelData.name; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
                Flow {
                    Layout.fillWidth: true; spacing: Tokens.space2
                    Repeater {
                        model: tagGroup.modelData.tags
                        delegate: Kirigami.Chip {
                            id: tagChip; required property string modelData; text: tagChip.modelData; closable: false; checkable: true
                            enabled: tagChip.checked || tagsDialog.chosen.length < tagsDialog.limit
                            Binding on checked { value: tagsDialog.chosen.indexOf(tagChip.modelData) >= 0 }
                            onClicked: tagsDialog.toggle(tagChip.modelData)
                        }
                    }
                }
            }
        }
    }

    property var trackForNewPlaylist: null
    Connections {
        target: root.backend ? root.backend.store : null
        ignoreUnknownSignals: true
        function onLikeFailed(songId, liked, message) { console.warn(logUi, "like failed:", songId, liked ? "on" : "off", message); root.fail((liked ? "没能加上红心：" : "没能取消红心：") + message); }
        function onCommentActionSucceeded(action, commentId) { if (action.endsWith("抱一抱")) root.notify("已抱一抱"); }
        function onCommentActionFailed(action, commentId, message) { root.fail((action.endsWith("抱一抱") ? "没能抱一抱" : action + "失败") + "：" + message); }
        function onEventActionSucceeded(action, eventId) { root.notify(({ "转发动态": "已转发", "删除动态": "已删除动态", "修改动态可见性": "已修改可见范围" })[action] || action + "完成"); }
        function onEventActionFailed(action, eventId, message) { root.fail(action + "失败：" + message); }
        function onPlaylistImportStarted(taskId) { root.notify("已开始导入，匹配完成后歌单会出现在「我的」", "long"); }
        function onPlaylistCreated(id, name) {
            if (root.trackForNewPlaylist) {
                root.noteOnSuccess(id, "添加歌曲", "已创建歌单「" + name + "」，并加入「" + root.trackForNewPlaylist.name + "」");
                Source.addToPlaylist(id, root.trackForNewPlaylist.id); root.trackForNewPlaylist = null;
            } else root.notify("已创建歌单「" + name + "」");
        }
        function onPlaylistChanged(id) {
            const queued = root.successNotes[id]; if (!queued) return;
            const notes = Object.assign({}, root.successNotes); notes[id] = queued.slice(1);
            if (notes[id].length === 0) delete notes[id];
            root.successNotes = notes; root.notify(queued[0].text);
        }
        function onFollowFailed(action, message) { root.fail(action + "失败：" + message); }
        function onCommentLikeFailed(kind, ownerId, commentId, message) { root.fail("评论点赞失败：" + message); }
        function onInboxMessageSent(userId) { root.notify("私信已发送"); }
        function onInboxMessageFailed(userId, message) { root.fail("私信发送失败：" + message); }
        function onRequestRestricted(key, message) { Source.markRequestRestricted(key, message); }
        function onRequestFailed(key, message) {
            if (key.startsWith("lyricsNew:")) return;
            Source.markRequestFailed(key, message);
            if (root.heartWanted && key === "heart:from:" + root.heartWanted.seed) {
                const entering = root.heartWanted.entering; root.heartWanted = null;
                if (entering) root.fail("没能进入心动模式：" + message);
                return;
            }
            if (key === "song:" + root.linkedSongId) { root.linkedSongId = 0; return root.fail("这首歌没打开：" + message); }
            console.warn(logUi, "request failed:", key.split(":")[0], message);
        }
        function onPlaylistActionFailed(action, message) {
            console.warn(logUi, "playlist action failed:", action, message);
            root.takeNote(note => note.action === action);
            if (action === "创建歌单") root.trackForNewPlaylist = null;
            root.fail(message);
        }
    }

    function openOverlay() {
        const shown = () => Source.list(root.listKey);
        const actions = {
            flight: () => Qt.callLater(() => { root.toggleNowPlaying(); flightProbe.start(); }),
            trackmenu: () => { trackMenu.track = shown().tracks[0]; trackMenu.context = {}; trackMenu.popup(root.width - Tokens.pageMargin - trackMenu.implicitWidth, Tokens.height12 * 3); },
            queue: () => queuePanel.open(),
            endlisten: () => { queuePanel.open(); queuePanel.confirmingEnd = true; },
            equalizer: () => playerBar.openEqualizer(),
            listen: () => Qt.callLater(() => playerBar.openListenPopup()),
            cloudupload: () => { Source.cloudUpload = { name: "我想要两颗西柚（Live）- 2023 网易云音乐年度盛典现场版.flac", sent: 47, total: 100 }; },
            quality: () => Qt.callLater(() => playerBar.openQualityMenu()),
            fullscreen: () => { root.fullscreenShown = true; },
            share: () => Qt.callLater(() => root.shareTrack(root.currentTrack || shown().tracks[0])),
            reorder: () => Qt.callLater(() => { (root.pageStack.currentItem as PlaylistsPage).reordering = true; }),
            suggest: () => Qt.callLater(() => (root.pageStack.currentItem as SearchPage).showSuggestions()),
            join: () => root.askJoinListen(),
            tags: () => Qt.callLater(() => tagsDialog.ask(shown().listId || 0, shown().tags || [])),
            "import": () => Qt.callLater(() => importDialog.ask()),
            rename: () => Qt.callLater(() => root.askPlaylistName(shown().listId || 0, shown().heading || "", null)),
            "delete": () => Qt.callLater(() => root.askDeletePlaylist(shown().listId || 0, shown().heading || "")),
            logout: () => root.askLogout(),
            describe: () => Qt.callLater(() => root.askPlaylistDescription(shown().listId || 0, shown().description || "")),
            login: () => { loginDialog.open(); simSession.state = root.loginState; },
        };
        if (actions[root.startOverlay]) actions[root.startOverlay]();
    }

    property var history: []
    readonly property int maxHistory: 64
    readonly property var pageNames: ({ home: "推荐", mine: "我的", search: "搜索", charts: "发现", playlists: "全部歌单",
                                        saved: "全部收藏", nowplaying: "正在播放", mv: "MV", user: "用户", inbox: "消息" })
    readonly property string parentName: {
        const prev = root.history[root.history.length - 1];
        if (!prev) return "推荐";
        if (prev.page === "nowplaying" && root.currentTrack) return root.currentTrack.name;
        return prev.title || root.pageNames[prev.page] || "推荐";
    }

    Connections {
        target: Actions
        function onPlayRequested(tracks, index) { root.play(tracks, index); }
        function onPlayNowRequested(track) { root.playNow(track); }
        function onInboxRequested() { root.open("inbox"); }
        function onLinkRequested(kind, id) { root.openLink(kind, id); }
        function onListenJoinRequested(roomId, inviterId) { root.listenRoom.joinRoom(roomId, inviterId); }
        function onAboutRequested() { aboutLoader.active = true; const w = aboutLoader.item as AboutWindow; w.show(); w.raise(); w.requestActivate(); }
        function onArtistRequested(id) { root.open("artist", "artist:" + id); }
        function onAlbumRequested(id) { root.open("list", "album:" + id); }
        function onRadioRequested(id) { root.open("list", "radio:" + id); }
        function onMvRequested(id) { root.voicePausedTrack = null; Voice.stop(); playback.engine.playing = false; root.open("mv", "", { mvId: id }); }
        function onUserRequested(id) { root.open("user", "", { userId: id }); }
        function onPlaylistRequested(id) { root.open("list", id === Source.d.playlist.id ? "hot" : "playlist:" + id); }
        function onTrackMenuRequested(track, context) { trackMenu.show(track, context); }
        function onLogoutRequested() { root.askLogout(); }
        function onPlaylistMenuRequested(playlist) { playlistMenu.playlist = playlist; playlistMenu.popup(); }
        function onNewPlaylistRequested() { root.askPlaylistName(0, "", null); }
        function onImportPlaylistRequested() { importDialog.ask(); }
        function onLikeToggleRequested(track) {
            if (!root.loggedIn) return root.notify("红心会同步到你的网易云账号，登录后可用", "long", "扫码登录", () => root.requestLogin());
            Source.setLiked(track.id, !Source.isLiked(track.id));
        }
    }

    function playNow(track) {
        if (root.page === "mv") root.goBack();
        playback.playNext(track);
        playback.play(playback.queue, playback.queue.findIndex(t => t.id === track.id));
    }
    property real linkedSongId: 0; property real linkedAt: 0; property real linkedOver: 0
    readonly property var linkedSong: root.linkedSongId > 0 ? Source.song(root.linkedSongId) : null
    onLinkedSongChanged: if (root.linkedSong) Qt.callLater(root.playLinkedSong)
    function playLinkedSong() {
        const track = root.linkedSong; if (!track) return;
        root.linkedSongId = 0;
        const playingId = root.currentTrack ? root.currentTrack.id : 0;
        if (Date.now() - root.linkedAt > 10000 || playingId !== root.linkedOver)
            return root.notify("链接里的《" + track.name + "》取到了", "long", "播放", () => root.playNow(track));
        root.playNow(track);
    }
    function openLink(kind, id) {
        if (kind === "song") {
            root.linkedAt = Date.now(); root.linkedOver = root.currentTrack ? root.currentTrack.id : 0; root.linkedSongId = id;
            if (Source.failure("song:" + id)) Source.retryKey("song:" + id);
        } else {
            const fn = { playlist: Actions.playlistRequested, album: Actions.albumRequested, artist: Actions.artistRequested,
                         user: Actions.userRequested, mv: Actions.mvRequested }[kind];
            if (fn) fn(id);
        }
    }
    Connections {
        target: root.backend ? root.backend.links : null
        function onOpened(kind, id) { root.openLink(kind, id); }
        function onFailed(message) { root.fail(message); }
        function onClipboardOffered(text) { root.notify("剪贴板里有网易云音乐的链接", "long", "打开", () => root.backend.links.open(text)); }
    }

    Menu {
        id: playlistMenu
        property var playlist: ({ id: 0, name: "" })
        readonly property var mine: Source.myPlaylists.find(pl => pl.id === playlistMenu.playlist.id)
        readonly property bool owned: playlistMenu.mine !== undefined && playlistMenu.mine.owned
        readonly property bool subscribed: playlistMenu.mine !== undefined && !playlistMenu.mine.owned
        readonly property bool editable: playlistMenu.owned && playlistMenu.playlist.id !== (Source.pe.liked.id || 0)
        MenuItem { icon.name: "view-media-playlist"; text: "打开"; onTriggered: Actions.openPlaylist(playlistMenu.playlist.id) }
        MenuSeparator {}
        MenuItem { visible: playlistMenu.editable; height: visible ? implicitHeight : 0; icon.name: "edit-rename"; text: "重命名…"; onTriggered: root.askPlaylistName(playlistMenu.playlist.id, playlistMenu.playlist.name, null) }
        MenuItem { visible: playlistMenu.editable; height: visible ? implicitHeight : 0; icon.name: "edit-delete"; text: "删除歌单…"; onTriggered: root.askDeletePlaylist(playlistMenu.playlist.id, playlistMenu.playlist.name) }
        MenuItem {
            visible: !playlistMenu.owned; height: visible ? implicitHeight : 0
            icon.name: playlistMenu.subscribed ? "bookmark-remove" : "bookmark-new"
            text: playlistMenu.subscribed ? "取消收藏" : "收藏歌单"
            onTriggered: {
                if (!root.loggedIn) return root.requestLogin();
                const subscribe = !playlistMenu.subscribed;
                root.noteOnSuccess(playlistMenu.playlist.id, subscribe ? "收藏歌单" : "取消收藏歌单", (subscribe ? "已收藏「" : "已取消收藏「") + playlistMenu.playlist.name + "」");
                Source.setPlaylistSubscribed(playlistMenu.playlist, subscribe);
            }
        }
    }

    function sameRoute(page, listKey, mvId, userId) { return page === root.page && listKey === root.listKey && mvId === root.mvId && userId === root.userId; }
    function open(page, listKey, ids) {
        const next = Object.assign({ listKey: listKey || root.listKey, mvId: root.mvId, userId: root.userId }, ids || {});
        if (root.sameRoute(page, next.listKey, next.mvId, next.userId)) return;
        let h = root.history.concat([{ page: root.page, listKey: root.listKey, mvId: root.mvId, userId: root.userId,
                                       title: root.currentTitle(), view: root.saveCurrentView() }]);
        if (h.length > root.maxHistory) h = h.slice(h.length - root.maxHistory);
        root.history = h; root.goTo(page, next);
    }
    function goTo(page, route) {
        const samePage = page === root.page;
        root.listKey = route.listKey; root.mvId = route.mvId || 0; root.userId = route.userId || 0; root.page = page;
        if (samePage) root.showPage();
    }
    function goBack() {
        if (root.history.length === 0) { if (root.pivotKeys.indexOf(root.page) < 0) root.switchPivot("home"); return; }
        const prev = root.history[root.history.length - 1]; root.history = root.history.slice(0, -1);
        root.goTo(prev.page, prev); root.restoreCurrentView(prev.view);
    }
    property var pivotViews: ({})
    readonly property var pivotKeys: ["home", "mine", "search"]
    function saveCurrentView() {
        const item = pageStack.currentItem as ScreenFrame, view = item ? item.saveView() : null;
        if (view && root.pivotKeys.indexOf(root.page) >= 0) {
            const views = Object.assign({}, root.pivotViews); views[root.page] = view; root.pivotViews = views;
        }
        return view;
    }
    function restoreCurrentView(view) { const item = pageStack.currentItem as ScreenFrame; if (item) item.restoreView(view); }
    function currentTitle() { const item = pageStack.currentItem as ScreenFrame; return item && item.heading ? item.heading : (root.pageNames[root.page] || "推荐"); }
    function switchPivot(key) {
        if (root.page === key && root.history.length === 0) return;
        root.saveCurrentView(); root.history = []; root.page = key; root.restoreCurrentView(root.pivotViews[key]);
    }

    function sceneRect(item) {
        if (!item || !item.visible) return { x: 0, y: 0, width: 0, height: 0 };
        const p = item.mapToItem(null, 0, 0); return { x: p.x, y: p.y, width: item.width, height: item.height };
    }
    function toggleNowPlaying() {
        const cover = root.currentTrack ? Source.sized(root.currentTrack.cover, 560) : "";
        if (root.page === "nowplaying") {
            const view = root.nowPlayingView(), from = root.sceneRect(view ? view.coverItem : null);
            root.goBack(); coverFlight.fly(cover, from, root.sceneRect(playerBar.coverItem), null); return;
        }
        const from = root.sceneRect(playerBar.coverItem); root.open("nowplaying");
        flightWait.source = cover; flightWait.from = from; flightWait.tries = 0; flightWait.restart();
    }
    function openComments() {
        if (!root.currentTrack) return;
        if (root.page !== "nowplaying") root.toggleNowPlaying();
        const page = root.pageStack.currentItem as NowPlayingPage;
        if (page) page.pane = "comments";
    }
    function nowPlayingView(): NowPlayingPage {
        const page = root.pageStack.currentItem as NowPlayingPage;
        return root.page === "nowplaying" && page && page.coverItem ? page : null;
    }
    Timer {
        id: flightProbe; interval: 2000
        onTriggered: {
            const page = root.nowPlayingView();
            console.warn(logUi, "cover flight from", JSON.stringify(root.sceneRect(playerBar.coverItem)),
                         "to", JSON.stringify(root.sceneRect(page ? page.coverItem : null)),
                         "cover shown:", page !== null && !page.coverHidden, "tries:", flightWait.tries);
        }
    }
    Timer {
        id: flightWait; property string source; property var from; property int tries; interval: 16; repeat: true
        onTriggered: {
            const page = root.nowPlayingView(); if (!page) return flightWait.stop();
            page.coverHidden = true; const to = root.sceneRect(page.coverItem);
            if (to.width > 0 || ++flightWait.tries >= 10) {
                flightWait.stop(); coverFlight.fly(flightWait.source, flightWait.from, to, () => page.coverHidden = false);
            }
        }
    }

    property bool desktopLyricsShown: false
    Binding { when: root.backend !== null && root.backend.tray !== undefined; target: root.backend ? root.backend.tray : null; property: "desktopLyricsShown"; value: root.desktopLyricsShown }
    Binding { when: root.backend !== null && root.backend.tray !== undefined; target: root.backend ? root.backend.tray : null; property: "desktopLyricsLocked"; value: desktopLyrics.locked }
    Binding { when: root.backend !== null && root.backend.tray !== undefined; target: root.backend ? root.backend.tray : null; property: "liked"; value: root.currentTrack !== null && Source.isLiked(root.currentTrack.id) }

    property bool videoPlaying: false
    Binding { target: root.backend ? root.backend.power : null; property: "keepScreenOn"; value: root.videoPlaying; when: target !== null }
    property bool fullscreenShown: false
    property int fullscreenReturnVisibility: Window.Windowed
    function setFullscreen(on) {
        if (on === root.fullscreenShown) return;
        if (on) { root.fullscreenReturnVisibility = root.visibility; root.fullscreenShown = true; root.showFullScreen(); }
        else { root.fullscreenShown = false; if (root.fullscreenReturnVisibility === Window.Maximized) root.showMaximized(); else root.showNormal(); }
    }
    LyricTimeline {
        id: lyrics
        readonly property bool pageShown: root.visible && root.visibility !== Window.Minimized && !root.fullscreenShown && root.nowPlayingView()?.pane === "lyrics"
        track: root.currentTrack; playing: playback.engine.playing
        elapsed: lyrics.pageShown || desktopLyrics.visible || miniPlayer.visible ? playback.engine.position : 0
        animate: desktopLyrics.visible || (lyrics.pageShown && lyrics.timed)
    }
    DesktopLyrics {
        id: desktopLyrics; visible: root.desktopLyricsShown; timeline: lyrics; persist: root.backend !== null
        layerShell: root.backend && root.backend.layerShell ? root.backend.layerShell : null
        onCloseRequested: root.desktopLyricsShown = false
    }
    FullscreenCover {
        id: fullscreenCover; parent: Overlay.overlay; anchors.fill: parent; visible: root.fullscreenShown
        track: root.currentTrack; playing: playback.engine.playing; elapsed: fullscreenCover.visible ? playback.engine.position : 0
        onCloseRequested: root.setFullscreen(false); onToggleRequested: playback.engine.toggle()
        onPreviousRequested: playback.previous(); onNextRequested: playback.next()
    }
    MiniPlayer {
        id: miniPlayer; track: root.currentTrack; playing: playback.engine.playing
        line: miniPlayer.visible ? lyrics.current : null; elapsed: miniPlayer.visible ? lyrics.elapsed : 0; volume: playback.engine.volume
        liked: root.currentTrack !== null && Source.isLiked(root.currentTrack.id)
        onVolumeRequested: v => { playback.engine.volume = v; playback.engine.muted = false; }
        onPlayPauseRequested: playback.engine.toggle(); onPreviousRequested: playback.previous(); onNextRequested: playback.next()
        onLikeToggled: Actions.toggleLike(root.currentTrack); onExpandRequested: root.leaveMini()
    }
    function enterMini() { miniPlayer.show(); root.hide(); }
    function leaveMini() { miniPlayer.hide(); root.show(); root.raise(); root.requestActivate(); }
    CoverFlight { id: coverFlight; parent: Overlay.overlay; anchors.fill: parent }

    function shareTrack(track) {
        if (!track) return;
        shareDialog.shareTitle = track.name; shareDialog.shareSubtitle = track.artist; shareDialog.shareUrl = Source.shareUrl("song", track.id);
        shareDialog.shareText = "分享歌曲" + Source.quoted(track.name) + " - " + track.artist;
        shareDialog.cover = track.cover; shareDialog.trackId = track.id; shareDialog.open();
    }
    function shareList(kind, id, title, cover) {
        if (!id) return;
        shareDialog.shareTitle = title; shareDialog.shareSubtitle = kind === "album" ? "专辑" : "歌单"; shareDialog.shareUrl = Source.shareUrl(kind, id);
        shareDialog.shareText = "分享" + shareDialog.shareSubtitle + Source.quoted(title);
        shareDialog.cover = cover; shareDialog.trackId = 0; shareDialog.open();
    }

    function openEntry(key) {
        if (key === "charts") root.open("charts");
        else if (key === "fm") root.startStream("fm", Source.fmTracks);
        else if (!root.loggedIn && key !== "similar") root.requestLogin();
        else if (key === "heart") root.startStream("heart", Source.heartTracks);
        else root.open("list", key);
    }
    function startStream(origin, tracks) {
        if (tracks.length === 0) return;
        root.heartWanted = null;
        if (origin === "heart") playback.mode = 0;
        playback.play(tracks, 0, origin); root.open("nowplaying");
    }
    property var heartWanted: null
    function wantHeart(seed, entering) { root.heartWanted = { seed: seed, entering: entering }; Source.heartFrom(seed, entering); }
    function setHeartMode(on) {
        const track = playback.current; if (!track) return;
        playback.mode = 0;
        if (on) root.wantHeart(track.id, true);
        else { root.heartWanted = null; playback.requeue(Source.tracksFor("liked"), "liked"); }
    }

    Shortcut { sequence: "Space"; onActivated: playback.engine.toggle() }
    Shortcut { sequence: "Left"; onActivated: playback.engine.seek(playback.engine.position - 5) }
    Shortcut { sequence: "Right"; onActivated: playback.engine.seek(playback.engine.position + 5) }
    Shortcut { sequence: "Ctrl+Left"; onActivated: playback.previous() }
    Shortcut { sequence: "Ctrl+Right"; onActivated: playback.next() }
    Shortcut { sequences: [StandardKey.Find]; enabled: !(root.pageStack.currentItem as ScreenFrame)?.findsInPage; onActivated: root.switchPivot("search") }
    Shortcut { sequences: ["Esc", StandardKey.Back]; onActivated: if (root.fullscreenShown) root.setFullscreen(false); else root.goBack() }
    Shortcut { sequence: "Ctrl+L"; onActivated: root.toggleNowPlaying() }
    Shortcut { sequence: "F11"; onActivated: root.setFullscreen(!root.fullscreenShown) }
    TapHandler { acceptedButtons: Qt.BackButton; onTapped: root.goBack() }

    property string searchQuery: ""
    readonly property var pages: ({ home: homePage, mine: root.loggedIn ? minePage : placeholderPage, search: searchPage,
                                    charts: chartsPage, list: listPage, artist: artistPage, playlists: playlistsPage,
                                    saved: savedPage, nowplaying: nowPlayingPage, mv: mvPage, user: userPage, inbox: inboxPage })
    onPageChanged: root.showPage()
    function showPage() {
        const params = {};
        if (root.page === "list") params.listKey = root.listKey;
        else if (root.page === "artist") params.artistId = Number(root.listKey.slice(7));
        else if (root.page === "user") params.userId = root.userId;
        else if (root.page === "mv") params.mvId = root.mvId;
        else if (root.page === "saved") params.kind = root.listKey;
        pageStack.clear(); pageStack.push(root.pages[root.page], params);
    }
    onLoggedInChanged: if (root.page === "mine") root.showPage()
    Component.onCompleted: {
        if (root.backend && root.backend.clipboard) Clipboard.live = root.backend.clipboard;
        root.applyCommandLine(); root.applyFixture(); root.showPage();
    }

    function applyCommandLine() {
        const args = Qt.application.arguments, start = args.indexOf("--");
        if (start < 0) return;
        const deferred = {};
        const apply = (key, value) => {
            const kind = key in root ? typeof root[key] : "";
            try {
                if (kind === "string") root[key] = value;
                else if (kind === "boolean") root[key] = value === "true";
                else if (kind === "number" && !isNaN(Number(value))) root[key] = Number(value);
                else console.warn(logUi, "ignored command-line argument:", key);
            } catch (e) { console.warn(logUi, "cannot set", key, "from command line:", e.message); }
        };
        for (const pair of args.slice(start + 1)) {
            const eq = pair.indexOf("=");
            if (eq <= 0) { console.warn(logUi, "ignored command-line argument:", pair); continue; }
            const key = pair.slice(0, eq), value = pair.slice(eq + 1);
            if (key === "page" || key === "startOverlay") deferred[key] = value; else apply(key, value);
        }
        if ("page" in deferred) apply("page", deferred.page);
        if ("startOverlay" in deferred) apply("startOverlay", deferred.startOverlay);
    }

    background: Rectangle { Kirigami.Theme.colorSet: Kirigami.Theme.Header; Kirigami.Theme.inherit: false; color: Kirigami.Theme.backgroundColor }
    pageStack.visible: !root.fullscreenShown
    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.None
    pageStack.columnView.columnResizeMode: Kirigami.ColumnView.SingleColumn

    footer: PlayerBar {
        id: playerBar; visible: root.page !== "mv"
        canListen: root.loggedIn; listenBusy: root.listenRoom.busy; together: root.listenRoom.inRoom; togetherText: root.togetherText
        onListenStartRequested: { root.listenRoom.createRoom(); queuePanel.open(); }
        onListenJoinRequested: root.askJoinListen()
        onListenFriendInviteRequested: (userId, name) => root.inviteListenFriend(userId, name)
        track: root.currentTrack; playing: playback.engine.playing; elapsed: playback.engine.position; mode: playback.mode
        heart: root.loggedIn && playback.origin === "heart"
        heartAvailable: root.loggedIn && (playback.origin === "liked" || playback.origin === "heart")
        onHeartRequested: on => root.setHeartMode(on)
        volume: playback.engine.volume; muted: playback.engine.muted
        onVolumeRequested: v => { playback.engine.volume = v; playback.engine.muted = false; }
        onMuteToggled: playback.engine.muted = !playback.engine.muted
        quality: playback.engine.quality; audio: playback.engine; onQualityRequested: q => playback.engine.quality = q
        desktopLyricsShown: root.desktopLyricsShown; onDesktopLyricsToggled: root.desktopLyricsShown = !root.desktopLyricsShown
        onMiniRequested: root.enterMini(); onShareRequested: root.shareTrack(root.currentTrack)
        onCommentsRequested: root.openComments(); onFullscreenRequested: root.setFullscreen(true)
        liked: root.currentTrack !== null && Source.isLiked(root.currentTrack.id)
        nowPlayingShown: root.page === "nowplaying"
        onPlayPauseRequested: playback.engine.toggle(); onNextRequested: playback.next(); onPreviousRequested: playback.previous()
        onModeRequested: m => { if (root.heartWanted && root.heartWanted.entering) root.heartWanted = null; playback.mode = m; }
        onSeekRequested: seconds => playback.engine.seek(seconds)
        onLikeToggled: Actions.toggleLike(root.currentTrack)
        onNowPlayingToggled: root.toggleNowPlaying()
        onQueueRequested: queuePanel.drawerOpen ? queuePanel.close() : queuePanel.open()
    }

    Component {
        id: homePage
        HomePage {
            pivots: root.pivots; loggedIn: root.loggedIn
            onPivotActivated: key => root.switchPivot(key); onLoginRequested: root.requestLogin()
            onEntryOpened: key => root.openEntry(key); onPlaylistOpened: index => root.open("list", "playlist:" + Source.playlists[index].id)
        }
    }
    Component {
        id: chartsPage
        ChartsPage {
            loggedIn: root.loggedIn; parentText: root.parentName; currentId: root.currentTrack ? root.currentTrack.id : 0
            onLeaveRequested: root.goBack(); onLoginRequested: root.requestLogin()
            onToplistOpened: index => Actions.openPlaylist(Source.toplists[index].id)
            onTrackActivated: index => root.play(Source.hotChart.tracks, index)
        }
    }
    Component {
        id: listPage
        PlaylistPage {
            id: playlistPage; listKey: ""; list: Source.list(listKey); loggedIn: root.loggedIn; vip: root.vip
            parentText: root.parentName; currentId: root.currentTrack ? root.currentTrack.id : 0
            readonly property string origin: listKey === "liked" || listKey === "playlist:" + ((Source._nativeStore ? (Source._slotMeta("p", "liked") || {}).id : Source.pe.liked.id) || 0) ? "liked" : ""
            onActivated: index => root.play(playlistPage.activeTracks(), index, playlistPage.origin)
            onPlayAllRequested: root.play(playlistPage.activeTracks(), 0, playlistPage.origin)
            onShuffleRequested: { const ts = playlistPage.activeTracks(); root.play(ts, Math.floor(Math.random() * ts.length), playlistPage.origin); }
            onLeaveRequested: root.goBack(); onLoginRequested: root.requestLogin()
            onRenameRequested: (id, name) => root.askPlaylistName(id, name, null)
            onDescribeRequested: (id, description) => root.askPlaylistDescription(id, description)
            onDeleteRequested: (id, name) => root.askDeletePlaylist(id, name)
            onPrivacyToggled: (id, makePrivate) => {
                root.noteOnSuccess(id, "修改歌单隐私", makePrivate ? "已设为私密歌单，只有你能看到" : "已设为公开歌单");
                Source.setPlaylistPrivacy(id, makePrivate);
            }
            onTagsRequested: (id, tags) => tagsDialog.ask(id, tags)
            onSubscribeToggled: (playlist, subscribed) => {
                root.noteOnSuccess(playlist.id, subscribed ? "收藏歌单" : "取消收藏歌单", (subscribed ? "已收藏「" : "已取消收藏「") + playlist.name + "」");
                Source.setPlaylistSubscribed(playlist, subscribed);
            }
            onShareRequested: (kind, id, title, cover) => root.shareList(kind, id, title, cover)
            onAlbumSubscriptionToggled: (id, subscribed) => {
                if (!root.loggedIn) return root.notify("收藏专辑需要登录", "long", "扫码登录", () => root.requestLogin());
                Source.setAlbumSubscribed(id, subscribed);
            }
        }
    }
    Component {
        id: artistPage
        ArtistPage {
            id: artistView; artistId: 0; pane: root.artistPane; loggedIn: root.loggedIn; vip: root.vip
            parentText: root.parentName; currentId: root.currentTrack ? root.currentTrack.id : 0
            onActivated: index => root.play(artistView.songs, index); onPlayAllRequested: root.play(artistView.songs, 0)
            onShuffleRequested: root.play(artistView.songs, Math.floor(Math.random() * artistView.songs.length))
            onLeaveRequested: root.goBack(); onLoginRequested: root.requestLogin()
            onFollowToggled: (id, followed) => {
                if (!root.loggedIn) return root.notify("关注歌手需要登录", "long", "扫码登录", () => root.requestLogin());
                Source.setArtistSubscribed(id, followed);
            }
        }
    }
    Component {
        id: userPage
        UserPage {
            userId: 0; currentId: root.currentTrack ? root.currentTrack.id : 0; loggedIn: root.loggedIn; parentText: root.parentName
            onLeaveRequested: root.goBack(); onLoginRequested: root.requestLogin()
            onForwardEventRequested: event => root.askForwardEvent(event); onDeleteEventRequested: event => root.askDeleteEvent(event)
        }
    }
    Component {
        id: inboxPage
        InboxPage { loggedIn: root.loggedIn; currentId: root.currentTrack ? root.currentTrack.id : 0; parentText: root.parentName; onLeaveRequested: root.goBack(); onLoginRequested: root.requestLogin() }
    }
    Component {
        id: mvPage
        MvPage {
            mvId: 0; loggedIn: root.loggedIn; parentText: root.parentName; onLeaveRequested: root.goBack(); onLoginRequested: root.requestLogin()
            onVideoPlayingChanged: root.videoPlaying = videoPlaying; Component.onDestruction: root.videoPlaying = false
        }
    }
    Component {
        id: nowPlayingPage
        NowPlayingPage {
            pane: root.nowPlayingPane; timeline: lyrics
            loggedIn: root.loggedIn; parentText: root.parentName; onLeaveRequested: root.goBack(); onLoginRequested: root.requestLogin()
            onSeekRequested: seconds => { playback.engine.seek(seconds); if (!playback.engine.playing) playback.engine.playing = true; }
        }
    }
    Component {
        id: minePage
        MinePage {
            pivots: root.pivots; loggedIn: root.loggedIn; currentId: root.currentTrack ? root.currentTrack.id : 0
            onPivotActivated: key => root.switchPivot(key); onLoginRequested: root.requestLogin()
            onEntryOpened: key => root.open("list", key)
            onPlaylistOpened: index => root.open("list", "playlist:" + Source.myPlaylists[index].id)
            onRecentActivated: index => root.play(Source.tracksFor("recent"), index)
            onAllPlaylistsRequested: root.open("playlists"); onAllSavedRequested: kind => root.open("saved", kind)
        }
    }
    Component { id: playlistsPage; PlaylistsPage { loggedIn: root.loggedIn; parentText: root.parentName; onLeaveRequested: root.goBack(); onLoginRequested: root.requestLogin() } }
    Component { id: savedPage; SavedPage { loggedIn: root.loggedIn; parentText: root.parentName; onLeaveRequested: root.goBack(); onLoginRequested: root.requestLogin() } }
    Component {
        id: searchPage
        SearchPage {
            pivots: root.pivots; loggedIn: root.loggedIn; query: root.searchQuery; collection: root.searchCollection
            currentId: root.currentTrack ? root.currentTrack.id : 0; onPivotActivated: key => root.switchPivot(key); onLoginRequested: root.requestLogin()
            onTrackActivated: index => root.play(Source.searchResult.songs, index); onAllSongsRequested: root.open("list", "searchSongs")
        }
    }
    Component {
        id: placeholderPage
        ScreenFrame {
            pivots: root.pivots; currentPivot: root.page; loggedIn: root.loggedIn
            onPivotActivated: key => root.switchPivot(key); onLoginRequested: root.requestLogin()
            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent; width: parent.width - 2 * Tokens.pageMargin; icon.name: "love-symbolic"
                text: "登录后显示你的音乐"; explanation: "我喜欢的音乐、最近播放、云盘和收藏的歌单都跟随网易云账号。"
                helpfulAction: Kirigami.Action { icon.name: "view-barcode-qr"; text: "扫码登录"; onTriggered: root.requestLogin() }
            }
        }
    }
}
