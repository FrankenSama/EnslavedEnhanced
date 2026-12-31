# Enslaved: Odyssey to the West - Enhanced

Quality-of-life mod for **Enslaved: Odyssey to the West** that fixes technical shortcomings and refines visual features

## Two editions

Enslaved Enhanced ships in two editions. Both are drag-and-drop zips that live beside `Enslaved.exe` and never modify the game's files on disk.

| Edition | Version | Renderer | Status |
|---|---|---|---|
| **DXVK edition** | **1.0.0** | Native Direct3D 10 -> DXVK 3.2 x32 -> Vulkan | **Recommended** - current stable release, needs a Vulkan-capable GPU and driver. |
| **DX9 edition** | 0.5.1 | Native Direct3D 9 (native D3D10 renderer also allowed, with the D3D10 HUD fix) | **Legacy** - zero-dependency fallback, no Vulkan or DXVK required. Stays available on `main`; no longer the focus of new features. |

- **DXVK edition (recommended)** is what new players should install. It runs the game's native Direct3D 10 renderer through bundled, unmodified DXVK 3.2 x32 DLLs to Vulkan.
- **DX9 edition (legacy)** is the original zero-dependency release (`0.5.1` on `main`). It runs the game's native Direct3D 9 renderer and needs no Vulkan or DXVK, making it the fallback for players without a Vulkan-capable GPU or who prefer the original renderer.

## What it does

**TECHNICAL**
- **Proper Resolution Scaling**: the in-game menu is inert, but with the patch you can render at any 16:9, 16:10 (Steam Deck) or 21:9 resolutions
- **Borderless Window**: Lets you play at render resolutions above your supported monitor screen (and it's honestly the better option)
- **16:10 (Steam Deck) & Ultrawide 21:9 Support**: 16:10 keeps the original hor FOV and gains vert+ view; 21:9 uses a Hor+ field of view mapped from the game's original value.
- **Native D3D10 through DXVK 3.2 x32 (Vulkan)**: the DXVK edition bundles DXVK 3.2 x32 DLLs and starts the game's native D3D10 renderer by default
- **HUD Scaling fixes, Hide HUD, Text Scaling (including subtitles)**
- **VSync Toggle** 
- **Framerate Cap** (Automatically caps the frame rate around Chapter 13 where Pigsy can stall above 60 FPS)
- **RTSS-Style Front-Edge Sync Framerate Limiter** (flat frametimes at the cost of some minor latency; similar to console game's smoothness)
- **F10 / L3+R3 Settings panel**, localized in 13 languages: English, Español, Français, Deutsch,
  Italiano, Português (Brasil), Čeština, Magyar, Bahasa Indonesia, Polski, Русский, Українська and
  العربية; panel only (Arabic is shaped right-to-left).
- **Check for updates** button on the Panel tab (queries the latest GitHub release and links to it)
- **Startup logos skip**
- **Optional debug menu**

**VISUALS**
- GT7 tonemapper
- High Quality Motion Blur
- Percentage-Closer Soft Shadows (PCSS)
- Anti-Aliasing (SSAA, MSAA, SMAA 1X)
- Ground Truth Ambient Occlusion (GTAO)
- Classic/Enhanced Material Lighting (Skin Wrap, Reshaded Lighting)
- Specular Anti Aliasing
- Texture & Model LOD bias
- 10-bit SDR output
- Higher Quality Water Reflections
- foliage/Massive-LOD distance fixes

**Extras**
- **Photo Mode** (**P** / **Select+R3** in live gameplay): freezes the game world, free camera, optional framing grids, FOV/focal-length presets, roll/tilt, frame stepping, clean 24-bit PNG captures to `Pictures\Enslaved Enhanced`
- **Rebindable controls** (F10 -> Controls): keyboard/mouse + gamepad binding table, Original/Enhanced keyboard/mouse presets (**Enhanced** default), optional Walk toggle (keyboard key and/or gamepad button)
- **Raw mouse input** (on by default) with sensitivity/acceleration, stick deadzone/response tuning and split raw-mouse inversion
- **Modern controller glyphs** (F10 -> Controls): Xbox (stock), PlayStation (stock), Steam Deck, Switch Pro; prompts follow your rebinds
- **Dynamic HUD**: Always on / Dynamic (auto-hide) / Always off with idle delay; returns on aiming, combat, damage, item pickups, D-pad ammo selection or the LB locator ring
- **Subtitle readability** (F10 -> Audio -> Subtitles): text size, backing box, horizontal/vertical shift, side safe margin
- **Comfort** (F10 -> Comfort): screen-shake, camera-bob and sprint-FOV sliders, flashing/strobe reduction, colour-blind HUD tint presets
- **Audio** (F10 -> Audio): optional mono downmix
- **Preset profiles & settings backups** (F10 -> Panel): 16:9, 16:10, 21:9 / 2:1 and Steam Deck / Handheld profiles, mod-INI backup/restore and **Undo last profile load** (game saves are never touched)
- **Safe mode**: `-eesafe` launch option, `EE_SAFE_MODE=1` or an empty `safe-mode.flag`
- **Gamepad chords**: F10 panel = **L3+R3**; debug camera = **LB+RB**; Photo Mode = **Select/Back+R3**

## Screenshots

**Settings panel:**

![F10 settings panel](assets/panel-1080.jpg)

**HUD fixes**

![HUD fixes comparison](assets/hud-compare.gif)

**16:9 vs 21:9**

![Ultrawide comparison](assets/ultrawide-compare.gif)

**GTAO (Ground Truth Ambient Occlusion) - off vs on**

![GTAO comparison](assets/gtao-compare.gif)

**MSAA 4x - off vs on**

![MSAA 4x comparison](assets/msaa-4x-compare.gif)

**Material Lighting - Classic vs Enhanced**

![Material lighting comparison](assets/material-lighting-compare.gif)

**PCSS (Percentage-Closer Soft Shadows) - off vs on**

![PCSS comparison](assets/pcss-compare.gif)

**Specular AA - Classic vs Toksvig**

![Specular AA comparison](assets/specular-aa-compare.gif)

**Motion Blur - vanilla vs enhanced**

![Motion blur comparison](assets/motion-blur-compare.gif)

## Install

1. Extract the release zip into `Enslaved\Binaries\Win32` - the folder containing `Enslaved.exe`.
   The DXVK edition zip root holds `dinput8.dll`, `dxgi.dll`, `d3d10core.dll`, `d3d11.dll`,
   `dxvk.conf`, `README.txt`, `uninstall.bat` and `EnslavedEnhanced\`.
2. Launch the game from Steam. No launch options are needed.

To uninstall, run `uninstall.bat` from that folder, or manually delete `dinput8.dll`, the three
DXVK DLLs (`dxgi.dll`, `d3d10core.dll`, `d3d11.dll`), `dxvk.conf` and the `EnslavedEnhanced` folder.

Uninstalling does not undo the engine settings written to your user
`MonkeyEngine.ini`. To return to stock, set `AllowD3D10=False` under
`[SystemSettings]` and, if you used MSAA, set `MaxMultisamples=1` there.

## Controls

- **F10** / **L3+R3** - settings panel (HUD, Display, Visuals, Controls, Audio, Comfort, Photo, Panel). **Esc**, **B** or **Start** closes it.
- **LB+RB** - free debug camera on/off (straight free camera; the game's locked static debug-camera mode is skipped).
- **Photo Mode** - **P**, or **Select/Back+R3** in live gameplay. In Photo Mode: WASD/QE move, mouse or right stick looks, Shift faster, Enter or A captures, G / RB cycles the grid, mouse wheel or [ ] adjusts FOV, 1-4 pick 24/35/50/85 mm, R resets FOV, P exits, F / LB steps one frame, Z/C or D-pad left/right tilts, V / R3 snaps roll 0/+90/-90 degrees, X / L3 resets roll.
- Debug menu, if enabled - Backspace+Escape (or Back+Start / Select+Start).
- **Safe mode** - add `-eesafe` to the Steam launch options, or create an empty `safe-mode.flag` next to `Enslaved.exe` or inside `EnslavedEnhanced\`, to start with no plugins and no engine config rewrites.

## Configuration and logs

On first launch the loader and plugins create their own files:

```
EnslavedEnhanced\
├─ EnslavedEnhanced.ini
├─ plugins\
│  ├─ display.ini
│  ├─ framecap.ini
│  ├─ hudscale.ini
│  ├─ hudgui.ini
│  ├─ visuals.ini
│  ├─ introskip.ini
│  ├─ input.ini       (mouse in menus, raw mouse, sticks, bindings)
│  ├─ audio.ini       (mono downmix)
│  ├─ comfort.ini     (motion / comfort)
│  ├─ glyphs.ini      (controller glyph style)
│  └─ photo.ini       (Photo Mode)
├─ glyphs\<style>\*.dds   (PlayStation, Steam Deck, Switch Pro controller glyph atlases)
├─ profiles\*.ini         (16:9, 16:10, 21:9 / 2:1, Steam Deck / Handheld presets)
└─ shaderinject10\
   ├─ ps\*.bin         (2,273 precompiled SM4 shader replacements)
   └─ families\*.bin   (4 uber-post fallbacks)
```

An existing `.ini` is never overwritten by an update; delete one and the next launch recreates it
with the current defaults. The patch writes `EnslavedEnhanced\EnslavedEnhanced.log` and keeps the
previous run as `EnslavedEnhanced.log.previous.log`. For a support report, attach both logs and the
relevant `.ini`. The Panel page's **Open log folder** and **Copy log path** buttons get you there.
The panel language is stored in `hudgui.ini` as `[Panel] Language=auto|en|es|fr|de|it|pt-BR|cs|hu|id|pl|ru|uk|ar`
(`auto` follows the Windows display language; `uk` is Ukrainian and `ar` is Arabic).

## Notes and known limitations

- **Vulkan required (DXVK edition):** you need a Vulkan-capable GPU and driver. The bundled DXVK 3.2 x32 files (`dxgi.dll`, `d3d10core.dll`, `d3d11.dll`) and `dxvk.conf` sit next to `Enslaved.exe`; delete those four plus `dinput8.dll` and `EnslavedEnhanced\` to return to the stock game.
- **AMD RDNA3/4 (Windows) binding model:** DXVK 3.2 keeps `VK_EXT_descriptor_heap` off on the AMD Windows driver by default because of driver bugs. `dxvk.conf` carries a commented `dxvk.enableDescriptorHeap = True` line (force the newer descriptor-heap path on) and `dxvk.enableDescriptorHeap = False` (force the older descriptor-buffer path); see the comments in that file.
- **Frame limiter and DXVK options:** the F10 -> Display frame rate lock (the built-in front-edge limiter) is the flattest cap: at 1080p it held 60.00 FPS (title-screen telemetry: front-edge sd 0.00-0.01 ms; gameplay frames 16.67 ms mean, max 18 ms). At 4K it only engages when your GPU can exceed the target. `dxvk.conf` also documents optional, commented-out DXVK settings: `dxvk.maxFrameRate = 60` (DXVK's own cap, nearly as flat: p99 18-19 ms, one 29 ms outlier in 90 s), `dxvk.enableNvLowLatency2 = True` (NVIDIA low-latency path; switches on in DXVK, no measured frame-pacing change, its latency effect needs a hardware probe) and `dxvk.enableDescriptorHeap` for AMD RDNA3/4. `dxgi.maxFrameLatency = 1`, `dxgi.syncInterval = 1` and `dxvk.tearFree = True` showed no measurable pacing change in testing.
- **Texture streaming and GC:** `MonkeyEngine.ini` `[TextureStreaming] PoolSize=512` is already in the tuned config; 140 vs 512 vs 1024 and the GC interval (60/120/180 s) showed no measurable difference in hitches or memory (~980-990 MB working set) at 4K, so the stock 60 s GC interval is kept.
- **ReShade is optional:** it is not bundled or required. Run the ReShade Setup tool, point it at `Enslaved.exe` and keep the **Vulkan** API it selects by default (tested with ReShade 6.9.1; the layer lives under `C:\ProgramData\ReShade`): it wraps DXVK's Vulkan output and sees the real depth, and the mod's D3D10 HUD/overlay hooks chain in front of its wrapper. Setup writes the per-game `ReShade.ini` next to `Enslaved.exe`, which is required - without that file the Vulkan layer silently skips Enslaved. Set `[DEPTH] DepthCopyBeforeClears=1` in that `ReShade.ini` if you use depth effects. Do **not** choose the Direct3D 10/11/12 option: it writes a `dxgi.dll` into `Binaries\Win32`, replacing the bundled DXVK `dxgi.dll`, and the game crashes at startup creating its swap chain. Do not install ReShade as `dinput8.dll` either (it would replace the mod's loader). If you only use ReShade for other games, keep the global layer out of Enslaved with the Steam launch option `cmd /c "set DISABLE_VK_LAYER_reshade_1=1 && %command%"`.
- **Performance at 4K:** every optional visual effect can be switched off live in F10 -> Visuals (or `visuals.ini`). At 4K in Chapter 3 the biggest costs measured were shadow-mask denoise (~7 FPS), GTAO (~6-7 FPS), SMAA (~4-6 FPS), PCSS (~1-2 FPS) and Bloom (~1-1.5 FPS); material lighting presets, Specular AA, Texture LOD bias and Model LOD bias cost about 0-1 FPS. On faster GPUs the per-effect cost in milliseconds matters more than these frame-rate numbers, so turn off what you do not need. MSAA 2x/4x/8x and SSAA above 100% add their own cost and VRAM use.
- **Resolution is a next-launch setting:** the game's own RESOLUTION menu is inert while the patch is installed; use F10 -> Display or `display.ini` instead. Live resolution changes are not supported because this engine build crashes in its own live-resize path with a world loaded; save and restart.
- **Texture LOD bias:** 0 is the game's default. Negative values sharpen textures and -1 is a good starting point, but stronger values (-2 or -3) can make distant textures shimmer or look grainy during camera movement. SMAA softens this a little and SSAA reduces it further at a cost; MSAA does not change texture aliasing.
- **10-bit output:** under DXVK, 10-bit SDR output works in windowed/borderless mode only (the desktop window surface remains 8-bit). Steam's F12 screenshot may fail while a 10-bit backbuffer is active; set `TenBitOutput=0` in `display.ini` and restart if you need it.
- **Reversed-Z (opt-in, experimental):** set `D3D10ReversedDepth=1` under `[Display]` in `display.ini` to reduce Z-fighting in close camera zooms with a 32-bit float depth buffer (default `0` = stock depth; applies on the next launch; requires `D3D10HudFix=1`). It has been validated on the Chapter 5 cutscene/overlook (MSAA 1x and 4x), GTAO and the menu; other chapters are not yet re-validated with it enabled, and there is no F10 control.
- **Aspect ratios:** at 21:9, Bink cutscenes remain pillarboxed (the game's own media) and full-screen menus stay stretched. At 16:10 the main-menu capture keeps its 16:9-tuned framing and can look slightly narrower.
- **Chapter 13 guard:** the frame-cap guard is verified through the next two checkpoints.
- **D3D10 material shading quirks:** compared with the DX9/PS3 renderer, the engine's D3D10 (SM4) material shaders light skin, lashes and hair differently: direct sun-facing eyelashes look harsher (bright eye whites, crisp dark lash strokes) and the main-menu portrait shows thin orange hair-strand lines. No visual option changes this; it is a documented D3D10 vs D3D9 engine difference, not a patch bug.
- **Upgrading from 0.8.x:** existing `.ini` files and saves are kept as they are; the new INI files (`input.ini`, `photo.ini`, `audio.ini`, `comfort.ini`, `glyphs.ini`) are created with neutral defaults on first launch. Mouse in menus is always on (`[MenuMouse] Enabled` is ignored), the Enhanced keyboard/mouse layout applies to new `input.ini` files and Reset (existing custom bindings are kept), old glyph style numbers migrate automatically, and retired keys (foliage backlight, audio volume sliders) are ignored.
- **Legacy DX9 edition:** the DXVK-only features (MSAA above 1x, SMAA 1x, GTAO, PCSS, Classic/Enhanced material lighting, the D3D10/DXVK visual stack and reversed-Z) are not part of the 0.5.1 DX9 package.

## Credits and licence

- **FrankenSama** - project and tuning.
- **Dear ImGui 1.93.1** - MIT licence, Copyright (c) 2014-2026 Omar Cornut; bundled in `hudgui.asi`
  with its licence (`src/third_party/imgui/LICENSE.txt`).
- **DXVK 3.2** - zlib/libpng licence, Copyright (c) 2017 Philip Rebohle, 2019 Joshua Ashton,
  2019 Robin Kertels, 2023 Jeffrey Ellison; bundled unmodified as `dxgi.dll`, `d3d10core.dll`
  and `d3d11.dll` in the DXVK edition.
- **SMAA 1x** - MIT licence, Copyright (C) 2013 Jorge Jimenez, Jose I. Echevarria, Belen Masia,
  Fernando Navarro, Diego Gutierrez; the optional D3D10 `Post-AA (SMAA)` pass uses the SMAA
  reference shader and its lookup textures (`src/third_party/smaa/LICENSE.txt`).
- **XeGTAO** - MIT licence, Copyright (C) 2016-2021, Intel Corporation; the D3D10 GTAO shader
  helpers in `display.asi` (edge-weighted 4-neighbour normals, edge-aware 5x5 denoise and the
  64x64 Hilbert + R2 noise tile) are adapted from XeGTAO (`src/third_party/xegtao/LICENSE`).
- **Game-derived shader files** - the precompiled replacement blobs in
  `EnslavedEnhanced\shaderinject10\` and the shader sources under `src/shaders/sm4\` are modified
  versions of the game's own Unreal Engine 3 shaders (Epic Games / Ninja Theory) and are not
  original work or covered by the MIT licence.
- **Controller glyph atlases** - `EnslavedEnhanced\glyphs\` (PlayStation, Steam Deck, Switch Pro):
  the Steam Deck and Switch Pro sets are original artwork generated for this project by
  `tools\glyphs\make_glyphs.py` (MIT). The PlayStation set is built from the PS3 button art and
  PS3 skin A/B callout icons that ship inside the game itself (Ninja Theory / Bandai Namco; not
  covered by the MIT licence); the Xbox style uses the game's own shipped art. No Sony,
  Microsoft, Nintendo or Valve artwork is included.
- Everything else is original work by FrankenSama, MIT licensed; see `LICENSE`,
  `THIRD-PARTY-NOTICES.md` and the licence texts under `src/third_party/`. Release packages
  carry a single `README.txt` that reproduces the project licence and all required third-party
  notices.
- Not affiliated with or endorsed by Bandai Namco or Ninja Theory.

## Disclaimer

**AI disclosure**. Most source, including the hooks, scaling math, shader tooling and install
scripts, was generated from my directions. My role was to set the goals, supply reference captures
and targets, test every change in the game on real hardware and reject what didn't work, tune
values by eye against reference images, and to have the final say.
