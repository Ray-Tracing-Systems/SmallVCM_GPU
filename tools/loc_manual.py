#!/usr/bin/env python3
"""Lines of code (cloc) of the manual Vulkan port (branch manual_vulkan), by steps of the port.

Usage: tools/loc_manual.py [--base 854b673] [--cloc cloc] [--json loc_manual.json] [--tex tables/smallvcm_manual.tex]
For every step commit counts:
  - new code written for GPU: host C++ (vk/*.cpp, vk/*.h) and Slang shaders (vk/shaders/*.slang);
  - changed lines of the original code (src/, cloc --diff w.r.t. the base commit; eyelight.h and the loaders of
    scenes with meshes are not counted, as in tools/loc.py of master);
  - lines of CMakeLists.txt changed w.r.t. the base;
  - the increment of the step: changed lines (modified + added + removed) of vk/ and src/ w.r.t. the previous step.
Then the shaders of the final version by file and the lines of every algorithm (the same rules as tools/loc.py of
master: shared code + own code of the renderer + the features of VertexCM the algorithm uses). Prints markdown tables;
--json writes the numbers for tools/loc_bdpm.py of master, --tex writes the table of steps for the supplementary.
"""
import argparse, json, os, shutil, subprocess, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXCLUDED = ["eyelight.h", "scene_loaders.h"]
STEPS = [("e63499e", "M1: infrastructure (device, buffers, BLAS/TLAS, descriptors)"),
         ("dda6a44", "M2: shared code in Slang + PT, mega_hw"),
         ("6efc96e", "M3: software ray tracing, mega_sw"),
         ("81fc46d", "M4: PPM (light paths, GPU hash grid, merging)"),
         ("b4cd0cf", "M5: BPM"),
         ("9a2c815", "M6: BPT (connections)"),
         ("ad70a86", "M7: LT + VCM"),
         ("295db3c", "M8a: scenes with meshes (extension)"),
         ("179bd48", "W1: PT wave (hw, sw)"),
         ("daeb2c5", "W2: light paths wave (LT)"),
         ("6118a21", "W3: camera paths wave (PPM, BPM, BPT, VCM)")]

# Lines of the final version by variant and by algorithm. Every variant is counted as a separate program, like the
# generated code (table smallvcm-gen of tools/loc.py of master): Slang files included by the kernels of the variant with
# USE_SW_RT resolved, host code with the branches of other variants removed (if(m_softwareRT), if(m_wave) and their else;
# the function of acceleration structures is used by hardware ray tracing only).
KERNELS = {("PT", False): ["pathtracer.slang"], ("PT", True): ["pathtracer_wave.slang"],
           ("VertexCM", False): ["vcm_light.slang", "vcm_camera.slang", "hashgrid.slang"],
           ("VertexCM", True): ["vcm_light_wave.slang", "vcm_camera_wave.slang", "hashgrid.slang"]}
HOST_CLASSES = {"PT": "PathTracerVK", "VertexCM": "VertexCMVK"} # the rest of vk/ host code is shared
VARIANTS = [("mega-hw", False, False), ("mega-sw", True, False), ("wave-hw", False, True), ("wave-sw", True, True)]
# features of VertexCM shaders (as VCM_FEATURES of tools/loc.py of master): functions, the files of camera paths, and
# for vertex merging also hashgrid.slang and the hash grid part of vertexcm.slang (from HASHGRID_MARK to the end)
CAMERA_SLANG = ["vcm_camera_common.slang", "vcm_camera.slang", "vcm_camera_wave.slang"]
VCM_FEATURES = {"connection to camera": ["ConnectToCamera"],
                "vertex connection":    ["DirectIllumination", "ConnectVertices"],
                "vertex merging":       ["MergeVertex", "MergeWithLightVertices"]}
HASHGRID_MARK = "// Hash grid"
VCM_ALGOS = [("LT",  ["connection to camera"]),
             ("PPM", ["camera paths", "vertex merging"]),
             ("BPM", ["camera paths", "vertex merging"]),
             ("BPT", ["camera paths", "connection to camera", "vertex connection"]),
             ("VCM", ["camera paths", "connection to camera", "vertex connection", "vertex merging"])]

def block_end(lines, i):
  """Index after the statement starting at line i: a {} block or a single statement."""
  if "{" in lines[i]:
    depth, j = 0, i
    while True:
      depth += lines[j].count("{") - lines[j].count("}")
      if depth == 0:
        return j + 1
      j += 1
  j = i
  while not lines[j].rstrip().endswith(";"):
    j += 1
  return j + 1

def split_lines(lines, names):
  """Marks the lines of free functions (at column 0) or classes with the given names: returns owner name per line."""
  import re
  owner, i = [None]*len(lines), 0
  while i < len(lines):
    m = re.match(r"^(?:class\s+(\w+)|[A-Za-z_][\w<>]*\s+(\w+)\()", lines[i])
    name = m and (m.group(1) or m.group(2))
    if name in names:
      j = block_end(lines, i if "{" in lines[i] else i + 1)
      for k in range(i, j):
        owner[k] = names[name]
      i = j
      continue
    i += 1
  return owner

def resolve_ifdef(text, sw):
  out, stack = [], []
  for l in text.split("\n"):
    s = l.strip()
    if s.startswith("#ifndef USE_SW_RT"):
      stack.append(not sw); continue
    if s.startswith("#ifdef USE_SW_RT"):
      stack.append(sw); continue
    if s.startswith("#else") and stack:
      stack[-1] = not stack[-1]; continue
    if s.startswith("#endif") and stack:
      stack.pop(); continue
    if all(stack):
      out.append(l)
  return out

def specialize(lines, sw, wave):
  """Host code of one variant: removes the branches of the conditions on m_softwareRT and m_wave."""
  import re
  vals = {"m_softwareRT": sw, "!m_softwareRT": not sw, "m_wave": wave, "!m_wave": not wave}
  out, i = [], 0
  while i < len(lines):
    m = re.match(r"^(\s*)if\((.*)\)\s*(//.*)?$", lines[i])
    conds = [c.strip() for c in m.group(2).split("&&")] if m else []
    if any(c in vals for c in conds):
      rest = [c for c in conds if c not in vals]
      bend = block_end(lines, i + 1)
      body, els = lines[i + 1:bend], []
      if bend < len(lines) and lines[bend].strip() == "else":
        eend = block_end(lines, bend + 1)
        els, bend = lines[bend + 1:eend], eend
      if all(vals[c] for c in conds if c in vals):
        out += ([m.group(1) + "if(%s)" % " && ".join(rest)] if rest else []) + body
        if rest and els:
          out += [m.group(1) + "else"] + els
      else:
        out += els
      i = bend
      continue
    out.append(lines[i])
    i += 1
  return out

def cloc_text(cloc, lines, ext):
  with tempfile.TemporaryDirectory() as d:
    fn = os.path.join(d, "part" + ext)
    open(fn, "w").write("\n".join(lines) + "\n")
    return cloc_code(cloc, [fn])

def reach(sh, files):
  import re
  seen, todo = [], list(files)
  while todo:
    f = todo.pop(0)
    if f not in seen:
      seen.append(f)
      todo += re.findall(r'#include "([^"]+)"', open(os.path.join(sh, f)).read())
  return seen

def host_lines(cloc, d, cls, sw, wave):
  cpp = open(os.path.join(d, "vk/vk_renderer.cpp")).read().split("\n")
  owner = split_lines(cpp, {c: c for c in HOST_CLASSES.values()})
  lines = [l for l, o in zip(cpp, owner) if o is None or o == HOST_CLASSES[cls]]
  if sw:
    k = next(i for i, l in enumerate(lines) if l.startswith("void VkRenderer::BuildAccelStruct()"))
    lines = lines[:k] + lines[block_end(lines, k + 1):]
  hdr = [os.path.join(d, "vk", f) for f in os.listdir(os.path.join(d, "vk")) if f.endswith(".h")]
  return cloc_text(cloc, specialize(lines, sw, wave), ".cpp") + cloc_code(cloc, hdr)

def variant_lines(cloc, d):
  """{"PT": {"mega-hw": [slang, host], ...}, "VertexCM": {...}} and per-algorithm lines of mega-hw."""
  sh = os.path.join(d, "vk/shaders")
  res = {}
  for cls in HOST_CLASSES:
    res[cls] = {}
    for v, sw, wave in VARIANTS:
      S = sum(cloc_text(cloc, resolve_ifdef(open(os.path.join(sh, f)).read(), sw), ".slang") for f in reach(sh, KERNELS[(cls, wave)]))
      res[cls][v] = [S, host_lines(cloc, d, cls, sw, wave)]
  # algorithms of the megakernel with hardware ray tracing (one variant, for the comparison with BDPM)
  parts = {f: [] for f in list(VCM_FEATURES) + ["camera paths", "common"]}
  names = {n: f for f, ns in VCM_FEATURES.items() for n in ns}
  for f in reach(sh, KERNELS[("VertexCM", False)]):
    lines = resolve_ifdef(open(os.path.join(sh, f)).read(), False)
    if f == "hashgrid.slang":
      parts["vertex merging"] += lines
      continue
    if f == "vertexcm.slang":
      k = next(i for i, l in enumerate(lines) if l.startswith(HASHGRID_MARK))
      parts["vertex merging"] += lines[k:]
      lines = lines[:k]
    for l, o in zip(lines, split_lines(lines, names)):
      parts[o if o else ("camera paths" if f in CAMERA_SLANG else "common")].append(l)
  slang = {k: cloc_text(cloc, l, ".slang") for k, l in parts.items()}
  hostVcm = res["VertexCM"]["mega-hw"][1]
  algo = {"PT": res["PT"]["mega-hw"]}
  for name, fs in VCM_ALGOS:
    algo[name] = [slang["common"] + sum(slang[f] for f in fs), hostVcm]
  assert sum(slang.values()) == res["VertexCM"]["mega-hw"][0]
  # the whole program of mega-hw (both classes, shared code once)
  files = reach(sh, KERNELS[("PT", False)] + KERNELS[("VertexCM", False)])
  S = sum(cloc_text(cloc, resolve_ifdef(open(os.path.join(sh, f)).read(), False), ".slang") for f in files)
  cpp = open(os.path.join(d, "vk/vk_renderer.cpp")).read().split("\n")
  hdr = [os.path.join(d, "vk", f) for f in os.listdir(os.path.join(d, "vk")) if f.endswith(".h")]
  H = cloc_text(cloc, specialize(cpp, False, False), ".cpp") + cloc_code(cloc, hdr)
  return {"variants": res, "algo_mega_hw": algo, "vcm_parts_mega_hw": slang, "total_mega_hw": [S, H]}

def cloc_code(cloc, paths, lang="C++"):
  paths = [p for p in paths if os.path.exists(p)]
  if not paths:
    return 0
  out = subprocess.run([cloc, "--json", "--quiet", "--force-lang=%s,slang" % lang] + paths, capture_output=True, text=True, check=True).stdout
  return json.loads(out)["SUM"]["code"] if out.strip() else 0

def cloc_diff(cloc, dirA, dirB):
  out = subprocess.run([cloc, "--diff", "--json", "--quiet", "--force-lang=C++,slang", dirA, dirB], capture_output=True, text=True, check=True).stdout
  s = json.loads(out)
  d = {k: s[k]["SUM"]["code"] if "SUM" in s[k] else sum(v["code"] for v in s[k].values()) for k in ("modified", "added", "removed")}
  d["changed"] = d["modified"] + d["added"] + d["removed"]
  return d

def extract(commit, dst):
  os.makedirs(dst)
  paths = subprocess.run(["git", "-C", ROOT, "ls-tree", "--name-only", commit], capture_output=True, text=True, check=True).stdout.split()
  arch = subprocess.run(["git", "-C", ROOT, "archive", commit] + [p for p in ("src", "vk", "CMakeLists.txt") if p in paths],
                        capture_output=True, check=True).stdout
  subprocess.run(["tar", "-x", "-C", dst], input=arch, check=True)
  for f in EXCLUDED:
    p = os.path.join(dst, "src", f)
    if os.path.exists(p):
      os.remove(p)
  for d in ("src", "vk", "vk/shaders"):
    os.makedirs(os.path.join(dst, d), exist_ok=True)

def commit_time(commit):
  return subprocess.run(["git", "-C", ROOT, "log", "-1", "--format=%ad", "--date=format:%H:%M:%S", commit],
                        capture_output=True, text=True, check=True).stdout.strip()

def cmake_changed(base, commit):
  out = subprocess.run(["git", "-C", ROOT, "diff", "--numstat", base, commit, "--", "CMakeLists.txt"], capture_output=True, text=True, check=True).stdout.split()
  return int(out[0]) + int(out[1]) if out else 0

def vk_files(d, shaders):
  if shaders:
    return [os.path.join(d, "vk/shaders", f) for f in sorted(os.listdir(os.path.join(d, "vk/shaders"))) if f.endswith(".slang")]
  return [os.path.join(d, "vk", f) for f in sorted(os.listdir(os.path.join(d, "vk"))) if f.endswith((".cpp", ".h"))]

TEX_STEPS = {"M1": "M1: Vulkan infrastructure (device, buffers, acceleration structures, descriptors)",
             "M2": "M2: shared code in Slang (scene, BSDF, lights, sampling) and PT",
             "M3": "M3: software ray tracing (BVH traversal)",
             "M4": "M4: PPM (light paths, hash grid with kernels, merging)",
             "M5": "M5: BPM", "M6": "M6: BPT (vertex connection)", "M7": "M7: LT and VCM",
             "M8a": "M8: scenes with meshes (camera aspect ratio, two-sided surfaces, scene options)",
             "W1": "W1: PT wavefront", "W2": "W2: light paths wavefront (LT)",
             "W3": "W3: camera paths wavefront (PPM, BPM, BPT, VCM)"}

TEX_VARIANTS = {"M1": "--", "M2": "1", "M3": "2", "M4": "2", "M5": "2", "M6": "2", "M7": "2", "M8a": "2", "W1": "4", "W2": "4", "W3": "4"}

def write_tex(path, rows):
  L = ["% generated by SmallVCM_GPU/tools/loc_manual.py (branch manual_vulkan); do not edit by hand", r"\begin{table}[h]", r"\centering",
       r"\caption{\label{tab:smallvcm-manual} Manual Vulkan port of SmallVCM by steps (\texttt{cloc}, code lines): host C++ code "
       r"and Slang shaders after the step, changed lines of the original SmallVCM code (\texttt{src/}) w.r.t. the original (Orig.), and "
       r"changed lines of the step (Step, \texttt{cloc --diff} of the new code and of the original code w.r.t. the previous step). "
       r"Var.: GPU variants after the step: M2 gives the megakernel with hardware ray tracing (mega-hw), M3 adds the megakernel "
       r"with software ray tracing (mega-sw), steps W1--W3 add the wavefront variants (wave-hw, wave-sw) of PT, of light paths "
       r"(LT), and of camera paths (the other algorithms). "
       r"In steps W1--W3 the bodies of the path loops were moved from megakernels to functions shared with the wavefront "
       r"kernels, \texttt{cloc --diff} counts moved lines as removed and added.}",
       r"\setlength{\tabcolsep}{2.5pt}", r"\begin{tabular}{|p{3.7cm}|c|r|r|r|r|}", r"\hline",
       r"Step & Var. & Host & Slang & Orig. & Step \\", r"\hline"]
  for x in rows:
    key = x["name"].split(":")[0]
    L += [r"%s & %s & %d & %d & %d & %d \\" % (TEX_STEPS[key], TEX_VARIANTS[key], x["host"], x["slang"], x["src"], x["step_vk"] + x["step_src"]), r"\hline"]
  L += [r"\end{tabular}", r"\end{table}", ""]
  open(path, "w").write("\n".join(L))

def main():
  ap = argparse.ArgumentParser()
  ap.add_argument("--base", default="854b673")
  ap.add_argument("--cloc", default="cloc")
  ap.add_argument("--json", help="writes the numbers of the final version for tools/loc_bdpm.py of master")
  ap.add_argument("--tex", help="writes the LaTeX table of steps for the supplementary")
  a = ap.parse_args()
  rows = []
  tmp = tempfile.mkdtemp()
  base = os.path.join(tmp, "base")
  extract(a.base, base)
  print("Original code (src/, without EL and scene loaders): %d lines\n" % cloc_code(a.cloc, [os.path.join(base, "src")]))
  print("| Step | commit time | host C++ | shaders | src/ changed | CMake | step: vk/ changed | step: src/ changed |")
  print("|---|---|---|---|---|---|---|---|")
  prev = base
  for i, (commit, name) in enumerate(STEPS):
    cur = os.path.join(tmp, "s%d" % i)
    extract(commit, cur)
    host, sh = cloc_code(a.cloc, vk_files(cur, False)), cloc_code(a.cloc, vk_files(cur, True))
    src = cloc_diff(a.cloc, os.path.join(base, "src"), os.path.join(cur, "src"))["changed"]
    dvk = cloc_diff(a.cloc, os.path.join(prev, "vk"), os.path.join(cur, "vk"))["changed"]
    dsrc = cloc_diff(a.cloc, os.path.join(prev, "src"), os.path.join(cur, "src"))["changed"]
    print("| %s | %s | %d | %d | %d | %d | %d | %d |" % (name, commit_time(commit), host, sh, src, cmake_changed(a.base, commit), dvk, dsrc))
    rows.append({"commit": commit, "name": name, "host": host, "slang": sh, "src": src, "cmake": cmake_changed(a.base, commit),
                 "step_vk": dvk, "step_src": dsrc})
    prev = cur
  print("\nShaders of the final version:\n")
  print("| File | lines |")
  print("|---|---|")
  for f in vk_files(prev, True):
    print("| %s | %d |" % (os.path.basename(f), cloc_code(a.cloc, [f])))
  for f in vk_files(prev, False):
    print("| %s | %d |" % (os.path.basename(f), cloc_code(a.cloc, [f])))
  r = variant_lines(a.cloc, prev)
  print("\nEvery variant as a separate program:\n\n| Class | " + " | ".join(v for v, _, _ in VARIANTS) + " | sum |\n|---|---|---|---|---|---|")
  for cls, vs in r["variants"].items():
    print("| %s | %s | %d |" % (cls, " | ".join("%d+%d" % tuple(x) for x in vs.values()), sum(sum(x) for x in vs.values())))
  print("\nVertexCM parts of mega-hw: " + ", ".join("%s %d" % kv for kv in r["vcm_parts_mega_hw"].items()))
  print("\nmega-hw program: Slang %d, host %d" % tuple(r["total_mega_hw"]))
  print("\n| Algorithm (mega-hw) | Slang | host C++ | total |\n|---|---|---|---|")
  for k, (sl, h) in r["algo_mega_hw"].items():
    print("| %s | %d | %d | %d |" % (k, sl, h, sl + h))
  last = rows[-1]
  r.update({"total": [last["slang"], last["host"]], "src_changed": last["src"], "cmake": last["cmake"], "steps": rows})
  ext = next(x for x in rows if x["name"].startswith("M8a"))
  r["src_changed_ext"] = ext["step_src"]
  if a.json:
    json.dump(r, open(a.json, "w"), indent=1)
  if a.tex:
    write_tex(a.tex, rows)
  shutil.rmtree(tmp)

if __name__ == "__main__":
  main()
