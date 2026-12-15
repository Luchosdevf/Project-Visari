#!/usr/bin/env bash
set -euo pipefail

usage() {
    printf 'Usage: %s [--aa mlaa|fxaa] [--fifo custom|legacy] [--renderer legacy|hybrid] [--controller-db FILE] DISC_ROOT\n' "${0##*/}"
    printf '       %s --precompile-shaders\n' "${0##*/}"
    printf 'Defaults: Vulkan FXAA, custom RSX consumer, SDL2 mappings. Use --aa mlaa for original AA.\n'
}

aa=${PS3_K3_AA:-fxaa}
precompile_shaders=0
while (( $# )); do
    case $1 in
        --aa)
            if (( $# < 2 )); then
                usage >&2
                exit 2
            fi
            aa=$2
            shift 2
            ;;
        --controller-db)
            if (( $# < 2 )); then
                usage >&2
                exit 2
            fi
            if [[ ! -f $2 || ! -r $2 ]]; then
                printf 'Cannot read SDL2 mappings: %s\n' "$2" >&2
                exit 2
            fi
            export SDL_GAMECONTROLLERCONFIG_FILE
            SDL_GAMECONTROLLERCONFIG_FILE=$(realpath -e -- "$2")
            shift 2
            ;;
        --renderer)
            case ${2-} in
                legacy|hybrid) export PS3_K3_RENDERER=$2 ;;
                *) usage >&2; exit 2 ;;
            esac
            shift 2
            ;;
        --fifo)
            case ${2-} in
                custom) export GCM_FIFO_CUSTOM=1 ;;
                legacy) export GCM_FIFO_CUSTOM=0 ;;
                *) usage >&2; exit 2 ;;
            esac
            shift 2
            ;;
        --precompile-shaders)
            precompile_shaders=1
            shift
            ;;
        -h|--help) usage; exit 0 ;;
        --) shift; break ;;
        -*) usage >&2; exit 2 ;;
        *) break ;;
    esac
done
if (( $# > 1 )) || [[ $aa != fxaa && $aa != mlaa ]]; then
    usage >&2
    exit 2
fi
export PS3_K3_AA="$aa"

project=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
runner="$project/build/Killzone3Recomp"
if [[ ! -x $runner ]]; then
    printf 'Build Project Visari first: %s not found.\n' "$runner" >&2
    exit 1
fi
export PS3RECOMP_SPIRV_CACHE="${PS3RECOMP_SPIRV_CACHE-$project/build/spirv-cache}"
if (( precompile_shaders )); then
    if [[ -n $PS3RECOMP_SPIRV_CACHE ]]; then
        mkdir -p -- "$PS3RECOMP_SPIRV_CACHE"
    fi
    exec "$runner" --precompile-shaders
fi

if (( $# != 1 )); then
    usage >&2
    exit 2
fi
disc=$(realpath -e -- "$1")
eboot="$disc/PS3_GAME/USRDIR/EBOOT.elf"
archive="$disc/PS3_GAME/USRDIR/data_ps3.psarc"

if [[ ! -f $eboot || ! -r $eboot || ! -f $archive || ! -r $archive ]]; then
    printf 'Missing readable disc files:\n%s\n%s\n' "$eboot" "$archive" >&2
    exit 1
fi

export PS3_VFS_ROOT="$disc"
if [[ -d $disc/PS3_GAME/USRDIR/MOVIES ]] && ! compgen -G "$disc/PS3_GAME/USRDIR/MOVIES/*.BIK" >/dev/null; then
    export VISARI_NO_VIDEO=1
fi
export PS3_HDD0_ROOT="${PS3_HDD0_ROOT:-$project/.local/hdd0}"
scratch=
if [[ -z ${PS3_HDD1_ROOT:-} ]]; then
    # Reopening stale FIOS files can loop before the first guest flip.
    # Own only this launch's scratch directory; never clean a user or QA root.
    mkdir -p -- "$project/.local"
    scratch=$(mktemp -d "$project/.local/hdd1.XXXXXXXX")
    export PS3_HDD1_ROOT="$scratch"
    trap 'rm -rf -- "$scratch"' EXIT
fi
export PS3_GAMEDATA_ROOT="${PS3_GAMEDATA_ROOT:-$PS3_HDD0_ROOT}"
export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-x11}"
export PS3RECOMP_VK_WINDOW="${PS3RECOMP_VK_WINDOW:-1}"
export PS3_VERBOSE="${PS3_VERBOSE:-0}"
if [[ $PS3RECOMP_VK_WINDOW != 0 && ! -t 2 ]]; then
    export PS3_K3_HUD_TRACE="${PS3_K3_HUD_TRACE:-1}"
fi
unset PAD_AUTOPRESS PAD_FILE PAD_STICK PAD_SWEEP
if [[ $PS3RECOMP_VK_WINDOW != 0 || ${VISARI_HEADLESS_QA:-0} != 1 ]]; then
    unset PAD_SCRIPT
elif [[ -n ${VISARI_QA_PAD:-} ]]; then
    export PAD_FILE="$VISARI_QA_PAD"
fi
export PS3RECOMP_VK_GUEST_PROGRAMS="${PS3RECOMP_VK_GUEST_PROGRAMS:-1}"
export SPU_INTERP_UNLIFTED=1
# This version passes a context descriptor in r7 to the SPURS task attribute API.
export SPURS_TASKATTR_DESC=1
mkdir -p -- "$PS3_HDD0_ROOT" "$PS3_HDD1_ROOT" "$PS3_GAMEDATA_ROOT"
if [[ -n $PS3RECOMP_SPIRV_CACHE ]]; then
    mkdir -p -- "$PS3RECOMP_SPIRV_CACHE"
fi

if [[ -n $scratch ]]; then
    "$runner" "$eboot" <&0 &
    game=$!
    trap 'kill -TERM "$game" 2>/dev/null || :; wait "$game" || :; exit 143' TERM INT HUP
    wait "$game"
else
    exec "$runner" "$eboot"
fi
