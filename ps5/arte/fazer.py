"""The console's pictures, from a 16:9 picture and the game's icon:

    fazer.py <picture, 3840x2160 or to be made so> [icon.png]

Writes icon0.png (512x512), pic0.dds and pic1.dds (BC7, mode 6 alone) beside
this file. Needs Pillow and numpy.
"""
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
WEIGHTS = np.array([0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64], np.int32)


def bc7(rgb):
    """Each 4x4 block on the line its colors lie along, 16 steps of it."""
    h, w, _ = rgb.shape
    px = rgb.reshape(h // 4, 4, w // 4, 4, 3).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 3).astype(np.float32)
    mean = px.mean(1, keepdims=True)
    off = px - mean
    cov = np.einsum("nki,nkj->nij", off, off)
    axis = np.linalg.eigh(cov)[1][:, :, 2]
    t = np.einsum("nki,ni->nk", off, axis)
    ends = mean + np.stack([t.min(1), t.max(1)], 1)[:, :, None] * axis[:, None, :]
    # 7 bits each and a low bit shared by an end's four: 1, for alpha's 255.
    e7 = np.clip(np.round((ends - 1) / 2), 0, 127).astype(np.int32)

    def nearest(e7):
        full = e7 * 2 + 1
        steps = ((64 - WEIGHTS)[None, :, None] * full[:, :1] + WEIGHTS[None, :, None] * full[:, 1:] + 32) >> 6
        return np.square(px[:, :, None].astype(np.int32) - steps[:, None]).sum(-1).argmin(-1)

    index = nearest(e7)
    swap = index[:, 0] >= 8  # the first's top bit is not written
    e7[swap] = e7[swap][:, ::-1]
    index[swap] = 15 - index[swap]
    low = np.full(len(px), 1 << 6, np.uint64)
    for c in range(3):
        for e in range(2):
            low |= e7[:, e, c].astype(np.uint64) << np.uint64(7 + 14 * c + 7 * e)
    low |= np.uint64(127) << np.uint64(49) | np.uint64(127) << np.uint64(56) | np.uint64(1) << np.uint64(63)
    high = np.full(len(px), 1, np.uint64) | index[:, 0].astype(np.uint64) << np.uint64(1)
    for k in range(1, 16):
        high |= index[:, k].astype(np.uint64) << np.uint64(4 * k)
    return np.stack([low, high], 1).astype("<u8").tobytes()


def main():
    picture = Image.open(sys.argv[1]).convert("RGB").resize((3840, 2160), Image.LANCZOS)
    a = np.asarray(picture)
    body = b"".join(bc7(a[y:y + 240]) for y in range(0, 2160, 240))
    head = struct.pack("<4s7I44x", b"DDS ", 124, 0x81007, 2160, 3840, len(body), 0, 1)
    head += struct.pack("<2I4s5I5I", 32, 4, b"DX10", 0, 0, 0, 0, 0, 0x1000, 0, 0, 0, 0)
    head += struct.pack("<5I", 98, 3, 0, 1, 0)
    assert len(head) == 148
    for name in ("pic0.dds", "pic1.dds"):
        (HERE / name).write_bytes(head + body)
    icon = Path(sys.argv[2]) if len(sys.argv) > 2 else HERE.parent.parent / "assets/icon.png"
    Image.open(icon).convert("RGB").resize((512, 512), Image.LANCZOS).save(HERE / "icon0.png")


main()
