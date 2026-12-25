/* Enslaved Enhanced - D3D10 GTAO full-res HDR apply (F-299).
   Runs at the pre-clear hook before the engine's post chain. Instead of
   copying the HDR target and reading/writing it in a shader (which cost
   ~4 ms at 4K), this pass outputs only the AO shade (or a debug value) and
   multiplies it into the engine HDR target with alpha-preserving
   multiplicative blending (SrcBlend = DEST_COLOR, DestBlend = ZERO; alpha
   ZERO / ONE keeps the engine's 1/W depth encoding in alpha untouched for
   DOF/motion blur). The blurred quarter-res AO mask packs AO and linear view
   depth (RGBA16F R/G), so the depth-aware 4-tap bilinear upsample needs only
   the packed mask loads plus one centre depth load per pixel. Debug views:
   1 occlusion map, 2 linear depth, 3 view-space normals, 4 temporal
   accumulation count (0..16). */

#include "ee_gtao_common.hlsl"

Texture2D<float4> AOMaskTex    : register(t0);
Texture2D<float>  SceneDepthTex : register(t1);

float GTAOApplyLinearize(float d)
{
    return EE_GTAO3.x / max(EE_GTAO3.y - d, 1e-5);
}

float3 GTAOApplyViewPos(int2 sp, float d)
{
    float W = GTAOApplyLinearize(d);
    float2 dsize = max(EE_GTAO2.xy, float2(1.0, 1.0));
    float2 uv = (float2(sp) + 0.5) / dsize;
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    return float3(ndc.x * W / EE_GTAO3.z, ndc.y * W / EE_GTAO3.w, W);
}

float4 ApplyMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    int2 ip = int2(pos.xy);
    int2 dsize = max(int2(EE_GTAO2.xy), int2(1, 1));
    int2 asize = max(int2(EE_GTAO2.zw), int2(1, 1));
    int2 dip = clamp(ip, int2(0, 0), dsize - 1);
    float dC = SceneDepthTex.Load(int3(dip, 0));
    int debugMode = (int)(EE_GTAO1.z + 0.5);

    if (debugMode == 4)
    {
        /* Temporal accumulation count (white = converged at 16 samples,
           dark = fresh/disoccluded); read from the blurred mask's B. */
        int2 mq = clamp(int2(uv * EE_GTAO2.zw), int2(0, 0), asize - 1);
        float cnt = AOMaskTex.Load(int3(mq, 0)).z;
        float v = saturate(cnt / 16.0);
        return float4(v, v, v, 1.0);
    }

    if (debugMode != 3 && debugMode != 2)
    {
        float wC = (dC < 0.9995) ? GTAOApplyLinearize(dC) : 1e9;
        float ao = 1.0;
        if (dC < 0.9995)
        {
            /* Depth-aware bilinear upsample of the blurred quarter-res mask. */
            float2 mc = uv * EE_GTAO2.zw - 0.5;
            int2 m0 = int2(floor(mc));
            float2 f = mc - floor(mc);
            float depthTol = max(8.0, wC * 0.04);
            float sum = 0.0;
            float weightSum = 0.0;
            [unroll]
            for (int iy = 0; iy < 2; ++iy)
            {
                [unroll]
                for (int ix = 0; ix < 2; ++ix)
                {
                    int2 q = clamp(m0 + int2(ix, iy), int2(0, 0), asize - 1);
                    float bw = (ix == 0 ? 1.0 - f.x : f.x) * (iy == 0 ? 1.0 - f.y : f.y);
                    float4 tap = AOMaskTex.Load(int3(q, 0));
                    float wq = tap.y * 10000.0;
                    float diff = abs(wq - wC);
                    /* No hard rejection: when every tap of the 2x2 footprint
                       belongs to another surface (silhouettes, where the
                       quarter-res depth sample aliases), the closest-depth
                       tap still wins instead of the pixel snapping to AO = 1,
                       which flickered at character outlines. */
                    float r = diff / depthTol;
                    float wgt = (bw + 0.02) / (0.05 + r * r);
                    sum += tap.x * wgt;
                    weightSum += wgt;
                }
            }
            if (weightSum > 1e-5)
                ao = sum / weightSum;
        }
        if (debugMode == 1)
        {
            /* Occlusion view (black = unoccluded, bright = occluded), kept
               in the tonemap's low range. */
            float v = saturate(1.0 - saturate(ao)) * 0.25;
            return float4(v, v, v, 1.0);
        }
        if (dC >= 0.9995)
            return float4(1.0, 1.0, 1.0, 1.0);
        float fadeStart = EE_GTAO4.x;
        float fadeEnd = max(EE_GTAO4.y, fadeStart + 1.0);
        float distanceFade = 1.0 - smoothstep(fadeStart, fadeEnd, wC);
        ao = lerp(1.0, saturate(ao), distanceFade);
        float strength = max(EE_GTAO0.z, 0.0);
        float shade = saturate(1.0 - (1.0 - ao) * strength);
        return float4(shade, shade, shade, 1.0);
    }

    if (debugMode == 2)
    {
        if (dC >= 0.9995)
            return float4(1.0, 1.0, 1.0, 1.0);
        float w = GTAOApplyLinearize(dC);
        float dv = saturate(w / 8000.0);
        return float4(dv, dv, dv, 1.0);
    }

    /* debugMode == 3: view-space normals. */
    if (dC >= 0.9995)
        return float4(0.0, 0.0, 0.0, 1.0);
    float wC = GTAOApplyLinearize(dC);
    float3 P = GTAOApplyViewPos(dip, dC);
    int2 dpL = max(dip - int2(2, 0), int2(0, 0));
    int2 dpR = min(dip + int2(2, 0), dsize - 1);
    int2 dpU = max(dip - int2(0, 2), int2(0, 0));
    int2 dpD = min(dip + int2(0, 2), dsize - 1);
    float dL = SceneDepthTex.Load(int3(dpL, 0));
    float dR = SceneDepthTex.Load(int3(dpR, 0));
    float dU = SceneDepthTex.Load(int3(dpU, 0));
    float dD = SceneDepthTex.Load(int3(dpD, 0));
    bool farL = dL >= 0.9995, farR = dR >= 0.9995;
    bool farU = dU >= 0.9995, farD = dD >= 0.9995;
    float wL = farL ? 1e9 : GTAOApplyLinearize(dL);
    float wR = farR ? 1e9 : GTAOApplyLinearize(dR);
    float wU = farU ? 1e9 : GTAOApplyLinearize(dU);
    float wD = farD ? 1e9 : GTAOApplyLinearize(dD);
    float edgeTol = max(4.0, wC * 0.12);
    float3 dX = float3(0.0, 0.0, 0.0);
    bool okX = false;
    if (!farR && (!farL || abs(wR - wC) <= abs(wL - wC)))
    {
        if (abs(wR - wC) <= edgeTol) { dX = GTAOApplyViewPos(dpR, dR) - P; okX = true; }
    }
    else if (!farL)
    {
        if (abs(wL - wC) <= edgeTol) { dX = P - GTAOApplyViewPos(dpL, dL); okX = true; }
    }
    float3 dY = float3(0.0, 0.0, 0.0);
    bool okY = false;
    if (!farU && (!farD || abs(wU - wC) <= abs(wD - wC)))
    {
        if (abs(wU - wC) <= edgeTol) { dY = GTAOApplyViewPos(dpU, dU) - P; okY = true; }
    }
    else if (!farD)
    {
        if (abs(wD - wC) <= edgeTol) { dY = P - GTAOApplyViewPos(dpD, dD); okY = true; }
    }
    if (!okX || !okY) return float4(0.0, 0.0, 0.0, 1.0);
    float3 nraw = cross(dY, dX);
    if (dot(nraw, nraw) < 1e-12) return float4(0.0, 0.0, 0.0, 1.0);
    float3 N = normalize(nraw);
    if (dot(N, -P) < 0.0) N = -N;
    return float4(N * 0.5 + 0.5, 1.0);
}
