/* Enslaved Enhanced - D3D10 HUD/holo overlay composite pixel shader.
   Samples the redirected overlay texture. gOverlayUvScale.x crops the vertical
   source range to the real output aspect when the engine's low-resolution HDR
   target is taller than the screen (e.g. 1280x1024 for a 1280x800 output; F-330).
   Compile: fxc /nologo /T ps_4_0 /E PSMain /Fo ee_overlay_composite_ps.cso ee_overlay_composite_ps.hlsl */
cbuffer EEOverlayCrop : register(b0)
{
    float4 gOverlayUvScale;
};

Texture2D overlayTex : register(t0);
SamplerState overlaySampler : register(s0);

float4 PSMain(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_Target
{
    return overlayTex.Sample(overlaySampler, float2(uv.x, uv.y * gOverlayUvScale.x));
}
