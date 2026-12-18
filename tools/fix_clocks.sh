#!/bin/bash
# Fixes GPU and CPU clocks for stable performance measurements (AMD GPU, amdgpu driver).
# Usage: sudo tools/fix_clocks.sh        -- GPU at maximum clocks, CPU governor 'performance'
#        sudo tools/fix_clocks.sh restore -- back to defaults (auto / powersave)
set -e
GPU_LEVEL=high; CPU_GOV=performance
if [ "$1" == "restore" ]; then GPU_LEVEL=auto; CPU_GOV=powersave; fi
for f in /sys/class/drm/card*/device/power_dpm_force_performance_level; do
  echo $GPU_LEVEL > $f && echo "$f: $(cat $f)"
done
for f in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
  echo $CPU_GOV > $f
done
echo "CPU governor: $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor)"
