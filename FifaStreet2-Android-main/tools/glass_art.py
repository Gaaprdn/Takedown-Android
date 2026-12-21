# Draws the touch controls' glass look (translucent bubbles, pills, a plus-shaped dpad, a ring stick with a glass ball)
# into the APK's assets/touch, where native/touch.cpp loads it. Nothing else is needed: python tools/glass_art.py
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

OUT = os.path.join(os.path.dirname(__file__), "..", "app", "src", "main", "assets", "touch")
SS = 4  # drawn this many times bigger, then reduced
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"

COLOURS = {"a": (70, 200, 90), "b": (230, 70, 60), "x": (70, 140, 235), "y": (240, 205, 50)}
WHITE = (235, 255, 240)


def font(size):
    try:
        return ImageFont.truetype(FONT, size)
    except OSError:
        return ImageFont.load_default()


def finish(img, name, width):
    h = round(img.height * width / img.width)
    img = img.resize((width, h), Image.LANCZOS)
    img.save(os.path.join(OUT, name + ".png"), optimize=True)
    print(f"{name}: {img.width}x{img.height}")


def layer(w, h):
    return Image.new("RGBA", (w, h), (0, 0, 0, 0))


def mask_of(w, h, shape):
    m = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(m)
    shape(d)
    return m


def glass(w, h, shape, colour, strength=1.0, rim=1.0):
    """a glass body inside shape(draw): the colour's tint fading down, a bright rim, a soft gloss on top, a glow below"""
    if tuple(colour) == WHITE:  # the neutral controls are clearer than the coloured ones
        strength *= 0.62
    body = mask_of(w, h, shape)
    img = layer(w, h)
    ys = np.linspace(0, 1, h)[:, None] * np.ones((1, w))
    a = (110 + 95 * ys) * strength  # a little clearer at the top, denser at the foot
    rgb = np.zeros((h, w, 4), np.float32)
    top = np.array([255, 255, 255], np.float32)
    col = np.array(colour, np.float32)
    mix = (0.62 + 0.38 * ys)[..., None]
    rgb[..., :3] = top * (1 - mix) + col * mix
    rgb[..., 3] = a
    img = Image.fromarray(rgb.clip(0, 255).astype(np.uint8), "RGBA")
    # the rim: the body's edge, drawn as the body minus itself shrunk
    shrunk = body.filter(ImageFilter.MinFilter(max(3, (w // 40) | 1)))
    edge = Image.fromarray((np.asarray(body, np.int16) - np.asarray(shrunk, np.int16)).clip(0, 255).astype(np.uint8))
    edge = edge.filter(ImageFilter.GaussianBlur(w / 400))
    rimimg = Image.new("RGBA", (w, h), (*[min(255, int(c * 0.5 + 130)) for c in colour], int(215 * rim)))
    # the gloss: a pale ellipse over the top third
    gloss = mask_of(w, h, lambda d: d.ellipse((w * 0.18, h * 0.05, w * 0.82, h * 0.42), fill=85))
    gloss = gloss.filter(ImageFilter.GaussianBlur(w / 60))
    glossimg = Image.new("RGBA", (w, h), (255, 255, 255, 255))
    glossimg.putalpha(Image.fromarray((np.asarray(gloss, np.float32) * np.asarray(body, np.float32) / 255).astype(np.uint8)))
    # the glow: the colour brightening along the foot
    glow = mask_of(w, h, lambda d: d.ellipse((w * 0.18, h * 0.62, w * 0.82, h * 1.02), fill=90))
    glow = glow.filter(ImageFilter.GaussianBlur(w / 30))
    glowimg = Image.new("RGBA", (w, h), (*[min(255, int(c * 0.6 + 100)) for c in colour], 255))
    glowimg.putalpha(Image.fromarray((np.asarray(glow, np.float32) * np.asarray(body, np.float32) / 255).astype(np.uint8)))
    out = layer(w, h)
    out.paste(img, (0, 0), body)
    out = Image.alpha_composite(out, glowimg)
    out = Image.alpha_composite(out, glossimg)
    rimimg.putalpha(Image.fromarray((np.asarray(edge, np.float32) * (rim * 215 / 255)).astype(np.uint8)))
    return Image.alpha_composite(out, rimimg)


def text(img, label, size, colour, dy=0):
    d = ImageDraw.Draw(img)
    f = font(size)
    box = d.textbbox((0, 0), label, font=f)
    x = (img.width - (box[2] - box[0])) / 2 - box[0]
    y = (img.height - (box[3] - box[1])) / 2 - box[1] + dy
    d.text((x, y), label, font=f, fill=(*colour, 240))


def round_button(label, colour, size=256, label_size=0.42):
    n = size * SS
    img = glass(n, n, lambda d: d.ellipse((n * 0.03, n * 0.03, n * 0.97, n * 0.97), fill=255), colour)
    text(img, label, int(n * label_size), tuple(min(255, int(c * 0.15 + 215)) for c in colour))
    return img


def pill(label, colour=WHITE, w=512, h=232):
    W, H = w * SS, h * SS
    img = glass(W, H, lambda d: d.rounded_rectangle((W * 0.015, H * 0.03, W * 0.985, H * 0.97), radius=H * 0.28, fill=255),
                colour, strength=0.8)
    text(img, label, int(H * 0.42), (245, 255, 248))
    return img


def square_arrow(direction, n=256):
    N = n * SS
    img = glass(N, N, lambda d: d.rounded_rectangle((N * 0.02, N * 0.02, N * 0.98, N * 0.98), radius=N * 0.28, fill=255),
                WHITE, strength=0.8)
    d = ImageDraw.Draw(img)
    c, k = N / 2, N * 0.17
    pts = {"up": [(c - k * 1.2, c + k * 0.5), (c, c - k * 0.7), (c + k * 1.2, c + k * 0.5)],
           "down": [(c - k * 1.2, c - k * 0.5), (c, c + k * 0.7), (c + k * 1.2, c - k * 0.5)],
           "left": [(c + k * 0.5, c - k * 1.2), (c - k * 0.7, c), (c + k * 0.5, c + k * 1.2)],
           "right": [(c - k * 0.5, c - k * 1.2), (c + k * 0.7, c), (c - k * 0.5, c + k * 1.2)]}[direction]
    d.line(pts, fill=(245, 255, 248, 235), width=int(N * 0.05), joint="curve")
    return img


def ring(n=384):
    N = n * SS
    img = layer(N, N)
    d = ImageDraw.Draw(img)
    d.ellipse((N * 0.02, N * 0.02, N * 0.98, N * 0.98), fill=(235, 255, 240, 95), outline=(235, 255, 240, 230), width=int(N * 0.012))
    d.ellipse((N * 0.20, N * 0.20, N * 0.80, N * 0.80), fill=(0, 0, 0, 0), outline=(235, 255, 240, 190), width=int(N * 0.010))
    inner = layer(N, N)
    ImageDraw.Draw(inner).ellipse((N * 0.20, N * 0.20, N * 0.80, N * 0.80), fill=(255, 255, 255, 255))
    holes = np.asarray(inner)[..., 3] > 0
    arr = np.asarray(img).copy()
    arr[holes, 3] = 0
    img = Image.fromarray(arr, "RGBA")
    d = ImageDraw.Draw(img)
    c, r, k = N / 2, N * 0.43, N * 0.035
    for dx, dy in ((0, -1), (0, 1), (-1, 0), (1, 0)):
        px, py = c + dx * r, c + dy * r
        if dx == 0:
            pts = [(px - k * 1.4, py + dy * -k * 0.9), (px, py + dy * k * 0.9), (px + k * 1.4, py + dy * -k * 0.9)]
        else:
            pts = [(px + dx * -k * 0.9, py - k * 1.4), (px + dx * k * 0.9, py), (px + dx * -k * 0.9, py + k * 1.4)]
        d.line(pts, fill=(235, 255, 240, 200), width=int(N * 0.014), joint="curve")
    return img


def knob(n=192):
    N = n * SS
    return glass(N, N, lambda d: d.ellipse((N * 0.03, N * 0.03, N * 0.97, N * 0.97), fill=255), (110, 210, 225), strength=1.1)


def main():
    os.makedirs(OUT, exist_ok=True)
    for k, c in COLOURS.items():
        finish(round_button(k.upper(), c), k, 256)
    finish(pill("LT"), "lt", 512)
    finish(pill("RT"), "rt", 512)
    finish(round_button("START", WHITE, label_size=0.22), "start", 192)
    finish(round_button("BACK", WHITE, label_size=0.24), "back", 192)
    finish(round_button("L3", WHITE, label_size=0.36), "l3", 160)
    finish(round_button("R3", WHITE, label_size=0.36), "r3", 160)
    for d in ("up", "down", "left", "right"):
        finish(square_arrow(d), d, 256)
    finish(ring(), "stick_ring", 384)
    finish(knob(), "stick_knob", 192)


def replay_buttons():
    """the replay's two prompts (0.5.6): glass circles with the letter, in the game's own colours (A green, X blue);
    run alone: python tools/glass_art.py replay (does not touch the other art)"""
    for k, c in (("a", (60, 205, 95)), ("x", (60, 135, 245))):
        finish(round_button(k.upper(), c, label_size=0.52), "r_" + k, 256)


if __name__ == "__main__":
    import sys

    if sys.argv[1:] == ["replay"]:
        replay_buttons()
    else:
        main()
