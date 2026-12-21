# (Only m_lt and m_start are written by main() now; the rest of the match art is cut from the player's picture by
# tools/ref_art.py.) Draws the match controls' liquid look (water-drop bubbles with an icon, a caption and the pad's letter badge, a
# SPRINT pill, a teal left stick and a green SKILL stick) into the APK's assets/touch as m_*.png, where
# native/touch.cpp loads them and uses them only while a match is on (the menus keep the glass art of glass_art.py).
# Nothing else is needed: python tools/liquid_art.py
import math
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

OUT = os.path.join(os.path.dirname(__file__), "..", "app", "src", "main", "assets", "touch")
SS = 2  # the liquid body is computed this many times bigger, then reduced
FONT_B = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
FONT_BI = "/usr/share/fonts/truetype/dejavu/DejaVuSans-BoldOblique.ttf"
FONT_C = "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf"

# face buttons: (letter, caption, edge colour, middle colour, glow colour); the greens and teals of the reference
FACE = {
    "a": ("A", "Umpan", (88, 178, 98), (140, 214, 140), (214, 255, 205)),
    "x": ("X", "Crossing", (30, 150, 140), (70, 196, 178), (170, 255, 235)),
    "y": ("Y", "Skill", (14, 82, 80), (28, 124, 112), (110, 220, 190)),
    "b": ("B", "Shooting", (10, 58, 54), (22, 96, 84), (90, 200, 170)),
}
TEAL = ((34, 150, 138), (82, 214, 190), (190, 255, 240))  # the left stick
GREEN = ((62, 160, 56), (120, 214, 100), (214, 255, 190))  # the SKILL stick
PILL = ((78, 168, 98), (132, 208, 142), (220, 255, 215))  # SPRINT and the small pills


def font(path, size):
    try:
        return ImageFont.truetype(path, size)
    except OSError:
        return ImageFont.load_default()


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def blob_radius(theta, seed, wobble):
    """a drop's edge: the circle's radius pushed in and out by a few slow waves, so it is not a perfect circle"""
    rng = np.random.default_rng(seed)
    r = np.ones_like(theta)
    for k in (2, 3, 4, 5):
        r += rng.uniform(0.4, 1.0) * wobble / k * np.cos(k * theta + rng.uniform(0, 2 * math.pi))
    return r


def liquid(w, h, depth, edge, mid, glow, hl, alpha=0.86, dark=0.0):
    """
    The liquid body as an RGBA array. depth is 0 at the edge and 1 or more well inside it (w x h, supersampled).
    hl is the specular highlight's (cx, cy, rx, ry, angle degrees) in shares of the width and height.
    """
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    nx, ny = xx / w, yy / h
    inside = smooth(0.0, 0.035, depth)  # anti-aliased edge
    core = smooth(0.0, 0.55, depth)
    col = np.zeros((h, w, 3), np.float32)
    for c in range(3):
        col[..., c] = edge[c] * (1 - core) + mid[c] * core
    # the drop's lower part catches light: a soft glow low in the middle
    gx, gy = (nx - 0.5) / 0.30, (ny - 0.74) / 0.22
    g = np.exp(-(gx * gx + gy * gy)) * smooth(0.05, 0.4, depth)
    for c in range(3):
        col[..., c] = col[..., c] * (1 - 0.65 * g) + glow[c] * 0.65 * g
    # a darker body just inside the rim, as water thickens at its edge
    rim = smooth(0.0, 0.18, depth) * (1 - smooth(0.18, 0.42, depth))
    col *= (1 - 0.28 * (1 - smooth(0.0, 0.3, depth)) * (1 - rim * 0.3) - dark)[..., None]
    # the bright rim line
    line = np.exp(-(((depth - 0.045) / 0.028) ** 2))
    ang = np.arctan2(ny - 0.5, nx - 0.5)
    lit = 0.45 + 0.55 * np.maximum(np.cos(ang + 2.4), np.cos(ang - 0.7)) ** 2  # upper left and lower right
    for c in range(3):
        col[..., c] = col[..., c] * (1 - 0.7 * line * lit) + 255 * 0.7 * line * lit
    # the specular highlight, a tilted soft ellipse
    cx, cy, rx, ry, a = hl
    t = math.radians(a)
    dx, dy = nx - cx, ny - cy
    u = (dx * math.cos(t) + dy * math.sin(t)) / rx
    v = (-dx * math.sin(t) + dy * math.cos(t)) / ry
    spec = np.exp(-(u * u + v * v) * 1.6) * smooth(0.04, 0.16, depth)
    for c in range(3):
        col[..., c] = col[..., c] * (1 - 0.55 * spec) + 255 * 0.55 * spec
    # a small hard glint
    gl = np.exp(-(((nx - (cx - rx * 0.55)) / 0.025) ** 2 + ((ny - (cy - ry * 0.2)) / 0.02) ** 2))
    col = col * (1 - 0.8 * gl[..., None]) + 255 * 0.8 * gl[..., None]
    a = (alpha + (1 - alpha) * 0.0 + 0.12 * (1 - core)) * inside
    a = np.clip(a + 0.25 * spec + 0.5 * line * lit, 0, 1) * inside
    out = np.dstack([np.clip(col, 0, 255), a * 255]).astype(np.uint8)
    return Image.fromarray(out, "RGBA")


def drop(size, radius, centre, colours, seed, hl=(0.36, 0.28, 0.22, 0.10, -32), wobble=0.035, alpha=0.86):
    """a round drop of liquid, size square, radius and centre in pixels (of the final image)"""
    n = size * SS
    yy, xx = np.mgrid[0:n, 0:n].astype(np.float32)
    dx, dy = xx - centre[0] * SS, yy - centre[1] * SS
    rho = np.sqrt(dx * dx + dy * dy)
    theta = np.arctan2(dy, dx)
    r = radius * SS * blob_radius(theta, seed, wobble)
    depth = (r - rho) / (radius * SS)
    # hl is given in shares of the whole image, as liquid() wants
    return liquid(n, n, depth, *colours, hl, alpha=alpha)


def pill_depth(w, h, pad, wobble_seed):
    n_w, n_h = w * SS, h * SS
    yy, xx = np.mgrid[0:n_h, 0:n_w].astype(np.float32)
    cx, cy = n_w / 2, n_h / 2
    half_h = n_h / 2 - pad * SS
    half_len = n_w / 2 - pad * SS - half_h
    # distance to the pill's centre segment, minus its half height
    px = np.clip(np.abs(xx - cx) - half_len, 0, None)
    sd = np.sqrt(px * px + (yy - cy) ** 2) - half_h
    # a slow ripple of the edge so it is not machined
    rng = np.random.default_rng(wobble_seed)
    ripple = 0.018 * half_h * (np.sin(xx / n_w * 2 * math.pi * 2 + rng.uniform(0, 6)) + np.sin(yy / n_h * 5 + rng.uniform(0, 6)))
    return (-sd + ripple) / half_h, n_w, n_h


def down(img, w, h):
    return img.resize((w, h), Image.LANCZOS)


def ink(draw, shape_fn, s=1.0):
    shape_fn(draw, s)


# ---- icons, drawn white in a 100 x 100 box on a transparent layer, then pasted into the bubble ----

def ball(d, cx, cy, r, fill=(255, 255, 255, 235)):
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=fill, outline=(40, 90, 80, 255), width=max(1, int(r / 9)))
    # the middle pentagon and spokes
    pts = [(cx + r * 0.38 * math.cos(math.radians(-90 + 72 * i)), cy + r * 0.38 * math.sin(math.radians(-90 + 72 * i))) for i in range(5)]
    d.polygon(pts, fill=(40, 90, 80, 255))
    for i in range(5):
        a = math.radians(-90 + 72 * i)
        d.line((cx + r * 0.38 * math.cos(a), cy + r * 0.38 * math.sin(a), cx + r * 0.92 * math.cos(a), cy + r * 0.92 * math.sin(a)),
               fill=(40, 90, 80, 255), width=max(1, int(r / 9)))


def boot(d, ox, oy, k, fill=(255, 255, 255, 245)):
    """a football boot, toe to the right: a shaft, a sole with studs"""
    p = [(0, 0), (22, 0), (26, 14), (46, 22), (70, 30), (86, 42), (88, 54), (0, 54)]
    d.polygon([(ox + x * k, oy + y * k) for x, y in p], fill=fill)
    d.rectangle((ox, oy + 50 * k, ox + 88 * k, oy + 58 * k), fill=(30, 80, 72, 255))
    for sx in (8, 34, 60, 80):
        d.rectangle((ox + (sx - 3) * k, oy + 58 * k, ox + (sx + 3) * k, oy + 65 * k), fill=fill)
    for i in range(3):  # laces
        d.line((ox + (32 + i * 9) * k, oy + (24 + i * 4) * k, ox + (38 + i * 9) * k, oy + (18 + i * 4) * k),
               fill=(30, 80, 72, 255), width=max(1, int(2 * k)))


def star(d, cx, cy, r, fill):
    pts = []
    for i in range(10):
        rr = r if i % 2 == 0 else r * 0.45
        a = math.radians(-90 + 36 * i)
        pts.append((cx + rr * math.cos(a), cy + rr * math.sin(a)))
    d.polygon(pts, fill=fill)


def icon_layer(kind, size):
    """the icon on a size x size layer, the middle top of the bubble: it stays in about 46% of the width"""
    big = size * 4
    img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    k = big / 100.0
    if kind == "a":  # a boot kicking a ball
        boot(d, 24 * k, 38 * k, 0.62 * k)
        ball(d, 30 * k, 36 * k, 11 * k)
    elif kind == "x":  # a ball swung in a curve
        d.arc((12 * k, 22 * k, 92 * k, 98 * k), 195, 330, fill=(255, 255, 255, 235), width=int(5 * k))
        d.polygon([(26 * k, 52 * k), (40 * k, 52 * k), (33 * k, 64 * k)], fill=(255, 255, 255, 235))
        ball(d, 68 * k, 42 * k, 17 * k)
    elif kind == "y":  # a boot with a star
        boot(d, 16 * k, 38 * k, 0.78 * k)
        star(d, 72 * k, 30 * k, 15 * k, (255, 236, 150, 255))
    elif kind == "b":  # a goal and a ball
        d.rectangle((8 * k, 22 * k, 92 * k, 74 * k), outline=(255, 255, 255, 245), width=int(5 * k))
        for i in range(1, 6):
            d.line((8 * k + i * 14 * k, 22 * k, 8 * k + i * 14 * k, 74 * k), fill=(255, 255, 255, 110), width=int(1.6 * k))
        for j in range(1, 3):
            d.line((8 * k, 22 * k + j * 17.3 * k, 92 * k, 22 * k + j * 17.3 * k), fill=(255, 255, 255, 110), width=int(1.6 * k))
        ball(d, 62 * k, 52 * k, 14 * k)
        d.line((14 * k, 62 * k, 44 * k, 56 * k), fill=(255, 255, 255, 245), width=int(3 * k))
    return img.resize((size, size), Image.LANCZOS)


def text_centred(img, xy, text, f, fill, shadow=True):
    d = ImageDraw.Draw(img)
    tw = d.textlength(text, font=f)
    bbox = f.getbbox(text)
    x = xy[0] - tw / 2
    y = xy[1] - (bbox[1] + bbox[3]) / 2
    if shadow:
        d.text((x + 1.5, y + 2.5), text, font=f, fill=(0, 30, 28, 150))
    d.text((x, y), text, font=f, fill=fill)


def badge(img, c, r, letter, tint):
    """the pad's letter in a dark round badge with a pale rim, as on the reference"""
    n = int(r * 2 + 8)
    lay = Image.new("RGBA", (n * 4, n * 4), (0, 0, 0, 0))
    d = ImageDraw.Draw(lay)
    cc, rr = n * 2, r * 4
    d.ellipse((cc - rr, cc - rr, cc + rr, cc + rr), fill=(10, 60, 56, 235), outline=(210, 255, 240, 235), width=int(r * 0.22))
    f = font(FONT_B, int(r * 4 * 1.15))
    text_centred(lay, (cc, cc), letter, f, (230, 255, 245, 255), shadow=False)
    lay = lay.resize((n, n), Image.LANCZOS)
    img.alpha_composite(lay, (int(c[0] - n / 2), int(c[1] - n / 2)))


def face_button(key, seed):
    size = 256
    letter, caption, edge, mid, glow = FACE[key]
    centre, radius = (128, 128), 98
    img = drop(size, radius, centre, (edge, mid, glow), seed, hl=(0.40, 0.25, 0.20, 0.09, -30))
    img = down(img, size, size)
    # the icon over the middle, the caption under it
    ic = icon_layer(key, 118)
    img.alpha_composite(ic, (128 - 59, 44))
    text_centred(img, (128, 174), caption, font(FONT_C, 31 if len(caption) < 8 else 26), (240, 255, 248, 255))
    badge(img, (128 + 76, 128 + 76), 31, letter, edge)
    return img


def pill(name, label, width, height, seed, colours, size_ratio=0.50, italic=True):
    depth, n_w, n_h = pill_depth(width, height, 6, seed)
    body = liquid(n_w, n_h, depth, *colours, (0.30, 0.26, 0.22, 0.11, -4), alpha=0.82)
    img = down(body, width, height)
    f = font(FONT_BI if italic else FONT_B, int(height * size_ratio))
    text_centred(img, (width / 2, height / 2 + 2), label, f, (238, 255, 246, 255))
    return img


def stick_ring(size, colours, seed, badge_text=None):
    centre = (size / 2, size / 2)
    radius = size * (0.455 if badge_text is None else 0.40)
    if badge_text:
        centre = (size * 0.46, size * 0.46)
    edge, mid, glow = colours
    img = drop(size, radius, centre, (edge, mid, glow), seed, hl=(0.30, 0.20, 0.30, 0.09, -35), wobble=0.03, alpha=0.62)
    img = down(img, size, size)
    d = ImageDraw.Draw(img)
    # the dish the knob sits in: a darker ring inside, thin pale rings and the four direction marks
    lay = Image.new("RGBA", (size * 4, size * 4), (0, 0, 0, 0))
    ld = ImageDraw.Draw(lay)
    c4 = (centre[0] * 4, centre[1] * 4)
    for rr, col, wd in ((0.80, (230, 255, 245, 150), 3), (0.62, (10, 70, 62, 140), 22), (0.60, (230, 255, 245, 110), 3)):
        R = radius * rr * 4
        ld.ellipse((c4[0] - R, c4[1] - R, c4[0] + R, c4[1] + R), outline=col, width=wd)
    for i in range(4):
        a = math.radians(i * 90)
        tip = (c4[0] + math.cos(a) * radius * 4 * 0.93, c4[1] + math.sin(a) * radius * 4 * 0.93)
        l = (c4[0] + math.cos(a + 0.11) * radius * 4 * 0.82, c4[1] + math.sin(a + 0.11) * radius * 4 * 0.82)
        r_ = (c4[0] + math.cos(a - 0.11) * radius * 4 * 0.82, c4[1] + math.sin(a - 0.11) * radius * 4 * 0.82)
        ld.polygon([tip, l, r_], fill=(235, 255, 250, 200))
    lay = lay.resize((size, size), Image.LANCZOS)
    img.alpha_composite(lay)
    if badge_text:
        r = size * 0.115
        n = int(r * 2 + 8)
        bl = Image.new("RGBA", (n * 4, n * 4), (0, 0, 0, 0))
        bd = ImageDraw.Draw(bl)
        cc, rr = n * 2, r * 4
        bd.ellipse((cc - rr, cc - rr, cc + rr, cc + rr), fill=(10, 60, 56, 235), outline=(210, 255, 240, 235), width=int(r * 0.2))
        text_centred(bl, (cc, cc), badge_text, font(FONT_B, int(r * 4 * 0.60)), (235, 255, 245, 255), shadow=False)
        bl = bl.resize((n, n), Image.LANCZOS)
        img.alpha_composite(bl, (int(size * 0.84 - n / 2), int(size * 0.84 - n / 2)))
    return img


def stick_knob(size, colours, seed):
    edge, mid, glow = colours
    img = drop(size, size * 0.46, (size / 2, size / 2), (edge, mid, glow), seed, hl=(0.38, 0.27, 0.22, 0.10, -32), wobble=0.02, alpha=0.9)
    img = down(img, size, size)
    # a second, smaller dome inside: the reference's knob is a bubble within a bubble
    inner = drop(size, size * 0.26, (size / 2, size / 2 + size * 0.02), (mid, glow, (255, 255, 255)), seed + 5,
                 hl=(0.42, 0.40, 0.14, 0.06, -30), wobble=0.015, alpha=0.75)
    img.alpha_composite(down(inner, size, size))
    return img


def save(img, name):
    os.makedirs(OUT, exist_ok=True)
    img.save(os.path.join(OUT, name + ".png"), optimize=True)
    print(f"{name}: {img.width}x{img.height}")


def main():
    # the face buttons, SPRINT and the sticks are cut from the player's picture (tools/ref_art.py); only the two small
    # pills have no model there. The other drawings above stay for anyone who wants the all-drawn set: call them here
    save(pill("m_lt", "LT", 256, 102, 8, PILL, 0.52, False), "m_lt")
    # m_start is made from SPRINT's pill by tools/ref_art.py since 0.4.2; writing it here would overwrite it


if __name__ == "__main__":
    main()
