# Nintendo Switch port (homebrew NRO)

An AArch64 build of the recompiled game for a Switch running custom firmware (Atmosphère), made from the same
sources as the Windows and Linux ports. **No game files are included:** you need your own disc's files, and the
game code is recompiled from your own `default.xbe`.

Status: **early bring-up.** It boots on a console and reaches the title menu. The default renderer is OpenGL on
devkitPro's Mesa, which draws at the output resolution (720p widescreen by default). The SDK's CPU reference
renderer is still there (`renderer = 1`) and takes over by itself when OpenGL cannot start.

## What you need

- devkitPro with the `switch-dev` group (devkitA64, libnx) and `switch-mesa` / `switch-glad` (the OpenGL
  renderer), installed in `C:\devkitPro`.
- glslang and SPIRV-Cross, tag `vulkan-sdk-1.4.321.0`: CMake fetches them, or uses checkouts in `out\deps\glslang`
  and `out\deps\SPIRV-Cross` when they are there.
- Your own disc's files: `default.xbe` and the `data` folder (or an `.iso`).
- A Switch with Atmosphère and hbmenu.

## Building

Put your game files in `assets\` (`assets\default.xbe`, `assets\data\...`), then from the repository:

```powershell
powershell -ExecutionPolicy Bypass -File platform\switch\build-switch.ps1
```

The script recognises your disc from the XBE's SHA-1 (US NTSC, PAL, PAL Fr/Es/It, German PAL), builds the host
recompiler, translates `default.xbe` into C++ under `generated\<region>`, and builds
`out\switch-<region>\TrueCrimeNYC*.nro` with devkitA64. The AArch64 step compiles about 110 MB of generated C++ and
takes a long time; `-Jobs N` sets the parallel compilers (each needs a few GB of RAM).

For an hbmenu icon, put a 256x256 JPEG at `platform\switch\icon.jpg` (for example your own box art). It is not in
the repository; without it the NRO gets libnx's default icon.

## Installing

Copy to the SD card:

```
sdmc:/switch/TrueCrimeNYC/
    TrueCrimeNYCPALEU.nro        (the name follows your disc's region)
    assets/                      your disc's files: default.xbe, data/ ... (or assets-pal-eu/, or an .iso inside)
```

Start it from hbmenu **through title takeover** (hold R while starting any game, then pick the NRO). The album
applet only gets a few hundred megabytes of memory, not enough for the game.

On first start the port writes beside the NRO:

- `settings-*.toml` — all settings, with a comment on each one (see below);
- `logs/` — the log; attach it when reporting a problem;
- `hdd-*/` — the emulated Xbox hard disk with your saves.

## Settings

There is no settings screen: edit `settings-*.toml` beside the NRO (on a PC, or with a file manager on the Switch).
Every setting has a comment with its values; changes apply on the next start. The main ones:

| Key | Meaning |
|---|---|
| `width`, `height` | output resolution: `1280`/`720` (720p) or `1920`/`1080` (1080p, for docked play) |
| `renderer` | `0` OpenGL (the GPU, at the output resolution), `1` CPU reference renderer (640x480, slow) |
| `render_percent` | render scale, % of the output height (OpenGL only); `100` draws the 640x480 frame at 1280x720 |
| `aspect_ratio` | `0` screen shape (16:9), `1333` 4:3, `1600` 16:10, `1778` 16:9 |
| `fps_cap` | `30`, `60` (the console's), `0` unlimited |
| `switch_button_layout` | `0` positional like an Xbox pad (bottom button = A), `1` by the printed labels |
| `language` | text and subtitles on the Fr/Es/It disc: `english`, `french`, `spanish`, `italian` |
| `audio_mode`, `*_volume` | mono / stereo / Dolby Pro Logic II, and the forced volume mix |
| `object_detail`, `ped_*`, `traffic_*`, `city_*` | city detail and density; keep them at `0` on the Switch |

The game rewrites the file when its own menus save settings, keeping the comments. Delete the file to go back to
the defaults. Settings of the PC renderers (HDR, FSR, AO, ...) are kept in a section at the end so the same file
can move between a PC and the Switch.

## Controls

Positional layout (default): the bottom face button is the Xbox A.

| Xbox | Switch |
|---|---|
| A / B / X / Y | B / A / Y / X (with `switch_button_layout = 1`: A / B / X / Y) |
| Left / right trigger | ZL / ZR |
| White / Black | L / R |
| Start / Back | + / − |
| Stick clicks | stick clicks |

Up to four controllers; port 1 also takes the attached Joy-Cons in handheld mode. HD Rumble follows the game's
rumble.

## How the port works

- `platform/switch/` is the host: entry point and applet loop (`main_switch.cpp`), the display (`app_switch.cpp`),
  the OpenGL renderer (`backend_gl.cpp`, shaders through `gl_shaders.cpp`), audout (`audio_switch.cpp`), libnx pads (`input_switch.cpp`), the commented settings file
  (`settings_switch.cpp`) and the guest address space (`switch_memory.cpp`).
- The recompiled code addresses guest memory as `base + 32-bit address`. Horizon has no lazily committed
  reservations, so a 4 GB window is reserved with libnx's `virtmem`, committed pages come from a heap pool mapped
  into it with `svcMapProcessMemory` on the process's own handle, and the Xbox's physical memory is one block mapped
  twice (the 0x80000000 and 0xF0000000 views). This needs the process handle Atmosphère's loader provides.
- Shared runtime changes are guarded by `__SWITCH__` / `__aarch64__`: memory, threads (8 MB host stacks instead of
  64 MB, `TCNYC_GUEST_HOST_STACK_MB`), NEON in place of SSE in the vertex and matrix paths, and packed-struct guest
  memory accessors (GCC 16 for AArch64 crashes on the PC build's under-aligned typedefs).
- Everything is built with `-ffp-contract=off`, so GCC does not fuse the guest's separate float multiplies and adds
  into FMAs and change results.

## The OpenGL renderer

- The title's shaders are generated as HLSL by the same code as the PC renderers. glslang compiles that to SPIR-V
  and SPIRV-Cross writes GLSL 4.30 for Mesa. The result is kept in `cache/gl/` beside the NRO (GLSL, and Mesa's
  program binaries when the driver offers them), so a shader is translated only the first time it appears.
- Render targets are drawn at the output size relative to the 640x480 back buffer: 2x across and 1.5x down at
  720p, 3x and 2.25x at 1080p. The game is told the TV is 16:9, so it draws an anamorphic widescreen frame, and the
  result is a real 1280x720 (or 1920x1080) widescreen picture, HUD included.
- Left out, compared with the PC renderers: AO, TAA and the upscalers, depth of field, MSAA, and the point/line
  geometry shaders (points and lines are drawn one pixel wide).
- `platform/switch/tools/gltest` is a PC test of the shader path. It translates a set of generated shaders and
  checks that each one compiles and links as GLSL 4.30.

## Known gaps

- The OpenGL renderer is new and has not yet been checked on hardware.
- No in-game overlay (the PC F10 Graphics menu uses ImGui on the PC renderers).
- One region per NRO; a disc of another region needs its own build.
- Untested on hardware: memory mapping, audio and input have only been compiled.
