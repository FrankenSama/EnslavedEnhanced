# Enslaved: Odyssey to the West - Enhanced

Quality-of-life plugin for **Enslaved: Odyssey to the West**

## What it does

- **Proper Resolution Scaling**: the in-game menu is inert, but with the patch you can render at any 16:9, 16:10 (Steam Deck) or 21:9 resolutions
- **Borderless Window**: Lets you play at render resolutions above your supported monitor screen (and it's honestly the better option)
- **16:10 (Steam Deck) & Ultrawide 21:9 Support**: 16:10 keeps the original hor FOV and gains vert+ view; 21:9 uses a Hor+ field of view mapped from the game's original value.
- **Visual Stack**: GT7 tonemapper + dither, 16-sample bloom, 15-tap high-quality motion blur, 32-tap rotated PCF shadows with PCSS soft shadows and shadow-mask denoise, SMAA 1x post-AA, GTAO ambient occlusion (works with MSAA Off/2x/4x/8x), Classic/Enhanced material lighting (skin wrap, foliage backlight, reshaded lighting) and specular AA, SSAA, native D3D10 MSAA, Texture LOD bias, 10-bit SDR output, higher quality water reflections, foliage/Massive-LOD distance fixes and a Model LOD bias slider
- **Native D3D10 through DXVK 3.2 x32 (Vulkan)**: the DXVK edition bundles the unmodified DXVK 3.2 x32 DLLs and starts the game's native D3D10 renderer by default; a Vulkan-capable GPU and driver are required
- **HUD Scaling fixes, Hide HUD, Text Scaling (including subtitles)**
- **VSync Toggle** 
- **Framerate Cap** (Automatically caps the frame rate around Chapter 13 where Pigsy can stall above 60 FPS)
- **RTSS-Style Front-Edge Sync Framerate Limiter** (flat frametimes at the cost of some minor latency; similar to console game's smoothness)
- **F10 / L3+R3 Settings panel**, localized in 11 languages: English, Español, Français, Deutsch,
  Italiano, Português (Brasil), Čeština, Magyar, Bahasa Indonesia, Polski and Русский (automatic
  Windows language detection or a selector on the Panel tab; panel only - the game's text and
  subtitles are unchanged)
- **Check for updates** button on the Panel tab (queries the latest GitHub release and links to it)
- **Startup logos skip**
- **Optional debug menu**

## Screenshots

**DXVK edition - 4K before/after gallery (2026-12-26):** clean 4K captures of the native D3D10 -> DXVK 3.2 line. Full-resolution 3840x2160 frames are in [`assets/screenshots/4k/`](assets/screenshots/4k/), and the full gallery with captions and capture notes is in [`assets/screenshots/README.md`](assets/screenshots/README.md).

**Overall look - enhancements off vs full stack (Chapter 3 forest):**

![Overall before/after](assets/screenshots/04-before-after-overall.jpg)

**D3D10 HUD fix - stock overbright HUD vs corrected HUD:**

![D3D10 HUD fix before/after](assets/screenshots/05-before-after-hud-fix.jpg)

**High-quality motion blur - off vs on while spinning the camera:**

![Motion blur before/after](assets/screenshots/15-before-after-motion-blur.jpg)

**Motion blur - stock engine shader (vanilla) vs the 15-tap replacement (matched camera spin):**

![Motion blur vanilla vs enhanced](assets/screenshots/19-before-after-motion-blur-vanilla.jpg)

Each comparison image is a plain side-by-side pair in the same style as the HUD/ultrawide GIFs below: two full 1920x1080 frames, with the small black corner label naming the difference (left = before/off/classic, right = after/on/enhanced). Each pair is also available as two separate 1920x1080 frames in [`assets/screenshots/individual/`](assets/screenshots/individual/). Close-up zoom-ins of the areas that actually change (SMAA, MSAA, GTAO, PCSS, material lighting, Skin wrap, Foliage backlight, Specular AA, Motion blur vanilla vs enhanced) are in [`assets/screenshots/zoom/`](assets/screenshots/zoom/) as side-by-side pairs and individual 1920x1080 crops. More comparisons: [SMAA 1x](assets/screenshots/06-before-after-smaa.jpg) | [Native D3D10 MSAA 4x](assets/screenshots/07-before-after-msaa.jpg) | [GTAO](assets/screenshots/08-before-after-gtao.jpg) | [GTAO with MSAA 4x](assets/screenshots/20-before-after-gtao-msaa.jpg) | [PCSS shadows](assets/screenshots/09-before-after-pcss.jpg) | [Material lighting](assets/screenshots/10-before-after-material-lighting.jpg) | [Skin wrap](assets/screenshots/11-before-after-skin-wrap.jpg) | [Foliage backlight](assets/screenshots/12-before-after-foliage-backlight.jpg) | [Reshaded lighting](assets/screenshots/13-before-after-reshaded-lighting.jpg) | [Specular AA](assets/screenshots/14-before-after-specular-aa.jpg) | [Water reflections](assets/screenshots/16-before-after-water-reflections.jpg)

4K hero shots: [Chapter 3 forest](assets/screenshots/4k/hero-forest-chapter3.jpg) | [Chapter 5 overlook with HUD](assets/screenshots/4k/hero-overlook-chapter5-hud.jpg) | [Chapter 5 overlook, clean](assets/screenshots/4k/hero-overlook-chapter5-clean.jpg) | [Main menu](assets/screenshots/4k/hero-main-menu.jpg)

**Settings panel (new Material lighting dropdowns and toggle-only PCSS/GTAO):**

![Material lighting panel](assets/screenshots/17-panel-material-lighting.jpg)

![PCSS and GTAO panel](assets/screenshots/18-panel-pcss-gtao.jpg)

**Older screenshots (0.5.1 / 0.5.0 line):**

**Settings panel:**

![F10 settings panel](assets/panel-1080.jpg)

**HUD fixes**

![HUD fixes comparison](assets/hud-compare.gif)

**16:9 vs 21:9**

![Ultrawide comparison](assets/ultrawide-compare.gif)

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
- The native Direct3D 10 renderer (`AllowD3D10=True` in your user `MonkeyEngine.ini`, or
  `-d3d10`) is allowed and its overbright HUD is fixed by default (GitHub issue #1): the patch
  composites the HUD/canvas pass and the depth-tested UI/hologram passes (Locator/command ring,
  Trip Shop / Level Up wheel, menu holo overlays) in LDR so they keep their normal colours and
  scene occlusion, while Chapter 3/5 scene smoke stays in the HDR target. Set
  `[Display] D3D10HudFix=0` in `display.ini` for the stock D3D10 HUD path. Native D3D10 MSAA is
  capped to 1x by default for smooth 4K performance; choose **Off / 2x / 4x / 8x** in the F10
  **Visuals > Supersampling > Anti-aliasing > MSAA** row or set `[Display] D3D10MaxMsaa=1/2/4/8` in `display.ini`
  (`0` = engine stock; applies on the next launch, requires `D3D10HudFix=1`). The DXVK loader
  raises `MonkeyEngine.ini` `MaxMultisamples` to the requested cap when it is lower, so fresh
  configs still honour the selection. GTAO works at every MSAA level (Off/2x/4x/8x): for MSAA
  scenes the multisampled scene depth is resolved to a single-sample depth texture for the AO
  passes and the AO shade is multiplied into the MSAA HDR target before the engine's colour
  resolve. D3D9 runs never load D3D10/DXGI or install the D3D10
  hooks. The D3D9-only display, panel and frame-cap features still apply only to the D3D9
  renderer.
- A live resolution change is not supported. Save the setting and restart: this engine build
  crashes inside its own live-resize path with a world loaded.
- At 21:9, Bink cutscenes remain pillarboxed (the game's own media) and full-screen menus stay
  stretched. At 16:10 the main-menu capture keeps the 16:9-tuned framing and can read slightly
  narrower.
- The Chapter 13 frame-cap guard is verified through the next two checkpoints.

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
  64x64 Hilbert + R2 noise tile) are adapted from XeGTAO (`src/third_party/xegtao/LICENSE.txt`).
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
