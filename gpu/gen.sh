#!/bin/bash
# Generates GPU code of SmallVCM with kernel_slicer (Slang back-end) and compiles shaders.
# Usage: gpu/gen.sh [variants=all] [classes=all]
#   variants: mega_hw mega_sw wave_hw wave_sw (megakernel/wavefront x hardware/software ray tracing),
#             mega_hw_p mega_sw_p (megakernels with persistent threads in PT)
#   classes : eyelight pathtracer vertexcm
# KSLICER_DIR (default ../kernel_slicer, relative to the repository) must contain built cmake-build-release/kslicer.
# Generated code is not stored in the repository (see .gitignore): only gpu/<variant>/<class>/kmake.json and stubs.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
KSLICER_DIR=$(cd "${KSLICER_DIR:-$ROOT/../kernel_slicer}" && pwd)
KSLICER=${KSLICER:-$KSLICER_DIR/cmake-build-release/kslicer}
VARIANTS=${1:-"mega_hw mega_sw wave_hw wave_sw mega_hw_p mega_sw_p"}
CLASSES=${2:-"eyelight pathtracer vertexcm"}

for v in $VARIANTS; do
  for c in $CLASSES; do
    D=$ROOT/gpu/$v/$c
    (cd $D && rm -rf *_generated* include shaders_generated *_temp.cpp)
    echo "== $v/$c"
    if ! (cd $KSLICER_DIR && $KSLICER -selfdir $KSLICER_DIR -config $D/kmake.json > $D/gen.log 2>&1); then
      echo "kslicer failed, see $D/gen.log"; exit 1
    fi
    (cd $D/shaders_generated && bash build_slang.sh)
  done
done
