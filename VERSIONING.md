# Versioning

Enslaved Enhanced uses **Semantic Versioning** (`MAJOR.MINOR.PATCH`). Because this is a game patch rather than a code library, the "public contract" means the things players and existing setups rely on: the installed file layout, loader and plugin compatibility, `.ini` keys, and the supported game build.

## Rules

| Bump | When | Examples |
|---|---|---|
| **MAJOR** | Something breaks the player contract, or players must take action | loader/plugin compatibility change, renaming or removing an `.ini` key, install layout change, dropping the supported game build, a config migration |
| **MINOR** | New capability, backward compatible | ultrawide FOV, a new plugin, a new option or panel tab, a newly supported aspect ratio or resolution |
| **PATCH** | Fixes or tuning only | prompt alignment, ring shape, FOV ceiling, docs, performance |

- **Phases are not versions.** Roadmap phases are development milestones and may span several minor releases; finishing a phase is not a reason to bump the major version.
- **`0.y.z` is pre-stable.** Before `1.0.0`, anything may change. `1.0.0` is planned for when the roadmap's next feature phase is complete and is the first release that promises compatibility across updates. Until then, `0.8.x` releases are bug fixes.
- **Pre-releases**, if ever needed, use `-rc.N` or `-beta.N` (for example `0.3.0-rc.1`).

## Release mechanics

- **One source of truth:** `src/loader/version.h` (`EE_VERSION`). The loader log and F10 panel show this version. The release script reads it, and the git tag is `vX.Y.Z`.
- **Two editions, two zip names:** the legacy DX9 edition uses `EnslavedEnhanced-X.Y.Z.zip`; the recommended DXVK edition uses `EnslavedEnhanced-X.Y.Z-dxvk.zip`. In both cases the zip root is the install payload (extract into `Enslaved\Binaries\Win32`), and `main` is never overwritten by a DXVK package.
- **One plain-text README:** since 0.5.1 each package ships documentation as a single Notepad-friendly `README.txt` (plain ASCII, CRLF line endings) containing the install/uninstall guide, MIT licence and all required third-party notices. No separate INSTALL/LICENSE/THIRD-PARTY/VERSION files are shipped. `docs/RELEASE_README.txt` is the DX9 source; `docs/RELEASE_README_DXVK.txt` is the DXVK source.
- **Every release updates `CHANGELOG.md`**, written for players first. Release notes state the supported game build (`F0C4BEBE`) and any migration or breaking-change note.
- **Published packages are normally immutable.** Tags and release assets are not moved once published. One exception was made on 2026-12-27: **0.8.1 was repackaged in place** (same version number, tag and release refreshed) to include the low-resolution HUD layout fix so the recommended download was not left with a known defect.
- **Branches:** `dxvk-edition` is the default branch and active line (recommended). `main` holds the legacy DX9 release line (0.5.1) and is kept untouched by DXVK releases.

## Release history

- **0.1.0** - first packaged release: loader and core plugins, resolution ownership, borderless play, HUD/UI/subtitle scaling, F10 settings panel and startup logo skip.
- **0.2.0** - ultrawide (21:9) support: Hor+ field of view with cutscene preservation, round locator ring, command-icon sizing and multi-fragment prompt fixes.
- **0.3.0** - Chapter 13 frame cap and softlock guard (`framecap.asi`), 16x anisotropic filtering, display presets and AutoResolution, subtitle font choice, HUD hide and verified shadow tuning guidance.
- **0.4.0** - native DX9 visual stack (GT7 tonemap, bloom, 15-tap motion blur, 32-tap PCF shadows with denoise, reshaded lighting and Specular AA, SSAA, Texture LOD bias), 16:10/Steam Deck support, redesigned F10 panel, front-edge frame limiter and Level Up scaling fixes.
- **0.5.0** - D3D10 HUD and hologram fix (GitHub issue #1) on the game's native D3D10 renderer, every-frame 1024x1024 water reflections, 10-bit SDR output, foliage uncull, Massive-LOD high-detail buildings, Model LOD bias slider and 800p fixes. MSAA work was deferred to the DXVK edition.
- **0.5.1** - F10 panel localization in 11 languages, Check for updates button, consistent locator-ring and command-icon sizing across 16:9, 16:10 and 21:9, commented default INI files, and the single plain-text README release package. **This is the legacy DX9 edition release** on `main` (tag `v0.5.1`): the zero-dependency fallback that needs no Vulkan and is no longer the focus of new features.
- **0.8.0 - DXVK edition (recommended)** - first public release of the DXVK edition on the `dxvk-edition` branch. Runs the game's native D3D10 renderer through bundled unmodified DXVK 3.2 x32 to Vulkan; requires a Vulkan-capable GPU and driver. Brings the full feature set to D3D10: the HUD/hologram fix, native D3D10 MSAA (Off/2x/4x/8x), SMAA 1x, GTAO (working with MSAA), 32-tap PCF and PCSS soft shadows with shadow-mask denoise, GT7 tonemap with dither, bloom, 15-tap motion blur, Classic/Enhanced material lighting and Specular AA, live Texture LOD bias and 16x anisotropic filtering, SSAA, 10-bit SDR output (windowed), every-frame water reflections, foliage uncull, Massive-LOD high-detail buildings, Model LOD bias, localized F10 panel with Check for updates, front-edge frame limiter and Chapter 13 guard, startup logo skip, and the opt-in reversed-Z with 32-bit float depth (`D3D10ReversedDepth=0` default; experimental, validated on Chapter 5). `1.0.0` is planned for when the roadmap's next feature phase is complete; until then, `0.8.x` releases are bug fixes.
- **0.8.1 - DXVK edition** - documentation and packaging refresh: player-friendly README, rewritten changelog and versioning guide, updated plain-text package README, and a freshly built package and tag created after the docs were final. **Repackaged 2026-12-27** with the low-resolution HUD layout fix (1280x720 and 1280x800, including 16:10 and Steam Deck; 1200p and 4K were already correct): same version number, tag and release refreshed, no other changes.
