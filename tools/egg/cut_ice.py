"""Cut a picture drawn on flat black out of its background (the egg's own ice cube for public builds).

  python -I cut_ice.py <in.png> <out.png> [size] [dark threshold, 0..1, default 0.10; higher drops a glow halo]

Background = everything dark that is connected to the border; the object keeps full alpha (it is opaque like an
emoji), its edge is feathered over ~1.5 px of the output, then it is cropped square and resized to size (256).
"""
import sys, os
import numpy as np
from PIL import Image, ImageFilter
from scipy import ndimage

src, out = sys.argv[1], sys.argv[2]
S = int(sys.argv[3]) if len(sys.argv) > 3 else 256
im0 = Image.open(src)
if im0.mode == "RGBA" and np.asarray(im0)[..., 3].min() < 8:
    # the generator gave real transparency (a faint glow of alpha < ~30 around it): keep the body, drop the glow
    r = np.asarray(im0).astype(np.float32) / 255
    al = np.clip((r[..., 3] - 0.16) / (0.9 - 0.16), 0, 1)
    # user (1.5.67): the outline a little smoother - the mask blurred over ~SMOOTH px of the output and cut again
    smooth = float(os.environ.get("ICE_SMOOTH", "0")) * im0.width / S
    if smooth > 0:
        al = np.clip((ndimage.gaussian_filter(al, smooth) - 0.5) * 4 + 0.5, 0, 1)
    # ... and more see-through: the body's alpha drops to ICE_BODY, bright highlights / the rim stay solid
    body = float(os.environ.get("ICE_BODY", "1"))
    if body < 1:
        lum = r[..., :3].max(axis=2)
        hi = np.clip((lum - 0.9) / 0.08, 0, 1)  # specular highlights
        d_in = ndimage.distance_transform_edt(al > 0.5) / (im0.width / S)
        rim = np.clip(1 - (d_in - 1.5) / 3, 0, 1)  # ~2-4 px of a soft rim
        al = al * np.maximum(body, np.maximum(hi, rim))
    mask = al.copy()  # the outline (before any see-through)
    rgb = r[..., :3].copy()
    idx = ndimage.distance_transform_edt(~(mask > 0.99), return_distances=False, return_indices=True)
    edge = mask <= 0.99
    rgb[edge] = r[..., :3][idx[0], idx[1]][edge]  # no fringe colours under the soft OUTER edge only
    # user (1.5.67, the game's result screen is dark): light, not a milky veil. What is brighter than the body
    # (highlights, the edges, the back edges seen through) becomes light over the background; the body itself is a
    # faint tint. ICE_LIGHT = the brightness taken as "body" (0..1), ICE_TINT = the body's alpha.
    light = os.environ.get("ICE_LIGHT")
    if os.environ.get("ICE_FROM_BLACK"):
        # user (1.5.67): the cube rendered on black (own_ice7_black.png): black = see-through. Un-multiplied from black:
        # alpha = the brightest channel, colour = rgb / alpha, so over black it is exactly the picture and over a
        # cover the light lies on top of it
        src_rgb = r[..., :3]
        a_l = src_rgb.max(axis=2)
        rgb = np.where(a_l[..., None] > 1e-3, src_rgb / np.maximum(a_l, 1e-3)[..., None], 0)
        al = mask * a_l
        light = None
    if light:
        floor, tint = float(light), float(os.environ.get("ICE_TINT", "0.12"))
        # how white a pixel is (its smallest channel: the blue one is near 1 all over the ice)
        em = np.clip((rgb.min(axis=2) - floor) / (1 - floor), 0, 1)
        a_l = np.clip(tint + em * float(os.environ.get("ICE_GAIN", "1.3")), 0, 1)
        al = mask * a_l
        # colour: white where it is bright, a saturated ice tint where it is thin (grey over black otherwise)
        import colorsys
        med = np.median(rgb[mask > 0.5], axis=0)
        h, s_, v = colorsys.rgb_to_hsv(*med)
        tint_col = np.array(colorsys.hsv_to_rgb(h, min(1.0, s_ * float(os.environ.get("ICE_SAT", "2.4"))), 1.0))
        k = np.clip(em / 0.6, 0, 1)[..., None]
        rgb = tint_col * (1 - k) + rgb * k
    rgba = np.dstack([rgb, al])
    ys, xs = np.where(al > 0.01)
    cx, cy = (xs.min() + xs.max()) / 2, (ys.min() + ys.max()) / 2
    half = max(xs.max() - xs.min(), ys.max() - ys.min()) / 2 * 1.04
    box = (int(cx - half), int(cy - half), int(cx + half), int(cy + half))
    o = Image.fromarray((rgba * 255).astype(np.uint8), "RGBA").crop(box).resize((S, S), Image.LANCZOS)
    o.save(out)
    print(f"cut (own alpha): {box} -> {S} px {out}")
    sys.exit(0)
im = im0.convert("RGB")
a = np.asarray(im).astype(np.float32) / 255
lum = a.max(axis=2)
dark = lum < (float(sys.argv[4]) if len(sys.argv) > 4 else 0.10)
lab, _ = ndimage.label(dark)
edge = set(np.unique(np.concatenate([lab[0], lab[-1], lab[:, 0], lab[:, -1]]))) - {0}
bg = np.isin(lab, list(edge))
obj = ~bg
if len(sys.argv) > 4:  # a glow halo: keep only the biggest bright body, its outline smoothed (spurs / fringe gone)
    lab2, n2 = ndimage.label(obj)
    if n2:
        sizes = ndimage.sum(obj, lab2, range(1, n2 + 1))
        obj = lab2 == (1 + int(np.argmax(sizes)))
    yy, xx = np.mgrid[-9:10, -9:10]
    disk = xx * xx + yy * yy <= 81
    obj = ndimage.binary_opening(ndimage.binary_fill_holes(obj), structure=disk)
    obj = ndimage.binary_erosion(obj, structure=disk[6:13, 6:13])  # a little inside the halo's start
obj = ndimage.binary_fill_holes(obj)
# soft edge: alpha from the distance to the boundary (in source pixels), plus the brightness right at the rim
d_in = ndimage.distance_transform_edt(obj)
d_out = ndimage.distance_transform_edt(~obj)
scale = im.width / S
alpha = np.clip(0.5 + (d_in - d_out) / (1.5 * scale), 0, 1)
rim = (alpha < 1) & (alpha > 0)
if len(sys.argv) <= 4:  # (no halo: the faint rim pixels are part of the object)
    alpha[rim] = np.maximum(alpha[rim], np.clip(lum[rim] / 0.35, 0, 1) * (d_out[rim] < 2 * scale))
rgba = np.dstack([a, alpha])
# colour under the soft edge: pushed out from the inside (no black fringe)
idx = ndimage.distance_transform_edt(~(alpha > 0.99), return_distances=False, return_indices=True)
rgba[..., :3] = a[idx[0], idx[1]]
ys, xs = np.where(alpha > 0.01)
cx, cy = (xs.min() + xs.max()) / 2, (ys.min() + ys.max()) / 2
half = max(xs.max() - xs.min(), ys.max() - ys.min()) / 2 * 1.04
box = (int(cx - half), int(cy - half), int(cx + half), int(cy + half))
o = Image.fromarray((np.clip(rgba, 0, 1) * 255).astype(np.uint8), "RGBA").crop(box).resize((S, S), Image.LANCZOS)
o.save(out)
print(f"cut: {box} -> {S} px {out}")
