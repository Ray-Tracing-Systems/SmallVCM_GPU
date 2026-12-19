#!/usr/bin/env python3
"""Changed lines (cloc --diff --ignore-whitespace: modified + added + removed) of the changes of the effort experiment (EFFORT_EXPERIMENT.md)
in both ports, by parts of the code.

Usage: tools/loc_changes.py [--json out.json] [--tex table.tex]
The commits are in this repository: branch exp_kslicer (port with kernel_slicer) and branch exp_manual (manual port).
Parts:
  kernel_slicer port: input code translated to shaders (src/*.h except host-only), host-only code (config.h, smallvcm.cpp),
                      build and variant configs (gpu/, CMakeLists.txt; a new config copied from a config of another
                      variant is counted as the difference with that config)
  manual port: original CPU code of the algorithms (src/*.h except host-only), host-only code (config.h, smallvcm.cpp),
               Slang shaders (vk/shaders), host C++ with Vulkan (vk/*.cpp, vk/*.h), build (CMakeLists.txt)
"""
import argparse, json, os, subprocess, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CHANGES = [("A1", "Oren-Nayar diffuse reflectance", "f8749cb", "6fe27ec"),
           ("A2", "spot light",                     "6493a95", "038c829"),
           ("A3", "normal of the first hit (AOV)",  "a2dcf3e", "d0f78f7"),
           ("C",  "PT megakernel with persistent threads", "ab7fcf4", "6c333b2")]
COPIED_VARIANTS = {"mega_hw_p": "mega_hw", "mega_sw_p": "mega_sw"} # new variant folder -> folder its configs are copied from
HOST_ONLY = ["config.h", "smallvcm.cpp"]

def files_of(commit, prefix):
  out = subprocess.run(["git", "-C", ROOT, "diff", "--name-only", commit + "^", commit, "--", prefix], capture_output=True, text=True, check=True).stdout
  return [f for f in out.split() if f]

def extract(commit, paths, dst):
  os.makedirs(dst, exist_ok=True)
  for p in paths:
    r = subprocess.run(["git", "-C", ROOT, "show", "%s:%s" % (commit, p)], capture_output=True)
    if r.returncode == 0:
      fn = os.path.join(dst, p.replace("/", "__"))
      open(fn, "wb").write(r.stdout)

def cloc_diff(a, b):
  out = subprocess.run(["cloc", "--diff", "--json", "--quiet", "--ignore-whitespace", "--force-lang=C++,slang", "--force-lang=C++,h", a, b],
                       capture_output=True, text=True, check=True).stdout
  s = json.loads(out)
  return sum(s[k]["SUM"]["code"] if "SUM" in s[k] else sum(v["code"] for v in s[k].values()) for k in ("modified", "added", "removed"))

def changed(commit, paths):
  if not paths:
    return 0
  with tempfile.TemporaryDirectory() as d:
    extract(commit + "^", paths, os.path.join(d, "a"))
    extract(commit, paths, os.path.join(d, "b"))
    return cloc_diff(os.path.join(d, "a"), os.path.join(d, "b"))

def exists(commit, path):
  return subprocess.run(["git", "-C", ROOT, "cat-file", "-e", "%s:%s" % (commit, path)], capture_output=True).returncode == 0

def copied_from(path):
  parts = path.split("/")
  if len(parts) > 2 and parts[0] == "gpu" and parts[1] in COPIED_VARIANTS:
    return "/".join([parts[0], COPIED_VARIANTS[parts[1]]] + parts[2:])
  return None

def changed_configs(commit, paths):
  """Lines of build files; a new file copied from a config of another variant: the difference with that config."""
  total = 0
  for p in paths:
    src = copied_from(p)
    if src is None or exists(commit + "^", p) or not exists(commit + "^", src):
      total += changed(commit, [p])
      continue
    with tempfile.TemporaryDirectory() as d:
      for c, path, sub in ((commit + "^", src, "a"), (commit, p, "b")):
        os.makedirs(os.path.join(d, sub))
        data = subprocess.run(["git", "-C", ROOT, "show", "%s:%s" % (c, path)], capture_output=True, check=True).stdout
        open(os.path.join(d, sub, p.replace("/", "__")), "wb").write(data)
      total += cloc_diff(os.path.join(d, "a"), os.path.join(d, "b"))
  return total

def parts_kslicer(commit):
  fs = files_of(commit, "src")
  host = [f for f in fs if os.path.basename(f) in HOST_ONLY]
  cfg = files_of(commit, "gpu") + files_of(commit, "CMakeLists.txt")
  return {"input (translated)": changed(commit, [f for f in fs if f not in host]), "input (host-only)": changed(commit, host),
          "build and configs": changed_configs(commit, cfg), "files": len(fs) + len(cfg)}

def parts_manual(commit):
  src = files_of(commit, "src")
  host = [f for f in src if os.path.basename(f) in HOST_ONLY]
  sh = files_of(commit, "vk/shaders")
  vk = [f for f in files_of(commit, "vk") if f not in sh]
  cm = files_of(commit, "CMakeLists.txt")
  return {"CPU code (algorithms)": changed(commit, [f for f in src if f not in host]), "CPU code (host-only)": changed(commit, host),
          "Slang": changed(commit, sh), "host C++ (Vulkan)": changed(commit, vk), "build": changed(commit, cm),
          "files": len(src) + len(sh) + len(vk) + len(cm)}

LABELS = {"A1": "A1: Oren--Nayar BRDF", "A2": "A2: spot light", "A3": "A3: new output", "C": "C: new variant"}

def tex(res, path):
  """Table of the supplementary: lines of every change in our port and in the manual port (CPU and GPU parts), ratio."""
  def row(label, k, m, bold=False):
    kt = sum(v for p, v in k.items() if p != "files")
    mc = m["CPU code (algorithms)"]
    mt = sum(v for p, v in m.items() if p != "files")
    f = (lambda x: r"\textbf{%s}" % x) if bold else (lambda x: x)
    return [r"%s & %s & %d & %d & %s & %s \\" % (f(label), f(kt), mc, mt - mc, f(mt), f("%.2f" % (mt / kt))), r"\hline"]
  L = ["% generated by SmallVCM_GPU/tools/loc_changes.py (branch exp_manual); do not edit by hand", r"\begin{table}[h]", r"\centering",
       r"\caption{\label{tab:smallvcm-changes} Lines changed (\texttt{cloc --diff}) by the same changes in our port and in the "
       r"manual Vulkan port. Manual: changes of the CPU code (CPU) and of the GPU code (GPU: Slang, Vulkan host code, options).}",
       r"\setlength{\tabcolsep}{3pt}", r"\begin{tabular}{|l|r||r|r|r||r|}", r"\hline",
       r" & Ours & \multicolumn{3}{c||}{Manual} & Manual/ \\",
       r"Change & total & CPU & GPU & total & Ours \\", r"\hline"]
  sumk, summ = {}, {}
  for r in res:
    if r["key"] == "C":
      L += row("Sum A1--A3", sumk, summ, True)
    L += row(LABELS[r["key"]], r["kslicer"], r["manual"])
    if r["key"] != "C":
      for d, src in ((sumk, r["kslicer"]), (summ, r["manual"])):
        for p, v in src.items():
          if p != "files":
            d[p] = d.get(p, 0) + v
  L += [r"\end{tabular}", r"\end{table}"]
  open(path, "w").write("\n".join(L) + "\n")

def main():
  ap = argparse.ArgumentParser()
  ap.add_argument("--json")
  ap.add_argument("--tex", help="write the LaTeX table of the supplementary to this file")
  a = ap.parse_args()
  res = []
  for key, name, kc, mc in CHANGES:
    k, m = parts_kslicer(kc), parts_manual(mc)
    res.append({"key": key, "name": name, "kslicer": k, "manual": m})
    ktot = sum(v for p, v in k.items() if p != "files")
    mtot = sum(v for p, v in m.items() if p != "files")
    print("%s %s\n  kernel_slicer: %s -> %d lines\n  manual:        %s -> %d lines" % (key, name, k, ktot, m, mtot))
  if a.json:
    json.dump(res, open(a.json, "w"), indent=1)
  if a.tex:
    tex(res, a.tex)

if __name__ == "__main__":
  main()
