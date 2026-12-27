/* Reversed-Z twin of Enslaved's DownsampleDepthPixelShader (original FNV-1a
   hash EC8025A5). The engine renders this full-screen pass into its half-res
   occlusion-query depth target, reconstructing device depth from the scene
   colour alpha channel (1/W) with the stock projection constants. Under
   reversed-Z the occlusion-query boxes are projected reversed and the depth
   test is mirrored to GREATER_EQUAL, so the downsampled depth must be stored
   as 1 - depth. Same constant buffer layout, samplers and semantics as the
   engine shader; only the final depth is inverted. */

Texture2D SceneColorTexture : register(t0);
SamplerState SceneColorSampler : register(s0);

/* Implicit $Globals (b0) layout matches the engine pass exactly. */
float4x4 OccludableBeamScreenToLightMatrix;
float2 ProjectionScaleBias;
float4 SourceTexelOffsets01;
float4 SourceTexelOffsets23;

cbuffer PSOffsetConstants : register(b2)
{
    float4 ScreenPositionScaleBias;
    float4 MinZ_MaxZRatio;
};

float ConvertFromDeviceZ(float DeviceZ)
{
    return 1.0 / (DeviceZ * MinZ_MaxZRatio.z - MinZ_MaxZRatio.w);
}

float CalcSceneDepth(float2 ScreenUV)
{
    float alpha = SceneColorTexture.SampleLevel(SceneColorSampler, ScreenUV, 0).a;
    return ConvertFromDeviceZ(min(alpha, 65503.0));
}

void Main(
    float2 InUV : TEXCOORD0,
    out float OutDepth : SV_Depth,
    out float4 OutColor : SV_Target0)
{
    float ViewSpaceZ0 = CalcSceneDepth(InUV + SourceTexelOffsets01.xy);
    float ViewSpaceZ1 = CalcSceneDepth(InUV + SourceTexelOffsets01.zw);
    float ViewSpaceZ2 = CalcSceneDepth(InUV + SourceTexelOffsets23.xy);
    float ViewSpaceZ3 = CalcSceneDepth(InUV + SourceTexelOffsets23.zw);
    float FurthestDepth = max(max(ViewSpaceZ0, ViewSpaceZ1),
                              max(ViewSpaceZ2, ViewSpaceZ3));
    float StandardDepth =
        (FurthestDepth * ProjectionScaleBias.x + ProjectionScaleBias.y) /
        FurthestDepth;
    OutDepth = 1.0 - StandardDepth;
    OutColor = 0;
}
