/* Enslaved Enhanced - native D3D10 post-AA (local-shape CMAA, 2 passes)
   Derived from Intel CMAA2 (Copyright (c) 2018, Intel Corporation;
   GameTechDev/CMAA2, Apache-2.0). Ported from the archived D3D9 source
   research/experiments/exp-030-shader-injection/shaders/archive/EECMAA.usf:
   edge detection (EdgePS) -> local shape blend (BlendPS). The engine's
   overlay full-screen VS supplies SV_Position + TEXCOORD0 (v0/v1). */

Texture2D<float4> SceneTexture : register(t0);
Texture2D<float4> EdgeTexture : register(t1);
SamplerState SceneSampler : register(s0);

cbuffer EEPostAAParams : register(b0)
{
    float4 EE_PostAATexelSize;   /* xy = 1/width, 1/height */
    float4 EE_PostAACmaaParams;  /* x threshold, y contrast, z blur */
};

#define CMAA_EDGE_THRESHOLD (EE_PostAACmaaParams.x)
#define CMAA_LOCAL_CONTRAST (EE_PostAACmaaParams.y)
#define CMAA_BLUR           (EE_PostAACmaaParams.z)

float EdgeDiff(float3 a, float3 b)
{
    const float3 weights = float3(0.299f, 0.587f, 0.114f);
    return dot(abs(a - b), weights);
}

float4 ComputeEdge(float3 e, float3 f, float3 h, float3 d, float3 b)
{
    return float4(EdgeDiff(e, f), EdgeDiff(e, h), EdgeDiff(e, d),
                  EdgeDiff(e, b));
}

float LocalContrast(float leftTop, float rightTop, float leftBottom,
                    float rightBottom)
{
    return max(max(max(rightTop, rightBottom), leftTop), leftBottom) *
           CMAA_LOCAL_CONTRAST;
}

float4 SimpleShapeBlend(float4 edges, float4 edgesLeft, float4 edgesRight,
                        float4 edgesTop, float4 edgesBottom)
{
    float fromRight = edges.r;
    float fromBelow = edges.g;
    float fromLeft  = edges.b;
    float fromAbove = edges.a;

    float blur = CMAA_BLUR;
    float edgeCount = dot(edges, float4(1.0f, 1.0f, 1.0f, 1.0f));
    float allAround = dot(edgesLeft.bga + edgesRight.rga + edgesTop.rba +
                          edgesBottom.rgb, float3(1.0f, 1.0f, 1.0f));

    /* Straight edges are not blurred; two parallel edges are not a corner. */
    if (edgeCount == 1.0f) {
        blur = 0.0f;
    }
    if (edgeCount == 2.0f) {
        blur *= (1.0f - fromBelow * fromAbove) *
                (1.0f - fromRight * fromLeft);
    }

    if (edgeCount == 2.0f) {
        blur *= 0.75f;
        const float k = 0.9f;
        fromRight += k * (edges.g * edgesTop.r * (1.0f - edgesLeft.g) +
                          edges.a * edgesBottom.r * (1.0f - edgesLeft.a));
        fromBelow += k * (edges.b * edgesRight.g * (1.0f - edgesTop.b) +
                          edges.r * edgesLeft.g * (1.0f - edgesTop.r));
        fromLeft += k * (edges.a * edgesBottom.b * (1.0f - edgesRight.a) +
                         edges.g * edgesTop.b * (1.0f - edgesRight.g));
        fromAbove += k * (edges.r * edgesLeft.a * (1.0f - edgesBottom.r) +
                          edges.b * edgesRight.a * (1.0f - edgesBottom.b));
    }

    blur *= saturate(1.30f - allAround / 10.0f);
    return float4(fromLeft, fromAbove, fromRight, fromBelow) * blur;
}

float4 EdgePS(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float2 t = EE_PostAATexelSize.xy;
    float3 a = SceneTexture.Sample(SceneSampler, uv + float2(-t.x, -t.y)).rgb;
    float3 b = SceneTexture.Sample(SceneSampler, uv + float2(0.0f, -t.y)).rgb;
    float3 c = SceneTexture.Sample(SceneSampler, uv + float2(t.x, -t.y)).rgb;
    float3 d = SceneTexture.Sample(SceneSampler, uv + float2(-t.x, 0.0f)).rgb;
    float3 e = SceneTexture.Sample(SceneSampler, uv).rgb;
    float3 f = SceneTexture.Sample(SceneSampler, uv + float2(t.x, 0.0f)).rgb;
    float3 g = SceneTexture.Sample(SceneSampler, uv + float2(-t.x, t.y)).rgb;
    float3 h = SceneTexture.Sample(SceneSampler, uv + float2(0.0f, t.y)).rgb;
    float3 i = SceneTexture.Sample(SceneSampler, uv + float2(t.x, t.y)).rgb;

    float4 edges = ComputeEdge(e, f, h, d, b);

    float ab = EdgeDiff(a, b);
    float bc = EdgeDiff(b, c);
    float de = EdgeDiff(d, e);
    float gh = EdgeDiff(g, h);
    float hi = EdgeDiff(h, i);

    float4 localContrast;
    localContrast.x = LocalContrast(de, edges.y, gh, hi);
    localContrast.z = LocalContrast(ab, bc, de, edges.y);

    float ad = EdgeDiff(a, d);
    float be = EdgeDiff(b, e);
    float dg = EdgeDiff(d, g);
    float cf = EdgeDiff(c, f);
    float fi = EdgeDiff(f, i);

    localContrast.y = LocalContrast(be, cf, edges.x, fi);
    localContrast.w = LocalContrast(ad, be, dg, edges.x);

    edges -= localContrast;
    return (edges > CMAA_EDGE_THRESHOLD) ? float4(1.0f, 1.0f, 1.0f, 1.0f)
                                         : float4(0.0f, 0.0f, 0.0f, 0.0f);
}

float4 BlendPS(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float2 t = EE_PostAATexelSize.xy;
    float4 edges = EdgeTexture.Sample(SceneSampler, uv);
    float4 edgesLeft = EdgeTexture.Sample(SceneSampler, uv + float2(-t.x, 0.0f));
    float4 edgesRight = EdgeTexture.Sample(SceneSampler, uv + float2(t.x, 0.0f));
    float4 edgesTop = EdgeTexture.Sample(SceneSampler, uv + float2(0.0f, -t.y));
    float4 edgesBottom = EdgeTexture.Sample(SceneSampler, uv + float2(0.0f, t.y));

    float4 weights = SimpleShapeBlend(edges, edgesLeft, edgesRight, edgesTop,
                                      edgesBottom);
    float weightSum = dot(weights, float4(1.0f, 1.0f, 1.0f, 1.0f));
    /* Dense texture/speckle edge patterns can make the corner weights sum
       above 1; a negative center weight rings (dark halos / pixelated
       outlines) on sharp 4K textures. Normalize so the center stays >= 0. */
    if (weightSum > 1.0f) {
        weights *= (1.0f / weightSum);
        weightSum = 1.0f;
    }
    float centerWeight = 1.0f - weightSum;

    float3 center = SceneTexture.Sample(SceneSampler, uv).rgb;
    float3 left = SceneTexture.Sample(SceneSampler, uv + float2(-t.x, 0.0f)).rgb;
    float3 right = SceneTexture.Sample(SceneSampler, uv + float2(t.x, 0.0f)).rgb;
    float3 top = SceneTexture.Sample(SceneSampler, uv + float2(0.0f, -t.y)).rgb;
    float3 bottom = SceneTexture.Sample(SceneSampler, uv + float2(0.0f, t.y)).rgb;

    float3 result = center * centerWeight + left * weights.x +
                    top * weights.y + right * weights.z + bottom * weights.w;
    return float4(result, 1.0f);
}
