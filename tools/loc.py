#!/usr/bin/env python3
"""Lines of code (cloc) of the SmallVCM port: original, changed, final input code and generated code.

Usage: tools/loc.py [--base 854b673] [--cloc cloc] [--tex tables/smallvcm_loc.tex]
Run gpu/gen.sh first: the generated code of all variants is counted from gpu/<variant>/<class>/.
Prints markdown tables; with --tex also writes LaTeX tables for the supplementary of the paper.
"""
import argparse, json, os, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Groups of source files: renderer classes, code shared by them (also translated to shaders) and host-only code.
# Not counted: EyeLight (EL, a preview mode of SmallVCM, not one of the 6 rendering algorithms) and the loaders of
# scenes with meshes (an illustrative extension which adds features to SmallVCM)
EXCLUDED = ["eyelight.h", "scene_loaders.h"]
GROUPS = [
  ("PathTracer (PT)",                   ["pathtracer.h"]),
  ("VertexCM (LT, PPM, BPM, BPT, VCM)", ["vertexcm.h", "hashgrid.h"]),
  ("Shared (scene, BSDF, lights, math)", ["bsdf.h", "camera.h", "frame.h", "geometry.h", "lights.h", "materials.h",
                                          "math.h", "ray.h", "renderer.h", "rng.h", "scene.h", "utils.h"]),
  ("Host only (main, config, output)",  ["smallvcm.cpp", "config.h", "framebuffer.h", "html_writer.h"]),
]
CLASSES  = [("pathtracer", "PathTracer (PT)"),
            ("vertexcm", "VertexCM (LT, PPM, BPM, BPT, VCM)")]
VARIANTS = ["mega_hw", "mega_sw", "wave_hw", "wave_sw"]
# commits of the porting steps and their names in the paper
STEPS    = [("79b9473", "1: LiteMath vectors, TEA generator"),
            ("349212d", "2: plain data, parallel paths, hash grid with kernels"),
            ("6ce91f9", "3: host-only code hidden from the translator"),
            ("bcd4769", "4: GPU generation, timing output"),
            ("fd4cecf", "5: compact positions of light vertices; camera aspect ratio, two-sided surfaces")]
KEYS     = ["orig", "final", "modified", "added", "removed", "changed"]

# Functions of VertexCM by the features they implement: the five algorithms share the class, the code of each
# algorithm is estimated as the common part of the class plus the features it uses (hit functions of light and
# camera paths have branches for all algorithms and are counted in the common part and in the camera paths)
VCM_FEATURES = {
  "camera paths":         ["TraceCameraPathBlock", "TraceCameraPath", "kernel_GenerateCameraSample", "kernel_TraceCameraRay",
                           "TraceCameraRay", "kernel_CameraHit", "CameraHit", "GenerateCameraSample", "GetLightRadiance"],
  "connection to camera": ["ConnectToCamera"],
  "vertex connection":    ["DirectIllumination", "ConnectVertices"],
  "vertex merging":       ["BuildHashGrid", "IsLightVertexValid", "kernel1D_GridBBox", "kernel1D_ClearCells", "kernel1D_CountCells",
                           "kernel1D_FillCells", "MergeWithLightVertices", "GetCellRange", "GetCellIndex", "MergeVertex"],
}
VCM_ALGOS = [("LT",  ["connection to camera"]),
             ("PPM", ["camera paths", "vertex merging"]),
             ("BPM", ["camera paths", "vertex merging"]),
             ("BPT", ["camera paths", "connection to camera", "vertex connection"]),
             ("VCM", ["camera paths", "connection to camera", "vertex connection", "vertex merging"])]

def split_functions(path, features):
  """Splits a class header into the lines of member functions of every feature and the rest (common part)."""
  import re
  lines = open(path).read().split("\n")
  owner = [None]*len(lines)
  names = {n: f for f, ns in features.items() for n in ns}
  i = 0
  while i < len(lines):
    m = re.match(r"^    (?:virtual |static |inline )*[A-Za-z_][\w:<>]*\s*[&*]?\s+(\w+)\(", lines[i])
    if m and m.group(1) in names:
      depth, j, started = 0, i, False
      while j < len(lines):
        depth += lines[j].count("{") - lines[j].count("}")
        started = started or "{" in lines[j]
        owner[j] = names[m.group(1)]
        if started and depth == 0:
          break
        j += 1
      i = j
    i += 1
  parts = {f: [l for l, o in zip(lines, owner) if o == f] for f in features}
  parts["common"] = [l for l, o in zip(lines, owner) if o is None]
  return parts


def cloc_code(cloc, paths):
  paths = [p for p in paths if os.path.exists(p)]
  if not paths:
    return 0
  out = subprocess.run([cloc, "--json", "--quiet", "--force-lang=C++,slang"] + paths, capture_output=True, text=True, check=True).stdout
  return json.loads(out)["SUM"]["code"] if out.strip() else 0

def cloc_diff(cloc, dirA, dirB):
  out = subprocess.run([cloc, "--diff", "--json", "--quiet", dirA, dirB], capture_output=True, text=True, check=True).stdout
  s = json.loads(out)
  d = {k: s[k]["SUM"]["code"] if "SUM" in s[k] else sum(v["code"] for v in s[k].values()) for k in ("modified", "added", "removed")}
  d["changed"] = d["modified"] + d["added"] + d["removed"]
  return d

def copy_group(src, files, dst):
  os.makedirs(dst)
  for f in files:
    if os.path.exists(os.path.join(src, f)):
      shutil.copy(os.path.join(src, f), dst)

def extract(commit, dst):
  os.makedirs(dst)
  arch = subprocess.run(["git", "-C", ROOT, "archive", commit, "src"], capture_output=True, check=True).stdout
  subprocess.run(["tar", "-x", "-C", dst], input=arch, check=True)
  for f in EXCLUDED:
    if os.path.exists(os.path.join(dst, "src", f)):
      os.remove(os.path.join(dst, "src", f))
  return os.path.join(dst, "src")

def count(a):
  tmp = tempfile.mkdtemp()
  origSrc = extract(a.base, os.path.join(tmp, "orig"))
  curSrc  = os.path.join(tmp, "cur", "src")
  shutil.copytree(os.path.join(ROOT, "src"), curSrc, ignore=shutil.ignore_patterns(*EXCLUDED))
  allFiles = set(os.listdir(origSrc)) | set(os.listdir(curSrc))
  grouped  = set(f for _, fs in GROUPS for f in fs)
  if allFiles - grouped:
    sys.exit("files without a group: " + ", ".join(sorted(allFiles - grouped)))
  r = {"input": [], "steps": [], "gen": []}
  for i, (name, files) in enumerate(GROUPS):
    dA, dB = os.path.join(tmp, "a%d" % i), os.path.join(tmp, "b%d" % i)
    copy_group(origSrc, files, dA); copy_group(curSrc, files, dB)
    d = cloc_diff(a.cloc, dA, dB)
    d.update(name=name, orig=cloc_code(a.cloc, [os.path.join(dA, f) for f in files]),
             final=cloc_code(a.cloc, [os.path.join(dB, f) for f in files]))
    r["input"].append(d)
  # changed lines of every step; changes in the working tree after the last step are added to it
  prev = origSrc
  for i, (commit, title) in enumerate(STEPS):
    cur = extract(commit, os.path.join(tmp, "step_" + commit))
    d = cloc_diff(a.cloc, prev, cur)
    if i == len(STEPS) - 1:
      e = cloc_diff(a.cloc, cur, curSrc)
      d = {k: d[k] + e[k] for k in d}
    d["name"] = title
    r["steps"].append(d)
    prev = cur
  # glue code without EyeLight: its lines and its creation function are removed from gpu_renderer.cpp
  src = open(os.path.join(ROOT, "gpu", "gpu_renderer.cpp")).read()
  i = src.index("std::shared_ptr<AbstractRenderer> CreateEyeLightGPU")
  src = src[:i] + src[src.index("}\n", i) + 2:]
  fn = os.path.join(tmp, "gpu_renderer.cpp")
  with open(fn, "w") as fo:
    fo.write("\n".join(l for l in src.split("\n") if "EyeLight" not in l and "eyelight" not in l) + "\n")
  glue = [fn] + [os.path.join(ROOT, "gpu", v, c, c + ".cpp") for v in VARIANTS for c, _ in CLASSES]
  r["glue"], r["configs"] = cloc_code(a.cloc, glue), len(VARIANTS)*len(CLASSES)
  for c, name in CLASSES:
    g = {"name": name, "shaders": [], "host": []}
    for v in VARIANTS:
      d = os.path.join(ROOT, "gpu", v, c)
      if not os.path.exists(os.path.join(d, c + "_generated.cpp")):
        sys.exit("no generated code in %s: run gpu/gen.sh" % d)
      sh = os.path.join(d, "shaders_generated")
      g["shaders"].append(cloc_code(a.cloc, [os.path.join(sh, f) for f in sorted(os.listdir(sh)) if f.endswith((".slang", ".h"))]))
      g["host"].append(cloc_code(a.cloc, [os.path.join(d, f) for f in sorted(os.listdir(d)) if f.startswith(c + "_generated")]))
    r["gen"].append(g)
  # lines of every algorithm of VertexCM (final code)
  parts = split_functions(os.path.join(curSrc, "vertexcm.h"), VCM_FEATURES)
  r["vcm_parts"] = {}
  for f, ls in parts.items():
    fn = os.path.join(tmp, "part_%s.h" % f.replace(" ", "_"))
    with open(fn, "w") as fo:
      fo.write("\n".join(ls) + "\n")
    r["vcm_parts"][f] = cloc_code(a.cloc, [fn])
  shutil.rmtree(tmp)
  return r

def gen_totals(r):
  sh = [sum(g["shaders"][i] for g in r["gen"]) for i in range(len(VARIANTS))]
  ho = [sum(g["host"][i] for g in r["gen"]) for i in range(len(VARIANTS))]
  return sh, ho

def algo_rows(r):
  """Final lines of code needed for every algorithm: own code of the renderer + shared code (translated to shaders)."""
  final = {d["name"]: d["final"] for d in r["input"]}
  shared = final[GROUPS[2][0]]
  vp = r["vcm_parts"]
  rows = [("PT", final[GROUPS[0][0]])]
  for alg, fs in VCM_ALGOS:
    rows.append((alg, vp["common"] + sum(vp[f] for f in fs)))
  return [(alg, own, shared, own + shared) for alg, own in rows]

def markdown(r):
  print("## Input code (cloc, code lines; changed = modified + added + removed)\n")
  print("| Part | Original | Final | Modified | Added | Removed | Changed |\n|---|---:|---:|---:|---:|---:|---:|")
  for d in r["input"]:
    print("| %s | %s |" % (d["name"], " | ".join(str(d[k]) for k in KEYS)))
  print("| **Total** | %s |" % " | ".join("**%d**" % sum(d[k] for d in r["input"]) for k in KEYS))
  print("\n## Changed lines by step (src/, cloc --diff of consecutive versions)\n")
  print("| Step | Modified | Added | Removed | Changed |\n|---|---:|---:|---:|---:|")
  for d in r["steps"]:
    print("| %s | %s |" % (d["name"], " | ".join(str(d[k]) for k in KEYS[2:])))
  print("\n## Final lines of code of every algorithm (own code of the renderer + shared code)\n")
  print("VertexCM parts: " + ", ".join("%s %d" % kv for kv in r["vcm_parts"].items()) + "\n")
  print("| Algorithm | Renderer | Shared | Total |\n|---|---:|---:|---:|")
  for row in algo_rows(r):
    print("| %s | %d | %d | %d |" % row)
  print("\nGPU glue written by hand (gpu/gpu_renderer.cpp and stubs): %d; kmake.json configs: %d files\n" % (r["glue"], r["configs"]))
  print("## Generated code (cloc, code lines; Shaders = Slang, Host = C++/Vulkan)\n")
  print("| Class | " + " | ".join("%s shaders | %s host" % (v, v) for v in VARIANTS) + " | Shaders | Host | Total |")
  print("|---|" + "---:|"*(2*len(VARIANTS) + 3))
  for g in r["gen"]:
    cells = [x for p in zip(g["shaders"], g["host"]) for x in p]
    s, h = sum(g["shaders"]), sum(g["host"])
    print("| %s | %s | %d | %d | %d |" % (g["name"], " | ".join(str(x) for x in cells), s, h, s + h))
  sh, ho = gen_totals(r)
  cells = [x for p in zip(sh, ho) for x in p]
  print("| **Total** | %s | **%d** | **%d** | **%d** |" % (" | ".join(str(x) for x in cells), sum(sh), sum(ho), sum(sh) + sum(ho)))

def tex(r, path, man=None, algo=True, steps=True, gen=True):
  L = ["% generated by SmallVCM_GPU/tools/loc.py; do not edit by hand"]
  L += [r"\begin{table}[h]", r"\centering",
        r"\caption{\label{tab:smallvcm-loc} Lines of code of SmallVCM (\texttt{cloc}, code lines): original code, input code of the translator after porting (Final) and changed lines (\texttt{cloc --diff}: modified + added + removed). The five algorithms of \texttt{VertexCM} are one class. Shared code is used by all renderers and is translated to shaders; host-only code is not translated. Not counted: the eye light preview mode (EL) and the loaders of scenes with meshes, which add features to SmallVCM.}",
        r"\setlength{\tabcolsep}{2.5pt}", r"\begin{tabular}{|p{2.9cm}|r|r|r|r|r|r|}", r"\hline",
        r"Part & Orig. & Final & Modif. & Added & Rem. & Changed \\", r"\hline"]
  for d in r["input"]:
    L += [r"%s & %s \\" % (d["name"], " & ".join(str(d[k]) for k in KEYS)), r"\hline"]
  L.append(r"\textbf{Total} & %s \\" % " & ".join(r"\textbf{%d}" % sum(d[k] for d in r["input"]) for k in KEYS))
  L += [r"\hline", r"\end{tabular}", r"\end{table}", ""]
  if steps:
   L += [r"\begin{table}[h]", r"\centering",
        r"\caption{\label{tab:smallvcm-steps} Changed lines of SmallVCM by steps of porting (\texttt{cloc --diff} of consecutive versions; the sum over steps is larger than the total of table~\ref{tab:smallvcm-loc}, since some lines were changed twice). Steps 1 and 2 make the code parallel and GPU-friendly, steps 3 and 4 are specific to our translator; step 5 is an optimization of vertex merging (it is useful for CPU too) and small fixes for external scenes (non-square images, single-sided meshes).}",
        r"\setlength{\tabcolsep}{2.5pt}", r"\begin{tabular}{|p{4.2cm}|r|r|r|r|}", r"\hline",
        r"Step & Modif. & Added & Rem. & Changed \\", r"\hline"]
   for d in r["steps"]:
     L += [r"%s & %s \\" % (d["name"], " & ".join(str(d[k]) for k in KEYS[2:])), r"\hline"]
   L += [r"\end{tabular}", r"\end{table}", ""]
  vp = r["vcm_parts"]
  if algo:
   L += [r"\begin{table}[h]", r"\centering",
        r"\caption{\label{tab:smallvcm-algo} Estimated lines of code of every algorithm of SmallVCM after porting (\texttt{cloc}, code lines): own code of the renderer and shared code (scene, BSDF, lights, math), which are translated to shaders; host-only code is not included. The five algorithms of \texttt{VertexCM} share one class: its common part (%d lines: path states, iteration, light paths, hit functions of light paths with branches for all algorithms) is counted for all of them, and functions of camera paths (%d), connection of light vertices to the camera (%d), vertex connection (%d) and vertex merging with the hash grid (%d) are counted for the algorithms which use them.}" % (vp["common"], vp["camera paths"], vp["connection to camera"], vp["vertex connection"], vp["vertex merging"]),
        r"\begin{tabular}{|l|r|r|r|}", r"\hline", r"Algorithm & Renderer & Shared & Total \\", r"\hline"]
   for row in algo_rows(r):
     L += [r"%s & %d & %d & %d \\" % row, r"\hline"]
   L += [r"\end{tabular}", r"\end{table}", ""]
  if not gen:
    with open(path, "w") as f:
      f.write("\n".join(L))
    return
  L += [r"\begin{table*}[h]", r"\centering",
        r"\caption{\label{tab:smallvcm-gen} Lines of code generated by our translator for SmallVCM (\texttt{cloc}, code lines): Slang shaders (S) and host C++ code with Vulkan (H) of every variant. The five algorithms of \texttt{VertexCM} share one generated class, the algorithm is chosen at run time. The GPU version also needs %d lines of hand-written glue code (creation of the generated classes) and %d configuration files of the translator." % (r["glue"], r["configs"]) +
        ((r" The lower rows (by hand) give the same variants of our manual Vulkan port of SmallVCM (table~\ref{tab:smallvcm-manual}), each variant counted as a separate program: Slang files used by its kernels and host code without the branches of other variants. The variants share most of their code, so %d lines were actually written for all of them (Slang and host) + %d changed lines of the original code.}" % (sum(man["total"]), man["src_changed"])) if man else "}"),
        r"\begin{tabular}{|l|r|r|r|r|r|r|r|r||r|r|r|}", r"\hline",
        r" & \multicolumn{2}{c|}{mega-hw} & \multicolumn{2}{c|}{mega-sw} & \multicolumn{2}{c|}{wave-hw} & \multicolumn{2}{c||}{wave-sw} & \multicolumn{3}{c|}{all variants} \\",
        r"\hline", r"Class & S & H & S & H & S & H & S & H & Shaders & Host & Total \\", r"\hline"]
  for g in r["gen"]:
    cells = [x for p in zip(g["shaders"], g["host"]) for x in p]
    s, h = sum(g["shaders"]), sum(g["host"])
    L += [r"%s & %s & %d & %d & %d \\" % (g["name"], " & ".join(str(x) for x in cells), s, h, s + h), r"\hline"]
  sh, ho = gen_totals(r)
  cells = [x for p in zip(sh, ho) for x in p]
  L.append(r"\textbf{Total} & %s & \textbf{%d} & \textbf{%d} & \textbf{%d} \\" % (" & ".join(str(x) for x in cells), sum(sh), sum(ho), sum(sh) + sum(ho)))
  if man:
    names = {"PT": "PathTracer (PT), by hand", "VertexCM": "VertexCM, by hand"}
    vs = ["mega-hw", "mega-sw", "wave-hw", "wave-sw"]
    tot = [[0, 0] for _ in vs]
    for cls, name in names.items():
      cells = [x for v in vs for x in man["variants"][cls][v]]
      for i, v in enumerate(vs):
        tot[i][0] += man["variants"][cls][v][0]; tot[i][1] += man["variants"][cls][v][1]
      s_, h_ = sum(man["variants"][cls][v][0] for v in vs), sum(man["variants"][cls][v][1] for v in vs)
      L += [r"\hline", r"%s & %s & %d & %d & %d \\" % (name, " & ".join(str(x) for x in cells), s_, h_, s_ + h_)]
    s_, h_ = sum(t[0] for t in tot), sum(t[1] for t in tot)
    L += [r"\hline", r"Total, by hand & %s & %d & %d & %d \\" % (" & ".join(str(x) for t in tot for x in t), s_, h_, s_ + h_)]
  L += [r"\hline", r"\end{tabular}", r"\end{table*}", ""]
  with open(path, "w") as f:
    f.write("\n".join(L))

def main():
  ap = argparse.ArgumentParser()
  ap.add_argument("--base", default="854b673", help="commit of the original code (after renaming files, step 1)")
  ap.add_argument("--cloc", default=os.environ.get("CLOC", "cloc"))
  ap.add_argument("--tex", help="write LaTeX tables to this file")
  ap.add_argument("--json", help="write per-algorithm lines to this file (for tools/loc_bdpm.py)")
  ap.add_argument("--no-gen-table", action="store_true", help="do not write the table of generated code (tab:smallvcm-gen)")
  ap.add_argument("--no-steps-table", action="store_true", help="do not write the table of changed lines by step (tab:smallvcm-steps)")
  ap.add_argument("--no-algo-table", action="store_true", help="do not write the table of lines per algorithm (tab:smallvcm-algo)")
  ap.add_argument("--manual-loc-json", help="lines of the manual Vulkan port by variant (tools/loc_manual.py --json of branch manual_vulkan)")
  a = ap.parse_args()
  r = count(a)
  markdown(r)
  if a.tex:
    tex(r, a.tex, json.load(open(a.manual_loc_json)) if a.manual_loc_json else None, not a.no_algo_table, not a.no_steps_table, not a.no_gen_table)
  if a.json:
    with open(a.json, "w") as f:
      json.dump({"algo": {alg: tot for alg, _, _, tot in algo_rows(r)},
                 "host_only": r["input"][3]["final"], "total": sum(d["final"] for d in r["input"]),
                 "changed": sum(d["changed"] for d in r["input"]), "glue": r["glue"]}, f)

if __name__ == "__main__":
  main()
