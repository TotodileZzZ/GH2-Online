#!/usr/bin/env bash
# The pictures of one of roteiro.sh's runs, as .png in logs/roda/<name>.
source "$(dirname -- "${BASH_SOURCE[0]}")/ambiente.sh"
O=$W/roda/$1; R=$PS5DIR/logs/roda/$1; mkdir -p "$R"
python3 - "$O" "$R" <<'PY'
import sys, zlib, struct, pathlib, re
for f in sorted(pathlib.Path(sys.argv[1]).glob("shot_*.ppm")):
    b = f.read_bytes(); m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", b); w, h = int(m[1]), int(m[2]); d = b[m.end():]
    raw = b"".join(b"\0" + d[y*w*3:(y+1)*w*3] for y in range(h))
    c = lambda t, x: struct.pack(">I", len(x)) + t + x + struct.pack(">I", zlib.crc32(t + x))
    (pathlib.Path(sys.argv[2]) / (f.stem + ".png")).write_bytes(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw, 6)) + c(b"IEND", b""))
    print(f.stem, w, h)
PY
