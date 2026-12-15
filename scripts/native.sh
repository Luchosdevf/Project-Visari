#!/usr/bin/env bash
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
stage=${1:-5}
export PS3_K3_VERTEX_BACKOFF=0
export PS3_K3_LIGHT_VISIBILITY=0
export PS3_K3_DRAW_TEXTURES=0
export PS3_K3_FAST_LAUNCH=0
export PS3_K3_LOCK_BACKOFF=0
export PS3_K3_GEOMETRY_BATCH=0
export PS3_K3_FIFO_FAST_POLL=0
export PS3_K3_GEOMETRY_FAST=0
case "$stage" in
    6k) export PS3_K3_GEOMETRY_FAST=1 ;&
    6i) export PS3_K3_FIFO_FAST_POLL=1 ;&
    6h) export PS3_K3_GEOMETRY_BATCH=1 ;&
    6g) export PS3_K3_LOCK_BACKOFF=1 ;&
    6f) export PS3_SPU_DIRECT_LOOKUP=1 ;&
    6e) export PS3_K3_FAST_LAUNCH=1 ;&
    6d) export PS3_K3_DRAW_TEXTURES=1 ;&
    6c) stage=6; export PS3_K3_VERTEX_BACKOFF=1 PS3_K3_LIGHT_VISIBILITY=1 ;;
    [0-6]) ;;
    6b|6b-postref|6b-fullhash|6b-snapshot) stage=6; export PS3_K3_VERTEX_BACKOFF=1 ;;
    *) echo 'Usage: bash scripts/native.sh 0..6|6b|6c|6d|6e|6f|6g|6h|6i|6k|6b-postref|6b-fullhash|6b-snapshot [DISC_ROOT]' >&2; exit 2 ;;
esac
disc=${2:-"$root/.local/no-video"}
export PS3_K3_GUARD_FIBERS=1 GCM_FIFO_CUSTOM=1 GCM_FIFO_PARK_RESYNC=0
export PS3_K3_REPORT_BATCH=1 PS3_K3_RENDERER=legacy PS3_K3_NATIVE_STATE=0
unset PS3_K3_FUSED_INDEX GCM_FIFO_TRANSFORM_STREAM
if (( stage >= 1 )); then
    export PS3_K3_RENDERER=hybrid PS3_K3_NATIVE_STATE=1
fi
export PS3_K3_DIRECT_COLOR=$((stage >= 2))
export PS3_K3_RESIDENT_IMAGES=$((stage >= 3))
unset PS3_K3_POST_VK PS3_K3_POST_EFFECT PS3_K3_BLUR_CHAIN PS3_K3_UPSAMPLE_TILE
unset PS3_K3_SCENE_COMPUTE PS3_K3_SCENE_DIRECT PS3_K3_SCENE_MAPPED PS3_K3_UPSAMPLE_VK
if (( stage >= 4 )) && [[ ${1:-5} != 6b-postref ]]; then
    export PS3_K3_POST_VK=pipeline PS3_K3_BLUR_CHAIN=1
    export PS3_K3_SCENE_COMPUTE=1 PS3_K3_SCENE_DIRECT=1 PS3_K3_SCENE_MAPPED=1
    export PS3_K3_POST_MIN="${PS3_K3_POST_MIN:-128}"
fi
export PS3_K3_GFX_LIFTS=1855
if (( stage >= 5 )); then
    # 0x40 = 01140F00; 0x80 = 010E4380. Read before main by WWS.
    export PS3_K3_GFX_LIFTS=$((1855 | 0x40 | 0x80))
fi
unset PS3_RSX_VERTEX_WORKER PS3_K3_VERTEX_CHUNKS
if (( stage >= 6 )); then
    export PS3_RSX_VERTEX_WORKER=2048 PS3_K3_VERTEX_CHUNKS=1
fi
# Isolate one change from 6b per manual launch, keeping AA and WWS fixed.
case ${1:-5} in
    6b-fullhash) export PS3RECOMP_ENG_TEXHASH_FULL=1 ;;
    6b-snapshot) export PS3_K3_RESIDENT_IMAGES=0 ;;
esac
echo "Visari experimental stage ${1:-5} (WWS mask $PS3_K3_GFX_LIFTS)" >&2
exec bash "$root/scripts/run.sh" "$disc"
