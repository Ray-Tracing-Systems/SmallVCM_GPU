# SmallVCM on GPU with kernel_slicer

This is a port of [SmallVCM](https://github.com/SmallVCM/SmallVCM) to GPU with the
[kernel_slicer](https://github.com/Ray-Tracing-Systems/kernel_slicer) source-to-source translator.
SmallVCM is a small physically based CPU renderer, the reference implementation of
*vertex connection and merging* (Georgiev et al., SIGGRAPH Asia 2012). It was written for CPU only.

The goal of the port is to show how much work it takes to bring an existing CPU project to GPU with kernel_slicer.

- **All six algorithms are ported:** path tracing (PT), light tracing (LT),
  progressive photon mapping (PPM), bidirectional photon mapping (BPM), bidirectional path tracing (BPT)
  and vertex connection and merging (VCM). The eye light preview mode (EL) is ported too, but it is not
  counted or measured.
- **One C++ source gives the CPU version and four GPU variants:** megakernel and wavefront, each with
  software ray tracing (BVH in a shader) and hardware ray tracing (Vulkan ray queries).
  Shaders are generated in Slang.
- **All variants produce the same images as the CPU code** for the same number of iterations: the error
  against a converged reference and the mean brightness match the CPU within Monte Carlo noise.
- **The CPU code stays an ordinary C++ program.** It is still built and debugged without a GPU, and the
  GPU code is regenerated from it.
- **Scenes with triangle meshes:** OBJ models placed in the Cornell box, and scenes in the Hydra XML
  format of [LiteScene](https://github.com/Ray-Tracing-Systems/LiteScene), such as the Country Kitchen
  (1.44M triangles). This is an illustrative extension: it adds features to SmallVCM and is not counted in the
  lines of code of the port.

The original SmallVCM documentation (algorithms, command line, limitations) is in [README](README).
The porting plan and the notes taken along the way are in [PORTING_PLAN.md](PORTING_PLAN.md) and
[PORTING_NOTES.md](PORTING_NOTES.md) (in Russian).

## Images

All images below are rendered on GPU by the generated code (VCM, megakernel, hardware ray tracing).

| Box, sun | Box, mirror ball | Box, point light | Box, environment |
|:---:|:---:|:---:|:---:|
| ![](doc/images/box0_vcm.jpg) | ![](doc/images/box1_vcm.jpg) | ![](doc/images/box2_vcm.jpg) | ![](doc/images/box3_vcm.jpg) |

Scenes with triangle meshes: OBJ models in the Cornell box (1024x1024) and the Country Kitchen
(Hydra XML, 1280x720; scene by Jay-Artist, CC BY 3.0, from the collection of Benedikt Bitterli).

| Bunny, 144K triangles | Glass dragon, 871K |
|:---:|:---:|
| ![](doc/images/mesh_bunny_vcm.jpg) | ![](doc/images/mesh_dragon_vcm.jpg) |

![Country Kitchen, 1.44M triangles](doc/images/kitchen_vcm.jpg)

The six algorithms on the same scene, 64 iterations each, 512x512.
LT cannot see the mirror ball: it connects light paths to the camera, and a mirror has no non-specular vertex to connect.

| PT | LT | PPM | BPM | BPT | VCM |
|:---:|:---:|:---:|:---:|:---:|:---:|
| ![](doc/images/algo_pt.png) | ![](doc/images/algo_lt.png) | ![](doc/images/algo_ppm.png) | ![](doc/images/algo_bpm.png) | ![](doc/images/algo_bpt.png) | ![](doc/images/algo_vcm.png) |

The images are made with `tools/render_gallery.sh`.


## Performance

CPU: AMD Ryzen AI MAX+ 395, 32 threads, OpenMP; the CPU runs the input C++ code.
GPU: AMD Radeon 8060S, the integrated GPU of the same chip, RADV driver.
Clocks were fixed with `tools/fix_clocks.sh`. Settings: 1024x1024 (the kitchen 1280x720), one light path and one
camera path per pixel, maximum path length 10, median of 3 runs of 16 iterations.

![Speedup over CPU, scenes with meshes](doc/images/perf_mesh.svg)

*Speedup of the GPU variants over CPU on the scenes with triangle meshes: the Stanford Bunny (144K triangles, glossy) and glass Dragon (871K) in the Cornell box, and the Country Kitchen (1.44M triangles, 1280x720). Geometric mean over the three scenes. Times for every scene, including the Cornell box scenes of SmallVCM, are in the tables below.*

- **Path tracing, light tracing and BPT:** the hardware megakernel is the fastest, 8-27 times faster than CPU.
- **Wavefront** is 1.4-6 times slower than the megakernel on these algorithms, because of the payload traffic of
  a million paths between kernels. On BPM and VCM, whose paths are long and diverge, it nearly catches up.
- **Algorithms with vertex merging (PPM, BPM, VCM)** are only 2-7 times faster than CPU. The hash grid query is
  a loop of dependent random memory reads, and the integrated GPU shares its memory with the CPU.
- **Scenes with large meshes:** hardware ray tracing is 2.3-3.3 times faster than the software BVH.
- **Cache effect:** at 512x512, the software megakernel was 1.2-3.6 times faster on merging. The light vertex
  positions took up to 38 MB, close to the 32 MB last-level cache of the GPU. At 1024x1024 both megakernels are
  equally fast (see [PORTING_NOTES.md](PORTING_NOTES.md)).

Time of one iteration, ms (best GPU variant in bold); raw data in [tools/perf_radeon8060s.csv](tools/perf_radeon8060s.csv):

<!-- perf tables: generated by tools/charts.py --readme README.md -->
<details><summary>Cornell box scenes</summary>

| Scene | Alg. | CPU | mega-hw | mega-sw | wave-hw | wave-sw | Speedup |
|---|---|---:|---:|---:|---:|---:|---:|
| Box, sun | PT | 58.2 | **2.37** | 3.44 | 10.7 | 10.9 | 25x |
|  | LT | 28.6 | **1.75** | 2.51 | 7.49 | 7.87 | 16x |
|  | PPM | 113 | 26.5 | **25.5** | 39.0 | 39.7 | 4x |
|  | BPM | 221 | **103** | 103 | 118 | 119 | 2x |
|  | BPT | 112 | **9.23** | 13.0 | 28.8 | 30.4 | 12x |
|  | VCM | 266 | 115 | **113** | 128 | 123 | 2x |
| Box, mirror ball | PT | 57.3 | **2.15** | 3.15 | 10.1 | 10.2 | 27x |
|  | LT | 51.1 | **1.91** | 2.71 | 11.3 | 11.6 | 27x |
|  | PPM | 150 | 55.7 | **52.3** | 71.2 | 69.7 | 3x |
|  | BPM | 324 | 196 | **193** | 216 | 216 | 2x |
|  | BPT | 149 | **12.1** | 16.2 | 35.6 | 37.2 | 12x |
|  | VCM | 385 | 203 | **199** | 232 | 217 | 2x |
| Box, point | PT | 60.1 | **2.33** | 3.09 | 10.6 | 11.0 | 26x |
|  | LT | 49.8 | **1.96** | 2.67 | 10.8 | 11.0 | 25x |
|  | PPM | 158 | 50.8 | **49.8** | 68.2 | 68.5 | 3x |
|  | BPM | 313 | 181 | **181** | 202 | 201 | 2x |
|  | BPT | 149 | **12.3** | 15.3 | 36.0 | 36.9 | 12x |
|  | VCM | 367 | **187** | 188 | 215 | 210 | 2x |
| Box, env. | PT | 61.9 | **2.49** | 3.58 | 10.7 | 10.8 | 25x |
|  | LT | 16.9 | **1.31** | 2.01 | 4.87 | 5.17 | 13x |
|  | PPM | 89.1 | **16.4** | 16.6 | 27.0 | 25.4 | 5x |
|  | BPM | 176 | 73.3 | **69.4** | 81.3 | 82.3 | 3x |
|  | BPT | 97.8 | **7.39** | 10.6 | 23.9 | 25.2 | 13x |
|  | VCM | 199 | 76.6 | **76.4** | 85.5 | 87.5 | 3x |

</details>

<details><summary>Scenes with meshes</summary>

| Scene | Alg. | CPU | mega-hw | mega-sw | wave-hw | wave-sw | Speedup |
|---|---|---:|---:|---:|---:|---:|---:|
| Bunny (144K tris) | PT | 106 | **6.56** | 17.4 | 13.5 | 19.9 | 16x |
|  | LT | 89.0 | **6.18** | 14.5 | 14.7 | 20.4 | 14x |
|  | PPM | 181 | **55.6** | 59.4 | 74.4 | 75.2 | 3x |
|  | BPM | 418 | **203** | 230 | 247 | 243 | 2x |
|  | BPT | 299 | **36.0** | 85.3 | 52.8 | 89.3 | 8x |
|  | VCM | 596 | **218** | 271 | 252 | 265 | 3x |
| Glass dragon (871K) | PT | 313 | **15.3** | 49.0 | 22.8 | 40.3 | 21x |
|  | LT | 218 | **13.3** | 40.4 | 23.1 | 40.1 | 16x |
|  | PPM | 435 | **63.6** | 112 | 82.4 | 110 | 7x |
|  | BPM | 711 | **179** | 265 | 201 | 243 | 4x |
|  | BPT | 627 | **50.2** | 163 | 67.7 | 133 | 12x |
|  | VCM | 876 | **191** | 306 | 217 | 275 | 5x |
| Kitchen (1.44M, 1280x720) | PT | 115 | **7.19** | 17.5 | 12.5 | 17.6 | 16x |
|  | LT | 118 | **6.98** | 16.8 | 13.0 | 19.3 | 17x |
|  | PPM | 295 | **42.0** | 53.1 | 54.7 | 61.0 | 7x |
|  | BPM | 638 | **204** | 235 | 215 | 211 | 3x |
|  | BPT | 315 | **32.5** | 82.3 | 44.4 | 78.3 | 10x |
|  | VCM | 780 | 229 | 297 | **226** | 252 | 3x |

</details>
<!-- end of perf tables -->

To repeat the measurements:

```bash
sudo tools/fix_clocks.sh            # fix GPU and CPU clocks
python3 tools/perf.py --iters 16 --runs 3 --res 1024x1024 --scenes 0,1,2,3,bunny,dragon,kitchen --out perf.csv
python3 tools/charts.py --csv perf.csv
sudo tools/fix_clocks.sh restore
```


## Lines of code

Counted with `cloc` (code lines only), see `tools/loc.py`. The eye light preview mode (EL) and the loaders of
scenes with meshes (`src/scene_loaders.h`) are not counted.

| | Lines |
|---|---:|
| Original SmallVCM (after adding CMake) | 4002 |
| Input of the translator after the port | 4181 |
| of it: shared code (scene, BSDF, lights, math) / renderers / host only | 2018 / 1103 / 1060 |
| Changed lines (modified + added + removed) | 1905 |
| Hand-written GPU glue code | 30 |
| Translator configurations (`kmake.json`) | 8 files |
| Generated code, 2 classes x 4 variants: Slang shaders / C++ Vulkan host code | 18111 / 23679 |

Estimated code of every algorithm (its own code plus shared code; host-only code is not counted):
PT 2259, LT 2434, PPM 2761, BPM 2761, BPT 2722, VCM 2880.

For comparison, [BDPM](https://github.com/GPU-VCM/BDPM) is a GPU port of four SmallVCM algorithms written by hand
with CUDA and OptiX (`tools/loc_bdpm.py`). It has 3877 lines: 2493 lines of device code and 1384 lines of host code.

| | BDPM (by hand) | This port |
|---|---:|---:|
| Lines written for GPU | 3877 | 1905 changed + 30 glue |
| Algorithms | 4 (PT, PM, BPM, BDPT) | 6 |
| GPU variants | 1 (OptiX) | 4 + CPU |

Per algorithm, this port has more code (PT 2259 against 1231 lines, BPT 2722 against 2232).
SmallVCM is a more complete renderer: it has four light types, glass and mirrors, spheres, and a progressive radius.
BDPM also takes some code from the OptiX SDK, which is not counted.


## Building

### 1. CPU version

The CPU version needs a C++17 compiler and OpenMP (Linux, g++ or clang++).

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/smallvcm -s 1 -a vcm -i 64 -o vcm.hdr
```

### 2. kernel_slicer

You need kernel_slicer from the branch `smallvcm_port`, which contains the fixes made for this port.
Put it next to this repository (`../kernel_slicer`), or point `KSLICER_DIR` to it.

```bash
git clone -b smallvcm_port https://github.com/Ray-Tracing-Systems/kernel_slicer.git ../kernel_slicer
```

Build `kslicer` in `../kernel_slicer/cmake-build-release` as described in its
[doc/build.md](https://github.com/Ray-Tracing-Systems/kernel_slicer/blob/master/doc/build.md).
You also need the Vulkan SDK with `slangc` in `PATH`.

### 3. Generating GPU code

```bash
gpu/gen.sh                       # all 4 variants x 3 classes
gpu/gen.sh "mega_hw wave_sw"     # only some variants
gpu/gen.sh mega_hw vertexcm      # one variant of one class
```

For every variant (`mega_hw`, `mega_sw`, `wave_hw`, `wave_sw`) and every renderer class
(`eyelight`, `pathtracer`, `vertexcm`), the script runs kslicer with the configuration
`gpu/<variant>/<class>/kmake.json` and compiles the generated Slang shaders.
The translator log is written to `gpu/<variant>/<class>/gen.log`.

Generated code is not stored in the repository. Only the configurations and the hand-written glue code
are stored: [gpu/gpu_renderer.cpp](gpu/gpu_renderer.cpp) creates the generated classes, about 40 lines.

A configuration is short. For example, the megakernel with hardware ray tracing for `VertexCM`:

```json
{
  "mainClass": "VertexCM",
  "baseClasses": ["AbstractRenderer", "Scene"],
  "options": { "-shaderCC": "slang", "-megakernel": 1, "-bothrt": 1,
               "-shaderFolderPrefix": "gpu/mega_hw/vertexcm/" },
  "source": ["vertexcm.cpp"],
  "includeProcess": ["../../../src", "../../../../kernel_slicer/apps/RayTracing"],
  "includeIgnore":  ["../../../../kernel_slicer/apps/LiteMath"],
  "defines": { "KERNEL_SLICER": "" }
}
```

Software ray tracing variants (`*_sw`) replace `-bothrt` with the composition
`"composClasses": [{"interface": "ISceneObject", "implementation": "BVH2CommonRT"}]` and add the BVH source
(`BVH2CommonRT.cpp`). Wavefront variants (`wave_*`) set `-megakernel 0`.

### 4. GPU version

```bash
cmake -B build_gpu -DCMAKE_BUILD_TYPE=Release -DSMALLVCM_GPU=ON
cmake --build build_gpu -j
./build_gpu/smallvcm_mega_hw --gpu -s 1 -a vcm -i 64 -o vcm_gpu.hdr
```

Every variant is its own executable `smallvcm_<variant>`. The executable also contains the CPU code:
without `--gpu` it renders on CPU. Use `-DSMALLVCM_GPU_VARIANTS="mega_hw;mega_sw"` to build only some variants.

## Running

```
-s <0..3>         Cornell box scene: 0 sun, 1 mirror ball + area light, 2 point light, 3 environment light
-a <algorithm>    pt, lt, ppm, bpm, bpt, vcm (and el, the eye light preview)
-i <n> | -t <s>   number of iterations or seconds
-r <W>x<H>        resolution (default 512x512)
-o <file>         output, .bmp or .hdr
--obj <file.obj>  replaces the spheres of the Cornell box scene (-s) with an OBJ model
--obj-rot <deg>   rotates the OBJ model around the vertical axis (dragon 90: profile)
--obj-size <s>    largest extent of the OBJ model, the box is 2.56 wide (default 1.6)
--obj-glass       glass material of the OBJ model (default glossy white)
--hydra <xml>     loads a scene in Hydra XML format (meshes, rectangle area lights, sky, first camera)
--gpu             renders on GPU (smallvcm_<variant> executables)
```

The program prints the time of one iteration. With `SMALLVCM_PROFILE=1`, the GPU version also prints
the time of every stage of the iteration.

### Scenes with meshes

The scenes with meshes are not stored in the repository (`scenes/` is in `.gitignore`).
Any OBJ model works with `--obj`: it is rotated from Y-up to Z-up, scaled to the box and put on the floor.
The models used for the images and timings are the Stanford bunny and dragon in OBJ format;
the dragon is glass and scaled to the box (`--obj-rot 90 --obj-size 2.2 --obj-glass`, see `OBJ_ARGS` in tools/perf.py).
The kitchen is the scene of [Benedikt Bitterli's collection](https://benedikt-bitterli.me/resources/) (by Jay-Artist, CC BY 3.0)
converted to the Hydra format.
`--hydra` loads a scene in the Hydra / LiteScene format (`statex_*.xml` with `.vsgf` meshes and textures).
The materials are mapped to the materials of SmallVCM (diffuse + Phong, mirror, glass): plastic, rough conductor,
dielectric and the Hydra material. Opaque surfaces are two-sided, because the meshes of such scenes are not oriented.
Textures are replaced by their average color, because SmallVCM materials have no textures.

```bash
./build/smallvcm -s 1 --obj scenes/bunny.obj -a vcm -i 64 -o bunny.hdr
./build/smallvcm --hydra scenes/kitchen/statex_00001.xml -r 1280x720 -a vcm -i 64 -o kitchen.hdr
```

## Tools

| Script | What it does |
|---|---|
| [tools/render_refs.sh](tools/render_refs.sh) | renders references of all scenes with the original code |
| [tools/check.sh](tools/check.sh) | renders all 28 scenes and algorithms with a binary and compares the error with the original code: `tools/check.sh ./build_gpu/smallvcm_mega_hw out_mega_hw refs 16 --gpu` |
| [tools/compare.py](tools/compare.py) | RMSE, relative MSE and mean ratio of two `.hdr` images |
| [tools/perf.py](tools/perf.py) | measures the time per iteration of CPU and all GPU variants, writes CSV and LaTeX tables |
| [tools/fix_clocks.sh](tools/fix_clocks.sh) | fixes the clock of an AMD GPU and the CPU governor for stable timings (`sudo tools/fix_clocks.sh`, then `sudo tools/fix_clocks.sh restore`) |
| [tools/charts.py](tools/charts.py) | draws the performance charts of this README from the CSV |
| [tools/loc.py](tools/loc.py) | counts lines of code with `cloc`: original, final, changed by steps, per algorithm, generated |
| [tools/loc_bdpm.py](tools/loc_bdpm.py) | counts lines of code of [BDPM](https://github.com/GPU-VCM/BDPM), a GPU port written by hand |
| [tools/hdr2png.py](tools/hdr2png.py) | converts `.hdr` to `.png` |

## What was changed

The port was done in steps. After each step the CPU version works and is checked against the original images.
Each step is one commit.

1. **LiteMath vectors and a small random number generator.** SmallVCM's own vector templates became LiteMath
   `float3`, and member functions of vectors became free functions. `std::mt19937_64` (2.5 KB of state)
   became the TEA generator that SmallVCM already had.
2. **Plain data and parallel paths.**
   - Virtual lights and geometry became a light type and a `switch`.
   - Triangles are intersected with kernel_slicer's `ISceneObject`.
   - One renderer processes all paths of an iteration in parallel, instead of one renderer per OpenMP thread.
     The framebuffer is accumulated with atomics.
   - Path loops became control functions with kernels.
   - Light vertices are stored in fixed slots per path.
   - The hash grid for merging is built with kernels: bounding box reduction, counting, `std::exclusive_scan`, filling.
3. **Host-only code hidden from the translator** (`#ifndef KERNEL_SLICER`); kernel loops written in canonical form.
4. **GPU generation.** `bool` fields in buffers became `uint`; paths are terminated with ray flags in the
   payload, as in HydraCore3; `--gpu` option.
5. **After the port.**
   - A compact array of light vertex positions for the hash grid makes merging 2-4 times faster on GPU.
   - Loaders of OBJ and Hydra scenes were added (host code only).

kernel_slicer did not need new patterns for SmallVCM. Everything it uses was already supported:
control functions with kernels, kernel loops over arrays, reductions, atomics, `std::exclusive_scan`,
`ISceneObject` with software and hardware ray tracing, megakernel and wavefront.
The changes in the translator (branch `smallvcm_port`, about 500 lines, tests 106-111) are technical:
- C++ syntax in kernels: `class` with access specifiers, `const T&` locals, qualified enumerators,
  direct initialization, `LiteMath::min/max` in reductions, optional output pointers;
- extraction of code to shaders: kernels in headers, free functions called from struct methods,
  skipping struct methods that kernels do not reach;
- data layout: scalar layout of the uniform buffer for struct members;
- host code and build: config defines in shaders, `printf`, qualified constructor parameter types.

## License

SmallVCM is distributed under the MIT license, see [LICENSE](LICENSE).
