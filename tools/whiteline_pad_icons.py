# 2026-12-18 (permintaan pengguna): tombol bulat START (ikon menu Xbox, tiga garis) dan SELECT (ikon view Xbox, dua kotak
# bertumpuk) bergaya WHITE LINE, 114 px seperti wl_start / wl_gear. START di dalam match tetap bola pause (wl_start).
# Hasil: app/src/main/assets/touch/wl_start_x.png, wl_select.png
# usage: python tools/whiteline_pad_icons.py
import os
from PIL import Image, ImageDraw

OUT = os.path.join(os.path.dirname(__file__), "..", "app", "src", "main", "assets", "touch")
WHITE = (255, 255, 255, 255)
S = 4
N = 114


def sphere(name, glyph):
    im = Image.new("RGBA", (N * S, N * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    cx = cy = N * S / 2
    r = N * S / 2 - 3 * S
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(8, 8, 8, 150))  # the double white outline, as whiteline_art.disc
    for k, w in ((1.0, 3), (0.9, 2)):
        rr = r * k
        d.ellipse((cx - rr, cy - rr, cx + rr, cy + rr), outline=WHITE, width=int(w * S))
    if glyph == "menu":  # three bars
        for dy in (-15, 0, 15):
            d.rounded_rectangle((cx - 20 * S, cy + (dy - 3.5) * S, cx + 20 * S, cy + (dy + 3.5) * S), radius=3 * S, fill=WHITE)
    else:  # view: two squares, the back one up and to the left, the front one down and to the right
        d.rounded_rectangle((cx - 21 * S, cy - 21 * S, cx + 7 * S, cy + 7 * S), radius=4 * S, outline=WHITE, width=int(4 * S))
        d.rounded_rectangle((cx - 7 * S, cy - 7 * S, cx + 21 * S, cy + 21 * S), radius=4 * S, fill=(8, 8, 8, 235), outline=WHITE, width=int(4 * S))
    im.resize((N, N), Image.LANCZOS).save(os.path.join(OUT, name + ".png"), optimize=True)


sphere("wl_start_x", "menu")
sphere("wl_select", "view")
