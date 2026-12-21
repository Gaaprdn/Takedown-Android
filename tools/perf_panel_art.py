#!/usr/bin/env python3
"""Overlay FPS (0.2.10): dua gambar referensi pengguna -> aset + font bawaan library.

Jalankan dari root repo:  python3 tools/perf_panel_art.py
Sumber: tools/ref/perf_simple.jpg (versi SIMPLE) dan tools/ref/perf_street.jpg (versi STREET 2), 1344x756.
Hasil (app/src/main/assets/touch/):
  perf_st_plate.png   pelat logam STREET 2 (label FPS/RES/SUHU/GPU/CPU dan sekat ikut gambar; angka dihapus)
  perf_st_name.png    judul grafiti "Google Pixel 7" (dipakai bila nama HP persis itu)
  perf_st_brand.png   sekat + "Prdn." grafiti
  perf_sm_brand.png   "Prdn." putih (SIMPLE)
Hasil lain: native/perf_fonts.h (Inter Bold, Inter ExtraBold, Inter Medium, Poppins Medium, Comic Relief Bold, subset ASCII + derajat, dari tools/fonts/).
Angka, label SIMPLE, nama HP dan panel kaca SIMPLE digambar kode (src/common/menu.cpp)."""
import os
import numpy as np, cv2
from PIL import Image

OUT = "app/src/main/assets/touch/"
simple = np.array(Image.open("tools/ref/perf_simple.jpg").convert("RGB"))
street = np.array(Image.open("tools/ref/perf_street.jpg").convert("RGB"))


def save_rgba(rgb, alpha, box, path):
    x0, y0, x1, y1 = box
    out = np.dstack([rgb[y0:y1, x0:x1], alpha[y0:y1, x0:x1]]).astype(np.uint8)
    Image.fromarray(out, "RGBA").save(OUT + path)


# ---- STREET 2: pelat logam, angka dihapus ------------------------------------------------------------------------
PLATE = (200, 304, 1144, 448)  # x0 y0 x1 y1 di gambar referensi
VALUE_BOXES = ((236, 366, 322, 424), (424, 366, 548, 424), (610, 366, 727, 424), (796, 366, 898, 424), (981, 366, 1090, 424))
hsv = cv2.cvtColor(street, cv2.COLOR_RGB2HSV)
mask = np.zeros(street.shape[:2], np.uint8)
for x0, y0, x1, y1 in VALUE_BOXES:
    h = hsv[y0:y1, x0:x1]
    m = (((h[..., 1] > 55) & (h[..., 2] > 70)) | (h[..., 2] > 150)).astype(np.uint8) * 255
    mask[y0:y1, x0:x1] = m
mask = cv2.dilate(mask, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (13, 13)))
clean = cv2.inpaint(street, mask, 6, cv2.INPAINT_TELEA).astype(np.float32)
# inpaint meninggalkan noda berwarna (sisa cahaya angka): di daerah itu warna dibuat netral seperti logam sekitarnya,
# lalu dinaikkan ke terang rata-rata logam di luar angka
wide = cv2.GaussianBlur(cv2.dilate(mask, np.ones((9, 9), np.uint8)).astype(np.float32) / 255, (0, 0), 3.0)[..., None]
grey = clean.mean(axis=2, keepdims=True).repeat(3, axis=2)
ring = (cv2.dilate(mask, np.ones((41, 41), np.uint8)) > 0) & (mask == 0) & (street.max(axis=2) < 110)
metal = np.median(street[ring].reshape(-1, 3), axis=0).mean()
lift = np.clip(metal - grey.mean(axis=2, keepdims=True), 0, 40) * 0.8
clean = clean * (1 - wide) + (grey + lift) * wide
# inpaint menghaluskan: butiran logam ditambahkan lagi di daerah yang dihapus
rng = np.random.default_rng(7)
grain = cv2.GaussianBlur(rng.normal(0, 6, mask.shape).astype(np.float32), (0, 0), 0.8)[..., None]
soft = cv2.GaussianBlur((mask > 0).astype(np.float32), (0, 0), 2.0)[..., None]
clean = np.clip(clean + grain * soft, 0, 255).astype(np.uint8)
# sudut pelat membulat: di luar bentuk pelat tembus pandang
alpha = np.zeros(street.shape[:2], np.uint8)
cv2.rectangle(alpha, (PLATE[0] + 1, PLATE[1] + 1), (PLATE[2] - 2, PLATE[3] - 2), 255, -1)
rr = 16
alpha = cv2.GaussianBlur(alpha, (0, 0), 0.8)
for cx, cy, sx, sy in ((PLATE[0] + 1, PLATE[1] + 1, -1, -1), (PLATE[2] - 2, PLATE[1] + 1, 1, -1), (PLATE[0] + 1, PLATE[3] - 2, -1, 1), (PLATE[2] - 2, PLATE[3] - 2, 1, 1)):
    ox, oy = cx - sx * rr, cy - sy * rr
    yy, xx = np.mgrid[min(cy, cy - sy * rr):max(cy, cy - sy * rr) + 1, min(cx, cx - sx * rr):max(cx, cx - sx * rr) + 1]
    outside = (((xx - ox) * sx > 0) | False) & (((yy - oy) * sy) > 0) & (np.hypot(xx - ox, yy - oy) > rr)
    alpha[yy[outside], xx[outside]] = 0
save_rgba(clean, alpha, PLATE, "perf_st_plate.png")


# ---- STREET 2: judul grafiti. Hitam tepi huruf dipertahankan (alpha dari area terang yang dilebarkan) ---------------
def sticker(rgb, box, path, thr=45, grow=5):
    x0, y0, x1, y1 = box
    fg = (rgb.max(axis=2) > thr).astype(np.uint8) * 255
    fg[:y0] = 0; fg[y1:] = 0; fg[:, :x0] = 0; fg[:, x1:] = 0
    a = cv2.dilate(fg, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (grow, grow)))
    a = cv2.GaussianBlur(a, (0, 0), 1.2)
    save_rgba(rgb, a, (x0 - 8, y0 - 8, x1 + 8, y1 + 8), path)


sticker(street, (462, 204, 712, 300), "perf_st_name.png")
sticker(street, (713, 204, 884, 300), "perf_st_brand.png")

# ---- SIMPLE: "Prdn." putih (alpha dari kecerahan, warna asli) -----------------------------------------
def glow_free(rgb, box, path, lo=28, hi=190, keep_colour=True, circle=None):
    x0, y0, x1, y1 = box
    mx = rgb.max(axis=2).astype(np.float32)
    a = np.clip((mx - lo) / (hi - lo), 0, 1)
    a[:y0] = 0; a[y1:] = 0; a[:, :x0] = 0; a[:, x1:] = 0
    if circle:  # garis kisi latar di sudut kotak ikut terpotong
        cx, cy, r = circle
        yy, xx = np.mgrid[:a.shape[0], :a.shape[1]]
        a[np.hypot(xx - cx, yy - cy) > r] = 0
    if keep_colour:
        col = np.clip(rgb.astype(np.float32) / np.maximum(a[..., None], 0.2), 0, 255)  # buka perkalian dengan latar gelap
    else:
        col = np.full(rgb.shape, 255, np.float32)
    save_rgba(col.astype(np.uint8), (a * 255).astype(np.uint8), (x0 - 4, y0 - 4, x1 + 4, y1 + 4), path)


glow_free(simple, (799, 246, 921, 302), "perf_sm_brand.png", lo=70, hi=215, keep_colour=False)


# ---- font bawaan library (tidak dicari lewat path APK) ----------------------------------------------------------
def c_array(name, path):
    data = open(path, "rb").read()
    rows = ",\n".join("    " + ",".join(f"0x{b:02x}" for b in data[i:i + 24]) for i in range(0, len(data), 24))
    return f"static const unsigned char k{name}Data[] = {{\n{rows},\n}};\nstatic const size_t k{name}Size = sizeof(k{name}Data);\n"


with open("native/perf_fonts.h", "w") as f:
    f.write("// Dibuat oleh tools/perf_panel_art.py dari tools/fonts/*.ttf (subset: ASCII dan derajat). Inter (OFL) untuk angka dan label,\n"
            "// Poppins (OFL) untuk nama HP: padanan terdekat font gambar referensi overlay FPS.\n#pragma once\n#include <cstddef>\n\n")
    for n, p in (("PerfInterBold", "Inter-Bold"), ("PerfInterExtraBold", "Inter-ExtraBold"), ("PerfInterMedium", "Inter-Medium"), ("PerfPoppinsMedium", "Poppins-Medium"), ("PerfComicBold", "ComicRelief-Bold")):
        f.write(c_array(n, f"tools/fonts/{p}.ttf") + "\n")
print("selesai")
