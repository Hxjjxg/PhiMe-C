"""The 冰冰冰模式 result grade: an ice cube drawn here (our own drawing, no emoji font), the blue (FC) one.
make_egg.py turns it into the white (V..F), blue (FC) and gold (AP) grades by hue / saturation only.

  python -I make_ice.py <out ice.png> [size]
"""
import sys
from PIL import Image, ImageDraw, ImageFilter

out = sys.argv[1]
S = int(sys.argv[2]) if len(sys.argv) > 2 else 256
K = 4  # supersampling
W = S * K
img = Image.new("RGBA", (W, W), (0, 0, 0, 0))
d = ImageDraw.Draw(img)

def P(x, y):  # design units 0..100 -> pixels
    return (x / 100 * W, y / 100 * W)

# a cube seen from a little above, turned a bit: top rhombus, left and right faces
top = [P(50, 10), P(90, 27), P(50, 44), P(10, 27)]
left = [P(10, 27), P(50, 44), P(50, 90), P(10, 72)]
right = [P(50, 44), P(90, 27), P(90, 72), P(50, 90)]
outline = [P(50, 10), P(90, 27), P(90, 72), P(50, 90), P(10, 72), P(10, 27)]

EDGE = (58, 146, 214, 255)
# rounded silhouette: the outline drawn thick with round joints, then the faces inside
r = int(W * 0.055)
d.polygon(outline, fill=EDGE)
d.line(outline + [outline[0]], fill=EDGE, width=2 * r, joint="curve")
for (x, y) in outline:
    d.ellipse([x - r, y - r, x + r, y + r], fill=EDGE)

def inset(poly, k):
    cx = sum(p[0] for p in poly) / len(poly)
    cy = sum(p[1] for p in poly) / len(poly)
    return [(cx + (x - cx) * k, cy + (y - cy) * k) for x, y in poly]

d.polygon(inset(top, 0.9), fill=(226, 246, 255, 255))
d.polygon(inset(left, 0.9), fill=(160, 216, 246, 255))
d.polygon(inset(right, 0.9), fill=(112, 186, 236, 255))

# frost / shine: soft white streaks on the faces, a sparkle on the top corner
shine = Image.new("RGBA", (W, W), (255, 255, 255, 0))  # (white under alpha 0: no grey fringe when blurred)
s = ImageDraw.Draw(shine)
s.line([P(18, 36), P(18, 62)], fill=(255, 255, 255, 210), width=int(W * 0.035), joint="curve")
s.line([P(25, 42), P(25, 52)], fill=(255, 255, 255, 160), width=int(W * 0.025))
s.line([P(60, 52), P(80, 43)], fill=(255, 255, 255, 120), width=int(W * 0.03))
s.polygon(inset([P(50, 16), P(76, 27), P(50, 38), P(24, 27)], 0.55), fill=(255, 255, 255, 150))
shine = shine.filter(ImageFilter.GaussianBlur(W * 0.006))
img = Image.alpha_composite(img, shine)
d = ImageDraw.Draw(img)
cx, cy, a, b = 74 / 100 * W, 18 / 100 * W, W * 0.06, W * 0.012  # four-pointed sparkle
d.polygon([(cx, cy - a), (cx + b, cy - b), (cx + a, cy), (cx + b, cy + b), (cx, cy + a), (cx - b, cy + b),
           (cx - a, cy), (cx - b, cy - b)], fill=(255, 255, 255, 255))

img = img.resize((S, S), Image.LANCZOS)
img.save(out)
print(f"ice: {S} px -> {out}")
