# Changelog

All notable changes to Enslaved Enhanced, written for players first: what changed, why it matters, and the technical details worth knowing. Version numbers follow `VERSIONING.md`.

## [1.0.0 - DXVK edition] - 2026-12-31

The **Enhancements** release: Phase 3 is complete. 1.0.0 adds Photo Mode, mouse in menus, rebindable controls, modern controller glyphs, Dynamic HUD, subtitle readability, comfort and audio options, preset profiles and settings backups - all optional or neutral by default, with no save-file handling. Supported game build: `F0C4BEBE`. 1.0.0 is the first release that promises compatibility across updates; no further feature updates are planned, and the 0.8.x line and the legacy DX9 0.5.1 release stay available.

**Repackaged 2026-12-31 with one fix (F-390):** Photo Mode FOV and roll now apply on every install, including when the debug camera resolves a few milliseconds after Photo Mode starts. Same version number and feature set; `0.8.1`, `0.8.0` and the legacy `0.5.1` on `main` are untouched.

### Added

**Photo Mode and menus**
- **Photo Mode** - press **P** or **Select/Back+R3** in live gameplay, or enable it on F10 -> Photo. The whole game world pauses (animations, physics and shaders stop while the free camera keeps full-speed movement), the HUD and the debug camera frame are hidden, and an optional framing grid (rule of thirds or golden ratio) plus short help bars are drawn. Move with WASD/QE, look with the mouse or right stick, hold Shift to move faster, adjust FOV 30-110 with the mouse wheel, `[` `]` or gamepad D-pad, pick 24/35/50/85 mm focal presets with 1-4 (or X + D-pad left/right), step the paused simulation one frame with F or LB, tilt with Z/C or D-pad left/right, snap roll 0/+90/-90 with V or R3 and reset it with X or L3. Enter or A saves a clean 24-bit PNG (no grid or overlay) to `Pictures\Enslaved Enhanced`; P exits and restores the camera, HUD and world exactly. Ignored in menus, cutscenes and while the debug camera is already active. Settings live in `photo.ini` and the F10 Photo page.
- **Photo Mode interface toggle** - press **H** (keyboard) or **Start** (gamepad) to hide and show the Photo Mode info line, status, help bars and framing grid while composing. F10 -> Photo has a matching **Show Photo Mode interface** checkbox, and the choice is stored as `[Photo] ShowInterface=1` in `photo.ini`. Captures never include the interface either way.
- **Mouse in menus** - always on, no toggle needed. The game's own cursor is drawn and scaled in borderless, windowed and fullscreen modes (CursorSize on F10 -> Controls, 50-400%), there is no native-cursor handover bug and clicks line up even when borderless renders below the monitor size. Moving the mouse switches menus to mouse/keyboard control instantly (read from the game's DirectInput mouse stream); the first controller button switches straight back (the hub polls the pad and forces the game to re-poll XInput). Confirmation prompts such as the pause menu's EXIT TO MAIN MENU warning accept **left-click = OK** and **right-click = Back**, and right-click acts as Back in every other menu. Gameplay always keeps the controller untouched. The old `[MenuMouse] Enabled` key is retired and ignored.
- **Free debug camera** - **LB+RB** enters and leaves the game's built-in free camera directly, skipping the locked static-camera second mode; it no longer cycles through it.

**Controls**
- **Rebindable controls** (F10 -> Controls -> Rebind controls) - a scrollable modal lists 19 keyboard/mouse action groups and 15 gamepad buttons, plus a Walk toggle row. Click a binding and press the new key, mouse button or pad button; choosing one already in use swaps the two actions; Esc cancels. The game's own bindings are never modified: in gameplay the hub translates the new key to the action's original key and swallows the replaced one. Menus, Photo Mode and the panel keep their normal keys. Two keyboard/mouse presets are included: **Enhanced** (now the default for new `input.ini` files and Reset: WASD move, arrows D-pad, Space jump, LMB attack, RMB aim, F heavy attack, E action, Shift block, MMB locator, Q distract, C cloud, BackSpace back, Escape pause) and **Original** (the game's own layout); custom bindings are labelled Custom. `Reset bindings to defaults` restores the Enhanced layout and gamepad defaults.
- **Walk toggle** - assign a key (keyboard/mouse cell) and/or a gamepad button (gamepad cell) to the Walk toggle row - for example CapsLock or L3 - and press it in gameplay to cap movement to walking instead of running; empty / Not set turns it off. Stored as `[Controls] ToggleWalkKey` / `ToggleWalkPad` in `input.ini`.
- **Raw mouse input** (on by default; F10 -> Controls) - gameplay camera look is driven directly by mouse movement instead of the game's stock mouse-as-virtual-stick path: total turn follows total movement with no virtual-stick speed cap or smoothing. Mouse sensitivity % (10-500, 100 = calibrated default) and mouse acceleration % (0 = linear) tune it; the game's own Mouse Sensitivity and Invert X/Y still apply. Separate **Invert raw mouse X / Y** toggles flip the raw mouse axes only, so mouse and gamepad can use different directions. Aiming, menus, Photo Mode, cutscenes and the panel keep the stock mouse.
- **Stick tuning** (F10 -> Controls) - Stick deadzone % (0-300) and Stick response % (50-200) scale the shared radial stick deadzone and response curve relative to the authored feel (100% = stock deadzone 0.2 / exponent 2.0).
- **Modern controller glyphs** (F10 -> Controls -> Controller glyphs) - choose **Xbox** (default, the stock art), **PlayStation**, **Steam Deck** or **Switch Pro**; the style applies immediately to tutorial, interaction and Pigsy DLC prompts and to main menu / pause / dialog A/B callouts. The PlayStation style uses the game's own shipped PS3 button art and PS3 skin callout icons re-laid into the stock 360 cell layout; Steam Deck and Switch Pro are original high-resolution sets drawn for this project (Switch Pro shows Nintendo's physical labels). Prompts are truthful after rebinds: controller prompts show the button actually bound to the action (modern styles cover triggers, D-pad, Start/Back and L3/R3) and keyboard/mouse prompts show the bound key name. No controller auto-detection; the choice is manual and stored in `glyphs.ini` (old style numbers migrate automatically).
- **Gamepad chords** - F10 panel: **L3+R3** (hold L3, press R3); free debug camera: **LB+RB**; Photo Mode: **Select/Back+R3**. The panel closes with Esc, B, Start, the Close button or the title-bar X, and input is always restored.

**HUD, readability, audio and comfort**
- **Dynamic HUD** (F10 -> HUD -> HUD visibility) - Always on (default), Dynamic (auto-hide) or Always off. Dynamic starts hidden and fades in only on aiming, combat, taking damage, pressing LB (the Trip locator ring), picking up items (health packs, tech orbs) or switching ammo with D-pad left/right; raw movement does not reveal it. It stays visible until every engaged enemy is defeated or has lost its target for 6 seconds, then fades out after the idle delay (500-15000 ms, default 3000 ms). Photo Mode still hides everything; menus, prompts and subtitles never hide.
- **Subtitle readability** (F10 -> Audio -> Subtitles) - Text size % (50-300), a translucent backing box % (0-100) behind the whole caption block, horizontal and vertical shift % (-25..25), a side safe margin % (0-25 for 16:10, 21:9 and 2:1 screens), the subtitle font choice and "Reset subtitles to defaults". Multi-line captions share one box, and the box no longer flickers on cutscenes. Loading-screen and movie tips follow size and shifts but show no box. Defaults (0 box, 0 shifts, 0 margin) leave the stock look unchanged.
- **Audio** (F10 -> Audio) - optional **Mono downmix** folds every output channel to mono on all channels (for single-sided hearing or mono speakers), covering both game audio and Bink movies. Volume stays in the game's own Audio Options (Effects and Music; dialogue follows Effects).
- **Comfort** (F10 -> Comfort) - Screen shake %, Camera bob % and Speed FOV % (0-100; 100% = the authored motion, base FOV and cutscene zooms untouched), **Flashing / strobe reduction** (removes the pulsing pain/hit full-screen overlay; asset-driven world flashes stay as authored) and **Colour-blind HUD tint** presets (Deuteranopia, Protanopia, Tritanopia) that hue-rotate the HUD and hologram overlay while leaving white and grey text unchanged.
- **Prompt bars** - in-game tutorial/interaction prompt lines now lay out as one uniformly scaled, centred line at every resolution, so inline button glyphs and text no longer overlap or drift.

**Profiles, backups, safety and languages**
- **Preset profiles** (F10 -> Panel) - one-click 16:9, 16:10, 21:9 / 2:1 and Steam Deck / Handheld profiles (from `EnslavedEnhanced\profiles\`). Loading a profile backs up your current INI files first; **Undo last profile load** restores the settings from before the last profile click.
- **Settings backups** (F10 -> Panel) - back up the mod's own `.ini` files to `EnslavedEnhanced\backups\config-<date-time>` and restore the latest backup (a safety copy is made first). Game saves are never read, backed up or touched.
- **Shared input hub** (`input.asi`) - one owner for controller and keyboard/mouse input, used by the panel, Photo Mode, menu hotswap, rebinding and glyphs so they never fight over the same hooks.
- **Safe mode** - start with no plugins and no engine config rewrites via `-eesafe` / `--eesafe` in Steam launch options, the `EE_SAFE_MODE=1` environment variable, or an empty `safe-mode.flag` next to `Enslaved.exe` or inside `EnslavedEnhanced\`.
- **Panel languages: now 13** - English, Español, Français, Deutsch, Italiano, Português (Brasil), Čeština, Magyar, Bahasa Indonesia, Polski, Русский, **Українська** and **العربية**. Ukrainian and Arabic are new in 1.0.0; Arabic is shaped right-to-left (with Latin words and numbers kept left-to-right) at display time. Automatic mode picks the closest language for your Windows display language. Panel-only: game text and subtitles are never changed.

### Changed
- **HUD defaults locked from the owner's definitive arrangement** - new installs and resets use the owner's locked HUD values: whole HUD 92%, bar glyphs 68% at -3/-7, Trip's status 81%, locator ring 70% at -12/-17 (owner-centred; half-percent values supported by the ring offset sliders and keys), command icons 300%, orb text 50/39, UI text 100%, subtitle text 130% with the backing box off (0 = stock), menu capture 750/45 with face 0 / frame -7. Existing `hudscale.ini` files keep their own values.
- **F10 panel** - every tab uses the same compact height and scrolls; subtitles moved from HUD to Audio with their own reset; the Photo page label shows the P / Select+R3 chord; the Controls page keeps the cursor-size slider (mouse in menus is always on); the HUD tab no longer exposes internal names.
- **Foliage backlight removed** - the Foliage backlight option was removed from the panel, `visuals.ini`, the runtime and the material shaders (the material shader map was re-baked; 2,273 D3D10 shader blobs total).
- **Texture LOD bias** is clamped to -1.00..1.00 (the old shimmer warning hint was removed).
- **Streaming and frame limiter measurements** - the built-in front-edge frame limiter remains the recommended cap and `MonkeyEngine.ini` `[TextureStreaming] PoolSize=512` / 60 s GC stay as tuned; `dxvk.conf` now documents optional commented-out DXVK settings (`dxvk.maxFrameRate`, `dxvk.enableNvLowLatency2`, `dxvk.enableDescriptorHeap` for AMD RDNA3/4) with the measured notes.
- **Existing configs and saves are kept** - upgrading from 0.8.x leaves your `.ini` files and saves alone; the new INI files (`input.ini`, `photo.ini`, `audio.ini`, `comfort.ini`, `glyphs.ini`) are created with neutral defaults, old glyph style numbers migrate automatically, and retired keys (`[MenuMouse] Enabled`, `FoliageBacklightMode`, the old audio volume keys) are ignored.

### Fixed
- **HUD world-marker icons left behind with Always off or Dynamic HUD** - the objective distance-marker rhombus (for example above `487 m`) and the bracketed Trip/NPC world marker were drawn by the native marker renderer outside the normal HUD tile path, so they stayed on screen after Always off or Dynamic HUD hid everything else, and did not fade with the rest of the HUD. `hudscale.asi` now routes every caller of the material-tile helper (including the native marker renderer) through the same visibility gate: the markers are hidden in Always off and Dynamic idle, fade with the HUD during Dynamic transitions, stay out of Photo Mode, and render normally with Always on (and while Dynamic reveals the HUD).
- **Photo Mode right-stick pitch on Steam Deck / fresh installs** - the debug camera's authored `DefaultInput.ini` pitch axis reads stick-up as look-down (`Speed=+0.8`); the old manual PC workaround changed that game file to `-0.8`, so the stick looked inverted only on untouched installs such as the Steam Deck. `input.asi` now reads the installed debug-camera pitch binding once and negates the right stick's Y axis in Photo Mode only when it is stock positive; a file already edited to `-0.8` passes through unchanged. No game file is modified, yaw is untouched, and the log names which path is active.
- **Photo Mode guide bars clipped on 16:10 / 800p screens** - the Gamepad and KB/M guide bars were each one fixed, unwrapped line. At 800p/16:10 with a larger panel scale (Steam Deck) the line ran past both screen edges and cut off buttons. The overlay now measures the actual font and screen width, wraps at whole key/function segments and stacks the wrapped bars upward from the bottom edge; the info line and status wrap the same way. At 16:9 / 100% panel scale the single-line layout is unchanged.
- **Empty "Enter text" box and on-screen keyboard on Steam Deck launch** - Enslaved's boot code asks Steam for a gamepad text keyboard once at startup with an empty placeholder prompt and a zero length; desktop Steam refuses, but Steam Deck opens its keyboard and text box on every launch. `introskip.asi` now redirects that verified boot helper to return false (the normal desktop result), so the engine takes its ordinary boot path. This is independent of the startup-movie skip option (`Enabled=0` still suppresses it).
- **800p D3D10 holo overlay aspect (Chapter 2 cutscene eyelashes / Trip's top; main-menu holo ring)** - at render heights below 1024 the engine's HDR holo target is 1280x1024 while the output is 1280x720/800. The depth-tested holo overlay previously composited the whole 1024-row texture into the shorter backbuffer, squashing (and vertically shifting) redirected 924-index UI/holo draws - the main-menu holo ring became an oval, and character layers sharing that draw signature in the Chapter 2 workbench cutscene (eyelashes, Trip's top) landed off their meshes. The holo overlay now crops its source rows to the output aspect at composite time (same rule as the F-330 HUD canvas overlay); the colour-blind tint pass applies the same crop. 4K and 16:10/21:9 targets at 1024+ height are unchanged.
- **Level Up box description when an upgrade is available to purchase** - the cost label (for example `45000`) is no longer collected as the first description token, so the description now wraps across the box at 21:9 (and other aspects) just like it already did for acquired/UNLOCKED upgrades, while the cost stays right-aligned.
- **Photo Mode entry right after a cutscene or load** - Photo Mode now also accepts the input hub's live-gameplay check, so P / Select+R3 works as soon as control returns instead of being ignored while the HUD is still starting up; menus and cutscenes still reject it.
- **Dynamic HUD on pickups and D-pad ammo** - the HUD now also fades in when picking up a health pack or tech orbs and when switching staff ammo with D-pad left/right (controller D-pad, or the arrow keys on the Enhanced keyboard layout).
- **Chapter 5 water reflection streak** - the long bridge-pillar streak that could flicker over the water while the camera moved is gone (the mirrored reflection view is now recognised across the full range the camera drifts).
- **Checkpoint restart / return-to-menu crash** - restarting a checkpoint or returning to the menu and continuing no longer crashes in the Photo Mode debug-camera cache (stale player controller after a level change is now guarded).
- **Photo Mode with a controller connected** - entering Photo Mode no longer fails when a pad is attached (the live player controller is resolved instead of a stale cached one, with a chord fallback).
- **Cutscene subtitle backing box flicker** - the translucent box no longer drops out on single frames when the caption renderer draws twice under one frame.
- **Panel translation cleanup** - repaired 71 Phase 3 panel strings whose accented or Cyrillic text had been stored as `?` (including a full rebuild of the Russian column), removed dead strings and a Polish typo.
- **Photo Mode FOV and roll did nothing on some installs (added in the 2026-12-31 repackage)** - the debug camera's camera pointer can still be empty on the first poll after Photo Mode starts (the engine assigns it a few milliseconds later). The camera's original `bLockedFOV` and roll values were captured once on that first poll and never again, so the FOV number changed in the overlay and `photo.ini` (mouse wheel, `[` `]`, 1-4 focal presets, gamepad D-pad) while the view did not zoom and roll did not tilt. The originals are now captured as soon as the camera resolves, so FOV and roll apply on every install; the log shows `photo: debug camera resolved after entry` when that late resolution happens. The F10 Photo slider and Reset FOV work as before.
- **Low-resolution HUD layout** at 1280x720 and 1280x800 (from the 0.8.1 repackage) remains fixed.

## [0.8.1 - DXVK edition] - 2026-12-27

Documentation and packaging refresh for the DXVK edition, repackaged on 2026-12-27 with one rendering fix. Apart from the HUD fix below there are no gameplay, rendering or feature changes; the binaries are rebuilt and the package is refreshed so its documentation matches the new player-friendly docs.

### Fixed
- **Low-resolution HUD layout (added in the 2026-12-27 repackage)** - at 1280x720 and 1280x800 (including 16:10 and Steam Deck) the HUD no longer sits squashed toward the top of the screen. At these sizes the engine draws the HUD into a taller canvas target, and the HUD overlay is now cropped to the output aspect before it is composited. 1200p and 4K were already correct. `EnslavedEnhanced-0.8.1-dxvk.zip` was rebuilt and re-uploaded with the same version number; `EnslavedEnhanced-0.8.0-dxvk.zip` keeps its original package.

### Changed
- **Player-friendly documentation** - the repository README now introduces both editions up front (DXVK 0.8.1 recommended, DX9 0.5.1 legacy), adds feature comparison GIFs below the 16:9 vs 21:9 comparison, and explains the notes and known limitations in plainer language.
- **Rewritten changelog and versioning guide** - both were rewritten to explain what changed and why it matters, keeping technical terms only where they help.
- **Updated package README** - `README.txt` inside the release zip is rewritten in the same clearer style, with organized technical and visual feature lists and the 10-bit output and reversed-Z caveats documented.
- **Fresh release package** - `EnslavedEnhanced-0.8.1-dxvk.zip` is built from the current source with version `0.8.1`; `EnslavedEnhanced-0.8.0-dxvk.zip` remains available from the 0.8.0 release. The version bump lets the in-game Check for updates button report 0.8.1 correctly.

## [0.8.0 - DXVK edition] - 2026-12-27

The first public release of the recommended **DXVK edition**. Enslaved now runs through its native **Direct3D 10** renderer on top of **DXVK 3.2** (Vulkan) instead of Direct3D 9, unlocking a deeper D3D10 feature set: native MSAA, SMAA, GTAO, PCSS, expanded material lighting and more. The legacy DX9 edition (0.5.1) remains available on `main`.

**Requirements:** Windows, the Steam PC release of Enslaved, and a Vulkan-capable GPU and driver. DXVK 3.2 x32 is bundled in the release zip.

### Added

**Rendering and display**
- **Native Direct3D 10 through DXVK 3.2 (Vulkan)** - the loader selects the game's native D3D10 renderer on every launch (no launch options needed), and the package bundles the unmodified DXVK 3.2 x32 DLLs.
- **D3D10 HUD and hologram fix (GitHub issue #1)** - fixes the overbright HUD, menus, locator ring, Trip Shop / Level Up wheel and menu hologram overlays on the D3D10 renderer. They are composited after tonemapping so they keep normal colours, while scene effects (decals, oil films, smoke, cutscene fades) stay in the HDR scene. Works with and without ReShade's D3D10 wrapper. `[Display] D3D10HudFix=0` returns to the stock D3D10 HUD and disables the D3D10 hook layer.
- **Native D3D10 MSAA** - choose Off, 2x, 4x or 8x in F10 -> Visuals -> Supersampling > Anti-aliasing > MSAA (`D3D10MaxMsaa` in `display.ini`; applies on the next launch; Off by default). The loader raises the engine's multisample limit when needed so fresh configs honour the choice.
- **SSAA and 10-bit SDR output** - supersampling renders above the window size and downsamples on present; 10-bit SDR output is available in windowed/borderless mode.
- **Resolution and window controls** - resolution ownership, windowed/fullscreen/borderless, VSync, refresh rate, AutoResolution, fullscreen mode validation and resize handling.
- **Front-edge frame limiter and Chapter 13 guard** - the RTSS-style front-edge limiter now works through DXGI Present, and the Chapter 13 softlock guard caps the frame rate around Pigsy's bomb section, releasing automatically afterwards.

**Visual effects**
- **SMAA 1x post-processing anti-aliasing** - live toggle (off by default) under F10 -> Visuals -> Supersampling > Anti-aliasing > SMAA. Replaced the earlier experimental CMAA pass.
- **Ground Truth Ambient Occlusion (GTAO)** - quarter-resolution horizon-based ambient occlusion with temporal smoothing, depth-aware blur and full-resolution apply. Off by default, live toggle in F10 -> Visuals. Works with MSAA Off, 2x, 4x and 8x (the multisampled depth is resolved for the AO pass).
- **Improved shadow quality** - 32-tap rotated PCF and PCSS soft shadows across the shadow variants, a 3x3 shadow-mask denoise pass, and fixes for over-lit main-menu faces and harsh cutscene shadow edges.
- **Post-processing and motion blur** - GT7 tonemapper with dither, 16-sample bloom, and a 15-tap depth-guarded motion blur controlled by the game's DISPLAY OPTIONS > MOTION BLUR switch.
- **Material lighting and Specular AA** - live Classic/Enhanced presets for Skin wrap and Reshaded lighting, plus Classic/Toksvig Specular AA, under F10 -> Visuals -> Material lighting (D3D10).
- **World and texture detail** - 16x anisotropic filtering, live Texture LOD bias (-1.00 to 1.00), Model LOD bias, every-frame 1024x1024 water reflections, foliage distance uncull and Massive-LOD high-detail buildings.
- **Every optional visual effect has a live off switch** in F10 -> Visuals or `visuals.ini`, and the panel shows plain-language hints for the main toggles.

**F10 panel and quality of life**
- **F10 / L3+R3 settings panel** on the D3D10 backend with HUD, Display, Visuals and Panel pages, localized in 11 languages (English, Espa?ol, Fran?ais, Deutsch, Italiano, Portugu?s (Brasil), ?e?tina, Magyar, Bahasa Indonesia, Polski, ???????) with automatic Windows language detection.
- **Check for updates** on the Panel tab (shows the installed version and links to the latest GitHub release).
- **Simplify controls** - PCSS and GTAO are on/off toggles with plain-language explanations, and material lighting uses Classic/Enhanced dropdowns; advanced tuning stays in `visuals.ini`.
- **Startup logo skip**, optional debug menu (Backspace+Escape), and the HUD scaling, HUD hide, text and subtitle options carried over from the DX9 edition.
- **Panel reliability** - failed `.ini` writes now show a warning and retry instead of silently dropping changes; Display width/height inputs are validated; the stats box no longer shows a misleading "VRAM: 0 MiB" on D3D10; the closed panel does less work each frame.
- **Main-menu face and reflection offsets** tuned as defaults and kept configurable in `hudscale.ini`.

### Fixed
- **Fresh-install crashes on first and second launch** - the loader now creates the user `MonkeyEngine.ini` with D3D10 enabled when it is missing, and the D3D10 path no longer calls the D3D9 fullscreen check that crashed on the second launch after AutoResolution wrote a resolution.
- **GTAO not running on the normal launch path** - the scene depth texture was not readable by shaders under DXVK, so GTAO silently skipped; it is now created in a format GTAO can read.
- **Dark vertical streak in water reflections** - near-plane clipping is enabled for the mirrored reflection camera so underwater geometry no longer smears into the water.
- **Main-menu face/hair over-lighting and floating eyelash** - corrected the shadow sampling that left Trip's face and hair too bright, and stopped a menu face layer from being duplicated over the final frame.
- **Cutscene fade remnants** - scene decals, oil films and other translucent layers no longer stay visible when a cutscene fades to black (for example when skipping the Chapter 5 opening).
- **F10 Target FPS slider** - changes now save to `framecap.ini` and apply live instead of reusing the previous target.
- **Live MipBias changes** - the second and later bias changes now update already-bound samplers instead of only working the first time.
- **Config and input robustness** - invalid, missing or read-only `.ini` values are handled safely; the loader retries when the engine config is locked; only missing defaults are filled in so player choices persist; F10/L3+R3 toggles only respond while the game window is focused.
- **Panel cleanup** - Reset category also resets SMAA and hidden bloom settings; the HUD tab no longer exposes internal names; the language popup fits all entries; translated labels no longer clip.
- **Stability and performance** - cached render targets, skipped redundant GPU uploads and shader checks, hardened loader/hook bounds handling, and clean fallbacks when optional features cannot initialise instead of retrying every frame.

### Changed
- **PCSS, GTAO and Material lighting controls simplified** - previous sliders were replaced by on/off toggles (PCSS, GTAO) and Classic/Enhanced presets (material lighting); advanced tuning keys remain in `visuals.ini`.
- **Texture LOD bias guidance** - the F10 hint now warns that strong negative values (for example -3) make distant textures sharper but can shimmer during camera motion; SSAA reduces the effect. The default stays 0.
- **Release package and docs** - `EnslavedEnhanced-0.8.0-dxvk.zip` includes DXVK 3.2 x32, `dxvk.conf`, the DXVK README, the loader, five plugins and 2,273 precompiled SM4 shaders; the uninstaller removes the DXVK files and D3D10 shader store. A 4K before/after screenshot gallery, zoom comparisons and feature GIFs were added.
- **Credits and licensing** - notices refreshed for Dear ImGui (MIT), DXVK (zlib/libpng), SMAA 1x (MIT) and XeGTAO (MIT); game-derived shaders are documented as modified Unreal Engine 3 shader work and not MIT-licensed.

### Experimental (opt-in)
- **Reversed-Z with 32-bit float main depth** - set `D3D10ReversedDepth=1` under `[Display]` in `display.ini` (default `0` = stock depth; applies on the next launch; requires `D3D10HudFix=1`). It reduces Z-fighting in close camera zooms such as the Chapter 5 opening cutscene. Validated on the Chapter 5 cutscene/overlook (MSAA 1x and 4x), GTAO and the menu; other chapters are not yet re-validated with it enabled. No F10 control.

### Notes and known limitations
- The DXVK edition needs a Vulkan-capable GPU and driver. A live resolution change is not supported by this engine build: save and restart; F10 -> Display saves for the next launch.
- At 21:9, Bink cutscenes stay pillarboxed and full-screen menus stay stretched; at 16:10 the main-menu capture keeps its 16:9-tuned framing and can read slightly narrower.
- Under DXVK, 10-bit output is windowed/borderless only (the window surface stays 8-bit). Steam's F12 screenshot can fail on a 10-bit backbuffer; set `TenBitOutput=0` and restart if you need it.
- Strong negative Texture LOD bias values can shimmer in motion. MSAA does not change texture aliasing, SMAA softens some of it, and SSAA reduces it further at extra cost.
- Contact shadows, custom depth of field, TAA and DLAA were evaluated and left out (TAA/DLAA removed; contact shadows and custom DOF dropped). ReShade is optional and not bundled; if a global ReShade Vulkan layer is installed for other games, use the Steam launch option `cmd /c "set DISABLE_VK_LAYER_reshade_1=1 && %command%"`.
- The Chapter 12 fire zoom at 4K is GPU-bound rather than PhysX-limited on the tested hardware; a PhysX 2.8.4 upgrade is not drop-in and is deferred. The Chapter 13 frame-cap guard is verified through the next two checkpoints.

## [0.5.1] - 2026-12-24

### Added
- **Panel localization in 11 languages** - the F10 panel now ships in English, Espa?ol, Fran?ais, Deutsch, Italiano, Portugu?s (Brasil), ?e?tina, Magyar, Bahasa Indonesia, Polski and ???????. Choose Automatic (Windows display language) or a specific language on the Panel tab (`[Panel] Language` in `hudgui.ini`; panel only, the game's own text and subtitles are unchanged).
- **Check for updates (Panel tab)** - shows the installed version and checks the latest GitHub release only when you press the button; reports whether an update is available and can open the release page.
- **Recorded 4K HUD reference values** - the tuned 4K HUD layout is kept as the visual reference and as the defaults for a fresh `hudscale.ini`; every resolution, including 4K, remains editable.

### Changed
- **Consistent command icons across aspect ratios** - the locator ring and command icons now keep the same proportions at 720p, 1080p, 1440p and 4K, on 16:10 (Steam Deck) and on 21:9 ultrawide instead of changing relative size with resolution. 300% stays the default command-icon size on every preset, and the slider remains editable at 4K.
- **Commented default INI files** - fresh `EnslavedEnhanced.ini`, `display.ini`, `framecap.ini`, `hudgui.ini`, `hudscale.ini` and `visuals.ini` files are grouped and commented so settings are easier to understand. No default values changed.
- **Simpler release package** - from 0.5.1 the zip ships a single plain-text `README.txt` (Notepad-friendly) containing the install/uninstall guide, MIT licence and all third-party notices; separate INSTALL/LICENSE/THIRD-PARTY/VERSION text files are no longer included.
- **Resolution and aspect-ratio verification pass** - HUD, menus, subtitles and the F10 panel were checked across 16:9, 16:10 and 21:9 presets, with no scaling regressions found.

### Fixed
- **4K HUD editing restored** - removed an interim 4K read-only HUD profile; all HUD sliders are editable at 4K again, with 300% command icons as the default.
- **Translated panel labels no longer clip** - the Close button widens for longer labels (for example German "Schlie?en"), and the language dropdown shows all 12 entries without scrolling.

## [0.5.0] - 2026-12-19

### Added
- **Model LOD bias slider** - F10 -> Visuals -> Models > Model LOD bias (-3 highest detail to +3 lowest, live) adjusts model level-of-detail distances for higher or lower detail; saved as `ModelLodBias` in `visuals.ini`.
- **Massive-LOD buildings stay high-detail** - large buildings keep their full-detail models at every distance. Enabled by default; `MassiveLodHighDetail=0` in `display.ini` turns it off (slightly lower 4K frame rate when on).
- **Sharper, smoother water reflections** - water reflection captures now update every frame at 1024x1024 instead of landing on every fourth frame at 256x256. `WaterReflectionUnlock` and `WaterReflectionResolution` in `display.ini` control this.
- **10-bit SDR output** - windowed/borderless mode requests a 10-bit backbuffer with matching 10-bit dithering for smoother gradients; `TenBitOutput=0` turns it off. Exclusive fullscreen stays 8-bit, and Steam's F12 screenshot may fail on a 10-bit backbuffer.
- **Debug console** - `DebugMenu=1` in `EnslavedEnhanced.ini` unlocks the engine console.
- **800p fixes** - corrected the Difficulty Select label and the tutorial's LB prompt at 800p.

### Fixed
- **Overbright HUD on the native D3D10 renderer (GitHub issue #1)** - with `AllowD3D10=True` (or `-d3d10`), HUD bars, menus and pause/Options screens keep their normal colours instead of being blown out by the HDR tonemap. `[Display] D3D10HudFix=0` restores the stock D3D10 HUD. `D3D10MaxMsaa` (default 1 = no MSAA) avoids the stock 4K 8x MSAA cost.
- **D3D10 hologram UI follow-up** - the Locator/command ring, Trip Shop / Level Up wheel and menu hologram overlays now receive the same fix, staying correctly coloured and occluded while scene smoke stays in the HDR scene.
- **Level Up wheel label centring** - the selected category label (SHIELD, ATTACK, ...) stays centred inside the wheel at every resolution, including 4K.
- **Foliage distance pop fixed** - trees, vines and foliage-family meshes no longer disappear as the camera moves away. `FoliageUncull=0` in `display.ini` restores stock distance culling.

## [0.4.0] - 2026-12-15

### Added
- **Visual stack for the native D3D9 renderer** - precompiled shader replacements adding GT7 tonemap with strength/saturation controls and dithering; 16-sample soft-knee Karis bloom; 15-tap high-quality motion blur with depth guard and jitter, controlled by the game's own DISPLAY OPTIONS > MOTION BLUR switch; 32-tap rotated PCF shadows with a 3x3 shadow-mask denoise pass; reshaded material lighting and specular anti-aliasing; supersampling (SSAA, 100-400%) rendered above the window and downsampled on present; and a Texture LOD bias slider in F10 -> Visuals (-3.00 to +1.00, default 0 = game default).
- **16:10 support (Steam Deck friendly)** - display presets for 1280x800 (800p), 1920x1200, 2560x1600 and 3840x2400; AutoResolution detects 16:10 monitors; 16:10 keeps the original horizontal FOV and adds vertical view.
- **Redesigned F10 panel** - dark-blue sidebar layout with HUD / Display / Visuals / Panel pages, custom title bar, opacity slider, optional stats box (FPS/frametime, address space, largest free block, free VRAM), Esc to close, and automatic scaling with render resolution.
- **Front-edge frame limiter** - a sleep-then-spin limiter placed just before Present for flat frame times, with telemetry.
- **Level Up screen scaling and text wrapping** at non-1440p resolutions; the orb counter is centred in the menu chip, including 16:10 and 21:9.

### Fixed
- **Frame-time spikes at high refresh rates and caps** - removed stalls from per-frame `.ini` polling and VRAM queries while the panel was open, along with leftover HUD diagnostic logging.
- **Level Up screen on 16:10** - description text now wraps inside the orange box and the orb counter sits in the menu chip at 3840x2400 and other 16:10 sizes.
- **Motion blur and read-only config** - the in-game DISPLAY OPTIONS choice persists across launches even when `MonkeyEngine.ini` is read-only; an `.ini` line-ending bug that could merge or drop following lines was fixed.
- **Frame-limiter edge cases** - no extra frame of delay after enabling a cap or arming the guard; the 1 ms timer only starts while a cap is active.
- **General hardening** - safer loader/hook range checks, read-only config handling, and HUD panel flush/cursor fixes.

### Changed
- **F10 Visuals simplified** - now shows GT7 tonemap, Supersampling, Bloom and Texture LOD bias. Motion blur moved to the game's DISPLAY OPTIONS menu; scene sharpen, shadow bias sliders and the parked photo-mode control were removed.
- **Defaults** - shadow bias and slope bias 0.0, Texture LOD bias 0.0, loader `DebugMenu=0` and `Diagnostics=0`.
- **Release package** - now includes the 296 D3D9 shader blobs along with INSTALL, LICENSE, THIRD-PARTY-NOTICES and VERSION text files.

## [0.3.0] - 2026-12-04

### Added
- **Frame cap** - a Present-based limiter with a lock checkbox and target slider on the F10 Display tab (`LockFps`, `MaxFps` in `framecap.ini`).
- **Chapter 13 softlock guard** - automatically applies a 60 FPS cap when the Chapter 13 cutscene opens (Pigsy's bomb section) and releases it when the next cutscene starts or the section ends; the manual cap resumes afterwards.
- **16x anisotropic filtering** - raises the D3D9 anisotropic filtering limit to 16x without overriding the game's per-texture choices; `MaxAnisotropy=0` turns it off.
- **Display presets and AutoResolution** - 16:9 (720p/1080p/1440p/4K) and 21:9 (720p/1080p/1440p/1600p) presets on the F10 Display tab; `AutoResolution=1` matches the primary monitor at startup. Display changes are saved and apply on the next launch.
- **Subtitle font choice** - switch between the game's original font and Eurostile on the HUD tab (next launch).
- **HUD hide** - hides gameplay HUD elements (bars, ring, orb, prompts, reticle) while keeping menus, the F10 panel and subtitles.

### Fixed
- **Chapter 13 Fore Chamber progression softlock above 60 FPS (KI-001)** - fixed and confirmed through the next two checkpoints at uncapped frame rates.

### Changed
- **Chapter 13 guard release test** - now detects the next cutscene by a relative FOV jump plus a camera teleport, so it works at 21:9 and does not mistake the speed/boost FOV effect for a cutscene.
- **Live resolution changes are not supported** - saving display settings applies them on the next launch; the engine's own live-resize path crashes with a world loaded.
- **F10 panel cleanup** - the HUD tab no longer shows internal class names, and the separate Frame tab was merged into Display along with Window Mode and VSync. `KeepResolutionOnReset`, `KeepEngineSize` and `BorderlessFallback` remain `.ini`-only settings.
- **Support logs from the panel** - the Panel tab has Open log folder and Copy log path; the log keeps the current run and the previous run.
- **Shadow guidance** - `ShadowDepthBias=0.036` removes character self-shadow acne; the verified crisp preset is `MaxShadowResolution=4096`, `ShadowTexelsPerPixel=4.0`, `bEnableBranchingPCFShadows=False`. Edge pixelation and motion blur were deferred.

## [0.2.0] - 2026-12-03

### Added
- **Ultrawide (21:9) Hor+ field of view** - the game's live FOV is mapped per frame so gameplay, cutscene zooms and the speed effect keep their authored framing while the world widens (`FovMode`, `BaseFov`, `FovStrength`, `FovFixed`, `FovMax` in `display.ini`).
- **Speed-effect ceiling** - `FovMax` (default 90 degrees) stops the boost/speed ramp from reaching fisheye territory.
- **Command icon sizing** - `OverlayIconScale` now applies to the real icon tiles; default 300% for wide screens, adjustable in the F10 panel.

### Fixed
- **Locator ring shape** - the ring is drawn as a circle at non-16:9 aspects instead of a wide ellipse, with the command icons sitting on that circle.
- **Multi-fragment frontend prompts** - lines such as "Press B to carry her" render on one straight baseline with natural spacing at 720p/1080p/1440p/2160p.

### Changed
- 16:9 and narrower are unchanged: the FOV map is the identity, so existing users see no difference.
- Bink cutscenes remain pillarboxed at 21:9 (the game's own media; KI-009 closed).

### Known issues
- High-FPS progression reports (KI-001/002) were not yet reproduced; the community workarounds remain valid.
- The full-screen SHIELD/command menu is a 16:9 composition and stretches at 21:9; accepted as a quirk for now.

## [0.1.0] - 2026-12-01

### Added
- `dinput8.dll` loader plus `display`, `hudscale`, `hudgui` and `introskip` plugins.
- Resolution ownership and borderless mode; HUD, UI, frontend and subtitle scaling; locator-ring padding; orb-counter alignment; F10 settings panel; startup logo skip.
- Packaged installer, uninstaller, MIT licence and third-party notices.
