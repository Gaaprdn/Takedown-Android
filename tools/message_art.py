"""Membuat app/src/main/assets/street/bg_message.jpg dari bg_street.jpg: halaman buku catatan yang sama, tetapi tanpa pelat
hitam jalur (dan tab salinnya) serta tanpa tombol gelap; tombol kuning dipindah ke tengah. Dipakai StreetDialog mode pesan
(Impor gagal, Game berhasil diimpor, dan sebagainya); kata-katanya digambar di StreetDialog.java.
Pakai: python3 tools/message_art.py   (butuh opencv-python dan numpy)"""
import cv2, numpy as np
src = cv2.imread('app/src/main/assets/street/bg_street.jpg')
H, W = src.shape[:2]
out = src.copy()

# garis kertas: satu sel (22 baris) dari bagian kertas yang bersih dipakai berulang, selaras dengan garis aslinya
L = [166, 188, 211, 233, 256, 278, 300, 322, 345, 367, 389, 411, 434, 456, 478, 501, 523, 545, 567]
DONOR = (434, 456)
X0, X1 = 392, 1108
donor = src[DONOR[0]:DONOR[1], X0:X1].copy()
dh = donor.shape[0]
# the right edge of the page curls: its columns are paper again, copied from the clean column beside them
donor[:, 1070 - X0:] = donor[:, 1069 - X0:1070 - X0]

def fill(y0, y1, keep=None):
    """isi baris y0..y1 (sel garis penuh) dengan kertas bersih"""
    for i in range(len(L) - 1):
        a, b = L[i], L[i + 1]
        if b <= y0 or a >= y1:
            continue
        for y in range(a, b):
            if y0 <= y < y1:
                row = donor[min(y - a, dh - 1)]
                if keep:
                    k0, k1 = keep
                    saved = out[y, k0:k1].copy()
                    out[y, X0:X1] = row
                    out[y, k0:k1] = saved
                else:
                    out[y, X0:X1] = row

# 0) bekas tulisan samar di bawah judul (baris 256 sampai 300); tetesan cat judul (kolom 985 sampai 1015) tetap
fill(256, 300, keep=(985, 1015))
# 1) pelat hitam jalur + cipratan + tetesan (baris 300 sampai 456)
fill(300, 456)
# 2) tombol kuning dan gelap lama (baris 478 sampai 556): kertas bersih; tetesan di tepi bawah halaman dibiarkan hilang dengan isian 556..566
fill(478, 556)

# 3) tombol kuning ke tengah: salin kotaknya dengan topeng tepi lembut
bx0, bx1, by0, by1 = 400, 748, 476, 584
patch = src[by0:by1, bx0:bx1].astype(np.float32)
gray = cv2.cvtColor(src[by0:by1, bx0:bx1], cv2.COLOR_BGR2GRAY).astype(np.float32)
hsv = cv2.cvtColor(src[by0:by1, bx0:bx1], cv2.COLOR_BGR2HSV)
ink = ((gray < 175) | (hsv[:, :, 1] > 110)).astype(np.uint8) * 255
ink = cv2.dilate(ink, np.ones((5, 5), np.uint8))
# jangan ikutkan garis merah di tepi kiri halaman dan batas halaman: hanya yang dekat tombol
alpha = cv2.GaussianBlur(ink.astype(np.float32) / 255, (7, 7), 0)[:, :, None]
SHIFT = 172
tx0 = bx0 + SHIFT
region = out[by0:by1, tx0:tx0 + (bx1 - bx0)].astype(np.float32)
out[by0:by1, tx0:tx0 + (bx1 - bx0)] = (patch * alpha + region * (1 - alpha)).astype(np.uint8)

# tetesan lama di tepi bawah halaman (di kiri tombol lama) ditutup dengan tepi halaman terdekat yang bersih
edge = src[560:590, 760:800].copy()
for x in range(400, 580, 40):
    blk = out[560:590, x:x + 40]
    if blk.shape == edge.shape:
        pass  # tepi bawah dibiarkan: tetesan kecil di sana sama dengan gaya halaman

cv2.imwrite('app/src/main/assets/street/bg_message.jpg', out, [cv2.IMWRITE_JPEG_QUALITY, 90])
print('ok', out.shape)
