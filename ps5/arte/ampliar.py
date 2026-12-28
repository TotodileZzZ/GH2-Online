"""Enlarges a picture with the AI of the NVIDIA App, which this PC has (its photo gallery's "Super Resolution", DLISR).

    ampliar.py <in.png> <out.png> <scale: 2, 4 or 8>
"""
import ctypes
import os
import sys
from ctypes import c_bool, c_size_t, c_uint32, c_uint64, c_void_p, c_wchar_p
from pathlib import Path

from PIL import Image

DLL = Path(r"C:\Program Files\NVIDIA Corporation\NVIDIA App\NvDLISR\NGXWrapper.dll")


class Path16(ctypes.Structure):
    """A std::wstring of MSVC's, on the heap when it holds over 7 letters."""
    _fields_ = [("text", c_wchar_p), ("_", c_uint64), ("size", c_size_t), ("room", c_size_t)]


class Settings(ctypes.Structure):
    _fields_ = [("width", c_uint32), ("height", c_uint32), ("scale", c_uint32), ("_", c_uint32),
                ("progress", c_void_p), ("more", c_uint64 * 8)]


def text(path):
    s = str(path)
    assert len(s) > 7
    return Path16(s, 0, len(s), len(s))


def main():
    a, b, scale = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), int(sys.argv[3])
    im = Image.open(a)
    assert im.mode == "RGB" and a.suffix == ".png", im.mode
    b.unlink(missing_ok=True)
    os.add_dll_directory(str(DLL.parent))
    os.add_dll_directory(str(DLL.parent.parent / "CEF/dependencies"))  # CrimsonUtil.dll
    dll = ctypes.CDLL(str(DLL))
    dll.NGXWrapper_Init.restype = dll.NGXWrapper_Upscale.restype = c_bool
    dll.NGXWrapper_Upscale.argtypes = [ctypes.POINTER(Path16), ctypes.POINTER(Path16), ctypes.POINTER(Settings)]
    if not dll.NGXWrapper_Init():
        sys.exit("NGXWrapper_Init: no")
    print("init ok", flush=True)
    try:
        ok = dll.NGXWrapper_Upscale(text(a), text(b), Settings(im.width, im.height, scale))
    except OSError as e:  # once the picture is written, on its way out
        ok = f"({e})"
    done = Image.open(b)
    done.load()
    print("upscale", ok, done.size, done.mode, flush=True)
    assert done.size == (im.width * scale, im.height * scale)
    os._exit(0)


main()
