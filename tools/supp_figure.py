#!/usr/bin/env python3
"""Bar charts of the time per iteration (log scale) for the supplementary of the paper, one chart per scene.

Usage: tools/supp_figure.py --out DIR [--csv tools/perf_radeon8060s.csv] [--scenes bunny,dragon,buddha]
Writes DIR/smallvcm_time_<scene>.svg and, if inkscape is available, DIR/smallvcm_time_<scene>.pdf.
The legend is drawn in the chart of the first scene; the number above a group (speedup of the best GPU
variant over CPU) is explained in the caption of the figure.
"""
import argparse, csv, math, os, shutil, subprocess

ROOT    = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERIES  = ["CPU", "mega-hw", "mega-sw", "wave-hw", "wave-sw"]
# CPU is the baseline: neutral gray; GPU variants: default categorical slots 1-4, as in tools/charts.py
COLORS  = ["#7f7f7f", "#257de0", "#f47230", "#00b894", "#f2a600"]
ALGOS   = ["el", "pt", "lt", "ppm", "bpm", "bpt", "vcm"]
TEXT, TEXT2, GRID = "#191919", "#666666", "#e3e3e3"
YMIN, YMAX = 0.1, 1000.0  # ms, the same for all scenes

def chart(rows, scene, legend):
  W, H = 400.0, (120.0 if legend else 112.0)  # points; the plot area is the same in all charts
  left, right, top, bottom = 30.0, 4.0, (16.0 if legend else 8.0), 14.0
  pw, ph = W - left - right, H - top - bottom
  y = lambda v: top + ph * (1 - (math.log10(v) - math.log10(YMIN)) / (math.log10(YMAX) - math.log10(YMIN)))
  s = ['<svg xmlns="http://www.w3.org/2000/svg" width="%gpt" height="%gpt" viewBox="0 0 %g %g" '
       'font-family="Helvetica, Arial, sans-serif">' % (W, H, W, H)]
  if legend:
    lx = left
    for name, c in zip(SERIES, COLORS):
      s.append('<rect x="%.1f" y="3" width="7" height="7" rx="1" fill="%s"/>' % (lx, c))
      s.append('<text x="%.1f" y="9.3" font-size="8.5" fill="%s">%s</text>' % (lx + 9.5, TEXT, name))
      lx += 56
  for e in range(int(math.log10(YMIN)), int(math.log10(YMAX)) + 1):
    v = 10.0 ** e
    s.append('<line x1="%.1f" x2="%.1f" y1="%.2f" y2="%.2f" stroke="%s" stroke-width="0.5"/>' % (left, W - right, y(v), y(v), GRID if v > YMIN else "#a0a0a0"))
    s.append('<text x="%.1f" y="%.2f" font-size="8" fill="%s" text-anchor="end">%s</text>' % (left - 3, y(v) + 2.5, TEXT2, ("%g" % v)))
  s.append('<text x="7" y="%.1f" font-size="8" fill="%s" text-anchor="middle" transform="rotate(-90 7 %.1f)">ms</text>' % (top + ph / 2, TEXT2, top + ph / 2))
  gw = pw / len(ALGOS)
  bw = (gw - 8) / len(SERIES)
  for i, algo in enumerate(ALGOS):
    r = [x for x in rows if x["scene"] == scene and x["algorithm"] == algo][0]
    ts = [float(r[k]) for k in SERIES]
    gx = left + i * gw + 4
    for j, (t, c) in enumerate(zip(ts, COLORS)):
      x, ty = gx + j * bw, y(t)
      s.append('<rect x="%.2f" y="%.2f" width="%.2f" height="%.2f" fill="%s"><title>%s %s: %.3f ms</title></rect>' %
               (x + 0.3, ty, bw - 0.6, y(YMIN) - ty, c, algo.upper(), SERIES[j], t))
    best = min(ts[1:])
    s.append('<text x="%.2f" y="%.2f" font-size="7.5" fill="%s" text-anchor="middle">%.0fx</text>' % (gx + bw / 2, y(ts[0]) - 2, TEXT, ts[0] / best))
    s.append('<text x="%.2f" y="%.1f" font-size="8.5" fill="%s" text-anchor="middle">%s</text>' % (left + i * gw + gw / 2, H - 4, TEXT, algo.upper()))
  s.append('</svg>')
  return "\n".join(s) + "\n"

def main():
  ap = argparse.ArgumentParser()
  ap.add_argument("--csv", default=os.path.join(ROOT, "tools", "perf_radeon8060s.csv"))
  ap.add_argument("--scenes", default="bunny,dragon,buddha")
  ap.add_argument("--out", required=True)
  a = ap.parse_args()
  rows = list(csv.DictReader(open(a.csv)))
  os.makedirs(a.out, exist_ok=True)
  for k, scene in enumerate(a.scenes.split(",")):
    svg = os.path.join(a.out, "smallvcm_time_%s.svg" % scene)
    with open(svg, "w") as f:
      f.write(chart(rows, scene, legend=(k == 0)))
    if shutil.which("inkscape"):
      subprocess.run(["inkscape", svg, "--export-type=pdf", "--export-filename=" + svg[:-4] + ".pdf"], check=True, capture_output=True)
    print("wrote", svg)

if __name__ == "__main__":
  main()
