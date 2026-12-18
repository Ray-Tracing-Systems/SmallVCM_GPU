#!/usr/bin/env python3
"""Compares images rendered by SmallVCM (uncompressed Radiance .hdr as written by Framebuffer::SaveHDR).

  compare.py ref.hdr img1.hdr [img2.hdr ...]

For every image prints RMSE, relative MSE (mean of (a-b)^2/(b^2+1e-2)) and the ratio of mean values w.r.t. ref.
Use it to check that a modified renderer converges to the same image as the original one:
error of the modified version must be close to the error of the original version for the same number of iterations.
"""
import sys
import numpy as np

def read_hdr(path):
    with open(path, 'rb') as f:
        data = f.read()
    pos = 0
    while True:                       # header lines up to the resolution line
        end  = data.index(b'\n', pos)
        line = data[pos:end].decode('ascii')
        pos  = end + 1
        if line.startswith('-Y'):
            _, h, _, w = line.split()
            break
    w, h = int(w), int(h)
    rgbe = np.frombuffer(data, dtype=np.uint8, count=w*h*4, offset=pos).reshape(h, w, 4).astype(np.float64)
    scale = np.where(rgbe[..., 3] > 0, np.ldexp(1.0, rgbe[..., 3].astype(np.int32) - 136), 0.0)
    return rgbe[..., :3] * scale[..., None]

def metrics(img, ref):
    d = img - ref
    rmse   = float(np.sqrt(np.mean(d*d)))
    relmse = float(np.mean(d*d / (ref*ref + 1e-2)))
    ratio  = float(img.mean() / max(ref.mean(), 1e-12))
    return rmse, relmse, ratio

if __name__ == '__main__':
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(1)
    ref = read_hdr(sys.argv[1])
    for p in sys.argv[2:]:
        rmse, relmse, ratio = metrics(read_hdr(p), ref)
        print(f'{p}: RMSE = {rmse:.5f}, relMSE = {relmse:.5f}, mean ratio = {ratio:.4f}')
