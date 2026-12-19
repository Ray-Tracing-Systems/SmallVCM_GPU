#!/usr/bin/env python3
"""Lines of code (cloc) of the manual Vulkan port (branch manual_vulkan), by steps of the port.

Usage: tools/loc_manual.py [--base 854b673] [--cloc cloc]
For every step commit counts:
  - new code written for GPU: host C++ (vk/*.cpp, vk/*.h) and Slang shaders (vk/shaders/*.slang);
  - changed lines of the original code (src/, cloc --diff w.r.t. the base commit; eyelight.h and the loaders of
    scenes with meshes are not counted, as in tools/loc.py of master);
  - lines of CMakeLists.txt changed w.r.t. the base;
  - the increment of the step: changed lines (modified + added + removed) of vk/ and src/ w.r.t. the previous step.
Then the shaders of the final version by file. Prints markdown tables.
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

def main():
  ap = argparse.ArgumentParser()
  ap.add_argument("--base", default="854b673")
  ap.add_argument("--cloc", default="cloc")
  a = ap.parse_args()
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
    prev = cur
  print("\nShaders of the final version:\n")
  print("| File | lines |")
  print("|---|---|")
  for f in vk_files(prev, True):
    print("| %s | %d |" % (os.path.basename(f), cloc_code(a.cloc, [f])))
  for f in vk_files(prev, False):
    print("| %s | %d |" % (os.path.basename(f), cloc_code(a.cloc, [f])))
  shutil.rmtree(tmp)

if __name__ == "__main__":
  main()
