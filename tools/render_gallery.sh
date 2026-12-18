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
# the same placement and materials as in tools/perf.py: dragon in profile and Buddha facing the camera, both glass
[ -f $SCENES/bunny.obj ]  && render mesh_bunny_vcm  1.0 -s 1 --obj $SCENES/bunny.obj -a vcm -i 512
[ -f $SCENES/dragon.obj ] && render mesh_dragon_vcm 1.0 -s 1 --obj $SCENES/dragon.obj --obj-rot 90  --obj-size 2.2 --obj-glass -a vcm -i 1024
[ -f $SCENES/buddha.obj ] && render mesh_buddha_vcm 1.0 -s 1 --obj $SCENES/buddha.obj --obj-rot 180 --obj-size 2.2 --obj-glass -a vcm -i 1024
XML=$SCENES/Corridor_quad_lights_table/scenelib/statex_00001_hydra3.xml
[ -f $XML ] && render corridor_vcm 1.0 --hydra $XML -a vcm -i 512
rm -rf $TMP
