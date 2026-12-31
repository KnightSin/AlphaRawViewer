"""Reuse the project's PNG icon pages, without rasterizing a second logo."""
import pathlib
import struct
import subprocess
import sys

src, dst = map(pathlib.Path, sys.argv[1:])
data = src.read_bytes()
folder = dst.with_suffix('.iconset')
folder.mkdir(exist_ok=True)
for n in range(struct.unpack_from('<H', data, 4)[0]):
    edge, length, offset = struct.unpack_from('<B7xII', data, 6 + 16*n)
    edge = edge or 256
    if edge not in (16, 32, 64, 128, 256):
        continue
    page = data[offset:offset+length]
    assert page.startswith(b'\x89PNG')
    for scale in (1, 2):
        size = edge // scale
        if size in (16, 32, 128, 256):
            suffix = '@2x' if scale == 2 else ''
            (folder / f'icon_{size}x{size}{suffix}.png').write_bytes(page)
subprocess.run(['iconutil','-c','icns',folder,'-o',dst], check=True)
