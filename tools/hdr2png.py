#!/usr/bin/env python3
"""Converts SmallVCM .hdr images to .png (gamma 2.2, clamped), for viewing and for README.

  hdr2png.py in.hdr [out.png] [--exposure 1.0]
"""
import os, struct, sys, zlib
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from compare import read_hdr

def write_png(path, rgb8):
    h, w, _ = rgb8.shape
    raw = b"".join(b"\x00" + rgb8[y].tobytes() for y in range(h))
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))

def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    exposure = float(sys.argv[sys.argv.index("--exposure") + 1]) if "--exposure" in sys.argv else 1.0
    if "--exposure" in sys.argv:
        args.remove(sys.argv[sys.argv.index("--exposure") + 1])
    src = args[0]
    dst = args[1] if len(args) > 1 else os.path.splitext(src)[0] + ".png"
    img = read_hdr(src) * exposure
    rgb8 = (np.clip(img, 0.0, 1.0) ** (1.0 / 2.2) * 255.0 + 0.5).astype(np.uint8)
    write_png(dst, rgb8)

if __name__ == "__main__":
    main()
