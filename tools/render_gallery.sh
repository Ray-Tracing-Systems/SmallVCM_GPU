#!/bin/bash
# Renders the images of README.md on GPU and converts them to PNG in doc/images.
# Usage: tools/render_gallery.sh [binary=build_gpu/smallvcm_mega_hw] [scenes dir=scenes]
# scenes/kitchen is the Country Kitchen of HydraScenes (a link to HydraScenes/kitchen)
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-$ROOT/build_gpu/smallvcm_mega_hw}
SCENES=${2:-$ROOT/scenes}
OUT=$ROOT/doc/images
TMP=$(mktemp -d)
mkdir -p $OUT

render() {  # name exposure args...: large images are stored as JPEG, the small images of algorithms as PNG
  local name=$1 exposure=$2; shift 2
  $BIN --gpu "$@" -o $TMP/$name.hdr | grep "done in" | sed "s/^/$name: /"
  python3 $ROOT/tools/hdr2png.py $TMP/$name.hdr $TMP/$name.png --exposure $exposure
  case $name in
    algo_*) mv $TMP/$name.png $OUT/$name.png ;;
    *)      convert $TMP/$name.png -quality 92 $OUT/$name.jpg ;;
  esac
}

# four Cornell box scenes of SmallVCM, VCM
for s in 0 1 2 3; do
  render box${s}_vcm 1.0 -s $s -a vcm -i 512 -r 1024x1024
done
# the six algorithms on scene 1 with the same number of iterations
for a in pt lt ppm bpm bpt vcm; do
  render algo_$a 1.0 -s 1 -a $a -i 64 -r 512x512
done
# scenes with triangle meshes, the same placement, materials and resolution as in tools/perf.py
[ -f $SCENES/bunny.obj ]  && render mesh_bunny_vcm  1.0 -s 1 --obj $SCENES/bunny.obj -a vcm -i 512 -r 1024x1024
[ -f $SCENES/dragon.obj ] && render mesh_dragon_vcm 1.0 -s 1 --obj $SCENES/dragon.obj --obj-rot 90 --obj-size 2.2 --obj-glass -a vcm -i 1024 -r 1024x1024
XML=$SCENES/kitchen/statex_00001.xml
[ -f $XML ] && render kitchen_vcm 1.0 --hydra $XML -a vcm -i 1024 -r 1280x720
rm -rf $TMP
