# ensure_symbols.py <game.toml> <host_symbols.txt>
# Kode host memakai SYM(Nama) untuk nama-nama di [symbols] dan [data]. xbe_symbols hanya menulis nama yang ada di
# database SDK; nama yang ditambahkan tangan untuk game ini (D3DDevice_Reset, SetPalette, BeginPush, ...) tidak
# ada di XBE baru. Skrip ini menambahkan nama yang hilang dengan nilai 0 ("tidak ada di image") supaya kode host
# tetap bisa dikompilasi. Nilai 0 berarti fungsi itu tidak dikenali dan harus dicari tangan untuk game ini.
import re, sys
# alamat yang dicari tangan di default.xbe FIFA Street 2 (nilai 0 = tidak ada)
OVERRIDES = {
    # Alamat default.xbe FIFA Street 2 (SHA-1 9c59ced6...), TERUKUR 2026-12-18 (tahap 4, versi 0.1.1) dengan tools/xbe_tool.py.
    # D3D__pDevice = [0x29E968] (124 xref; pola EndPush `mov eax,[esp+4]; mov ecx,[pDevice]; mov [ecx],eax; ret 4`).
    'D3DDevice_BeginPush': '0x2932F0',  # (Count) ret 4: mov ecx,[pDevice]; push 0; call 0x299BC0 (flush state); Count+1; jmp 0x2937C0
    'D3DDevice_EndPush': '0x293310',  # (pEnd) ret 4: mov [pDevice], pEnd
    'D3DDevice_SetPalette': '0x28FE20',  # (Stage, pPalette) ret 8: tabel di [CDevice+Stage*4+0xF98]
    'D3DDevice_IsBusy': '0x28FF40',  # () : bandingkan [reg+0x3240] dengan [reg+0x3244], lalu tes [reg+0x400700]; dipanggil di loop tunggu 0x295580
    'D3DDevice_BeginVisibilityTest': '0x28FF70',  # () : tulis 0x817C8 (1,1); dipanggil game di 0x192E59
    'D3DDevice_EndVisibilityTest': '0x290010',  # (Index) ret 4: tulis 0x817CC; dipanggil game di 0x192E7E
    'D3DDevice_GetVisibilityTestResult': '0x28F0A0',  # (Index, pResult, pTimeStamp) ret 0xC, 0x88760828 bila belum siap; dipanggil game di 0x192EAE
    # DUGAAN kuat: Direct3D_CreateDevice (fungsi 0x295190) menyimpan 0x2A1000 ke [CDevice+0x794] di 0x29558B; jarak dari BeginPush
    # (+0x229B) sama persis dengan port NBA (BeginPush 0x356EB0, simpan di 0x35914B). 0x2A1000 ada di bss seksi D3D.
    'D3D_FvfShader': '0x2A1000',
    # DSOUND dari tabel .XTLID (pasangan id, alamat): id 0xB0067 -> 0x285D8F, id 0xB0057 -> 0x285E43; thunk `this -= 0x1C`, ret 8,
    # jarak 0xB4 sama dengan port NBA. Pemanggil SetEG 0x23C130; Pause 0x23C90A, 0x23CD33, 0x23CD90.
    'IDirectSoundBuffer_SetEG': '0x285D8F',
    'IDirectSoundBuffer_Pause': '0x285E43',
}
toml, names = sys.argv[1], sys.argv[2]
want = {}
for l in open(names, encoding='utf8'):
    l = l.strip()
    if not l or l.startswith('#'): continue
    sec, name = l.split()
    want.setdefault(sec, []).append(name)
lines = open(toml, encoding='utf8').read().split('\n')
have, cur = {}, None
for l in lines:
    m = re.match(r'\s*\[(\w+)\]\s*$', l)
    if m: cur = m.group(1); have.setdefault(cur, set()); continue
    k = re.match(r'\s*([A-Za-z_]\w*)\s*=', l)
    if k and cur: have[cur].add(k.group(1))
fixed = []
for i, l in enumerate(lines):
    m = re.match(r'(\s*)([A-Za-z_]\w*)(\s*=\s*)(0|0x0+)\s*(#.*)?$', l)
    if m and m.group(2) in OVERRIDES:
        lines[i] = '%s%s%s%s  # override tangan (ensure_symbols.py)' % (m.group(1), m.group(2), m.group(3), OVERRIDES[m.group(2)])
        fixed.append(m.group(2))
added = []
for sec, ns in want.items():
    miss = [n for n in ns if n not in have.get(sec, set())]
    if not miss: continue
    add = ['# ditambahkan ensure_symbols.py: tidak ditemukan di XBE ini (0)'] + [f'{n} = {OVERRIDES.get(n, 0)}' for n in miss]
    idx = next((i for i, l in enumerate(lines) if re.match(r'\s*\[%s\]\s*$' % sec, l)), None)
    if idx is None:
        lines += ['', f'[{sec}]'] + add
    else:
        end = next((i for i in range(idx + 1, len(lines)) if re.match(r'\s*\[', lines[i])), len(lines))
        lines[end:end] = add + ['']
    added += [(sec, n) for n in miss]
open(toml, 'w', encoding='utf8').write('\n'.join(lines))

# xbe_symbols menimpa config/game.toml, jadi [[hook]] ditaruh di tools/game_hooks.toml dan ditambahkan di sini.
import os
hp = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'game_hooks.toml')
if os.path.exists(hp):
    cur = open(toml, encoding='utf8').read()
    have_at = set(m.group(1).lower() for m in re.finditer(r'(?m)^\s*at\s*=\s*(0x[0-9A-Fa-f]+)', cur))
    blocks = re.split(r'(?m)^(?=\[\[hook\]\])', open(hp, encoding='utf8').read())
    add = []
    for b in blocks:
        if not b.startswith('[[hook]]'): continue
        m = re.search(r'(?m)^\s*at\s*=\s*(0x[0-9A-Fa-f]+)', b)
        if m and m.group(1).lower() not in have_at:
            add.append(b.rstrip() + '\n')
    if add:
        open(toml, 'a', encoding='utf8').write('\n# hook dari tools/game_hooks.toml\n' + '\n'.join(add))
    print('ensure_symbols: %d hook ditambahkan' % len(add))
print('ensure_symbols: %d nama ditambahkan, %d nilai 0 diganti override' % (len(added), len(fixed)))
for n in fixed: print('   (ganti 0)', n)
for s, n in added: print('  ', s, n)
