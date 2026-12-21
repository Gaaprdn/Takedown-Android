#!/usr/bin/env python3
"""Alat bedah default.xbe (tanpa capstone; hanya objdump). VA .text = offset file + 0x10000.
  python tools/xbe_tool.py XBE dis  VA_AWAL VA_AKHIR     disassembly (intel)
  python tools/xbe_tool.py XBE xref VA                    siapa menyebut VA (imm32, call/jmp rel32, pointer di data)
  python tools/xbe_tool.py XBE func VA                    awal fungsi (setelah padding int3) dan akhirnya
  python tools/xbe_tool.py XBE str  TEKS                  string cocok, VA-nya, dan xref-nya
default.xbe TIDAK boleh masuk repo (ATURAN_AI.md aturan 6)."""
import re, struct, subprocess, sys

def load(path):
    d = open(path, 'rb').read()
    base = struct.unpack_from('<I', d, 0x104)[0]
    n = struct.unpack_from('<I', d, 0x11C)[0]
    sp = struct.unpack_from('<I', d, 0x120)[0] - base
    secs = []
    for i in range(n):
        f, va, vs, raw, rs = struct.unpack_from('<IIIII', d, sp + i * 56)
        secs.append((va, vs, raw, rs))
    return d, secs

def off(secs, va):
    for v, vs, r, rs in secs:
        if v <= va < v + rs: return r + va - v
    raise ValueError(hex(va))

def va_of(secs, o):
    for v, vs, r, rs in secs:
        if r <= o < r + rs: return v + o - r
    return None

def dis(d, secs, a, b):
    o = off(secs, a)
    open('/tmp/_x.bin', 'wb').write(d[o:o + (b - a)])
    out = subprocess.run(['objdump', '-D', '-b', 'binary', '-m', 'i386', '-M', 'intel', '--adjust-vma=0x%x' % a, '/tmp/_x.bin'],
                         capture_output=True, text=True).stdout
    return out.split('<.data>:')[-1]

def func_start(d, secs, va):
    """awal fungsi: padding int3 bila ada, kalau tidak (bagian ini tanpa padding) 'ret' diikuti prolog dan terdekat sebelum VA.
    Hanya perkiraan: periksa disassembly sebelum dipercaya."""
    o = off(secs, va)
    i = d.rfind(b'\xcc\xcc', max(o - 0x400, 0), o)
    if i >= 0:
        j = i
        while d[j] == 0xcc: j += 1
        return va_of(secs, j)
    best = None
    for m in re.finditer(rb'(?:\xc3|\xc2..)(\x55\x8b\xec|\x56\x8b\xf1|\x83\xec|\x51|\x6a\xff|\x8b\xff)', d[max(o - 0x4000, 0):o], re.S):
        best = max(o - 0x4000, 0) + m.start(1)
    return va_of(secs, best) if best is not None else None

def xrefs(d, secs, va):
    res = []
    text = secs[0]
    t0, t1 = text[2], text[2] + text[3]
    pat = struct.pack('<I', va)
    for m in re.finditer(re.escape(pat), d):
        res.append(('abs', va_of(secs, m.start())))
    for m in re.finditer(b'[\xe8\xe9]', d[t0:t1]):  # call/jmp rel32 to va
        o = t0 + m.start()
        if o + 5 > len(d): continue
        rel = struct.unpack_from('<i', d, o + 1)[0]
        if (va_of(secs, o) + 5 + rel) & 0xffffffff == va: res.append(('call' if d[o] == 0xe8 else 'jmp', va_of(secs, o)))
    return res

if __name__ == '__main__':
    d, secs = load(sys.argv[1]); cmd = sys.argv[2]
    if cmd == 'dis': print(dis(d, secs, int(sys.argv[3], 16), int(sys.argv[4], 16)))
    elif cmd == 'xref':
        for k, v in xrefs(d, secs, int(sys.argv[3], 16)): print(k, hex(v))
    elif cmd == 'func': print(hex(func_start(d, secs, int(sys.argv[3], 16))))
    elif cmd == 'str':
        for m in re.finditer(re.escape(sys.argv[3].encode()) + b'[^\0]*\0', d):
            v = va_of(secs, m.start())
            print(hex(v) if v else '-', m.group()[:60], [(k, hex(x)) for k, x in xrefs(d, secs, v)][:6] if v else '')
