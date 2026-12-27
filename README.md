# Enslaved: Odyssey to the West - Enhanced

Quality-of-life plugin for **Enslaved: Odyssey to the West**

## Two editions

Enslaved Enhanced ships in two editions. Both are drag-and-drop zips that live beside `Enslaved.exe` and never modify the game's files on disk.

| Edition | Version | Renderer | Status |
|---|---|---|---|
| **DXVK edition** | **0.8.0** | Native Direct3D 10 -> DXVK 3.2 x32 -> Vulkan | **Recommended** - active development, needs a Vulkan-capable GPU and driver. |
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
- **F10 / L3+R3 Settings panel**, localized in 11 languages: English, Español, Français, Deutsch,
  Italiano, Português (Brasil), Čeština, Magyar, Bahasa Indonesia, Polski and Русский; panel only.
- **Check for updates** button on the Panel tab (queries the latest GitHub release and links to it)
- **Startup logos skip**
- **Optional debug menu**

**VISUALS**
- GT7 tonemapper
- High Quality Motion Blur
- Percentage-Closer Soft Shadows (PCSS)
- Anti-Aliasing (SSAA, MSAA, SMAA 1X)
- Ground Truth Ambient Occlusion (GTAO)
- Classic/Enhanced Material Lighting (Skin Wrap, Foliage Backlight, Reshaded Lighting) 
- Specular Anti Aliasing
- Texture & Model LOD bias
- 10-bit SDR output
- Higher Quality Water Reflections
- foliage/Massive-LOD distance fixes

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

To uninstall, run `uninstall.bat` from that folder, or delete
`dinput8.dll` and the `EnslavedEnhanced` folder.

Uninstalling does not undo the engine settings written to your user
`MonkeyEngine.ini`. To return to stock, set `AllowD3D10=False` under
`[SystemSettings]` and, if you used MSAA, set `MaxMultisamples=1` there.

## Controls

- **F10** / **L3+R3** - settings panel (HUD, Display, Visuals, Panel). **Esc** closes it.
- Debug menu, if enabled - Backspace+Escape (or Back+Start / Select+Start).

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
│  └─ introskip.ini
└─ shaderinject10\
   ├─ ps\*.bin         (2,273 precompiled SM4 shader replacements)
   └─ families\*.bin   (4 uber-post fallbacks)
```

An existing `.ini` is never overwritten by an update; delete one and the next launch recreates it
with the current defaults. The patch writes `EnslavedEnhanced\EnslavedEnhanced.log` and keeps the
previous run as `EnslavedEnhanced.log.previous.log`. For a support report, attach both logs and the
relevant `.ini`. The Panel page's **Open log folder** and **Copy log path** buttons get you there.
The panel language is stored in `hudgui.ini` as `[Panel] Language=auto|en|es|fr|de|it|pt-BR|cs|hu|id|pl|ru`
(`auto` follows the Windows display language).

## Notes and known limitations

- The DXVK edition needs a Vulkan-capable GPU and driver. The bundled DXVK 3.2 x32 files
  (`dxgi.dll`, `d3d10core.dll`, `d3d11.dll`) and `dxvk.conf` sit beside `Enslaved.exe`; delete
  those four plus `dinput8.dll` and `EnslavedEnhanced\` to return to stock.
- ReShade is not bundled or required. If a global ReShade Vulkan layer is installed for other
  games, set Enslaved's Steam launch options to `cmd /c "set DISABLE_VK_LAYER_reshade_1=1 && %command%"`
  to keep that layer out of this game.
- Every optional visual feature has a live off switch (F10 > Visuals; `visuals.ini`). At 4K the
  largest GPU costs measured in Chapter 3 were shadow-mask denoise (~7 FPS), GTAO (~6-7 FPS),
  Post-AA SMAA (~4-6 FPS), PCSS (~1-2 FPS) and Bloom (~1-1.5 FPS); material lighting presets,
  Specular AA, MipBias and ModelLodBias measured ~0-1 FPS. On faster GPUs the per-effect cost in
  milliseconds is what matters, so turn off what you do not need.
- The game's own RESOLUTION row is inert while the patch is installed; use the F10 Display page or
  `display.ini` instead.
- **Texture LOD bias**: 0 = the game's default. Negative values sharpen textures (-1 Recommended), but strong negative values (-2/-3) can shimmer or look grainy on distant textures during camera motion; SMAA softens some of it and SSAA reduces it further at a cost, while MSAA does not change texture aliasing.
- A live resolution change is not supported. Save the setting and restart: this engine build
  crashes inside its own live-resize path with a world loaded.
- At 21:9, Bink cutscenes remain pillarboxed (the game's own media) and full-screen menus stay stretched; at 16:10 the main-menu capture keeps the 16:9-tuned framing and can read slightly narrower.
- The Chapter 13 frame-cap guard is verified through the next two checkpoints.
- The DXVK-only features above (MSAA above 1x, SMAA 1x, GTAO, PCSS, Classic/Enhanced material lighting dropdowns, the D3D10/DXVK visual stack and reversed-Z) are not part of the 0.5.1 DX9 package.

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
