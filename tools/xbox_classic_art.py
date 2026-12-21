#!/usr/bin/env python3
"""Skin XBOX CLASSIC: memotong tools/ref/xbox_classic_set.jpg (garis putih di latar hitam) menjadi PNG transparan per tombol.

Keluaran (app/src/main/assets/touch/, semuanya putih + alfa, ukuran yang dipakai native/touch.cpp):
  xc_a xc_b xc_x xc_y xc_white xc_black   256x256 (bulat)
  xc_back xc_start                         256x167 (pil; kotak 81x51 di gambar asli)
  xc_lt xc_rt                              192x279 (pedal tegak; kotak 89x132)
  xc_logo                                  512x512 (logo Xbox; dipakai tombol pengaturan)
  xc_dpad                                  512x512 (D-pad utuh, satu gambar)
  xc_ls_ring xc_ls_knob xc_rs_ring xc_rs_knob   cincin luar dan bola dalam tiap stik (bola ikut jempol)
Jalankan dari root repo:  python3 tools/xbox_classic_art.py
"""
import os
import numpy as np
from PIL import Image
from scipy import ndimage

SRC = "tools/ref/xbox_classic_set.jpg"
OUT = "app/src/main/assets/touch"

# jendela (x0, y0, x1, y1) di sekitar tiap tombol, tanpa teks keterangan di bawahnya
WIN = {
    "y": (235, 165, 352, 275), "x": (155, 245, 270, 360), "b": (320, 245, 435, 360), "a": (235, 332, 352, 440),
    "white": (540, 175, 630, 265), "black": (714, 175, 805, 265),
    "back": (535, 348, 637, 408), "start": (708, 348, 810, 408),
    "logo": (925, 165, 1190, 460), "dpad": (212, 498, 376, 660),
    "lstick": (472, 493, 646, 660), "rstick": (690, 493, 862, 660),
    "lt": (915, 505, 1030, 655), "rt": (1075, 505, 1195, 655),
}
KNOB = 0.56  # bola dalam: jari-jari dibanding cincin luar (garis tebal dalam stik ada di sekitar 0.5)

src = np.array(Image.open(SRC).convert("L")).astype(float)


def box(k):
    x0, y0, x1, y1 = WIN[k]
    lab, _ = ndimage.label(src[y0:y1, x0:x1] > 70, structure=np.ones((3, 3)))
    best = max(ndimage.find_objects(lab), key=lambda s: (s[0].stop - s[0].start) * (s[1].stop - s[1].start))
    return x0 + best[1].start, y0 + best[0].start, x0 + best[1].stop, y0 + best[0].stop


def smooth(x, lo, hi):
    t = np.clip((x - lo) / (hi - lo), 0, 1)
    return t * t * (3 - 2 * t)


def cut(k, width):
    x0, y0, x1, y1 = box(k)
    m = 2
    crop = Image.fromarray(src[y0 - m:y1 + m, x0 - m:x1 + m].astype(np.uint8))
    h = int(round(crop.size[1] * width / crop.size[0]))
    big = np.array(crop.resize((width, h), Image.LANCZOS)).astype(float)
    return smooth(big, 70, 160)


def pad(al, w, h):
    can = np.zeros((h, w))
    oy, ox = (h - al.shape[0]) // 2, (w - al.shape[1]) // 2
    can[oy:oy + al.shape[0], ox:ox + al.shape[1]] = al
    return can


def save(al, name):
    rgba = np.zeros(al.shape + (4,), np.uint8)
    rgba[..., :3] = 255
    rgba[..., 3] = (np.clip(al, 0, 1) * 255).astype(np.uint8)
    Image.fromarray(rgba, "RGBA").save(os.path.join(OUT, name + ".png"))
    print(name, rgba.shape[1], "x", rgba.shape[0])


for k in ("a", "b", "x", "y", "white", "black"):
    save(pad(cut(k, 248), 256, 256), "xc_" + k)
for k in ("back", "start"):
    a = cut(k, 252)
    save(pad(a, a.shape[1] + 4, a.shape[0] + 4), "xc_" + k)
for k in ("lt", "rt"):
    a = cut(k, 188)
    save(pad(a, a.shape[1] + 4, a.shape[0] + 4), "xc_" + k)
save(pad(cut("logo", 508), 512, 512), "xc_logo")
save(pad(cut("dpad", 508), 512, 512), "xc_dpad")
for k, n in (("lstick", "ls"), ("rstick", "rs")):
    a = pad(cut(k, 252), 256, 256)
    yy, xx = np.mgrid[0:256, 0:256]
    r = np.hypot(xx - 127.5, yy - 127.5) / 127.5
    # cincin: all di luar bola, bola: bagian dalam saja, dipotong persegi sehingga pusatnya = pusat gambar
    save(np.where(r > KNOB, a, 0), "xc_%s_ring" % n)
    s = int(round(256 * KNOB))
    c0 = (256 - s) // 2
    save(np.where(r <= KNOB, a, 0)[c0:c0 + s, c0:c0 + s], "xc_%s_knob" % n)
