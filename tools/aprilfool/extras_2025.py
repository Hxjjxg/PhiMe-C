"""Extract the Dlyrotz SP result art and music from the Phigros 3.12.0 APK."""

import argparse
from pathlib import Path
import subprocess
from zipfile import ZipFile

import UnityPy


TIERS = (
    (25, 22, "1e48d2ab6ca6b9e1d1aa237816ecd489"),
    (50, 17, "b7f4b043835111ff8216819533248bf2"),
    (75, 21, "ed5011a4c0acb401c6f02f1a996b9256"),
    (100, 19, "3b42639969018d2197620e1a69cb0adf"),
)


def extract(apk: Path, output: Path) -> None:
    output.mkdir(parents=True, exist_ok=True)
    manifest = ["Phigros 3.12.0, level13 and TrackFile/LevelOver20250401"]
    with ZipFile(apk) as archive:
        scene = UnityPy.load(archive.read("assets/bin/Data/sharedassets13.assets"))
        sprites = {obj.path_id: obj for obj in scene.objects if obj.type.name == "Sprite"}
        for tier, sprite_id, bundle in TIERS:
            sprite = sprites[sprite_id].read()
            rect = sprite.m_Rect
            pivot = sprite.m_Pivot
            # The 3.12.0 Android Texture2D has 24 trailing bytes absent from UnityPy's type tree.
            texture = sprite.m_RD.texture.deref().read(check_read=False)
            image = texture.image
            if (rect.x, rect.y, rect.width, rect.height) != (0, 0, *image.size):
                raise ValueError(f"Unexpected sprite rect for {sprite.m_Name}: {rect}")
            if (sprite.m_PixelsToUnits, pivot.x, pivot.y) != (100, 0.5, 0.5):
                raise ValueError(f"Unexpected sprite scale or pivot for {sprite.m_Name}")
            png = output / f"rating-{tier}.png"
            image.save(png)
            manifest.append(
                f"{png.name} = {sprite.m_Name} (sharedassets13.assets Sprite {sprite_id}), "
                f"{png.stat().st_size} bytes, rect ({rect.x:g}, {rect.y:g}, {rect.width:g}, {rect.height:g}), "
                f"PPU {sprite.m_PixelsToUnits:g}, pivot ({pivot.x:g}, {pivot.y:g})"
            )

            name = f"LevelOver20250401-{tier}"
            env = UnityPy.load(archive.read(f"assets/aa/Android/{bundle}.bundle"))
            clip, = (obj.read() for obj in env.objects if obj.type.name == "AudioClip")
            if clip.m_Name != name:
                raise ValueError(f"Expected {name}, found {clip.m_Name}")
            wav, = clip.samples.values()
            ogg = output / f"{name}.ogg"
            subprocess.run(
                ["ffmpeg", "-v", "error", "-y", "-f", "wav", "-i", "pipe:0",
                 "-c:a", "libvorbis", "-q:a", "6", "-ar", "44100", str(ogg)],
                input=wav,
                check=True,
            )
            manifest.append(
                f"{ogg.name} = TrackFile/{name} ({bundle}.bundle), "
                f"{ogg.stat().st_size} bytes, {clip.m_Length:.3f} s, {clip.m_Channels} ch, "
                f"{clip.m_Frequency} Hz source, 44100 Hz Vorbis q6"
            )
    (output / "manifest.txt").write_text("\n".join(manifest) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apk", type=Path, default=Path(
        r"E:\ChatGPT\PhiMe\media\aprilfools\apk\3.12.0\Phigros_3.12.0.apk"
    ))
    parser.add_argument("--output", type=Path, default=Path(
        r"E:\ChatGPT\PhiMe\media\aprilfools\extras\AF2025Dlyrotz"
    ))
    args = parser.parse_args()
    extract(args.apk, args.output)
