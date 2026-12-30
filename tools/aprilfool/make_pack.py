#!/usr/bin/env python3
"""Build the April Fools song pack zip (aprilfool.zip) for PhiMe."""

from __future__ import annotations

import argparse
import base64
import gc
import io
import json
import shutil
import struct
import subprocess
import sys
import zipfile
from dataclasses import dataclass
from pathlib import Path

from PIL import Image, ImageFilter, ImageOps
import UnityPy

DEFAULT_APK_DIR = Path(r"E:\ChatGPT\PhiMe\media\aprilfools\apk")
EXTRAS_DIR = Path(r"E:\ChatGPT\PhiMe\media\aprilfools\extras")
INDEX_HEADER = "phimeAprilFool 1"

# Order in this table defines the song order inside the pack.
SONGS: list[tuple[str, int, str]] = [
    ("AF2021WaveTapper", 2021, r"2021_1.6.5\WaveTapper"),
    ("AF2021Spasmodic", 2021, r"2021_1.6.5\Spasmodic(Haocore Mix)"),
    ("AF2022HAZARD", 2022, r"2022_2.1.4\HAZARD"),
    ("AF2022Sigma105", 2022, r"2022_2.1.4\Sigma (Haocore Mix) ~ 105秒の伝説 ~"),
    ("AF2022SigmaTulip", 2022, r"2022_2.1.4\Sigma (Haocore Mix) ~ Regrets of the Yellow Tulip ~"),
    ("AF2023Yukifuri", 2023, r"2023_2.5.1\今年も「雪降り、メリクリ」目指して頑張ります！！"),
    ("AF2024Retribution", 2024, r"2024_3.5.2\Retribution ~ Cycle of Redemption ~"),
    ("AF2025Dlyrotz", 2025, r"2025_3.12.0\Dlyrotz -SUPER ULTIMATE AMAZING AWESOME PRO MAX EXTRA REMIX-"),
    ("AF2026Oblivion", 2026, r"2026_3.19.0.1\Oblivion_ PHIN"),
]

# Explicit fallback mapping when a chart folder lacks music or illustration:
# song_id -> (relative path inside --apk-dir, addressable track id)
MEDIA_FALLBACK: dict[str, tuple[str, str]] = {
    "AF2022HAZARD": (r"2.1.4\main.57.com.PigeonGames.Phigros.obb", "HAZARD.Limpid.0"),
}

COVER_SIZE = (2048, 1080)
LOW_SIZE = (512, 270)
BLUR_SIZE = (256, 135)
BLUR_RADIUS = 6


@dataclass
class SongEntry:
    song_id: str
    year: int
    version: str
    title: str
    composer: str
    charter: str
    illustrator: str
    orig_song_id: str
    notes: int
    duration_sec: float
    preview_start: float
    preview_len: float
    chart_src: Path
    file_sizes: dict[str, int]


def sanitize_field(value: str, fallback: str = "-") -> str:
    cleaned = " ".join(value.replace("\t", " ").replace("\r", " ").replace("\n", " ").split())
    return cleaned if cleaned else fallback


def parse_info_txt(info_path: Path) -> dict[str, str]:
    if not info_path.is_file():
        raise FileNotFoundError(f"Missing info.txt: {info_path}")
    data: dict[str, str] = {}
    for line in info_path.read_text(encoding="utf-8-sig").splitlines():
        if ":" not in line or line.startswith((" ", "\t")):
            continue
        k, v = line.split(":", 1)
        k = k.strip()
        if k in ("Title", "Composer", "Charter", "Illustrator", "SongID", "Version", "SourceAPK"):
            data[k] = v.strip()
    return data


def parse_catalog_all(zf: zipfile.ZipFile) -> dict[str, str]:
    cat = json.loads(zf.read("assets/aa/catalog.json"))
    kd = base64.b64decode(cat["m_KeyDataString"])
    bd = base64.b64decode(cat["m_BucketDataString"])
    ed = base64.b64decode(cat["m_EntryDataString"])

    def read_obj(buf: bytes, off: int):
        t = buf[off]
        off += 1
        if t == 0:
            n = struct.unpack_from("<i", buf, off)[0]
            return buf[off + 4 : off + 4 + n].decode("ascii", "replace")
        if t == 1:
            n = struct.unpack_from("<i", buf, off)[0]
            return buf[off + 4 : off + 4 + n].decode("utf-16-le", "replace")
        if t == 4:
            return struct.unpack_from("<i", buf, off)[0]
        return None

    nb = struct.unpack_from("<i", bd, 0)[0]
    p = 4
    buckets = []
    for _ in range(nb):
        koff, nent = struct.unpack_from("<ii", bd, p)
        p += 8
        ents = list(struct.unpack_from(f"<{nent}i", bd, p))
        p += 4 * nent
        buckets.append((read_obj(kd, koff), ents))

    ne = struct.unpack_from("<i", ed, 0)[0]
    p = 4
    entries = []
    for _ in range(ne):
        entries.append(struct.unpack_from("<7i", ed, p))
        p += 28

    internal_ids = cat["m_InternalIds"]
    prefix = "{UnityEngine.AddressableAssets.Addressables.RuntimePath}/"
    result: dict[str, str] = {}
    for key, ents in buckets:
        if not (isinstance(key, str) and ents):
            continue
        dep_idx = entries[ents[0]][2]
        if not (0 <= dep_idx < len(buckets)):
            continue
        dep_ents = buckets[dep_idx][1]
        if not dep_ents:
            continue
        bid = internal_ids[entries[dep_ents[0]][0]]
        if bid.startswith(prefix):
            bid = "assets/aa/" + bid[len(prefix) :]
        result[key] = bid
    return result


def extract_texture_from_bundle(zf: zipfile.ZipFile, bundle_path: str, tmp_bundle: Path, out_png: Path) -> bool:
    tmp_bundle.write_bytes(zf.read(bundle_path))
    env = UnityPy.load(str(tmp_bundle))
    ok = False
    for obj in env.objects:
        if obj.type.name in ("Texture2D", "Sprite"):
            try:
                img = obj.read().image
                if img is not None:
                    img.save(out_png)
                    ok = True
                    break
            except Exception:
                continue
    del env
    gc.collect()
    return ok


def extract_audio_from_bundle(zf: zipfile.ZipFile, bundle_path: str, tmp_bundle: Path, out_dir: Path) -> Path | None:
    tmp_bundle.write_bytes(zf.read(bundle_path))
    env = UnityPy.load(str(tmp_bundle))
    saved: Path | None = None
    for obj in env.objects:
        if obj.type.name == "AudioClip":
            try:
                ac = obj.read()
                samples = ac.samples
                if samples:
                    fname, raw = next(iter(samples.items()))
                    ext = Path(fname).suffix or ".wav"
                    out_p = out_dir / f"music{ext}"
                    out_p.write_bytes(raw)
                    saved = out_p
                    break
            except Exception:
                continue
    del env
    gc.collect()
    return saved


def find_fallback_archives(
    song_id: str,
    version: str,
    orig_song_id: str,
    source_apk: str,
    apk_dir: Path,
) -> tuple[list[Path], list[str]]:
    archives: list[Path] = []
    track_ids: list[str] = []

    if song_id in MEDIA_FALLBACK:
        rel_archive, track_id = MEDIA_FALLBACK[song_id]
        archives.append(apk_dir / rel_archive)
        track_ids.append(track_id)

    ver_dir = apk_dir / version
    if source_apk:
        cand = ver_dir / source_apk
        if cand not in archives:
            archives.append(cand)
    if ver_dir.is_dir():
        for ext in ("*.obb", "*.apk"):
            for p in sorted(ver_dir.glob(ext)):
                if p not in archives:
                    archives.append(p)

    if orig_song_id and orig_song_id not in track_ids:
        track_ids.append(orig_song_id)

    return [p for p in archives if p.is_file()], track_ids


def resolve_media(
    song_id: str,
    song_dir: Path,
    version: str,
    orig_song_id: str,
    source_apk: str,
    apk_dir: Path,
    tmp_dir: Path,
) -> tuple[Path, Path]:
    audio_path: Path | None = None
    for name in ("music.wav", "music.ogg", "music.mp3", "music.flac"):
        cand = song_dir / name
        if cand.is_file():
            audio_path = cand
            break

    img_path: Path | None = None
    for name in ("illustration.png", "illustration.jpg", "Illustration.png", "Illustration.jpg"):
        cand = song_dir / name
        if cand.is_file():
            img_path = cand
            break

    if audio_path is not None and img_path is not None:
        return audio_path, img_path

    archives, track_ids = find_fallback_archives(song_id, version, orig_song_id, source_apk, apk_dir)
    if not archives:
        raise FileNotFoundError(
            f"[{song_id}] Missing media (audio={audio_path is not None}, img={img_path is not None}) "
            f"and no fallback archive found under {apk_dir}"
        )

    extract_dir = tmp_dir / f"extract_{song_id}"
    extract_dir.mkdir(parents=True, exist_ok=True)
    tmp_bundle = extract_dir / "asset.bundle"

    for archive in archives:
        if audio_path is not None and img_path is not None:
            break
        with zipfile.ZipFile(archive, "r") as zf:
            if "assets/aa/catalog.json" not in zf.namelist():
                continue
            cat = parse_catalog_all(zf)
            for tid in track_ids:
                prefixes = (f"Assets/Tracks/{tid}/", f"{tid}/")
                if audio_path is None:
                    for pref in prefixes:
                        for fname in ("music.wav", "music.ogg"):
                            key = pref + fname
                            if key in cat:
                                saved = extract_audio_from_bundle(zf, cat[key], tmp_bundle, extract_dir)
                                if saved is not None:
                                    audio_path = saved
                                    print(f"  [{song_id}] fallback audio <- {archive.name}:{key}")
                                    break
                        if audio_path is not None:
                            break
                if img_path is None:
                    for pref in prefixes:
                        for fname in ("Illustration.png", "Illustration.jpg", "IllustrationLowRes.png"):
                            key = pref + fname
                            if key in cat:
                                out_png = extract_dir / "illustration.png"
                                if extract_texture_from_bundle(zf, cat[key], tmp_bundle, out_png):
                                    img_path = out_png
                                    print(f"  [{song_id}] fallback cover <- {archive.name}:{key}")
                                    break
                        if img_path is not None:
                            break

    if audio_path is None:
        raise RuntimeError(f"[{song_id}] Could not locate music audio in {song_dir} or fallback archives")
    if img_path is None:
        raise RuntimeError(f"[{song_id}] Could not locate illustration in {song_dir} or fallback archives")
    return audio_path, img_path


def count_chart_notes(chart_bytes: bytes) -> int:
    obj = json.loads(chart_bytes.decode("utf-8-sig"))
    if "judgeLineList" not in obj or not isinstance(obj["judgeLineList"], list):
        raise ValueError("Chart JSON missing valid judgeLineList")
    total = 0
    for jl in obj["judgeLineList"]:
        if isinstance(jl, dict):
            total += len(jl.get("notesAbove", [])) + len(jl.get("notesBelow", []))
    return total


def run_ffmpeg(args: list[str]) -> None:
    cmd = ["ffmpeg", "-y", "-v", "error", *args]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"ffmpeg failed ({res.returncode}): {' '.join(cmd)}\n{res.stderr.strip()}")


def decode_audio_duration_ffmpeg(audio_path: Path) -> float:
    """Decode audio with ffmpeg to raw 44.1kHz stereo s16le PCM and return exact decoded duration in seconds."""
    cmd = [
        "ffmpeg",
        "-v",
        "error",
        "-i",
        str(audio_path),
        "-vn",
        "-f",
        "s16le",
        "-ac",
        "2",
        "-ar",
        "44100",
        "-",
    ]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    assert proc.stdout is not None and proc.stderr is not None
    total_bytes = 0
    while True:
        chunk = proc.stdout.read(1 << 20)
        if not chunk:
            break
        total_bytes += len(chunk)
    stderr_out = proc.stderr.read().decode("utf-8", "replace")
    ret = proc.wait()
    if ret != 0:
        raise RuntimeError(f"ffmpeg decode failed for {audio_path}: {stderr_out.strip()}")
    if total_bytes == 0:
        raise RuntimeError(f"ffmpeg decoded 0 bytes for {audio_path}")
    return total_bytes / (44100.0 * 2.0 * 2.0)


def compute_preview_window(duration_sec: float) -> tuple[float, float]:
    preview_start = round(duration_sec * 0.35, 1)
    remaining = duration_sec - preview_start
    if remaining >= 20.0:
        preview_len = 20.0
    else:
        preview_len = max(5.0, round(remaining, 1))
        if preview_start + preview_len > duration_sec:
            preview_start = max(0.0, round(duration_sec - preview_len, 1))
        if preview_len > duration_sec:
            preview_len = round(duration_sec, 1)
    return preview_start, preview_len


def load_rgb_image(img_path: Path) -> Image.Image:
    with Image.open(img_path) as im:
        if im.mode in ("RGBA", "LA") or (im.mode == "P" and "transparency" in im.info):
            rgba = im.convert("RGBA")
            bg = Image.new("RGBA", rgba.size, (0, 0, 0, 255))
            return Image.alpha_composite(bg, rgba).convert("RGB")
        return im.convert("RGB")


def save_jpeg_bytes(img: Image.Image, quality: int) -> bytes:
    buf = io.BytesIO()
    img.save(buf, format="JPEG", quality=quality)
    return buf.getvalue()


def make_song_images(img_path: Path) -> tuple[Image.Image, bytes, bytes, bytes]:
    src = load_rgb_image(img_path)
    cover = ImageOps.fit(src, COVER_SIZE, method=Image.Resampling.LANCZOS, centering=(0.5, 0.5))
    low = ImageOps.fit(src, LOW_SIZE, method=Image.Resampling.LANCZOS, centering=(0.5, 0.5))
    blur = ImageOps.fit(src, BLUR_SIZE, method=Image.Resampling.LANCZOS, centering=(0.5, 0.5)).filter(
        ImageFilter.GaussianBlur(radius=BLUR_RADIUS)
    )
    return (
        cover,
        save_jpeg_bytes(cover, quality=90),
        save_jpeg_bytes(low, quality=85),
        save_jpeg_bytes(blur, quality=85),
    )


def make_chapter_images(covers: list[Image.Image]) -> tuple[bytes, bytes]:
    if len(covers) != 9:
        raise ValueError(f"Expected 9 covers for 3x3 chapter collage, got {len(covers)}")
    canvas = Image.new("RGB", COVER_SIZE, (0, 0, 0))
    col_widths = [683, 682, 683]  # sum = 2048
    row_heights = [360, 360, 360]  # sum = 1080
    y = 0
    idx = 0
    for rh in row_heights:
        x = 0
        for cw in col_widths:
            tile = ImageOps.fit(covers[idx], (cw, rh), method=Image.Resampling.LANCZOS, centering=(0.5, 0.5))
            canvas.paste(tile, (x, y))
            x += cw
            idx += 1
        y += rh
    chapter_jpg = save_jpeg_bytes(canvas, quality=90)
    chapter_blur = canvas.resize(BLUR_SIZE, resample=Image.Resampling.LANCZOS).filter(
        ImageFilter.GaussianBlur(radius=BLUR_RADIUS)
    )
    chapter_blur_jpg = save_jpeg_bytes(chapter_blur, quality=85)
    return chapter_jpg, chapter_blur_jpg


def verify_pack(out_zip: Path, entries: list[SongEntry], tmp_dir: Path) -> None:
    print("\nRunning self-check...")
    verify_dir = tmp_dir / "verify"
    verify_dir.mkdir(parents=True, exist_ok=True)

    with zipfile.ZipFile(out_zip, "r") as zf:
        names = set(zf.namelist())

        # 1. index.txt
        if "index.txt" not in names:
            raise AssertionError("Missing index.txt in zip")
        idx_info = zf.getinfo("index.txt")
        if idx_info.compress_type != zipfile.ZIP_DEFLATED:
            raise AssertionError(f"index.txt should be DEFLATED, got {idx_info.compress_type}")
        idx_raw = zf.read("index.txt")
        if idx_raw.startswith(b"\xef\xbb\xbf"):
            raise AssertionError("index.txt must not have UTF-8 BOM")
        if b"\r" in idx_raw:
            raise AssertionError("index.txt must use LF (\\n) line endings only")
        idx_text = idx_raw.decode("utf-8")
        lines = idx_text.splitlines()
        if len(lines) != len(entries) + 1:
            raise AssertionError(f"index.txt line count mismatch: {len(lines)} != {len(entries) + 1}")
        if lines[0] != INDEX_HEADER:
            raise AssertionError(f"index.txt header mismatch: {lines[0]!r}")

        indexed_by_id: dict[str, list[str]] = {}
        for line in lines[1:]:
            cols = line.split("\t")
            if len(cols) != 13 or cols[0] != "song":
                raise AssertionError(f"Invalid index.txt row: {line!r}")
            indexed_by_id[cols[1]] = cols

        # 2. chapter images
        for cname, expected_size in (("chapter.jpg", COVER_SIZE), ("chapter_blur.jpg", BLUR_SIZE)):
            if cname not in names:
                raise AssertionError(f"Missing {cname} in zip")
            cinfo = zf.getinfo(cname)
            if cinfo.compress_type != zipfile.ZIP_STORED:
                raise AssertionError(f"{cname} should be STORED, got {cinfo.compress_type}")
            with Image.open(io.BytesIO(zf.read(cname))) as im:
                im.load()
                if im.size != expected_size:
                    raise AssertionError(f"{cname} size mismatch: {im.size} != {expected_size}")

        # 3. per-song files
        for e in entries:
            sid = e.song_id
            if sid not in indexed_by_id:
                raise AssertionError(f"Song {sid} missing from index.txt")
            cols = indexed_by_id[sid]
            idx_dur = float(cols[10])
            idx_prev_len = float(cols[12])

            expected_files = (
                (f"{sid}/chart.json", zipfile.ZIP_DEFLATED),
                (f"{sid}/music.ogg", zipfile.ZIP_STORED),
                (f"{sid}/preview.ogg", zipfile.ZIP_STORED),
                (f"{sid}/cover.jpg", zipfile.ZIP_STORED),
                (f"{sid}/low.jpg", zipfile.ZIP_STORED),
                (f"{sid}/blur.jpg", zipfile.ZIP_STORED),
            )
            for fname, expected_comp in expected_files:
                if fname not in names:
                    raise AssertionError(f"Missing {fname} in zip")
                zinfo = zf.getinfo(fname)
                if zinfo.compress_type != expected_comp:
                    raise AssertionError(f"{fname} compression mismatch: {zinfo.compress_type} != {expected_comp}")

            # chart.json: valid JSON, has judgeLineList, exact bytes match SP.json
            chart_bytes = zf.read(f"{sid}/chart.json")
            src_bytes = e.chart_src.read_bytes()
            if chart_bytes != src_bytes:
                raise AssertionError(f"{sid}/chart.json bytes differ from {e.chart_src}")
            parsed_chart = json.loads(chart_bytes.decode("utf-8-sig"))
            if "judgeLineList" not in parsed_chart:
                raise AssertionError(f"{sid}/chart.json missing judgeLineList")

            # music.ogg & preview.ogg duration check via ffmpeg decode
            music_tmp = verify_dir / f"{sid}_music.ogg"
            music_tmp.write_bytes(zf.read(f"{sid}/music.ogg"))
            dec_dur = decode_audio_duration_ffmpeg(music_tmp)
            if abs(dec_dur - idx_dur) > 0.1:
                raise AssertionError(
                    f"{sid}/music.ogg duration mismatch: decoded={dec_dur:.3f}s vs index={idx_dur:.3f}s"
                )

            prev_tmp = verify_dir / f"{sid}_preview.ogg"
            prev_tmp.write_bytes(zf.read(f"{sid}/preview.ogg"))
            dec_prev = decode_audio_duration_ffmpeg(prev_tmp)
            if abs(dec_prev - idx_prev_len) > 0.1:
                raise AssertionError(
                    f"{sid}/preview.ogg duration mismatch: decoded={dec_prev:.3f}s vs index={idx_prev_len:.3f}s"
                )

            # jpg dimensions
            for jname, expected_size in (
                (f"{sid}/cover.jpg", COVER_SIZE),
                (f"{sid}/low.jpg", LOW_SIZE),
                (f"{sid}/blur.jpg", BLUR_SIZE),
            ):
                with Image.open(io.BytesIO(zf.read(jname))) as im:
                    im.load()
                    if im.size != expected_size:
                        raise AssertionError(f"{jname} size mismatch: {im.size} != {expected_size}")

    print(f"Self-check PASSED ({len(entries)} songs, {len(names)} files in zip).")


def format_size(n: int) -> str:
    if n >= 1024 * 1024:
        return f"{n / (1024 * 1024):.2f} MB"
    if n >= 1024:
        return f"{n / 1024:.1f} KB"
    return f"{n} B"


def build_pack(charts_dir: Path, out_zip: Path, apk_dir: Path) -> None:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")

    out_zip.parent.mkdir(parents=True, exist_ok=True)
    tmp_dir = out_zip.parent / "_tmp"
    if tmp_dir.exists():
        shutil.rmtree(tmp_dir)
    tmp_dir.mkdir(parents=True, exist_ok=True)

    entries: list[SongEntry] = []
    covers: list[Image.Image] = []
    index_lines: list[str] = [INDEX_HEADER]

    try:
        with zipfile.ZipFile(out_zip, "w", allowZip64=True) as zf:
            for song_id, year, rel_dir in SONGS:
                song_dir = charts_dir / rel_dir
                if not song_dir.is_dir():
                    raise FileNotFoundError(f"Song directory not found: {song_dir}")

                print(f"Processing {song_id} ({rel_dir})...")
                info = parse_info_txt(song_dir / "info.txt")
                title = sanitize_field(info.get("Title", ""), fallback=song_id)
                composer = sanitize_field(info.get("Composer", ""), fallback="-")
                charter = sanitize_field(info.get("Charter", ""), fallback="-")
                illustrator = sanitize_field(info.get("Illustrator", ""), fallback="-")
                orig_song_id = sanitize_field(info.get("SongID", ""), fallback=song_id)
                version = sanitize_field(info.get("Version", ""), fallback="-")
                source_apk = info.get("SourceAPK", "")

                chart_src = song_dir / "SP.json"
                if not chart_src.is_file():
                    raise FileNotFoundError(f"Missing SP.json: {chart_src}")
                chart_bytes = chart_src.read_bytes()
                notes = count_chart_notes(chart_bytes)

                audio_src, img_src = resolve_media(
                    song_id=song_id,
                    song_dir=song_dir,
                    version=version,
                    orig_song_id=orig_song_id,
                    source_apk=source_apk,
                    apk_dir=apk_dir,
                    tmp_dir=tmp_dir,
                )

                song_tmp = tmp_dir / song_id
                song_tmp.mkdir(parents=True, exist_ok=True)

                # Encode full music.ogg
                music_ogg = song_tmp / "music.ogg"
                run_ffmpeg(
                    [
                        "-i",
                        str(audio_src),
                        "-vn",
                        "-c:a",
                        "libvorbis",
                        "-q:a",
                        "6",
                        "-ar",
                        "44100",
                        "-ac",
                        "2",
                        str(music_ogg),
                    ]
                )
                duration_sec = decode_audio_duration_ffmpeg(music_ogg)
                preview_start, preview_len = compute_preview_window(duration_sec)
                fade_out_start = max(0.0, preview_len - 1.0)

                # Encode preview.ogg (0.3s fade in, 1.0s fade out)
                preview_ogg = song_tmp / "preview.ogg"
                af = (
                    f"atrim=start={preview_start:.3f}:duration={preview_len:.3f},"
                    f"asetpts=PTS-STARTPTS,"
                    f"afade=t=in:st=0:d=0.3,"
                    f"afade=t=out:st={fade_out_start:.3f}:d=1.0"
                )
                run_ffmpeg(
                    [
                        "-i",
                        str(audio_src),
                        "-vn",
                        "-af",
                        af,
                        "-c:a",
                        "libvorbis",
                        "-q:a",
                        "6",
                        "-ar",
                        "44100",
                        "-ac",
                        "2",
                        str(preview_ogg),
                    ]
                )

                # Render cover / low / blur JPEGs
                cover_img, cover_bytes, low_bytes, blur_bytes = make_song_images(img_src)
                covers.append(cover_img)

                music_bytes = music_ogg.read_bytes()
                preview_bytes = preview_ogg.read_bytes()

                # Write to zip: chart.json deflated; ogg & jpg stored
                zf.writestr(f"{song_id}/chart.json", chart_bytes, compress_type=zipfile.ZIP_DEFLATED)
                zf.writestr(f"{song_id}/music.ogg", music_bytes, compress_type=zipfile.ZIP_STORED)
                zf.writestr(f"{song_id}/preview.ogg", preview_bytes, compress_type=zipfile.ZIP_STORED)
                zf.writestr(f"{song_id}/cover.jpg", cover_bytes, compress_type=zipfile.ZIP_STORED)
                zf.writestr(f"{song_id}/low.jpg", low_bytes, compress_type=zipfile.ZIP_STORED)
                zf.writestr(f"{song_id}/blur.jpg", blur_bytes, compress_type=zipfile.ZIP_STORED)

                # The year shows' own files (made by tools/aprilfool/extras_<year>.py):
                # EXTRAS_DIR/<song_id>/<path> -> <song_id>/x/<path> (media stored, the rest deflated)
                extra_root = EXTRAS_DIR / song_id
                if extra_root.is_dir():
                    for f in sorted(p for p in extra_root.rglob("*") if p.is_file()):
                        rel = f.relative_to(extra_root).as_posix()
                        stored = f.suffix.lower() in (".ogg", ".png", ".jpg", ".jpeg")
                        zf.writestr(f"{song_id}/x/{rel}", f.read_bytes(),
                                    compress_type=zipfile.ZIP_STORED if stored else zipfile.ZIP_DEFLATED)
                        print(f"  extra {song_id}/x/{rel} ({f.stat().st_size} bytes)")

                row = "\t".join(
                    [
                        "song",
                        song_id,
                        str(year),
                        version,
                        title,
                        composer,
                        charter,
                        illustrator,
                        orig_song_id,
                        str(notes),
                        f"{duration_sec:.3f}",
                        f"{preview_start:.1f}",
                        f"{preview_len:.1f}",
                    ]
                )
                index_lines.append(row)

                entries.append(
                    SongEntry(
                        song_id=song_id,
                        year=year,
                        version=version,
                        title=title,
                        composer=composer,
                        charter=charter,
                        illustrator=illustrator,
                        orig_song_id=orig_song_id,
                        notes=notes,
                        duration_sec=duration_sec,
                        preview_start=preview_start,
                        preview_len=preview_len,
                        chart_src=chart_src,
                        file_sizes={
                            "chart.json": len(chart_bytes),
                            "music.ogg": len(music_bytes),
                            "preview.ogg": len(preview_bytes),
                            "cover.jpg": len(cover_bytes),
                            "low.jpg": len(low_bytes),
                            "blur.jpg": len(blur_bytes),
                        },
                    )
                )

            # Chapter collage & blur
            chapter_jpg, chapter_blur_jpg = make_chapter_images(covers)
            zf.writestr("chapter.jpg", chapter_jpg, compress_type=zipfile.ZIP_STORED)
            zf.writestr("chapter_blur.jpg", chapter_blur_jpg, compress_type=zipfile.ZIP_STORED)

            # Index file (UTF-8 without BOM, LF)
            index_bytes = ("\n".join(index_lines) + "\n").encode("utf-8")
            zf.writestr("index.txt", index_bytes, compress_type=zipfile.ZIP_DEFLATED)

        verify_pack(out_zip, entries, tmp_dir)

        print("\n=== April Fools Pack Summary ===")
        for e in entries:
            sizes_str = ", ".join(f"{k}={format_size(v)}" for k, v in e.file_sizes.items())
            print(
                f"{e.song_id} | {e.title} | notes={e.notes} | dur={e.duration_sec:.3f}s "
                f"(prev {e.preview_start:.1f}s+{e.preview_len:.1f}s) | {sizes_str}"
            )
        print(
            f"chapter.jpg={format_size(len(chapter_jpg))}, "
            f"chapter_blur.jpg={format_size(len(chapter_blur_jpg))}, "
            f"index.txt={format_size(len(index_bytes))}"
        )
        print(f"Output: {out_zip} ({format_size(out_zip.stat().st_size)})")
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)


def main() -> int:
    ap = argparse.ArgumentParser(description="Generate PhiMe April Fools song pack zip.")
    ap.add_argument("charts_dir", type=Path, help="Path to extracted April Fools charts directory")
    ap.add_argument("out_zip", type=Path, help="Output zip file path")
    ap.add_argument("--apk-dir", type=Path, default=DEFAULT_APK_DIR, help="Path to APK/OBB archive directory")
    args = ap.parse_args()

    try:
        build_pack(args.charts_dir, args.out_zip, args.apk_dir)
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
