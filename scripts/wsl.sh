#!/usr/bin/env bash
# Windows entry point via WSL2. Keep the SDK, translations and saves on Linux.
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
fail() { printf 'Visari: %s\n' "$*" >&2; exit 1; }

view=.local/wsl-disc
host=build/ps3recomp_sdk/ps3recomp_host
action=${1:-run}
case "$action" in
    build|check|run) ;;
    *) echo 'Usage: visari.cmd build "D:\Games\Killzone 3" | check | run'; exit 2 ;;
esac
[[ $(uname -m) == x86_64 ]] || fail "Use an x86-64 Linux distribution."
if [[ $PWD == /mnt/[a-z]/* ]]; then
    fail 'Clone into ~/Project-Visari inside WSL, not on a Windows drive.'
fi

if [[ $action == build ]]; then
    jobs=${VISARI_JOBS:-2}
    [[ $jobs =~ ^[1-9][0-9]*$ ]] || fail 'VISARI_JOBS must be a positive integer.'
    disc=${2:-}
    if [[ $disc == [a-zA-Z]:* ]]; then
        command -v wslpath >/dev/null || fail 'Windows paths require wslpath inside WSL.'
        disc=$(wslpath -u "$disc")
    fi
    if [[ -z $disc && -e $view/PS3_GAME/USRDIR/EBOOT.elf ]]; then
        disc=$(dirname "$(realpath -e "$view/PS3_GAME/USRDIR/EBOOT.elf")")/../..
    fi
    [[ -n $disc ]] || fail 'Specify the disc directory containing PS3_GAME on the first build.'
    disc=$(realpath -e -- "$disc")
    elf=PS3_GAME/USRDIR/EBOOT.elf
    for file in "$elf" PS3_GAME/PARAM.SFO PS3_GAME/USRDIR/data_ps3.psarc; do
        [[ -f $disc/$file && -r $disc/$file ]] || fail "Missing or unreadable: $disc/$file"
    done
    if [[ -e $view || -L $view ]]; then
        [[ $view/$elf -ef $disc/$elf ]] || fail "Disc changed. Move $view aside and retry."
    fi
    if [[ ! -d .local/ps3recomp ]]; then
        python3 tools/prepare_sdk.py
    fi
    if [[ ! -d generated ]]; then
        python3 tools/generate.py "$disc/$elf" --jobs "$jobs"
    fi
    if [[ ! -e $view ]]; then
        python3 tools/disc_view.py "$disc" "$view"
    fi
    CC=clang CXX=clang++ cmake -S . -B build -G Ninja \
        -DCMAKE_BUILD_TYPE:STRING= -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld \
        -DK3_ZEN3_POST=OFF -DK3_ZEN3_GEOMETRY=OFF
    cmake --build build --parallel "$jobs" --target Killzone3Recomp ps3recomp_host test_readback
    ctest --test-dir build --output-on-failure
    exit 0
fi

[[ -x $host && -x build/Killzone3Recomp ]] || fail 'Run the build command first.'
[[ -n ${DISPLAY:-} ]] || fail 'No X11 display. Check WSLg and run wsl --update from Windows.'
export PS3RECOMP_VK_WINDOW=1 PS3RECOMP_VK_GUEST_PROGRAMS=1 SDL_VIDEODRIVER=x11
# The SDK can silently fall back to headless. Exercise actual presentation
# and shader translation before starting a game that could run invisibly.
if ! result=$(timeout 30 "$host" --shader --frames=3 2>&1); then
    printf '%s\n' "$result" >&2
    fail 'Vulkan window test failed. See docs/windows.md.'
fi
printf '%s\n' "$result"
[[ $result == *'window swapchain '* && $result == *'draws through guest programs: 1 OK'* &&
   $result == *'presented pixel:'*' OK'* ]] || fail 'No verified Vulkan window and shader draw. See docs/windows.md.'
if grep -Eiq 'using device [0-9]+: .*(llvmpipe|lavapipe|swiftshader|basic render driver)' <<<"$result"; then
    printf 'Visari: software Vulkan detected. Expect very slow rendering.\n' >&2
fi
[[ $action == run ]] || exit 0
[[ -r $view/PS3_GAME/USRDIR/EBOOT.elf ]] || fail "Missing $view. Run build with the disc path."
exec bash scripts/run.sh "$view"
