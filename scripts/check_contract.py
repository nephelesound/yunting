#!/usr/bin/env python3
"""契约检查: check_contract.py <dump.json> <Data.js> <Personal.js>"""
import json, re, sys

TYPE_NAMES = {type(None): "null", bool: "bool", int: "number", float: "number", str: "string", list: "list", dict: "map"}
EMPTY_OK = {"data.lyrics", "data.comments.items", "data.search.songs", "data.search.artists",
            "data.search.playlists", "data.search.albums", "data.search.mvs", "personal.cloud.tracks"}
KEYED_BY_ID = {"data.lyrics", "data.artist", "data.album", "data.user", "data.mv", "data.wiki", "data.song", "personal.playlistDetails"}
FIRST_SCREEN = ("toplists", "tracks", "hotSearches")
TRACK_FIELDS = ("playable", "blockedBy")
COMMENT_FIELDS = ("replyCount", "voice")

def kind(value): return TYPE_NAMES.get(type(value), "unknown")

def walk(a, b, path, out):
    ta, tb = kind(a), kind(b)
    if ta != tb: out.append(f"{path}: expected {ta} got {tb}"); return
    if isinstance(a, dict) and path in KEYED_BY_ID:
        if a and b: walk(next(iter(a.values())), next(iter(b.values())), path + "{}", out)
        return
    if isinstance(a, dict):
        for marker, fields in ((("id", "fee"), TRACK_FIELDS), (("likes", "beReplied"), COMMENT_FIELDS)):
            if all(m in a for m in marker):
                for key in fields:
                    if key not in a and key not in b: out.append(f"{path}.{key}: missing from both sides")
        for k in sorted(set(a) | set(b)):
            if k not in a: out.append(f"{path}.{k}: expected missing got {kind(b[k])}")
            elif k not in b: out.append(f"{path}.{k}: expected {kind(a[k])} got missing")
            else: walk(a[k], b[k], f"{path}.{k}", out)
    elif isinstance(a, list):
        if a and b: walk(a[0], b[0], path + "[]", out)
        elif a and not b and path not in EMPTY_OK: out.append(f"{path}: expected non-empty list got empty")

def load_js(path):
    text = "\n".join(ln for ln in open(path, encoding="utf-8") if not ln.strip().startswith((".pragma", ".import", "//")))
    out = {m.group(1): json.loads(m.group(2)) for m in re.finditer(r"var (\w+) = (.*?)(?=\nvar \w+ = |\Z)", text, re.S)}
    missing = set(re.findall(r"^\s*var (\w+) =", text, re.M)) - set(out)
    if missing: sys.exit(f"{path}: unparseable vars: {sorted(missing)}")
    return out

def report(label, expected, actual):
    out = []; walk(expected, actual, label, out); return out

def main():
    if len(sys.argv) != 4: sys.exit(__doc__)
    dump_path, data_js, personal_js = sys.argv[1:]
    dump, ref = json.load(open(dump_path, encoding="utf-8")), load_js(data_js)
    if any(isinstance(ref.get(k), list) and ref[k] for k in FIRST_SCREEN) and not any(
            isinstance(dump.get("data", {}).get(k), list) and dump["data"][k] for k in FIRST_SCREEN):
        print(f"{dump_path}: dump 没有数据（首屏 toplists/tracks/hotSearches 全空）；检查网络后重新生成 dump。", file=sys.stderr)
        sys.exit(2)
    mismatches = report("data", ref, dump.get("data", {})) + report("personal", load_js(personal_js), dump.get("personal", {}))
    for line in mismatches: print(line)
    if mismatches: sys.exit(1)
    print("contract ok")

if __name__ == "__main__": main()
