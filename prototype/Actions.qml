// 请求总线
pragma Singleton
import QtQuick

QtObject {
    signal trackMenuRequested(var track, var context); signal artistRequested(real id); signal albumRequested(real id)
    signal mvRequested(real id); signal userRequested(real id); signal playlistRequested(real id); signal radioRequested(real id)
    signal logoutRequested(); signal playlistMenuRequested(var playlist); signal newPlaylistRequested(); signal importPlaylistRequested()
    signal likeToggleRequested(var track); signal playRequested(var tracks, int index); signal playNowRequested(var track)
    signal linkRequested(string kind, real id); signal listenJoinRequested(string roomId, string inviterId)
    signal inboxRequested(); signal aboutRequested()

    function clearFocusWithin(row: Item) {
        const focused = row.Window.activeFocusItem;
        for (let item = focused; item; item = item.parent) if (item === row) { focused.focus = false; return; }
    }
    function play(tracks, index) { if (index >= 0 && index < tracks.length) playRequested(tracks, index); }
    function trackMenu(track, context) { trackMenuRequested(track, context || {}); }
    function toggleLike(track) { if (track) likeToggleRequested(track); }
    function openArtist(id) { if (id > 0) artistRequested(id); }
    function openAlbum(id) { if (id > 0) albumRequested(id); }
    function openMv(id) { if (id > 0) mvRequested(id); }
    function openUser(id) { if (id > 0) userRequested(id); }
    function openPlaylist(id) { if (id > 0) playlistRequested(id); }
    function openRadio(id) { if (id > 0) radioRequested(id); }
    function canOpen(resource) { return Boolean(resource) && (resource.track ? true : resource.id > 0 && ["song", "playlist", "album", "mv", "artist"].indexOf(resource.kind) >= 0); }
    function openResource(resource) {
        if (!canOpen(resource)) return;
        if (resource.track) play([resource.track], 0);
        else if (resource.kind === "song")
            play([{ id: resource.id, name: resource.name || "", artist: resource.artist || "", album: "", albumId: 0, artistId: 0,
                    artists: [{ id: 0, name: resource.artist || "" }], dur: 0, fee: 0, cover: resource.cover || "", alias: "", quality: "", reason: "", mv: 0, playable: true }], 0);
        else if (resource.kind === "playlist") openPlaylist(resource.id);
        else if (resource.kind === "album") openAlbum(resource.id);
        else if (resource.kind === "mv") openMv(resource.id);
        else if (resource.kind === "artist") openArtist(resource.id);
    }
    function openLink(kind, id) { if (kind && id > 0) linkRequested(kind, id); }
    function joinListen(roomId, inviterId) { if (roomId) listenJoinRequested(roomId, inviterId || ""); }
    function openInbox() { inboxRequested(); }
    function openAbout() { aboutRequested(); }
}
