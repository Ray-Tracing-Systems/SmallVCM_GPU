#!/bin/bash
# Renders reference images of all scenes with VCM (many iterations) and short renders of every algorithm.
# Usage: tools/render_refs.sh <smallvcm binary> <output folder> [reference iterations] [short iterations]
# Short renders of a modified version must have the same error w.r.t. the reference as those of the original version.
set -e
BIN=$1; OUT=$2; REF_ITERS=${3:-512}; ITERS=${4:-16}
mkdir -p $OUT
for s in 0 1 2 3; do
  if [ ! -f $OUT/ref_s$s.hdr ]; then
    $BIN -s $s -a vcm -i $REF_ITERS -o $OUT/ref_s$s.hdr | tail -1
  fi
  for a in el pt lt ppm bpm bpt vcm; do
    $BIN -s $s -a $a -i $ITERS -o $OUT/s${s}_$a.hdr | tail -1
  done
done
