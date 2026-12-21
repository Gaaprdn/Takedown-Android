# Cuts the match controls' art out of the player's reference picture (tools/ref/match_buttons_v3.jpg, 1318x736, the
# 0.4.3 picture, clear glass with no splash; the water-splash one of 0.4.1 is tools/ref/match_buttons_v2.jpg; the 1376x768 one of 0.4.0 stays in tools/ref/match_buttons.jpg, its script in tools/ref_art_v1.py):
# the four face buttons with their badges, SPRINT, and the two sticks (the knob lifted out of its ring so it can move).
# Each control keeps its water splash: inside its bubble the picture's pixels are kept whole (opaque), outside it the
# alpha comes from how far a pixel is from the picture's dark green background, so the splash is see-through over the
# game. Only the control's own connected blob is kept, so a neighbour's splash does not leak in.
# Writes assets/touch/m_*.png. m_lt and m_start have no model in the picture: tools/liquid_art.py draws them (they start
# hidden in the match look since 0.4.1). usage: python tools/ref_art.py
import math
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
from scipy import ndimage as ndi

HERE = os.path.dirname(__file__)
OUT = os.path.join(HERE, "..", "app", "src", "main", "assets", "touch")
BG = np.array([14, 39, 17], np.float32)  # the picture's background
PIX = DIFF = BLOBS = None
H = W = 0


def use(name):
    """picks the reference picture the cuts come from (assets of tools/ref)"""
    global PIX, DIFF, BLOBS, H, W
    PIX = np.asarray(Image.open(os.path.join(HERE, "ref", name)).convert("RGB")).astype(np.float32)
    H, W = PIX.shape[:2]
    DIFF = np.abs(PIX - BG).max(axis=2)
    # the blobs of the picture: anything clearly off the background, grown a little so a splash's droplets join it
    BLOBS = ndi.label(ndi.binary_dilation(DIFF > 30, iterations=6))[0]
SS = 4
SOLID = 0.7  # how opaque the inside of a bubble or dish is: tinted glass over the game, as the picture's dark green behind it



def disc_mask(box, discs, pills=()):
    """soft opaque shapes (circles (x,y,r), pills (x0,y0,x1,y1)) in the box's pixels, in picture coordinates"""
    w, h = box[2] - box[0], box[3] - box[1]
    yy, xx = np.mgrid[0:h * SS, 0:w * SS]
    xx = xx / SS + box[0] + 0.5 / SS
    yy = yy / SS + box[1] + 0.5 / SS
    m = np.zeros((h * SS, w * SS), bool)
    for x, y, r in discs:
        m |= (xx - x) ** 2 + (yy - y) ** 2 <= r * r
    for x0, y0, x1, y1 in pills:
        r = (y1 - y0) / 2
        cx = np.clip(xx, x0 + r, x1 - r)
        m |= (xx - cx) ** 2 + (yy - (y0 + y1) / 2) ** 2 <= r * r
    return m.reshape(h, SS, w, SS).mean(axis=(1, 3)).astype(np.float32)


def cut(box, discs, pills=(), blob_at=None, pix=None, splash=True):
    x0, y0, x1, y1 = box
    rgb = (PIX if pix is None else pix)[y0:y1, x0:x1]
    solid = disc_mask(box, discs, pills)
    # splash: alpha from the distance to the background, inside this control's blob only
    blob = BLOBS[y0:y1, x0:x1] == BLOBS[blob_at[1], blob_at[0]]
    a = np.clip((DIFF[y0:y1, x0:x1] - 14) / 50.0, 0, 1) * blob * (1.0 if splash else 0.0)
    a = np.maximum(a, solid * SOLID)
    # the splash's colour with the background taken out, so it adds to the game instead of darkening it
    un = np.clip(BG + (rgb - BG) / np.maximum(a, 0.08)[..., None], 0, 255)
    col = solid[..., None] * rgb + (1 - solid[..., None]) * un
    out = np.dstack([col, a * 255]).clip(0, 255).astype(np.uint8)
    return Image.fromarray(out, "RGBA")


def square(cx, cy, half):
    return (cx - half, cy - half, cx + half, cy + half)


def save(img, name):
    os.makedirs(OUT, exist_ok=True)
    img.save(os.path.join(OUT, name + ".png"), optimize=True)
    print(f"{name}: {img.width}x{img.height}")


def hollowed(centre, r_hole, r0, r1):
    """the picture with the knob's place at centre filled with the dish's own colour round it (each angle takes the
    colour of the band r0..r1 at that angle), so the knob can move over it"""
    yy, xx = np.mgrid[0:H, 0:W]
    rho = np.hypot(xx - centre[0], yy - centre[1])
    ang = np.arctan2(yy - centre[1], xx - centre[0])
    bins = 24
    idx = ((ang + np.pi) / (2 * np.pi) * bins).astype(int) % bins
    band = (rho >= r0) & (rho <= r1)
    mean = np.zeros((bins, 3), np.float32)
    for b in range(bins):
        sel = band & (idx == b)
        mean[b] = PIX[sel].mean(axis=0) if sel.any() else BG
    out = PIX.copy()
    hole = rho < r_hole
    out[hole] = mean[idx][hole]
    # the hole takes a heavy blur so the angle bins do not show as a fan, and its edge blends into the dish
    blur = np.stack([ndi.gaussian_filter(out[..., c], 9) for c in range(3)], axis=-1)
    soft = np.clip((r_hole + 4 - rho) / 8, 0, 1)[..., None]
    return out * (1 - soft) + blur * soft


FACES = {"a": ((962, 658, 53), (1004, 696, 18)), "x": ((979, 528, 54), (1021, 569, 18)),
         "y": ((1095, 430, 53), (1136, 472, 18)), "b": ((1241, 401, 51), (1278, 447, 18))}
RC = (1179, 600)  # the SKILL / BLOCK stick's centre


def faces(prefix):
    """face buttons: the bubble (centre, radius) and its badge, in a square of half 64 that holds the badge"""
    for k, (bub, bad) in FACES.items():
        save(cut(square(bub[0], bub[1], 64), [(bub[0], bub[1], bub[2] - 1), (bad[0], bad[1], bad[2] - 1)],
                 blob_at=(bub[0], bub[1])), prefix + k)


def right_ring(name):
    """the right stick's dish with its outer ring (r 100) and badge, without the knob (r 32)"""
    pix = hollowed(RC, 36, 39, 48)
    save(cut(square(*RC, 120), [(*RC, 83), (1267, 684, 26)], blob_at=RC, pix=pix), name)


def main():
    # the picture with the ball: m_*, Pass / Crossing / Skill / Shooting and the SKILL stick
    use("match_buttons_v3.jpg")
    faces("m_")
    # SPRINT: the pill in a box centred on it, so the art's centre is the pill's (body = its height over its width)
    cx, cy = 1198.5, 262.5
    box = (int(cx - 100.5), int(cy - 40.5), int(cx + 100.5), int(cy + 40.5))
    save(cut(box, [], pills=[(1103, 227, 1294, 298)], blob_at=(1198, 262)), "m_sprint")
    # left stick: the dish with its outer ring (r 126) without its knob (r 56), and the knob alone, cut as big as the
    # code draws it (0.42 of the ring's half size)
    lc = (194, 544)
    pix = hollowed(lc, 60, 63, 72)
    save(cut(square(*lc, 136), [(*lc, 104)], blob_at=lc, pix=pix), "m_stick_ring")
    save(cut(square(*lc, 57), [(*lc, 56)], blob_at=lc, splash=False), "m_stick_knob")
    right_ring("m_rs_ring")
    save(cut(square(*RC, 50), [(*RC, 32)], blob_at=RC, splash=False), "m_rs_knob")
    # the picture without the ball (0.4.5): d_*, Switch / Tackle / Intercept / Skill and the BLOCK stick; the rest
    # (sticks' knobs, left stick, SPRINT) is the same
    use("match_buttons_defense.jpg")
    faces("d_")
    right_ring("d_rs_ring")
    use("match_buttons_v3.jpg")


FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-BoldOblique.ttf"


def make_pill(name, text):
    """a pill like SPRINT's with another word: SPRINT's pill with its word taken out (each row runs between the pill's own
    pixels either side of the word) and the text set in the same slanted bold. The pill is the picture's, so it matches"""
    img = Image.open(os.path.join(OUT, "m_sprint.png")).convert("RGBA")
    a = np.asarray(img).astype(np.float32)
    x0, x1, y0, y1 = 44, 160, 26, 57  # the word's box in the art, with room
    for y in range(y0, y1):
        l, r = a[y, x0 - 2:x0 + 1].mean(axis=0), a[y, x1:x1 + 3].mean(axis=0)
        t = np.linspace(0, 1, x1 - x0)[:, None]
        a[y, x0:x1] = l * (1 - t) + r * t
    img = Image.fromarray(a.clip(0, 255).astype(np.uint8), "RGBA")
    blur = img.filter(ImageFilter.GaussianBlur(2.5))
    box = (x0 - 4, y0 - 2, x1 + 4, y1 + 2)
    img.paste(blur.crop(box), box)
    f = ImageFont.truetype(FONT, 29)
    ss = 4
    layer = Image.new("RGBA", (img.width * ss, img.height * ss), (0, 0, 0, 0))
    cx, cy = img.width / 2, img.height / 2 + 0.5
    for off, col in (((0, 2.5), (8, 40, 14, 120)), ((0, 0), (226, 246, 226, 255))):
        ImageDraw.Draw(layer).text(((cx + off[0]) * ss, (cy + off[1]) * ss), text, font=f.font_variant(size=29 * ss),
                                   fill=col, anchor="mm")
    layer = layer.resize(img.size, Image.LANCZOS)
    save(Image.alpha_composite(img, layer), name)


def on_sphere(name, draw):
    """the clear sphere of the left stick's knob with a white icon on it (draw(d, cx, cy, col, dy, ss) paints it)"""
    img = Image.open(os.path.join(OUT, "m_stick_knob.png")).convert("RGBA")
    ss = 4
    w, h = img.size
    layer = Image.new("RGBA", (w * ss, h * ss), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    draw(d, w * ss / 2, h * ss / 2, (8, 50, 20, 110), 2 * ss, ss)
    draw(d, w * ss / 2, h * ss / 2, (232, 250, 232, 240), 0, ss)
    layer = layer.resize(img.size, Image.LANCZOS)
    save(Image.alpha_composite(img, layer), name)


def make_start():
    """START: the sphere with the two bars of a pause sign"""
    def bars(d, cx, cy, col, dy, ss):
        for sx in (-1, 1):
            x = cx + sx * 11 * ss
            d.rounded_rectangle((x - 6.5 * ss, cy + dy - 21 * ss, x + 6.5 * ss, cy + dy + 21 * ss), radius=3 * ss, fill=col)
    on_sphere("m_start", bars)


def make_gear():
    """the settings gear in the match look: the clear green sphere of the left stick's knob with a gear on it"""
    img = Image.open(os.path.join(OUT, "m_stick_knob.png")).convert("RGBA")
    ss = 4
    w, h = img.size
    layer = Image.new("RGBA", (w * ss, h * ss), (0, 0, 0, 0))
    cx, cy = w * ss / 2, h * ss / 2

    def gear(dx, dy, col):
        d = ImageDraw.Draw(layer)
        body, tooth, n = 21 * ss, 29 * ss, 8
        for k in range(n):
            ang = 2 * math.pi * k / n
            ux, uy, vx, vy = math.cos(ang), math.sin(ang), -math.sin(ang), math.cos(ang)
            pts = [(body * 0.9, -7 * ss), (tooth, -5 * ss), (tooth, 5 * ss), (body * 0.9, 7 * ss)]
            d.polygon([(cx + dx * ss + ux * x + vx * y, cy + dy * ss + uy * x + vy * y) for x, y in pts], fill=col)
        d.ellipse((cx + dx * ss - body, cy + dy * ss - body, cx + dx * ss + body, cy + dy * ss + body), fill=col)

    gear(0, 2, (8, 50, 20, 110))
    gear(0, 0, (232, 250, 232, 240))
    d = ImageDraw.Draw(layer)
    hole = 9 * ss
    # the hub's hole shows the sphere: cut it out of the gear
    mask = Image.new("L", layer.size, 255)
    ImageDraw.Draw(mask).ellipse((cx - hole, cy - hole, cx + hole, cy + hole), fill=0)
    layer.putalpha(Image.fromarray((np.asarray(layer.getchannel("A")).astype(np.float32) * np.asarray(mask) / 255).astype(np.uint8)))
    layer = layer.resize(img.size, Image.LANCZOS)
    save(Image.alpha_composite(img, layer), "m_gear")


if __name__ == "__main__":
    main()
    make_pill("m_lt", "TRICK")
    make_pill("m_skip", "SKIP")      # 0.6.0: the intro video's SKIP (A), SPRINT's pill with another word
    make_pill("m_press", "START")    # 0.6.0: the title screen's START, the same pill
    make_start()
    make_gear()
