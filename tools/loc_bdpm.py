#!/usr/bin/env python3
"""Lines of code (cloc) of BDPM, a GPU implementation of PT, PM, BPM and BDPT written by hand with CUDA + OptiX 4
(https://github.com/GPU-VCM/BDPM), for comparison with the SmallVCM port.

Usage: tools/loc_bdpm.py [--repo ../BDPM] [--tex table.tex] [--smallvcm-loc-json loc.json] [--manual-loc-json loc_manual.json]
Only the files built by VCM/optixPathTracer/CMakeLists.txt of each branch and the local headers they include are
counted; sutil, OptiX SDK and the support files of OptiX samples (VCM/cuda, used by sutil) are not counted.
PT, PM and BPM are in branch master (PT: optixPathTracer.cu; PM/BPM: two passes of photonPrePass.cu and
photonSecondPass.cu), BDPT is a separate program in branch dev-bdpt. Files equal in both branches are counted once.
Device code: .cu and headers; host code: .cpp.
--manual-loc-json adds the manual Vulkan port of SmallVCM (branch manual_vulkan, written by tools/loc_manual.py --json).
"""
import argparse, hashlib, json, os, re, subprocess, tempfile

ALGO_FILES = {  # files of every algorithm (the rest of the built files of the branch are shared)
  ("master", "PT"):     ["optixPathTracer.cu"],
  ("master", "PM/BPM"): ["photonPrePass.cu", "photonSecondPass.cu"],
}
BRANCHES = {"master": "master", "dev-bdpt": "origin/dev-bdpt"}
DIR = "VCM/optixPathTracer/"

def show(repo, rev, path):
  r = subprocess.run(["git", "-C", repo, "show", "%s:%s" % (rev, path)], capture_output=True)
  return r.stdout if r.returncode == 0 else None

def built_files(repo, rev):
  cm = show(repo, rev, DIR + "CMakeLists.txt").decode()
  m = re.search(r"OPTIX_add_sample_executable\(\s*optixPathTracer(.*?)\)", cm, re.S)
  todo, seen = [f for f in m.group(1).split()], []
  while todo:
    f = todo.pop(0)
    if f in seen or show(repo, rev, DIR + f) is None:
      continue
    seen.append(f)
    todo += re.findall(r'#\s*include\s*"([^"]+)"', show(repo, rev, DIR + f).decode(errors="replace"))
  return seen

def cloc(data, name):
  with tempfile.TemporaryDirectory() as d:
    fn = os.path.join(d, name)
    open(fn, "wb").write(data)
    out = subprocess.run(["cloc", "--json", "--quiet", "--force-lang=C++,cu", fn], capture_output=True, text=True).stdout
    return json.loads(out)["SUM"]["code"] if out.strip() else 0

def main():
  ap = argparse.ArgumentParser()
  ap.add_argument("--repo", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../BDPM"))
  ap.add_argument("--tex")
  ap.add_argument("--smallvcm-loc-json", help="per-algorithm lines of SmallVCM written by tools/loc.py --json")
  ap.add_argument("--manual-loc-json", help="per-algorithm lines of the manual Vulkan port written by tools/loc_manual.py --json")
  a = ap.parse_args()

  files, sizes = {}, {}
  for br, rev in BRANCHES.items():
    files[br] = built_files(a.repo, rev)
    for f in files[br]:
      data = show(a.repo, rev, DIR + f)
      sizes[(br, f)] = (cloc(data, f), hashlib.md5(data).hexdigest())

  def count(items):
    dev  = sum(sizes[k][0] for k in items if not k[1].endswith(".cpp"))
    host = sum(sizes[k][0] for k in items if k[1].endswith(".cpp"))
    return dev, host

  algo = {}
  own = set(f for fs in ALGO_FILES.values() for f in fs)
  shared_master = [("master", f) for f in files["master"] if f not in own]
  for (br, name), fs in ALGO_FILES.items():
    algo[name] = count([(br, f) for f in fs] + shared_master)
  algo["BDPT"] = count([("dev-bdpt", f) for f in files["dev-bdpt"]])
  # total: all built files of both branches, equal files once
  seen, items = set(), []
  for br in BRANCHES:
    for f in files[br]:
      if sizes[(br, f)][1] not in seen:
        seen.add(sizes[(br, f)][1])
        items.append((br, f))
  algo["Total"] = count(items)

  for br in BRANCHES:
    print("%s: %s" % (br, ", ".join("%s %d" % (f, sizes[(br, f)][0]) for f in files[br])))
  print("\n| Algorithm | Device (.cu, .h) | Host (.cpp) | Total |\n|---|---:|---:|---:|")
  for k, (d, h) in algo.items():
    print("| %s | %d | %d | %d |" % (k, d, h, d + h))

  if a.tex:
    ours = json.load(open(a.smallvcm_loc_json)) if a.smallvcm_loc_json else None
    man  = json.load(open(a.manual_loc_json)) if a.manual_loc_json else None
    caption = (r"\caption{\label{tab:smallvcm-bdpm} Lines of code (\texttt{cloc}) of BDPM~\cite{BDPM}, a GPU implementation of PT, "
         r"photon mapping (PM), bidirectional photon mapping (BPM) and BDPT written by hand with CUDA and OptiX 4, "
         + (r"and of the megakernel with hardware ray tracing (mega-hw) of our manual Vulkan port of SmallVCM (table~\ref{tab:smallvcm-manual}), " if man else "") +
         r"against the input code of the SmallVCM port. BDPM: device code (\texttt{.cu} and headers) "
         r"and host code; PT, PM and BPM are one program (PM and BPM share the photon pass and the gathering pass), BDPT is a "
         r"separate program; OptiX, its sample framework \texttt{sutil} and support files of the samples are not counted. "
         + (r"Manual: Slang shaders and host C++ code with Vulkan of one variant (mega-hw, the code of other variants removed, "
            r"as in table~\ref{tab:smallvcm-gen}); the code of an algorithm is the shared code (scene, BSDF, lights, sampling, "
            r"ray queries, Vulkan infrastructure) and the code of the features it uses, as for SmallVCM; the host code of the "
            r"five \texttt{VertexCM} algorithms (one class) is counted in full for each of them. " if man else "") +
         r"SmallVCM: own code of the renderer and shared code, host-only code (%d lines) is counted in the total only; the eye light preview mode and the loaders of scenes with meshes are not counted. "
         r"Written for GPU: BDPM is written for GPU from scratch (starting from an OptiX SDK sample); "
         + (r"the manual port (all 4 variants) is new code + lines changed in the original CPU code, which remains the CPU version and supplies the scene on the host; " if man else "") +
         r"for SmallVCM, lines changed "
         r"in the CPU code (table~\ref{tab:smallvcm-loc}) + hand-written glue code of the GPU version.}") % (ours["host_only"] if ours else 0)
    ncol = "|l|r|r|r||r|r|r||r|" if man else "|l|r|r|r||r|"
    L = ["% generated by SmallVCM_GPU/tools/loc_bdpm.py; do not edit by hand", r"\begin{table}[h]", r"\centering", caption,
         r"\setlength{\tabcolsep}{%s}" % ("1.6pt" if man else "3pt"), r"\begin{tabular}{%s}" % ncol, r"\hline"]
    if man:
      L += [r" & \multicolumn{3}{c||}{BDPM (CUDA, OptiX)} & \multicolumn{3}{c||}{Manual, mega-hw} & Ours \\", r"\hline",
            r"Algorithm & Dev. & Host & Total & Slang & Host & Total & Input \\", r"\hline"]
    else:
      L += [r" & \multicolumn{3}{c||}{BDPM (CUDA + OptiX, by hand)} & SmallVCM \\", r"\hline",
            r"Algorithm & Device & Host & Total & Input \\", r"\hline"]
    ourAlgo = ours["algo"] if ours else {}
    rows = [("PT", "PT", "PT"), ("PM/BPM", "PM/BPM", "PPM, BPM"), ("BDPT", "BDPT", "BPT")]
    def manual(keys):
      if not man:
        return ""
      vals = [tuple(man["algo_mega_hw"][k.strip()]) for k in keys.split(",")] if keys else [tuple(man["total_mega_hw"])]
      assert len(set(vals)) == 1
      sl, h = vals[0]
      return " & %d & %d & %d" % (sl, h, sl + h)
    for key, label, ourKeys in rows:
      d, h = algo[key]
      o = "/".join(str(ourAlgo[k.strip()]) for k in ourKeys.split(",")) if ours else "-"
      if ours and len(set(ourAlgo[k.strip()] for k in ourKeys.split(","))) == 1:
        o = str(ourAlgo[ourKeys.split(",")[0].strip()])
      L += [r"%s & %d & %d & %d%s & %s \\" % (label, d, h, d + h, manual(ourKeys), o), r"\hline"]
    d, h = algo["Total"]
    mcol = lambda text: (r" & \multicolumn{3}{c||}{%s}" % text) if man else ""
    L += [r"Total & %d & %d & %d%s & %s \\" % (d, h, d + h, manual(""), ours["total"] if ours else "-"),
          r"\hline", r"Written for GPU & \multicolumn{3}{c||}{%d (all code)}%s & %s \\" % (d + h,
            mcol("%d + %d" % (man["total"][0] + man["total"][1], man["src_changed"])) if man else "",
            ("%d + %d" % (ours["changed"], ours["glue"])) if ours else "-"),
          r"\hline", r"Algorithms & \multicolumn{3}{c||}{4 (PT, PM, BPM, BDPT)}%s & 6 \\" % mcol("6"), r"\hline",
          r"GPU variants & \multicolumn{3}{c||}{1 (OptiX)}%s & 4 + CPU \\" % mcol("1 of 4"), r"\hline", r"\end{tabular}", r"\end{table}", ""]
    with open(a.tex, "w") as f:
      f.write("\n".join(L))

if __name__ == "__main__":
  main()
