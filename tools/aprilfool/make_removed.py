#!/usr/bin/env python3
"""Build the removed-songs pack zip (removed.zip) for PhiMe (aprilfool.cpp's second chapter, "PhiMeRemoved").

usage: python make_removed.py E:\\ChatGPT\\PhiMe\\media\\removed\\charts assets\\removed\\removed.zip

Input per song (media/removed/charts/<folder>/, made by Gemini's extract_removed.py): EZ/HD/IN/AT.json (or BND.json =
Winter's old SP), music.wav, illustration.png, info.txt ("Difficulty: EZ 7.5 / HD 7.9 / ...", "Charter: EZ: a | HD: b").
Output zip:
  index.txt  "phimeRemoved 1", then per song "song\t<id>\t<removed in>\t<version>\t<name>\t<composer>\t<illustrator>\t
             <orig songsId>\t<duration>\t<previewStart>\t<previewLen>\t<slot0>\t<slot1>\t<slot2>\t<slot3>",
             slot = "<level>|<constant>|<charter>|<notes>" or "" (no chart)
  <id>/chart_<level>.json, music.ogg, preview.ogg, cover.jpg, low.jpg, blur.jpg; chapter.jpg, chapter_blur.jpg
Charts are copied byte for byte, except formatVersion 1 (Winter's BND), converted to 3 (packed move events split,
speed events get floorPositions; the first speed event starts at 0 like the game's own v3 charts).
"""
from __future__ import annotations

import json
import shutil
import sys
import zipfile
from pathlib import Path

from PIL import Image, ImageFilter, ImageOps

sys.path.insert(0, str(Path(__file__).resolve().parent))
from make_pack import (  # noqa: E402
    BLUR_RADIUS, BLUR_SIZE, COVER_SIZE, compute_preview_window, count_chart_notes, decode_audio_duration_ffmpeg,
    make_song_images, run_ffmpeg, sanitize_field, save_jpeg_bytes)

HEADER = "phimeRemoved 1"
# id, folder, removed in, {file -> (slot, level name)}
SONGS = [
    ("RMTerritoryBattles", "テリトリーバトル", "3.7.0", {"EZ.json": (0, "EZ"), "HD.json": (1, "HD"), "IN.json": (2, "IN"), "AT.json": (3, "AT")}),
    ("RMDestination", "Destination", "1.6.6", {"EZ.json": (0, "EZ"), "HD.json": (1, "HD"), "IN.json": (2, "IN"), "AT.json": (3, "AT")}),
    ("RMAnomaly", "Anomaly", "1.6.6", {"EZ.json": (0, "EZ"), "HD.json": (1, "HD"), "IN.json": (2, "IN")}),
    ("RMWintercube", "Winter ↑cube↓ (Original mix)", "1.3.0", {"BND.json": (3, "SP")}),
]


def info(path: Path) -> dict[str, str]:
    d = {}
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        if ":" in line and not line.startswith((" ", "\t")):
            k, v = line.split(":", 1)
            d[k.strip()] = v.strip()
    return d


def per_level(s: str, sep_kv: str) -> dict[str, str]:
    """'EZ 7.5 / HD 7.9' (sep_kv ' ') or 'EZ: a | HD: b' (sep_kv ':') -> {level: value}"""
    out = {}
    parts = s.split("|") if sep_kv == ":" else s.split("/")
    for p in parts:
        p = p.strip()
        if sep_kv in p:
            k, v = p.split(sep_kv, 1)
            out[k.strip().split("(")[-1].rstrip(")")] = " ".join(v.split())
    return out


def v1_to_v3(raw: bytes) -> bytes:
    c = json.loads(raw.decode("utf-8-sig"))
    if c.get("formatVersion") != 1:
        return raw
    for l in c["judgeLineList"]:
        bpm = l["bpm"]
        for e in l["judgeLineMoveEvents"]:
            for a, b in (("start", "start2"), ("end", "end2")):
                v = int(e[a])
                e[a], e[b] = (v // 1000) / 880.0, (v % 1000) / 520.0
        fp = 0.0
        sp = l["speedEvents"]
        if sp and sp[0]["startTime"] < 0:
            sp[0]["startTime"] = 0
        for e in sp:
            e["floorPosition"] = fp
            fp += (e["endTime"] - e["startTime"]) * 1.875 / bpm * e["value"]
    c["formatVersion"] = 3
    return json.dumps(c, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


def collage(covers: list[Image.Image]) -> tuple[bytes, bytes]:
    canvas = Image.new("RGB", COVER_SIZE)
    w, h = COVER_SIZE[0] // 2, COVER_SIZE[1] // 2
    for i, c in enumerate(covers[:4]):
        canvas.paste(ImageOps.fit(c, (w, h), method=Image.Resampling.LANCZOS), ((i % 2) * w, (i // 2) * h))
    blur = canvas.resize(BLUR_SIZE, resample=Image.Resampling.LANCZOS).filter(ImageFilter.GaussianBlur(BLUR_RADIUS))
    return save_jpeg_bytes(canvas, 90), save_jpeg_bytes(blur, 85)


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    charts, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.parent / "_tmp_removed"
    shutil.rmtree(tmp, ignore_errors=True)
    tmp.mkdir(parents=True)
    rows, covers = [HEADER], []
    try:
        with zipfile.ZipFile(out, "w", allowZip64=True) as zf:
            for sid, folder, removed, files in SONGS:
                d = charts / folder
                inf = info(d / "info.txt")
                consts = per_level(inf.get("Difficulty", ""), " ")
                charters = per_level(inf.get("Charter", ""), ":")
                slots = [""] * 4
                for fname, (slot, lv) in files.items():
                    raw = (d / fname).read_bytes()
                    chart = v1_to_v3(raw)
                    notes = count_chart_notes(chart)
                    src_lv = fname[:-5]
                    const = consts.get(src_lv, "?")
                    try:
                        float(const)
                    except ValueError:
                        const = "1"
                    ch = sanitize_field(charters.get(src_lv, charters.get(lv, "-"))).replace("|", "/")
                    slots[slot] = f"{lv}|{const}|{ch}|{notes}"
                    zf.writestr(f"{sid}/chart_{lv}.json", chart, compress_type=zipfile.ZIP_DEFLATED)
                    print(f"{sid} {lv}: {notes} notes, {const}, {ch}{' (v1 -> v3)' if chart is not raw else ''}")
                music = tmp / f"{sid}.ogg"
                run_ffmpeg(["-i", str(d / "music.wav"), "-vn", "-c:a", "libvorbis", "-q:a", "6", "-ar", "44100",
                            "-ac", "2", str(music)])
                dur = decode_audio_duration_ffmpeg(music)
                ps, pl = compute_preview_window(dur)
                prev = tmp / f"{sid}_p.ogg"
                af = (f"atrim=start={ps:.3f}:duration={pl:.3f},asetpts=PTS-STARTPTS,afade=t=in:st=0:d=0.3,"
                      f"afade=t=out:st={max(0.0, pl - 1):.3f}:d=1.0")
                run_ffmpeg(["-i", str(d / "music.wav"), "-vn", "-af", af, "-c:a", "libvorbis", "-q:a", "6",
                            "-ar", "44100", "-ac", "2", str(prev)])
                cover, cb, lb, bb = make_song_images(d / "illustration.png")
                covers.append(cover)
                zf.writestr(f"{sid}/music.ogg", music.read_bytes(), compress_type=zipfile.ZIP_STORED)
                zf.writestr(f"{sid}/preview.ogg", prev.read_bytes(), compress_type=zipfile.ZIP_STORED)
                zf.writestr(f"{sid}/cover.jpg", cb, compress_type=zipfile.ZIP_STORED)
                zf.writestr(f"{sid}/low.jpg", lb, compress_type=zipfile.ZIP_STORED)
                zf.writestr(f"{sid}/blur.jpg", bb, compress_type=zipfile.ZIP_STORED)
                rows.append("\t".join(["song", sid, removed, sanitize_field(inf.get("Version", "-").split(" ")[0]),
                                       sanitize_field(inf.get("Title", sid)), sanitize_field(inf.get("Composer", "-")),
                                       sanitize_field(inf.get("Illustrator", "-")), sanitize_field(inf.get("SongID", sid)),
                                       f"{dur:.3f}", f"{ps:.1f}", f"{pl:.1f}", *slots]))
            cj, cbj = collage(covers)
            zf.writestr("chapter.jpg", cj, compress_type=zipfile.ZIP_STORED)
            zf.writestr("chapter_blur.jpg", cbj, compress_type=zipfile.ZIP_STORED)
            zf.writestr("index.txt", ("\n".join(rows) + "\n").encode("utf-8"), compress_type=zipfile.ZIP_DEFLATED)
        with zipfile.ZipFile(out) as zf:  # self-check
            for r in rows[1:]:
                c = r.split("\t")
                assert len(c) == 15, r
                for s in c[11:]:
                    if s:
                        lv = s.split("|")[0]
                        j = json.loads(zf.read(f"{c[1]}/chart_{lv}.json"))
                        assert j["formatVersion"] == 3 and j["judgeLineList"]
        print(f"OK {out} {out.stat().st_size / 1048576:.1f} MB, {len(rows) - 1} songs")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
