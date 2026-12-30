# Third-party notices

Components bundled with or linked into Enslaved Enhanced, and the terms they
come under. Except where noted below, nothing here is modified; the licence
text of each component is kept beside its source.

## Release packaging and notices (0.5.1+)

Release packages ship a single plain-text `README.txt` (no separate
`LICENSE.txt` or `THIRD-PARTY-NOTICES.txt` files). That `README.txt`
reproduces the project MIT licence and every third-party notice required for
the binaries in the package. The full licence texts also stay in the source
repository: `LICENSE`, `src/third_party/imgui/LICENSE.txt`,
`src/third_party/smaa/LICENSE.txt`, `src/third_party/cmaa2/LICENSE.txt` and
`src/third_party/xegtao/LICENSE` (plus the adapted-code notice in
`src/shaders/gtao/ee_gtao_common.hlsl`).

## Dear ImGui 1.93.1

- **Used by:** `hudgui.asi`, the in-game settings panel.
- **Location:** `src/third_party/imgui/` (core, `backends/imgui_impl_dx9`,
  `backends/imgui_impl_win32`).
- **Licence:** MIT. Copyright (c) 2014-2026 Omar Cornut. Full text in
  `src/third_party/imgui/LICENSE.txt`; the notice is also reproduced in the
  release `README.txt`.
- **Modifications:** none. The bundled files are byte-for-byte from the
  v1.93.1 release archive. The embedded `imstb_rectpack.h`, `imstb_textedit.h`
  and `imstb_truetype.h` headers are Dear ImGui's copies of Sean Barrett's
  public-domain stb libraries and keep their upstream notices.
- **Why this version:** `master` was a work-in-progress build at the time of
  adoption (`1.93.2 WIP`); a tagged release is the right thing to vendor.

MIT requires the copyright notice and permission notice to be included in all
copies or substantial portions of the software. `src/third_party/imgui/LICENSE.txt`
is that notice; it ships with this repository and with any build that links
the panel.

## SMAA 1x (bundled in the optional D3D10 post-AA pass)

- **Used by:** the optional `Post-AA (SMAA)` pass in `display.asi`
  (`d3d10_postaa.inc` / `d3d10_smaa_data.inc`), and the tracked source
  `src/shaders/postaa/SMAA.hlsl` with its wrapper `ee_postaa_smaa.hlsl`.
- **Location:** `src/third_party/smaa/LICENSE.txt` (licence); reference shader
  and precomputed lookup textures from https://github.com/iryoku/smaa
  (SMAA.hlsl, AreaTex.h, SearchTex.h).
- **Licence:** MIT. Copyright (C) 2013 Jorge Jimenez, Jose I. Echevarria,
  Belen Masia, Fernando Navarro, Diego Gutierrez. The MIT notice is
  reproduced in `src/third_party/smaa/LICENSE.txt`, in the generated
  shader/data headers and in the release `README.txt`.
- **Modifications:** the reference `SMAA.hlsl` is used with explicit sampler
  register bindings (`LinearSampler` s0, `PointSampler` s1) and
  SMAA_PRESET_HIGH + luma edge detection; small entry-point wrappers
  (`src/shaders/postaa/ee_postaa_smaa.hlsl`, with `SMAA.hlsl` alongside) adapt
  it to the pass's full-screen VS, compiled offline with fxc to SM4 (`EdgePS`,
  `WeightPS`, `NeighborhoodPS`). The reference `AreaTex` (160x560 RG8) and
  `SearchTex` (64x16 R8) lookup textures are embedded unchanged as byte
  arrays. The pass is off by default.

## XeGTAO (GTAO shader helpers in display.asi)

- **Used by:** the D3D10 GTAO pass in `display.asi` (`d3d10_gtao.inc`,
  `d3d10_gtao_data.inc`, tracked HLSL under `src/shaders/gtao/`): edge-weighted
  4-neighbour depth normals, `GTAOEdgeWeights`, the edge-aware 5x5 denoise
  (neighbour symmetrisation, leak term, 0.85 diagonal weight, sharp 1.2 centre
  weight) and the 64x64 Hilbert + R2 noise tile.
- **Location:** upstream <https://github.com/GameTechDev/XeGTAO> (archived
  read-only by Intel on 2024-04-22), files `XeGTAO.h`, `XeGTAO.hlsli`; MIT
  licence. The local reference copy is `src/third_party/xegtao/` (`LICENSE`,
  `XeGTAO.h`, `XeGTAO.hlsli`).
- **Licence:** MIT. Copyright (C) 2016-2021, Intel Corporation; authors Filip
  Strugar and Steve Mccalla. The notice is reproduced in
  `src/third_party/xegtao/LICENSE`, in `src/shaders/gtao/ee_gtao_common.hlsl`
  and in the DXVK-edition release `README.txt`.
- **Modifications:** not a wholesale replacement. The GTAO pipeline stays our
  own `ps_4_0` pixel-shader passes with quarter-res raw R24 depth, temporal
  reprojection and full-res multiply apply; only the XeGTAO edge-weight/normal
  formulas, edge-aware denoise weights and 64x64 Hilbert+R2 noise scheme were
  adapted to our RGBA16F packed mask layout and temporal resolve. Changes are
  stated in the shader headers and `docs/reference/FINDINGS.md` (F-319).

## Intel CMAA2 (research source only - not bundled)

- **Status:** the in-engine CMAA was replaced by SMAA 1x on the D3D10 path and
  by ReShade CMAA2 (Tier 3) earlier; nothing from this section is compiled
  into a shipped Enslaved Enhanced binary. ReShade brings its own copy and
  licence when a player installs it.
- **Location:** tracked legacy derivative source at
  `src/shaders/postaa/ee_postaa_d3d10.hlsl` (kept for history, not compiled
  into the shipped pass) and the archived port at
  `research/experiments/exp-030-shader-injection/shaders/EECMAA.usf`; licence
  text in `src/third_party/cmaa2/LICENSE.txt`.
- **Licence:** Apache-2.0. Copyright (c) 2018, Intel Corporation; CMAA2 by
  Filip Strugar / GameTechDev (https://github.com/GameTechDev/CMAA2).
- **Modifications:** the archived port took CMAA2's edge-detection and local
  shape-blend code into standalone `ps_3_0` stages; the long-edge linelist
  pass and compute paths were removed. `src/shaders/postaa/ee_postaa_d3d10.hlsl`
  is a further D3D10 port of that derivative (EdgePS -> local shape blend).
  These archive/legacy files are Derivative Works and the changes are stated
  here and in the shader headers.

Apache-2.0 requires a copy of the licence and prominent notices on modified
files; `src/third_party/cmaa2/LICENSE.txt` remains for the archived and legacy
research sources. Neither is referenced by a shipped binary.

## DXVK 3.2 (DXVK edition only)

- **Used by:** `dxgi.dll`, `d3d10core.dll` and `d3d11.dll` in the DXVK edition,
  the Vulkan translation layer for the game's native **D3D10** renderer (the
  edition ran on D3D9 through DXVK during early research; it now targets
  D3D10 -> DXVK 3.2 -> Vulkan).
- **Location:** package root, next to `dinput8.dll` (x32 DLLs).
- **Licence:** zlib/libpng. Full text below.
- **Modifications:** none. The DLLs are the official 3.2 x32 release.
  `dxvk.conf` beside them is this patch's own settings file, not a DXVK file.
- **Why this version:** 3.2 is the pinned release validated with the game; the
  D3D10 path was validated with `dxgi.dll` `A5AB119D...`, `d3d10core.dll`
  `1EAF57A8...`, `d3d11.dll` `7D2AA2EB...` (DXVK 3.2 x32).

```
                  Copyright (c) 2017 Philip Rebohle
                  Copyright (c) 2019 Joshua Ashton
                  Copyright (c) 2019 Robin Kertels
                  Copyright (c) 2023 Jeffrey Ellison

                          zlib/libpng license

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

- The origin of this software must not be misrepresented; you must not
  claim that you wrote the original software. If you use this software
  in a product, an acknowledgment in the product documentation would be
  appreciated but is not required.

- Altered source versions must be plainly marked as such, and must not
  be misrepresented as being the original software.

- This notice may not be removed or altered from any source distribution.
```

The DXVK edition reproduces this notice in the release `README.txt` (the
package ships only `README.txt`, the unmodified DLLs and `dxvk.conf`). The
standard edition does not include DXVK.

## Controller glyph atlases (DXVK edition)

- **Used by:** `glyphs.asi` for F10 -> Controls -> Controller glyphs.
- **Location:** `assets/glyphs/<style>/{buttons,large,small,dlc2,menu_a,menu_b}.dds`
  in the source tree, staged as `EnslavedEnhanced\glyphs\<style>\` in the DXVK
  edition package (`playstation`, `steamdeck`, `switchpro`; 18 BC3 DDS files:
  four button-font atlas pages plus the A/B menu callout icons). Style 0
  ("Xbox") uses the game's own stock art and has no files here.
- **PlayStation style (game art, not original work):** the `playstation` atlases
  are built from the PS3 button art and PS3 skin callout icons that ship inside
  the PC game itself: the `Eurostile30Buttons_PS3`, `Eurostile30LargeButtons_PS3`,
  `FontSmallButtons_PS3` and DLC `Eurostile30LargeButtons2_PS3` button pages
  (`Fonts_PS3.upk`, `DLCFonts_PS3.upk`) and the PS3 skin `a_button_alpha_ps3` /
  `b_button_alpha_ps3` menu callout icons (`Frontend_Skins.upk`).
  `tools/glyphs/make_glyphs.py` crops each shipped PS3 glyph from its PS3 cell
  and re-lays it into the matching logical Xbox 360 cell rectangles at 4x
  scale; the only drawn cells are the START/BACK pills (the shipped PS3 pages
  have no such glyphs). This art is (c) Ninja Theory / Bandai Namco (and its
  licensors), is not covered by the project's MIT licence, and is included only
  so the PlayStation style renders the game's own PS3 button art. The shipped
  PS3 pages were exported from the game packages with UE Viewer.
- **Steam Deck and Switch Pro styles (own-generated art):** generated by
  `tools/glyphs/make_glyphs.py` (Pillow + numpy; own BC3/DXT5 block encoder).
  The glyph shapes are simple geometric controller symbols drawn from scratch
  by the generator; no Sony, Microsoft, Nintendo or Valve artwork, fonts or
  icon sets are used. The menu callout icons are swapped in at render time for
  the game's own small button textures; the stock textures are not copied into
  the package.
- **Licence:** the own-generated Steam Deck / Switch Pro art is original work
  by FrankenSama, covered by the project's MIT licence. Platform names and
  marks (Xbox, PlayStation, Steam Deck, Switch Pro) belong to their respective
  owners and are used only to describe which controller symbols a style shows.

## Game-derived shader sources and replacement blobs (not original work)

The visual shader stack is built by modifying the game's own Unreal Engine 3
shaders. These files are **not** original work by this project and are **not**
covered by the project's MIT licence:

- `shaderinject10\ps\*.bin` (2,273 precompiled SM4 blobs: 63 post / bloom /
  shadow / motion-blur replacements and 2,210 material-map replacements) and
  `shaderinject10\families\*.bin` (4 uber-post fallbacks) are modified versions
  of the game's cooked shaders, keyed by the original bytecode hash. Together
  with the PlayStation glyph atlases (game art, see above) they are the
  game-derived files in the DXVK edition package and are required for the
  patch's selected features to run.
- `src/shaders/sm4\*.usf` are tracked copies of the game's Unreal Engine 3
  shader sources and this project's modified variants, used only to rebuild
  those blobs offline. They are not compiled or shipped at runtime. Most keep
  the original Epic Games copyright header; some retain Ninja Theory
  copyright notices and an embedded `dqconv.c` notice (University of Dublin,
  Trinity College) from the game sources.
- The small precompiled SM4 blobs embedded in `display.asi` (HUD overlay
  VS/PS, shadow-mask denoise, GTAO and the SMAA wrapper) and `hudgui.asi`
  (Dear ImGui D3D10 backend) are this project's own HLSL compiled offline,
  except the SMAA-derived parts carrying the SMAA notice above and the GTAO
  helpers adapted from XeGTAO carrying the notice above.

The game's own licence/EULA continues to govern these shader files and the
PlayStation glyph atlases. No other game files are bundled in any package.

## Not bundled

- **ReShade** - not bundled; optional external Vulkan implicit layer
  (`C:\ProgramData\ReShade\ReShade32.json` if installed), brings its own
  licence. It is not required; the D3D10 hooks work without it. If a global
  ReShade layer is installed for other games, Enslaved can skip it per app
  with the environment variable `DISABLE_VK_LAYER_reshade_1=1`.
- **DXVK** - not included in the standard (main) release; the DXVK edition
  package bundles the unmodified official 3.2 x32 `dxgi.dll` / `d3d10core.dll`
  / `d3d11.dll` DLLs with the notice above.
- **dgVoodoo2** - not used. Its redistribution terms are restrictive.
