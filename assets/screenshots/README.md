# Screenshot gallery - DXVK edition 4K before/after showcase (2026-12-26)

> **Note (F-374):** the foliage backlight comparisons (`12-before-after-foliage-backlight.jpg` and the `foliage-backlight-*` 4k/individual/zoom captures) document a material preset that has since been removed from the mod; the images are kept as historical captures of that build.

Clean 4K captures taken on the local `dxvk-edition` line (F-314 binaries for most pairs, the fixed F-317
`display.asi` for the F-318 motion-blur comparison, the F-319 `display.asi` for GTAO
(F-317 depth fix + XeGTAO cherry-picks), and the F-322 `display.asi` for GTAO with MSAA 4x) running
the game's native **Direct3D 10** renderer through **DXVK 3.2 x32** to Vulkan at 3840x2160 borderless.
All capture frames come from the D3D10 backbuffer read just before present, so there is no RTSS OSD
or NVIDIA overlay baked into the images. ReShade was disabled for the runs; subtitles were disabled;
the gameplay HUD was hidden with the patch's own **HideHud** option for cleaner stills except in the
HUD-fix pair. Owner configs and saves were backed up and restored byte/mtime-identical after every run.

Everything here is free to use when posting the mod on GitHub or Nexus Mods. The comparison images are
3840x1080 JPEGs: two full 1920x1080 frames side by side (left = before/off/classic, right =
after/on/enhanced), each with the small black corner label naming the difference, in the same style
as the existing `assets/hud-compare.gif` / `assets/ultrawide-compare.gif` GIFs.

Every side-by-side comparison is also available as two **individual 1920x1080 frames** (each with
its corner label) in [`individual/`](individual/), for posting or uploading one state at a time.
Close-up zoom comparisons for SMAA, MSAA, GTAO (1x and MSAA 4x), PCSS, material lighting, Skin wrap, Foliage backlight,
Specular AA and Motion blur (vanilla vs enhanced) (cropped on the area where the effect shows, not the whole frame) are in [`zoom/`](zoom/).

## Comparison images (`assets/screenshots/`)

| File | Left label | Right label | What it shows |
|---|---|---|---|
| [`04-before-after-overall.jpg`](04-before-after-overall.jpg) | ENHANCEMENTS OFF | ENHANCEMENTS ON | Chapter 3 forest: all optional visual effects off (neutral shaders, stock tonemap/bias) vs the full Enhanced stack (GTAO, PCSS, SMAA 1x, material lighting, Specular AA Toksvig, Bloom). Every effect toggles live in F10 -> Visuals; both frames are the same build. |
| [`05-before-after-hud-fix.jpg`](05-before-after-hud-fix.jpg) | HUD FIXES OFF | HUD FIXES ON | Stock D3D10 HUD path (`D3D10HudFix=0`, bars blown out, icons washed away) vs the fixed LDR HUD overlay (default). Still version of `assets/hud-compare.gif`. |
| [`06-before-after-smaa.jpg`](06-before-after-smaa.jpg) | SMAA OFF | SMAA ON | SMAA 1x post-AA off vs on (Chapter 3 forest, HUD hidden). Live toggle. |
| [`07-before-after-msaa.jpg`](07-before-after-msaa.jpg) | MSAA OFF | MSAA 4X | Native D3D10 MSAA Off (1x) vs 4x (Chapter 3 forest; SMAA and GTAO off so only geometric edges differ). Applies on launch. |
| [`08-before-after-gtao.jpg`](08-before-after-gtao.jpg) | GTAO OFF | GTAO ON | GTAO off vs on at the default 100% strength (Chapter 3 forest, frozen camera, HUD hidden, F-319 build (F-317 depth fix + XeGTAO cherry-picks)). Contact occlusion darkens grass bases, ferns, debris and the character; a 200% boosted reference frame is in `4k/gtao-on-200-boosted.jpg`. |
| [`09-before-after-pcss.jpg`](09-before-after-pcss.jpg) | PCSS OFF | PCSS ON | Fixed 10-texel PCF vs contact-hardening PCSS (Chapter 5 overlook, matched camera). Subtle in a still; clearest on long shadows and in motion. |
| [`10-before-after-material-lighting.jpg`](10-before-after-material-lighting.jpg) | MATERIAL LIGHTING CLASSIC | MATERIAL LIGHTING ENHANCED | All three material lighting presets Classic vs Enhanced (Chapter 5 overlook, matched camera). |
| [`11-before-after-skin-wrap.jpg`](11-before-after-skin-wrap.jpg) | SKIN WRAP CLASSIC | SKIN WRAP ENHANCED | Skin wrap preset alone (Enhanced 0.65): wrapped light past the terminator on PHONG materials. |
| [`12-before-after-foliage-backlight.jpg`](12-before-after-foliage-backlight.jpg) | FOLIAGE BACKLIGHT CLASSIC | FOLIAGE BACKLIGHT ENHANCED | Foliage backlight preset alone (Enhanced 0.65), rotated Chapter 5 view: transmitted light on leaves, grass and other backlit surfaces. |
| [`13-before-after-reshaded-lighting.jpg`](13-before-after-reshaded-lighting.jpg) | RESHADED LIGHTING CLASSIC | RESHADED LIGHTING ENHANCED | Reshaded lighting preset alone (Enhanced 0.55): Fresnel-weighted grazing specular sheen. |
| [`14-before-after-specular-aa.jpg`](14-before-after-specular-aa.jpg) | SPECULAR AA CLASSIC | SPECULAR AA TOKSVIG | Classic width heuristic vs Toksvig-style normal-variance Specular AA. Shown with the hidden `SpecularAAStrength=1.0` / `SpecularAAVariance=512` setting so the difference is visible; shipped defaults are 0.5 / 64. |
| [`15-before-after-motion-blur.jpg`](15-before-after-motion-blur.jpg) | MOTION BLUR OFF | MOTION BLUR ON | Off vs the 15-tap replacement motion blur while the camera sweeps (Chapter 3 forest; ON run logs `55D5A193` active). Separate `MotionBlur=False`/`True` launches with deterministic mouse sweeps. |
| [`16-before-after-water-reflections.jpg`](16-before-after-water-reflections.jpg) | WATER REFLECTIONS STOCK | WATER REFLECTIONS ENHANCED | Stock 256 / cached capture vs 1024 every-frame capture (Chapter 5 overlook). Subtle in a still; clearest in motion. Applies on next launch. |
| [`19-before-after-motion-blur-vanilla.jpg`](19-before-after-motion-blur-vanilla.jpg) | MOTION BLUR VANILLA | MOTION BLUR ENHANCED | Engine's stock 5-tap motion-blur shader (vanilla) vs the mod's 15-tap jittered, depth-guarded replacement, captured during a full-width camera spin in Chapter 3 forest (matched frames from separate launches). Left shows the stock 5-tap ghosting/stepping and smear across depth edges; right shows the smooth 15-tap blur with the character kept crisp. Vanilla run: `55D5A193` replacement blob temporarily removed so the engine's own SM4 shader runs (rest of the mod, HUD hide and capture hook stay active). |
| [`20-before-after-gtao-msaa.jpg`](20-before-after-gtao-msaa.jpg) | GTAO OFF - MSAA 4X | GTAO ON - MSAA 4X | GTAO off vs on at the default 100% strength with native 4x MSAA active (Chapter 3 forest, frozen camera, HUD hidden, F-322 build). Shows that GTAO now works with MSAA 2x/4x/8x; the MSAA path resolves the multisampled depth to 1x for the AO passes and applies the AO shade before the engine's colour resolve, and the AO map matches the 1x pair 08. |
| [`17-panel-material-lighting.jpg`](17-panel-material-lighting.jpg) | - | - | Clean F10 -> Visuals -> Material lighting (D3D10) panel crop (1700x1180): dropdowns and plain-language hints. |
| [`18-panel-pcss-gtao.jpg`](18-panel-pcss-gtao.jpg) | - | - | Clean F10 -> Visuals -> Shadows (PCSS) and Ambient occlusion (GTAO) toggle-only rows (1700x1180). |

### 4K individual frames (`assets/screenshots/4k/`)

| File | Scene / what it shows |
|---|---|
| [`hero-forest-chapter3.jpg`](4k/hero-forest-chapter3.jpg) | Chapter 3 forest, full Enhanced stack, HUD hidden |
| [`hero-overlook-chapter5-hud.jpg`](4k/hero-overlook-chapter5-hud.jpg) | Chapter 5 overlook, full stack, fixed HUD visible |
| [`hero-overlook-chapter5-clean.jpg`](4k/hero-overlook-chapter5-clean.jpg) | Chapter 5 overlook, full stack, HUD hidden |
| [`hero-main-menu.jpg`](4k/hero-main-menu.jpg) | Main menu (fixed D3D10 HUD/holo path) |
| [`overall-off.jpg`](4k/overall-off.jpg) / [`overall-on.jpg`](4k/overall-on.jpg) | Chapter 3, visual stack neutral vs full Enhanced stack |
| [`hud-fix-off.jpg`](4k/hud-fix-off.jpg) / [`hud-fix-on.jpg`](4k/hud-fix-on.jpg) | Stock overbright HUD (`D3D10HudFix=0`) vs fixed HUD (default) |
| [`smaa-off.jpg`](4k/smaa-off.jpg) / [`smaa-on.jpg`](4k/smaa-on.jpg) | SMAA 1x off vs on (Chapter 3) |
| [`msaa-1x.jpg`](4k/msaa-1x.jpg) / [`msaa-4x.jpg`](4k/msaa-4x.jpg) | Native D3D10 MSAA Off (1x) vs 4x (SMAA off, GTAO off) |
| [`gtao-off.jpg`](4k/gtao-off.jpg), [`gtao-on-default.jpg`](4k/gtao-on-default.jpg), [`gtao-on-200-boosted.jpg`](4k/gtao-on-200-boosted.jpg) | GTAO off, on at default 100%, and at 200% strength (boosted only to make the darkening easy to see); F-319 build (F-317 depth fix + XeGTAO cherry-picks) |
| [`gtao-msaa-4x-off.jpg`](4k/gtao-msaa-4x-off.jpg) / [`gtao-msaa-4x-on.jpg`](4k/gtao-msaa-4x-on.jpg) | GTAO off vs on with native MSAA 4x active (Chapter 3 forest, frozen camera, HUD hidden, F-322 build) |
| [`pcss-off.jpg`](4k/pcss-off.jpg) / [`pcss-on.jpg`](4k/pcss-on.jpg) | PCSS off (fixed PCF) vs on (Chapter 5 overlook, matched camera) |
| [`material-classic.jpg`](4k/material-classic.jpg) / [`material-enhanced.jpg`](4k/material-enhanced.jpg) | Material lighting Classic vs all three presets Enhanced (Chapter 5 overlook) |
| [`foliage-backlight-classic.jpg`](4k/foliage-backlight-classic.jpg) / [`foliage-backlight-enhanced.jpg`](4k/foliage-backlight-enhanced.jpg) | Foliage backlight Classic vs Enhanced (rotated Chapter 5 view) |
| [`motion-blur-off.jpg`](4k/motion-blur-off.jpg) / [`motion-blur-on.jpg`](4k/motion-blur-on.jpg) | Motion blur off vs 15-tap replacement on while the camera sweeps (Chapter 3) |
| [`motion-blur-vanilla.jpg`](4k/motion-blur-vanilla.jpg) / [`motion-blur-enhanced.jpg`](4k/motion-blur-enhanced.jpg) | Motion blur during the Chapter 3 camera spin: engine's stock 5-tap shader (vanilla) vs the mod's 15-tap replacement (matched frames, F-318) |
| [`water-reflections-stock.jpg`](4k/water-reflections-stock.jpg) / [`water-reflections-enhanced.jpg`](4k/water-reflections-enhanced.jpg) | Water reflections stock 256/cached vs 1024 every frame (Chapter 5 overlook) |

### Individual comparison frames (`assets/screenshots/individual/`)

Each side-by-side image above is also split into its two original 1920x1080 frames here (same corner labels):

| Pair | Before / off / classic / stock frame | After / on / enhanced frame |
|---|---|---|
| 04 Overall (Ch3 forest) | [`04-overall-off.jpg`](individual/04-overall-off.jpg) - ENHANCEMENTS OFF | [`04-overall-on.jpg`](individual/04-overall-on.jpg) - ENHANCEMENTS ON |
| 05 D3D10 HUD fix | [`05-hud-fix-off.jpg`](individual/05-hud-fix-off.jpg) - HUD FIXES OFF | [`05-hud-fix-on.jpg`](individual/05-hud-fix-on.jpg) - HUD FIXES ON |
| 06 SMAA 1x | [`06-smaa-off.jpg`](individual/06-smaa-off.jpg) - SMAA OFF | [`06-smaa-on.jpg`](individual/06-smaa-on.jpg) - SMAA ON |
| 07 Native MSAA | [`07-msaa-off.jpg`](individual/07-msaa-off.jpg) - MSAA OFF | [`07-msaa-4x.jpg`](individual/07-msaa-4x.jpg) - MSAA 4X |
| 08 GTAO | [`08-gtao-off.jpg`](individual/08-gtao-off.jpg) - GTAO OFF | [`08-gtao-on.jpg`](individual/08-gtao-on.jpg) - GTAO ON |
| 09 PCSS | [`09-pcss-off.jpg`](individual/09-pcss-off.jpg) - PCSS OFF | [`09-pcss-on.jpg`](individual/09-pcss-on.jpg) - PCSS ON |
| 10 Material lighting | [`10-material-lighting-classic.jpg`](individual/10-material-lighting-classic.jpg) - MATERIAL LIGHTING CLASSIC | [`10-material-lighting-enhanced.jpg`](individual/10-material-lighting-enhanced.jpg) - MATERIAL LIGHTING ENHANCED |
| 11 Skin wrap | [`11-skin-wrap-classic.jpg`](individual/11-skin-wrap-classic.jpg) - SKIN WRAP CLASSIC | [`11-skin-wrap-enhanced.jpg`](individual/11-skin-wrap-enhanced.jpg) - SKIN WRAP ENHANCED |
| 12 Foliage backlight | [`12-foliage-backlight-classic.jpg`](individual/12-foliage-backlight-classic.jpg) - FOLIAGE BACKLIGHT CLASSIC | [`12-foliage-backlight-enhanced.jpg`](individual/12-foliage-backlight-enhanced.jpg) - FOLIAGE BACKLIGHT ENHANCED |
| 13 Reshaded lighting | [`13-reshaded-lighting-classic.jpg`](individual/13-reshaded-lighting-classic.jpg) - RESHADED LIGHTING CLASSIC | [`13-reshaded-lighting-enhanced.jpg`](individual/13-reshaded-lighting-enhanced.jpg) - RESHADED LIGHTING ENHANCED |
| 14 Specular AA | [`14-specular-aa-classic.jpg`](individual/14-specular-aa-classic.jpg) - SPECULAR AA CLASSIC | [`14-specular-aa-toksvig.jpg`](individual/14-specular-aa-toksvig.jpg) - SPECULAR AA TOKSVIG |
| 15 Motion blur | [`15-motion-blur-off.jpg`](individual/15-motion-blur-off.jpg) - MOTION BLUR OFF | [`15-motion-blur-on.jpg`](individual/15-motion-blur-on.jpg) - MOTION BLUR ON |
| 19 Motion blur (vanilla vs enhanced) | [`19-motion-blur-vanilla.jpg`](individual/19-motion-blur-vanilla.jpg) - MOTION BLUR VANILLA | [`19-motion-blur-enhanced.jpg`](individual/19-motion-blur-enhanced.jpg) - MOTION BLUR ENHANCED |
| 20 GTAO + MSAA 4x | [`20-gtao-msaa-4x-off.jpg`](individual/20-gtao-msaa-4x-off.jpg) - GTAO OFF - MSAA 4X | [`20-gtao-msaa-4x-on.jpg`](individual/20-gtao-msaa-4x-on.jpg) - GTAO ON - MSAA 4X |
| 16 Water reflections | [`16-water-reflections-stock.jpg`](individual/16-water-reflections-stock.jpg) - WATER REFLECTIONS STOCK | [`16-water-reflections-enhanced.jpg`](individual/16-water-reflections-enhanced.jpg) - WATER REFLECTIONS ENHANCED |

### Zoom detail comparisons (`assets/screenshots/zoom/`)

Close-up crops framed on the area where the effect actually shows (left = off/classic, right = on/enhanced,
same corner labels; 3840x1080 JPEGs at quality 94 / 4:4:4). All are cropped from 4K captures of the same
build line (GTAO from the F-319 build, GTAO with MSAA 4x from the F-322 build, the F-318 motion-blur comparison from Chapter 3 forest captures). Each
pair is also split into two individual 1920x1080 crops in [`zoom/individual/`](zoom/individual/).

| Zoom pair | Source crop (4K pixels) | What the zoom shows |
|---|---|---|
| [`smaa-zoom.jpg`](zoom/smaa-zoom.jpg) | 1920x1080 at 1:1 (x1920-3840, y100-1180) | Crane lattice, traffic light, roofline, chain-link fence and leaves: jagged geometry vs SMAA 1x smoothed edges. |
| [`msaa-zoom.jpg`](zoom/msaa-zoom.jpg) | 1920x1080 at 1:1 (x1920-3840, y100-1180) | Same static geometry with SMAA/GTAO off: geometric aliasing vs native 4x MSAA. |
| [`gtao-zoom.jpg`](zoom/gtao-zoom.jpg) | 1920x1080 at 1:1 (x900-2820, y600-1680) | Character, grass tufts, ferns and ruins: off vs on GTAO contact occlusion (darker grass bases, foliage, creases and debris). Chapter 3 forest, HUD hidden, frozen camera, F-319 build (F-317 depth fix + XeGTAO cherry-picks). |
| [`gtao-msaa-zoom.jpg`](zoom/gtao-msaa-zoom.jpg) | 1920x1080 at 1:1 (x900-2820, y600-1680) | Same crop with native MSAA 4x active at default 100% GTAO: off vs on contact occlusion with MSAA-smoothed edges. Chapter 3 forest, HUD hidden, frozen camera, F-322 build. |
| [`pcss-zoom.jpg`](zoom/pcss-zoom.jpg) | 1280x720 scaled 1.5x (x450-1730, y1440-2160) | Monkey's cast shadow on the overlook stone, boots and railing base: fixed 10-texel PCF vs contact-hardening PCSS penumbra. |
| [`material-lighting-zoom.jpg`](zoom/material-lighting-zoom.jpg) | 1920x1080 at 1:1 (x900-2820, y600-1680) | Torso/skin wrap, sash, bracer and the blue water-orb glow: all three material presets Classic vs Enhanced. |
| [`skin-wrap-zoom.jpg`](zoom/skin-wrap-zoom.jpg) | 1280x720 scaled 1.5x (x1240-2520, y600-1320) | Back, shoulder and arm skin: Classic vs wrapped Enhanced light past the terminator. |
| [`foliage-backlight-zoom.jpg`](zoom/foliage-backlight-zoom.jpg) | 1920x1080 at 1:1 (x1920-3840, y1000-2080) | Plant bed by the railing: transmitted leaf/grass backlight brightens the yellow-green leaves in Enhanced. |
| [`specular-aa-zoom.jpg`](zoom/specular-aa-zoom.jpg) | 1280x720 scaled 1.5x (x1240-2520, y980-1700) | Bracer, red armour and gold studs: Classic width heuristic vs Toksvig normal-variance highlights (hidden 1.0 / 512 shown; defaults 0.5 / 64). |
| [`motion-blur-zoom.jpg`](zoom/motion-blur-zoom.jpg) | 1920x1080 at 1:1 (x900-2820, y560-1640) | Monkey, boulder, plants and ruins during the spin: stock 5-tap ghosting/stepping and cross-depth smear vs smooth 15-tap jittered depth-guarded blur. |

Individual zoom crops (`zoom/individual/`, each 1920x1080 with its corner label):

| Feature | First (off / classic) frame | Second (on / enhanced) frame |
|---|---|---|
| SMAA 1x | [`smaa-off.jpg`](zoom/individual/smaa-off.jpg) - SMAA OFF | [`smaa-on.jpg`](zoom/individual/smaa-on.jpg) - SMAA ON |
| Native MSAA | [`msaa-off.jpg`](zoom/individual/msaa-off.jpg) - MSAA OFF | [`msaa-4x.jpg`](zoom/individual/msaa-4x.jpg) - MSAA 4X |
| GTAO | [`gtao-off.jpg`](zoom/individual/gtao-off.jpg) - GTAO OFF | [`gtao-on.jpg`](zoom/individual/gtao-on.jpg) - GTAO ON |
| GTAO + MSAA 4x | [`gtao-msaa-off.jpg`](zoom/individual/gtao-msaa-off.jpg) - GTAO OFF - MSAA 4X | [`gtao-msaa-on.jpg`](zoom/individual/gtao-msaa-on.jpg) - GTAO ON - MSAA 4X |
| PCSS | [`pcss-off.jpg`](zoom/individual/pcss-off.jpg) - PCSS OFF | [`pcss-on.jpg`](zoom/individual/pcss-on.jpg) - PCSS ON |
| Material lighting | [`material-lighting-classic.jpg`](zoom/individual/material-lighting-classic.jpg) - MATERIAL LIGHTING CLASSIC | [`material-lighting-enhanced.jpg`](zoom/individual/material-lighting-enhanced.jpg) - MATERIAL LIGHTING ENHANCED |
| Skin wrap | [`skin-wrap-classic.jpg`](zoom/individual/skin-wrap-classic.jpg) - SKIN WRAP CLASSIC | [`skin-wrap-enhanced.jpg`](zoom/individual/skin-wrap-enhanced.jpg) - SKIN WRAP ENHANCED |
| Foliage backlight | [`foliage-backlight-classic.jpg`](zoom/individual/foliage-backlight-classic.jpg) - FOLIAGE BACKLIGHT CLASSIC | [`foliage-backlight-enhanced.jpg`](zoom/individual/foliage-backlight-enhanced.jpg) - FOLIAGE BACKLIGHT ENHANCED |
| Specular AA | [`specular-aa-classic.jpg`](zoom/individual/specular-aa-classic.jpg) - SPECULAR AA CLASSIC | [`specular-aa-toksvig.jpg`](zoom/individual/specular-aa-toksvig.jpg) - SPECULAR AA TOKSVIG |
| Motion blur (vanilla vs enhanced) | [`motion-blur-vanilla.jpg`](zoom/individual/motion-blur-vanilla.jpg) - MOTION BLUR VANILLA | [`motion-blur-enhanced.jpg`](zoom/individual/motion-blur-enhanced.jpg) - MOTION BLUR ENHANCED |

## Capture notes and honest caveats

- **Camera/world**: live-toggle pairs (SMAA, GTAO, PCSS, material presets, Specular AA) were captured
  with the camera and world time frozen so the same view could be compared.
- **GTAO**: off vs on at the default 100% strength (shipped default `GTAOStrength=1.0`; the owner's tuned
  file uses `0.75`). The 200% 4K frame is labelled and shown only so the contact darkening is easy to see;
  200% is not a shipped default. GTAO is off by default, live-togglable, and works with MSAA Off/2x/4x/8x
  (F-322 added the MSAA depth-resolve path; the MSAA 4x pair 20 and its zoom are from the F-322 build).
  All 1x GTAO gallery frames (pair 08, individual frames, 4K stills and zoom)
  were captured on the F-319 build (F-317 depth fix + XeGTAO cherry-picks: edge-weighted normals,
  edge-aware 5x5 denoise and Hilbert+R2 noise) in Chapter 3 forest (`Ch3_Down34th` test save, HUD
  hidden, frozen camera). Earlier F-314 captures had GTAO skipped because the engine's depth
  resource was not sampleable under DXVK; F-317 fixed that (notes in
  `pre-1.0.0-notes-20261231.zip`: `gtao-fix-20261226/`), and F-319 refined the shaders (notes in
  `xegtao-explore-20261226/`), and the MSAA GTAO pair on F-322 (notes in
  `msaa-gtao-explore-20261226/`; raw captures pruned 2026-12-31, see Evidence).
- **Specular AA**: the comparison uses the hidden `SpecularAAStrength=1.0` / `SpecularAAVariance=512`
  setting so the Classic vs Toksvig difference is visible; the shipped defaults are 0.5 / 64 and the
  F10 row switches Classic / Toksvig live. Frames captured at the default settings were in the raw
  capture folder (pruned 2026-12-31; see Evidence).
- **PCSS**: contact-hardening penumbra changes are subtle in a still image; they are most visible on
  long shadows and in motion. Defaults were used (`scale 1600, min 6, max 18, search 18`).
- **MSAA**: alpha-tested foliage still relies on SMAA or SSAA, so SMAA is off in the MSAA pair to
  isolate geometric edge smoothing; GTAO is off in pair 07 for the same reason (pair 20 shows GTAO
  on/off at MSAA 4x since F-322). MSAA 1x/4x are separate
  launches, so the idle pose/world time differs slightly between the two frames.
- **Motion blur (vanilla vs enhanced, F-318)**: the engine only runs the pass while its own MotionBlur switch is on, so both
  launches used `MotionBlur=True`, the same `Ch3_Down34th` test save, the full showcase visual stack and HUD hidden. The
  vanilla run temporarily removed only `EnslavedEnhanced\shaderinject10\ps\55D5A193.bin`, so `display.asi` left the engine's
  stock SM4 motion-blur shader in place (log: `D3D10 unreplaced motion-blur variant 55D5A193 (engine's stock blur is used)`;
  the single expected warning of that run). The enhanced run restored the blob (`55D5A193 ... (replaced)`, 0 warnings).
  Each run rotated the camera with two full-width horizontal mouse sweeps (left->right then right->left, 320 px per
  capture, 10 captures per sweep). The pair uses the best pose-matched mid-spin frames (vanilla `b1` vs enhanced `b2`,
  smallest thumbnail difference among candidates), so yaw and idle pose differ only slightly. The stock 5-tap shader
  shows discrete ghost copies / stair-stepping and smears across depth edges onto the character; the 15-tap replacement
  adds per-pixel tap jitter, a depth guard (`MotionBlurDepth=60`), 180-degree shutter and a 0.02 UV max-blur clamp,
  giving smooth trails and a clean character silhouette. Other spin frames are in the evidence folder.
- **Launch-time settings**: HUD fix, MSAA and water reflections are read at launch (`display.ini`);
  those pairs come from separate launches of the same save, while the other pairs are live toggles.
- **Water reflections**: the every-frame 1024 target vs stock 256/cached difference is subtle in a
  still; it is clearest in motion. Both frames also benefit from the near-plane clipping fix.
- **Zoom crops**: the `zoom/` images are crops from 4K captures of the same build, not new runs. Native
  1920x1080 crops are 1:1 pixels from the 4K source; the 1280x720 crops are scaled 1.5x with Lanczos to
  1920x1080 (still 3x zoom relative to a 1080p full frame). Corner labels are the same 38 px boxes as the
  comparison frames. Crop regions are listed in the table.
- **Scenes**: Chapter 3 forest uses the owner's `Ch3_Down34th` save as the test save; Chapter 5 uses
  the `07FC4A25` overlook test save after the opening flyover finished. The HUD was hidden live
  through `hudscale.ini` `HideHud=1` for clean stills except in the HUD-fix pair.

## Evidence

The raw 4K PNG captures, capture scripts, logs and hashes lived in
`research/artifacts/showcase-screenshots-20261225/` (plus `gtao-fix-20261226/`,
`xegtao-explore-20261226/`, `msaa-gtao-explore-20261226/` and the temp capture folder
`oil_check/msaa_gtao/`). Those raw folders and temp harnesses were **pruned on 2026-12-31** to save
disk space; their written records (`summary.txt`, logs, metrics, scripts) are archived in
`research/artifacts/pre-1.0.0-notes-20261231.zip`. The gallery images themselves stay in
`assets/screenshots/`. Owner files were verified byte+mtime exact against
`oil_owner_backup_pre_showcase_v2` (F-316 runs), `oil_owner_backup_gtaofix_20261226_0622`
(F-317/F-318/F-319 runs) and the current owner snapshot (`oil_check/msaa_gtao/owner_before`, F-322
runs) after every run (including the owner's MAINSAVE `C62A0A9C7713BF8C` with subtitles disabled).
