.pragma library

function duration(seconds) {
    const total = Math.floor(seconds || 0); if (total <= 0) return "";
    const h = Math.floor(total / 3600), m = Math.floor(total % 3600 / 60), s = total % 60, pad = n => (n < 10 ? "0" : "") + n;
    return h > 0 ? h + ":" + pad(m) + ":" + pad(s) : m + ":" + pad(s);
}
function spoken(seconds) {
    const total = Math.floor(seconds || 0); if (total <= 0) return "";
    const h = Math.floor(total / 3600), m = Math.floor(total % 3600 / 60);
    return h > 0 ? h + " 小时" + (m > 0 ? " " + m + " 分钟" : "") : m > 0 ? m + " 分钟" : "不到 1 分钟";
}
function elapsed(seconds) { return duration(seconds) || "0:00"; }
function restriction(fee) { return fee === 1 ? "VIP" : fee === 4 ? "付费" : ""; }
function blockedBy(track, vip) { return !track || track.playable !== false ? "" : track.blockedBy === "vip" && vip ? "" : (track.blockedBy || "unavailable"); }

function commentTime(ms) {
    if (!ms) return "";
    const d = new Date(ms), now = new Date(), pad = n => (n < 10 ? "0" : "") + n;
    if (d.toDateString() === now.toDateString()) return pad(d.getHours()) + ":" + pad(d.getMinutes());
    const md = (d.getMonth() + 1) + "月" + d.getDate() + "日";
    return d.getFullYear() === now.getFullYear() ? md : d.getFullYear() + "年" + md;
}
function ago(ms) {
    if (!ms) return "";
    const minutes = Math.floor((Date.now() - ms) / 60000);
    if (minutes < 1) return "刚刚"; if (minutes < 60) return minutes + " 分钟前";
    if (minutes < 24 * 60) return Math.floor(minutes / 60) + " 小时前";
    const y = new Date(); y.setDate(y.getDate() - 1);
    return new Date(ms).toDateString() === y.toDateString() ? "昨天" : commentTime(ms);
}
function qualityLevel(level) { return ({ auto: "自动", standard: "标准", higher: "较高", exhigh: "极高", lossless: "无损", hires: "Hi-Res" })[level] || "自动"; }
function quality(q) { return q === "hires" ? "Hi-Res" : q === "lossless" ? "无损" : ""; }
function count(n) { const s = (v, d) => v.toFixed(d).replace(/\.0$/, ""); return n >= 1e8 ? s(n / 1e8, 1) + " 亿" : n >= 1e4 ? s(n / 1e4, n >= 1e5 ? 0 : 1) + " 万" : String(n); }
function corner(n) { return n >= 1e5 ? "10w+" : n >= 1e4 ? Math.floor(n / 1e4) + "w+" : n >= 1e3 ? "999+" : n > 0 ? String(n) : ""; }
function artistLinks(track) {
    if (!track) return [];
    if (track.artists && track.artists.length > 0) return track.artists.map(a => ({ text: a.name, artistId: a.id }));
    return track.artist ? track.artist.split(" / ").map((n, i) => ({ text: n, artistId: i === 0 ? track.artistId : 0 })) : [];
}
