#!/bin/bash
# Renders short images of all scenes and algorithms with a modified binary and compares their error
# w.r.t. the references with the error of the original short renders (made by tools/render_refs.sh).
# Usage: tools/check.sh <smallvcm binary> <output folder> [refs folder=refs] [iterations=16] [extra args...]
# The modified version is correct when its RMSE and mean ratio are close to the original ones.
set -e
BIN=$1; OUT=$2; REFS=${3:-refs}; ITERS=${4:-16}; shift 4 2>/dev/null || shift $#
DIR=$(dirname "$0")
mkdir -p $OUT
for s in 0 1 2 3; do
  for a in el pt lt ppm bpm bpt vcm; do
    $BIN -s $s -a $a -i $ITERS -o $OUT/s${s}_$a.hdr "$@" | grep "done in" | sed "s/^/s$s $a: /"
  done
done
python3 $DIR/compare_table.py $REFS $OUT
