# SmallVCM on GPU with kernel_slicer

This is a port of [SmallVCM](https://github.com/SmallVCM/SmallVCM) to GPU with the
[kernel_slicer](https://github.com/Ray-Tracing-Systems/kernel_slicer) source-to-source translator.
SmallVCM is a small physically based CPU renderer, the reference implementation of
*vertex connection and merging* (Georgiev et al., SIGGRAPH Asia 2012). It was written for CPU only.

The goal of the port is to show how much work it takes to bring an existing CPU project to GPU with kernel_slicer.

- **All seven algorithms are ported:** eye light (EL), path tracing (PT), light tracing (LT),
  progressive photon mapping (PPM), bidirectional photon mapping (BPM), bidirectional path tracing (BPT)
  and vertex connection and merging (VCM).
- **One C++ source gives the CPU version and four GPU variants:** megakernel and wavefront, each with
  software ray tracing (BVH in a shader) and hardware ray tracing (Vulkan ray queries).
  Shaders are generated in Slang.
- **All variants produce the same images as the CPU code** for the same number of iterations: the error
  against a converged reference and the mean brightness match the CPU within Monte Carlo noise.
- **The CPU code stays an ordinary C++ program.** It is still built and debugged without a GPU, and the
  GPU code is regenerated from it.
- **Scenes with triangle meshes:** OBJ models placed in the Cornell box, and scenes in the Hydra XML
  format of [LiteScene](https://github.com/Ray-Tracing-Systems/LiteScene), with textured materials and
  many area lights.

The original SmallVCM documentation (algorithms, command line, limitations) is in [README](README).
The porting plan and the notes taken along the way are in [PORTING_PLAN.md](PORTING_PLAN.md) and
[PORTING_NOTES.md](PORTING_NOTES.md) (in Russian).

## Images

All images below are rendered on GPU by the generated code (megakernel, hardware ray tracing), 512x512.

| Box, sun (VCM) | Box, mirror ball (VCM) | Box, point light (VCM) | Box, environment (VCM) |
|:---:|:---:|:---:|:---:|
| ![](doc/images/box0_vcm.png) | ![](doc/images/box1_vcm.png) | ![](doc/images/box2_vcm.png) | ![](doc/images/box3_vcm.png) |

Scenes with triangle meshes (VCM, 512 iterations): OBJ models in the Cornell box and a Hydra XML scene with 40 area lights.

| Bunny, 144K triangles | Dragon, 871K | Buddha, 1.09M | Corridor |
|:---:|:---:|:---:|:---:|
| ![](doc/images/mesh_bunny_vcm.png) | ![](doc/images/mesh_dragon_vcm.png) | ![](doc/images/mesh_buddha_vcm.png) | ![](doc/images/corridor_vcm.png) |

All seven algorithms on the same scene, 64 iterations each, 256x256.
LT cannot see the mirror ball: it connects light paths to the camera, and a mirror has no non-specular vertex to connect.

| EL | PT | LT | PPM | BPM | BPT | VCM |
|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| ![](doc/images/algo_el.png) | ![](doc/images/algo_pt.png) | ![](doc/images/algo_lt.png) | ![](doc/images/algo_ppm.png) | ![](doc/images/algo_bpm.png) | ![](doc/images/algo_bpt.png) | ![](doc/images/algo_vcm.png) |

The images are made with `tools/render_gallery.sh`.


## Performance

CPU: AMD Ryzen AI MAX+ 395, 32 threads, OpenMP; the CPU runs the input C++ code.
GPU: AMD Radeon 8060S, the integrated GPU of the same chip, RADV driver.
Clocks were fixed with `tools/fix_clocks.sh`. Settings: 512x512, one light path and one camera path per pixel,
maximum path length 10, median of 3 runs of 64 iterations.

![Speedup over CPU, scenes with meshes](doc/images/perf_mesh.svg)

*Speedup of the GPU variants over CPU on the scenes with triangle meshes: the Stanford Bunny (144K triangles), Dragon (871K) and Buddha (1.09M) in the Cornell box, and Corridor (Hydra XML scene, 40 area lights and sky). Geometric mean over the four scenes, 512x512. Times for every scene, including the Cornell box scenes of SmallVCM, are in the tables below.*

- **Path tracing, light tracing and BPT:** the hardware megakernel is the fastest.
- **Wavefront** is 1.5-2.2 times slower than the megakernel, because of the payload traffic between kernels.
- **Merging algorithms in the box scenes (PPM, BPM, VCM):** the software megakernel is 1.2-1.5 times faster.
  It is a cache effect, not noise: the hash grid query reads the positions of light vertices at random.
  At 512x512 these positions take up to 38 MB, close to the 32 MB last-level cache of the GPU.
  At 256x256 and 1024x1024 both megakernels are equally fast (see [PORTING_NOTES.md](PORTING_NOTES.md)).
- **Scenes with large meshes:** hardware ray tracing is 2-3 times faster than the software BVH.

Time of one iteration, ms (best GPU variant in bold); raw data in [tools/perf_radeon8060s.csv](tools/perf_radeon8060s.csv):

<details><summary>Cornell box scenes</summary>

| Scene | Alg. | CPU | mega-hw | mega-sw | wave-hw | wave-sw | Speedup |
|---|---|---:|---:|---:|---:|---:|---:|
| Box, sun | EL | 1.47 | 0.12 | 0.12 | 0.11 | **0.10** | 15x |
|  | PT | 14.1 | **0.69** | 0.95 | 1.05 | 1.20 | 20x |
|  | LT | 6.83 | **0.51** | 0.69 | 0.81 | 0.93 | 13x |
|  | PPM | 38.0 | 3.42 | **2.50** | 5.32 | 5.37 | 15x |
|  | BPM | 52.8 | 7.28 | **6.16** | 10.5 | 11.0 | 9x |
|  | BPT | 29.4 | **2.58** | 3.21 | 5.45 | 5.96 | 11x |
|  | VCM | 63.5 | 9.02 | **8.82** | 12.4 | 13.2 | 7x |
| Box, mirror ball | EL | 1.46 | 0.11 | 0.12 | 0.10 | **0.10** | 15x |
|  | PT | 13.6 | **0.61** | 0.81 | 1.00 | 1.10 | 22x |
|  | LT | 11.4 | **0.56** | 0.75 | 1.01 | 1.13 | 20x |
|  | PPM | 44.0 | 4.99 | **3.33** | 7.67 | 7.43 | 13x |
|  | BPM | 59.3 | 11.4 | **9.15** | 15.3 | 16.0 | 6x |
|  | BPT | 40.8 | **3.29** | 3.97 | 7.04 | 7.56 | 12x |
|  | VCM | 77.6 | 14.5 | **12.2** | 18.4 | 20.7 | 6x |
| Box, point | EL | 1.47 | 0.14 | 0.14 | 0.12 | **0.10** | 15x |
|  | PT | 13.5 | **0.63** | 0.80 | 1.01 | 1.11 | 21x |
|  | LT | 10.3 | **0.59** | 0.70 | 1.00 | 1.09 | 18x |
|  | PPM | 42.9 | 4.97 | **3.61** | 7.84 | 7.83 | 12x |
|  | BPM | 59.1 | 13.6 | **9.45** | 16.0 | 17.0 | 6x |
|  | BPT | 39.6 | **3.32** | 3.63 | 7.21 | 7.51 | 12x |
|  | VCM | 74.9 | 18.1 | **12.2** | 18.0 | 19.6 | 6x |
| Box, env. | EL | 1.43 | 0.12 | 0.12 | **0.10** | 0.12 | 15x |
|  | PT | 12.7 | **0.68** | 0.93 | 1.07 | 1.17 | 19x |
|  | LT | 4.02 | **0.40** | 0.56 | 0.62 | 0.72 | 10x |
|  | PPM | 31.7 | 2.43 | **1.87** | 4.04 | 4.14 | 17x |
|  | BPM | 45.1 | 6.48 | **4.62** | 7.87 | 8.53 | 10x |
|  | BPT | 21.9 | **2.08** | 2.74 | 4.64 | 5.03 | 11x |
|  | VCM | 51.9 | 7.31 | **6.77** | 9.62 | 10.1 | 8x |

</details>

<details><summary>Scenes with meshes</summary>

| Scene | Alg. | CPU | mega-hw | mega-sw | wave-hw | wave-sw | Speedup |
|---|---|---:|---:|---:|---:|---:|---:|
| Bunny (144K tris) | EL | 3.07 | **0.16** | 0.35 | 0.18 | 0.30 | 20x |
|  | PT | 30.6 | **1.74** | 4.83 | 3.14 | 5.41 | 18x |
|  | LT | 19.7 | **1.43** | 3.54 | 3.25 | 5.03 | 14x |
|  | PPM | 60.8 | 6.11 | **5.97** | 9.58 | 9.65 | 10x |
|  | BPM | 81.4 | **15.3** | 16.8 | 20.0 | 22.8 | 5x |
|  | BPT | 80.3 | **9.19** | 20.6 | 14.1 | 23.7 | 9x |
|  | VCM | 124 | **22.8** | 34.6 | 27.3 | 37.7 | 5x |
| Dragon (871K) | EL | 2.74 | **0.18** | 0.33 | 0.20 | 0.31 | 15x |
|  | PT | 33.3 | **2.38** | 5.99 | 3.61 | 6.37 | 14x |
|  | LT | 25.4 | **1.86** | 4.89 | 3.77 | 6.53 | 14x |
|  | PPM | 53.9 | **6.55** | 9.03 | 10.0 | 10.7 | 8x |
|  | BPM | 81.9 | **15.2** | 24.1 | 20.1 | 25.6 | 5x |
|  | BPT | 96.0 | **9.82** | 30.6 | 14.8 | 29.2 | 10x |
|  | VCM | 135 | **24.1** | 45.1 | 29.1 | 40.5 | 6x |
| Buddha (1.09M) | EL | 3.31 | **0.21** | 0.48 | 0.22 | 0.50 | 16x |
|  | PT | 33.8 | **2.35** | 6.02 | 3.58 | 6.28 | 14x |
|  | LT | 18.6 | **1.97** | 4.14 | 3.45 | 5.58 | 9x |
|  | PPM | 55.4 | **6.65** | 9.01 | 9.03 | 10.7 | 8x |
|  | BPM | 86.0 | **15.5** | 22.6 | 20.5 | 23.8 | 6x |
|  | BPT | 88.6 | **10.1** | 27.4 | 13.8 | 26.4 | 9x |
|  | VCM | 129 | **22.5** | 41.2 | 26.3 | 37.7 | 6x |
| Corridor (40 lights) | EL | 2.32 | 0.15 | **0.12** | 0.15 | 0.14 | 19x |
|  | PT | 11.3 | **0.53** | 1.00 | 0.80 | 1.12 | 22x |
|  | LT | 8.23 | **0.46** | 0.89 | 0.74 | 1.03 | 18x |
|  | PPM | 46.7 | 7.77 | **6.95** | 8.21 | 8.40 | 7x |
|  | BPM | 66.9 | 30.5 | **23.8** | 29.6 | 31.0 | 3x |
|  | BPT | 36.6 | **2.68** | 4.22 | 4.53 | 5.98 | 14x |
|  | VCM | 82.9 | 31.8 | **24.9** | 30.5 | 33.8 | 3x |

</details>

To repeat the measurements:

```bash
sudo tools/fix_clocks.sh            # fix GPU and CPU clocks
python3 tools/perf.py --iters 64 --runs 3 --scenes 0,1,2,3,bunny,dragon,buddha,corridor --out perf.csv
python3 tools/charts.py --csv perf.csv
sudo tools/fix_clocks.sh restore
```


## Lines of code

Counted with `cloc` (code lines only), see `tools/loc.py`:

| | Lines |
|---|---:|
| Original SmallVCM (after adding CMake) | 4047 |
| Input of the translator after the port | 4469 |
| of it: shared code (scene, BSDF, lights, math) / renderers / host only | 2014 / 1159 / 1296 |
| Changed lines (modified + added + removed) | 2186 |
| Hand-written GPU glue code | 40 |
| Translator configurations (`kmake.json`) | 12 files |
| Generated code, 3 classes x 4 variants: Slang shaders / C++ Vulkan host code | 21055 / 29713 |

Estimated code of every algorithm (its own code plus shared code; host-only code is not counted):
EL 2070, PT 2255, LT 2430, PPM 2757, BPM 2757, BPT 2718, VCM 2876.

For comparison, [BDPM](https://github.com/GPU-VCM/BDPM) is a GPU port of four SmallVCM algorithms written by hand
with CUDA and OptiX (`tools/loc_bdpm.py`). It has 3877 lines: 2493 lines of device code and 1384 lines of host code.

| | BDPM (by hand) | This port |
|---|---:|---:|
| Lines written for GPU | 3877 | 2186 changed + 40 glue |
| Algorithms | 4 (PT, PM, BPM, BDPT) | 7 |
| GPU variants | 1 (OptiX) | 4 + CPU |

Per algorithm, this port has more code (PT 2255 against 1231 lines, BPT 2718 against 2232).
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
-a <algorithm>    el, pt, lt, ppm, bpm, bpt, vcm
-i <n> | -t <s>   number of iterations or seconds
-r <W>x<H>        resolution (default 512x512)
-o <file>         output, .bmp or .hdr
--obj <file.obj>  replaces the spheres of the Cornell box scene (-s) with an OBJ model
--obj-rot <deg>   rotates the OBJ model around the vertical axis (dragon 90: profile, Buddha 180: facing the camera)
--hydra <xml>     loads a scene in Hydra XML format (meshes, rectangle area lights, sky, first camera)
--gpu             renders on GPU (smallvcm_<variant> executables)
```

The program prints the time of one iteration. With `SMALLVCM_PROFILE=1`, the GPU version also prints
the time of every stage of the iteration.

### Scenes with meshes

The scenes with meshes are not stored in the repository (`scenes/` is in `.gitignore`).
Any OBJ model works with `--obj`: it is rotated from Y-up to Z-up, scaled to the box and put on the floor.
The models used for the images and timings below are the Stanford bunny, dragon and happy Buddha in OBJ format.
`--hydra` loads a scene in the Hydra / LiteScene format (`scenelib/statex_*.xml` with `.vsgf` meshes and `.image4ub` textures).
Textures are replaced by their average color, because SmallVCM materials have no textures.

```bash
./build/smallvcm -s 1 --obj scenes/bunny.obj -a vcm -i 64 -o bunny.hdr
./build/smallvcm --hydra scenes/Corridor_quad_lights_table/scenelib/statex_00001_hydra3.xml -a pt -i 64 -o corridor.hdr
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
