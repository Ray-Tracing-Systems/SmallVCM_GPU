#!/bin/bash
# Renders the images of README.md on GPU and converts them to PNG in doc/images.
# Usage: tools/render_gallery.sh [binary=build_gpu/smallvcm_mega_hw] [scenes dir=scenes]
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-$ROOT/build_gpu/smallvcm_mega_hw}
SCENES=${2:-$ROOT/scenes}
OUT=$ROOT/doc/images
TMP=$(mktemp -d)
mkdir -p $OUT

render() {  # name exposure args...
  local name=$1 exposure=$2; shift 2
  $BIN --gpu "$@" -o $TMP/$name.hdr | grep "done in" | sed "s/^/$name: /"
  python3 $ROOT/tools/hdr2png.py $TMP/$name.hdr $OUT/$name.png --exposure $exposure
}

# four Cornell box scenes of SmallVCM, VCM
for s in 0 1 2 3; do
  render box${s}_vcm 1.0 -s $s -a vcm -i 1024
done
# all seven algorithms on scene 1 with the same number of iterations
for a in el pt lt ppm bpm bpt vcm; do
  render algo_$a 1.0 -s 1 -a $a -i 64 -r 256x256
done
# scenes with triangle meshes
# rotation around the vertical axis: dragon in profile, Buddha facing the camera
for m in bunny:0 dragon:90 buddha:180; do
  name=${m%:*}; rot=${m#*:}
  [ -f $SCENES/$name.obj ] && render mesh_${name}_vcm 1.0 -s 1 --obj $SCENES/$name.obj --obj-rot $rot -a vcm -i 512
done
XML=$SCENES/Corridor_quad_lights_table/scenelib/statex_00001_hydra3.xml
[ -f $XML ] && render corridor_vcm 1.0 --hydra $XML -a vcm -i 512
rm -rf $TMP
