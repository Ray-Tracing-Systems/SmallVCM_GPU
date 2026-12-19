#!/usr/bin/env python3
"""Time per iteration of the 4 variants of the manual Vulkan port and of the kernel_slicer port, median of several runs.

Usage: tools/perf_manual.py [--iters 16] [--runs 3] [--scenes 0,1,2,3,bunny,dragon,kitchen] [--algos pt,lt,...]
                            [--res 1024x1024] [--master ../SmallVCM_GPU] [--out perf_manual.csv]
Manual port: build_vk/smallvcm_vk --gpu / --gpu-sw [--wave]; kernel_slicer port: <master>/build_gpu/smallvcm_<variant> --gpu.
Scenes and their settings are the same as in tools/perf.py of master (models in <master>/scenes).
For stable results fix the clocks first: sudo <master>/tools/fix_clocks.sh
"""
import argparse, os, re, statistics, subprocess, tempfile

ROOT  = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ALGOS = ["pt", "lt", "ppm", "bpm", "bpt", "vcm"]
SCENE_RES = {"kitchen": "1280x720"}
OBJ_ARGS  = {"bunny":  [],
             "dragon": ["--obj-rot", "90",  "--obj-size", "2.2", "--obj-glass"]}

def scene_args(scene, models):
  if scene.isdigit():
    return ["-s", scene]
  if scene == "kitchen":
    return ["--hydra", os.path.join(models, "kitchen/statex_00001.xml")]
  return ["-s", "1", "--obj", os.path.join(models, scene + ".obj")] + OBJ_ARGS.get(scene, [])

def run(cmd, cwd):
  out = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, check=True).stdout
  return float(re.search(r"\(([0-9.]+) ms per iteration\)", out).group(1))

def main():
  ap = argparse.ArgumentParser()
  ap.add_argument("--iters",  type=int, default=16)
  ap.add_argument("--runs",   type=int, default=3)
  ap.add_argument("--scenes", default="0,1,2,3,bunny,dragon,kitchen")
  ap.add_argument("--algos",  default=",".join(ALGOS))
  ap.add_argument("--res",    default="1024x1024")
  ap.add_argument("--master", default=os.path.join(os.path.dirname(ROOT), "SmallVCM_GPU"))
  ap.add_argument("--out",    default="perf_manual.csv")
  a = ap.parse_args()
  vk = os.path.join(ROOT, "build_vk/smallvcm_vk")
  cols = [("manual-mega-hw",  [vk, "--gpu"],              ROOT),
          ("manual-mega-sw",  [vk, "--gpu-sw"],           ROOT),
          ("manual-wave-hw",  [vk, "--gpu", "--wave"],    ROOT),
          ("manual-wave-sw",  [vk, "--gpu-sw", "--wave"], ROOT)]
  cols += [("kslicer-" + v.replace("_", "-"), [os.path.join(a.master, "build_gpu/smallvcm_" + v), "--gpu"], a.master)
           for v in ("mega_hw", "mega_sw", "wave_hw", "wave_sw")]
  models = os.path.join(a.master, "scenes")
  img = os.path.join(tempfile.mkdtemp(), "perf.hdr")
  rows = []
  for s in a.scenes.split(","):
    for alg in a.algos.split(","):
      row = [s, alg]
      for name, cmd, cwd in cols:
        args = cmd + scene_args(s, models) + ["-a", alg, "-i", str(a.iters), "-r", SCENE_RES.get(s, a.res), "-o", img]
        row.append(statistics.median([run(args, cwd) for _ in range(a.runs)]))
      rows.append(row)
      print("%-8s %-4s " % (s, alg) + "  ".join("%s %8.3f ms" % (c[0], t) for c, t in zip(cols, row[2:])), flush=True)
      with open(a.out, "w") as f:  # rewritten after every row: partial results survive an interrupted run
        f.write("scene,algorithm," + ",".join(c[0] for c in cols) + "\n")
        for r in rows:
          f.write("%s,%s," % (r[0], r[1]) + ",".join("%.3f" % t for t in r[2:]) + "\n")

if __name__ == "__main__":
  main()
