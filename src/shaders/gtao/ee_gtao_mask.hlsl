/* Enslaved Enhanced - D3D10 GTAO quarter-resolution AO mask (F-299).
   Ground-truth ambient occlusion (Jimenez et al. 2016, Algorithm 1) from
   raw R24 scene depth. Work is done in view space: with the projection
   scales captured from the main ViewProjection, a full-res depth texel maps
   to view-space position (ndc.x * W / projX, ndc.y * W / projY, W) where
   W = linearA / (linearB - deviceZ). For each slice around the view vector
   we search the two horizon cosines along the screen-space direction, project
   the surface normal into the slice plane and integrate the cosine-weighted
   visibility analytically. Per-pixel rotation randomizes the slice angles;
   the depth-aware blur pass removes the residual noise.

   Output is packed RGBA16F: R = AO visibility (1 unoccluded, 0 occluded),
   G = linear view depth W / 10000 (used by the blur/upsample depth checks),
   removing the separate depth loads from the later passes. */

#include "ee_gtao_common.hlsl"

Texture2D<float> SceneDepthTex : register(t0);
Texture2D<float4> HistTex : register(t1);

float3 GTAOViewPos(int2 sp, float d)
{
    float W = EE_GTAO3.x / max(EE_GTAO3.y - d, 1e-5);
    float2 dsize = max(EE_GTAO2.xy, float2(1.0, 1.0));
    float2 uv = (float2(sp) + 0.5) / dsize;
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    return float3(ndc.x * W / EE_GTAO3.z, ndc.y * W / EE_GTAO3.w, W);
}

float GTAOLinearize(float d)
{
    return EE_GTAO3.x / max(EE_GTAO3.y - d, 1e-5);
}

/* Fast acos approximation (max error ~1e-3 rad) to keep the 8-slice
   integral light on shader ALU; uses the sqrt(1-|x|) polynomial for |x|. */
float GTAOFastAcos(float x)
{
    float ax = saturate(abs(x));
    float r = sqrt(1.0 - ax) * (1.5707288 - ax * (0.2121144 -
              ax * (0.0742610 - 0.0187293 * ax)));
    return (x < 0.0) ? (3.14159265 - r) : r;
}

float4 MaskUnoccluded(float wC)
{
    return float4(1.0, saturate(wC / 10000.0), 0.0, 1.0);
}

float4 MaskMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    int2 dsize = max(int2(EE_GTAO2.xy), int2(1, 1));
    int2 asize = max(int2(EE_GTAO2.zw), int2(1, 1));
    int2 mp = int2(pos.xy);
    /* Freeze the spatial noise pattern while the temporal history is empty
       or very short (cut recovery, moving objects, newly disoccluded areas):
       rotating the dither every frame on pixels that cannot accumulate turns
       into per-frame flicker. Once the history has a few frames, rotate as
       usual so the temporal resolve averages fresh sample sets. */
    float histCount = 0.0;
    if (EE_GTAO4.z >= 0.5)
    {
        histCount = HistTex.Load(int3(clamp(mp, int2(0, 0), asize - 1), 0)).z;
    }
    float phaseShift = (histCount >= 3.5) ? EE_GTAO4.w : 0.0;
    int2 dp = int2((float(mp.x) + 0.5) * float(dsize.x) / max(float(asize.x), 1.0),
                   (float(mp.y) + 0.5) * float(dsize.y) / max(float(asize.y), 1.0));
    dp = clamp(dp, int2(0, 0), dsize - 1);
    float dC = SceneDepthTex.Load(int3(dp, 0));
    if (dC >= 0.9995)
        return float4(1.0, 1.0, 0.0, 1.0);
    float wC = GTAOLinearize(dC);

    /* Far fade: AO is a local effect; keep distant geometry clean. */
    float fadeStart = EE_GTAO4.x;
    float fadeEnd = max(EE_GTAO4.y, fadeStart + 1.0);
    float distanceFade = 1.0 - smoothstep(fadeStart, fadeEnd, wC);
    if (distanceFade <= 0.0)
        return MaskUnoccluded(wC);

    float3 P = GTAOViewPos(dp, dC);

    /* World-space AO radius projected to full-res pixels (square pixels:
       vertical projection scale works for both axes). */
    float pixelScale = 0.5 * float(dsize.y) * EE_GTAO3.w;
    float radiusCm = max(EE_GTAO0.x, 1.0);
    float radiusPx = radiusCm * pixelScale / max(wC, 1.0);
    float maxRadiusPx = max(EE_GTAO1.y, 0.05) * float(dsize.y);
    radiusPx = min(radiusPx, maxRadiusPx);
    if (radiusPx < 2.0)
        return MaskUnoccluded(wC);

    /* View-space normal from +/-2 full-res texels, closer side per axis,
       depth-jump edge rejection. */
    const int kStep = 2;
    int2 dpL = max(dp - int2(kStep, 0), int2(0, 0));
    int2 dpR = min(dp + int2(kStep, 0), dsize - 1);
    int2 dpU = max(dp - int2(0, kStep), int2(0, 0));
    int2 dpD = min(dp + int2(0, kStep), dsize - 1);
    float dL = SceneDepthTex.Load(int3(dpL, 0));
    float dR = SceneDepthTex.Load(int3(dpR, 0));
    float dU = SceneDepthTex.Load(int3(dpU, 0));
    float dD = SceneDepthTex.Load(int3(dpD, 0));
    bool farL = dL >= 0.9995, farR = dR >= 0.9995;
    bool farU = dU >= 0.9995, farD = dD >= 0.9995;
    float wL = farL ? 1e9 : GTAOLinearize(dL);
    float wR = farR ? 1e9 : GTAOLinearize(dR);
    float wU = farU ? 1e9 : GTAOLinearize(dU);
    float wD = farD ? 1e9 : GTAOLinearize(dD);
    float edgeTol = max(4.0, wC * 0.12);
    float3 dX = float3(0.0, 0.0, 0.0);
    bool okX = false;
    if (!farR && (!farL || abs(wR - wC) <= abs(wL - wC)))
    {
        if (abs(wR - wC) <= edgeTol)
        {
            dX = GTAOViewPos(dpR, dR) - P;
            okX = true;
        }
    }
    else if (!farL)
    {
        if (abs(wL - wC) <= edgeTol)
        {
            dX = P - GTAOViewPos(dpL, dL);
            okX = true;
        }
    }
    float3 dY = float3(0.0, 0.0, 0.0);
    bool okY = false;
    if (!farU && (!farD || abs(wU - wC) <= abs(wD - wC)))
    {
        if (abs(wU - wC) <= edgeTol)
        {
            dY = GTAOViewPos(dpU, dU) - P;
            okY = true;
        }
    }
    else if (!farD)
    {
        if (abs(wD - wC) <= edgeTol)
        {
            dY = P - GTAOViewPos(dpD, dD);
            okY = true;
        }
    }
    if (!okX || !okY)
        return MaskUnoccluded(wC);
    float3 nraw = cross(dY, dX);
    if (dot(nraw, nraw) < 1e-12)
        return MaskUnoccluded(wC);
    float3 N = normalize(nraw);
    if (dot(N, -P) < 0.0)
        N = -N;

    int steps = clamp((int)(EE_GTAO0.w + 0.5), 2, 16);
    int slices = clamp((int)(EE_GTAO1.x + 0.5), 2, 8);
    float bias = max(EE_GTAO0.y, 0.0);

    float3 viewV = normalize(-P);
    /* Ordered 4x4 dither instead of a white hash: the 5x5 blur uses
       [1,2,2,2,1] weights per axis, which give every one of the 16 phases
       the same total weight (1/16) and so cancel this pattern on smooth
       surfaces (the earlier 1-4-6-4-1 kernel did not). The step jitter uses
       a different permutation of the same 16 phases. Frame-index shifts
       decorrelate successive frames for the temporal resolve. */
    const int kBayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    int phase = kBayer[(mp.x & 3) + ((mp.y & 3) << 2)];
    /* The frame index shifts both values by golden-ratio steps, so the
       temporal resolve sees a different sample set every frame. */
    float rnd = frac((float(phase) + 0.5) / 16.0 + phaseShift * 0.6180339887);
    float stepJitter = frac((float((phase * 7 + 3) & 15) + 0.5) / 16.0 +
                            phaseShift * 0.7548776662);
    /* Distance falloff (as in XeGTAO): a sample counts fully inside
       radius * (1 - 0.615), fades to nothing at the radius, and a faded sample
       pulls the horizon back toward the unoccluded one instead of being dropped
       on a hard edge. The old hard cutoff at 2x radius made every pixel that
       could see a silhouette take its full occlusion, which drew a fan of dark
       ground in front of a thin occluder such as the player. */
    float falloffRange = radiusCm * 0.615;
    float falloffMul = -1.0 / falloffRange;
    float falloffAdd = (radiusCm - falloffRange) / falloffRange + 1.0;
    float angleOffset = rnd * 3.14159265;
    const float kPi = 3.14159265;
    float sliceStep = kPi / float(slices);
    float cosStep = cos(sliceStep);
    float sinStep = sin(sliceStep);
    float cosPhi = cos(angleOffset);
    float sinPhi = sin(angleOffset);
    float visibility = 0.0;

    [loop]
    for (int s = 0; s < slices; ++s)
    {
        float2 omega = float2(cosPhi, sinPhi);
        float3 directionV = float3(omega.x, omega.y, 0.0);
        float3 orthoDirectionV = directionV - dot(directionV, viewV) * viewV;
        float3 axisV = cross(directionV, viewV);
        float3 projNormalV = N - axisV * dot(N, axisV);
        float projLen = length(projNormalV);
        if (projLen > 1e-5)
        {
            float sgnN = (dot(orthoDirectionV, projNormalV) < 0.0) ? -1.0 : 1.0;
            float cosN = saturate(dot(projNormalV, viewV) / projLen);
            float nAngle = sgnN * GTAOFastAcos(cosN);
            float sinN = sgnN * sqrt(saturate(1.0 - cosN * cosN));
            /* Screen-space direction (pixel y is down, view y is up). */
            float2 dir2 = float2(omega.x, -omega.y);

            [loop]
            for (int side = 0; side < 2; ++side)
            {
                float signSide = (side == 0) ? -1.0 : 1.0;
                /* Horizon cosine of an unoccluded side: the tangent plane. */
                float lowHorizonCos = (side == 0) ? sinN : -sinN;
                float cHorizonCos = lowHorizonCos;
                [loop]
                for (int i = 0; i < steps; ++i)
                {
                    /* Quadratic spacing keeps most samples near the pixel,
                       where contact occlusion lives, and a per-pixel jitter
                       spreads the discrete steps. */
                    float u = (float(i) + stepJitter) / float(steps);
                    float t = u * u;
                    float2 spf = float2(dp) +
                                 signSide * dir2 * (radiusPx * t + 1.5);
                    if (spf.x < 0.0 || spf.y < 0.0 ||
                        spf.x >= float(dsize.x) || spf.y >= float(dsize.y))
                        continue;
                    int2 sp = clamp(int2(spf), int2(0, 0), dsize - 1);
                    float ds = SceneDepthTex.Load(int3(sp, 0));
                    if (ds >= 0.9995)
                        continue;
                    float3 S = GTAOViewPos(sp, ds);
                    float3 dv = S - P;
                    float len = length(dv);
                    if (len < bias)
                        continue;
                    float cosH = dot(dv / len, viewV);
                    float weight = saturate(len * falloffMul + falloffAdd);
                    cosH = lerp(lowHorizonCos, cosH, weight);
                    cHorizonCos = max(cHorizonCos, cosH);
                }
                float acosH = GTAOFastAcos(cHorizonCos);
                float hAngle = nAngle + clamp(signSide * acosH - nAngle,
                                              -kPi * 0.5, kPi * 0.5);
                visibility += projLen * (cosN + 2.0 * hAngle * sinN -
                                         cos(2.0 * hAngle - nAngle)) * 0.25;
            }
        }
        /* Rotate the slice direction by sliceStep without another trig pair. */
        float newCos = cosPhi * cosStep - sinPhi * sinStep;
        float newSin = sinPhi * cosStep + cosPhi * sinStep;
        cosPhi = newCos;
        sinPhi = newSin;
    }
    float ao = saturate(visibility / float(slices));
    ao = lerp(1.0, ao, distanceFade);
    return float4(ao, saturate(wC / 10000.0), 0.0, 1.0);
}
