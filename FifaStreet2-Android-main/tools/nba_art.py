#!/usr/bin/env python3
"""Turbo (t_*.png) dan cincin stik dari skin lama (tools/ref/nba_skin_attack.jpg, 1344x756). Jalankan dari root repo."""
import numpy as np
from PIL import Image
D = 'app/src/main/assets/touch/'
atk = Image.open('tools/ref/nba_skin_attack.jpg').convert('RGB')
dfn = Image.open('tools/ref/nba_skin_defend.jpg').convert('RGB')

def cut(img, cx, cy, half, r, badge=None, tint=None):
    a = np.asarray(img.crop((cx - half, cy - half, cx + half, cy + half))).astype(float)
    y, x = np.mgrid[0:2 * half, 0:2 * half] + 0.5
    inside = np.clip(r - np.hypot(x - half, y - half), 0, 1)
    lum = a.max(axis=2)
    fg = np.clip((lum - 120) / 90, 0, 1) * inside         # garis putih; garis lapangan (lebih redup) terbuang
    base = 0.55 * inside                                   # isi gelap tembus pandang
    alpha = fg + base * (1 - fg)
    color = np.array(tint if tint else (255, 255, 255), float)
    rgb = color * (fg / np.maximum(alpha, 1e-6))[..., None]
    if badge:  # lencana huruf disalin utuh
        bx, by = badge[0] - cx + half, badge[1] - cy + half
        m = np.clip(43 - np.hypot(x - bx, y - by), 0, 1)
        rgb = rgb * (1 - m[..., None]) + a * m[..., None]
        alpha = np.maximum(alpha, m)
    out = np.dstack([rgb, alpha * 255]).clip(0, 255).astype(np.uint8)
    return Image.fromarray(out, 'RGBA').resize((256, 256), Image.LANCZOS)

# 0.1.43: tombol A B X Y kini dibuat oleh tools/fifa_art.py (skin FIFA); skrip ini hanya turbo dan cincin stik.
# tiga turbo: hijau LT, kuning LT+RT, merah LT+RT+L3
for name, tint in (('green', (60, 235, 90)), ('yellow', (255, 214, 40)), ('red', (255, 60, 55))):
    cut(atk, 672, 553, 152, 151, tint=tint).save(D + f't_{name}.png')
ring = cut(atk, 276, 378, 175, 174)
for n in ('m_stick_ring', 'wl_stick_ring', 'm_rs_ring', 'd_rs_ring', 'wl_rs_ring', 'wld_rs_ring'):
    ring.save(D + n + '.png')
