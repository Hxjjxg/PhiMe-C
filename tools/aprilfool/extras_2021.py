"""Extract the 1.6.5 Spasmodic SP judge-line images from the local OBB."""

import struct
from math import ceil
from pathlib import Path
from zipfile import ZipFile

import UnityPy
from UnityPy.helpers.MeshHelper import MeshHandler


MEDIA = Path(r"E:\ChatGPT\PhiMe\media\aprilfools")
OBB = MEDIA / "apk/1.6.5/main.43.com.PigeonGames.Phigros.obb"
OUT = MEDIA / "extras/AF2021Spasmodic"
SPRITES = (
    ("line21.png", "sharedassets20.assets", 4),
    ("line22.png", "sharedassets20.assets", 5),
    ("line23.png", "sharedassets4.assets", 128),
)


def rect_string(rect):
    return f"({rect.x}, {rect.y}, {rect.width}, {rect.height})"


def main():
    with ZipFile(OBB) as archive:
        env = UnityPy.load(archive.read("assets/bin/Data/data.unity3d"))
    bundle = next(iter(env.files.values()))
    OUT.mkdir(parents=True, exist_ok=True)
    manifest = [f"Source: {OBB.name} / assets/bin/Data/data.unity3d"]
    for filename, asset_file, path_id in SPRITES:
        reader = bundle.files[asset_file].objects[path_id]
        sprite = reader.read()
        rd = sprite.m_RD
        texture = rd.texture.read()
        # Keep the source texture's pixel grid, including the texels outside the nominal sprite rect.
        texture.image.save(OUT / filename)
        pivot = sprite.m_Pivot
        manifest.append(
            f"{filename}: {asset_file} Sprite {path_id} {sprite.m_Name}; "
            f"Texture2D {rd.texture.path_id} {texture.m_Name} {texture.m_Width}x{texture.m_Height}; "
            f"rect={rect_string(sprite.m_Rect)}; textureRect={rect_string(rd.textureRect)}; "
            f"pivot=({pivot.x}, {pivot.y}); PPU={sprite.m_PixelsToUnits}"
        )
        if path_id == 4:
            mesh = MeshHandler(rd, reader.version)
            mesh.process()
            # A few vertices exceed m_Rect. Enclose them symmetrically around the original UV origin
            # (m_RD.uvTransform.yw) so 4.0.1.2 accepts the mesh and samples the same source texels.
            ppu = sprite.m_PixelsToUnits
            half_w = ceil(max(abs(x) for x, _, _ in mesh.m_Vertices) * ppu)
            half_h = ceil(max(abs(y) for _, y, _ in mesh.m_Vertices) * ppu)
            rect = (rd.uvTransform.y - half_w, rd.uvTransform.w - half_h, 2 * half_w, 2 * half_h)
            # Sprite.OverrideGeometry takes pixel positions relative to the rect's lower-left corner.
            vertices = b"".join(
                struct.pack("<ff", x * ppu + half_w, y * ppu + half_h)
                for x, y, _ in mesh.m_Vertices
            )
            indices = bytes(rd.m_IndexBuffer)
            (OUT / "line21.mesh").write_bytes(
                struct.pack("<4fII", *rect, len(mesh.m_Vertices), len(indices) // 2) + vertices + indices
            )
            manifest.append(
                f"line21.mesh: SpasmodicChan_0 m_RD, runtime rect={rect}; "
                f"{len(mesh.m_Vertices)} rect-space vertices and {len(indices) // 2} indices"
            )
    (OUT / "manifest.txt").write_text("\n".join(manifest) + "\n", encoding="utf-8", newline="\n")
    print(f"Extracted {len(SPRITES)} judge-line images to {OUT}")


if __name__ == "__main__":
    main()
