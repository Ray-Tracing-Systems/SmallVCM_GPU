#!/usr/bin/env python3
"""compare_table.py <refs folder> <new folder>: error of original and new short renders w.r.t. references."""
import sys, os
sys.path.insert(0, os.path.dirname(__file__))
from compare import read_hdr, metrics

refs, new = sys.argv[1], sys.argv[2]
print(f'{"":8} {"RMSE orig":>10} {"RMSE new":>10} {"ratio orig":>10} {"ratio new":>10}')
for s in range(4):
    ref = read_hdr(f'{refs}/ref_s{s}.hdr')
    for a in ['el', 'pt', 'lt', 'ppm', 'bpm', 'bpt', 'vcm']:
        name = f's{s}_{a}.hdr'
        if not os.path.exists(f'{new}/{name}'):
            continue
        o = metrics(read_hdr(f'{refs}/{name}'), ref)
        n = metrics(read_hdr(f'{new}/{name}'), ref)
        flag = '' if n[0] < 1.5*o[0] + 1e-3 and abs(n[2] - o[2]) < 0.05 else '  <-- check'
        print(f's{s} {a:4} {o[0]:10.5f} {n[0]:10.5f} {o[2]:10.4f} {n[2]:10.4f}{flag}')
