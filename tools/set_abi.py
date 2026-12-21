#!/usr/bin/env python3
"""Isi [abi] di config/game.toml (Burnout 3 USA, SHA-1 2b25b18c...). Dibuktikan dari disassembly."""
import re
import sys

ABI = {
    "CDevice_KickOff": ["edx"],                                  # this
    "D3DDevice_SelectVertexShader": ["eax", "ebx"],              # Handle, Address
    "D3DDevice_SetPixelShaderConstant": ["ecx", "stack", "eax"], # Register, pData, Count
    "D3DDevice_SetShaderConstantMode": ["eax"],                  # Mode
    "D3DResource_IsBusy": ["ecx"],                               # pResource
    "D3D_BlockOnTime": ["eax", "stack"],                         # Time, flags
    "D3D_InternalRelease": ["esi"],                              # pResource
}

path = sys.argv[1]
text = open(path, encoding="utf-8").read()
head, sep, tail = text.partition("\n[abi]\n")
if not sep:
    head, sep, tail = text.rstrip("\n"), "\n[abi]\n", ""
nxt = re.search(r"^\[", tail, re.M)
body, rest = (tail[:nxt.start()], tail[nxt.start():]) if nxt else (tail, "")
for name, locs in ABI.items():
    line = "%s = [%s]" % (name, ", ".join('"%s"' % r for r in locs))
    body, n = re.subn(r"^%s\s*=.*$" % name, line, body, flags=re.M)
    if not n:
        body = line + "\n" + body
left = [l for l in body.splitlines() if '"?"' in l.split("#")[0]]
if left:
    sys.exit("set_abi: [abi] belum dibuktikan:\n" + "\n".join(left))
open(path, "w", encoding="utf-8").write(head + sep + body + rest)
print("set_abi: %d fungsi diisi" % len(ABI))
