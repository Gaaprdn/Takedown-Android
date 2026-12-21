# Cuts MODERN's menu dpad (dp_up, dp_down, dp_left, dp_right, dp_center) from the player's picture
# (tools/ref/dpad_graffiti.png, 1024x1024 with clear background), each piece whole and at its own size: no square crop,
# no slivers of its neighbours. Prints the pieces' places (centre and size, in the picture's pixels, from the disc's
# centre) for kDpadPieces in native/touch.cpp, which draws them back exactly where the picture has them.
import sys
import numpy as np
from PIL import Image
from scipy import ndimage

src = sys.argv[1] if len(sys.argv) > 1 else "tools/ref/dpad_graffiti.png"
out = sys.argv[2] if len(sys.argv) > 2 else "app/src/main/assets/touch"
a = np.asarray(Image.open(src).convert("RGBA"))
lab, n = ndimage.label(a[..., 3] > 16)
sizes = ndimage.sum(np.ones(lab.shape), lab, range(1, n + 1))
pieces = [int(i) + 1 for i in np.argsort(-sizes)[:5]]
boxes = {}
for p in pieces:
    ys, xs = np.where(lab == p)
    boxes[p] = (xs.min(), xs.max(), ys.min(), ys.max())
# the disc is the biggest; the pads by where they lie from it
disc = pieces[0]
x0, x1, y0, y1 = boxes[disc]
cx, cy = (x0 + x1 + 1) / 2, (y0 + y1 + 1) / 2
names = {disc: "dp_center"}
for p in pieces[1:]:
    bx0, bx1, by0, by1 = boxes[p]
    dx, dy = (bx0 + bx1 + 1) / 2 - cx, (by0 + by1 + 1) / 2 - cy
    names[p] = ("dp_left" if dx < 0 else "dp_right") if abs(dx) > abs(dy) else ("dp_up" if dy < 0 else "dp_down")
# each piece keeps its soft edge: its own pixels and the faint ones around it, never another piece's
others = lab > 0
margin = 3
for p in pieces:
    near = ndimage.binary_dilation(lab == p, iterations=margin) & ~(others & (lab != p))
    bx0, bx1, by0, by1 = boxes[p]
    bx0, by0 = max(bx0 - margin, 0), max(by0 - margin, 0)
    bx1, by1 = min(bx1 + margin, a.shape[1] - 1), min(by1 + margin, a.shape[0] - 1)
    piece = a[by0:by1 + 1, bx0:bx1 + 1].copy()
    piece[..., 3] = np.where(near[by0:by1 + 1, bx0:bx1 + 1], piece[..., 3], 0)
    Image.fromarray(piece).save(f"{out}/{names[p]}.png", optimize=True)
    w, h = bx1 - bx0 + 1, by1 - by0 + 1
    print(f'{{"{names[p]}", {(bx0 + w / 2) - cx:.1f}f, {(by0 + h / 2) - cy:.1f}f, {w / 2:.1f}f, {h / 2:.1f}f}},')
