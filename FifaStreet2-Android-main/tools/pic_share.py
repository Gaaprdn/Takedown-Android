#!/usr/bin/env python3
"""Rumus area ketuk: koordinat piksel di tangkapan layar -> PERSENTASE GAMBAR GAME (0.6.13).

Kenapa: game digambar utuh lalu diregangkan ke bentuk INTERFACE WIDTH dan diberi pita hitam di layar (native/vulkan.cpp).
Posisi sebagai persentase gambar (bukan layar) sama di HP mana pun dan di bentuk mana pun. Di kode: Picture() dan InPicture()
di native/touch.cpp memakai rumus yang sama.

RUMUS (layar W x H, bentuk gambar A = lebar/tinggi; FULL SCREEN: A = W/H):
    vw = min(W, H * A)     vh = vw / A
    px = (W - vw) / 2      py = (H - vh) / 2          <- sudut kiri atas gambar
    bagi_x = (x - px) / vw       bagi_y = (y - py) / vh          <- piksel -> persentase gambar
    x = px + bagi_x * vw         y = py + bagi_y * vh            <- persentase -> piksel (untuk memeriksa)

PEMAKAIAN
  python tools/pic_share.py shot.png                              deteksi pita hitam, cetak persegi gambar
  python tools/pic_share.py shot.png back:90,980,330,1050 select:2050,980,2300,1050
        tiap kotak NAMA:x0,y0,x1,y1 (piksel tangkapan layar, kiri-atas ke kanan-bawah); keluaran: persentase gambar dan
        baris C++ siap tempel ({x0, y0, x1, y1} sebagai bagian 0..1)
  --aspect 1.7778|full     paksa bentuk gambar (bawaan: deteksi dari pita hitam; "full" = seluruh layar)
  --pic X,Y,W,H            persegi gambar dalam piksel, bila deteksi otomatis meleset
  --to-screen W H [A]      ubah persentase (dari kotak yang diberikan) kembali ke piksel pada layar W x H, untuk diperiksa
Butuh: pip install pillow numpy
"""
import argparse
import sys


def picture_rect(w, h, aspect):
    """persegi gambar game di layar w x h: di tengah, selebar aspect (rumus renderer)"""
    vw = min(w, h * aspect)
    vh = vw / aspect
    return (w - vw) / 2, (h - vh) / 2, vw, vh


def detect_rect(path):
    """persegi gambar dari pita hitam: baris/kolom yang bukan hitam. Bila tidak ada pita, seluruh layar."""
    from PIL import Image
    import numpy as np
    im = np.asarray(Image.open(path).convert("L")).astype("float32")
    h, w = im.shape
    cols = np.where(im.max(axis=0) > 12)[0]
    rows = np.where(im.max(axis=1) > 12)[0]
    if len(cols) == 0 or len(rows) == 0:
        return 0.0, 0.0, float(w), float(h), w, h
    x0, x1, y0, y1 = cols[0], cols[-1] + 1, rows[0], rows[-1] + 1
    # pita tipis (< 0,5% sisi) dianggap tidak ada: tepi gambar yang gelap bukan pita
    if x0 < 0.005 * w: x0 = 0
    if w - x1 < 0.005 * w: x1 = w
    if y0 < 0.005 * h: y0 = 0
    if h - y1 < 0.005 * h: y1 = h
    return float(x0), float(y0), float(x1 - x0), float(y1 - y0), w, h


def main():
    ap = argparse.ArgumentParser(add_help=False)
    ap.add_argument("image")
    ap.add_argument("boxes", nargs="*")
    ap.add_argument("--aspect")
    ap.add_argument("--pic")
    ap.add_argument("--to-screen", nargs="+")
    ap.add_argument("-h", "--help", action="store_true")
    a = ap.parse_intermixed_args()
    if a.help:
        print(__doc__)
        return
    from PIL import Image
    w, h = Image.open(a.image).size
    if a.pic:
        px, py, pw, ph = (float(v) for v in a.pic.split(","))
    elif a.aspect:
        asp = w / h if a.aspect == "full" else float(a.aspect)
        px, py, pw, ph = picture_rect(w, h, asp)
    else:
        px, py, pw, ph, w, h = detect_rect(a.image)
    print(f"layar {w}x{h}; gambar game: x={px:.1f} y={py:.1f} lebar={pw:.1f} tinggi={ph:.1f}; bentuk {pw/ph:.4f} "
          f"({'seluruh layar' if abs(pw - w) < 1 and abs(ph - h) < 1 else 'ada pita hitam'})")
    shares = []
    for spec in a.boxes:
        try:
            name, rest = spec.split(":", 1)
            x0, y0, x1, y1 = (float(v) for v in rest.split(","))
        except ValueError:
            sys.exit(f"kotak salah: {spec!r}; format NAMA:x0,y0,x1,y1")
        s = ((x0 - px) / pw, (y0 - py) / ph, (x1 - px) / pw, (y1 - py) / ph)
        shares.append((name, s))
        warn = "  <-- di luar gambar!" if min(s) < -0.01 or max(s) > 1.01 else ""
        print(f"{name:>10}: x {s[0]:.3f}..{s[2]:.3f}  y {s[1]:.3f}..{s[3]:.3f}  (tengah {(s[0]+s[2])/2:.3f}, {(s[1]+s[3])/2:.3f}){warn}")
    if shares:
        print("\n// C++ (bagian gambar game 0..1: x0, y0, x1, y1)")
        for name, s in shares:
            print(f'    {{"{name}", {s[0]:.3f}f, {s[1]:.3f}f, {s[2]:.3f}f, {s[3]:.3f}f}},')
    if a.to_screen:
        sw, sh = int(a.to_screen[0]), int(a.to_screen[1])
        sa = float(a.to_screen[2]) if len(a.to_screen) > 2 else sw / sh
        qx, qy, qw, qh = picture_rect(sw, sh, sa)
        print(f"\nPada layar {sw}x{sh}, bentuk {sa:.4f}: gambar x={qx:.1f} y={qy:.1f} {qw:.1f}x{qh:.1f}")
        for name, s in shares:
            print(f"{name:>10}: piksel x {qx+s[0]*qw:.0f}..{qx+s[2]*qw:.0f}  y {qy+s[1]*qh:.0f}..{qy+s[3]*qh:.0f}")


if __name__ == "__main__":
    main()
