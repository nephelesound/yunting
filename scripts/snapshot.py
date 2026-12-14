#!/usr/bin/env python3
"""给 QML 原型生成真实数据快照: scripts/snapshot.py [--anonymous] [--out DIR]"""
import json, math, os, re, sys, time, urllib.parse, urllib.request

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
OUT = sys.argv[sys.argv.index("--out") + 1] if "--out" in sys.argv else os.path.join(ROOT, "prototype")
COOKIE_FILE = os.path.join(os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share"), "netease-cloud-music-gtk4", "cookies.json")
HOT_CHART, RADAR, CURRENT = 3778678, 3136952023, 2
VOICE_PLACEHOLDER = "[发布了语音，请前往最新移动端版本查看]"

def cookie_header():
    if "--anonymous" in sys.argv or not os.path.exists(COOKIE_FILE): return ""
    jar = {c["raw_cookie"].split(";", 1)[0].partition("=")[0]: c["raw_cookie"].split(";", 1)[0].partition("=")[2] for c in json.load(open(COOKIE_FILE))}
    return "; ".join(f"{k}={jar[k]}" for k in ("MUSIC_U", "__csrf", "NMTID") if k in jar)

COOKIE = cookie_header()

def get(path, personal=False):
    headers = {"Referer": "https://music.163.com", "User-Agent": "Mozilla/5.0 (X11; Linux x86_64) Chrome/140.0"}
    if personal and COOKIE: headers["Cookie"] = COOKIE
    with urllib.request.urlopen(urllib.request.Request("https://music.163.com/" + path, headers=headers), timeout=15) as r:
        return json.load(r)

def number(v): return v if isinstance(v, (int, float)) and not isinstance(v, bool) else 0
def truthy(v): return False if v is None else v if isinstance(v, bool) else (v != 0 if isinstance(v, (int, float)) else True)
def sized(url, px): return f"{url}?param={px}y{px}" if url else ""
def privilege_index(ps): return {p.get("id"): p for p in ps or [] if isinstance(p, dict)}

def playability(song, priv=None):
    priv = priv or song.get("privilege") or {}
    if not priv:
        fee = number(song.get("fee"))
        return (False, "paid") if fee == 4 else (False, "vip") if fee == 1 else (True, "")
    fee = number(priv.get("fee")) if "fee" in priv else number(song.get("fee"))
    if number(priv.get("st")) < 0: return False, "unavailable"
    if truthy(priv.get("cs")) or number(priv.get("pl")) > 0: return True, ""
    if fee == 1: return False, "vip"
    if fee == 4 and not truthy(priv.get("payed")): return False, "paid"
    return False, "unavailable"

def track(s, reason="", priv=None):
    artists = s.get("ar") or s.get("artists") or []
    album = s.get("al") or s.get("album") or {}
    alias = s.get("alia") or s.get("alias") or s.get("tns") or s.get("transNames") or [""]
    playable, blocked = playability(s, priv)
    return {
        "id": s["id"], "name": s["name"], "artist": " / ".join(a["name"] for a in artists),
        "artistId": artists[0].get("id") or 0 if artists else 0,
        "artists": [{"id": a.get("id") or 0, "name": a["name"]} for a in artists],
        "albumId": album.get("id") or 0, "album": album.get("name") or "",
        "dur": (s.get("dt") or s.get("duration") or 0) // 1000, "fee": number(s.get("fee")),
        "cover": sized(album.get("picUrl"), 120), "alias": alias[0],
        "quality": "hires" if (s.get("hr") or s.get("hrMusic")) else ("lossless" if (s.get("sq") or s.get("sqMusic")) else ""),
        "mv": s.get("mv") or s.get("mvid") or 0, "playable": playable, "blockedBy": blocked, "reason": reason,
    }

def tracks(items, privileges=(), reasons=None):
    reasons, index = reasons or {}, privilege_index(privileges)
    return [track(s, reasons.get(s.get("id")) or "", index.get(s.get("id"))) for s in items]

def vip_level(user):
    rights = user.get("vipRights") or {}
    if (rights.get("redplus") or {}).get("rights") is True: return "svip"
    return "vip" if (rights.get("associator") or {}).get("rights") is True or (user.get("vipType") or 0) > 0 else ""

def parse_lrc(lrc, tlyric=""):
    def stamps(text):
        out = {}
        for raw in text.splitlines():
            line, times = raw.strip(), []
            while m := re.match(r"\[(\d+):(\d+)(?:[.:](\d+))?\]", line):
                times.append(int(m[1]) * 60 + int(m[2]) + (float("0." + m[3]) if m[3] else 0))
                line = line[m.end():]
            body = re.sub(r"<\d+:\d+(?:[.:]\d+)?>", "", line).strip()
            for t in times if body else []: out.setdefault(math.floor(t * 100 + 0.5) / 100, body)
        return dict(sorted(out.items()))
    tr = stamps(tlyric)
    timed = [{"t": t, "text": text, "tr": tr.get(t, "")} for t, text in stamps(lrc).items()]
    return timed if timed else [{"t": -1.0, "text": line, "tr": ""} for line in map(str.strip, lrc.splitlines()) if line and not line.startswith(("{", "["))]

def cloud_track(item):
    if item.get("simpleSong"):
        t = track(item["simpleSong"]); t["playable"], t["blockedBy"] = True, ""; return t
    return {"id": item.get("songId") or 0, "name": item.get("songName") or item.get("fileName") or "",
            "artist": item.get("artist") or "", "artistId": 0, "artists": [], "albumId": 0,
            "album": item.get("album") or "", "dur": 0, "fee": 0, "cover": "", "alias": "",
            "quality": "", "mv": 0, "playable": True, "blockedBy": "", "reason": ""}

def song_details(ids, personal=True):
    out, ids = {}, list(dict.fromkeys(i for i in ids if i))
    for start in range(0, len(ids), 250):
        c = "[" + ",".join('{"id":%s}' % i for i in ids[start:start + 250]) + "]"
        resp = get("api/v3/song/detail?c=" + urllib.parse.quote(c, safe=""), personal=personal)
        index = privilege_index(resp.get("privileges") or [])
        for s in resp.get("songs") or []: out[s["id"]] = track(s, privilege=index.get(s.get("id")))
    return out

def complete_playlist(pl, personal=True, privileges=()):
    index = privilege_index(privileges)
    loaded = [track(s, privilege=index.get(s.get("id"))) for s in pl.get("tracks") or []]
    ids = [t.get("id") for t in pl.get("trackIds") or []]
    if not ids: return loaded
    by_id = {t["id"]: t for t in loaded}
    missing = [i for i in ids if i and i not in by_id]
    if missing: by_id.update(song_details(missing, personal=personal))
    return [by_id[i] for i in ids if i and i in by_id]

def playlist_card(p, cover_key):
    creator = p.get("creator") or {}
    return {"id": p["id"], "name": p["name"], "cover": sized(p.get(cover_key), 300), "count": p.get("trackCount") or 0,
            "description": (p.get("description") or "").split("\n")[0], "playCount": p.get("playCount") or 0,
            "creatorId": creator.get("userId") or 0, "creatorName": creator.get("nickname") or "",
            "updateTime": p.get("updateTime") or 0, "subscribed": bool(p.get("subscribed")), "reason": p.get("copywriter") or ""}

def js(name, value): return f"var {name} = {json.dumps(value, ensure_ascii=False, indent=1)}\n"
def write(name, header, parts):
    os.makedirs(OUT, exist_ok=True); path = os.path.join(OUT, name)
    with open(path, "w") as f: f.write(".pragma library\n\n// " + header + "\n\n" + "\n".join(parts))
    print("wrote", os.path.relpath(path, ROOT))

def comment_voice(c):
    res = c.get("contentResource") or {}
    url = (res.get("url") or "") if res.get("resourceType") == 1014 else ""
    if not url: return {"url": "", "seconds": 0, "text": ""}
    ms = c.get("voiceDurationMillSecond") or round((res.get("duration") or 0) * 1000)
    return {"url": url, "seconds": (ms + 500) // 1000, "text": (c.get("voiceExt") or {}).get("asrText") or ""}

def hot_comments(song_id):
    resp = get(f"api/v2/resource/comments?threadId=R_SO_4_{song_id}&pageNo=1&pageSize=10&sortType=2")
    def item(c):
        u, v = c.get("user") or {}, comment_voice(c)
        content = c.get("content") or ""
        return {"user": u.get("nickname") or "", "userId": u.get("userId") or 0, "avatar": sized(u.get("avatarUrl"), 96),
                "avatarPendant": (c.get("pendantData") or {}).get("imageUrl") or "",
                "identityIcon": (u.get("avatarDetail") or {}).get("identityIconUrl") or "", "vipLevel": vip_level(u),
                "content": content.replace(VOICE_PLACEHOLDER, "").strip() if v["url"] else content,
                "likes": c.get("likedCount") or 0, "time": c.get("time") or 0, "id": c.get("commentId") or 0,
                "liked": bool(c.get("liked")), "parentId": c.get("parentCommentId") or 0,
                "beReplied": [{"id": r.get("beRepliedCommentId") or 0, "content": r.get("content") or "",
                               "userId": (r.get("user") or {}).get("userId") or 0, "user": (r.get("user") or {}).get("nickname") or ""}
                              for r in (c.get("beReplied") or [])],
                "replyCount": (c.get("showFloorComment") or {}).get("replyCount") or 0, "voice": v}
    return {"songId": song_id, "total": (resp.get("data") or {}).get("totalCount") or 0,
            "items": [item(c) for c in ((resp.get("data") or {}).get("comments") or [])[:10]]}

def anonymous():
    top = get("api/toplist/detail")["list"]
    hot_resp = get(f"api/v6/playlist/detail?id={HOT_CHART}&n=1000")
    hot = hot_resp["playlist"]
    tracks_list = complete_playlist(hot, personal=False, privileges=hot_resp.get("privileges") or [])
    lyric = get(f"api/song/lyric?id={tracks_list[CURRENT]['id']}&lv=-1&tv=-1")
    lyrics = parse_lrc(lyric.get("lrc", {}).get("lyric", ""), (lyric.get("tlyric") or {}).get("lyric") or "")
    pure_music = bool(lyric.get("pureMusic") or lyric.get("nolyric"))
    toplists = [{"id": t["id"], "name": t["name"], "cover": sized(t.get("coverImgUrl"), 300), "update": t.get("updateFrequency") or "",
                 "count": t.get("trackCount") or 0, "preview": [{"name": p["first"], "artist": p["second"]} for p in (t.get("tracks") or [])]} for t in top[:12]]
    playlist = {"id": hot["id"], "name": hot["name"], "cover": sized(hot.get("coverImgUrl"), 400),
                "description": (hot.get("description") or "").split("\n")[0], "count": hot["trackCount"], "plays": hot["playCount"]}
    q = urllib.parse.quote("林俊杰")
    found_songs = [track(s) for s in get(f"api/search/get?s={q}&type=1&limit=100")["result"]["songs"]]
    details = song_details([s["id"] for s in found_songs], personal=False)
    search = {
        "query": "林俊杰", "songs": [details.get(s["id"], s) for s in found_songs],
        "artists": [{"id": a["id"], "name": a["name"], "cover": sized(a.get("picUrl") or a.get("img1v1Url"), 300), "albums": a.get("albumSize") or 0}
                    for a in get(f"api/search/get?s={q}&type=100&limit=30")["result"]["artists"]],
        "playlists": [{"id": p["id"], "name": p["name"], "cover": sized(p.get("coverImgUrl"), 300), "count": p.get("trackCount") or 0,
                       "creator": (p.get("creator") or {}).get("nickname") or "", "creatorId": (p.get("creator") or {}).get("userId") or 0,
                       "description": (p.get("description") or "").split("\n")[0], "playCount": p.get("playCount") or 0}
                      for p in get(f"api/search/get?s={q}&type=1000&limit=30")["result"]["playlists"]],
        "albums": [{"id": a["id"], "name": a["name"], "artist": (a.get("artist") or {}).get("name") or "", "cover": sized(a.get("picUrl"), 300),
                    "year": time.localtime((a.get("publishTime") or 0) // 1000).tm_year if (a.get("publishTime") or 0) > 0 else 0}
                   for a in get(f"api/search/get?s={q}&type=10&limit=30")["result"]["albums"]],
        "mvs": [{"id": m["id"], "name": m["name"], "cover": sized(m.get("cover"), 300), "artist": m.get("artistName") or "",
                 "artistId": m.get("artistId") or 0, "duration": (m.get("duration") or 0) // 1000, "playCount": m.get("playCount") or 0}
                for m in get(f"api/search/get?s={q}&type=1004&limit=12")["result"]["mvs"]],
    }
    hot_searches = [{"word": h.get("searchWord") or "", "note": h.get("content") or "", "score": h.get("score") or 0}
                    for h in (get("api/hotsearchlist/get").get("data") or [])[:20]]
    null_slots = ["commentPage", "searchUsers", "searchRadios", "artistSongs", "inbox", "inboxThread", "listenTotal", "listenRealtime",
                  "listenRank", "notifications", "userFollows", "userFolloweds", "userLevel", "userSubcount", "commentReplies", "lyricsNew",
                  "playlistCommentPage", "playlistCommentReplies", "commentNotices", "notices", "forwards", "userEvents", "dynamicCover",
                  "radio", "newSongs", "newAlbums", "highquality", "highqualityTags", "recommendedMvs", "recommendedPrograms", "searchSuggest",
                  "defaultSearch", "similarSongs", "similarPlaylists", "friendsListening", "playlistCatalogue", "heartFrom"]
    parts = [js("toplists", toplists), js("playlist", playlist), js("tracks", tracks_list),
             js("lyrics", {str(tracks_list[CURRENT]["id"]): {"lines": lyrics, "pureMusic": pure_music}}),
             js("comments", hot_comments(tracks_list[CURRENT]["id"])), js("search", search), js("hotSearches", hot_searches),
             js("playlistComments", {"playlistId": 0, "items": []})]
    parts += [js(k, {}) for k in ("artist", "album", "mv", "user", "wiki", "song")] + [js(k, None) for k in null_slots]
    write("Data.js", f"匿名接口快照（{time.strftime('%Y-%m-%d')}），由 scripts/snapshot.py 生成", parts)
    return tracks_list

def personal(hot_tracks):
    data = {"account": None, "daily": None, "dailyHistory": None, "heart": None, "radar": None, "liked": None, "likedIds": [],
            "mine": [], "recent": None, "cloud": None, "subscribed": [], "playlistDetails": {}}
    profile = (get("api/nuser/account/get", personal=True) if COOKIE else {}).get("profile") or {}
    uid = profile.get("userId")
    if uid:
        data["account"] = {"id": uid, "name": profile["nickname"], "vip": (profile.get("vipType") or 0) > 0,
                           "vipType": profile.get("vipType") or 0, "vipLevel": vip_level(profile),
                           "avatarPendant": (profile.get("pendantData") or {}).get("imageUrl") or "",
                           "identityIcon": (profile.get("avatarDetail") or {}).get("identityIconUrl") or "",
                           "level": profile.get("level") or 0, "listenSongs": profile.get("listenSongs") or 0,
                           "signature": profile.get("signature") or "", "followed": bool(profile.get("followed")),
                           "follows": profile.get("follows") or 0, "followeds": profile.get("followeds") or 0,
                           "playlistCount": profile.get("playlistCount") or 0, "createTime": profile.get("createTime") or 0,
                           "mutual": bool(profile.get("mutual")), "avatar": sized(profile.get("avatarUrl"), 96),
                           "background": sized(profile.get("backgroundUrl"), 1200)}
        daily_resp = get("api/v3/discovery/recommend/songs", personal=True); daily = daily_resp["data"]
        reasons = {r.get("songId"): r.get("reason") or "" for r in daily.get("recommendReasons") or []}
        data["daily"] = {"date": time.strftime("%m月%d日").lstrip("0"), "day": time.strftime("%d").lstrip("0"),
                         "tracks": tracks(daily["dailySongs"][:30], daily.get("privileges") or daily_resp.get("privileges") or [], reasons)}
        lists = get(f"api/user/playlist?uid={uid}&limit=1000&offset=0", personal=True)["playlist"]
        data["likedIds"] = get(f"api/song/like/get?uid={uid}", personal=True).get("ids") or []
        liked_resp = get(f"api/v6/playlist/detail?id={lists[0]['id']}&n=1000", personal=True); liked = liked_resp["playlist"]
        data["liked"] = {"id": liked["id"], "count": liked["trackCount"],
                         "tracks": complete_playlist(liked, personal=True, privileges=liked_resp.get("privileges") or [])}
        data["mine"] = [playlist_card(p, "coverImgUrl") for p in lists[1:] if (p.get("creator") or {}).get("userId") == uid]
        seed = data["liked"]["tracks"][0]
        heart = get(f"api/playmode/intelligence/list?songId={seed['id']}&type=fromPlayAll&playlistId={lists[0]['id']}&startMusicId={seed['id']}&count=1", personal=True)
        heart_priv = privilege_index(heart.get("privileges") or [])
        data["heart"] = {"seed": seed, "tracks": [track(x["songInfo"], privilege=heart_priv.get(x["songInfo"].get("id"))) for x in (heart.get("data") or [])[:30]]}
        radar_resp = get(f"api/v6/playlist/detail?id={RADAR}&n=1000", personal=True); radar = radar_resp["playlist"]
        data["radar"] = {"id": radar["id"], "name": "私人雷达", "description": radar["name"], "cover": sized(radar.get("coverImgUrl"), 300),
                         "tracks": complete_playlist(radar, personal=True, privileges=radar_resp.get("privileges") or [])}
        data["playlists"] = [dict(playlist_card(p, "picUrl"), tracks=[], description="")
                             for p in (get("api/v1/discovery/recommend/resource", personal=True).get("recommend") or [])]
        for card in data["playlists"][:6]:
            pl_resp = get(f"api/v6/playlist/detail?id={card['id']}&n=1000", personal=True); pl = pl_resp["playlist"]
            data["playlistDetails"][str(card["id"])] = {
                "tracks": complete_playlist(pl, personal=True, privileges=pl_resp.get("privileges") or []),
                "description": (pl.get("description") or "").split("\n")[0], "name": pl.get("name") or "",
                "cover": sized(pl.get("coverImgUrl"), 400), "count": pl.get("trackCount") or 0,
                "privacy": pl.get("privacy") or 0, "tags": pl.get("tags") or [], "id": card["id"]}
        recent_resp = get("api/play-record/song/list?limit=300", personal=True); record = recent_resp.get("data") or {}
        recent_priv = privilege_index(record.get("privileges") or recent_resp.get("privileges") or [])
        data["recent"] = {"total": record.get("total") or 0, "tracks": [track(x["data"], privilege=recent_priv.get(x["data"].get("id"))) for x in (record.get("list") or [])]}
        cloud_items, cloud_offset, cloud_resp = [], 0, {}
        while cloud_offset < 1000:
            cloud_resp = get(f"api/v1/cloud/get?limit=200&offset={cloud_offset}", personal=True)
            page = cloud_resp.get("data") or []; cloud_items.extend(page); cloud_offset += len(page)
            if not page or cloud_offset >= (cloud_resp.get("count") or 0): break
        data["cloud"] = {"count": cloud_resp.get("count") or 0, "size": cloud_resp.get("size") or 0,
                         "maxSize": int(cloud_resp.get("maxSize") or 0), "tracks": [cloud_track(x) for x in cloud_items]}
        data["subscribed"] = [playlist_card(p, "coverImgUrl") for p in lists[1:] if (p.get("creator") or {}).get("userId") != uid]
        similar_seed = seed
    else:
        data["playlists"] = [dict(playlist_card(p, "picUrl"), tracks=[], description="") for p in get("api/personalized/playlist?limit=12")["result"]]
        similar_seed = hot_tracks[0]
    data["fm"] = {"tracks": tracks(get("api/v1/radio/get", personal=True).get("data") or [])}
    data["similar"] = {"seed": similar_seed, "tracks": tracks(get(f"api/v1/discovery/simiSong?songid={similar_seed['id']}&limit=20").get("songs") or [])}
    write("Personal.js", f"{'个人数据' if uid else '匿名替身（未找到登录 cookie）'}快照（{time.strftime('%Y-%m-%d')}），由 scripts/snapshot.py 生成，不入库",
          [js(k, v) for k, v in data.items()])

if __name__ == "__main__":
    if "--help" in sys.argv or "-h" in sys.argv: print(__doc__); sys.exit(0)
    personal(anonymous())
