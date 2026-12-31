/* ---------------------------------------------------------------------------
   Enslaved Enhanced - D3D10 HUD overlay colour-blind tint pass (F-354)

   Full-screen triangle VS + PS used by CompositeD3D10Overlay instead of the
   stock overlay VS/PS when a colour-blind preset is active. Samples the
   redirected HUD/holo overlay texture and applies a 3x3 luma-preserving hue
   rotation (rows sum to 1, so white and grey are untouched). Alpha is passed
   through unchanged so the existing ONE / INV_SRC_ALPHA composite blend keeps
   working on the premultiplied overlay.

   Rebuild the byte arrays in d3d10_overlay_tint_data.inc with
   rebuild.ps1 in this folder.
   --------------------------------------------------------------------------- */
cbuffer EEColorTint : register(b0)
{
    float4 gTintRow0;
    float4 gTintRow1;
    float4 gTintRow2;
    float4 gTintParams;
};

Texture2D gOverlayTex : register(t0);
SamplerState gOverlaySamp : register(s0);

struct EEOverlayVSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

EEOverlayVSOut EE_OverlayTintVS(uint vertexId : SV_VertexID)
{
    EEOverlayVSOut o;
    const float2 uv = float2((vertexId << 1) & 2, vertexId & 2);
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = uv;
    return o;
}

float4 EE_OverlayTintPS(EEOverlayVSOut i) : SV_Target
{
    /* gTintParams.x is the vertical source crop (1 = full overlay; <1 samples
       the top rows only, matching the real output aspect at low resolutions). */
    const float4 c = gOverlayTex.Sample(gOverlaySamp,
                                        float2(i.uv.x, i.uv.y * gTintParams.x));
    float3 rgb;
    rgb.x = dot(c.rgb, gTintRow0.xyz);
    rgb.y = dot(c.rgb, gTintRow1.xyz);
    rgb.z = dot(c.rgb, gTintRow2.xyz);
    rgb = saturate(rgb);
    return float4(rgb, c.a);
}
