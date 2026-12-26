/* Enslaved Enhanced - D3D10 GTAO quarter-res edge-aware 5x5 denoise (F-299, F-319).
   Replaces the depth-only [1,2,2,2,1] bilateral blur with XeGTAO's 5x5
   edge-aware denoise (packed-edge equivalent) adapted to ps_4_0: per-pixel
   LRTB edge weights are derived on the fly from the 5x5 packed depth grid
   (one RGBA16F load supplies AO, depth W/10000 and temporal count), then
   symmetrised against the neighbours' edge weights, softened by the
   leak term, and combined with 0.85-weighted corner terms and the XeGTAO
   DenoiseBlurBeta sharp centre weight 1.2. The edge denominator uses the
   quarter-res grid spacing (~4 full-res pixels) so a slope has the same edge
   weight it would have at full resolution. Output keeps the packed
   RGBA16F layout for the depth-aware upsample in the apply pass.

   Edge weighting/denoise formula adapted from XeGTAO
   (https://github.com/GameTechDev/XeGTAO), Copyright (C) 2016-2021 Intel
   Corporation, MIT License (full notice in ee_gtao_common.hlsl). */

#include "ee_gtao_common.hlsl"

Texture2D<float4> AOMaskTex : register(t0);

float4 BlurMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    int2 mp = int2(pos.xy);
    int2 asize = max(int2(EE_GTAO2.zw), int2(1, 1));
    int2 dsize = max(int2(EE_GTAO2.xy), int2(1, 1));
    float spacingX = float(dsize.x) / max(float(asize.x), 1.0);
    float spacingY = float(dsize.y) / max(float(asize.y), 1.0);

    float aoGrid[5][5];
    float zGrid[5][5];
    float countC = 0.0;
    float depthC = 0.0;
    [unroll]
    for (int gy = 0; gy < 5; ++gy)
    {
        [unroll]
        for (int gx = 0; gx < 5; ++gx)
        {
            int2 q = clamp(mp + int2(gx - 2, gy - 2),
                           int2(0, 0), asize - 1);
            float4 tap = AOMaskTex.Load(int3(q, 0));
            aoGrid[gy][gx] = tap.x;
            zGrid[gy][gx] = tap.y * 10000.0;
            if (gx == 2 && gy == 2)
            {
                depthC = tap.y;
                countC = tap.z;
            }
        }
    }

    /* LRTB edge weights for the centre and its four cardinal neighbours
       (all their depth taps lie inside the 5x5 grid). */
    float4 eC = GTAOEdgeWeights(zGrid[2][2], zGrid[2][1], zGrid[2][3],
                                zGrid[1][2], zGrid[3][2],
                                spacingX, spacingY);
    float4 eL = GTAOEdgeWeights(zGrid[2][1], zGrid[2][0], zGrid[2][2],
                                zGrid[1][1], zGrid[3][1],
                                spacingX, spacingY);
    float4 eR = GTAOEdgeWeights(zGrid[2][3], zGrid[2][2], zGrid[2][4],
                                zGrid[1][3], zGrid[3][3],
                                spacingX, spacingY);
    float4 eT = GTAOEdgeWeights(zGrid[1][2], zGrid[1][1], zGrid[1][3],
                                zGrid[0][2], zGrid[2][2],
                                spacingX, spacingY);
    float4 eB = GTAOEdgeWeights(zGrid[3][2], zGrid[3][1], zGrid[3][3],
                                zGrid[2][2], zGrid[4][2],
                                spacingX, spacingY);

    /* Edge symmetrisation: a left edge on the right pixel must agree with
       the right edge on the left pixel, etc. */
    eC *= float4(eL.y, eR.x, eT.w, eB.z);

    /* Leak term: when three or four edges are present the pixel is nearly
       isolated, so allow a little AO to leak from neighbours (reduces
       spatial/temporal aliasing). */
    float edginess = (saturate(4.0 - 2.5 - dot(eC, float4(1, 1, 1, 1))) /
                     (4.0 - 2.5)) * 0.5;
    eC = saturate(eC + edginess);

    const float diagWeight = 0.85 * 0.5;
    float wTL = diagWeight * (eC.x * eL.z + eC.z * eT.x);
    float wTR = diagWeight * (eC.z * eT.y + eC.y * eR.z);
    float wBL = diagWeight * (eC.w * eB.x + eC.x * eL.w);
    float wBR = diagWeight * (eC.y * eR.w + eC.w * eB.y);

    /* XeGTAO DenoiseBlurBeta (sharp / 1 pass): 1.2 centre weight. */
    const float blurAmount = 1.2;
    float sumWeight = blurAmount;
    float sum = aoGrid[2][2] * sumWeight;
    sum += aoGrid[2][1] * eC.x; sumWeight += eC.x;
    sum += aoGrid[2][3] * eC.y; sumWeight += eC.y;
    sum += aoGrid[1][2] * eC.z; sumWeight += eC.z;
    sum += aoGrid[3][2] * eC.w; sumWeight += eC.w;
    sum += aoGrid[1][1] * wTL; sumWeight += wTL;
    sum += aoGrid[1][3] * wTR; sumWeight += wTR;
    sum += aoGrid[3][1] * wBL; sumWeight += wBL;
    sum += aoGrid[3][3] * wBR; sumWeight += wBR;

    float ao = (sumWeight > 1e-5) ? saturate(sum / sumWeight) : 1.0;
    /* Keep the temporal accumulation count in B (GTAODebug=4) and the packed
       depth in G; A is unused. */
    return float4(ao, depthC, countC, 1.0);
}
