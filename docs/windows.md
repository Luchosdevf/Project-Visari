# Windows development with WSL2 and WSLg

This experimental branch runs the Linux x86-64 build under WSL2. WSLg
displays the SDL2/X11 window on the Windows desktop. Git Bash alone cannot
run the ELF. There is no native Windows executable. Bring your own readable
[BCUS98234 1.00 disc](build.md#local-inputs). Do not share the disc,
generated code, saves or shader cache with collaborators.

## 1. Prepare Windows

Use an x86-64 Windows machine with current WSL2, WSLg and a Windows graphics
driver supporting WSL. For a new setup, in an administrator PowerShell:

```powershell
wsl --install -d Ubuntu-24.04
wsl --update
```

Restart if prompted and complete the Ubuntu first-run account setup.
`wsl -l -v` should show version **2** for the distribution. If you already
have this distribution, skip installation. Open it with `wsl -d Ubuntu-24.04`.

## 2. Prepare the Linux workspace

In the **Ubuntu shell**:

```bash
sudo apt update
sudo apt install git build-essential clang lld cmake ninja-build python3 \
    pkg-config libsdl2-dev libcairo2-dev libx11-dev libvulkan-dev \
    mesa-vulkan-drivers vulkan-tools glslang-dev glslang-tools spirv-tools libxxhash-dev
cd ~
git clone -b windows-wsl https://github.com/Luchosdevf/Project-Visari.git
cd Project-Visari
vulkaninfo --summary
```

Keep the checkout in `~/Project-Visari` on the Linux filesystem. The
generator uses symlinks, case-sensitive paths and executable permissions.
The disc can stay on a Windows drive. For VS Code, install the WSL extension
and open this folder using `code .` from Ubuntu.

## 3. Build and launch from Windows

In a **normal PowerShell** window, copy the launcher from the checkout.
Replace the example path with the folder **containing** `PS3_GAME`, without
a trailing backslash. The path may contain spaces.

```powershell
$homeWSL = (wsl.exe -d Ubuntu-24.04 --exec printenv HOME).Trim().Replace('/', '\')
Copy-Item "\\wsl.localhost\Ubuntu-24.04$homeWSL\Project-Visari\scripts\visari.cmd" "$HOME\visari.cmd"
& "$HOME\visari.cmd" build "D:\Games\Killzone 3"
& "$HOME\visari.cmd" check
& "$HOME\visari.cmd" run
```

`build` prepares the pinned SDK and private translations on first use,
creates `.local/wsl-disc` without movies, configures Clang/LLD with the
CPU-specific Zen 3 options off, builds the game and SDK test host, and runs
CTest. `check` opens a short Vulkan window and checks the swapchain, shader
draw and resulting pixel. `run` repeats this probe before launching. After
setup, double-clicking `visari.cmd` also runs the game. The Windows launcher
uses `Ubuntu-24.04` unless `VISARI_DISTRO` is set.

Alternatively, in **Ubuntu** from `~/Project-Visari`, no `.cmd` needed:

```bash
bash scripts/wsl.sh build "/mnt/d/Games/Killzone 3"
bash scripts/wsl.sh check
bash scripts/wsl.sh run
```

For incremental C/C++ changes run `bash scripts/wsl.sh build` again. Use
`VISARI_JOBS=1 bash scripts/wsl.sh build` if memory is tight. For hook,
generator or SDK changes follow [regeneration instructions](build.md#reproducible-inputs).
If you move the disc, move only `.local/wsl-disc` aside before building
with the new path. Keep `.local/hdd0` (saves) intact.

## Troubleshooting

- **No window:** check `echo "$DISPLAY"` in Ubuntu. WSLg normally sets this
  automatically. Update WSL and the Windows GPU driver. Check `vulkaninfo
  --summary` inside the distribution, not just on Windows. If only a CPU
  Vulkan device such as llvmpipe is available, rendering can be very slow.
  WSLg does not guarantee hardware Vulkan. Check the probe's `using device`
  line. If multiple devices exist, try `PS3RECOMP_VK_DEVICE=1 bash scripts/wsl.sh
  run` with the index from the probe.
- **Input:** Windows controllers may not be visible in Linux. With no SDL
  controller, focus the game window and use Enter for Start, arrows for
  navigation, Z for Cross and X for Circle. The keyboard fallback does not
  provide a right stick. F3 toggles the HUD. GPU busy may be unavailable.
- **Collaborating:** work on a separate feature branch, keep local inputs
  ignored and follow [AGENTS.md](../AGENTS.md). Do not compare WSL timings
  directly with the native Linux measurements.

## Validation boundary

On CachyOS, a fresh portable build with both Zen 3 options off passed
`readback` and `text_pages`, the SDL2/Vulkan shader window probe and an
isolated 40-interval headless campaign capture. That checks the Linux side
only. Windows command handling, WSLg presentation, audio, controller forwarding
and performance on a Windows host remain unverified.
