/* Enslaved Enhanced - D3D10 GTAO quarter-res depth-aware bilateral blur
   (F-299). Smooths the per-pixel rotation/jitter noise in the AO mask with
   a 5x5 Gaussian while preserving depth discontinuities. The input is the
   packed RGBA16F mask (R = AO visibility, G = linear view depth / 10000), so
   one texture load per tap supplies both AO and depth; the output keeps the
   same packed layout for the depth-aware upsample in the apply pass. */

#include "ee_gtao_common.hlsl"

Texture2D<float4> AOMaskTex : register(t0);

float4 BlurMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    int2 mp = int2(pos.xy);
    int2 asize = max(int2(EE_GTAO2.zw), int2(1, 1));
    float4 center = AOMaskTex.Load(int3(clamp(mp, int2(0, 0), asize - 1), 0));
    float wC = center.y * 10000.0;
    float depthTol = max(6.0, wC * 0.03);
    /* [1,2,2,2,1] instead of a Gaussian [1,4,6,4,1]: folded over the 4x4
       Bayer dither period every phase of the mask gets exactly weight 1/16
       per axis pair (offsets -2/+2 land on the same phase, so they together
       equal the weight of offsets -1, 0 and +1). A 1-4-6-4-1 kernel gives
       phases weights 2/16..6/16 and leaves a visible 16-pixel repeating
       grid; this kernel cancels any 4-periodic dither pattern on smooth
       surfaces. The temporal resolve cleans the remaining edge residual. */
    const float kWeight[5] = { 1.0, 2.0, 2.0, 2.0, 1.0 };
    float sum = 0.0;
    float weightSum = 0.0;
    [unroll]
    for (int oy = -2; oy <= 2; ++oy)
    {
        [unroll]
        for (int ox = -2; ox <= 2; ++ox)
        {
            int2 q = clamp(mp + int2(ox, oy), int2(0, 0), asize - 1);
            float4 tap = AOMaskTex.Load(int3(q, 0));
            float wq = tap.y * 10000.0;
            float diff = abs(wq - wC);
            if (diff > depthTol * 3.0)
                continue;
            float r = diff / depthTol;
            float spatial = kWeight[ox + 2] * kWeight[oy + 2];
            float wgt = spatial / (1.0 + r * r);
            sum += tap.x * wgt;
            weightSum += wgt;
        }
    }
    float ao = (weightSum > 1e-5) ? saturate(sum / weightSum) : 1.0;
    /* Keep the temporal accumulation count in B (unused by the apply
       pass except for GTAODebug=4) so the history count can be inspected
       on screen without another target. */
    return float4(ao, center.y, center.z, 1.0);
}
