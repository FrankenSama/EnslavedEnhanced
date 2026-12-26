# Changelog

All notable changes to this project. The format follows Keep a Changelog; version numbers follow
`VERSIONING.md`.

## [Unreleased - DXVK edition] - 2026-12-20

Unreleased **DXVK edition** line. Since 2026-12-19 it is intentionally based on the game's native **D3D10** renderer (`AllowD3D10=True` / `-d3d10`) running through **DXVK 3.2 x32** (`dxgi.dll`, `d3d10core.dll`, `d3d11.dll`) to Vulkan, with the DX9-edition feature set ported to D3D10. It is not a public release; the shipped main build is 0.5.1 (D3D9/D3D10 native).

### GTAO: XeGTAO cherry-picks - edge-weighted normals, edge-aware 5x5 denoise and Hilbert+R2 noise (2026-12-26, F-319)

- **Shaders (`src/shaders/gtao/`, blobs rebuilt into `d3d10_gtao_data.inc`):** instead of replacing GTAO wholesale, three XeGTAO concepts were adapted to our D3D10 `ps_4_0` quarter-res pipeline: (1) `ee_gtao_mask.hlsl` builds the view-space normal from four +/-1 full-res neighbours weighted by XeGTAO edge weights (replacing the +/-2 pick-one-side normal that returned unoccluded when either axis failed), fades out very small screen radii and clamps final visibility to >= 0.03; (2) `ee_gtao_blur.hlsl` replaces the `[1,2,2,2,1]` depth-only bilateral blur with XeGTAO-style edge-aware 5x5 denoise (LRTB edge weights derived on the fly from the 5x5 packed depth grid with quarter-res spacing, neighbour symmetrisation, leak 2.5/0.5, 0.85 diagonal weight, sharp 1.2 centre weight); (3) the 4x4 Bayer dither is replaced by a 64x64 Hilbert + R2 spatial noise tile (288*frame sequence advance, R1 per-slice-step jitter, frozen while temporal history is short). `ee_gtao_apply.hlsl` debug-normal view uses the same edge-weighted normal; `ee_gtao_common.hlsl` holds the shared helpers with the XeGTAO MIT notice. Temporal reprojection, raw 1x depth, quarter-res layout, HDR multiply apply, MSAA skip, all settings/INI keys and `GTAO=0` default are unchanged.
- **Results (4K Chapter 3 forest, HUD hidden, frozen world, ReShade off; all logs 0 warnings/errors):** normal debug view is continuous on grass/trunks/foliage with invalid black normal pixels `0.00022 -> 0` (old build showed black grass streaks and noisy background patches). AO debug-map temporal noise: F-317 0.600; normals+guards 0.758; +edge-aware denoise 0.604; +Hilbert+R2 0.546 (final recapture 0.588). Final frames at 100%/200% look globally equivalent with no halos/banding; mean AO debug map ~4-5% lower. Paired 4K GTAO on/off frame-rate ratio: F-317 0.910/0.919 vs F-319 0.919/0.931 (no measurable extra cost within thermal noise).
- **Licence/credits:** Intel XeGTAO MIT notice (Copyright (C) 2016-2021, Intel Corporation) added to `docs/RELEASE_README_DXVK.txt` (becomes `README.txt` in the zip), `THIRD-PARTY-NOTICES.md`, `README.md` credits and the shader header; upstream reference `XeGTAO.h`/`XeGTAO.hlsli` + `LICENSE` kept in `src/third_party/xegtao/`.
- **Package/live:** `display.asi` 559,616 B `AD004033F8C58EA8` (mask `0B065E1223837706`, blur `21C433E6C0B65A95`, apply `89D1560BB7C6E449`, temporal `AAA52947DC6EE588`) staged live on the F-314 loader/plugins (`331CD8D9AAAA66D0` / `635B434E41538CDC` / `EC033B3CBAB18017` / `D4867C8AA1E6B3ED` / `7754BA6DBCBD25BD`). `release\EnslavedEnhanced-0.5.1-dxvk.zip` rebuilt: **11,695,034 B**, SHA-256 `0269E78AA7DF7CBA2025737742050CD2EA31C094153E94E68D4B4004572D6D67`, `README.txt` 17,915 B `4EA8A1D8C099B61D` (ASCII/CRLF, all notices inside), 2,273 ps blobs + 4 families; no diagnostic plugins. Main v0.5.1 (`097908C2F6AF771E`) and 0.5.0 (`4FB2AE2D9F5B9869`) zips untouched.
- **Gallery:** GTAO gallery frames regenerated from the F-319 build (`08-before-after-gtao.jpg` `8629048E37D14405`, `individual/08-gtao-off.jpg` `7BDFDB86EAF64CDB`, `08-gtao-on.jpg` `5764784E013C369A`, `4k/gtao-off.jpg` `3C0402BFB7D00E92`, `gtao-on-default.jpg` `3CA36747EAFDF7E8`, `gtao-on-200-boosted.jpg` `C5BB278DDC199992`, `zoom/gtao-zoom.jpg` `2443CB6EA63ED633`, `zoom/individual/gtao-off.jpg` `B632D119F6BFCAF6`, `gtao-on.jpg` `6F4CB10B1105C12F`); stage regeneration confirmed the other 89 gallery assets byte-identical. `assets/screenshots/README.md`, `docs/SCREENSHOTS.md` and `make_gallery.py` notes updated.
- **Evidence:** `research/artifacts/xegtao-explore-20261226/` (`summary.txt`, `analysis.json`, 4K captures R0-R4/r3_final, perf telemetry, scripts, comparison sheets); branch `f319-xegtao-explore` commit `d2e097f` fast-forwarded into `dxvk-edition`; owner files restored byte+mtime exact against `oil_owner_backup_gtaofix_20261226_0622` after every run.

### Vanilla vs enhanced motion blur gallery comparison (2026-12-26, F-318)

- **Gallery:** added `assets/screenshots/19-before-after-motion-blur-vanilla.jpg` (3840x1080: left `MOTION BLUR VANILLA` = engine's stock 5-tap SM4 shader, right `MOTION BLUR ENHANCED` = the mod's 15-tap jittered, depth-guarded replacement) captured mid-spin in Chapter 3 forest with matched poses, plus individual 1920x1080 frames `individual/19-motion-blur-vanilla.jpg` / `individual/19-motion-blur-enhanced.jpg`, 4K stills `4k/motion-blur-vanilla.jpg` / `4k/motion-blur-enhanced.jpg` (4k set now 27 frames), and a 1:1 detail crop pair `zoom/motion-blur-zoom.jpg` + `zoom/individual/motion-blur-vanilla.jpg` / `zoom/individual/motion-blur-enhanced.jpg` (x900-2820, y560-1640; zoom set now 9 pairs / 18 crops). Existing pair `15-before-after-motion-blur.jpg` (off vs 15-tap on) kept unchanged. `assets/screenshots/README.md`, `docs/SCREENSHOTS.md` and `README.md` updated (captions, counts, capture notes).
- **Capture:** two launches of the same `Ch3_Down34th` test save with `MotionBlur=True`, the full showcase visual stack, HUD hidden (`HideHud=1`), ReShade off (`DISABLE_VK_LAYER_reshade_1=1`). The vanilla run temporarily removed only `EnslavedEnhanced\shaderinject10\ps\55D5A193.bin` so `display.asi` left the engine's own motion-blur pixel shader in place (log: `display: D3D10 unreplaced motion-blur variant 55D5A193 (engine's stock blur is used)`, 1 expected warning; HUD hide and capture hook stay active); the enhanced run restored the blob (log: `ps 55D5A193 3680 bytes (replaced)`, 0 warnings/errors). Each run did two full-width horizontal camera sweeps (left->right then right->left, 320 px per capture, 10 captures per sweep = 20 frames per run). Selected pair: vanilla `mbv_vanilla_b1` vs enhanced `mbv_enhanced_b2` (best pose match by thumbnail difference). Vanilla shows discrete 5-tap ghosting/stair-stepping and cross-depth smear over the character; enhanced shows smooth 15-tap trails with per-pixel jitter, `MotionBlurDepth=60` depth guard, 180-degree shutter and 0.02 UV max-blur clamp keeping the character silhouette crisp.
- **Evidence:** `research/artifacts/motionblur-vanilla-20261226/` (`raw/` all 40 captures as PNG, `log_vanilla.txt`, `log_enhanced.txt`, `scripts/cap_motionblur_vs.py`, `summary.txt`); gallery raw copies in `research/artifacts/showcase-screenshots-20261225/motionblur_vs/raw/`. Owner files restored byte+mtime exact against `oil_owner_backup_gtaofix_20261226_0622`; replacement blob restored (`45B6AB364FA0...`); no game process left. Gallery assets only: `release\EnslavedEnhanced-0.5.1-dxvk.zip` (`736575F3...`) and main v0.5.1/0.5.0 zips untouched.

### Fix GTAO on the D3D10/DXVK path: sampleable depth resource (2026-12-26, F-317)

- **Cause:** the engine's D3D10 renderer creates its full-size scene depth as a typed `DXGI_FORMAT_D24_UNORM_S8_UINT` texture with `BindFlags=0x40` (`D3D10_BIND_DEPTH_STENCIL` only). DXVK rejects every shader-resource view on that resource (`depth SRV creation failed hr=0x80070057 (3840x2160 resource fmt=45 -> srv fmt=46 sample=1x0)`), so `RunD3D10GTAO` took its "raw depth resource is not supported/single-sample; AO skipped" branch and GTAO never ran on the normal ReShade-disabled launch path (F-313 onward, including the F-314 build and the F-316 captures). Instrumented probes confirmed all SRV formats fail on the typed resource and even on a rewritten typeless one until `D3D10_BIND_SHADER_RESOURCE` is present on the texture; the F-305 `display.asi` re-tested with the same setup also skipped, so the skip was not a regression from F-306..F-314 code.
- **Fix (`src/features/release/display/d3d10_hud_fix.inc`, `d3d10_gtao.inc`):** new D3D10 device vtable hooks on `CreateTexture2D` (slot 73) and `CreateDepthStencilView` (slot 77): depth-stencil textures created with typed depth formats (`D24_UNORM_S8_UINT`, `D32_FLOAT`, `D16_UNORM`) are created as the matching TYPELESS format (`R24G8_TYPELESS`, `R32_TYPELESS`, `R16_TYPELESS`) and, for single-sample targets, get `D3D10_BIND_SHADER_RESOURCE` added (bind `0x40 -> 0x48`); default and typeless DSV descriptors are translated back to the typed depth format. Multi-sample depth targets keep bind `0x40` and GTAO still skips them as designed. `PrepareD3D10GTAODepthSRV` now logs one detailed reason if the SRV ever fails. No shader, parameter or INI changes.
- **Verification:** clean build (0 warnings/0 errors); `display.asi` 563,200 B `B74638C2B95138CF` staged live on top of the F-314 loader/plugins. Ch3 forest 4K (`Ch3_Down34th` save, HUD hidden, frozen camera, `DISABLE_VK_LAYER_reshade_1=1`): log shows `D3D10 depth resource: fmt 45 -> 44, bind 0x40 -> 0x48 for GTAO raw-depth sampling (3840x2160, 1x MSAA)` and `D3D10 GTAO active: quarter-res horizon AO + temporal resolve at 3840x2160 ...`; off vs on 100% signed luma mean -3.8 (p1 -39), 150% -6.4, 200% boosted -8.3, debug occlusion view consistent, live off/on toggle reconverges; Ch5 overlook with water reflections off/on mean 3.5 at 100% / 6.8 at 200%, water reflections intact; MSAA 4x launch logs `D3D10 GTAO: skipped on 4x MSAA scene target (raw 1x depth path only)` with 0 warnings/errors; owner files restored byte+mtime exact after every run.
- **Package:** `release\EnslavedEnhanced-0.5.1-dxvk.zip` rebuilt with the fixed `display.asi` (`B74638C2B95138CF`) on the F-314 loader and other four plugins: **11,694,347 B**, SHA-256 `736575F3C747B54B9B29B936C0393F4E1F1E7226A83E8C994A6ED6ED5B244275` (2,273 ps blobs + 4 families + DXVK 3.2 x32 + unchanged `README.txt` `853C1450330393CD`; no diagnostic plugins). Main v0.5.1 (`097908C2F6AF771E`) and 0.5.0 (`4FB2AE2D9F5B9869`) zips untouched.
- **Gallery:** GTAO frames regenerated from the fixed build - `assets/screenshots/08-before-after-gtao.jpg`, `individual/08-gtao-off.jpg` / `08-gtao-on.jpg`, `4k/gtao-off.jpg` / `gtao-on-default.jpg` / `gtao-on-200-boosted.jpg`, and `zoom/gtao-zoom.jpg` + `zoom/individual/gtao-off.jpg` / `gtao-on.jpg` (Ch3 native 1:1 crop x900-2820, y600-1680) now show the real AO difference; the older-build reference captures are kept only in `research/artifacts/showcase-screenshots-20261225/gtao/ref/`. Evidence: `research/artifacts/gtao-fix-20261226/`.

### 4K before/after screenshot showcase (2026-12-26, F-316)

- **Gallery:** added `assets/screenshots/` with 25 individual 3840x2160 frames in `4k/`, 13 simple side-by-side comparison images (`04`..`16`, 3840x1080), the same 13 pairs split into 26 individual labelled 1920x1080 frames in `individual/` (`04-overall-off.jpg` .. `16-water-reflections-enhanced.jpg`), close-up zoom-ins of the actual difference for SMAA, MSAA, GTAO, PCSS, material lighting, Skin wrap, Foliage backlight and Specular AA in `zoom/` (8 side-by-side pairs plus 16 individual 1920x1080 crops in `zoom/individual/`, native 1:1 4K crops or 1.5x Lanczos crops, JPEG q94 4:4:4; the GTAO frames and zoom were later regenerated from the fixed F-317 build - see below), and two clean F10 Visuals panel crops (`17`/`18`). Each comparison is two full 1920x1080 frames in the same style as the existing HUD/ultrawide GIFs, with the small black corner label naming the difference (left = before/off/classic, right = after/on/enhanced): overall look (all optional effects off vs full stack), D3D10 HUD fix, SMAA 1x, native D3D10 MSAA 4x, GTAO, PCSS, material lighting Classic vs Enhanced, separate Skin wrap / Foliage backlight / Reshaded lighting / Specular AA pairs, 15-tap motion blur while spinning the camera, and stock vs Enhanced water reflections. Full captions and capture caveats are in `assets/screenshots/README.md`; `README.md` now embeds the overall, HUD-fix and motion-blur comparisons and links the rest.
- **Capture method:** clean frames were read back from the D3D10 backbuffer inside `EEHudGuiRender10` (or the logged framecap real Present when the HUD fix was disabled), so no RTSS/NVIDIA overlay is baked in. Chapter 3 forest gameplay used the owner's `Ch3_Down34th` test save with opening cutscene skipped via Backspace and `HideHud=1`; Chapter 5 used the `07FC4A25` overlook save after the opening flyover finished. Live pairs were taken with camera/world time frozen; MSAA, HUD-fix and water pairs used separate launches because those keys apply at launch. Motion blur used deterministic left/right camera sweeps in separate `MotionBlur=False`/`True` launches (`55D5A193` active on the ON run). All frames 4K D3D10 -> DXVK 3.2, ReShade off, subtitles off.
- **Caveats documented:** GTAO's 200% zoom panel and Specular AA's hidden 1.0 / 512 strength are labelled as boosted for visibility (shipped defaults 1.0 and 0.5 / 64); PCSS and water-reflection cadence differences are intentionally subtle in stills. `main` v0.5.1 release assets and the DXVK package (`E74623EC...`) were left untouched; owner files were restored byte+mtime exact against `oil_owner_backup_pre_showcase_v2` (MAINSAVE `C62A0A9C7713BF8C`, subtitles disabled) after every run. Evidence: `research/artifacts/showcase-screenshots-20261225/`.

### Fresh-install first-launch fixes: seed user MonkeyEngine.ini and skip D3D9 validation on the D3D10 path (2026-12-25, F-314)

- **Loader (`src/loader/runtime.cpp`, `ApplyD3D10Renderer`):** on a first-ever launch (no `Documents\My Games\UnrealEngine3\MonkeyGame\Config\MonkeyEngine.ini`) the loader could not rewrite the renderer key and logged `d3d10: could not read ...`; the engine then created its own config with `AllowD3D10=False`, so the first launch ran the D3D9 path. The loader now seeds the user `MonkeyEngine.ini` from the game's shipped `MonkeyGame\Config\MonkeyEngine.ini`, rewrites `AllowD3D10=True` under `[SystemSettings]`, creates the Documents directories and marks the seeded file read-only (`d3d10: seeded user MonkeyEngine.ini from the game default with AllowD3D10=True (read-only)`).
- **Display D3D10 path (`src/features/release/display/display.cpp`, `FrameSetSizeDetour` / `ResizeViewportDetour`):** both hooks called the D3D9 `ValidateConfiguredFullscreenMode(g_d3d9, true)` whenever the engine asked for a fullscreen viewport. On a second launch after loader auto-resolution wrote Width/Height into `display.ini`, that touched a stale `IDirect3D9` and crashed in `ModeExists` (`display.asi+0xee74`, 0xc0000005). Both calls are now skipped when `WantsD3D10Renderer()` is true; D3D10 fullscreen modes are validated by `ValidateD3D10FullscreenMode`/`AdjustD3D10SwapChainDesc`.
- **Verification:** clean build (0 warnings/0 errors); loader `dinput8.dll` 173,056 B `331CD8D9AAAA66D0`, `display.asi` 561,152 B `C11AF5A911B7811B`, `framecap.asi` 155,136 B `635B434E41538CDC`, `hudgui.asi` 812,032 B `EC033B3CBAB18017`, `hudscale.asi` 196,608 B `D4867C8AA1E6B3ED`, `introskip.asi` 129,024 B `7754BA6DBCBD25BD`. Fresh-install QA from `release\EnslavedEnhanced-0.5.1-dxvk.zip` with the owner Documents folder moved aside: launch 1 logs the seed line, 5 plugins loaded, D3D10 swap chain 3840x2160, panel ready (330 lines, 2 expected TenBitOutput/exclusive-fullscreen warnings); launch 2 (existing config + first-run plugin inis) logs `AllowD3D10=True already set`, D3D10 swap chain, panel ready, 324 lines, no crash (pre-fix repro crashed twice at `display.asi+0xee74`). Owner files and live payload restored byte+mtime exact. Evidence `research/artifacts/phase2-wrap-20261225/fresh_install_qa/`.

### Phase 2 wrap: QA matrix, package rebuild, motion-blur A/B, licensing/credits and live hygiene (2026-12-25, F-315)

- **Package:** `release\EnslavedEnhanced-0.5.1-dxvk.zip` rebuilt from the current branch: **11,693,380 B**, SHA-256 `E74623ECFC99434519FFDE883F46DDFBD0663AFE51D1A13BC3559908FCF26965` (2,273 SM4 ps blobs + 4 family blobs + 5 release plugins + DXVK 3.2 x32 DLLs + dxvk.conf + README.txt + uninstall.bat; main v0.5.1 zip untouched). `docs\RELEASE_README_DXVK.txt` updated (2,273 blobs, SMAA/GTAO/material lighting, 4K performance notes, project MIT licence + Dear ImGui MIT + SMAA MIT + DXVK zlib notices).
- **QA matrix (21 tests on the packaged build, owner config base, `DISABLE_VK_LAYER_reshade_1=1`):** all pass - 1280x720/1920x1080/2560x1440/3840x2160 borderless, 1920x1200 (16:10), 3440x1440 (21:9, Hor+ FOV 65->81.13), 1280x720 windowed, 2560x1440 fullscreen, 10-bit + SSAA 150%/200% (2352x1324 / 2716x1528 backbuffers, fmt=24, RTV rewrite, 10-bit active), VSync 1, frame cap 60/72/80 (`cap ON ... manual lock`), MSAA invalid value fallback, 2x/4x/8x caps with loader MaxMultisamples 1->N floor and GTAO MSAA skip, MaxMultisamples=16 covers, native D3D10 without DXVK, stock D3D9 smoke with loader disabled. Uninstaller QA (N keeps / Y deletes `EnslavedEnhanced`). Evidence `research/artifacts/phase2-wrap-20261225/matrix_qa/` and `uninstaller_qa.txt`.
- **Motion blur gameplay A/B (Ch3 forest save, 4K, ReShade off, camera moving):** `MotionBlur=True` activates `55D5A193` (`display: D3D10 visual shader active (hash 55D5A193)`); thermal-steady cost ~0.7 FPS (off 60.21 vs on 59.46/59.61 FPS); 0 warnings/errors. `6B854481` (dynamic-velocities-only variant) remains layout-validated only; modulative directional/spot shadow permutations likewise (live logs exercise world `BA08E0D2` + point `5C31AD5C`). Evidence `research/artifacts/phase2-wrap-20261225/motionblur_qa/`.
- **Licensing/credits:** `README.md` and `THIRD-PARTY-NOTICES.md` refreshed: Dear ImGui 1.93.1 MIT notice, DXVK 3.2 zlib/libpng notice (bundled DLLs; `dxvk.conf` is the patch's own), SMAA 1x MIT notice, Intel CMAA2 legacy archive note, game-derived shader sources/blobs (`src/shaders/sm4`, `shaderinject10`, 2,273 blobs) stated as not MIT-licensed/original, and the 0.5.1 release-README-only packaging policy reflected (notices live in `README.txt`; no separate LICENSE/THIRD-PARTY files in zips). `docs/RELEASE_README.txt` carries the project MIT + Dear ImGui MIT notices for future main rebuilds.
- **Live hygiene + staging:** removed 304 stale D3D9/probe files (8,971,745 B: `EnslavedEnhanced\gtao_probe.log` 8,331,577 B, `plugins\msaa\` 3 files 2,920 B, `plugins\shadow\blur.bin` 732 B, D3D9 `EnslavedEnhanced\shaderinject\` 299 files 636,516 B); staged the F-314 loader/plugin build live; 4K owner-config live smoke 0 warnings/errors, owner files exact vs `oil_owner_backup_1838`. Evidence `research/artifacts/phase2-wrap-20261225/`.
- **Status:** Phase 2 gate met on the local `dxvk-edition` line (release/tag/push decision held by the owner). KI-002/KI-006 remain deferred unconfirmed community reports; TAA/DLAA deleted (F-222), custom DOF and contact shadows dropped.

### PCSS/GTAO panel: toggle-only controls with plain-language explanations (2026-12-25, F-309)

- **F10 Visuals (`hudgui.cpp`, `hudgui_i18n.inl`):** removed the PCSS scale / min radius / max radius / search radius sliders and the GTAO strength / radius / bias sliders. **Shadows (PCSS)** now has only the live **Enable PCSS soft shadows** checkbox plus a plain one-sentence hint: "Makes shadows crisp near an object and softer farther away, like real sunlight; off keeps the simpler uniform softness." **Ambient occlusion (GTAO)** now has only the live **Enable GTAO** checkbox plus a plain one-sentence hint: "Adds natural darkening in cracks, corners, grass roots and where objects meet, so the scene looks grounded and less flat; off keeps the original look without the extra darkening." The existing MSAA limitation hint stays under GTAO. No dropdowns were added (toggle-only, per owner request).
- **Keys/backend untouched:** `display.asi`, `d3d10_visuals.inc`, shaders and `shaderinject10\ps` (2273 blobs) are unchanged. All PCSS/GTAO tuning keys remain live manual `visuals.ini` knobs read by `display.asi` with the same defaults/clamps; Reset category still restores tuned defaults (`ShadowPCSS` on, scale 1600, min 6, max 18, search 18; `GTAO` off, strength 1.0, radius 120, bias 4.0). F10 toggles still write only `ShadowPCSS` and `GTAO`.
- **i18n:** removed 11 obsolete PCSS/GTAO slider-label and technical-hint rows, added 2 plain-language hint rows (all 10 languages). Table is now 153 translation rows (144 `Tr` literals used + update-check rows), 0 missing, 0 `?`.
- **Verification:** clean build 0 warnings/0 errors; new `hudgui.asi` 812,032 B `A6BE27C1199116FF` staged live (was 818,688 B `685093EBA58839DE`); live `display.asi` remains 560,640 B `38DD10A830F417D3`; other live plugins unchanged (`hudscale.asi` `93110FAE83677875`, `framecap.asi` `53BA60E1A8B78A28`, `introskip.asi` `3BCC5BCC3D494272`); blobs unchanged 2273 repo/live. 4K main-menu panel capture with the owner's current config (`visuals.ini` 729 B `B052DC3115B3423E`: all three material presets Enhanced, Specular AA Toksvig, PCSS=1, GTAO=1): PCSS and GTAO sections show checkbox + plain hint only (GTAO also keeps the MSAA limitation hint), 323 log lines, 0 warnings/errors. F10 click test (`ui309_click_final`, 324 lines, 0 warnings/errors): clicking PCSS wrote `ShadowPCSS=0` then `1`; clicking GTAO wrote `GTAO=0` then `1`; material preset keys stayed untouched. Owner files verified exact vs `oil_owner_backup_1838`: `visuals.ini` 729 B `B052DC3115B3423E`, `display.ini` `2FD2EC2985CA2C59`, `framecap.ini` `F8D585C85F80FC27`, `hudscale.ini` `F67F07FFC589203C`, `hudgui.ini` `0F4054C28D63EEB0`, `introskip.ini` `52EA91268E51C4E3`, `EnslavedEnhanced.ini` `1AF9245F3B914C8E`, `MonkeyEngine.ini` `274DD159E9FCF032` ReadOnly, `MAINSAVE` 74,129 B `E1996BD3DAD6E1FF`; no game process left running. Evidence: `research/artifacts/pcss-gtao-toggle-20261225/`.

### Material lighting Classic/Enhanced dropdowns + one-sentence explanations (2026-12-25, F-308)

- **F10 Visuals > Material lighting (D3D10) (`hudgui.cpp`, `hudgui_i18n.inl`):** replaced the three 0..1 sliders with live **Classic / Enhanced** dropdowns for **Skin wrap**, **Foliage backlight** and **Reshaded lighting**, matching the **Specular AA algorithm** (Classic / Toksvig) control. Each of the four rows now has a plain one-sentence hint explaining what the non-Classic choice does. Category reset restores all four to Classic. i18n table updated: 162 translation rows (5 new rows, 2 obsolete hint rows removed), every `Tr` literal covered, 0 missing, 0 `?`; all 10 languages translated.
- **Presets (`src/include/visual_defaults.h`):** one shared definition of the tuned Enhanced strengths: `EE_SKIN_WRAP_ENHANCED 0.65f`, `EE_FOLIAGE_BACKLIGHT_ENHANCED 0.65f`, `EE_RESHADE_LIGHTING_ENHANCED 0.55f`, plus `EE_MATERIAL_PRESET_CLASSIC 0` / `EE_MATERIAL_PRESET_ENHANCED 1`. Tuning run sampled 0.35 / 0.55 / 0.75 (skin/foliage) and 0.35 / 0.50 / 0.65 (reshade) live in Chapter 5 (test save 07FC4A25) and the values above were chosen as clear but not overdone. No shader source, blob or bake change: `shaderinject10\ps` remains 2273 blobs.
- **Runtime / keys (`display.cpp`, `d3d10_visuals.inc`):** live `visuals.ini [Visuals]` keys are now `SkinWrapMode`, `FoliageBacklightMode`, `ReshadeLightingMode` (`0` = Classic/stock, any non-zero = Enhanced), replacing the unreleased F-307 float keys `SkinWrap`/`FoliageBacklight`/`ReshadeLighting` (no longer read or written). `display.asi` reads the modes, maps Enhanced to the shared preset strengths when filling `EEParams[9]` (`EE_MaterialParams.x/.y/.z`), writes the new keys in the template comments, and extends the `display: visuals:` log with `skinWrapMode=... foliageBacklightMode=... reshadeLightingMode=...` plus the effective strengths. `hudgui.asi` loads/writes the mode keys and resets them to Classic; `SpecularAAStrength`/`SpecularAAVariance` stay hidden with unchanged defaults (0.5/64).
- **Verification:** clean build (0 warnings/0 errors); live `display.asi` 560,640 B `38DD10A830F417D3`, `hudgui.asi` 818,688 B `685093EBA58839DE` (build outputs staged; other live plugins unchanged; blobs repo/live still 2273 identical). F10 UI harness (`ui308_click`, 324 log lines, 0 warnings/errors): panel shows the four dropdowns + one-sentence hints; Classic/Enhanced popup captured; clicking each dropdown wrote `SkinWrapMode=1`, `FoliageBacklightMode=1`, `ReshadeLightingMode=1`, `SpecularAAMode=1` in turn, and selecting Classic/Toksvig back wrote all `0`. Startup smoke with presets pre-seeded to 1 (`wave308_startup`, 320 lines, 0 warnings/errors): `specAAMode=1 skinWrapMode=1 foliageBacklightMode=1 reshadeLightingMode=1 skinWrap=0.65 foliageBacklight=0.65 reshadeLighting=0.55`, `Specular AA material shaders active (hash FF5702FE); live parameters on EEParams b4`. Chapter 5 live A/B (`wave308_ab`, test save 07FC4A25 temporarily copied then owner save restored; 872 lines, 0 warnings/errors; 5 Classic/Enhanced pairs per feature at 4K): startup log showed Classic modes 0/strengths 0.00; Skin wrap Enhanced (0.65) gave consistent warm localized character deltas in pairs 1-4 (monkey crop +1.44/+0.94/+0.67, +1.22/+0.61/+0.33, +1.55/+0.80/+0.55, +1.22/+0.62/+0.41 RGB; pair 5 was an idle pose-change outlier) vs ~0 in grass/pipes/sky; Reshade Enhanced (0.55) gave consistent localized sheen in pairs 2-5 (+0.5..+0.6 RGB monkey crop, +1.0/+1.2 back region; controls ~0; pair 1 pose outlier); Foliage backlight Enhanced (0.65) on the backlit rotated view gave consistent localized transmission (pairs 2-4 monkey +2.0/+0.5/+0.0; signed top cells +33.16/+10.55/+2.03 and +23.36/+6.34/+0.93 RGB; controls ~0). Owner files verified exact against `oil_owner_backup_1800`: `visuals.ini` 666 B `B72AC0E39EDD1EA8` (owner's own `SpecularAAMode=0` addition at 17:35 preserved), `display.ini` `2FD2EC2985CA2C59`, `framecap.ini` `F8D585C85F80FC27`, `hudscale.ini` `F67F07FFC589203C`, `hudgui.ini` `0F4054C28D63EEB0`, `introskip.ini` `52EA91268E51C4E3`, `EnslavedEnhanced.ini` `1AF9245F3B914C8E`, `MonkeyEngine.ini` `274DD159E9FCF032` ReadOnly, `MAINSAVE` 74,121 B `E292E60E5BCFB3E5`; no game process left running. Evidence: `research/artifacts/material-presets-20261225/`.

### Wave 3 material-shader pass: one material-map bake with live material/light extras + Specular AA mode (2026-12-25, F-307)

- **Material shader sources (`src/shaders/sm4/wave3_Material.usf`, `wave3_MaterialTemplate.usf`):** generated from the F-268 SpecAA sources (kept for history) with `cbuffer EEParams : register(b4)` extended to the full 10 float4s (160 bytes): shared 6; `EE_SpecAAParams` at offset 96 (x strength, y variance, z algorithm mode: 0 = existing width heuristic, 1 = Toksvig-style variance remap using RMS normal derivative energy and a sqrt response); two reserved float4s at offsets 112/128 occupying the shared shadow-PCSS slots; `EE_MaterialParams` at offset 144. Live extras in `GetMaterialPointLightTransfer` (all default 0 = stock look): **wrapped skin** (PHONG: `DiffuseColor * (1.0,0.88,0.76) * max(saturate((N.L+0.45)/1.45) - saturate(N.L), 0) * SkinWrap`, shadow/attenuation scaled); **foliage/translucency backlight** (PHONG: `DiffuseColor * (0.94,1.0,0.80) * saturate(-N.L)^2 * 0.85 * FoliageBacklight`, attenuation-only so transmitted light is not killed by the shadow map); **reshade Fresnel sheen** (PHONG + ANISOTROPIC: `SpecularColor * (1 - saturate(N.V))^3 * saturate(N.L+0.15) * 0.85 * ReshadeLighting`, shadow/attenuation scaled). Specular AA mode selects between the legacy and Toksvig-style width in both PHONG and ANISOTROPIC branches.
- **Bake / blob map:** one cache-removed engine material bake (`Material.usf`/`MaterialTemplate.usf` swapped for the `wave3_*` sources, `RefShaderCache-PC-D3D-SM4.upk` renamed, `LocalShaderCache` deleted; title reached in 634 s; `LocalShaderCache_wave3.upk` 54,147,936 B `C1D930B223AB9F5B`; all engine files/caches restored byte+mtime exact). Joined against `LocalShaderCache_original.upk` (10,783 blobs each side): 2212 differing rows → **2210 unique original hashes accepted**, 0 buffer/resource/input/output mismatches after stripping the EEParams cbuffer, 0 bad diffs, 0 non-EEParams diffs. New material map replaces the 893 F-268 blobs (all 893 common; 1317 new blobs for PHONG permutations that now reference `EE_MaterialParams`): `shaderinject10\ps` is now **2273 blobs** (63 post/shadow/motion unchanged + 2210 material), mirrored byte-identical in repo and live. Manifest: `research/artifacts/wave3-material-20261225/wave3_manifest.txt`.
- **Runtime (`d3d10_visuals.inc`, `display.cpp`):** EEParams buffer grown 144 → 160 B (10 float4s); `params[6].z` carries `SpecularAAMode`; `params[9]` carries `SkinWrap`/`FoliageBacklight`/`ReshadeLighting`. The EEParams shader registry moved from 1024-entry linear arrays to an 8192-slot open-addressing pointer table (flags: EEParams / material-b4) so the 2210 material blobs cannot overflow it and `PSSetShader` lookups stay O(1). `VisualSettings` gains `specularAAMode`, `skinWrap`, `foliageBacklight`, `reshadeLighting`; live `visuals.ini [Visuals]` keys `SpecularAAMode` (0/1), `SkinWrap` (0..1), `FoliageBacklight` (0..1), `ReshadeLighting` (0..1), all clamped, template comments added, `display: visuals:` log extended (`specAAMode=... skinWrap=... foliageBacklight=... reshadeLighting=...`). No change to `SpecularAAStrength`/`SpecularAAVariance` defaults (0.5/64) or other features; no new display.ini keys.
- **F10 Visuals (`hudgui.cpp`, `hudgui_i18n.inl`):** new **Material lighting (D3D10)** section (D3D10 backend only) with live **Skin wrap**, **Foliage backlight**, **Reshaded lighting** sliders 0..1 and a **Specular AA algorithm** combo (Classic / Toksvig); reset-category restores all four to 0/Classic. 9 new rows translated for all 10 languages (159 translation rows, every `Tr` literal covered, 0 `?`).
- **Verification:** clean build (0 warnings/0 errors); live `display.asi` 561,152 B `D98CF8C656E4CD16`, `hudgui.asi` 817,152 B `163AF9D25E09B65F` (other live plugins unchanged); live/repo blob folders 2273/2273 identical. Main menu 36-frame harness: clean (F-306 intact), 460 log lines, 0 warnings/errors, `visuals: ... specAAMode=0 skinWrap=0.00 foliageBacklight=0.00 reshadeLighting=0.00`, `Specular AA material shaders active (hash FF5702FE); live parameters on EEParams b4`. F10 panel captures show the new section/controls/hint; clicking the Skin wrap slider wrote `SkinWrap=0.720` to visuals.ini and the left-end click restored `0.000` (324 lines, 0 warnings/errors). Chapter 5 gameplay live A/B (owner 07FC4A25 test save temporarily, 877/869 log lines 0 warnings/errors, 6 off/on pairs per toggle at 4K): Skin wrap gives a localized warm shift on the character region (RGB delta +4.66/+2.91/+1.66 vs ~0 in grass/water/pipes/sky controls); Foliage backlight is zero on the front-lit overlook view and shows large localized transmission deltas when the camera faces the light (rotated-view top cell +23.26/+13.24/+3.53; diff map lights the character and foliage/weeds); Reshade sheen localized on the character region in two runs (up to +3.04 R/+1.65 G, controls ~0); Specular AA Toksvig vs Classic at strength 1.0/variance 512 gives consistent localized shifts (e.g., water +0.07/+0.12/+0.17 and character regions) while controls stay ~0. Owner files restored/verified exact against `oil_owner_backup_1605` (`visuals.ini` `C67FF654F1EC8F55`, `display.ini` `2FD2EC2985CA2C59`, `framecap.ini` `F8D585C85F80FC27`, `hudscale.ini` `F67F07FFC589203C`, `hudgui.ini` `0F4054C28D63EEB0`, `introskip.ini` `52EA91268E51C4E3`, `EnslavedEnhanced.ini` `1AF9245F3B914C8E`, `MonkeyEngine.ini` `274DD159E9FCF032` ReadOnly, `MAINSAVE` 74,121 B `E292E60E5BCFB3E5`); engine `Material*.usf`/`RefShaderCache`/`LocalShaderCache` restored exact; no game process left running. Evidence: `research/artifacts/wave3-material-20261225/`.

### D3D10 HUD/holo: main-menu floating eyelash fix (5434 layer gate) (2026-12-25, F-306)

- **Root cause:** F-303's per-draw holo redirect matched every 924-index DrawIndexed ring/wheel draw with 5434 (SRC_ALPHA/INV_SRC_ALPHA) or 5774 (SRC_ALPHA/ONE) blends. On the main menu the frontend face capture-update pass draws one 5434 924-index layer (`AE15C3B5`, start 25968) in a fresh render target before any ONE/ONE additive blend; pre-F-303 kept it in the engine HDR target because `passSawC7b4` was false. F-303 redirected it into the LDR holo overlay, pulling it out of the HDR scene and compositing it after tonemap over the final frame as a detached duplicate eye/eyelash flashing on Trip's forehead. All-draw old-vs-F-303 traces were identical in every other draw (PS, blend, depth, target, redirect state; only that one draw differed in the 257/263-draw menu frame shapes).
- **Fix (`d3d10_hud_fix.inc`):** track `passSawOneOne` per device entry (reset on game `OMSetRenderTargets` and swap-chain release, set on ONE/ONE UI blend states via `D3D10BlendIsOneOne`). In `D3D10HoloDrawWanted`, 5774 924-index draws still redirect; a 5434 924-index draw only starts a redirect when `redirectMode == 2` or `passSawOneOne` is set (pre-F-303 start rule). If the 5434 layer stays in HDR, the following 5774 draw starts the overlay redirect as before F-303. F-303's per-draw gating stays intact: no state-wide redirects, scene decals/layers stay in HDR, fullscreen overlay quad unchanged. No new ini keys; `D3D10HudFix=1` default unchanged.
- **Verification:** clean build (0 warnings/0 errors); `display.asi` 559,616 B `8DF7EE2F5E45B812` staged live (other live plugins unchanged: `hudgui.asi` `C3A4D6E6B51AB56F`, `hudscale.asi` `93110FAE83677875`, `framecap.asi` `53BA60E1A8B78A28`, `introskip.asi` `3BCC5BCC3D494272`). 4K D3D10 -> DXVK 3.2 main-menu harness twice: 36-frame forehead sheets clean, dark-count pattern matches pre-F-303 clean run, 453 log lines each, 0 warnings/errors. Chapter 5 opening skip fade (owner 07FC4A25 save): black frame mean luminance 4.03 (x6 amplified uniform dark grain, no leftover layers), post-skip gameplay HUD bars/DECOY-EMP ring/orbs/water clean, 851 lines 0 warnings/errors. Command/gameplay harness: 894 lines 0 warnings/errors. Owner files restored byte/mtime-identical (`visuals.ini` `4EFF097BC8FCA59C`, `display.ini` `2FD2EC2985CA2C59`, `framecap.ini` `F8D585C85F80FC27`, `hudscale.ini` `F67F07FFC589203C`, `hudgui.ini` `0F4054C28D63EEB0`, `introskip.ini` `52EA91268E51C4E3`, `EnslavedEnhanced.ini` `1AF9245F3B914C8E`, `MonkeyEngine.ini` `274DD159E9FCF032` ReadOnly, `MAINSAVE` 74,129 B `E1996BD3DAD6E1FF`). Evidence: `research/artifacts/eyelash-menu-fix-20261225/`.

### General bug fixes: D3D9 reset/registries/refresh, F10 defaults/guard, hudscale live reload; SSAA restart hint (2026-12-25, F-305)

- **`display.cpp` SSAA read once:** `ReadVisualsIni` reads `Supersampling` once at launch because the engine viewport is sized at startup; a later value would resize only the backbuffer on a later Reset. The F10 Visuals row tag changed `load` -> `restart` and its hint now reads "Renders above the window, then downsamples. 100% = off. Current linear scale: %.2fx. Applies on the next launch." (10 translations updated; i18n validation: 150 rows, every `Tr` key covered, 0 `?`). Matches `INI_REFERENCE` "Restart required".
- **`display.cpp` D3D9 Reset refresh guard:** only forces `g_settings.refreshHz` when `ModeExists()` lists that refresh rate for the backbuffer size (queried through `GetDirect3D` / `GetCreationParameters`), so an unsupported refresh no longer fails the Reset.
- **`display.cpp` D3D9 Reset shader registries:** keeps the shadow/bloom/motion shader lists and `g_worldShadowShader` across Reset (D3D9 shader objects survive Reset and are not recreated; mirrors the existing post-shader registry retention), so their constants keep being injected after alt-tab or resolution Reset.
- **`display.cpp` in-game motion blur polling:** `PollInGameMotionBlur()` now runs only while `[Display] Enabled=1`, so a disabled display no longer alters engine MotionBlur or writes `MotionBlurSynced` / `MonkeyEngine.ini`.
- **`hudgui.cpp` defaults and toggle guard:** missing-key defaults for `BarIconOffsetY` (-10), `OrbTextDX` (50) and `OrbTextDY` (39) match hudscale's runtime fallbacks; the F10 toggle is handled only after the ImGui backend is ready (no `ApplyPanelOpen` before ImGui init).
- **`hudscale.cpp` live reload:** `g_iniLastWrite` is captured at init and reload compares against it (removes the old first-poll skip); after `LoadSettings` the reload calls `PushMenuFrameOffset()` so an externally edited `MenuFrameY` applies live.
- **Verification:** clean build (0 warnings/0 errors). `hudgui.asi` 807,936 B `C3A4D6E6B51AB56F` staged live; other live plugins from the batch build: `display.asi` 559,616 B `369210ECF7D18A8D`, `hudscale.asi` 196,608 B `93110FAE83677875`, `framecap.asi` 155,136 B `53BA60E1A8B78A28`, `introskip.asi` 129,024 B `3BCC5BCC3D494272`, `dinput8.dll` 168,448 B `84CF961AE99DE2C6`. Live 4K D3D10 -> DXVK 3.2 main-menu smoke: F10 opens/closes, Visuals shows the `restart` tag and new hint; external `hudscale.ini` edit `MenuFrameY=-7 -> 70` and restore each logged `hudscale: settings reloaded from disk`; 327 log lines, 0 warnings/errors. Owner files restored byte/mtime-identical (`MAINSAVE` 74,129 B `E1996BD3DAD6E1FF` mtime 12:36:16, `visuals.ini` `C67FF654F1EC8F55`, `display.ini` `2FD2EC2985CA2C59`, `framecap.ini` `F8D585C85F80FC27`, `hudscale.ini` `F67F07FFC589203C`, `hudgui.ini` `0F4054C28D63EEB0`, `MonkeyEngine.ini` `274DD159E9FCF032` ReadOnly). D3D9-only fixes were code-reviewed only: the dxvk-edition loader forces D3D10 (`ApplyD3D10Renderer`), so they were not exercised in a D3D9 run. Evidence: `research/artifacts/genfix-smoke-20261225/`.

### F10 GTAO/MSAA known-limitation hint + GTAO translation repair (2026-12-25, F-304)

- **Hint:** the F10 **Visuals** tab now shows "Known limitation: GTAO is disabled while MSAA is 2x/4x/8x (raw 1x depth only). Keep MSAA Off to use GTAO; use SMAA and SSAA instead." under the D3D10 **MSAA/SMAA** rows and again in the **Ambient occlusion (GTAO)** section. No behavior change: GTAO still skips with the one-time `D3D10 GTAO: skipped on Nx MSAA scene target (raw 1x depth path only)` log when the engine target is multisampled.
- **Translations:** new row translated for all 10 non-English panel languages (es, fr, de, it, pt-BR, cs, hu, id, pl, ru); repaired the six GTAO rows added in F-299 (`Ambient occlusion (GTAO)`, `Enable GTAO`, the GTAO description, `AO strength`, `AO radius (cm)`, `AO bias (cm)`) whose non-ASCII characters had been stored as `?`. Full i18n validation: 150 translation rows, every `Tr` literal covered, 0 rows with `?`, each row 10 translations.
- **Verification:** clean build (0 warnings/0 errors); new `hudgui.asi` 807,936 B `3560168D6D275506` (was 805,376 B `C37F76C9DE2031EB`), staged live; live `display.asi` kept at the F-303 build `4AB3B060B9DF3451`. Live 4K D3D10 -> DXVK 3.2 main-menu panel captures: English `research/artifacts/hint-shaders-20261225/hint_panel/` (`visuals_top.jpg` shows the hint under MSAA/SMAA; `visuals_scroll3.jpg` shows it in the GTAO section with owner values AO strength 0.75 / radius 120 / bias 4.0), French run `hint_panel_fr/` confirms the translations render (`Limitation connue : ...`, repaired GTAO rows). Logs 324 lines, 0 warnings/errors each; owner files restored byte/mtime-identical (`MAINSAVE` 74,129 B `E1996BD3DAD6E1FF`, the owner's current save; `visuals.ini` `C67FF654F1EC8F55`, `display.ini` `2FD2EC2985CA2C59`, `framecap.ini` `F8D585C85F80FC27`, `MonkeyEngine.ini` `274DD159E9FCF032` ReadOnly).

### Shader sources consolidated under `src/shaders` (2026-12-25)

- **Moved (no shader behavior change):** all remaining project shader sources now live under tracked `src/shaders/`: `postaa/` (`ee_postaa_smaa.hlsl`, `SMAA.hlsl`, legacy `ee_postaa_d3d10.hlsl`, new `rebuild.ps1`), `imgui/` (`hudgui_d3d10.hlsl`, moved from `src/features/release/hudgui/`, new `rebuild.ps1`), and `sm4/` (127 `.usf` sources incl. the `_EE` post/bloom/shadow/motion variants and `specaa_*`, `ee_shadow_blur_d3d10.hlsl`, `README.md`, `build_sm4_shaders.ps1` outputting to `build\shadercompile\sm4\out`), next to existing `gtao/`. Removed the duplicate `tools/shadercompile/imgui_d3d10.hlsl` and root `tools/shadercompile/ee_shadow_blur_d3d10.hlsl`; `tools/shadercompile/` keeps only the D3D9 helper and stale generated outputs.
- **References updated:** header comments in `d3d10_postaa.inc`, `d3d10_smaa_data.inc`, `d3d10_visuals.inc`, `hudgui_d3d10_shaders.inc`; docs (`README.md`, `THIRD-PARTY-NOTICES.md`, `docs/reference/BINARY_NOTES.md`, `docs/reference/AO_RESEARCH.md`, `docs/project/DXVK_RELEASE_READINESS.md`, `docs/project/MODDING_PLAYBOOK.md`, `tools/README.md`).
- **Verification:** `src/shaders/gtao/rebuild.ps1 -Check`, `src/shaders/postaa/rebuild.ps1 -Check` (kD3D10SMAAEdgePS 1,908 B, kD3D10SMAAWeightPS 8,856 B, kD3D10SMAANeighborhoodPS 1,652 B) and `src/shaders/imgui/rebuild.ps1 -Check` (kHudGuiD3D10VS 876 B, kHudGuiD3D10PS 664 B) all match the checked-in arrays; `src/shaders/sm4/build_sm4_shaders.ps1` rebuilt all 63 post/shadow/motion blobs byte-identical to `shaderinject10\ps` plus the 4 `families` copies; `ee_shadow_blur_d3d10.hlsl` compiles to the embedded `kD3D10ShadowBlurPS` (1,164 B) with `ps_4_0 /E Main /Gec /Gfa`. Clean dxvk-edition build (0 warnings/0 errors).

### D3D10 HUD/holo overlay: keep scene decals/layers in HDR; cutscene fade remnants fixed (2026-12-25, F-303)

- **Root cause:** the F-252 depth-tested holo redirect caught any HDR-target draw with the scene DSV under the depth-UI state (test on, write off, LESS_EQUAL, no stencil) plus UI blends (5434 SRC_ALPHA/INV_SRC_ALPHA, 5774 SRC_ALPHA/ONE, C7B4 ONE/ONE). The engine's whole world translucent/layer pass (water/oil films, ground grime/oil-stain decals, smoke, haze, particles, pickup glows) uses the same state, so those draws were moved into the LDR overlay and composited after the HDR tonemap/bloom and after cutscene fades: dark raw decal blobs appeared on the ground in normal gameplay and glowing/oil-film layers stayed visible when skipping the Chapter 5 opening cutscene faded to black.
- **Fix (`d3d10_hud_fix.inc`):** the depth-tested holo redirect is now decided per draw: only the 924-index DrawIndexed ring/wheel draws (command/locator ring, Trip Shop / Level Up wheel, menu holo decorations) under the depth-UI state with 5434/5774 blends are redirected; the depth-off RGB-only fullscreen menu/shop backdrop tint quad is still matched by state. Every other translucent/layer draw ends any holo redirect and stays in the engine HDR target (engine tonemap/bloom/fades apply). Removed the old pass-state heuristics and the 96-index smoke special case. No new ini keys; `D3D10HudFix=1` default unchanged.
- **Verification:** 4K D3D10 -> DXVK 3.2 with owner configs (GTAO=1/0.75, PostAA=1), 0 warnings/errors in every run. Chapter 5 opening cutscene skip (owner's 74,064 B `07FC4A25` save): pre-fix the fade-to-black frame left blue wisps, golden sheen and pink/cyan/green strips visible (matches owner screenshots); with the fix the black frame (mean luminance 4.0) brightened x6 is uniform dark grain with no leftover decals/glows, and the fade-in to gameplay is clean. Gameplay after skip shows the HUD bars, DECOY/EMP command ring, orb counters and water oil-sheen/glints rendering normally; main menu/title matches the reference capture; Chapter 2 opening cutscene clean. Logs: fix_cut 853 lines, ch2 777, menu 321, radial 850, all 0 warnings/errors. Final `display.asi` 559,616 B `4AB3B060B9DF3451` (matches `build\`, staged live); other live plugins unchanged. Owner files restored byte/mtime-identical: `visuals.ini` 648 B `C67FF654F1EC8F55`, `display.ini` 1905 B `6FCD86C2B2072847`, `framecap.ini` 812 B `D748A86B826B8784`, `MonkeyEngine.ini` 41,553 B `274DD159E9FCF032` ReadOnly, `MAINSAVE` 74,064 B `07FC4A25BD44C579` (mtime 11:45:49 preserved). Evidence: `research/artifacts/hud-layer-decals-fix-20261225/`.

### D3D10 GTAO final QA: ghosting check + off/on frame rate, AO finished (2026-12-25, F-302)

- **Ghosting check (no shader change):** real 4K Chapter 3 forest gameplay with the game window re-focused after load (W key-repeat locomotion, mouse camera turn, forward runs toward the enemy path and boulder/collapsed building) at owner strength 0.75 and amplified 1.5, plus `GTAODebug=1` occlusion-map runs. No dark trails behind Monkey on open grass, no AO smears on vacated ground, and the occlusion map shows silhouette/contact AO tracking the character without a residual blob; 0 warnings/errors (890 log lines). Re-checked the F-301 cutscene timeline/stills: no cut-recovery grain and no visible moving-character ghosting, so the deferred slope-aware tolerance, wider low-count blur and reprojected dither-freeze lookup were not needed; depth sampling and camera-cut thresholds unchanged.
- **Frame rate off/on (static forest view, 4K, RTSS overlay, 6 samples per phase after 4 s settle, off/on/off/on):** off 69-70 / 64-65 FPS (frametime medians 17.15 / 18.85 ms); on 62-63 / 57-58 FPS (frametime medians 18.9 / 19.95 ms, one 28.4 ms outlier). Paired cost is about -7 to -8 FPS and +1-2 ms per frame, consistent with F-300's 65 -> 58 FPS / 16.3-16.4 -> 18.9-19.1 ms. GTAO stays off by default and live.
- **State:** final rebuilt `display.asi` 559,616 B `BA42DB0C308B5181` (same F-301 shader blobs; matches `build\`, staged live). Owner files restored byte/mtime-identical (`visuals.ini` 648 B `C67FF654F1EC8F55` with GTAO=1/0.750, `display.ini` 1905 B `6FCD86C2B2072847`, `MonkeyEngine.ini` 41,553 B `274DD159E9FCF032` ReadOnly, `MAINSAVE` 74,129 B `8E6DE40F4DCCC835`). Evidence: `research/artifacts/gtao-final-qa-20261225/`. AO is finished for this line.

### D3D10 GTAO shader sources tracked (2026-12-25)

- **Sources now in the repo:** moved `ee_gtao_common.hlsl`, `ee_gtao_mask.hlsl`, `ee_gtao_blur.hlsl`, `ee_gtao_apply.hlsl` and `ee_gtao_temporal.hlsl` from the gitignored `tools/shadercompile/` into tracked `src/shaders/gtao/`; no shader behavior change.
- **Rebuild script:** `src/shaders/gtao/rebuild.ps1` locates the Windows SDK `fxc.exe` (or accepts `-Fxc <path>`), compiles the four `ps_4_0` pixel shaders with `/Gec /Gfa`, and rewrites the four byte arrays in `src/features/release/display/d3d10_gtao_data.inc`. `-Check` compiles to a temp folder and compares against the embedded arrays without changing the file (exit code 1 if they differ). The `d3d10_gtao_data.inc` header now points at the tracked sources and script.
- **Verification:** `rebuild.ps1 -Check` and a full rebuild both match the checked-in blobs byte-for-byte (`kD3D10GTAOMaskPS` 11,432 B, `kD3D10GTAOBlurPS` 11,956 B, `kD3D10GTAOApplyPS` 8,668 B, `kD3D10GTAOTemporalPS` 8,400 B); only the header comment in `d3d10_gtao_data.inc` changed.

### D3D10 GTAO cutscene temporal flicker fix + upsample fix (2026-12-25, F-301)

- **Owner upsample fix kept:** `ee_gtao_apply.hlsl` / `kD3D10GTAOApplyPS` (8,668 B) no longer hard-rejects depth-mismatched taps in the full-res upsample; all four quarter-res taps contribute with weight `(bw + 0.02) / (0.05 + r*r)`, so the closest-depth tap still wins when none match well instead of snapping to `AO = 1` at character outlines.
- **Cutscene flicker root cause (not the camera capture):** diagnostic readback on the Chapter 2 opening cutscene showed one main ViewProjection per frame, near-identity reprojection (sub-texel NDC, expectedW error < 0.1 cm) through cuts and smooth FOV zooms, but temporal history count stayed at 1-5 on 20-95% of foreground pixels during camera/character motion. Three compounding bugs in F-300's temporal resolve: (1) history depth gate `max(8, W*0.04)` was too tight for quarter-res history depth point samples (4 full-res pixels apart) under sub-texel camera motion on detailed/grazing close-up geometry; (2) `hCnt *= saturate(hW*1.5)` scaled the count by the depth-error-weighted bilinear sum, which decayed every frame whenever taps were sloped or partially matched even at 99.9% acceptance; (3) the 4x4 Bayer dither phase rotated every frame even on pixels that never accumulated, turning raw noise into visible flicker.
- **Temporal fix:** `ee_gtao_temporal.hlsl` uses a quarter-res-aware history tolerance `max(8, expectedW*0.20)`, tracks geometric bilinear coverage `hCov` separately from depth-weighted `hW`, resets only when `hW < 1e-4 || hCov < 0.05`, keeps the count (`hCnt *= saturate(hCov*8)`) whenever the footprint is usable, and widens the 3x3 clamp stats to 10% depth match with minimum band `max(1.5*sigma, 0.04)+0.02`. `ee_gtao_mask.hlsl` binds previous history on `t1` and freezes its dither phase while history is invalid or previous count < 3.5. `d3d10_gtao.inc` adds `D3D10GTAOIsCameraCut` (resets history on >10 deg view-forward rotation or >150 cm PreViewTranslation jump between AO frames; smooth FOV zooms are still handled by exact VP reprojection) and binds `histSrv[histPrev]` on `t1` for the mask pass. `d3d10_gtao_data.inc` rebuilt (owner apply blob preserved byte-identical; mask 11,432 B, temporal 8,400 B, blur 11,956 B). No new INI keys; `GTAODebug=4` unchanged.
- **Verification:** clean build `display.asi` 559,616 B `845CC575F43C5200` staged live; probe stats in the Chapter 2 cutscene went from mean count 2-10 / low-count 20-95% during motion to foreground count ~15-16 / low-count median 0% (p90 0.1%) with only cut frames resetting for 1-2 frames; `GTAODebug=4` 97.2% bright (converged) in cutscene; 0 warnings/errors in final cutscene (`final_q1`, log 778 lines) and Chapter 3 forest gameplay (`final_g1`, log 889 lines) runs; on/off/occ/count/strength 1.5/walk captures clean; owner configs/save restored byte-identical (`visuals.ini` 648 B `C67FF654F1EC8F55`, `display.ini` 1905 B `6FCD86C2B2072847`, `MonkeyEngine.ini` 41,553 B `274DD159E9FCF032` ReadOnly, `MAINSAVE` 74,129 B `8E6DE40F4DCCC835`). Live `hudgui.asi` 805,376 B `C37F76C9DE2031EB`, `dinput8.dll` 168,448 B `DEF05A10BF35936C`, `framecap.asi` 155,136 B `9D95C21FB9462A53`, `hudscale.asi` 196,608 B `BD790E97767C5BEB`, `introskip.asi` 129,024 B `BB5C9BD5E58B1576` unchanged. Evidence: `research/artifacts/gtao-cutscene-fix-20261225/`.

### D3D10 GTAO temporal resolve + dither pattern fix (2026-12-25, F-300)

- **Temporal accumulation (pass 2):** new `src/shaders/gtao/ee_gtao_temporal.hlsl` + `kD3D10GTAOTemporalPS` between the quarter-res mask and blur. Reprojects the previous history without motion vectors: `reproj = invViewProj(cur) * T(prevPreViewTranslation - curPreViewTranslation) * viewProj(prev)` (row-vector; `PreViewTranslation` at floats 20..22 of the 96-byte `VSOffsetConstants`), depth-checks the 4 bilinear history taps against the reprojected linear view depth, clamps history to the current 3x3 neighborhood mean +/- 1.5 sigma + 0.02, restarts on partial coverage/disocclusion and blends with a max-16-frame EMA (alpha floor 1/16). Double-buffered quarter-res RGBA16F history targets (R = AO, G = W/10000, B = sample count) are created/released with the AO targets; history is invalidated when a Present had no AO pass (live toggle, MSAA/cinematic skip, startup) and the previous view-projection/translation are stored per AO frame. The WIP temporal path was fixed: its reprojection vector is the normalized current clip point (`prevClip / W_cur`), so `h.w = W_prev / W_cur` (1 at rest), not `W_prev`; the WIP shader used `expectedW = h.w` and rejected `h.w < 1`, so every history depth test failed and the temporal resolve never engaged. Fixed to `expectedW = h.w * wC` with `h.w <= 0 || expectedW < 1` rejection (checked against synthetic row-vector projection pairs, max error ~1e-14).
- **Dither/blur pattern fix:** the WIP mask switched to an ordered 4x4 Bayer rotation/step-jitter (`kBayer`, golden-ratio frame-index shifts, quadratic sample spacing, XeGTAO-style radius falloff). The old 5x5 Gaussian `[1,4,6,4,1]` folds the 4x4 phases to 6/4/2/4 of 16, leaving a visible ~16-pixel repeating grid at rest that crawls in motion; the blur now uses `[1,2,2,2,1]` per axis (every phase weight exactly 1/16, cancelling the dither on smooth surfaces) and reads the temporal output, preserving the sample count in B.
- **Hooks/state/UI:** `EEGTAOConstants` grown to 9 float4 (c4 z history-valid, w frame; c5..c8 reprojection rows); `D3D10GTAOOnViewProj` also captures `g_d3d10GTAOTrans`; `D3D10GTAOEndFrame` invalidates history on frames without AO; a missing view-projection at startup waits silently instead of logging a spurious warning; `GTAODebug` range extended to 4 = temporal accumulation count (0..16 via the debug apply blend); template comment, `display.cpp` clamp and active log updated (`quarter-res horizon AO + temporal resolve ... phase-cancel depth-aware blur`).
- **Verification:** clean build; live 4K D3D10 -> DXVK 3.2 Chapter 5 test logged `display: D3D10 GTAO active: quarter-res horizon AO + temporal resolve at 3840x2160 (mask 960x540 + phase-cancel depth-aware blur; raw R24 depth; radius=120cm bias=4.0 strength=0.75 steps=5 slices=4 fade=2500..6000; HDR pre-post multiply blend, scene alpha preserved)` with 0 GTAO warnings/errors (one pre-existing F-046 viewport-size warning at exit); `GTAODebug=4` shows the static foreground converged at 16 samples (white), sky reset to 1 (dark), disoccluded character contours recovering after walking; before/after debug-occlusion, on/off/strength-1.5 and motion captures show a clean AO result with normal HDR post chain (DOF/bloom/tonemap); on cost unchanged (~18.9-19.1 ms on vs 16.3-16.4 ms baseline in the settled overlay test; the temporal pass is quarter-res). Owner `visuals.ini` restored 648 B `C67FF654F1EC8F55` (contains `GTAO=1`, `GTAOStrength=0.750`), `MAINSAVE` 74,121 B `7BCC8374AEB96B08` unchanged, `MonkeyEngine.ini` ReadOnly. Final build staged live (`display.asi` 559,104 B `30957E574DF87959`, `hudgui.asi` 805,376 B `789F97DEB1ECCBA6`, `dinput8.dll` 168,448 B `A7E25D9E772FAAD4`, `framecap.asi` 155,136 B `4B4D864DD119E7F1`, `hudscale.asi` 196,608 B `579B8646EAA89BA1`, `introskip.asi` 129,024 B `97BF9D260DE6B2AA`). Evidence: `research/artifacts/gtao-refine-20261225/`.

### D3D10 GTAO ambient occlusion (2026-12-25, F-299)

- **New `src/features/release/display/d3d10_gtao.inc` + `d3d10_gtao_data.inc` + `src/shaders/gtao/ee_gtao_*.hlsl`:** real depth-driven GTAO (Algorithm 1 of Jimenez et al. 2016: slices around the view vector, dual horizon-cosine search, normal projected into the slice plane, analytic cosine-weighted inner integral) at quarter resolution from raw R24 scene depth. View-space reconstruction uses the projection scales captured from the main ViewProjection (`W = linearA / (linearB - deviceZ)`), per-pixel rotated slices, fast `acos` approximation and slice rotation recurrence; the raw depth SRV is bound after OM is switched off the scene DSV (F-297 ordering). The AO mask packs visibility in R and linear view depth W/10000 in G (RGBA16F), so the 5x5 quarter-res depth-aware bilateral blur and the full-res depth-aware 4-tap bilinear upsample need no separate depth loads. The full-res apply pass writes only the AO shade and multiplies it into the engine HDR target with alpha-preserving blending (`SrcBlend=DEST_COLOR`, `DestBlend=ZERO`; alpha `ZERO/ONE`), removing the HDR copy and scene-colour read (~4.4 ms -> ~2.7 ms added at 4K). Runs at the pre-clear `ClearDepthStencilView` hook before engine DOF/bloom/tonemap, preserving the HDR alpha `1/W` encoding; HUD/F10 untouched; **off by default**. Single-sample raw depth path only: MSAA scene targets skip AO with an info log.
- **Hooks/tracking:** `ClearDepthStencilView` vtable slot 36 added; 96-byte `VSOffsetConstants` main-view capture in the existing `UpdateSubresource` detour; draw-dirty tracking in the four draw detours; main scene DSV + full-size HDR target tracking in `RecordD3D10EngineTarget`; end-of-frame dirty reset at Present; resource cleanup in `ReleaseD3D10SwapChainReferences`.
- **Settings/UI:** `visuals.ini` `GTAO=0` (live), `GTAOStrength=1.0` (0-2), `GTAORadius=120` cm (5-400), `GTAOBias=4.0` cm (0-50); hidden live keys `GTAOFadeStart=2500`, `GTAOFadeEnd=6000` (cm), `GTAOSteps=5` (2-16), `GTAOSlices=4` (2-8), `GTAODebug` (0 off, 1 occlusion map, 2 linear depth, 3 normals); commented template entries; `display: visuals:` log extended; F10 Visuals > **Ambient occlusion (GTAO)** section with live checkbox and strength/radius/bias sliders, 6 new strings in 11 languages; checkbox click verified writing `GTAO=1` / `GTAO=0`.
- **Verification:** clean build (0 warnings/0 errors); live 4K D3D10 -> DXVK 3.2 Chapter 5 test logged `D3D10 GTAO active: quarter-res horizon AO at 3840x2160 (mask 960x540 + depth-aware blur; raw R24 depth; radius=120cm bias=4.0 strength=1.00 steps=5 slices=4 fade=2500..6000; HDR pre-post multiply blend, scene alpha preserved)`, 0 warnings/errors; debug occlusion/depth/normal views verified; on/off crops show subtle grounding at boots, grass and tree-root bases at defaults and clear grounding at strength 1.5, with crane/sky/distant geometry unchanged; HDR alpha preserved (DOF/tonemap normal); F10 panel shows the GTAO section and controls write live keys; settled RTSS overlay at 4K: off 65 FPS / 16.3-16.4 ms, on 58 FPS / 18.9-19.1 ms (~+2.7 ms added). Owner configs restored byte-identical (`visuals.ini` 620 B `279E0A68BDEA6F74`, `MonkeyEngine.ini` ReadOnly) and `MAINSAVE` 74,129 B `FAF015D33D6A3FE1` unchanged. Final build staged live (`display.asi` 547,328 B `4C414DD5AEB706E2`, `hudgui.asi` 805,376 B `61D8741AF960853E`, `dinput8.dll` 168,448 B `D089E8EDE586189B`, `framecap.asi` 155,136 B `1B3F2ADDF0218BE5`, `hudscale.asi` 196,608 B `C7E559057CE3DE29`, `introskip.asi` 129,024 B `285F6FD365CF6973`). Evidence: `research/artifacts/gtao-20261225/`.

### D3D10 contact shadows experiment removed (2026-12-24, F-298)

- **Removed the experimental D3D10 contact-shadow feature and its shared scene-depth hooks:** deleted `d3d10_contact.inc`, `d3d10_depth.inc`, `d3d10_depth_data.inc` and the contact/depth shader sources/blobs; removed the `CreateTexture2D` shader-resource flag hook, `ClearDepthStencilView`/`UpdateSubresource`/Present depth hooks, the `visuals.ini` contact keys/template entries, the F10 Visuals > **Contact shadows** section with its 11-language strings, and the contact fields from the `display: visuals:` log line. Product source is byte-identical to pre-Wave-2 `af27fa3`.
- **Why:** owner review after F-295/F-297: even with raw 24-bit depth, correct cm scale, distance fade and depth-aware blur/upsample the effect stayed too subtle at clean settings and did not meet the visual bar; the attempt also multiplied the final LDR frame rather than ambient/direct light separately.
- **Knowledge kept for a future GTAO pass (F-295, F-297, F-298; artifacts under `research/artifacts/wave2-contact*`):** the raw R24 main scene depth buffer is readable under DXVK 3.2 when its depth SRV is bound after unbinding the scene DSV (the earlier zero-read was a binding-order issue); the main view-projection, camera basis and directional light direction capture points are verified; the engine scene-colour alpha encodes `linearA / W = linearB - deviceZ` (true cm scale, not `1/W`). The full F-295/F-297 implementation remains in local git history (`d3b37f1`, `e649768`) as a reference for the depth snapshot and reconstruction code.

### Native D3D10 post-AA switched to SMAA 1x (2026-12-24, F-294)

- **Replaced the local-shape CMAA pass with full SMAA 1x:** owner feedback after F-293 was that the simplified CMAA blend still added edge stepping rather than cleaning it. The post-AA pass now runs the MIT-licensed SMAA 1x reference algorithm (luma edge detection -> blending weights -> neighborhood blending, `SMAA_PRESET_HIGH`, three SM4 passes from `tools/shadercompile/ee_postaa_smaa.hlsl`) with the reference `AreaTex` (160x560 RG8) and `SearchTex` (64x16 R8) lookup textures embedded in `d3d10_smaa_data.inc`. The pass still runs at D3D10 Present before `CompositeD3D10Overlay` (HUD/F10 panel untouched), supports RGBA8/R10G10B10A2 and SSAA-sized backbuffers, and saves/restores all device state. Default remains off.
- **UI/licence:** F10 Visuals > Supersampling > Anti-aliasing checkbox labelled **SMAA** (`visuals.ini` key stays `PostAA`, 11-language row updated; shortened from `Post-AA (SMAA)` to `SMAA` on owner request); SMAA MIT notice added to `THIRD-PARTY-NOTICES.md` with `src/third_party/smaa/LICENSE.txt`.
- **Verification:** clean build (0 warnings/0 errors; `display.asi` 503,808 B incl. embedded SMAA data/LUTs); live 4K D3D10 -> DXVK 3.2 test logged `D3D10 post-AA active: SMAA 1x HIGH (edge/weights/neighborhood) at 3840x2160 (format 28, before HUD overlay)`, 0 warnings/errors, clean forest view with SMAA on/off captures; owner configs restored byte-identical (`visuals.ini` `B8193E38...`, `PostAA=0`) and `MAINSAVE` unchanged. Fixed build staged live. Evidence: `research/artifacts/d3d10-smaa-20261224/`.

### Native D3D10 post-AA (CMAA) under Visuals > Supersampling > Anti-aliasing (2026-12-24, F-291)

- **Native D3D10 post-AA pass:** added a two-pass local-shape CMAA post-process (edge detection into an RGBA8 edge target, then local-shape blend into the backbuffer) over the finished tonemapped scene at D3D10 Present, before `CompositeD3D10Overlay` so the HUD/hologram overlays and the F10 panel stay crisp. It uses the archived `EECMAA.usf` edge/blend math ported to SM4 (`tools/shadercompile/ee_postaa_d3d10.hlsl`, precompiled blobs embedded in `d3d10_postaa.inc`) with the overlay full-screen VS; supports 8-bit RGBA8 and 10-bit R10G10B10A2 backbuffers and SSAA-sized backbuffers, and saves/restores all Present-time device state. Default off.
- **Settings/UI:** `visuals.ini` key `PostAA` (0/1, default 0, live) with commented template entry; F10 Visuals > Supersampling > Anti-aliasing now has a live **Post-AA (CMAA)** checkbox under MSAA on the D3D10 backend with 11-language panel strings; the `display: visuals:` log line includes `postAA=`.
- **Post-AA halo/pixelation fix (2026-12-24, F-293):** the literal `EECMAA.usf` blend could produce negative center weights on dense texture/speckle edge patterns (especially with sharp `MipBias=-3` textures at 4K), causing ringing / dark pixelated outlines across foliage and character detail. BlendPS now normalizes weights when their sum exceeds 1 (center weight stays >= 0), and the CMAA locals were retuned for sharp 4K textures (threshold 0.10, local contrast 0.5, blur 0.6). Offline simulation of the shader: changed pixels in a dense forest crop dropped 12.5% -> 2.3% (negative center weights 41,557 -> 0, >30/255 diffs 39,352 -> 8,994); live 4K forest test on the fixed build rendered cleanly with the post-AA pass active, 0 warnings/errors. Evidence: `research/artifacts/d3d10-postaa-fix-20261224/`.
- **Verification:** 4K D3D10 -> DXVK 3.2 live test: with `PostAA=0` the pass did not run; enabling live logged `D3D10 post-AA active: CMAA edge+blend passes at 3840x2160 (format 28, before HUD overlay)`, 0 warnings/errors; the F10 checkbox wrote `PostAA=1` -> `PostAA=0` and toggled the pass; static-region A/B showed edge pixels blended by the pass while two off captures in the same region were pixel-identical; HUD and F10 panel rendered unchanged. Owner configs (`MonkeyEngine.ini` ReadOnly) and `MAINSAVE` were left byte-identical. Evidence: `research/artifacts/d3d10-postaa-20261224/`.

### D3D10 water-reflection near-plane clip fix (2026-12-24, F-290)

- **Water reflection streak fixed:** the engine's D3D10 rasterizer states are all created with `DepthClipEnable=FALSE`. The planar water reflection's mirrored capture camera sits just below the water plane, so near/underwater geometry at the near plane (a large support pillar) was not clipped and smeared across `rt_waterRef2` as a vertical bar, showing up as a dark vertical streak in the water. `display.asi` now recognises the mirrored capture view from the 96-byte `VSOffsetConstants` uploads (it is the only view whose view-projection matrix has a negative determinant) and, while that view is active, binds cached `DepthClipEnable=TRUE` twins of the engine's rasterizer states through an `RSSetState` hook. The main scene keeps its original states, so only the reflection pass changes.
- **Verification:** Frida A/B at the Chapter 5 water overlook (same clip-twin logic) removed the pillar from the 1024x1024 capture and the streak from the water; live D3D10 -> DXVK 3.2 x32 build logs `D3D10 water reflection: near-plane clipping enabled for the mirrored capture view (DepthClipEnable=True)`, 0 warnings/errors, and the Chapter 5 crash-site water view captures cleanly; owner configs (`MonkeyEngine.ini` ReadOnly) and `MAINSAVE` left byte-identical. Evidence: `research/artifacts/d3d10-water-reflection-20261224/`.

### DXVK-edition packaging path (2026-12-24, F-289)

- **DXVK packaging:** `tools/build/package.ps1` now selects the edition from the checked-out branch (`dxvk-edition` -> `dxvk`, otherwise `main`; `-Edition dxvk` also accepted). The DXVK path bundles `dinput8.dll`, the five release plugins, `EnslavedEnhanced\shaderinject10\ps\*.bin` (956) + `families\*.bin` (4), the pinned unmodified DXVK 3.2 x32 DLLs (`dxgi.dll`, `d3d10core.dll`, `d3d11.dll`; SHA-256 checked), `dxvk.conf`, a plain-text DXVK `README.txt` (with the DXVK zlib/libpng notice) and a DXVK `uninstall.bat` that removes the loader, DXVK DLLs, `dxvk.conf`, plugins and `shaderinject10` (then offers to delete `EnslavedEnhanced`). Output is `release\EnslavedEnhanced-<version>-dxvk.zip`; `-Edition main` from `dxvk-edition` is refused when the main release zip exists, so the published `EnslavedEnhanced-0.5.1.zip` (`097908C2...`) and 0.5.0 are never touched. `tools/build/make-zip.py` now emits directory entries for every staged folder. Local test package: `EnslavedEnhanced-0.5.1-dxvk.zip`, 8,788,509 B, SHA-256 `2615808ED81E04AC115D22323042422CA17BC81A4C996E63A914D3EE7596F0C4`; payload/zip contents, binary/shader hashes and an isolated uninstaller dry-run verified; fresh-install QA from the zip is still pending. Evidence: `research/artifacts/dxvk-packaging-20261224/`.
- **Review cleanup (`fd58b16`):** extracted the GitHub update checker into `hudgui_update.inl` (the Open release page button now always opens the fixed releases URL instead of a response-supplied `html_url`), shared the PCSS defaults/limits between `display.cpp` and `hudgui.cpp` in `src/include/visual_defaults.h`, made the PCSS min/max radius sliders push each other, added the README uninstall note, and shortened the Display-tab hint (removed the stale "Press Save before quitting" since values flush automatically). Clean build, 0 warnings/errors.

### Framerate lock target fix (2026-12-24, F-288)

- **F10 Display > Frame rate > Target FPS now applies live:** the slider only updated `g_frameMaxFps` in memory and never wrote `[Cap] MaxFps` to `framecap.ini`; only the Lock frame rate checkbox wrote `LockFps`, so enabling the lock kept reusing the last saved target (the owner's 72 FPS). Added `FlushFrameValues()` (throttled 120 ms while dragging, forced on panel close) writing `MaxFps`. Verified live: lock on at 72 -> `cap ON at 72 FPS (manual lock)`, changing the slider wrote `MaxFps=141` and the log showed `cap ON at 141 FPS (manual lock)`, then `MaxFps=112` / `cap ON at 112 FPS`; 0 warnings/errors, owner `framecap.ini` restored (LockFps=0, MaxFps=72). Evidence: `research/artifacts/framecap-target-fix-20261224/`.

### Native D3D10 MSAA under SSAA in the F10 Visuals tab (2026-12-24, F-287)

- **F10 Visuals > Supersampling > Anti-aliasing > MSAA (Off / 2x / 4x / 8x):** exposes the game's native D3D10 renderer MSAA (already present in the engine and capped by `CheckMultisampleQualityLevels`), writing `[Display] D3D10MaxMsaa` (`1`/`2`/`4`/`8`; `0` remains an ini-only engine-stock value). Default stays Off (`1`) for 4K performance; the setting applies on the next launch. The old D3D9 offscreen "MSAA (experimental)" section in the Visuals tab is replaced by this native D3D10 section and kept only for the D3D9 fallback.
- **Loader sample floor:** the DXVK loader now raises `[SystemSettings] MaxMultisamples` in the user `MonkeyEngine.ini` to the requested cap when it is lower (never lowers it; preserves the ReadOnly attribute), because the engine also caps its sample choice by `MaxMultisamples` and stock configs ship `1`. This only applies while `D3D10HudFix=1` (the cap and sample-matched overlays live in that hook path); `D3D10MaxMsaa` values are validated to `0/1/2/4/8`, and an "already covers" log line avoids rewrites.
- **i18n repair:** the 13 DXVK-only MSAA/PCSS translation rows had non-ASCII text mangled to `?`; restored proper UTF-8 across all 11 languages and added the new Anti-aliasing/MSAA/hint strings (141 rows, every `Tr` key covered). Verified in English and French at 4K; the D3D10 Visuals tab no longer shows the D3D9 offscreen MSAA section.
- **Verification:** clean dxvk-edition build (0 warnings/0 errors) and live DXVK 3.2 4K tests with all owner files restored byte-identical: `MaxMultisamples=1` + `D3D10MaxMsaa=4` -> loader log `1 -> 4`, `MSAA capped to 4 samples`, `LDR overlay ready 3840x2160 (4x MSAA)`, 0 warnings/errors; `MaxMultisamples=16` logs `already covers`; selecting 2x in the F10 combo wrote `D3D10MaxMsaa=2`; native engine 1x/2x/4x/8x targets verified under DXVK. Evidence: `research/artifacts/d3d10-msaa-20261224/`.

### D3D10 renderer base and shell port (2026-12-19/20)

- **Main-menu Trip face/hair lighting fixed (2026-12-20):** the D3D10 shadow-projection replacements (`BA08E0D2`, `5C31AD5C`) relied on the engine's `SampleOffsets` table, which the D3D10 renderer never fills because its stock shader leaves it unused; all 32 PCF taps collapsed onto one point, losing self-shadowing and over-lighting Trip's hair/face in the main-menu capture. Rebuilt both blobs with a procedural 32-tap per-pixel rotated PCF footprint derived from `ShadowBufferSize` (radius 2 shadow texels, `EE_ShadowParams.w` overridable) plus the receiver bias/slope; the main menu matches the stock look again and gameplay shadows stay soft.

- **DXVK edition default renderer on normal launches:** the loader rewrites `[SystemSettings] AllowD3D10=True` in the user `MonkeyEngine.ini` before the engine reads it (preserving the ReadOnly attribute), so launching Enslaved from Steam with no launch options always starts on the native D3D10 renderer through DXVK 3.2. Verified with a no-argument launch: loader log `d3d10: AllowD3D10=True applied before the engine started`, display/hudgui/framecap D3D10 paths armed, DXVK logs written, SM4 shaders replaced, main menu rendered. The owner `MonkeyEngine.ini` now carries `AllowD3D10=True` (41,553 B, SHA-256 `274DD159E9FCF032...`, ReadOnly).
- **D3D10 HUD fix under DXVK and ReShade (`137b19b`):** `d3d10_hud_fix.inc` hooks the D3D10 device **vtable slots** directly (`ApplyD3D10DeviceVtableHooks`) so the LDR HUD/hologram overlay chain sits in front of ReShade's D3D10 wrapper as well as native D3D10; the overlay composite finds the device by `usedThisFrame` instead of `swapChain->GetDevice()` (ReShade returns a different inner pointer). Verified at 4K with and without ReShade.
- **D3D10 swap-chain, window and display controls (`004f749`, `6e94c38`):** DXGI swap-chain detour applies `display.ini` resolution, windowed/borderless/fullscreen, refresh and VSync; borderless/windowed styling is maintained per frame on the D3D10 window; shared per-frame work (visuals.ini polling, model LOD bias, Hor+ FOV refresh, engine motion-blur sync) now runs from the D3D10 Present path.
- **D3D10 10-bit SDR and SSAA (`6e94c38`):** `TenBitOutput=1` switches the windowed swap chain to `DXGI_FORMAT_R10G10B10A2_UNORM` (with automatic fallback to the game's descriptor on failure) and rewrites the engine's hard-coded `R8G8B8A8_UNORM` backbuffer RTV to the 10-bit resource format; `Supersampling` enlarges the backbuffer while the window stays at the output size; `MaxAnisotropy` raises anisotropic samplers via `CreateSamplerState`; `MipBias` is added to sampler `MipLODBias`.
- **D3D10 frame cap (`2a02a7f`):** `framecap.asi` hooks `IDXGIFactory::CreateSwapChain` and swap-chain `Present` on D3D10 and runs the same front-edge frame limiter/telemetry; verified 72 FPS target at 4K under DXVK+ReShade. The DXGI hook is installed only when the D3D10 renderer is selected (`d3f2ef1`), so D3D9 runs load no D3D10/DXGI hooks.
- **F10 panel D3D10 backend (`cbbaa5f`):** `hudgui.asi` gained a D3D10 ImGui renderer with embedded precompiled SM4 shaders (`hudgui_d3d10_shaders.inc`, built from `hudgui_d3d10.hlsl`; no runtime compilation), dynamic font/texture updates, scissor rects and full device-state save/restore. `display.asi` calls the exported `EEHudGuiRender10` from its D3D10 Present detour after the HUD overlay composite and before the real Present. The D3D10 path renders the same panel/cursor/stats and edits the same inis live.
- **D3D10 visual shader stack (`f3b12b9`, `029d233`, `d3f2ef1`):** `CreateVertexShader`/`CreateGeometryShader`/`CreatePixelShader` vtable hooks replace cooked SM4 shaders from `EnslavedEnhanced\shaderinject10\ps\<hash>.bin` and expose live Visuals-tab values through a shared `EEParams` constant buffer on pixel `b3` (bound by the `PSSetShader`/draw hooks; the engine's own `b0`/`b2` layouts are unchanged). Shipped SM4 replacements: NTUberPostProcessBlend variants with GT7/Uchimura tonemap, saturation, unsharp and IGN dither (8-bit 1/255 or 10-bit 1/1023 scale) plus a family fallback for unseen DOF/lens-ghost permutations; DOFAndBloomGather with threshold/knee/Karis weighting/strength; ShadowProjection and ModShadowProjection with 32-tap rotated PCF, receiver-side slope bias and full-precision depth; 15-tap HQ motion blur with depth guard, shutter, per-pixel jitter, max UV clamp and force-static. Unreplaced post/bloom/shadow/motion variants are logged as warnings.
- **D3D10 parity follow-ups (2026-12-20):** live `MipBias` edits now rebuild and rebind existing D3D10 samplers without a restart (tracked sampler descriptors + `PSSetSamplers`/`VSSetSamplers`/`GSSetSamplers` hooks); the D3D9 3x3 shadow-mask denoise is ported as a precompiled SM4 full-screen pass inserted after the world shadow-mask draw (preserving the engine write mask); all 12 non-branching SM4 shadow-projection permutations in the cooked global cache (world + modulative directional/point/spot, ManualPCF 1/4 chunks and HardwarePCF 1 chunk) are mapped with RDEF-compatible procedural 32-tap PCF blobs; `MotionDebug` is wired in the D3D10 motion-blur blob (depth debug view); D3D10 fullscreen validates modes through the DXGI output list (borderless/desktop fallback), gates `SetFullscreenState`, and `ResizeBuffers` honours `KeepResolutionOnReset` and reapplies the 10-bit windowed format. Optional branching-PCF shadow permutations remain stock and log an `unreplaced ... variant` warning if enabled.
- **Main-menu face sliders + face up/down (2026-12-20, F-259):** the F10 HUD tab has a "Main menu face" section again with **Face aspect** (`MenuAspectPerMille`), **Face zoom (hFOV)** (`MenuHFov`) and a new **Face up / down** slider (`MenuFaceY`, -100..100, positive moves the face up, negative down). All three call live `hudscale.asi` exports, so the main menu updates immediately and the values persist in `hudscale.ini`. The new control adds `g_menuFaceY * 0.005` to the capture projection shear (`FMatrix[2][1]` at `self+0xf4`). **Live update fix (F-260):** the cached 1024x1024 menu-reflection capture object is remembered and its projection rebuilt on slider changes, so all three sliders update the reflection immediately without restarting. **Reflection frame control (F-261):** the new **Frame up / down** slider (`MenuFrameY`, -100..100) moves the reflection frame (`m_frontendReflection` quad) itself live: `display.asi` shifts the quad's VS LocalToWorld Z by `MenuFrameY * 8.0` world units for that draw only (shadowed cb0 -> owned cb0, restored after), so the top edge moves up to reveal forehead/hair while the reflection-vector face stays anchored; `hudscale` persists/forwards the value and `hudgui` shows the slider on F10 -> HUD -> Main menu face. **Owner-tuned face locked in (F-262):** the tuned numbers `MenuAspectPerMille=750`, `MenuHFov=45`, `MenuFaceY=0`, `MenuFrameY=-7` are now hardcoded defaults in `hudscale.cpp`/`display.asi`, and the F10 "Main menu face" sliders were removed from the panel (backend exports/ini keys remain for hand-editing).
- **D3D10 shadow-mask denoise fix + 4-tap blur (2026-12-20, F-257/F-258):** the 3x3 shadow-mask Gaussian is now 4 bilinear taps at +/-0.5 texel (same `[1 2 1]/4 x [1 2 1]/4` kernel; embedded SM4 PS 1,668 -> 1,164 bytes) and its pixel shader now declares the unused `SV_Position` input so `TEXCOORD0` maps to `v1` like the overlay full-screen VS. Without that input, DXVK fed UV (0,0) to the blur and it overwrote the 3840x2160 shadow mask with one corner texel, so shadows disappeared (same too-lit symptom as the F-255 main-menu hair issue); shadows are restored. Dev-only `EE_SM4_NO_SHADOW_BLUR=1` skips the denoise pass for A/B. The F-257 4K A/B numbers (32-tap PCF ~2 FPS, Specular AA ~1.4 FPS, bloom ~0, denoise delta provisional) were taken with the broken UV sampling and the denoise cost is being re-measured with the fixed PS. See F-257/F-258.
- **D3D10 Specular AA material map:** the 0.5.0 baked Specular AA material shaders (289 D3D9 blobs) are now ported to D3D10 SM4 as 887 precompiled DXBC blobs in `EnslavedEnhanced\shaderinject10\ps\` (4,576,940 bytes total). Generated with the same cache-removed full source rebuild (original vs baked `Material.usf`/`MaterialTemplate.usf`, ~8 min per pass) and joined by compile order; every blob keeps its original `$Globals`/`PSOffsetConstants`/resource/input/output layout byte-for-byte, so engine constant binding is unchanged. Replaced at `CreatePixelShader` by original-bytecode FNV-1a hash; nothing compiles at runtime. Reshaded lighting / wrapped skin / foliage backlighting remain unshipped material-shader work on both editions.
- **SM4-native shader upgrades (2026-12-20, F-264+):** applying the `ps_4_0` capabilities the SM3 shaders could not use. **Motion blur (F-264):** both variants (`55D5A193`, `6B854481`) use an SM4 integer pixel hash for tap jitter instead of the float IGN hash and a `[branch]` dynamic early-out for sub-texel velocity (returns the center sample; `tex2Dlod`/`sample_l` inside the branch so the 15 fetches are genuinely skipped on static pixels). Layouts unchanged; verified live with `MotionBlur=True`. **Shadow PCF (F-265):** all 48 shadow-projection blobs now derive the per-pixel rotation from an SM4 integer hash of the shadow-position bits instead of `frac(sin(...))`, and use precomputed rotation constants for the second golden-angle rotation (one `sincos` left). Layouts unchanged; verified live on the main menu. **Hardware comparison-sampler PCF (F-266):** all 48 shadow-projection blobs now declare `Texture2D ShadowDepthTexture` + `SamplerComparisonState ShadowDepthSampler : register(s1)` and run 8 golden-spiral taps x 2 rotations of `SampleCmpLevelZero` (16 `sample_c_lz` fetches, each a hardware-bilinear 2x2 comparison = 32 texel comparisons) instead of 32 manual fetches + compares (`BA08E0D2` 5,224 B / 122 instructions, was 8,800 B / 239). `display.asi` registers the shadow replacement PSs, creates a comparison sampler (`COMPARISON_MIN_MAG_LINEAR_MIP_POINT`, clamp, `COMPARISON_LESS`) per device and injects it at s1 while a shadow PS is bound (restoring the engine sampler otherwise); only the s1 RDEF sampler entry differs (`sampler_c`). Verified live on the main menu/gameplay with matching shadows. **Uber post / bloom (F-267):** all 7 uber-post blobs use an SM4 integer-hash IGN dither and uniform `[branch]` guards around the tonemap work (disabled/strength 0 skip it; sharpen already branched); the bloom-gather's per-sample bloom/Karis ALU sits behind a uniform bloom-strength branch so Bloom=off skips it. The 4 NTU family blobs stay (different RDEFs per permutation; mirrored with the rebuild); the gather has no chunk-weight table to move to a cbuffer. Verified live; layouts unchanged. **Specular AA live parameters (F-268):** the 893-blob material map (re-baked from the engine's own material compile; 870 blobs with live `EEParams` b4 + 23 `SV_IsFrontFace`-class diffs; 0 layout mismatches) now reads `EE_SpecAAParams.x/.y` from `EEParams` at **bank 4** (not b3: `Material.usf` is shared with `VelocityShader`/`BasePassPixelShader`/`ModShadowMeshAttenuationPS`, which include `GpuSkinVertexFactory.usf` with `VSBoneConstants : register(b3)` — bank-3 collision fails with X4578 during the engine bake). `display.asi` binds EEParams at PS slot 4 for material blobs (slot 3 for post/shadow) and exposes hidden `visuals.ini` keys `SpecularAAStrength` (0.5) / `SpecularAAVariance` (64.0), defaults matching the previous baked constants. `shaderinject10\ps` now holds 956 blobs.
- **D3D10 cutscene shadow harshness fixed (2026-12-21, F-269):** owner screenshots of the Chapter 2 Pigpot cutscene close-ups showed harsh sawtooth/comb shadow edges on Pigpot's torso and face. The D3D10 procedural PCF used a 2.0-texel default radius while the owner-tuned D3D9 pipeline rotates a 10-texel (`ShadowFilterRadius=10`, F-195) footprint; F-266's 16 comparison taps at radius 2 render the same harsh edge as the pre-F-266 32 manual taps at radius 2, so the comparison sampler was not the cause. All 48 shadow-projection blobs now use 16 golden-spiral iterations x 2 rotations = 32 `SampleCmpLevelZero` taps over a 10-texel disk (each tap a hardware-bilinear 2x2 comparison; `BA08E0D2` 5,224 -> 7,592 B, `5C31AD5C` 6,240 -> 8,608 B, branching blobs 8,052-9,280 B; cbuffer/resource/IO layouts unchanged, validation 63/63). A hidden live `visuals.ini` key `ShadowRadius` (default 10.0 shadow-map texels, 0 = shader default 10, clamped 0..20) is passed in `EEParams[5].w` (`ShadowRadius=2.0` live re-created the harsh edge in the A/B) so shadow softness can be tuned without rebuilding. 4K cutscene A/B sweep r2/r5/r8/r10/r12: r10 is smooth and matches the D3D9 10-texel look (angle-averaged 10-90% penumbra 2.82 -> 13.44 texels; edge noise std 0.028 at 32 comparison taps vs 0.035 for D3D9 32-point at r10); final 4K menu and cutscene runs clean, owner configs/caches restored.
- **Opt-in PCSS shadows (2026-12-21, F-271):** added a Percentage-Closer Soft Shadows path to all 48 D3D10 shadow-projection blobs, off by default and live-tunable through hidden `visuals.ini` keys so the owner-tuned F-269 look is unchanged unless enabled. When `ShadowPCSS=1`, `ManualPCF` runs a 16-tap blocker search with raw depth `Texture2D.Load` on the existing shadow SRV (no extra sampler or RDEF resource slot; wrapped in `[branch]` so the default-off DXBC skips the 16 `ld` fetches via `if_nz ... else ... endif`), averages blockers below `receiverZ - 0.0005`, returns lit when none are found, and sets the 32-tap `SampleCmpLevelZero` PCF radius from `clamp(scale * (receiverZ - avgBlocker), minRadius, maxRadius)` for contact-hardening penumbrae. Tuned defaults: `ShadowPCSSScale=1600`, `ShadowPCSSMinRadius=6`, `ShadowPCSSMaxRadius=18`, `ShadowPCSSSearchRadius=18` (hidden read-only keys; `ShadowPCSS=0` default). `EEParams` grows to 9 float4s for shadow blobs (buffer 128 -> 144 bytes); all 48 shadow blobs rebuilt (`BA08E0D2` 7,592 -> 13,892 B, `5C31AD5C` 8,608 -> 14,908 B, branching 14,408-15,608 B; 16 `ld` + 32 `sample_c_lz` when enabled; layouts 63/63 OK). Explored and rejected: 8 blocker taps (noisy), non-rotated blocker search (jagged edges), max radius 28-32 (sparse-tap stipple with 32 PCF taps). Verified with 4K cutscene A/B and menu smokes (default-off and PCSS-on, 0 warnings/errors; owner configs restored).
- **PCSS default on + F10 Visuals controls (2026-12-22, F-272):** PCSS is now enabled by default (hidden keys default `ShadowPCSS=1`, `ShadowPCSSScale=1600`, `ShadowPCSSMinRadius=6`, `ShadowPCSSMaxRadius=18`, `ShadowPCSSSearchRadius=18`; the first-run `visuals.ini` template writes them) and can be tuned in-game from the F10 Visuals tab under a new **Shadows (PCSS)** section: an "Enable PCSS soft shadows" checkbox and live sliders for PCSS scale, min radius, max radius and search radius, plus Reset-category support. Edits write `visuals.ini` and `display.asi` applies them within ~250 ms; disabling (checkbox off / `ShadowPCSS=0`) restores the fixed 10-texel F-269 PCF, and the blocker-search branch is skipped when off. No shader blobs changed (F-271 blobs unchanged). Verified: default-on 4K cutscene with baseline 434 B `visuals.ini` (no key) logs `pcss=1 ...` with 0 warnings/errors; F10 toggle wrote `ShadowPCSS=0`/`1` and the min-radius slider wrote `ShadowPCSSMinRadius=9.000` live; owner `visuals.ini` restored byte-identical.
- **D3D10 host robustness pass (2026-12-21, F-270):** review-driven hardening of the D3D10 host code (no shader blobs or RDEF layouts changed). `CreateVertexShader`/`CreateGeometryShader`/`CreatePixelShader` detours now fall back to the engine's original bytecode if a replacement fails to create, logs a deduped warning once per (kind, hash) and skip the misleading "unreplaced variant" warning after a rejection (the stock fallback is not registered in the EEParams/shadow-comparison registries). New hidden read-only `visuals.ini` key `ShadowDenoise` (default 1, 0 skips the shadow-mask 3x3 denoise pass for A/B). `RunD3D10ShadowBlur` latches a failed state creation once per device and skips the pass with a warning if the bound target format lacks shader-sample/render-target support. `D3D10GetOutputModes` prefers the primary-monitor output and requests `DXGI_ENUM_MODES_SCALING` (2) modes (review fixed the incoming `modeFlags = 1`, which is `DXGI_ENUM_MODES_INTERLACED`, to the named scaling constant). Sampler handling: `psEngineSamplers[]` now holds references (`SetD3D10EngineSampler`) so restoring the shadow comparison sampler at s1 cannot rebind a released engine sampler; tracked-sampler lookups use a 4096-slot pointer hash instead of a per-bind linear scan; `RebindD3D10SamplerStage` releases the `Get*Samplers` references (previously leaked on each live MipBias rebuild). Verified: `ShadowDenoise=0` 4K cutscene run (pass skipped, 0 warnings/errors), 4K fullscreen smoke (`Fullscreen=1 Borderless=0`, swap chain fullscreen 3840x2160, no fallback warning), restored borderless menu smoke (sampler + denoise active, 0 warnings/errors); owner configs/caches restored.

- **D3D10 SM4 variant coverage complete (2026-12-20, F-263):** every post/bloom/shadow/motion hash in the cooked `GlobalShaderCache-PC-D3D-SM4.bin` now has a precompiled EE replacement (63 post/shadow/motion blobs + 887 Specular AA material blobs = 950 in `shaderinject10\ps`). Added all 36 branching-PCF shadow-projection permutations (`bEnableBranchingPCFShadows=True`; procedural 32-tap rotated PCF identical to the non-branching blobs, RDEF layouts preserved incl. the `RandomAngleTexture` slot), the 5 missing bloom-gather permutations (16/4 samples x DOFOnly/BloomOnly/DOFAndBloom), the swapped-binding motion-blur variant `6B854481` (`MainPixelShaderDynamicVelocitiesOnly`: t0 VelocityBuffer / t1 SceneColorTexture, no cb2; 15-tap dynamic-velocity EE blur with strength/shutter/jitter/maxBlur/MotionDebug) and explicit blobs for all 7 uber-post permutations (the 4th NTU `2DC720C1` plus the 3 legacy `UberPostProcessBlendPixelShader` variants `2456F5EC`/`132865AA`/`52B3CDEE` with the same EE tonemap/sharpen/dither). The uber-post family fallback is now guarded (`BlurredImage` required, `BlurredImageSeperateBloom` rejected) so legacy Blend layouts can never be misrouted to an NTUberPost blob. All 63 blobs validated against the cooked originals (RDEF cbuffer/resource/input/output match; only `EEParams` b3 added); live 4K runs verified default menu/gameplay, `bEnableBranchingPCFShadows=True` (creates/replaces `98E900DB` world + `C6FC0E73` point, same look) and `MotionBlur=True` (`55D5A193`); owner configs restored byte-identical.

### Changed

- Backported all main DX9 work through **0.5.0** (`7dc09e1`): GT7 tonemap/bloom/motion-blur replacement/PCF shadows/reshaded lighting/SSAA, 16:10 and Steam Deck support, the redesigned F10 panel with gamepad control, front-edge frame limiter, every-frame 1024x1024 water reflections, 10-bit SDR output, foliage uncull, Massive-LOD high-detail buildings, Model LOD bias slider, 800p fixes, debug console, frame-rate unlock seeding and the native **D3D10 HUD fix** (`AllowD3D10` left to the player, `D3D10HudFix=1`).
- Kept the DXVK-only paths on top of main: offscreen world **MSAA** (2x/4x/8x via D3D9 render-target substitution, DXVK Vulkan interop colour/depth resolve and the Visuals-tab MSAA setting; F-206/F-218 - experimental, not shippable as the general AA path, SSAA remains the chosen path), `Display MSAA` swap-chain knob, and the DXVK windowed presentation fix (`SWAPEFFECT_COPY -> DISCARD`; F-207).
- Removed the diagnostic `Clear` hook from `display.asi` (investigation-only logging).
- **v0.5.1 main features and hardening ported to the DXVK edition (2026-12-24):** brought over
  the F-273..F-285 line: panel UI localization in 11 languages (including the DXVK-only MSAA/
  PCSS Visuals strings), Panel-tab Check for updates, 16:9/16:10/21:9 command-icon height
  formulas with the 4K default/editable icons, recorded 4K HUD reference defaults, the
  reorganised commented default INI templates (the visuals.ini template includes the DXVK keys),
  version 0.5.1, and the plain-text README-only release policy for main packaging.

### Kept/Removed from the DXVK line

- Shadow tuning stays locked at `ShadowFilterRadius=10`, `ShadowDepthBias=0.1`, `ShadowFilterQualityBias=8`, `MaxShadowResolution=2048`, `ShadowTexelsPerPixel=2.0` (F-195, owner-approved).
- The upscaler / DLAA / TAA track, contact shadows, in-mod AO and in-mod CMAA remain removed; ReShade CMAA2/MXAO are the AA/AO paths. DXVK interop types live in `src/core/dxvk_interop.h`.
- Known DXVK-line parked items: `TEXTUREGROUP_World/WorldNormalMap LODBias=0` crashes the build; keep the stock values.
## [0.5.1] - 2026-12-24

### Added

- **Panel localization (i18n) - 11 languages: English, Español, Français, Deutsch, Italiano,
  Português (Brasil), Čeština, Magyar, Bahasa Indonesia, Polski, Русский.** The F10 panel UI
  ships with eleven languages. English source strings are the lookup keys with per-language
  tables (`src/features/release/hudgui/hudgui_i18n.inl`); a missing or empty entry falls back to
  English. The Panel tab gains **Language > Panel language** with "Automatic (Windows display
  language)" or an explicit choice; the selection is saved immediately as
  `[Panel] Language=auto|en|es|fr|de|it|pt-BR|cs|hu|id|pl|ru` in `hudgui.ini`. All panel tabs,
  hints, toolbar, sidebar, statistics box and status messages are translated. The feature is
  **panel-only**: the game's own text, menus and subtitles are not changed. The embedded vector
  font is merged with the Windows UI font for accented/Cyrillic glyphs, and the toolbar Close
  button auto-sizes so longer translated labels (for example German "Schließen") are not
  clipped.
- **Check for updates (Panel tab).** A new **Updates** section shows the installed version and a
  **Check for updates** button. It queries the latest GitHub release
  (`FrankenSama/EnslavedEnhanced/releases/latest`) on a short-lived worker thread with WinHTTP so
  the render loop never blocks, then reports "No newer release found (latest on GitHub: ...)" or
  "Update available: ... (you have v...)" with an **Open release page** button; network, HTTP and
  parse failures show a localized error. Nothing is requested unless the button is pressed; each
  result is written to `EnslavedEnhanced.log`.
- Version bumped to **0.5.1** (`src/loader/version.h`; loader log and panel show 0.5.1).

- **Recorded 4K HUD reference values (F-276/F-281).** The owner's tuned 4K `hudscale.ini` values
  are kept as the HUD reference baseline (HUD 92%, bars 68/-3/-7, status 81, ring 70 at -12/-19,
  icons 300, orb text 50/39, subtitles 130, UI 100, menu 750/45; snapshot in
  `research/artifacts/hudscale-locks-20261223/hudscale_16x9_4k.ini`). They are the visual
  reference for the command-icon height formulas and the defaults written to a fresh `hudscale.ini`;
  every resolution, including 3840x2160, stays editable in the F10 HUD tab and `hudscale.ini`.
  (An earlier F-276 iteration locked the 4K HUD tab read-only; removed in F-281 because locking
  4K is an accessibility regression.)

### Changed

- **16:9 locator ring / command icon consistency (F-277).** `hudscale.asi` now scales the
  command-icon percentage by `canvasH / 2160` on 16:9 canvases (`canvasW * 9 == canvasH * 16`),
  so the recorded 4K value `OverlayIconScale=300` becomes 200 at 1440p, 150 at 1080p and 100 at
  720p. Command icons arrive as a fixed ~153.5 px engine tile, so before this they were 64% of
  screen height at 720p vs 21% at 4K; now all four 16:9 resolutions keep the same 21.32% ratio.
  The locator ring already scaled with canvas height and used normalized placement; the live
  `OverlayScale` was aligned to the recorded 16:9 4K value 70. Verified full-zoom at
  720p/1080p/1440p/4K: ring 87.4% of height and same normalized position, icons 21.3% of height,
  0 errors.
- **16:10 locator ring / command icon consistency (F-278).** The same `canvasH / 2160` height
  formula now also applies to exact 16:10 canvases (`canvasW * 10 == canvasH * 16`), so the
  recorded 4K `OverlayIconScale=300` becomes 111% at 800p, 167% at 1200p, 222% at 1600p and 333%
  at 2400p, keeping the same 21.32% icon-to-height ratio as 16:9 at every 16:10 resolution. The
  locator ring was already height-proportional and normalized on 16:10 at `OverlayScale=70`, so
  no ring change was needed. The old 800p 138% special case (F-235) is superseded: AutoResolution,
  the F10 Display 800p (16:10) preset, Reset HUD to established defaults and the localized hint
  now use the shared 16:9/16:10 value 300 (the 21:9 per-resolution table follows in F-279 below). Verified
  full-zoom at 800p/1200p/1600p: command icons 9.6% of height (same as 16:9 9.5-9.7%), ring
  visible band 64.4-65.1% of height and same normalized position, 0 errors; 16:9 1080p regression
  check unchanged.
- **21:9 locator ring / command icon consistency (F-279).** The height formula now also covers
  21:9 ultrawide canvases (aspect >= 2.1), anchored on the recorded 3840x1600 reference:
  effective icon scale = configured `OverlayIconScale` x `canvasH / 1600`, so the stored 300
  becomes 135% at 1680x720, 202.5% at 2560x1080, 270% at 3440x1440 and 300% at 3840x1600,
  keeping the 3840x1600 icon-to-height ratio (28.78% tile, ~12.8% visible circle) identical at
  every 21:9 resolution. The old F-168 measured per-resolution table (136/215/290/300) is
  superseded: AutoResolution and the F10 Display 21:9 preset buttons now write 300 for every
  preset, and the locator ring was already height-proportional and normalized at
  `OverlayScale=70`. Verified full-zoom at 1680x720/2560x1080/3440x1440 windowed and 3840x1600 on
  the native 3840x1600 desktop mode: icons 12.78/12.96/12.93/12.82% of height, ring visible band
  63.9-65.2% of height and same normalized placement as 16:9/16:10, 0 errors; 16:9 1080p
  regression unchanged (9.61%H, 150% effective). 21:9 initially kept its own 3840x1600-confirmed
  look; superseded the same day by F-280 below.
- **21:9 locator ring / command icon consistency (F-280, owner-approved default).** Owner asked
  to try matching the smaller 4K 16:9 look on 21:9 and approved it as the new default. The 21:9
  branch uses `canvasH / 2160` like 16:9/16:10 (stored 300 becomes 100% at 1680x720, 150% at
  2560x1080, 200% at 3440x1440, 222.2% at 3840x1600), so 21:9 command icons are 21.32% of screen
  height (visible circle 9.49-9.61%H) and visually match 16:9/16:10. Verified full-zoom at all
  four 21:9 sizes including native 3840x1600: icons 9.61/9.58/9.56/9.49%H, ring unchanged (visible
  band 63.6-65.3%H, same normalized placement), 0 errors; 16:9 1080p regression unchanged. The
  F-279 3840x1600 reference (`canvasH / 1600`) remains documented as the historical alternative.
- **4K command-icon default 300%, fully editable (F-283).** 300% remains the default
  command-icon size at 4K and on every preset (`hudscale.ini` template, fallback defaults, F10
  Display presets and Reset HUD defaults all use 300), and the F10 `Command icon %` slider stays
  enabled at 4K so custom values are honoured: at 3840x2160 the height formula (`canvasH / 2160`)
  leaves the stored value unchanged, so stored 200% renders at 200% (visible wrench icon 136.7 px
  / 6.33%H) and stored 300% renders at 300% (205.1 px / 9.49%H). (An interim F-282 iteration
  pinned 4K icons to 300% and disabled the slider; removed after owner clarified 300% should be
  the default, not a lock.) Verified at 4K with F10 slider edit 200% -> 159% written live and
  reloaded (`command icons 159%`), 0 errors.
- **Shipped INI templates reorganised and commented (F-284).** The default `.ini` files written on
  a fresh install were reviewed for layout and one-sentence comments: `EnslavedEnhanced.ini`,
  `display.ini`, `framecap.ini`, `hudgui.ini` and `hudscale.ini` are grouped logically with every
  setting commented (existing comments kept where already accurate; new comments for
  `CommandOffsetX/Y`, `OrbTextDX/Y` and `Width`/`Height`; hudscale's `OverlayIconScale` comment
  updated for the 0-300 4K reference), and `introskip.ini` stays as-is. `visuals.ini` now gets a
  full commented first-run template (21 settings in six groups) instead of uncommented key
  writes; it also includes the hidden `ShadowBias`/`ShadowSlopeBias` keys at their existing 0.0
  defaults. No default values changed.
- **Release packaging: single plain-text README (F-285).** From 0.5.1 onward the release folder and
  zip ship documentation as a single Notepad-friendly plain-text `README.txt`
  (`docs/RELEASE_README.txt`, ASCII with CRLF line endings, no Markdown). `INSTALL.txt`,
  `LICENSE.txt`, `THIRD-PARTY-NOTICES.txt` and `VERSION.txt` are no longer included;
  `tools\build\package.ps1` enforces their absence and the payload is only `dinput8.dll`, the five
  plugins, the shader blobs, `uninstall.bat` and `README.txt`. Install/uninstall instructions now
  live in the README. Release package: `release\EnslavedEnhanced-0.5.1.zip` 1,197,826 B
  `097908C2F6AF771EB7DC742E3712028CC1C8958F054198CCBDC844799F95679E`.
- **Resolution / aspect-ratio hardening pass.** Checked title/menu text, the full gameplay HUD
  (health/shield bars and glyphs, Trip's Status/locator ring, orb counter and HUD text),
  subtitles and the F10 panel across the 16:9 (720p, 1080p, 1440p, 4K), 16:10 (800p, 1200p,
  1600p; the 2400p preset stays for 2400p monitors) and 21:9 (720p, 1080p, 1440p, 1600p - the
  3840x1600 preset verified on a native 3840x1600 desktop mode) presets. Height-based UI/HUD
  scaling, frontend centering and subtitle centering held at every tested size/aspect; no
  scaling-formula or shader regression was found. Evidence: `docs/4K_VERIFICATION.md` and
  `research/artifacts/v051-hardening-20261222/`.
- Build script passes `/utf-8` to MSVC so the UTF-8 translation table compiles cleanly.

### Fixed

- **4K HUD customisation unlocked (F-281).** Removed the F-276 3840x2160 locked-profile override
  and the read-only HUD tab at 4K: `hudscale.asi` no longer applies a hard-coded profile on top
  of `hudscale.ini`, `hudgui.asi` enables the HUD tab at every resolution, and
  `hud_profiles.h` is removed. All resolutions including 4K are editable again (300% is the
  default command-icon size at 4K, and the slider remains editable there); the recorded 4K
  values remain the reference defaults/formula baseline. Verified at 3840x2160 with a modified
  `hudscale.ini` (HUD 80%, glyph 50%, ring 99%, icon 200%): custom values shown and editable in
  F10, a slider edit 80 -> 154 written live (`settings reloaded ... HUD 154%, icons 50%,
  ring 99%, command icons 200%`), custom icon 200% rendering 136.6 px visible (2/3 of the 300%
  reference), 0 errors; 1080p regression unchanged (150% effective).
- **Toolbar Close button clipping in longer translations.** The fixed-width Close button now
  widens to fit the translated label plus padding (fixes the clipped "Schließen" in German).
- **Language dropdown popup height.** Combo popups now size to their item count, so the
  12-entry panel language list (Automatic + 11 languages) is visible at once without scrolling.
## [0.5.0] - 2026-12-19

### Added

- **Model LOD bias slider (F-245).** The F10 **Visuals** page gains **Models > Model LOD bias**
  (`-3` highest detail .. `0` stock .. `+3` lowest, live), saved as `ModelLodBias` in
  `EnslavedEnhanced\plugins\visuals.ini` (default 0; Reset category resets it). `display.asi`
  hooks the static-mesh LOD setup routine (`FPrimitiveSceneInfo` vtable slot 2, RVA `0x685B40`)
  to scale static-mesh LOD distance ranges by `2^-bias` for new/streamed proxies, and scales the
  squared distance thresholds on live proxies immediately when the slider changes. The same
  slider adds its bias to `FSystemSettings::SkeletalMeshLODBias` for skeletal/character LODs.
  Only models authored with multiple LODs change; most Enslaved static meshes are single-LOD,
  and Massive-LOD buildings remain governed by `MassiveLodHighDetail`.
- **Massive-LOD buildings always high-detail (F-244).** The static-mesh proxy constructor hook
  now detects every Massive-LOD parent generically by `MassiveLODDistance > 0` (children are
  linked through `ReplacementPrimitive`) and raises the switch distance to `FLT_MAX` before the
  renderer builds its visibility cache. The low-detail placeholder parent is never drawn while
  its high-detail child set exists, so buildings keep their full-detail pieces at every distance
  across all chapters, streamed `*_LOD` sublevels and DLC; ordinary LOD-named meshes with
  `MassiveLODDistance=0` are untouched. Enabled by default for existing configs; ini-only
  off-switch `MassiveLodHighDetail=0` under `[Display]` in `EnslavedEnhanced\plugins\display.ini`
  (restart required, no F10 panel entry). The Chapter 3 view draws up to 544 child components
  instead of 9 placeholders, measured about 4-6% lower FPS at 4K in that view; the toggle is
  intended for lower-end machines.
- **Every-frame water reflections at 1024x1024 (F-240, F-241).** `display.asi` hooks the game's
  `SceneCaptureReflectComponent` probe factory, raises the water reflection capture's `FrameRate`
  before its render probe is built (so the target updates every frame instead of landing on
  every 4th frame, ~30 Hz at 120 FPS, under the stock cached 40 Hz interval), and rebuilds the
  reflection target at 1024x1024 instead of the stock 256x256. Both are enabled by default,
  including for existing `display.ini` files without the new keys. Ini-only switches under
  `[Display]` in `EnslavedEnhanced\plugins\display.ini` (restart required, no F10 panel entries):
  `WaterReflectionUnlock=0` restores the stock cadence and
  `WaterReflectionResolution=256|512|1024|2048` picks the square target size (default 1024; 256
  is stock, invalid values fall back to 1024).
- **10-bit SDR output by default (F-242).** In windowed/borderless mode `display.asi` requests a
  `D3DFMT_A2R10G10B10` (10 bits per channel) backbuffer with a 10-bit-dither variant of the GT7
  post shaders (`1/1023` IGN dither, shipped in `EnslavedEnhanced\shaderinject\10bit\`). Verified
  active in the log at 3840x2160 @144 Hz; the format falls back to 8-bit with the original
  shaders if the driver refuses it. Ini-only off-switch: `TenBitOutput=0` under `[Display]` in
  `EnslavedEnhanced\plugins\display.ini`, then restart (no F10 panel entry). Exclusive fullscreen
  keeps the 8-bit backbuffer for now. Note: Steam overlay F12 screenshots fail on the 10-bit
  backbuffer (`unknown texture format`); set `TenBitOutput=0` and restart if you need Steam
  screenshots.
- **Engine console unlocked by `DebugMenu=1`** (loader change, F-239).
- **800p fixes** (F-237 Difficulty Select label, F-238 tutorial prompt LB glyph).

### Fixed

- **Level Up wheel label centring.** The selected category label inside the Level Up / Trip Shop
  wheel (`SHIELD`, `ATTACK`, ...) is raw 1.3 text that the scene centres using its unscaled
  advance width. `hudscale.asi` scaled the glyphs by the canvas factor `k` from the top-left
  origin without moving the layout box, so at 4K the label drifted right (and slightly down)
  inside the circle. Centred raw labels are now re-anchored around the screen centre with the
  same `k`-scaled offset and half-height lift used for other centred frontend lines; left-aligned
  0.7 node labels are unchanged.
- **D3D10 hologram UI follow-up (issue #1, F-252).** The native D3D10 HUD fix now also redirects
  the depth-tested 3D/hologram UI passes into the LDR overlay, so the Locator/command ring, the
  Trip Shop / Level Up wheel and the menu holo overlays no longer go through the HDR tonemap.
  `display.asi` tracks the engine's render target and depth/blend state (`OMSetDepthStencilState`
  is hooked in addition to `OMSetRenderTargets`/`OMSetBlendState`) and keeps the engine's scene
  depth-stencil view bound so water/oil layers and holo geometry stay correctly occluded.
  The mixed gameplay UI pass also draws the engine's 96-index smoke mesh under the same
  alpha-over state; `DrawIndexed`/`Draw` hooks keep that scene smoke draw in the HDR target in
  both Chapter 5 and Chapter 3, while the holo UI pair still redirects. The overlays are split
  into a 1x LDR overlay for the depthless HUD/canvas pass (no MSAA or resolve) and a sample-matched
  depth-tested holo overlay (8x only while the engine target is 8x). A new
  `[Display] D3D10MaxMsaa` setting (default `1` = no MSAA; `2`/`4`/`8` = cap; `0` = engine stock)
  caps the native D3D10 renderer's MSAA by reporting no quality levels above the cap, removing
  the stock 4K 8x MSAA bandwidth cost; at the default cap the scene, DSV and both overlays are
  1x. Still controlled by the existing `[Display] D3D10HudFix` switch (default 1) and armed only
  for D3D10 runs.
- **Overbright HUD with `AllowD3D10=True` fixed on the native D3D10 renderer (GitHub issue #1,
  F-251).** The engine's D3D10 renderer draws the HUD/canvas pass into the FP16 HDR scene target
  (no depth bound) before the HDR-to-LDR copy, so tonemap clips health/shield bars and menus to
  white. `display.asi` now hooks the D3D10 device (only when D3D10 is selected via
  `AllowD3D10=True` or `-d3d10`), redirects that HDR no-depth canvas pass to an LDR
  `R8G8B8A8_UNORM` overlay target with coverage-correct blend states, and composites the overlay
  over the final backbuffer at swap-chain `Present` with a precompiled SM4 full-screen shader,
  saving and restoring the engine's D3D10 state. HUD bars, pause and Options menus keep their
  normal D3D9 colours. `AllowD3D10` is left to the player (no longer forced to `False`); the
  D3D9 path never loads D3D10/DXGI or installs these hooks. Default-on ini off-switch:
  `[Display] D3D10HudFix=0` in `display.ini` restores the stock D3D10 HUD path.
- **Foliage distance pop fixed (F-243).** Foliage-family `StaticMeshComponent` meshes
  (`s_gen_foliage*`, `s_largeFoliageCover`, `ch11_thickVines*`, tree/vine sheets, ...) no longer
  disappear with distance. `display.asi` hooks the static-mesh scene-proxy constructor before the
  engine copies the cooked draw distance into the proxy and renderer visibility caches and zeros
  it for foliage-family mesh names, covering every chapter and streamed level. Enabled by default
  for existing configs; ini-only off-switch `FoliageUncull=0` under `[Display]` in
  `EnslavedEnhanced\plugins\display.ini` (restart required, no F10 panel entry).

## [0.4.0] - 2026-12-15

### Added

- **Visual stack (native Direct3D 9 shaders, precompiled `ps_3_0` blobs in `EnslavedEnhanced\shaderinject`):**
  - GT7 tonemapper with strength/saturation controls and 1-LSB output dither.
  - 16-sample soft-knee/Karis bloom.
  - 15-tap high-quality motion-blur replacement with depth guard and jitter, driven by the
    game's own DISPLAY OPTIONS > MOTION BLUR switch (ON = replacement, OFF = none). The switch is
    mirrored into the user `MonkeyEngine.ini` even when read-only, and aligned to the in-game OFF
    default on first launch (F-226/F-228/F-229).
  - 32-tap rotated PCF shadow projection and 3x3 shadow-mask denoise.
  - Reshaded material lighting and specular anti-aliasing via hash-keyed shader replacements.
  - Supersampling (SSAA, 100-400% pixels) rendered above the window and downsampled on Present.
  - Texture LOD bias slider in the F10 Visuals page (-3.00 to 1.00, default 0.00 = game default).
- **16:10 aspect ratio support (Steam Deck):** Display presets for 1280x800 (800p), 1920x1200,
  2560x1600 and 3840x2400; AutoResolution detects 16:10 desktop modes and picks the nearest
  preset; 16:10 keeps the authored horizontal FOV with extra vertical view (F-230).
- **F10 panel redesign:** dark-blue sidebar panel with HUD / Display / Visuals / Panel pages,
  custom title bar and close box, opacity slider, top-right stats box (FPS/frametime, 32-bit
  address space, largest free block, free VRAM; optional while panel is closed), Esc close, and
  automatic size scaling with render height so the overall panel keeps the same size at every
  resolution and SSAA scale (F-227).
- **Front-edge active-wait frame limiter:** sleep-then-spin QPC grid placed immediately before
  the real Present, with front-edge/back-edge/late/overshoot/work telemetry (F-229).
- **Level Up screen scaling and wrapping** at non-1440p resolutions; orb counter centring in the
  menu chip; generalised to 16:10/21:9 using the width-based UI layout (F-223/F-231).

### Fixed

- **Frametime bumps at high refresh/caps:** eliminated Present-thread stalls from per-poll
  `.ini` profile reads (`display.asi` visuals.ini polling, `framecap.asi` framecap.ini polling),
  removed the once-per-second hudgui mouse log and per-frame VRAM query while the panel is open,
  and turned off leftover HUD diagnostic logging (F-229).
- **Level Up screen on 16:10:** description text wraps to the orange box and the orb counter sits
  in the menu chip at 3840x2400 and other 16:10 sizes.
- **Motion blur / ReadOnly user ini:** the in-game DISPLAY OPTIONS choice now persists across
  launches without making `MonkeyEngine.ini` writable; fixed the ini line-ending writer bug that
  could glue/eat following lines (F-228/F-230).
- **Front-edge limiter edge cases:** no one-interval delay on the first frame after enabling a cap
  or arming the guard; 1 ms timer only started when a cap is actually active.
- **Shared hardening:** loader/hook range checks, delay-IAT chaining, read-only config handling,
  HUD panel flush/cursor fixes.

### Changed

- **F10 Visuals page** now exposes only GT7 tonemap (enable/strength/saturation), Supersampling,
  Bloom and Texture LOD bias. Removed the motion-blur toggle (now native to DISPLAY OPTIONS),
  scene sharpen and shadow-bias sliders, Specular AA/AA notes and the parked photo-mode control.
- **Shadow defaults:** `ShadowBias=0.0`, `ShadowSlopeBias=0.0` (matching the tuned configuration).
- **Texture LOD bias default:** `0.0` (player choice via the Visuals page).
- **Loader defaults:** `DebugMenu=0`, `Diagnostics=0`.
- **Release payload:** now includes `EnslavedEnhanced\shaderinject\*.bin` (296 files),
  `INSTALL.txt`, `LICENSE.txt`, `THIRD-PARTY-NOTICES.txt` and `VERSION.txt`.

## [0.3.0] - 2026-12-04

### Added

- **Frame cap (`framecap.asi`).** A Present-based limiter with an F10 Display tab (lock checkbox and
  target slider; `framecap.ini`: `LockFps`, `MaxFps`).
- **Chapter 13 softlock guard.** The cap arms when `ReleaseClamp1.bik` opens, holds `GuardFps`
  (60 by default) through Pigsy's bomb window, and releases when the next cutscene starts (a
  relative FOV jump plus a camera teleport, so it is aspect-ratio independent), when another movie
  opens, when the camera object changes, or after `TimeoutSeconds`. While armed it overrides the
  manual lock; the lock (or no cap) resumes on release.
- **16x anisotropic filtering.** `display.asi` raises the D3D9 anisotropic ceiling to
  `MaxAnisotropy` (default 16) without overriding the game's per-texture filter choices;
  `MaxAnisotropy=0` turns it off. No hand-edited `MonkeyEngine.ini` is needed.
- **Display presets.** The F10 Display tab has 16:9 (720p/1080p/1440p/4K) and 21:9
  (720p/1080p/1440p/1600p) resolution rows. The 21:9 buttons also set the measured
  `OverlayIconScale` values (136/215/290/300, F-168/F-169). **Save display settings** writes
  `display.ini`; the setting applies on the next launch.
- **Automatic resolution.** `display.ini` gains `AutoResolution=1` (default). On every boot the
  loader reads the primary monitor's current mode, picks the matching 16:9 or 21:9 preset, writes it
  to `display.ini`, and sets the measured command-icon scale (136/215/290/300). The F10 Display tab
  has the matching **Match my monitor on startup** checkbox.
- **Subtitle font choice.** The F10 HUD tab switches between the game's original
  `MonkeyFonts.BasicFont` and the Eurostile30 captions; the choice is saved to the engine config and
  applies on the next launch. Game default is the new default.
- **HUD hide.** The F10 HUD tab hides the gameplay HUD (health/shield bars, ring, orb, prompts,
  reticle); menus, the F10 panel and dialogue/cutscene subtitles stay. It is a draw-time skip and does
  not touch widget state, so checkpoint loads are unaffected.

### Fixed

- **KI-001 / F-162:** the Chapter 13 Fore Chamber progression softlock above 60 FPS. Owner-confirmed
  through the next two checkpoints, uncapped, with no recurrence.

### Changed

- **Guard release test:** the Chapter 13 guard now releases on a relative FOV jump plus a camera
  teleport, so it works at 21:9 and does not mistake a speed/boost FOV change for the cutscene.
  While armed it overrides the manual lock; the lock (or no cap) resumes on release.
- **Resolution remains a next-launch setting.** A live Direct3D reset from the panel crashes this
  engine build inside its own resize path (`0xC0000005` at `0x14BDF3`); the panel therefore offers
  **Save display settings**, not Apply. `AutoResolution` handles the common case at boot.
- **F10 panel cleanup.** The HUD tab no longer shows internal class names. The Display tab now has
  **Window Mode** (including Borderless), a VSync toggle, and the frame-cap lock/slider; the separate
  Frame tab is gone. `KeepResolutionOnReset`, `KeepEngineSize` and `BorderlessFallback` remain
  ini-only. Dividers separate the option groups.
- **Support logs from the panel.** The Panel tab has **Open log folder** and **Copy log path**. The
  patch already writes a synchronous `EnslavedEnhanced.log` and keeps the previous run as
  `EnslavedEnhanced.log.previous.log`; players can attach both.
- **Shadow guidance:** `ShadowDepthBias=0.036` removes character self-shadow acne; the verified crisp
  preset is `MaxShadowResolution=4096`, `ShadowTexelsPerPixel=4.0` and
  `bEnableBranchingPCFShadows=False`. The patch does not edit the game's config. Edge pixelation and
  motion blur are deferred to Phase 2.

## [0.2.0] - 2026-12-03

### Added

- **Ultrawide (21:9) Hor+ field of view.** The game's live FOV is mapped per frame, so gameplay,
  cutscene zooms and the speed effect keep their authored framing while the world widens. New
  `display.ini` keys: `FovMode`, `BaseFov`, `FovStrength`, `FovFixed`, `FovMax`.
- **Speed-effect ceiling.** `FovMax` (default 90 degrees) stops the boost/speed ramp from reaching
  the fisheye region.
- **Command icon sizing.** `OverlayIconScale` now applies to the real icon tiles; default 300% for
  wide screens, adjustable in the F10 panel.

### Fixed

- **Locator ring shape.** The ring is drawn as a circle at non-16:9 aspects instead of a wide
  ellipse; the command icons sit on that circle.
- **Multi-fragment frontend prompts.** Lines such as "Press B to carry her" render on one straight
  baseline with natural spacing at 720p/1080p/1440p/2160p; the inter-fragment step scales with the
  font plus a 12% ink margin, capped so 1440p and 2160p are unchanged.

### Changed

- 16:9 and narrower are unchanged: the FOV map is the identity, so existing users see no difference.
- Bink cutscenes remain pillarboxed at 21:9 (KI-009 closed; FMV quirk, no code needed).

### Known issues

- KI-001/002 high-FPS progression reports are not yet reproduced; the community workarounds remain
  valid.
- The full-screen SHIELD/command menu is a 16:9 composition and stretches at 21:9; accepted as a
  quirk for now.

## [0.1.0] - 2026-12-01

### Added

- `dinput8.dll` loader plus `display`, `hudscale`, `hudgui` and `introskip` plugins.
- Resolution ownership and borderless mode; HUD, UI, frontend and subtitle scaling; locator-ring
  padding; orb-counter alignment; F10 settings panel; startup logo skip.
- Packaged installer, uninstaller, MIT licence and third-party notices.
