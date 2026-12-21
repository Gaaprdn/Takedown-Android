# Tema tombol WHITE LINE untuk skin MODERN (0.2.9, permintaan pengguna 2026-12-16): bulatan garis putih dari dua gambar pengguna
# (tools/ref/whiteline_attack.jpg = menyerang, whiteline_defend.jpg = bertahan). Hasil: touch/wl_*.png dan wld_*.png (bertahan).
# Stik, tombol pil, gear dan tombol pause digambar lewat kode dengan gaya garis yang sama (gambar pengguna tidak memuatnya).
# usage: python tools/whiteline_art.py
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(__file__)
REF = os.path.join(HERE, "ref")
OUT = os.path.join(HERE, "..", "app", "src", "main", "assets", "touch")
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
FONT_I = "/usr/share/fonts/truetype/dejavu/DejaVuSans-BoldOblique.ttf"
WHITE = (255, 255, 255, 255)


def save(im, name):
    im.save(os.path.join(OUT, name + ".png"), optimize=True)


def cut(img, cx, cy, half, discs, size):
    """square round (cx,cy); only the given discs (x, y, r) stay. The court's dark texture inside becomes plain translucent
    black, so only the lines, the icon, the word and the lit badge are opaque"""
    box = (cx - half, cy - half, cx + half, cy + half)
    part = np.asarray(img.crop(box).convert("RGB")).astype(np.float32)
    yy, xx = np.mgrid[box[1]:box[3], box[0]:box[2]] + 0.5
    mask = np.zeros(xx.shape)
    for x, y, r in discs:
        mask = np.maximum(mask, np.clip((r - np.hypot(xx - x, yy - y)) / 3 + 0.5, 0, 1))
    lum = part.max(axis=2)
    ink = np.clip((lum - 70) / 110, 0, 1)  # 0 = court, 1 = line / icon / word / badge light
    rgb = part * ink[..., None] + 8 * (1 - ink[..., None])
    alpha = np.maximum(0.55, ink) * mask
    out = np.dstack([rgb, alpha * 255]).clip(0, 255).astype(np.uint8)
    return Image.fromarray(out, "RGBA").resize((size, size), Image.LANCZOS)


attack = Image.open(os.path.join(REF, "whiteline_attack.jpg")).convert("RGB")
defend = Image.open(os.path.join(REF, "whiteline_defend.jpg")).convert("RGB")
for key, (cx, cy), (bx, by) in [("b", (672, 204), (784, 323)), ("a", (1073, 204), (1185, 322)),
                                ("y", (672, 556), (783, 670)), ("x", (1073, 556), (1185, 673))]:
    for prefix, img in (("wl_", attack), ("wld_", defend)):
        save(cut(img, cx, cy, 166, [(cx, cy, 152), (bx, by, 42)], 256), prefix + key)

S = 4  # supersampling for the drawn pieces


def canvas(w, h):
    return Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))


def fin(im, w, h):
    return im.resize((w, h), Image.LANCZOS)


def disc(d, c, r, fill=(8, 8, 8, 140), lines=((1.0, 3), (0.9, 2))):
    """the double white outline of the pictures"""
    cx, cy = c
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=fill)
    for k, w in lines:
        rr = r * k
        d.ellipse((cx - rr, cy - rr, cx + rr, cy + rr), outline=WHITE, width=int(w * S))


# the left stick: outer double ring with the four ticks, the knob alone (rings with a crosshair, as in the picture)
W = 272
im = canvas(W, W)
d = ImageDraw.Draw(im)
c = (W * S / 2, W * S / 2)
disc(d, c, W * S / 2 - 3 * S, fill=(8, 8, 8, 110), lines=((1.0, 3), (0.92, 2)))
for ang in range(4):
    v = np.array([np.cos(ang * np.pi / 2), np.sin(ang * np.pi / 2)])
    p0, p1 = np.array(c) + v * (W * S / 2) * 0.70, np.array(c) + v * (W * S / 2) * 0.78
    d.line([tuple(p0), tuple(p1)], fill=(255, 255, 255, 200), width=2 * S)
ring = fin(im, W, W)
save(ring, "wl_stick_ring")

K = 116
im = canvas(K, K)
d = ImageDraw.Draw(im)
c = (K * S / 2, K * S / 2)
disc(d, c, K * S / 2 - 3 * S, fill=(12, 12, 12, 190), lines=((1.0, 3), (0.80, 2)))
r = K * S * 0.20
d.ellipse((c[0] - r, c[1] - r, c[0] + r, c[1] + r), outline=(255, 255, 255, 220), width=2 * S)
for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
    d.line([(c[0] + dx * r * 0.7, c[1] + dy * r * 0.7), (c[0] + dx * r * 1.5, c[1] + dy * r * 1.5)],
           fill=(255, 255, 255, 220), width=2 * S)
knob = fin(im, K, K)
save(knob, "wl_stick_knob")
save(knob, "wl_rs_knob")

# the right stick: the same ring with its word on a badge (SKILL attacking, BLOCK defending)
font = ImageFont.truetype(FONT, 20 * S)
for name, word in (("wl_rs_ring", "SKILL"), ("wld_rs_ring", "BLOCK")):
    big = ring.resize((240, 240), Image.LANCZOS)
    im = canvas(240, 240)
    im.paste(big.resize((240 * S, 240 * S), Image.LANCZOS), (0, 0))
    d = ImageDraw.Draw(im)
    bc, br = (201 * S, 201 * S), 37 * S
    d.ellipse((bc[0] - br, bc[1] - br, bc[0] + br, bc[1] + br), fill=(14, 14, 14, 235), outline=WHITE, width=3 * S)
    d.text(bc, word, font=font, fill=WHITE, anchor="mm")
    save(fin(im, 240, 240), name)


def pill(word, name, w=201, h=81):
    im = canvas(w, h)
    d = ImageDraw.Draw(im)
    r = (h - 8) * S / 2
    box = (4 * S, 4 * S, (w - 4) * S, (h - 4) * S)
    d.rounded_rectangle(box, radius=r, fill=(8, 8, 8, 140))
    d.rounded_rectangle(box, radius=r, outline=WHITE, width=3 * S)
    inner = (9 * S, 9 * S, (w - 9) * S, (h - 9) * S)
    d.rounded_rectangle(inner, radius=r - 5 * S, outline=WHITE, width=2 * S)
    d.text((w * S / 2, h * S / 2), word, font=ImageFont.truetype(FONT_I, 27 * S), fill=WHITE, anchor="mm")
    save(fin(im, w, h), name)


pill("SPRINT", "wl_sprint")
pill("TRICK", "wl_lt")
pill("SKIP", "wl_skip")
pill("START", "wl_press")


def sphere(name, glyph):
    n = 114
    im = canvas(n, n)
    d = ImageDraw.Draw(im)
    c = (n * S / 2, n * S / 2)
    disc(d, c, n * S / 2 - 3 * S, fill=(8, 8, 8, 150))
    if glyph == "pause":
        for x in (-9, 9):
            d.rounded_rectangle((c[0] + (x - 5) * S, c[1] - 17 * S, c[0] + (x + 5) * S, c[1] + 17 * S), radius=2 * S, fill=WHITE)
    else:  # gear: a ring with eight teeth
        for k in range(8):
            a = k * np.pi / 4
            p = (c[0] + np.cos(a) * 21 * S, c[1] + np.sin(a) * 21 * S)
            d.line([(c[0] + np.cos(a) * 14 * S, c[1] + np.sin(a) * 14 * S), p], fill=WHITE, width=7 * S)
        d.ellipse((c[0] - 16 * S, c[1] - 16 * S, c[0] + 16 * S, c[1] + 16 * S), outline=WHITE, width=5 * S)
    save(fin(im, n, n), name)


sphere("wl_start", "pause")
sphere("wl_gear", "gear")

# the menu D-pad (picture from the player, tools/ref/whiteline_dpad.jpg, 1024x1024): the circle's centre (512, 512), radius 379;
# cut like the buttons (court darkness becomes translucent black), drawn like md_dpad: its arrows are 247 px from the centre, md_dpad's
# 270 px at 412 px half width, so the cut is 382 px half width (arrows land at ~266, where the menu's highlight and touch expect them)
pad = Image.open(os.path.join(REF, "whiteline_dpad.jpg")).convert("RGB")
save(cut(pad, 512, 512, 382, [(512, 512, 381)], 512), "wl_dpad")
