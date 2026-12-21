#!/usr/bin/env python3
# the settings panel's art from the player's mockup (tools/ref/panel_settings.png): set_bg.png is the board with every
# word and control wiped, set_parts.png the controls themselves, which src/common/menu.cpp draws where the mockup has them
import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter
from pathlib import Path

root = Path(__file__).resolve().parent.parent
ref = np.array(Image.open(root / "tools/ref/panel_settings.png").convert("RGBA")).astype(float)
assets = root / "app/src/main/assets/touch"

# wiped boxes (x0, y0, x1, y1): tabs, rows, credit and version, the two buttons with their drips
wipe = [(112, 79, 823, 123), (101, 123, 1229, 432), (106, 553, 450, 602), (856, 553, 1046, 602), (1046, 551, 1230, 628)]
mask = np.zeros(ref.shape[:2], bool)
for x0, y0, x1, y1 in wipe:
    mask[y0:y1, x0:x1] = True

# the chain link is periodic: its period from a clean patch, then the patch repeated under the boxes
clean = (260, 438, 596, 534)
x0, y0, x1, y1 = clean
patch = ref[y0:y1, x0:x1, :3]
high = np.clip(patch - gaussian_filter(patch, (8, 8, 0)), -11, 11)
g = high.mean(2)
def score(d):
    return (g[:, d:] * g[:, :-d]).mean(), (g[d:] * g[:-d]).mean()
px = max(range(8, 60), key=lambda d: score(d)[0])
py = max(range(8, 60), key=lambda d: score(d)[1])
ys, xs = np.nonzero(mask)
sx = x0 + (xs - x0) % (((x1 - x0) // px) * px)
sy = y0 + (ys - y0) % (((y1 - y0) // py) * py)
# the board's slow shading, from the pixels that stay
inner = np.zeros_like(mask)
inner[76:630, 96:1236] = True
keep = (inner & ~mask).astype(float)
keep[(ref[..., :3].mean(2) > 70)] = 0
low = gaussian_filter(ref[..., :3] * keep[..., None], (45, 45, 0)) / np.maximum(gaussian_filter(keep, 45), 1e-6)[..., None]
bg = ref.copy()
bg[ys, xs, :3] = np.clip(low[ys, xs] + high[sy - y0, sx - x0], 0, 255)
bg[ys, xs, 3] = 255
Image.fromarray(bg.astype(np.uint8), "RGBA").save(assets / "set_bg.png", optimize=True)

def cut(x0, y0, x1, y1):
    return ref[y0:y1, x0:x1].copy()

def blank(img, left, right, top=3, bottom=3):
    # the word wiped: the plate's own padding (left of the word) mirrored across it
    strip = img[top:img.shape[0] - bottom, left - 9:left]
    pair = np.concatenate([strip[:, ::-1], strip], 1)
    n = right - left
    img[top:img.shape[0] - bottom, left:right] = np.tile(pair, (1, n // pair.shape[1] + 1, 1))[:, :n]
    return img

def flat(img, left, right, top, bottom, q):
    # a painted tab's word wiped: each line its own paint (the percentile that is not lettering), with a little grain
    rng = np.random.default_rng(1)
    for y in range(top, img.shape[0] - bottom):
        line = np.percentile(img[y, 6:-6], q, axis=0)
        img[y, left:right, :3] = np.clip(line[:3] + rng.normal(0, 3, (right - left, 1)), 0, 255)
        img[y, left:right, 3] = 255
    return img

# name: sprite, in the sheet's order; menu.cpp's kParts has the same boxes
parts = {
    "tab_on": flat(cut(115, 80, 272, 122), 14, 143, 8, 8, 35),
    "tab_off": flat(cut(281, 81, 522, 121), 10, 231, 6, 6, 70),
    "left": cut(857, 126, 897, 165),
    "right": cut(1186, 126, 1226, 165),
    "bar": cut(300, 258, 560, 295),
    "accept": blank(cut(858, 555, 1033, 600), 33, 138, 5, 5),
    "defaults": blank(cut(1049, 555, 1226, 628), 22, 153, 5, 33),
    "chip": blank(cut(330, 556, 447, 600), 12, 104, 4, 4),
}
sheet = Image.new("RGBA", (512, 512))
x = y = 2
line = 0
for name, p in parts.items():
    h, w = p.shape[:2]
    if x + w + 2 > 512:
        x, y, line = 2, y + line + 4, 0
    sheet.paste(Image.fromarray(p.astype(np.uint8), "RGBA"), (x, y))
    print(f'{name}: {{{x}, {y}, {w}, {h}}}')
    x, line = x + w + 4, max(line, h)
sheet.save(assets / "set_parts.png", optimize=True)
print("period", px, py)
