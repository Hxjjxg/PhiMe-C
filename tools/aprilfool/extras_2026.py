#!/usr/bin/env python3
"""Extract the Oblivion: PHIN result cards and music from Phigros 3.19.0.1."""

import argparse
import struct
import subprocess
import zipfile
from pathlib import Path

import UnityPy


APRIL_FOOLS = next(
    parent / "media" / "aprilfools"
    for parent in Path(__file__).resolve().parents
    if (parent / "media" / "aprilfools").is_dir()
)
APK = APRIL_FOOLS / "apk" / "3.19.0.1" / "Phigros_3.19.0.1.apk"
OUTPUT = APRIL_FOOLS / "extras" / "AF2026Oblivion"
SHARED = "assets/bin/Data/sharedassets13.assets"
SCENE = "assets/bin/Data/level13"
MUSIC = "assets/aa/Android/35a11d391c32f011763c466695b77185.bundle"


def extract_cards(apk: zipfile.ZipFile, output: Path) -> list[str]:
    # level13 SettleAccountsControl #341: 12 serialized pairs of CN/EN Sprite PPtrs.
    scene = UnityPy.load(apk.read(SCENE))
    controller = next(obj for obj in scene.objects if obj.path_id == 341)
    data = controller.get_raw_data()
    count = struct.unpack_from("<I", data, 632)[0]
    if count != 12:
        raise ValueError(f"Expected 12 conditions in {SCENE}, got {count}")

    if SHARED in apk.namelist():
        shared = apk.read(SHARED)
    else:
        prefix = SHARED + ".split"
        count_splits = sum(name.startswith(prefix) for name in apk.namelist())
        shared = b"".join(apk.read(f"{prefix}{i}") for i in range(count_splits))
    env = UnityPy.load(shared)
    sprites = {obj.path_id: obj for obj in env.objects if obj.type.name == "Sprite"}
    manifest = []
    for index in range(count * 2):
        file_id, path_id = struct.unpack_from("<iq", data, 636 + 12 * index)
        if file_id != 3:
            raise ValueError(f"Expected a {SHARED} reference, got file {file_id}")
        sprite = sprites[path_id].read()
        texture = sprite.m_RD.texture.read()
        rect = sprite.m_Rect
        pivot = sprite.m_Pivot
        # The standalone textures contain the complete rect, including transparent pixels.
        image = texture.image
        if image.size != (2048, 1080) or (rect.x, rect.y, rect.width, rect.height) != (0, 0, 2048, 1080):
            raise ValueError(f"Unexpected card geometry for sprite #{path_id}")
        if (sprite.m_PixelsToUnits, pivot.x, pivot.y) != (50, 0.5, 0.5):
            raise ValueError(f"Unexpected PPU or pivot for sprite #{path_id}")
        lang = ("cn", "en")[index % 2]
        filename = f"{index // 2:02d}-{lang}.png"
        image.save(output / filename)
        manifest.append(
            f"{filename} -> {sprite.m_Name} (Sprite #{path_id}, Texture2D #{sprite.m_RD.texture.path_id}), "
            f"{image.width}x{image.height}, PPU {sprite.m_PixelsToUnits:g}, "
            f"pivot ({pivot.x:g},{pivot.y:g}), rect ({rect.x:g},{rect.y:g},{rect.width:g},{rect.height:g})"
        )
    return manifest


def extract_music(apk: zipfile.ZipFile, output: Path) -> str:
    env = UnityPy.load(apk.read(MUSIC))
    clip = next(obj.read() for obj in env.objects if obj.type.name == "AudioClip")
    if clip.m_Name != "LevelOverSP":
        raise ValueError(f"Unexpected music asset {clip.m_Name}")
    [(filename, samples)] = clip.samples.items()
    if not filename.endswith(".wav"):
        raise ValueError(f"Unexpected audio sample format: {filename}")
    subprocess.run(
        ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "wav", "-i", "pipe:0",
         "-c:a", "libvorbis", "-q:a", "6", "-ar", "44100", str(output / "LevelOverSP.ogg")],
        input=samples, check=True,
    )
    return (
        f"LevelOverSP.ogg -> TrackFile/{clip.m_Name}, {clip.m_Length:.3f}s, {clip.m_Channels} channels, "
        f"{clip.m_Frequency} Hz source, Vorbis q6 44100 Hz"
    )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apk", type=Path, default=APK)
    args = parser.parse_args()
    OUTPUT.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.apk) as apk:
        manifest = extract_cards(apk, OUTPUT)
        manifest.append(extract_music(apk, OUTPUT))
    (OUTPUT / "manifest.txt").write_text("\n".join(manifest) + "\n", encoding="utf-8")
    print(f"Extracted {len(manifest) - 1} cards and LevelOverSP to {OUTPUT}")


if __name__ == "__main__":
    main()
