#!/usr/bin/env python3
"""Extract Retribution SP's 3.5.2 show assets without running the APK."""

import argparse
from io import BytesIO
import math
from pathlib import Path
from zipfile import ZipFile

import UnityPy


PACK = "AF2024Retribution"
NOTES = "assets/aa/Android/faeddce520ee0a4625b6eae138912786.bundle"
HUD = "assets/aa/Android/77b24c99388fee279226bfa2f328a125.bundle"
LEVEL = "assets/bin/Data/sharedassets12.assets"
RESULT = "assets/bin/Data/sharedassets13.assets"


def apk_entry(apk, name):
    try:
        return apk.read(name)
    except KeyError:
        prefix = name + ".split"
        parts = sorted(int(n[len(prefix):]) for n in apk.namelist() if n.startswith(prefix))
        if not parts or parts != list(range(len(parts))):
            raise ValueError(f"Missing or non-contiguous APK entry {name}") from None
        return b"".join(apk.read(prefix + str(i)) for i in parts)


def sprites(objects):
    return {
        obj.peek_name(): obj.read(check_read=False)
        for obj in objects
        if obj.type.name == "Sprite"
    }


def rect_values(rect):
    return rect.x, rect.y, rect.width, rect.height


def unity_crop(image, box):
    left, bottom, right, top = box
    return image.crop((left, image.height - top, right, image.height - bottom))


def extract(apk, output):
    note, hud = (sprites(UnityPy.load(apk_entry(apk, entry)).objects) for entry in (NOTES, HUD))
    scenes = UnityPy.Environment()
    level, result = (
        sprites(scenes.load_file(BytesIO(apk_entry(apk, entry)), name=Path(entry).name).objects.values())
        for entry in (LEVEL, RESULT)
    )
    textures = {}
    manifest = ["Phigros 3.5.2. Rect and crop coordinates have their origin at the bottom left."]

    def save(path, source_sprites, *, whole_texture=False, enclosing=False):
        sprite = source_sprites[0]
        texture_ref = sprite.m_RD.texture
        texture_object = texture_ref.deref()
        texture_key = (texture_object.assets_file, texture_object.path_id)
        if texture_key not in textures:
            texture = texture_object.read(check_read=False)
            textures[texture_key] = (texture.m_Name, texture.image.convert("RGBA"))
        texture_name, pixels = textures[texture_key]
        x, y, w, h = rect_values(sprite.m_Rect)
        if whole_texture:
            crop = (0, 0, pixels.width, pixels.height)
        elif enclosing:
            # The two Hold2HL rects share a fractional boundary. Keep the edge texel in both PNGs.
            crop = (math.floor(x), math.floor(y), math.ceil(x + w), math.ceil(y + h))
        else:
            # Unity UI rounds the displayed sprite rect to pixel units. Crop the authored rectangle
            # including its transparent margins, rather than UnityPy's tight mesh bounding box.
            crop = (round(x), round(y), round(x + w), round(y + h))
        if not (0 <= crop[0] < crop[2] <= pixels.width and 0 <= crop[1] < crop[3] <= pixels.height):
            raise ValueError(f"{sprite.m_Name}: {crop} outside {pixels.size}")
        cut = unity_crop(pixels, crop)
        dest = output / path
        dest.parent.mkdir(parents=True, exist_ok=True)
        cut.save(dest)
        info = []
        for s in source_sprites:
            rect = ",".join(f"{v:.9g}" for v in rect_values(s.m_Rect))
            info.append(f"{s.m_Name}: rect=({rect}) pivot=({s.m_Pivot.x:g},{s.m_Pivot.y:g}) ppu={s.m_PixelsToUnits:.9g}")
        manifest.append(f"{path} {cut.width}x{cut.height} <- {texture_name}, crop={crop} | " + " | ".join(info))

    for name in [str(i) for i in range(10)] + ["question_mark", "combo", "new", "sp", "lv"]:
        source = level if name in ("sp", "lv") else hud
        save(f"hud/{name}.png", [source[f"Result_4.1_{name}"]])
    save("hud/retribution sp.png", [hud["retribution sp"]], whole_texture=True)
    for grade in ("F", "C", "B", "A", "S", "V", "FC", "AP"):
        save(f"ratings/{grade}.png", [result[f"Result_4.1_{grade}"]])

    for kind in ("Tap", "Drag", "Flick"):
        save(f"notes/{kind.lower()}.png", [note[kind]], whole_texture=True)
        save(f"notes/{kind.lower()}_hl.png", [note[f"{kind} \u53cc\u62bc"]], whole_texture=True)
    save("notes/hold.png", [note[k] for k in ("Hold_Head", "Hold", "Hold_End")], whole_texture=True)
    save("notes/hold_hl_head.png", [note["Hold2HL_0"]], enclosing=True)
    save("notes/hold_hl_body.png", [note["Hold2HL_1"]], enclosing=True)
    for prefix in ("perfect", "great"):
        for index in range(79, 121):
            name = f"{prefix}_{index:05}"
            save(f"fx/{name}.png", [note[name]], whole_texture=True)

    (output / "manifest.txt").write_text("\n".join(manifest) + "\n", encoding="utf-8")
    print(f"Extracted {len(manifest) - 1} PNGs to {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apk", type=Path, default=Path(
        r"E:\ChatGPT\PhiMe\media\aprilfools\apk\3.5.2\Phigros_3.5.2.apk"))
    parser.add_argument("--output", type=Path, default=Path(
        r"E:\ChatGPT\PhiMe\media\aprilfools\extras") / PACK)
    args = parser.parse_args()
    with ZipFile(args.apk) as apk:
        extract(apk, args.output)


if __name__ == "__main__":
    main()
