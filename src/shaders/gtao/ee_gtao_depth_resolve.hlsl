/* Enslaved Enhanced - D3D10 GTAO MSAA depth resolve (F-322).
   The engine's MSAA scene depth is multisampled (D24S8, Nx). The existing
   GTAO passes sample single-sample depth with Texture2D.Load, so for MSAA
   scenes this pass reads the raw multisampled depth with Texture2DMS and
   writes a full-res single-sample R32F device-depth texture that the mask,
   temporal, blur and apply passes use unchanged.

   ps_4_0 requires a sized Texture2DMS<T, SAMPLE_COUNT> and literal sample
   indices, so rebuild.ps1 compiles three variants (SAMPLE_COUNT=2/4/8).
   Sample 0 is resolved (the same depth sample the AO history/apply logic is
   tuned on; min/mean-linear depth probes gave visually identical AO maps at
   ~3x the depth loads). */

#include "ee_gtao_common.hlsl"

#ifndef SAMPLE_COUNT
#define SAMPLE_COUNT 4
#endif

Texture2DMS<float, SAMPLE_COUNT> SceneDepthMS : register(t0);

float4 ResolveMain(float4 pos : SV_Position) : SV_Target
{
    float d = SceneDepthMS.Load(int2(pos.xy), 0);
    return float4(d, d, d, 1.0);
}
