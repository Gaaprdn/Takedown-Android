# Skin MODERN (0.2.3, permintaan pengguna 2026-12-16): tombol pertandingan, stik, dan D-pad menu dari tiga gambar pengguna.
# tools/ref/modern_attack.jpg, modern_defend.jpg, modern_dpad.png. usage: python tools/modern_art.py
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(__file__)
REF = os.path.join(HERE, "ref")
OUT = os.path.join(HERE, "..", "app", "src", "main", "assets", "touch")


def cut(img, cx, cy, half, discs, size):
    """square round (cx,cy); only the given discs (x, y, r) stay, with a soft 3 px edge"""
    box = (cx - half, cy - half, cx + half, cy + half)
    part = img.crop(box).convert("RGBA")
    yy, xx = np.mgrid[box[1]:box[3], box[0]:box[2]] + 0.5
    a = np.zeros(xx.shape)
    for x, y, r in discs:
        a = np.maximum(a, np.clip((r - np.hypot(xx - x, yy - y)) / 3 + 0.5, 0, 1))
    part.putalpha(Image.fromarray((a * 255).astype(np.uint8)))
    return part.resize((size, size), Image.LANCZOS)


def save(im, name):
    im.save(os.path.join(OUT, name + ".png"), optimize=True)


attack = Image.open(os.path.join(REF, "modern_attack.jpg")).convert("RGB")
defend = Image.open(os.path.join(REF, "modern_defend.jpg")).convert("RGB")
# name: bubble centre, badge centre
for key, (cx, cy), (bx, by) in [("b", (668, 204), (784, 323)), ("a", (1073, 204), (1185, 322)),
                                ("y", (668, 556), (783, 670)), ("x", (1073, 556), (1185, 673))]:
    for prefix, img in (("m_", attack), ("d_", defend)):
        save(cut(img, cx, cy, 164, [(cx, cy, 148), (bx, by, 42)], 256), prefix + key)

# the stick: the knob lifted out; its place in the ring is filled with the dish's own colours, radius by radius
SX, SY, R, KR = 268, 369, 167, 68
src = np.asarray(attack).astype(np.float32)
yy, xx = np.mgrid[0:src.shape[0], 0:src.shape[1]]
rad = np.hypot(xx - SX, yy - SY)
hole = rad <= KR + 6
fill = np.median(src[(rad > KR + 7) & (rad < KR + 13)], axis=0)
clean = src.copy()
clean[hole] = fill
ring = cut(Image.fromarray(clean.astype(np.uint8)), SX, SY, 170, [(SX, SY, R)], 272)
save(ring, "m_stick_ring")
knob = cut(attack, SX, SY, KR + 2, [(SX, SY, KR)], 116)
save(knob, "m_stick_knob")
save(knob, "m_rs_knob")

# the right stick: the same ring with its word on a badge
font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 20)
for name, word in (("m_rs_ring", "SKILL"), ("d_rs_ring", "BLOCK")):
    im = ring.resize((240, 240), Image.LANCZOS)
    d = ImageDraw.Draw(im)
    d.ellipse((164, 164, 238, 238), fill=(92, 34, 10, 255), outline=(255, 150, 70, 255), width=3)
    d.text((201, 201), word, font=font, fill=(255, 236, 205, 255), anchor="mm")
    save(im, name)

# the menu D-pad, whole: centre (512, 515), half 412 px of the 1024 picture
pad = Image.open(os.path.join(REF, "modern_dpad.png")).convert("RGBA")
save(pad.crop((100, 103, 924, 927)).resize((512, 512), Image.LANCZOS), "md_dpad")
