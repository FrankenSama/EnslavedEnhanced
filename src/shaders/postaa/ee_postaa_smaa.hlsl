/* Enslaved Enhanced - native D3D10 post-AA: SMAA 1x (luma edges)
   Uses the MIT-licensed SMAA reference shader by Jorge Jimenez et al.
   (https://github.com/iryoku/smaa, src/third_party/smaa/LICENSE.txt).
   Three passes: edge detection -> blending weight calculation ->
   neighborhood blending. Applies SMAA_PRESET_HIGH. The engine's overlay
   full-screen VS supplies SV_Position (v0) + TEXCOORD0 (v1). */

#define SMAA_HLSL_4 1
#define SMAA_PRESET_HIGH 1
#define SMAA_INCLUDE_VS 0
#define SMAA_INCLUDE_PS 1

cbuffer EESMAAParams : register(b0)
{
    float4 SMAA_RT_METRICS; /* xy = 1/width, 1/height, zw = width, height */
};

Texture2D<float4> colorTex  : register(t0);
Texture2D<float4> edgesTex  : register(t1);
Texture2D<float4> blendTex  : register(t2);
Texture2D<float4> areaTex   : register(t3);
Texture2D<float4> searchTex : register(t4);

#include "SMAA.hlsl"

float4 EE_SMAA_EdgePS(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float4 offset[3];
    offset[0] = mad(SMAA_RT_METRICS.xyxy, float4(-1.0, 0.0, 0.0, -1.0), uv.xyxy);
    offset[1] = mad(SMAA_RT_METRICS.xyxy, float4( 1.0, 0.0, 0.0,  1.0), uv.xyxy);
    offset[2] = mad(SMAA_RT_METRICS.xyxy, float4(-2.0, 0.0, 0.0, -2.0), uv.xyxy);
    float2 edges = SMAALumaEdgeDetectionPS(uv, offset, colorTex);
    return float4(edges, 0.0, 0.0);
}

float4 EE_SMAA_WeightPS(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float2 pixcoord = uv * SMAA_RT_METRICS.zw;
    float4 offset[3];
    offset[0] = mad(SMAA_RT_METRICS.xyxy, float4(-0.25, -0.125, 1.25, -0.125), uv.xyxy);
    offset[1] = mad(SMAA_RT_METRICS.xyxy, float4(-0.125, -0.25, -0.125, 1.25), uv.xyxy);
    offset[2] = mad(SMAA_RT_METRICS.xxyy,
                    float4(-2.0, 2.0, -2.0, 2.0) * float(SMAA_MAX_SEARCH_STEPS),
                    float4(offset[0].xz, offset[1].yw));
    return SMAABlendingWeightCalculationPS(uv, pixcoord, offset, edgesTex, areaTex,
                                           searchTex, float4(0.0, 0.0, 0.0, 0.0));
}

float4 EE_SMAA_NeighborhoodPS(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float4 offset = mad(SMAA_RT_METRICS.xyxy, float4(1.0, 0.0, 0.0, 1.0), uv.xyxy);
    return SMAANeighborhoodBlendingPS(uv, offset, colorTex, blendTex);
}
