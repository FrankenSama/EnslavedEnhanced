# SM4 replacement shader sources (DXVK edition)

Tracked copies (moved from the gitignored `tools\shadercompile\sm4\`) used to
rebuild the precompiled SM4 blobs in `shaderinject10/ps/` offline with `fxc.exe`
(Windows SDK 10.0.26100 x86). Nothing here is shipped or compiled at runtime.

Rebuild all 63 post/shadow/motion blobs with:

```
powershell -ExecutionPolicy Bypass -File src\shaders\sm4\build_sm4_shaders.ps1
```

Output lands in `build\shadercompile\sm4\out` (gitignored); compare/copy the
needed `<hash>.bin` files into `shaderinject10\ps\` after RDEF validation.

Common flags:
```
fxc /nologo /T ps_4_0 /Gec /Gfa /I <this folder> ^
    /D PIXELSHADER=1 /D VERTEXSHADER=0 /D COMPILER_HLSL=1 /D SM4_PROFILE=1 ^
    /D NUM_SAMPLE_CHUNKS=4 /D <light type if modulative> /E <entry> /Fo <out> <source>
```

## Shadow projection (32-tap procedural rotated PCF + EEParams b3)
World (`ShadowProjectionPixelShader_EE.usf`, includes `ShadowProjectionCommon_EE.usf`):
- `BA08E0D2` Main, NUM_SAMPLE_CHUNKS=4
- `48C10C97` Main, NUM_SAMPLE_CHUNKS=1
- `10B32784` HardwarePCFMain, NUM_SAMPLE_CHUNKS=1

Modulative (`ModShadowProjectionPixelShader_EE.usf`):
- directional: `3CEB06B8` Main/4, `6D1A1D7F` Main/1, `8D533798` HardwarePCFMain/1
- point: `5C31AD5C` Main/4, `86AB6AEC` Main/1, `DB5FA4F5` HardwarePCFMain/1
- spot: `FF7803A7` Main/4, `5DCF0FDE` Main/1, `B0E21FF4` HardwarePCFMain/1
with `/D MODSHADOW_LIGHTTYPE_DIRECTIONAL=1` (or POINT/SPOT).

All 12 `$Globals`/`PSOffsetConstants` layouts were compared against the original
`GlobalShaderCache-PC-D3D-SM4.bin` shaders and match; only `EEParams` (cb3) is added.
**SM4 comparison-sampler PCF (F-266):** `ShadowDepthTexture` is declared new-style
(`Texture2D ShadowDepthTexture : register(t1)`; `t2` in the branching blobs) with
`SamplerComparisonState ShadowDepthSampler : register(s1)`, and `ManualPCF` uses 8 golden-spiral
taps x 2 rotations of `SampleCmpLevelZero` (`sample_c_lz`, 16 fetches; each hardware-bilinear
2x2 comparison = 32 texel comparisons). The RDEF texture slots, cbuffers and inputs are unchanged;
the only RDEF difference is the s1 sampler entry (`ShadowDepthSampler` type `sampler_c` instead of
the legacy `ShadowDepthTexture` sampler). `display.asi` substitutes a comparison sampler
(`D3D10_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT`, clamp, `D3D10_COMPARISON_LESS`) at s1 while
a shadow replacement pixel shader is bound and restores the engine's sampler afterwards.
**F-269 (2026-12-21):** the default footprint is now 16 golden-spiral iterations x 2 rotations =
32 `SampleCmpLevelZero` taps over a radius of **10.0 shadow-map texels** (`EE_PCF_ITERS=16`,
`EE_PCF_DEFAULT_RADIUS=10.0f`), matching the owner-tuned `ShadowFilterRadius=10`/D3D9 look; the
previous 8 iterations x 2 rotations at radius 2.0 were 5x too narrow and read as harsh/jagged in
cutscene close-ups. All 48 shadow blobs rebuilt (32 `sample_c_lz`; `BA08E0D2` 7,592 B,
`5C31AD5C` 8,608 B, branching 8,052-9,280 B). display.asi passes `EE_ShadowParams.w` from the
hidden `visuals.ini` key `ShadowRadius` (default 10.0, 0 = shader default, clamp 0..20) so the
radius is live-tunable without recompiling; compile-time `/D EE_PCF_ITERS=..` `/D
EE_PCF_DEFAULT_RADIUS=..` overrides remain available for tuning tests.

**F-271 (2026-12-21, default on since F-272): PCSS.** Shadow blobs extend their `EEParams` cbuffer to 9 float4s
(slot 7 `EE_ShadowPCSSParams`: x enable, y scale, z min radius, w max radius; slot 8
`EE_ShadowPCSSParams1`: x search radius; slot 6 reserved). With `EE_ShadowPCSSParams.x > 0.5f`,
`ManualPCF` runs a 16-tap blocker search using raw depth `Texture2D.Load(int3(coord, 0)).x`
(t1/t2, no extra sampler or RDEF resource change), averages blocker depths below
`receiverZ - 0.0005f`, returns fully lit when no blocker is found, and otherwise sets
`radius = clamp(scale * (receiverZ - avgBlocker), minR, maxR)` before the 32-tap comparison PCF.
The PCSS block is behind `[branch] if` so the default-off path skips the 16 `ld` fetches (DXBC
has `if_nz ... else ... endif`). Live `visuals.ini` keys (default on; F10 Visuals > Shadows (PCSS) edits them): `ShadowPCSS` (default 1),
`ShadowPCSSScale` (1600.0), `ShadowPCSSMinRadius` (6.0), `ShadowPCSSMaxRadius` (18.0),
`ShadowPCSSSearchRadius` (18.0); `display.asi` fills EEParams slots 7/8 (buffer 128 -> 144
bytes). All 48 shadow blobs rebuilt (`BA08E0D2` 13,892 B, `5C31AD5C` 14,908 B, branching
14,408-15,608 B); 16 `ld` + 32 `sample_c_lz` per pixel when PCSS is on. Tuning notes: 8 blocker
taps were noisy; non-rotated blocker search produced jagged edges; max radii 28-32 with 32 PCF
taps showed sparse-tap stipple, so the tuned default caps the radius at 18 texels.

## Branching-PCF shadow projections (all 36 permutations)
`BranchingPCFProjectionPixelShader_EE.usf` (world) and `BranchingPCFModProjectionPixelShader_EE.usf`
(modulative, `/D MODSHADOW_LIGHTTYPE_{DIRECTIONAL,POINT,SPOT}=1`), both including
`BranchingPCFCommon_EE.usf`. Every light type has 9 cooked variants (entry x chunk table):
- `Main`: ref3/edge2, ref6/edge4, ref8/edge4
- `HardwarePCFMain`: ref1/edge2, ref2/edge2, ref3/edge4
- `Fetch4Main`: ref1/edge2, ref2/edge2, ref3/edge4
Hash map (world / directional / point / spot in that order per row):
- ref3/edge2: `Main` `249381E6` / `672ADF7C` / `E2A2D415` / `EBC8DBE3`
- ref6/edge4: `Main` `B8857A1C` / `CE8D6B3C` / `3269C91D` / `37D49172`
- ref8/edge4: `Main` `98E900DB` / `C8D496E8` / `C6FC0E73` / `C88C9FFC`
- ref1/edge2: `HardwarePCFMain` `4A264616` / `EF8CADE3` / `55471107` / `830D7EF6`,
  `Fetch4Main` `C2EDD70C` / `6C82ADDA` / `3C0BBC0B` / `C43B9112`
- ref2/edge2: `HardwarePCFMain` `E2E7A8E5` / `C039A4C9` / `F66CEC26` / `87B6C65C`,
  `Fetch4Main` `FAEA5E11` / `AD5FF62F` / `1E6FE18E` / `32AE1342`
- ref3/edge4: `HardwarePCFMain` `DB504187` / `BB947580` / `A3373EE7` / `FD4404BE`,
  `Fetch4Main` `1D45ACD0` / `76FC14C4` / `28AC0339` / `92070D11`

Each replacement runs the same procedural 32-tap rotated PCF as the non-branching EE blobs
(procedural offsets from `ShadowBufferSize`, receiver bias/radius in `EE_ShadowParams`) instead
of the never-populated `EdgeSampleOffsets`/`RefiningSampleOffsets` arrays. **SM4 upgrade
(F-265, both `ShadowProjectionCommon_EE.usf` and `BranchingPCFCommon_EE.usf`):** the rotation
angle comes from an SM4 integer hash of the shadow-position bits (`asuint`/`imul`/`ushr`/`xor`)
instead of `frac(sin(dot(...)) * 43758.5453)` (one `sincos` left for the angle), and the second
golden-angle rotation uses precomputed cos/sin constants instead of a second `sincos` pair. `$Globals`
(including the unused legacy offset arrays), `PSOffsetConstants`, input signature and resource
bindings (`s0/t0` SceneColorTexture, `s1/t2` ShadowDepthTexture, `s2/t1` RandomAngleTexture)
match the cooked originals; `RandomAngleTexture` gets one harmless lookup (`<= 2` guard) so fxc
keeps it at the same slot. Only `EEParams` (cb3) is added.

## Uber post (all 7 permutations)
- `NTUberPostProcess_EE.usf` (`/E Main`, defines `USING_DOF={0,1}`, `LENS_GHOSTING={0,1}`):
  `240E4122` (0,0), `9A99F60D` (1,0), `7A00E706` (1,1), `2DC720C1` (0,1). The same four blobs
  are mirrored in `families/uberpost_dof{0,1}_ghost{0,1}.bin` for the RDEF-string family
  fallback (now restricted to single-`BlurredImage` NTUberPost layouts).
- `UberPostProcessBlendPixelShader_EE.usf` (legacy UE3 `UberPostProcessBlendPixelShader`,
  same EE tonemap/saturation/sharpen/dither additions): `2456F5EC`
  (`REFERENCE_DOF=1, SEPARATE_BLOOM=0`, SceneColor only), `132865AA` (`REFERENCE_DOF=0,
  SEPARATE_BLOOM=1`, SceneColor + BlurredImage + BlurredImageSeperateBloom), `52B3CDEE`
  (`REFERENCE_DOF=1, SEPARATE_BLOOM=1`, SceneColor + BlurredImageSeperateBloom). All 7 RDEFs
  match the cooked originals plus `EEParams` b3.
  **SM4 upgrade (F-267):** the dither is an SM4 integer pixel hash of `UV * EE_VisualParams1.yz`
  (`ftou`/`imul`/`ushr`/`xor`) instead of the float IGN `frac()` hash; `EE_Tonemap` uses uniform
  `[branch]` guards so the Uchimura curve/saturation work is skipped when the tonemap is disabled
  or strength is zero. The 4 NTU family blobs are mirrored copies of the rebuilt NTU blobs; they
  cannot be collapsed into one blob because each permutation has a different RDEF (dof/ghost
  resources and PSOffsetConstants presence) that must match the original shader.

## Bloom gather (all 6 permutations)
`DOFAndBloomGatherPixelShader_EE.usf` (`/D NUM_SAMPLES=16` or `4`):
- 16 samples: `4010CFB0` MainDOFAndBloom, `317239C8` MainDOFOnly, `EED4AC5C` MainBloomOnly
- 4 samples: `9D9A205C` MainDOFAndBloom, `6F517106` MainDOFOnly, `F985FE0E` MainBloomOnly

All 6 RDEFs match the cooked originals (`$Globals`, `PSOffsetConstants` where present, input
TEXCOORD0..7 for 16 / 0..1 for 4, resource bindings); only `EEParams` (cb3) is added. The
DOFOnly/BloomOnly entries get the same EE bloom controls through `MainShared` (the unused mask
side is folded out by fxc). **SM4 upgrade (F-267):** the per-sample bloom/Karis weighting ALU
sits behind a uniform `[branch] if (eeBloomStrength > 0.0f)` so a disabled bloom skips it
(DOFAndBloom's unrolled 16-sample loop has one uniform branch per chunk; BloomOnly hoists it);
the 16 sample UVs come from the vertex-shader TEXCOORD inputs, so there is no chunk-weight table
to move into a cbuffer.

## Motion blur (both variants)
`MotionBlurShader_EE.usf` + `MotionBlurCommon_EE.usf`, `/D NUM_SAMPLES=5`:
- `/E MainPixelShader` -> `55D5A193.bin`: full static+dynamic velocity, 15-tap HQ with cb2
  depth guard, MotionDebug in `EE_MotionParams0.w`.
- `/E MainPixelShaderDynamicVelocitiesOnly` -> `6B854481.bin`: keeps the original swapped RDEF
  (`t0` VelocityBuffer, `t1` SceneColorTexture, `s0` SceneColorTexture, `s1` VelocityBuffer,
  only `$Globals` + `EEParams`, input `TEXCOORD0.zw` only, no `PSOffsetConstants`). 15-tap HQ on
  dynamic velocities with strength/shutter/jitter/maxBlur and MotionDebug; no depth guard or
  ForceStatic because this variant has no cb2 binding.
- **SM4 upgrade (F-264):** both variants use an SM4 integer pixel hash for tap jitter
  (`EE_MotionJitter`: `ftou`/`imul`/`ushr`/`xor`) instead of the float IGN `frac()` hash, and a
  `[branch]` dynamic early-out (`Speed < 0.5 * texel length` -> center sample; the 15 taps use
  explicit `tex2Dlod`/`sample_l`, LOD 0). Static/tiny-motion pixels skip the 15 fetches instead
  of being predicated.

## Shadow-mask 3x3 denoise
`ee_shadow_blur_d3d10.hlsl` (in this folder): `/E Main` -> embedded `kD3D10ShadowBlurPS` in
`src/features/release/display/d3d10_visuals.inc` (1164 bytes; 4 bilinear taps at +/-0.5 texel
reproduce the 3x3 binomial [1 2 1]/4 x [1 2 1]/4 kernel of the earlier 9-tap version). Compile
command: `fxc /nologo /T ps_4_0 /E Main /Gec /Gfa /Fo <out.bin> src\shaders\sm4\ee_shadow_blur_d3d10.hlsl`.
The PS must declare an unused `float4 pos : SV_Position` input so its `TEXCOORD0` lands in
register `v1`, matching the overlay VS's `TEXCOORD0` output in `o1`. Without it DXVK feeds
UV (0,0) to the blur and the pass overwrites the whole shadow mask (F-258).

## Specular AA material map (893 blobs, F-268; superseded by the Wave 3 map below)

> **Note (2026-12-31):** this section describes the F-268 map (893 material blobs; 956 blobs total
> in `shaderinject10\ps`). It was superseded by the Wave 3 material/light bake (F-307; foliage
> backlight removed in F-374) described below: **2,210 material blobs, 2,273 blobs total** in the
> shipped 1.0.0 package. Kept as the design history of the Specular AA parameters.

Not compiled by `build_sm4_shaders.ps1`: these are captured from the engine's own D3D10
material-shader bake. `specaa_Material.usf` / `specaa_MaterialTemplate.usf` are the baked
sources.
- The Specular AA code lives in `GetMaterialPointLightTransfer` (PHONG + ANISOTROPIC), keeping
  the material texture read order (diffuse, diffuse power, specular color, specular power) so
  SM4 resource slots stay stock.
- **Live parameters (F-268):** the template declares
  `cbuffer EEParams : register(b4)` under `#if PIXELSHADER` with the 6 shared float4s plus
  `EE_SpecAAParams` (x = strength 0..1, y = variance scale; defaults `0.5` / `64.0` match the
  previous baked constants). It must be **b4, not b3**: `Material.usf` is also included by
  `VelocityShader` / `BasePassPixelShader` / `ModShadowMeshAttenuationPS` together with
  `GpuSkinVertexFactory.usf`, which declares `VSBoneConstants : register(b3)` even in pixel
  shader compiles; two cbuffers on bank 3 fail with `X4578: cbuffer bank 3 used more than once`
  during the bake. Pixel material shaders use only b0/b1/b2, so b4 is free. `display.asi`
  registers the material blobs as `EE_SpecAAParams` shaders and binds the EEParams buffer at
  PS slot 4 for them (post/shadow blobs stay on slot 3).
- The formula is still the DX9 Specular AA widening (`AAWidth = 1 + (P-1)/(1 + NormalVariance
  * VarianceScale)`, `lerp(P, min(P, AAWidth), SpecularStrength)`); only the constants became
  live uniforms. A more invasive Toksvig/covariance/diffuse-variance redesign was evaluated and
  left out because it changes the tuned look (see F-268 / playbook).

Recipe:
1. Rename `MonkeyGame\CookedPC\RefShaderCache-PC-D3D-SM4.upk` away and back up/delete the
   per-user `Documents\My Games\UnrealEngine3\MonkeyGame\Published\CookedPC\LocalShaderCache-PC-D3D-SM4.upk`;
   copy the modified `Material.usf` / `MaterialTemplate.usf` into `Engine\Shaders`; launch to the
   title screen (~6.5-9 min single-threaded bake) and copy the freshly written LocalShaderCache
   (`sm4_specaa_bake.py` does this and restores everything; the original-source capture from the
   parity pass is `sm4_capture\LocalShaderCache_original.upk`).
2. Extract DXBC blobs in file order from both caches (10,783 each) and join position-for-position
   (`analyze_sm4_specaa3.py`). Strip the added `cbuffer EEParams` block and its `cb4` resource
   line before comparing RDEF buffer/resource/input/output layouts; input `Used` flags are not
   compared.
3. Save as `shaderinject10\ps\<original FNV-1a hash>.bin`; remove old material blobs whose hash
   is no longer in the manifest; runtime never compiles shaders.
4. Restore the cooked cache, original `.usf` files and stock LocalShaderCache.
5. If the bake crashes, hook `d3dx10_41.dll!D3DX10CompileFromMemory` (via `hook::PatchIat` in a
   diagnostic `display.asi`) and log the error blob text; that is how X4578 was found.

Current pass (F-268): 10,783 blobs each side, 893 differing unique original hashes accepted:
870 with live `EEParams` (cb4) and 23 with only the harmless `SV_IsFrontFace` Used-flag /
codegen difference; 0 buffer/resource/input/output mismatches; 7 hashes from the previous
887-blob map became identical and were removed, 13 new `SV_IsFrontFace`-class diffs added;
`shaderinject10\ps` had 956 blobs total at F-268 (63 post/shadow/motion + 893 material; now 2,273 - see Wave 3 below).

## Wave 3 material/light extras (F-307; foliage backlight removed in F-374)

`wave3_Material.usf` / `wave3_MaterialTemplate.usf` are generated from the F-268
`specaa_*` sources (kept for history) and are the sources for the F-307 material-map bake,
re-baked in F-374 without the foliage backlight block.
They extend the `EEParams` b4 cbuffer to the full 10 float4s (160 bytes): fields 7 and 8 are
reserved placeholders occupying the shared shadow PCSS slots, and field 9 is
`EE_MaterialParams` at offset 144 (x = `SkinWrap`, y unused/always 0, z = `ReshadeLighting`,
w reserved). `EE_SpecAAParams.z` selects the Specular AA algorithm (0 = F-268 classic width
heuristic, 1 = Toksvig-style variance remap using RMS normal derivative energy and a sqrt
response). All live values are delivered by `display.asi` (`d3d10_visuals.inc`); defaults
0 / classic reproduce the F-268 look. Since F-308, `visuals.ini` keys `SkinWrapMode` and
`ReshadeLightingMode` select Classic (`0`, strengths 0) or Enhanced (`1`, strengths 0.65 / 0.55
from `src/include/visual_defaults.h`) in F10 Visuals > Material lighting (D3D10); no shader
bake is needed to change those strengths. The light additions live in
`GetMaterialPointLightTransfer`:
- **wrapped skin:** PHONG only; adds `DiffuseColor * (1.0, 0.88, 0.76) * max(wrap(N.L) - saturate(N.L), 0) * SkinWrap` (wrap = `saturate((N.L + 0.45) / 1.45)`), scaled by attenuation and shadow;
- **reshade sheen:** PHONG and ANISOTROPIC; adds `SpecularColor * (1 - saturate(N.V))^3 * saturate(N.L + 0.15) * 0.85 * ReshadeLighting`, scaled by attenuation and shadow.
- **Specular AA mode:** both PHONG and ANISOTROPIC lerp between the F-268 width heuristic and
  `1 + (P - 1) / sqrt(1 + sigma2 * max(P - 1, 0))` where `sigma2 = 0.5*(|dN/dx|^2 + |dN/dy|^2)*VarianceScale`.

**F-374 (2026-12-30): foliage backlight removed.** The PHONG foliage backlight extra
(`FoliageBacklight`, `EE_MaterialParams.y`) was removed entirely: its shader block was deleted
from both `wave3_*` sources, the material map was re-baked with the same recipe (`bake_wave3.py`:
title reached at 494 s, capture `LocalShaderCache_wave3.upk` 53,606,012 B `1C79CE69D334EF7E`;
`analyze_wave3.py`: 2210 unique original hashes accepted, 0 buffer/resource/IO mismatches,
2136 modified blobs changed, 74 ANISOTROPIC variants unchanged; manifest/validation overwritten),
installed to `shaderinject10\ps` (repo + live, 2273 blobs: 63 + 2210). The F-307 manifest and
validation are kept as `wave3_manifest_f307.txt` / `wave3_validation_f307.txt`. `display.asi`
always uploads 0 in `EE_MaterialParams.y`; the `FoliageBacklightMode` key and F10 combo are gone.

Bake recipe: same as F-268 (`bake_wave3.py` / `analyze_wave3.py` in
`research/artifacts/wave3-material-20261225/`): copy the `wave3_*` sources into `Engine\Shaders`,
rename `RefShaderCache-PC-D3D-SM4.upk` away, delete the per-user LocalShaderCache, launch to
the title screen (~8-11 min), capture `LocalShaderCache_wave3.upk`, restore every game/owner
file byte+mtime exact, then join against `LocalShaderCache_original.upk`, validate RDEF layouts
with the EEParams cbuffer stripped, write the new material blobs into `shaderinject10\ps` and
update the manifest/validation report.
