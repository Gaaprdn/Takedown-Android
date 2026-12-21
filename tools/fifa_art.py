#!/usr/bin/env python3
"""Tombol sentuh pertandingan dari skin FIFA pengguna (tools/ref/fifa_skin_*.jpg, 1344x756). Jalankan dari root repo.
Serang: B Shooting, A Passing, X Crossing, Y Show Off. Bertahan: B Intercept, A Switch, X Tackle, Y Show Off.
Turbo (t_*.png), cincin stik tidak dibuat ulang di sini: gambar lama tetap dipakai."""
import numpy as np
from PIL import Image
D = 'app/src/main/assets/touch/'
atk = Image.open('tools/ref/fifa_skin_attack.jpg').convert('RGB')
dfn = Image.open('tools/ref/fifa_skin_defend.jpg').convert('RGB')

def cut(img, cx, cy, half, r, badge):
    a = np.asarray(img.crop((cx - half, cy - half, cx + half, cy + half))).astype(float)
    y, x = np.mgrid[0:2 * half, 0:2 * half] + 0.5
    inside = np.clip(r - np.hypot(x - half, y - half), 0, 1)
    lum = a.max(axis=2)
    fg = np.clip((lum - 120) / 90, 0, 1) * inside      # garis putih dan ikon; garis lapangan (lebih redup) terbuang
    alpha = fg + 0.55 * inside * (1 - fg)               # isi gelap tembus pandang
    rgb = 255 * (fg / np.maximum(alpha, 1e-6))[..., None]
    bx, by = badge[0] - cx + half, badge[1] - cy + half
    m = np.clip(43 - np.hypot(x - bx, y - by), 0, 1)    # lencana huruf berwarna disalin utuh
    rgb = rgb * (1 - m[..., None]) + a * m[..., None]
    alpha = np.maximum(alpha, m)
    out = np.dstack([rgb, alpha * 255]).clip(0, 255).astype(np.uint8)
    return Image.fromarray(out, 'RGBA').resize((256, 256), Image.LANCZOS)

H = 160
# (pusat lingkaran, pusat lencana) di gambar 1344x756
P = {'b': ((672, 205), (783, 322)), 'a': ((1073, 205), (1184, 322)),
     'y': ((672, 553), (783, 671)), 'x': ((1073, 553), (1184, 671))}
for prefix, wl, img in (('m', 'wl', atk), ('d', 'wld', dfn)):
    for key, ((cx, cy), badge) in P.items():
        im = cut(img, cx, cy, H, 151, badge)
        for p in (prefix, wl): im.save(D + f'{p}_{key}.png')
