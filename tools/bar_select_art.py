#!/usr/bin/env python3
# h_select.png 0.2.4: ujung kanan bar (kertas asli, setinggi bar) + "A Select". Ditempel mulai x=1880 pada gambar 2400x1080.
# Pakai: bar_select_art.py <screenshot Game Modes> <h_select lama 246x60>
import sys
import numpy as np
from PIL import Image
shot = np.array(Image.open(sys.argv[1]).convert('RGB')).astype(float)
old = np.array(Image.open(sys.argv[2]).convert('RGB')).astype(float)
art = np.concatenate([shot[926:1026, 1660:1940], shot[926:1026, 1910:1990]], axis=1)  # 360x100
lum = art @ [0.299, 0.587, 0.114]
alpha = np.clip((lum - 90) / 70, 0, 1)
alpha[14:86, :325] = 1
alpha *= np.clip(np.arange(360) / 40, 0, 1)[None, :]
paper = np.median(old[:, :8].reshape(-1, 3), axis=0)
ink = np.clip(old / paper, 0, 1)
ink[ink.min(axis=2) > 0.85] = 1
art[23:83, 60:306] *= ink
Image.fromarray(np.dstack([art, alpha * 255]).astype(np.uint8), 'RGBA').save('app/src/main/assets/touch/h_select.png')
