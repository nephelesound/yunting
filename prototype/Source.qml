// Data facade: adapts either C++ Store (live) or Snapshot.qml into render-ready shapes.
pragma Singleton

import QtQuick
import "Format.js" as Format

QtObject {
    id: source

    property var live: null
    property var snapshot: null
    readonly property var _snapData: (source.snapshot && source.snapshot.data)
        || ({ toplists: [], tracks: [], playlist: { name: "", count: 0, plays: 0, cover: "", description: "" } })
    readonly property var _snapPersonal: (source.snapshot && source.snapshot.personal) || ({ playlists: [] })

    readonly property var _dataKeys: [
        "toplists", "playlist", "tracks", "lyrics", "search", "hotSearches", "comments", "playlistComments",
        "playlistCommentPage", "commentPage", "searchUsers", "searchRadios", "artist", "artistSongs", "album",
        "mv", "user", "wiki", "song", "inbox", "inboxThread", "listenTotal", "listenRealtime", "listenRank",
        "notifications", "userFollows", "userFolloweds", "userLevel", "userSubcount", "userEvents", "notices",
        "commentNotices", "forwards", "dynamicCover", "commentReplies", "playlistCommentReplies", "similarSongs",
        "similarPlaylists", "defaultSearch", "friendsListening", "lyricsNew", "searchSuggest", "newSongs",
        "newAlbums", "highqualityTags", "playlistCatalogue", "highquality", "recommendedMvs",
        "recommendedPrograms", "radio", "heartFrom"
    ]
    readonly property var _personalKeys: [
        "account", "daily", "dailyHistory", "heart", "radar", "liked", "likedIds", "mine", "recent", "cloud",
        "subscribed", "playlists", "fm", "similar", "playlistDetails", "savedArtists", "savedAlbums", "savedMvs"
    ]

    readonly property Component slotNotifierComponent: Component { QtObject { property int rev: 0 } }
    readonly property bool _nativeStore: Boolean(source.live && typeof source.live.createTrackList === "function")
    property var _dNotifiers: ({})
    property var _pNotifiers: ({})
    property var _dCache: ({})
    property var _pCache: ({})
    property var _dMetaCache: ({})
    property var _pMetaCache: ({})

    function _fetchRawSlot(scope, key) {
        if (source._nativeStore) return scope === "d" ? source.live.dataSlot(key) : source.live.personalSlot(key);
        if (source.live) return ((scope === "d" ? source.live.data : source.live.personal) || {})[key];
        return (scope === "d" ? source._snapData : source._snapPersonal)[key];
    }
    function _touchSlot(scope, key) {
        const notifiers = scope === "d" ? source._dNotifiers : source._pNotifiers;
        const notifier = notifiers[key] || (notifiers[key] = source.slotNotifierComponent.createObject(source));
        void notifier.rev;
        return notifier;
    }
    function _slotValue(scope, key) {
        source._touchSlot(scope, key);
        const cache = scope === "d" ? source._dCache : source._pCache;
        return key in cache ? cache[key] : (cache[key] = source._fetchRawSlot(scope, key));
    }
    function _slotMeta(scope, key) {
        if (!source._nativeStore) return null;
        source._touchSlot(scope, key);
        const mc = scope === "d" ? source._dMetaCache : source._pMetaCache;
        return key in mc ? mc[key] : (mc[key] = source.live.slotHeader(scope, key));
    }
    function _keyedMeta(scope, slot, id) {
        if (!source._nativeStore) return null;
        source._touchSlot(scope, slot);
        const mc = scope === "d" ? source._dMetaCache : source._pMetaCache;
        const ck = slot + ":" + id;
        return ck in mc ? mc[ck] : (mc[ck] = source.live.keyedHeader(scope, slot, String(id)));
    }
    function _refreshSlot(scope, key) {
        const notifiers = scope === "d" ? source._dNotifiers : source._pNotifiers;
        const notifier = notifiers[key];
        if (!notifier) return;
        const cache = scope === "d" ? source._dCache : source._pCache;
        const mc = scope === "d" ? source._dMetaCache : source._pMetaCache;
        delete mc[key];
        for (const mk in mc) if (mk.startsWith(key + ":")) delete mc[mk];
        if (key in cache) cache[key] = source._fetchRawSlot(scope, key);
        notifier.rev += 1;
    }
    function _refreshScope(scope) {
        for (const k in (scope === "d" ? source._dNotifiers : source._pNotifiers)) source._refreshSlot(scope, k);
    }
    function _refreshAllSlots() { source._refreshScope("d"); source._refreshScope("p"); }
    function createIndexModel(parent) { return source._nativeStore ? source.live.createIndexModel(parent) : null; }
    function createTrackList(key, parent) { return source._nativeStore ? source.live.createTrackList(key, parent) : null; }
    function tracksFor(key) {
        if (source._nativeStore) return source.live.tracksForKey(key);
        return key === "liked" ? source.pe.liked.tracks : (key === "recent" ? source.recent.tracks : source.list(key).tracks);
    }
    function recentSlice(limit) {
        if (source._nativeStore) { source._touchSlot("p", "recent"); return source.live.tracksSlice("recent", limit); }
        return source.recent.tracks.slice(0, limit);
    }
    function recentTotal() { return source._nativeStore ? ((source._slotMeta("p", "recent") || { total: 0 }).total || 0) : source.recent.total; }
    function cloudHeader() {
        return source._nativeStore ? (source._slotMeta("p", "cloud") || { count: 0, size: 0, maxSize: 0, trackCount: 0, firstCover: "" }) : source.cloud;
    }
    onLiveChanged: source._refreshAllSlots()
    on_SnapDataChanged: if (!source.live) source._refreshScope("d")
    on_SnapPersonalChanged: if (!source.live) source._refreshScope("p")

    readonly property Connections _storeSlots: Connections {
        target: source._nativeStore ? source.live : null
        ignoreUnknownSignals: true
        function onDataSlotChanged(key) { source._refreshSlot("d", key); }
        function onPersonalSlotChanged(key) { source._refreshSlot("p", key); }
    }
    readonly property Connections _mockSlots: Connections {
        target: !source._nativeStore && source.live && source.live.dataChanged !== undefined ? source.live : null
        ignoreUnknownSignals: true
        function onDataChanged() { source._refreshScope("d"); }
        function onPersonalChanged() { source._refreshScope("p"); }
    }

    function _makeProxy(scope, keys) {
        const obj = {};
        for (const k of keys) Object.defineProperty(obj, k, { enumerable: true, get: () => source._slotValue(scope, k) });
        return obj;
    }
    readonly property var d: source._makeProxy("d", source._dataKeys)
    readonly property var p: source._makeProxy("p", source._personalKeys)

    readonly property int retryCooldownMs: 30000
    property var failedAt: ({})
    property var queued: ({})
    function need(key) {
        if (!source.live) return;
        const at = source.failedAt[key];
        if ((at !== undefined && Date.now() - at < source.retryCooldownMs) || source.queued[key]) return;
        source.queued[key] = true;
        Qt.callLater(source.sendQueued);
    }
    function sendQueued() {
        const keys = Object.keys(source.queued);
        for (const key of keys) delete source.queued[key];
        if (source.live) keys.forEach(key => source.live.request(key));
    }

    property var requestFailures: ({})
    property var requestRestrictions: ({})
    function _setMapKey(prop, key, val) { const m = Object.assign({}, source[prop]); m[key] = val; source[prop] = m; }
    function markRequestFailed(key, message) { source.failedAt[key] = Date.now(); source._setMapKey("requestFailures", key, message || "请求失败"); }
    function clearRequestFailure(key) {
        if (!(key in source.requestFailures)) return;
        const f = Object.assign({}, source.requestFailures); delete f[key]; source.requestFailures = f;
    }
    function failure(key) { return source.requestFailures[key] || ""; }
    function markRequestRestricted(key, message) { source._setMapKey("requestRestrictions", key, message || "对方设置了隐私，无法查看"); }
    function restriction(key) { return source.requestRestrictions[key] || ""; }
    function retryKey(key) { delete source.failedAt[key]; source.clearRequestFailure(key); source.need(key); }

    property bool simulateOffline: false
    property bool simulateExpired: false
    readonly property bool online: source.live ? source.live.online : !source.simulateOffline
    readonly property bool sessionExpired: source.live ? source.live.sessionExpired : source.simulateExpired
    function retry() { source.failedAt = ({}); if (source.live) source.live.refresh(); }
    function search(query) { if (query.length > 0) source.need("search:" + query); }

    readonly property var pe: {
        const obj = {};
        const defs = { daily: { date: "", tracks: [] }, heart: { seed: null, tracks: [] }, radar: { cover: "", description: "", tracks: [] },
                       similar: { seed: null, tracks: [] }, liked: { count: 0, tracks: [] }, fm: { tracks: [] }, playlistDetails: {} };
        for (const k in defs) Object.defineProperty(obj, k, { enumerable: true, get: () => source.p[k] || defs[k] });
        return obj;
    }

    property var likedOverride: ({})
    readonly property var likedSet: {
        if (source._nativeStore) return ({});
        const set = {};
        for (const id of (source.p.likedIds || [])) set[id] = true;
        for (const id in source.likedOverride) set[id] = source.likedOverride[id];
        return set;
    }
    readonly property double likedCount: source._nativeStore ? source.live.likedCount : ((source.pe.liked && source.pe.liked.count) || 0)
    function isLiked(id) {
        if (source._nativeStore) { void source.live.likedVersion; return source.live.isLiked(id); }
        return source.likedSet[id] === true;
    }
    function setLiked(id, liked) {
        if (source.live) return source.live.setLiked(id, liked);
        source._setMapKey("likedOverride", id, liked);
    }

    readonly property var commentKinds: ({
        song: { hot: "comments", page: "commentPage", replies: "commentReplies", owner: "songId" },
        playlist: { hot: "playlistComments", page: "playlistCommentPage", replies: "playlistCommentReplies", owner: "playlistId" },
    })
    function commentThread(kind, id) { return { kind: kind, id: id }; }
    function sameThread(a, b) { return Boolean(a) && Boolean(b) && a.kind === b.kind && a.id === b.id; }
    function hotComments(t) {
        const k = source.commentKinds[t.kind], c = source.d[k.hot];
        if (c && c[k.owner] === t.id) return { loaded: true, items: c.items || [], total: c.total || 0 };
        if (t.id > 0) source.need(k.hot + ":" + t.id);
        return { loaded: false, items: [], total: 0 };
    }
    function commentTotal(t) { return source.hotComments(t).total; }

    function wiki(songId) {
        const w = (source.d.wiki || {})[String(songId)];
        if (w) return Object.assign({ pending: false, failed: false }, w);
        if (songId > 0) source.need("wiki:" + songId);
        return { songId: songId, pending: Boolean(source.live), failed: Boolean(source.failure("wiki:" + songId)),
                 empty: true, description: "", memory: null, chorus: null, basic: [], creators: [], mvs: [],
                 reviews: [], sheets: [], entertainments: [], awards: [] };
    }

    function appendPage(acc, owner, page, list) {
        if (!page || owner !== acc.owner || page.offset !== acc.next) return acc;
        const seen = {};
        for (const item of acc.items) seen[item.id] = true;
        return { owner: acc.owner, items: acc.items.concat(list.filter(item => item.id === undefined || !seen[item.id])),
                 total: page.total, more: page.more && list.length > 0, next: acc.next + list.length, loading: false, failed: false };
    }
    function nextPage(acc, owner, start, seed) {
        if (!source.live) return null;
        if (acc.owner !== owner) acc = { owner: owner, items: seed, total: 0, more: true, next: start, loading: false, failed: false };
        if (acc.loading || !acc.more) return null;
        pageTimeout.restart();
        return Object.assign({}, acc, { loading: true, failed: false });
    }
    readonly property Timer pageTimeout: Timer {
        interval: 10000
        onTriggered: {
            for (const kind in source.latestComments)
                if (source.latestComments[kind].loading)
                    source.setLatest(kind, Object.assign({}, source.latestComments[kind], { loading: false, failed: true }));
            if (source.artistSongs.loading) source.artistSongs = Object.assign({}, source.artistSongs, { loading: false, failed: true });
        }
    }

    property var latestComments: ({ song: { owner: 0, items: [], total: 0, more: false, next: 0, loading: false },
                                    playlist: { owner: 0, items: [], total: 0, more: false, next: 0, loading: false } })
    function setLatest(kind, acc) { source._setMapKey("latestComments", kind, acc); }
    function latestFor(t) { const acc = source.latestComments[t.kind]; return acc.owner === t.id ? acc : null; }
    readonly property var commentPageRaw: source.d.commentPage || null
    onCommentPageRawChanged: if (source.commentPageRaw)
        source.setLatest("song", source.appendPage(source.latestComments.song, source.commentPageRaw.songId, source.commentPageRaw, source.commentPageRaw.items))
    readonly property var playlistCommentPageRaw: source.d.playlistCommentPage || null
    onPlaylistCommentPageRawChanged: if (source.playlistCommentPageRaw)
        source.setLatest("playlist", source.appendPage(source.latestComments.playlist, source.playlistCommentPageRaw.playlistId, source.playlistCommentPageRaw, source.playlistCommentPageRaw.items))
    function moreComments(t) {
        const acc = source.nextPage(source.latestComments[t.kind], t.id, 0, []);
        if (!acc) return;
        source.setLatest(t.kind, acc);
        source.retryKey(source.commentKinds[t.kind].hot + ":" + t.id + ":" + acc.next);
    }

    property var artistSongs: ({ owner: 0, items: [], total: 0, more: false, next: 0, loading: false })
    readonly property var artistSongsRaw: source.d.artistSongs || null
    onArtistSongsRawChanged: if (source.artistSongsRaw)
        source.artistSongs = source.appendPage(source.artistSongs, source.artistSongsRaw.artistId, source.artistSongsRaw, source.artistSongsRaw.tracks)
    function moreArtistSongs(artistId, hotTracks) {
        const acc = source.nextPage(source.artistSongs, artistId, hotTracks.length, hotTracks);
        if (!acc) return;
        source.artistSongs = acc;
        source.retryKey("artistSongs:" + artistId + ":" + acc.next);
    }

    readonly property var account: source.p.account
    readonly property double accountId: source.account ? source.account.id : 0
    onAccountIdChanged: {
        source.latestComments = ({ song: { owner: 0, items: [], total: 0, more: false, next: 0, loading: false },
                                   playlist: { owner: 0, items: [], total: 0, more: false, next: 0, loading: false } });
        source.artistSongs = ({ owner: 0, items: [], total: 0, more: false, next: 0, loading: false });
        source.likedOverride = ({}); source.requestFailures = ({}); source.failedAt = ({}); source.requestRestrictions = ({});
    }

    readonly property var toplists: source.d.toplists
    readonly property string chartsCaption: "排行榜、新歌新碟、精品歌单、播客"
    readonly property var hotChart: ({ name: source.d.playlist.name, count: source.d.playlist.count, tracks: source.d.tracks })
    readonly property var playlists: source.p.playlists
    readonly property var fmTracks: source.pe.fm.tracks
    function moreFm() { source.need("fm:next"); }
    readonly property var heartTracks: source.pe.heart.tracks
    readonly property var heartBatch: source.d.heartFrom || null
    function heartFrom(songId, userAction) { if (userAction) source.retryKey("heart:from:" + songId); else source.need("heart:from:" + songId); }

    readonly property var recent: source.p.recent || { total: 0, tracks: [] }
    readonly property var cloud: source.p.cloud || { count: 0, size: 0, maxSize: 0, tracks: [] }
    readonly property var myPlaylists: (source.p.mine || []).map(pl => Object.assign({ owned: true }, pl))
        .concat((source.p.subscribed || []).map(pl => Object.assign({ owned: false }, pl)))

    readonly property var hotSearches: source.d.hotSearches || []
    readonly property var searchResult: source.d.search || { query: "", songs: [], artists: [], playlists: [], albums: [] }
    function searchFor(query) {
        const r = source.searchResult;
        if (!source.live || r.query === query) return Object.assign({ pending: false, failed: false }, r);
        return { query: query, songs: [], artists: [], playlists: [], albums: [], pending: true, failed: Boolean(source.failure("search:" + query)) };
    }
    function fileSize(bytes) {
        return bytes < 1073741824 ? Math.round(bytes / 1048576) + " MB" : Number((bytes / 1073741824).toFixed(1)) + " GB";
    }

    function _keyedEntity(slot, id, emptyFn, transform) {
        if (!(id > 0)) return emptyFn(0, false);
        const val = (source.d[slot] || {})[String(id)];
        if (val) return transform ? transform(val) : val;
        source.need(slot + ":" + id);
        return emptyFn(id, Boolean(source.failure(slot + ":" + id)));
    }
    function unindent(text) { return (text || "").replace(/^[\s　]+/gm, ""); }
    function emptyArtist(id, failed) { return { id: id, name: "", cover: "", alias: "", description: "", musicSize: 0, albumSize: 0, tracks: [], albums: [], failed: failed }; }
    function emptyAlbum(id, failed) { return { id: id, name: "", artist: "", artistId: 0, cover: "", description: "", company: "", publishTime: 0, tracks: [], failed: failed }; }
    function emptyUser(id, failed) {
        return { id: id, name: "", avatar: "", background: "", signature: "", followed: false, follows: 0, followeds: 0, playlistCount: 0,
                 vipLevel: "", avatarPendant: "", level: 0, listenSongs: 0, createTime: 0, mutual: false, playlists: [], restricted: false, failed: failed };
    }
    function emptyMv(id, failed) { return { id: id, name: "", cover: "", artist: "", artistId: 0, duration: 0, url: "", playCount: 0, subscribed: false, description: "", failed: failed }; }
    function artist(id) { return source._keyedEntity("artist", id, source.emptyArtist, a => Object.assign({}, a, { description: source.unindent(a.description) })); }
    function album(id) { return source._keyedEntity("album", id, source.emptyAlbum); }
    function user(id) { return source._keyedEntity("user", id, source.emptyUser); }

    function people(kind, uid) {
        if (!(uid > 0)) return { userId: 0, items: [], more: false, pending: false, moreFailed: false, restricted: false, restrictedMessage: "", failed: false };
        const key = kind + ":" + uid, restricted = source.restriction(key), l = source.d[kind];
        if (l && l.userId === uid)
            return Object.assign({ failed: false, moreFailed: Boolean(source.failure(kind + ":" + uid + ":" + l.next)),
                                   restricted: l.restricted === true || restricted.length > 0, restrictedMessage: l.message || restricted }, l);
        return { userId: uid, items: [], more: false, pending: restricted.length === 0, moreFailed: false,
                 restricted: restricted.length > 0, restrictedMessage: restricted, failed: restricted.length === 0 && Boolean(source.failure(key)) };
    }
    function morePeople(kind, list) { if (list.more && !list.pending) source.retryKey(kind + ":" + list.userId + ":" + list.next); }
    function listenRank(type) {
        const r = source.d.listenRank;
        if (!r || r.type !== type) return { type: type, songCount: 0, tracks: [], pending: true, failed: Boolean(source.failure("listenRank:" + type)) };
        return { type: type, songCount: r.songCount, pending: false, failed: false, tracks: r.items.map(i => ({
            id: i.id, name: i.name, album: i.album, albumId: 0, cover: i.cover, dur: 0, plays: i.playCount,
            artists: i.artists, artist: i.artists.map(a => a.name).join(" / "), artistId: i.artists.length > 0 ? i.artists[0].id : 0,
        })) };
    }
    function replies(t, commentId) {
        const k = source.commentKinds[t.kind], key = k.replies + ":" + t.id + ":" + commentId, r = source.d[k.replies];
        if (r && r[k.owner] === t.id && r.commentId === commentId) return Object.assign({ key: key, pending: false, failed: false }, r);
        return { key: key, commentId: commentId, before: 0, more: false, items: [], pending: true, failed: Boolean(source.failure(key)) };
    }
    function moreReplies(r) { if (r.more && !r.pending) source.need(r.key + ":" + r.before); }

    readonly property var inbox: source.d.inbox
        ? Object.assign({ pending: false, moreFailed: Boolean(source.failure("inbox:" + source.d.inbox.next)) }, source.d.inbox)
        : { unread: 0, more: false, items: [], pending: true, moreFailed: false }
    function moreInbox() { if (source.d.inbox && source.d.inbox.more) source.retryKey("inbox:" + source.d.inbox.next); }
    function thread(uid) {
        const t = source.d.inboxThread;
        if (t && t.userId === uid)
            return Object.assign({ pending: false, failed: false, moreFailed: Boolean(source.failure("inboxThread:" + uid + ":" + t.before)) }, t);
        return { userId: uid, before: 0, more: false, items: [], pending: true, moreFailed: false, failed: Boolean(source.failure("inboxThread:" + uid)) };
    }
    function moreThread(t) { if (t.more && !t.pending) source.retryKey("inboxThread:" + t.userId + ":" + t.before); }
    function sendInboxMessage(userId, text) { if (!source.live) return false; source.live.sendInboxText(userId, text); return true; }
    function shareInboxSong(userId, songId, text) { if (!source.live) return false; source.live.sendInboxSong(userId, songId, text || ""); return true; }
    readonly property int unreadMessages: source.d.notifications ? source.d.notifications.msg : 0

    property var downloads: null
    readonly property var downloaded: source.downloads ? source.downloads.downloads : []
    readonly property var downloading: {
        const progress = {};
        for (const a of (source.downloads ? source.downloads.active : [])) progress[a.id] = a.progress;
        return progress;
    }
    signal downloadFinished(string name)
    signal downloadFailed(string name, string message)
    function downloadState(songId) {
        return source.downloading[songId] !== undefined ? "active" : (source.downloaded.some(d => d.id === songId) ? "done" : "none");
    }
    function downloadedTrack(d) {
        return { id: d.id, name: d.name, artist: d.artist, album: d.album, albumId: 0, artistId: 0, artists: [{ id: 0, name: d.artist }],
                 cover: d.cover, dur: d.dur || 0, fee: 0, alias: "", quality: d.level || "", reason: "", mv: 0, playable: true };
    }
    property var downloadNames: ({})
    function download(track, level) {
        if (!source.downloads || source.downloadState(track.id) !== "none") return;
        source._setMapKey("downloadNames", track.id, track.name);
        source.downloads.downloadTrack(track, level);
    }
    function cancelDownload(songId) { if (source.downloads) source.downloads.cancel(songId); }
    function removeDownload(songId) { if (source.downloads) source.downloads.remove(songId); }
    function setDownloadFolder(folderUrl) { if (source.downloads) source.downloads.directory = folderUrl; }
    readonly property Connections _downloads: Connections {
        target: source.downloads
        function onFinished(songId, path) { source.downloadFinished(source.downloadNames[songId] || ""); }
        function onFailed(songId, message) { source.downloadFailed(source.downloadNames[songId] || "", message); }
    }

    function importPlaylist(text, name) {
        if (!source.live) return false;
        const lines = String(text).split("\n").map(l => l.trim()).filter(l => l.length > 0);
        if (lines.length === 0) return false;
        if (lines.every(l => /^https?:\/\//.test(l))) source.live.importPlaylistFromLinks(lines, name || "");
        else source.live.importPlaylistFromText(lines.join("\n"), name || "");
        return true;
    }

    property var cloudUpload: null
    property bool cloudCancelling: false
    signal cloudUploaded(string name)
    signal cloudUploadFailed(string name, string message)
    function uploadToCloud(fileUrl) {
        if (!source.live || source.cloudUpload) return false;
        const path = decodeURIComponent(String(fileUrl).replace(/^file:\/\//, ""));
        source.cloudUpload = { name: path.split("/").pop(), sent: 0, total: 0 }; source.live.uploadCloudSong(path); return true;
    }
    function cancelCloudUpload() { if (source.live && source.cloudUpload) { source.cloudCancelling = true; source.live.cancelCloudUpload(); source.cloudUpload = null; } }
    readonly property Connections _cloudUpload: Connections {
        target: source.live; ignoreUnknownSignals: true
        function onCloudUploadProgress(sent, total) { if (source.cloudUpload) source.cloudUpload = Object.assign({}, source.cloudUpload, { sent: sent, total: total }); }
        function onCloudUploadFinished(songId) { const name = source.cloudUpload ? source.cloudUpload.name : ""; source.cloudUpload = null; source.cloudUploaded(name); }
        function onCloudUploadFailed(message) {
            const name = source.cloudUpload ? source.cloudUpload.name : ""; source.cloudUpload = null;
            if (source.cloudCancelling) source.cloudCancelling = false; else source.cloudUploadFailed(name, message);
        }
    }

    readonly property real listenSeconds: source.d.listenTotal ? source.d.listenTotal.seconds : 0
    readonly property var level: source.d.userLevel || null
    readonly property var subcount: source.d.userSubcount || null

    function paged(slot, key, matches) {
        if (slot && matches)
            return Object.assign({ key: key, pending: false, failed: false, moreFailed: slot.more === true && Boolean(source.failure(key + ":" + slot.next)) }, slot);
        source.need(key);
        const failed = Boolean(source.failure(key));
        return { key: key, items: [], more: false, next: 0, pending: Boolean(source.live) && !failed, failed: failed, moreFailed: false };
    }
    function morePaged(list) { if (list.more && !list.pending) source.retryKey(list.key + ":" + list.next); }
    function saved(kind) { return source.paged(source.p[{ artists: "savedArtists", albums: "savedAlbums", mvs: "savedMvs" }[kind]], "library:" + kind, true); }
    function events(uid) {
        if (!(uid > 0)) return { key: "", items: [], more: false, next: 0, pending: false, failed: false, moreFailed: false, restricted: false };
        const key = "userEvents:" + uid, restricted = source.restriction(key), list = source.paged(source.d.userEvents, key, source.d.userEvents && source.d.userEvents.userId === uid);
        return Object.assign(list, { restricted: restricted.length > 0, restrictedMessage: restricted, pending: list.pending && restricted.length === 0 });
    }
    function notices(kind) { return source.paged(source.d[{ notices: "notices", comments: "commentNotices", forwards: "forwards" }[kind]], "notify:" + kind, true); }

    function discover(kind) {
        const key = "discover:" + { newSongs: "newSongs", newAlbums: "newAlbums", recommendedMvs: "mvs", recommendedPrograms: "programs", highqualityTags: "highqualityTags" }[kind];
        if (source.d[kind]) return { key: key, items: source.d[kind], more: false, pending: false, failed: false, moreFailed: false };
        source.need(key); const failed = Boolean(source.failure(key));
        return { key: key, items: [], more: false, pending: Boolean(source.live) && !failed, failed: failed, moreFailed: false };
    }
    function highquality(cat) { const s = source.d.highquality; return source.paged(s, "discover:highquality:" + cat, s && s.cat === cat); }
    function radio(id) { const s = source.d.radio; return source.paged(s ? Object.assign({ items: s.programs }, s) : null, "radio:" + id, s && s.id === id); }
    function searchSeparate(slot, query) {
        const r = source.d[slot];
        if (r && r.query === query) return { items: r.items, pending: false, failed: false };
        if (query.length > 0) source.need(slot + ":" + query);
        const failed = Boolean(source.failure(slot + ":" + query));
        return { items: [], pending: Boolean(source.live) && !failed, failed: failed };
    }
    function suggestions(query) { const s = source.d.searchSuggest; return s && s.query === query ? s : null; }
    function suggest(query) { if (query.trim().length > 0) source.need("searchSuggest:" + query); }
    function dynamicCover(songId) {
        const c = source.d.dynamicCover;
        if (c && c.songId === songId) return c.url || "";
        if (songId > 0 && source.account) source.need("dynamicCover:" + songId);
        return "";
    }
    function defaultSearch() { if (!source.d.defaultSearch) source.need("defaultSearch"); return source.d.defaultSearch || null; }

    readonly property var friendsListening: {
        const items = source.d.friendsListening ? source.d.friendsListening.items || [] : [], rank = f => f.inRoom ? 2 : f.online ? 1 : 0;
        return items.slice().sort((a, b) => rank(b) - rank(a) || (b.lastTime || 0) - (a.lastTime || 0));
    }
    property real friendsRefreshedAt: 0
    function refreshFriendsListening() { if (Date.now() - source.friendsRefreshedAt >= 30000) { source.friendsRefreshedAt = Date.now(); source.need("friendsListening"); } }
    function similarTo(songId) {
        const s = source.d.similarSongs, p = source.d.similarPlaylists, songs = s && s.songId === songId ? s.tracks : null, lists = p && p.songId === songId ? p.items : null;
        if (songId > 0 && songs === null) source.need("similarSongs:" + songId);
        if (songId > 0 && lists === null) source.need("similarPlaylists:" + songId);
        return { songs: songs || [], playlists: lists || [], pending: songs === null || lists === null,
                 failed: Boolean((songs === null && source.failure("similarSongs:" + songId)) || (lists === null && source.failure("similarPlaylists:" + songId))) };
    }
    function song(id) { return source._keyedEntity("song", id, () => null); }
    function mv(id) { return source._keyedEntity("mv", id, source.emptyMv); }

    readonly property var addableLists: source.myPlaylists.filter(pl => pl.owned && pl.id !== (source.pe.liked.id || 0))
    function addToPlaylist(plId, songId) { if (source.live) source.live.addSongToPlaylist(plId, songId); }
    function removeFromPlaylist(plId, songId) { if (source.live) source.live.removeSongFromPlaylist(plId, songId); }
    function createPlaylist(name) { if (source.live) source.live.createPlaylist(name, false); }
    function renamePlaylist(id, name) { if (source.live) source.live.renamePlaylist(id, name); }
    function setPlaylistDescription(id, desc) { if (source.live) source.live.setPlaylistDescription(id, desc); }
    function deletePlaylist(id) { if (source.live) source.live.deletePlaylist(id); }
    function setPlaylistPrivacy(id, makePrivate) { if (source.live) source.live.setPlaylistPrivacy(id, makePrivate); }
    function setPlaylistTags(id, tags) { if (source.live) source.live.setPlaylistTags(id, tags); }
    readonly property var playlistCatalogue: {
        const c = source.d.playlistCatalogue; if (!c) { source.need("playlistCatalogue"); return []; }
        return ["语种", "风格", "场景", "情感", "主题"].map((name, cat) => ({
            name: name, tags: (c.tags || []).filter(t => t.category === cat).map(t => t.name)
        })).filter(g => g.tags.length > 0);
    }
    function setPlaylistSubscribed(pl, sub) { if (source.live) source.live.setPlaylistSubscribed(pl, sub); }
    function reorderPlaylists(ids) { if (source.live) source.live.reorderPlaylists(ids); }
    function reorderPlaylistTracks(id, ids) { if (source.live) source.live.reorderPlaylistTracks(id, ids); }
    function setArtistSubscribed(id, sub) { if (source.live) source.live.setArtistSubscribed(id, sub); }
    function setAlbumSubscribed(id, sub) { if (source.live) source.live.setAlbumSubscribed(id, sub); }
    function setCommentLiked(t, commentId, liked) { if (source.live) source.live.setCommentLiked(t.kind, t.id, commentId, liked); }
    function hugComment(t, comment) { if (source.live) source.live.hugComment(t.kind, t.id, comment.id, comment.userId); }
    function forwardEvent(ev, text) { if (source.live) source.live.forwardEvent(ev.id, ev.user.id, text || ""); }
    function deleteEvent(eventId) { if (source.live) source.live.deleteEvent(eventId); }
    function setEventPrivacy(eventId, privacy) { if (source.live) source.live.setEventPrivacy(eventId, privacy); }
    readonly property var eventPrivacyLevels: [{ value: 0, text: "所有人可见" }, { value: 1, text: "我关注的人可见" }, { value: 6, text: "互相关注的人可见" }, { value: 2, text: "仅自己可见" }]
    function logout() { if (source.live) source.live.logout(); }

    function lyricsTimed(lines) { return lines.length > 0 && lines[0].t >= 0; }
    function lyricIndex(lines, elapsed) {
        if (!source.lyricsTimed(lines)) return -1;
        let lo = 0, hi = lines.length - 1;
        while (lo < hi) { const mid = (lo + hi + 1) >> 1; if (lines[mid].t <= elapsed) lo = mid; else hi = mid - 1; }
        return lo;
    }
    function lyrics(trackId) {
        const timed = source.d.lyricsNew;
        if (timed && timed.songId === trackId && timed.lines.length > 0 && timed.lines[0].words !== undefined) return timed.lines;
        const entry = source.lyricsEntry(trackId); if (entry) return entry.lines || [];
        source.need("lyrics:" + trackId); return [];
    }
    function lyricsEntry(trackId) { return (source.d.lyrics || {})[String(trackId)] || null; }
    function lineFill(line, next, songEnd, time) {
        if (!line) return 0;
        if (line.words && line.words.length > 0) {
            const total = line.words.reduce((n, w) => n + w.text.length, 0); let sung = 0;
            for (const w of line.words) {
                if (time >= w.t + w.d) { sung += w.text.length; continue; }
                if (time > w.t && w.d > 0) sung += w.text.length * (time - w.t) / w.d;
                break;
            }
            return total > 0 ? Math.min(1, sung / total) : 0;
        }
        const end = next ? next.t : Math.max(line.t + 1, songEnd);
        return Math.max(0, Math.min(1, (time - line.t) / (end - line.t)));
    }

    function sized(url, px) { return url ? url.replace(/\?param=\d+y\d+$/, "?param=" + px + "y" + px) : ""; }
    function quoted(name) { return "「" + name + "」"; }
    function shareUrl(kind, id) { return ["song", "playlist", "album", "artist", "mv"].indexOf(kind) >= 0 ? "https://music.163.com/" + kind + "?id=" + id : ""; }
    function firstCover(tracks) { return tracks.length > 0 ? tracks[0].cover : ""; }
    function songs(n) { return { value: String(n), label: "首" }; }

    function dailyHistory() {
        const h = source.p.dailyHistory;
        if ((!h || h.dates === undefined) && source.account) source.need("dailyHistory");
        return h ? { dates: h.dates || [], noHistoryMessage: h.noHistoryMessage || "", byDate: h.byDate || {} } : null;
    }
    function dailyDays(history) { return [{ key: "daily", text: "今天" }].concat((history ? history.dates : []).map(d => ({ key: "dailyHistory:" + d, text: source.dayLabel(d) }))); }
    function dayLabel(date) { const p = date.split("-"); return p.length === 3 ? Number(p[1]) + "月" + Number(p[2]) + "日" : date; }

    function homeEntries(loggedIn) {
        const p = source.pe, fm = p.fm.tracks, similar = p.similar;
        const fmEntry = fm.length > 0 ? { key: "fm", title: "私人漫游", cover: source.sized(fm[0].cover, 400), caption: "立即播放：从" + source.quoted(fm[0].name) + "开始" }
                                      : { key: "fm", title: "私人漫游", symbol: "radio-symbolic", caption: "暂时没有可漫游的歌" };
        const similarEntry = similar.tracks.length > 0 ? { key: "similar", title: "相似歌曲", cover: source.sized(similar.tracks[0].cover, 400), caption: "和" + source.quoted(similar.seed.name) + "相似" }
                                                       : { key: "similar", title: "相似歌曲", symbol: "fork-symbolic", caption: similar.seed ? "还没找到和" + source.quoted(similar.seed.name) + "相似的歌" : "先给喜欢的歌点个红心" };
        if (!loggedIn) return [
            { key: "daily", title: "每日推荐", locked: true, caption: "登录后每天 6:00 更新" },
            { key: "heart", title: "心动模式", locked: true, caption: "登录后从红心歌曲出发" },
            fmEntry, similarEntry, { key: "charts", title: "发现", symbol: "compass-symbolic", caption: source.chartsCaption },
            { key: "liked", title: "我喜欢的音乐", locked: true, caption: "登录后同步红心歌曲" },
        ];
        const daily = p.daily.tracks, radar = p.radar, heart = p.heart;
        const likedFirstCover = source._nativeStore ? ((source._slotMeta("p", "liked") || {}).firstCover || "") : source.firstCover(p.liked.tracks);
        const heartCover = (heart.tracks.find(t => !heart.seed || t.id !== heart.seed.id) || heart.seed || {}).cover;
        return [
            daily.length > 0 ? { key: "daily", title: "每日推荐", cover: source.sized(daily[0].cover, 400), caption: "从" + source.quoted(daily[0].name) + "听起" }
                             : { key: "daily", title: "每日推荐", symbol: "view-calendar-day-symbolic", caption: "今天的推荐还在生成" },
            heart.seed && heart.tracks.length > 0 ? { key: "heart", title: "心动模式", cover: source.sized(heartCover, 400), caption: "立即播放：从" + source.quoted(heart.seed.name) + "出发" }
                                                  : { key: "heart", title: "心动模式", symbol: "love-symbolic", caption: "先给喜欢的歌点个红心" },
            fmEntry,
            { key: "radar", title: "私人雷达", cover: source.sized(radar.cover, 400), symbol: "games-highscores-symbolic", caption: radar.description ? radar.description.split("|")[0] : "每天更新" },
            similarEntry,
            source.likedCount > 0 ? { key: "liked", title: "我喜欢的音乐", cover: source.sized(likedFirstCover, 400), caption: source.likedCount + " 首" }
                                  : { key: "liked", title: "我喜欢的音乐", symbol: "love-symbolic", caption: "还没有红心歌曲" },
        ];
    }

    function list(key) {
        const p = source.pe, nativeStore = source._nativeStore, slotMeta = k => nativeStore ? (source._slotMeta("p", k) || {}) : null;
        const basicList = (k, snap, heading, emptyText, extra) => {
            const m = slotMeta(k) || snap, cov = extra.cover !== undefined ? extra.cover : (nativeStore ? (m.firstCover || "") : source.firstCover(snap.tracks || []));
            return Object.assign({ heading: heading, cover: source.sized(cov, 560), tracks: nativeStore ? [] : (snap.tracks || []),
                                   trackListKey: nativeStore ? k : "", description: "", emptyText: emptyText }, extra);
        };
        if (key === "daily") {
            const history = source.dailyHistory(), dm = slotMeta("daily") || p.daily, why = history && history.dates.length === 0 ? history.noHistoryMessage : "";
            return basicList("daily", p.daily, "每日推荐", "今天的推荐还在生成，稍后再来", {
                showReason: true, days: source.dailyDays(history), facts: [{ label: dm.date || "" }, source.songs(nativeStore ? (dm.trackCount || 0) : p.daily.tracks.length)],
                description: "根据你的口味生成，每天 6:00 更新" + (why ? "。" + why : ""),
            });
        }
        if (key === "radar") { const rm = slotMeta("radar") || p.radar; return basicList("radar", p.radar, "私人雷达", "雷达还没扫到新歌", { cover: rm.cover || "", facts: [source.songs(nativeStore ? (rm.trackCount || 0) : p.radar.tracks.length)], description: rm.description ? rm.description.split("|")[0] : "" }); }
        if (key === "similar") { const sm = slotMeta("similar") || p.similar; return basicList("similar", p.similar, "相似歌曲", "还没找到相似的歌", { facts: [source.songs(nativeStore ? (sm.trackCount || 0) : p.similar.tracks.length)], description: sm.seed ? "和" + source.quoted(sm.seed.name) + "（" + sm.seed.artist + "）相似" : "" }); }
        if (key === "liked") { const lm = slotMeta("liked") || p.liked; return basicList("liked", p.liked, "我喜欢的音乐", "还没有红心歌曲", { facts: [source.songs(lm.count || 0)] }); }
        if (key === "recent") { const rm = slotMeta("recent") || source.recent; return basicList("recent", source.recent, "最近播放", "还没有播放记录", { facts: [source.songs(rm.total || 0)] }); }
        if (key === "cloud") {
            source.need("cloud"); const cm = source.cloudHeader();
            return basicList("cloud", cm, "音乐云盘", "云盘里还没有歌：点「上传」把本机的歌传上来", {
                cover: nativeStore ? (cm.firstCover || "") : source.firstCover(cm.tracks || []), uploadable: true,
                facts: [source.songs(cm.count || 0), { value: source.fileSize(cm.size || 0), label: "/ " + source.fileSize(cm.maxSize || 0) }],
            });
        }
        if (key === "downloads") {
            const tracks = source.downloaded.map(d => source.downloadedTrack(d)), bytes = source.downloaded.reduce((n, d) => n + (d.size || 0), 0);
            return { heading: "本地下载", cover: source.sized(source.firstCover(tracks), 560), tracks: tracks, description: "", folder: source.downloads ? source.downloads.directory : "",
                     facts: [source.songs(tracks.length)].concat(bytes > 0 ? [{ value: source.fileSize(bytes), label: "" }] : []), emptyText: "还没有下载的歌：在歌曲的菜单里点「下载」" };
        }
        if (key === "searchSongs") { const r = source.searchResult; return { heading: source.quoted(r.query) + "的单曲", cover: source.sized(source.firstCover(r.songs), 560), tracks: r.songs, facts: [source.songs(r.songs.length)], description: "", emptyText: "没有找到相关单曲" }; }
        if (key.startsWith("playlist:")) {
            const id = Number(key.slice(9));
            if (!(id > 0)) return { heading: "", cover: "", tracks: [], facts: [], description: "", listId: 0, owned: false, subscribed: false, playlistId: 0, failed: false, emptyText: "歌单不存在" };
            const detail = nativeStore ? (source._keyedMeta("p", "playlistDetails", id) || {}) : ((p.playlistDetails || {})[id] || {});
            const card = source.playlists.concat(source.myPlaylists, source.toplists).find(pl => pl.id === id) || { id: id, name: detail.name || "", cover: detail.cover || "", count: detail.count || 0 };
            if (nativeStore ? !detail.hasTracks : (detail.tracks === undefined)) source.need(key);
            const mine = source.myPlaylists.find(pl => pl.id === id), owned = mine !== undefined && mine.owned && id !== ((slotMeta("liked") || p.liked).id || 0);
            const privacy = card.privacy !== undefined ? card.privacy : detail.privacy || 0;
            return { heading: card.name, cover: source.sized(card.cover, 560), tracks: nativeStore ? [] : (detail.tracks || []), trackListKey: nativeStore ? key : "",
                     card: card, ranked: source.toplists.some(t => t.id === id), facts: card.count > 0 ? [source.songs(card.count)] : [], privateList: Number(privacy) === 10,
                     tags: (card.tags && card.tags.length > 0 ? card.tags : detail.tags) || [], description: card.description || detail.description || card.reason || "",
                     listId: id, owned: owned, subscribed: mine !== undefined && !mine.owned, playlistId: owned ? id : 0, failed: Boolean(source.failure(key)),
                     emptyText: source.live ? "正在取回曲目…" : "这个歌单的曲目还没取到" };
        }
        if (key.startsWith("dailyHistory:")) {
            const date = key.slice(13), history = source.dailyHistory(), day = history ? history.byDate[date] : undefined;
            if (day === undefined) source.need(key); const tracks = day ? day.tracks : [];
            return { heading: "每日推荐", cover: source.sized(source.firstCover(tracks), 560), tracks: tracks, showReason: true, days: source.dailyDays(history),
                     facts: [{ label: source.dayLabel(date) }].concat(day ? [source.songs(tracks.length)] : []), description: "", failed: day === undefined && Boolean(source.failure(key)), emptyText: "正在取回这一天的推荐…" };
        }
        if (key.startsWith("radio:")) {
            const r = source.radio(Number(key.slice(6))), facts = [];
            if (r.dj && r.dj.name) facts.push({ label: r.dj.name });
            if (r.programCount > 0) facts.push({ value: Format.count(r.programCount), label: "期节目" });
            if (r.subCount > 0) facts.push({ value: Format.count(r.subCount), label: "人订阅" });
            return { heading: r.name || "", cover: source.sized(r.cover || "", 560), tracks: r.items, facts: facts, description: source.unindent(r.description || ""),
                     showAlbum: false, paging: r, failed: r.failed, emptyText: r.pending ? "正在取回节目…" : "这个电台还没有节目" };
        }
        if (key.startsWith("album:")) {
            const albumId = Number(key.slice(6)), al = nativeStore ? (source._keyedMeta("d", "album", albumId) || source.emptyAlbum(albumId, Boolean(source.failure(key)))) : source.album(albumId);
            if (nativeStore && !al.hasTracks) source.need(key);
            const year = al.publishTime > 0 ? new Date(al.publishTime).getFullYear() : 0, facts = [{ label: al.artist, artistId: al.artistId }];
            if (year > 0) facts.push({ label: String(year) });
            const alCount = nativeStore ? (al.trackCount || 0) : al.tracks.length; if (alCount > 0) facts.push(source.songs(alCount));
            return { heading: al.name, cover: source.sized(al.cover, 560), tracks: nativeStore ? [] : al.tracks, trackListKey: nativeStore ? key : "",
                     facts: facts, isAlbum: true, albumId: al.id, subscribed: al.subscribed === true, description: source.unindent(al.description) || (al.company ? "发行：" + al.company : ""),
                     failed: Boolean(source.failure(key)), emptyText: source.live ? "正在取回曲目…" : "这张专辑的曲目还没取到" };
        }
        const pl = source.d.playlist, facts = [{ label: "官方榜" }, source.songs(pl.count)];
        if (pl.plays > 0) facts.push({ value: Format.count(pl.plays), label: "次播放" });
        return { heading: pl.name, cover: source.sized(pl.cover, 560), tracks: nativeStore ? [] : source.d.tracks, trackListKey: nativeStore ? "hot" : "",
                 ranked: true, facts: facts, description: pl.description, emptyText: "榜单暂时为空", listId: pl.id || 0, owned: false,
                 subscribed: source.myPlaylists.some(m => m.id === pl.id && !m.owned), playlistId: 0 };
    }
}
