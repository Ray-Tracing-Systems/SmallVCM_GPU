#!/usr/bin/env python3
"""Draw SVG charts of the performance of SmallVCM for README (no dependencies).

Usage: tools/charts.py [--csv tools/perf_radeon8060s.csv] [--out doc/images] [--readme README.md]
Writes perf_mesh.svg (scenes with triangle meshes: OBJ models in the Cornell box and Corridor):
speedup of every GPU variant over the CPU version, geometric mean over the scenes, per algorithm.
"""
import argparse, csv, math, os

ROOT     = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VARIANTS = ["mega-hw", "mega-sw", "wave-hw", "wave-sw"]
COLORS   = ["#257de0", "#f47230", "#00b894", "#f2a600"]  # default categorical slots 1-4 (adjacent pairs validated)
ALGOS    = ["el", "pt", "lt", "ppm", "bpm", "bpt", "vcm"]
TEXT, TEXT2, GRID, SURFACE = "#191919", "#666666", "#e6e6e6", "#ffffff"
GROUPS   = {"mesh": (["bunny", "dragon", "buddha", "corridor"], "scenes with triangle meshes",
                     "Scenes: Bunny (144K triangles), glass Dragon (871K), glass Buddha (1.09M) in the Cornell box; "
                     "Corridor (40 area lights + sky)")}

def geomean(xs):
  return math.exp(sum(math.log(x) for x in xs) / len(xs))

def chart(rows, scenes, title, scenesText):
  data = {}  # algo -> [speedup per variant]
  for algo in ALGOS:
    sel = [r for r in rows if r["scene"] in scenes and r["algorithm"] == algo]
    if sel:
      data[algo] = [geomean([float(r["CPU"]) / float(r[v]) for r in sel]) for v in VARIANTS]
  W, H, left, right, top, bottom = 860, 440, 56, 16, 112, 44
  pw, ph = W - left - right, H - top - bottom
  vmax = max(max(v) for v in data.values())
  step = 5 if vmax <= 40 else 10
  ymax = step * math.ceil(vmax / step)
  y = lambda v: top + ph * (1 - v / ymax)
  s = ['<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d" '
       'font-family="Helvetica, Arial, sans-serif">' % (W, H, W, H),
       '<rect width="100%%" height="100%%" fill="%s"/>' % SURFACE,
       '<text x="%d" y="24" font-size="16" font-weight="bold" fill="%s">Speedup over CPU (32 threads), %s</text>' % (left, TEXT, title),
       '<text x="%d" y="44" font-size="12" fill="%s">Radeon 8060S (integrated GPU) vs Ryzen AI MAX+ 395; '
       '512x512; geometric mean over the scenes; higher is better</text>' % (left, TEXT2),
       '<text x="%d" y="62" font-size="12" fill="%s">%s</text>' % (left, TEXT2, scenesText)]
  # legend: one row above the plot
  lx = left
  for v, c in zip(VARIANTS, COLORS):
    s.append('<rect x="%d" y="78" width="12" height="12" rx="2" fill="%s"/>' % (lx, c))
    s.append('<text x="%d" y="88.5" font-size="12" fill="%s">%s</text>' % (lx + 17, TEXT, v))
    lx += 100
  # grid and y axis
  for t in range(0, ymax + 1, step):
    s.append('<line x1="%d" x2="%d" y1="%.1f" y2="%.1f" stroke="%s" stroke-width="1"/>' % (left, W - right, y(t), y(t), GRID if t else "#b3b3b3"))
    s.append('<text x="%d" y="%.1f" font-size="11" fill="%s" text-anchor="end">%dx</text>' % (left - 6, y(t) + 4, TEXT2, t))
  # bars
  gw = pw / len(data)
  bw = min(22, (gw - 18) / len(VARIANTS) - 2)
  for i, (algo, vals) in enumerate(data.items()):
    gx = left + i * gw + (gw - len(VARIANTS) * (bw + 2)) / 2
    best = max(vals)
    for j, (v, c) in enumerate(zip(vals, COLORS)):
      x, top_y = gx + j * (bw + 2), y(v)
      h = y(0) - top_y
      r = min(4, h / 2)  # rounded data end, square at the baseline
      s.append('<path d="M%.1f %.1f V%.1f Q%.1f %.1f %.1f %.1f H%.1f Q%.1f %.1f %.1f %.1f V%.1f Z" fill="%s">'
               '<title>%s, %s: %.1fx</title></path>' %
               (x, y(0), top_y + r, x, top_y, x + r, top_y, x + bw - r, x + bw, top_y, x + bw, top_y + r, y(0), c, algo.upper(), VARIANTS[j], v))
      if v == best:  # label only the best variant of every algorithm
        s.append('<text x="%.1f" y="%.1f" font-size="11" fill="%s" text-anchor="middle">%.0fx</text>' % (x + bw / 2, top_y - 4, TEXT, v))
    s.append('<text x="%.1f" y="%d" font-size="13" fill="%s" text-anchor="middle">%s</text>' % (left + i * gw + gw / 2, H - bottom + 20, TEXT, algo.upper()))
  s.append('</svg>')
  return "\n".join(s) + "\n"

NAMES = {"0": "Box, sun", "1": "Box, mirror ball", "2": "Box, point", "3": "Box, env.", "bunny": "Bunny (144K tris)",
         "dragon": "Glass dragon (871K)", "buddha": "Glass Buddha (1.09M)", "corridor": "Corridor (40 lights)"}

def md_table(rows, scenes):
  """Markdown table of times per iteration, ms; the best GPU variant in bold."""
  f = lambda x: "%.0f" % x if x >= 100 else ("%.1f" % x if x >= 10 else "%.2f" % x)
  cols = ["CPU"] + VARIANTS
  L = ["| Scene | Alg. | " + " | ".join(cols) + " | Speedup |", "|---|---|" + "---:|" * (len(cols) + 1)]
  for r in rows:
    if r["scene"] not in scenes:
      continue
    t = {v: float(r[v]) for v in cols}
    b = min(VARIANTS, key=t.get)
    cells = [("**%s**" % f(t[v])) if v == b else f(t[v]) for v in cols]
    L.append("| %s | %s | %s | %.0fx |" % (NAMES[r["scene"]] if r["algorithm"] == "el" else "", r["algorithm"].upper(),
                                            " | ".join(cells), t["CPU"] / t[b]))
  return "\n".join(L)

def update_readme(path, rows):
  begin, end = "<!-- perf tables: generated by tools/charts.py --readme README.md -->", "<!-- end of perf tables -->"
  s = open(path).read()
  i, j = s.index(begin) + len(begin), s.index(end)
  block = ("\n<details><summary>Cornell box scenes</summary>\n\n" + md_table(rows, ["0", "1", "2", "3"]) +
           "\n\n</details>\n\n<details><summary>Scenes with meshes</summary>\n\n" +
           md_table(rows, ["bunny", "dragon", "buddha", "corridor"]) + "\n\n</details>\n")
  open(path, "w").write(s[:i] + block + s[j:])
  print("updated", path)

def main():
  ap = argparse.ArgumentParser()
  ap.add_argument("--csv", default=os.path.join(ROOT, "tools", "perf_radeon8060s.csv"))
  ap.add_argument("--out", default=os.path.join(ROOT, "doc", "images"))
  ap.add_argument("--readme", help="rewrite the tables of times in this README")
  a = ap.parse_args()
  rows = list(csv.DictReader(open(a.csv)))
  os.makedirs(a.out, exist_ok=True)
  for name, (scenes, title, scenesText) in GROUPS.items():
    if any(r["scene"] in scenes for r in rows):
      with open(os.path.join(a.out, "perf_%s.svg" % name), "w") as f:
        f.write(chart(rows, scenes, title, scenesText))
      print("wrote", os.path.join(a.out, "perf_%s.svg" % name))
  if a.readme:
    update_readme(a.readme, rows)

if __name__ == "__main__":
  main()
