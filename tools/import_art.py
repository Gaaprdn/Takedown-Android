"""Membuat aset layar impor dari tools/ref/import_mockup.jpg:
  app/src/main/assets/street/bg_import.jpg   gambar contoh tanpa isi bar, ukuran GB, dan persen
  app/src/main/assets/street/import_fill.png isi bar kuning (dengan tetesan) dari gambar contoh, latar transparan
Pakai: python3 tools/import_art.py   (butuh opencv-python dan numpy)"""
import cv2, numpy as np
im = cv2.imread('tools/ref/import_mockup.jpg')
out = im.copy()

def tiled(x0, x1, y0, y1, dx0, dx1):
    """isi [x0,x1) dengan kolom [dx0,dx1) pada baris yang sama, dipantul bolak-balik agar tanpa sambungan"""
    n = dx1 - dx0
    cols = [dx0 + (i % n if (i // n) % 2 == 0 else n - 1 - i % n) for i in range(x1 - x0)]
    out[y0:y1, x0:x1] = im[y0:y1, cols]

def feather(x0, x1, y0, y1, src, f=4):
    m = np.zeros(im.shape[:2], np.float32)
    m[y0:y1, x0:x1] = 1
    m = cv2.GaussianBlur(m, (0, 0), f / 2)[..., None]
    return (src * m + im * (1 - m)).astype(np.uint8)

# jalur bar: ujung kiri = cermin ujung kanan, sisanya dari bagian jalur yang masih kosong
tiled(330, 748, 264, 330, 780, 1000)
out[264:330, 296:330] = im[264:330, 1243:1277][:, ::-1]
clean = feather(299, 748, 265, 329, out)
# tetesan, ukuran GB, persen: disalin dari bagian pita hitam yang polos
for x0, x1, y0, y1, dx in ((678, 720, 322, 374, 75), (298, 530, 336, 378, 455), (1196, 1268, 336, 378, -110)):
    m = np.zeros(im.shape[:2], np.float32)
    m[y0:y1, x0:x1] = 1
    m = cv2.GaussianBlur(m, (0, 0), 2)[..., None]
    donor = np.roll(clean, -dx, axis=1)
    clean = (donor * m + clean * (1 - m)).astype(np.uint8)
cv2.imwrite('app/src/main/assets/street/bg_import.jpg', clean, [cv2.IMWRITE_JPEG_QUALITY, 95])

# isi bar = selisih gambar asli dengan gambar bersih
X0, X1, Y0, Y1 = 308, 745, 266, 374
a, b = im[Y0:Y1, X0:X1].astype(np.float32), clean[Y0:Y1, X0:X1].astype(np.float32)
warm = (a[..., 2] - a[..., 0]) - (b[..., 2] - b[..., 0])  # merah dikurangi biru: hanya cat kuning
alpha = np.clip((warm - 8) / 40, 0, 1)
alpha[336 - Y0:, :678 - X0] = 0  # teks ukuran bukan bagian isi bar
alpha[336 - Y0:, 720 - X0:] = 0
alpha[282 - Y0:315 - Y0, 315 - X0:680 - X0] = 1  # badan bar utuh
cv2.imwrite('app/src/main/assets/street/import_fill.png', np.dstack([a, alpha * 255]).astype(np.uint8))
