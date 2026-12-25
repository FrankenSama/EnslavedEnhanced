Texture2D<float4> MaskTexture : register(t0);
SamplerState MaskSampler : register(s0);
cbuffer EEBlurParams : register(b0)
{
    float4 EE_BlurParams; /* xy = 1/width, 1/height */
};
float4 Main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float2 t = EE_BlurParams.xy * 0.5f;
    float4 sum = MaskTexture.Sample(MaskSampler, uv + float2(-t.x, -t.y));
    sum += MaskTexture.Sample(MaskSampler, uv + float2(t.x, -t.y));
    sum += MaskTexture.Sample(MaskSampler, uv + float2(-t.x, t.y));
    sum += MaskTexture.Sample(MaskSampler, uv + float2(t.x, t.y));
    return sum * 0.25f;
}
