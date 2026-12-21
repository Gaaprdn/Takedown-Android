#!/usr/bin/env python3
# h_select_bar.png 0.2.5: "A Select" tanpa kertas bar, untuk slot kosong di dalam bar game (tepi dilembutkan).
# Diambil dari h_select.png (360x100): kotak x 40..320, y 18..88 (280x70). Tulisan mulai di x=20 dalam gambar ini.
import numpy as np
from PIL import Image
src = np.array(Image.open('app/src/main/assets/touch/h_select.png').convert('RGBA')).astype(float)
c = src[18:88, 40:320].copy()
h, w = c.shape[:2]
f = 10.0
ramp_x = np.minimum(np.arange(w) + 1, w - np.arange(w)) / f
ramp_y = np.minimum(np.arange(h) + 1, h - np.arange(h)) / f
mask = np.clip(np.minimum(ramp_x[None, :], ramp_y[:, None]), 0, 1)
c[:, :, 3] = c[:, :, 3] * mask
Image.fromarray(c.astype(np.uint8), 'RGBA').save('app/src/main/assets/touch/h_select_bar.png')
print(w, h)
