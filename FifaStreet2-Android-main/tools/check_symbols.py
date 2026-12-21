# check_symbols.py <game.toml> : daftar simbol wajib (tahap 3) yang bernilai 0 atau hilang di game.toml hasil build.
# Pakai setelah build.bat: python tools/check_symbols.py config/game.toml
# Keluar 1 bila ada simbol wajib yang 0 dan tidak ada di DIKETAHUI_ABSEN.
import re, sys
WAJIB = ['D3DDevice_BeginPush', 'D3DDevice_EndPush', 'D3DDevice_SetPalette',
         'D3DDevice_BeginVisibilityTest', 'D3DDevice_EndVisibilityTest', 'D3DDevice_GetVisibilityTestResult',
         'IDirectSoundBuffer_SetEG', 'IDirectSoundBuffer_Pause',
         'DirectSoundCreate', 'DirectSoundCreateBuffer', 'DirectSoundCreateStream', 'DirectSoundDoWork',
         'IDirectSoundBuffer_Play', 'IDirectSoundBuffer_Stop',
         'IDirectSoundBuffer_SetBufferData', 'IDirectSoundBuffer_SetFrequency',
         'IDirectSoundBuffer_Release', 'IDirectSoundBuffer_GetStatus', 'IDirectSoundBuffer_SetCurrentPosition',
         'CDirectSoundStream_Process', 'CDirectSoundStream_Release',
         'CDirectSoundStream_GetStatus', 'CDirectSoundStream_Flush',
         'D3D_pDevice']
# FIFA Street 2: visibility test ADA di image (0x28FF70, 0x290010, 0x28F0A0; dipanggil game di 0x192E59/0x192E7E/0x192EAE), jadi WAJIB.
DIKETAHUI_ABSEN = []
# DSOUND: id 0xB0056, 0xB007F, 0xB007C, 0xB008C tidak ada di tabel .XTLID default.xbe FIFA Street 2 (terukur 2026-12-18);
# CDirectSoundStream_SetVolume/_Pause BELUM diperiksa di XBE ini (dugaan: sama dengan NBA).
DIKETAHUI_ABSEN += ['IDirectSoundBuffer_Lock', 'IDirectSoundBuffer_Unlock', 'IDirectSoundBuffer_SetVolume',
                    'CDirectSoundStream_SetVolume', 'CDirectSoundStream_Pause']
val, sec = {}, None
for l in open(sys.argv[1], encoding='utf8'):
    m = re.match(r'\s*\[(\w+)\]\s*$', l)
    if m: sec = m.group(1); continue
    m = re.match(r'\s*([A-Za-z_]\w*)\s*=\s*(0x[0-9A-Fa-f]+|\d+)', l)
    if m and sec in ('symbols', 'data'): val[m.group(1)] = int(m.group(2), 0)
bad = [n for n in WAJIB if val.get(n, 0) == 0]
print('simbol terbaca: %d, bernilai 0: %d' % (len(val), sum(1 for v in val.values() if v == 0)))
for n in WAJIB: print('  %-40s %s' % (n, hex(val[n]) if val.get(n) else '0  <-- KOSONG'))
for n in DIKETAHUI_ABSEN: print('  %-40s %s (absen di image, wajar)' % (n, hex(val.get(n, 0))))
print('WAJIB KOSONG:', bad if bad else 'tidak ada')
sys.exit(1 if bad else 0)
