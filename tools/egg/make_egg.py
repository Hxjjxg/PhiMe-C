"""Data of the 冰冰冰模式 easter egg (src/egg.cpp): Petrichor's main line + the three 冰 key sounds, one binary file.

  python -I make_egg.py <main.json> <key_tap.wav> <key_drag.wav> <key_slide.wav> <out egg.bin> [<cue.wav> <cue s>
                        [<ice.png>]]
(cue: a clip played once at that song time, the 1:48 gap of the main line; media/funnykeys/petrichor/cue_1m48.wav;
 ice: the result grade of an egg play, an ice cube picture with alpha - stored white (V..F) / blue (FC, as it is) /
 gold (AP). Everyday builds (assets/egg/egg.bin): Apple's 🧊 (Apple's copyright, never released;
 media/funnykeys/ice_emoji/apple_ice.png). Releases (assets/egg/egg_public.bin, release_pack.ps1 uses it): Twemoji's
 1f9ca (CC BY 4.0, credited in 关于), its SVG rendered at 512 px: media/funnykeys/ice_emoji/free/twemoji_512.png.)

main.json = {"notes": [[start s, end s, midi, track], ...]} in song time (media/funnykeys/petrichor/lead_from_midi.py,
from the fan MIDI by Uaaaaak / 으엑희: its terms forbid redistributing the MIDI or a modified one, so neither main.json
nor egg.bin go in git; the build embeds egg.bin only when it exists).

Layout (little endian):
  "PMEGG1\\0\\0"
  u32 n, then n x {u32 onset ms, u8 midi, 3 x pad}
  3 x {f32 base midi, u32 rate, u32 frames, frames x i16 mono}   tap, drag, flick
  optional: "CUE1", u32 song ms (on the charts' grid), u32 rate, u32 frames, frames x i16 mono
  optional: "ICE1", u32 w, u32 h, 3 x w*h RGBA (bottom row first): white, blue, gold
"""
import sys, json, struct, wave
import numpy as np

main_p, tap_p, drag_p, slide_p, out_p = sys.argv[1:6]
BASE = (69.98, 76.7, 76.2)  # the samples' own pitches (measured for media/funnykeys)
# the charts' notes sit 31.8 ms before the main line's onsets (median over EZ / HD / IN / AT, music time = note time +
# chart offset): the MIDI alignment (onset cross-correlation) was that much late. Moved onto the charts' grid.
SHIFT = -0.0318

notes = json.load(open(main_p, encoding="utf-8"))["notes"]
on = {}
for s, e, p, *_ in notes:  # one pitch per onset: the highest
    k = int(round((s + SHIFT) * 1000))
    on[k] = max(on.get(k, 0), int(p))
blob = bytearray(b"PMEGG1\0\0")
blob += struct.pack("<I", len(on))
for k in sorted(on):
    blob += struct.pack("<IB3x", k, on[k])

def pcm(p):
    w = wave.open(p)
    ch, sw, rate, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
    raw = w.readframes(n)
    if sw == 2:
        x = np.frombuffer(raw, "<i2").astype(np.float32) / 32768
    elif sw == 3:
        b = np.frombuffer(raw, np.uint8).reshape(-1, 3)
        x = ((b[:, 0].astype(np.int32) | b[:, 1].astype(np.int32) << 8 | b[:, 2].astype(np.int32) << 16) << 8 >> 8) / 8388608
    elif sw == 4:
        x = np.frombuffer(raw, "<i4").astype(np.float32) / 2147483648
    else:
        raise SystemExit(f"{p}: {sw * 8}-bit wav")
    x = x.reshape(-1, ch).mean(axis=1)
    return rate, np.clip(np.round(x * 32767), -32768, 32767).astype("<i2")

for p, b in zip((tap_p, drag_p, slide_p), BASE):
    rate, x = pcm(p)
    blob += struct.pack("<fII", b, rate, len(x)) + x.tobytes()
if len(sys.argv) > 7:
    rate, x = pcm(sys.argv[6])
    if len(x) % 2: x = np.append(x, np.int16(0))  # keep the next block 4-aligned
    blob += b"CUE1" + struct.pack("<III", int(round((float(sys.argv[7]) + SHIFT) * 1000)), rate, len(x)) + x.tobytes()
    print(f"cue: {len(x) / rate:.2f} s at {float(sys.argv[7]) + SHIFT:.3f} s")
if len(sys.argv) > 8:
    from PIL import Image
    im = Image.open(sys.argv[8]).convert("RGBA")
    if im.width > 256 or im.height > 256:  # (3 copies are stored: keep it small)
        im = im.resize((256, 256 * im.height // im.width), Image.LANCZOS)
    a = np.asarray(im).astype(np.float32) / 255
    rgb, al = a[..., :3], a[..., 3:]
    hsv = np.asarray(Image.fromarray((rgb * 255).astype(np.uint8)).convert("HSV")).astype(np.float32) / 255
    def variant(dh, sk, vk):  # hue turned by dh (0..1), saturation and value scaled (user: only the hue changes)
        h = (hsv[..., 0] + dh) % 1
        s_ = np.clip(hsv[..., 1] * sk, 0, 1)
        v = np.clip(hsv[..., 2] * vk, 0, 1)
        o = Image.fromarray((np.stack([h, s_, v], -1) * 255).astype(np.uint8), "HSV").convert("RGB")
        o = np.concatenate([np.asarray(o), (al * 255).astype(np.uint8)], -1)
        return np.ascontiguousarray(o[::-1]).tobytes()  # bottom row first (Texture2D)
    m = (al[..., 0] > 0.5) & (hsv[..., 1] > 0.15)
    blue_h = float(np.median(hsv[..., 0][m])) if m.any() else 0.565  # the picture's own hue (blue ice)
    imgs = [variant(0, 0.18, 1.04), variant(0, 1, 1), variant((0.125 - blue_h) % 1, 1.6, 1.0)]  # white, blue, gold
    blob += b"ICE1" + struct.pack("<II", im.width, im.height) + b"".join(imgs)
    print(f"ice: {im.width} x {im.height}, white / blue / gold")
open(out_p, "wb").write(blob)
print(f"egg: {len(on)} main-line onsets, pitches {min(on.values())}..{max(on.values())}, {len(blob)} bytes -> {out_p}")
