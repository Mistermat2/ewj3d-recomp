# Earthworm Jim 3D: Recompiled

Static recompilation of Earthworm Jim 3D (Nintendo 64, USA rev 0) into a native program, built with
[N64: Recompiled](https://github.com/N64Recomp/N64Recomp), [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime),
[RT64](https://github.com/rt64/rt64) and [RecompFrontend](https://github.com/N64Recomp/RecompFrontend).
The first target is Android (arm64).

No game data is in this repository or in the APK. You need your own ROM.

## Compatible ROM

Only one version works: **Earthworm Jim 3D (USA)**, the original release (revision 0).

| | |
|---|---|
| Header name | `EARTHWORM JIM 3D` |
| Game code | `NJME` (`E` = USA), revision `00` |
| Size | 16 MB (16,777,216 bytes) |
| SHA-1 (.z64) | `eab14f23640cd6148d4888902cdcc00dd6111bf9` |
| MD5 (.z64) | `980dfb38ad9a883119de135f45b7db36` |
| XXH3-64 (.z64), checked by the app | `0xCB8B51E3BFCECDE3` |

The hashes are for the `.z64` (big-endian) byte order, whose file starts with `80 37 12 40`. The Android app
also accepts `.v64` (`37 80 40 12`) and `.n64` (`40 12 37 80`) dumps and converts them on import, so their
hashes differ before conversion. European (PAL) and other versions have different code and will not run.

## Tested device

| | |
|---|---|
| Device | Kinhank K56 (Android handheld with built-in gamepad) |
| Android | 14 |
| Chip | Unisoc (Spreadtrum) T620 |
| GPU | ARM Mali-G57 (Vulkan) |
| Screen | 1920x1080, 16:9 |
| Settings | Widescreen (Expand), resolution Original 2x, MSAA off |

Performance is good on this device. Other arm64 Android devices with Vulkan should work but have not been tested.

## First run

1. Install the APK and open it.
2. The first time, the launcher asks for the ROM: pick your `.z64`, `.v64` or `.n64` file. It is copied into the
   app's folder and checked against the table above.
3. The game starts on its own as soon as the ROM is accepted. From then on the app goes straight to the game.

If the ROM is removed or no longer matches, the launcher shows up again to ask for it. To open the launcher on
purpose (mods, another ROM), create an empty file `ewj3d_show_launcher` in
`Android/data/io.github.ewj3drecomp/files`.

## Controls

The standard N64 layout on an Xbox-style pad; everything can be rebound in the Controls menu.

| Pad | N64 | In the game |
| --- | --- | --- |
| Left stick | Stick | Move |
| A / B | A / B | As on the N64 |
| Left trigger | Z | As on the N64 |
| LB | L | As on the N64 |
| Right trigger | R | Keeps the camera behind Jim |
| Right stick | C buttons | Camera (left / right turn while held) |
| Right trigger + right stick up (or R3) | R + C-Up | Aim |
| D-pad up | D-Up | Next weapon that has ammo |
| Start | Start | Pause |

## Widescreen

With Aspect Ratio set to Expand, the picture fills the screen and the game's 2D and culling code is told how wide
it is: sprites, particles, the sky and the menu backdrop reach the edges, and things at the edges are no longer
dropped. The extra width is worked out from the screen's shape (64 extra pixels per side at 16:9, more on taller
phones). With Aspect Ratio set to Original the game runs as on the console, in 4:3.

## What is in this repository, and what is not

The game's code is not here. `RecompiledFuncs/`, `RecompiledPatches/` and `rsp/` are generated from your ROM
by N64Recomp and RSPRecomp at build time (step 2 of the build), because they are the game itself translated
to C. The fixes are not lost by this: they live in

- `ewj3d.us.toml`: the `[[patches.hook]]` entries that tell N64Recomp where to call each fix;
- `src/game/*.cpp`: the fixes themselves (widescreen, weapon switching, camera, frame pacing);
- `patches-lib/`: the changes to RT64, N64ModernRuntime and RecompFrontend.

Regenerating from the compatible ROM puts every hook back into the recompiled code.

## Credits

This port is based on **[HarvestMoon64Recomp](https://github.com/igawa6/HarvestMoon64Recomp)** by igawa6. Its Android packaging (Gradle module, SDL activity, ROM import, storage and logging), its launcher code and its library patches are the base of this project. Like it, this project is GPL-3.0.

Also built on:
- [N64: Recompiled](https://github.com/N64Recomp/N64Recomp), [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime) and [RecompFrontend](https://github.com/N64Recomp/RecompFrontend) by Wiseguy and contributors.
- [RT64](https://github.com/rt64/rt64) by Dario and contributors; the Mali blending fallback comes from [ogdanimal/rt64](https://github.com/ogdanimal/rt64) (branch `goemon-android`).
- [N64RecompGameTemplate](https://github.com/SrBananaMan/N64RecompGameTemplate) by SrBananaMan, the project skeleton.
- [earthwormjim3d-n64-decomp](https://github.com/groovyguy99/earthwormjim3d-n64-decomp) by groovyguy99, for function names, addresses and the game logic used to write the fixes.

Added in this port: widescreen fixes (edge culling, sky, particles, menu backdrop), longer draw distance, manual weapon switching on D-pad up, camera hold, frame pacing and the RT64 / runtime changes for Mali GPUs.

## Layout

| Path | What |
|---|---|
| `tools/gen_syms.py` | Builds `syms/*.toml` from the decomp's `symbol_addrs.txt` |
| `ewj3d.us.toml` | N64Recomp config (stubs, renames) |
| `aspMain.us.toml` | RSPRecomp config for the audio microcode |
| `src/`, `include/`, `patches/` | Launcher, game glue (from the template) and the game fixes in `src/game/` |
| `src/android/`, `android/` | Android glue and Gradle project |
| `scripts/setup_android_deps.sh` | Builds SDL2 and FreeType for Android |
| `lib/` | N64ModernRuntime, rt64, RecompFrontend, SlotMap at the commits below, patched |

Library commits: N64ModernRuntime `ca568b6`, RecompFrontend `b3b7ebb`, rt64 `f0d8c9f`, SlotMap `7eede48`,
with `submodule-patches/01..04` of HarvestMoon64Recomp applied and nlohmann/json 3.11.3 in place of 3.9.1.

On top of those, apply the patches in `patches-lib/` (each from inside the library it names, `git apply` or
`patch -p1`):

| Patch | What it does |
| --- | --- |
| `05-rt64-single-source-blend-fallback` | Shader variants and blend state for GPUs without dual-source blending (Mali). From [ogdanimal/rt64](https://github.com/ogdanimal/rt64), branch `goemon-android`. |
| `06-rt64-ewj3d` | Reports `dualSrcBlend` from the Vulkan device; one swap chain format for every pipeline (RGBA on Android, fixes swapped red/blue); texture upload synchronization for Mali (queue waits in every stage, CPU wait on the TMEM copy, texture snapshot after pending uploads, eviction that respects queued frames); black side margins outside the 4:3 picture in widescreen; full-width rectangle scissors widened like the 3D viewport; a bound on runaway display lists; MSAA without sample locations on Android. |
| `07-N64ModernRuntime-ewj3d` | Counts the graphics tasks the renderer has read (`ewj3d_gfx_tasks_read`) and marks a task complete only after its display list was read. Used by `src/game/gfx_sync.cpp`. |
| `08-RecompFrontend-ewj3d` | Launcher pipeline format on Android, controller GUID/mapping in the log, Android defaults (Original 2x resolution, render to RAM off, with a marker file to turn it back on). |
| `09-rt64-clear-clip` | Clips fill-rect clears to the render target. A sky fill rect moved into the left widescreen strip started off-target, Mali dropped the clear and old frames stayed on screen. |

Also in this tree:

- `recompcontrollerdb.txt` has a mapping for the K56's built-in pad (L2/R2 are digital keys).
- `src/game/gfx_sync.cpp` plus a `[[patches.hook]]` in `ewj3d.us.toml` hold the game, right after it hands a frame
  to libultra's scheduler, until the renderer has read that frame. The game goes straight on to the next frame's
  logic (and to loading a level) while the scheduler only starts the task at the next retrace; on the console the
  slow cartridge kept the old data alive long enough, here the frame's display list was overwritten first, which
  crashed when loading a save.
- `src/game/camera_hold.cpp` plus a `[[patches.hook]]` turn the camera continuously while C-left / C-right is
  held (the original turns 45 degrees per press).
- `src/game/widescreen_fixes.cpp` plus `[[patches.hook]]` entries: billboard sprites (marbles), particles, the sky
  backdrop and the menu spiral reach the widened edges (widened range, shifted rectangles undone with an RT64
  rect offset); the 3D offscreen tests for level pieces and objects are widened to match; objects are drawn up to
  the far clip plane (7200) instead of 5600; and the last tile row of image meshes (the title menu's spinning
  background) no longer loads texels from before the image, which RT64 took for a framebuffer copy. The amounts
  follow the screen's shape and the Aspect Ratio setting.
- `src/game/weapon_switch.cpp` plus two `[[patches.hook]]` entries: D-pad up calls the game's own weapon cycle
  (next owned weapon with ammo). The game only offers it behind a cheat; no cheat is turned on.

### Marker files

Empty files in the app's data folder (`Android/data/io.github.ewj3drecomp/files`), read at start:

| File | Effect |
| --- | --- |
| `ewj3d_show_launcher` | Keeps the launcher open instead of going straight to the game. |
| `ewj3d_render_to_ram` | Turns RT64's render to RAM back on (off by default on Android: 30 -> 42 frames a second in the hub level on a Mali-G57 MC1; this game looks the same without it). |

## Building (macOS host, Android target)

1. Put the ROM at `ewj3d.us.z64` and build N64Recomp (`N64Recomp`, `RSPRecomp` in the project root).
2. Generate the sources:
   ```sh
   python3 tools/gen_syms.py /path/to/earthwormjim3d-n64-decomp syms/ewj3d.us.syms.toml
   ./N64Recomp ewj3d.us.toml
   ./RSPRecomp aspMain.us.toml
   ```
3. Host build of the patch module and `file_to_c` (needs a MIPS-capable clang and `ld.lld`):
   ```sh
   cmake -S . -B build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
         -DPATCHES_C_COMPILER=/opt/homebrew/opt/llvm@22/bin/clang -DPATCHES_LD=/opt/homebrew/opt/lld@22/bin/ld.lld
   cmake --build build-mac --target RecompiledFuncs PatchesLib file_to_c
   ```
   The full macOS app additionally needs Xcode's Metal toolchain (`xcrun metal`); the Command Line Tools alone
   are not enough.
4. Android: `scripts/setup_android_deps.sh`, then in `android/` run Gradle 8.13 with JDK 17:
   `gradle :app:assembleDebug`. NDK version is in `android/gradle.properties`.

On the device, the ROM goes through the launcher's file picker, or directly to
`Android/data/io.github.ewj3drecomp/files/ewj3d.us.z64`.
