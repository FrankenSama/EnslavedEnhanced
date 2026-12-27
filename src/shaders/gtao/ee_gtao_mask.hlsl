/* Enslaved Enhanced - D3D10 GTAO quarter-resolution AO mask (F-299).
   Ground-truth ambient occlusion (Jimenez et al. 2016, Algorithm 1) from
   raw R24 scene depth. Work is done in view space: with the projection
   scales captured from the main ViewProjection, a full-res depth texel maps
   to view-space position (ndc.x * W / projX, ndc.y * W / projY, W) where
   W = linearA / (linearB - deviceZ). For each slice around the view vector
   we search the two horizon cosines along the screen-space direction, project
   the surface normal into the slice plane and integrate the cosine-weighted
   visibility analytically. Per-pixel rotation randomizes the slice angles;
   the edge-aware 5x5 denoise pass removes the residual noise. Normals use
   XeGTAO-style 4-neighbour edge weighting; slice rotation and step jitter use
   a 64x64 Hilbert + R2 noise tile; small radii fade out and visibility is
   clamped to >= 0.03 (all adapted from XeGTAO, MIT, see common.hlsl).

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
    int2 dp = int2((float(mp.x) + 0.5) * float(dsize.x) / max(float(asize.x), 1.0),
                   (float(mp.y) + 0.5) * float(dsize.y) / max(float(asize.y), 1.0));
    dp = clamp(dp, int2(0, 0), dsize - 1);
    float dC = GTAODeviceZ(SceneDepthTex.Load(int3(dp, 0)));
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

    /* XeGTAO-style 4-neighbour edge-weighted normal from +/-1 full-res
       texels: four adjacent triangles around the centre, each weighted by
       the product of its edge weights, instead of picking one side per axis
       and rejecting when either axis fails. */
    const int kStep = 1;
    int2 dpL = max(dp - int2(kStep, 0), int2(0, 0));
    int2 dpR = min(dp + int2(kStep, 0), dsize - 1);
    int2 dpU = max(dp - int2(0, kStep), int2(0, 0));
    int2 dpD = min(dp + int2(0, kStep), dsize - 1);
    float dL = GTAODeviceZ(SceneDepthTex.Load(int3(dpL, 0)));
    float dR = GTAODeviceZ(SceneDepthTex.Load(int3(dpR, 0)));
    float dU = GTAODeviceZ(SceneDepthTex.Load(int3(dpU, 0)));
    float dD = GTAODeviceZ(SceneDepthTex.Load(int3(dpD, 0)));
    bool farL = dL >= 0.9995, farR = dR >= 0.9995;
    bool farU = dU >= 0.9995, farD = dD >= 0.9995;
    float wL = farL ? 1e9 : GTAOLinearize(dL);
    float wR = farR ? 1e9 : GTAOLinearize(dR);
    float wU = farU ? 1e9 : GTAOLinearize(dU);
    float wD = farD ? 1e9 : GTAOLinearize(dD);
    float4 edges = GTAOEdgeWeights(wC, wL, wR, wU, wD, 1.0, 1.0);
    float3 pL = farL ? P : GTAOViewPos(dpL, dL);
    float3 pR = farR ? P : GTAOViewPos(dpR, dR);
    float3 pT = farU ? P : GTAOViewPos(dpU, dU);
    float3 pB = farD ? P : GTAOViewPos(dpD, dD);
    bool normalOk = false;
    float3 N = GTAOEdgeWeightedNormal(P, pL, pR, pT, pB, edges,
                                      normalOk);
    if (!normalOk)
        return MaskUnoccluded(wC);
    if (dot(N, -P) < 0.0)
        N = -N;

    int steps = clamp((int)(EE_GTAO0.w + 0.5), 2, 16);
    int slices = clamp((int)(EE_GTAO1.x + 0.5), 2, 8);
    float bias = max(EE_GTAO0.y, 0.0);

    float3 viewV = normalize(-P);
    /* Hilbert + R2 spatial noise tile (XeGTAO): a 64x64 Hilbert-curve index
       into the R2 low-discrepancy sequence drives both the slice rotation and
       the per-step jitter. Once the temporal history has a few frames, the
       frame index advances the sequence by 288 steps (XeGTAO's tuning for the
       64x64 tile) so the temporal resolve keeps seeing fresh sample sets;
       short/reset history keeps the spatial pattern frozen. */
    uint spatialIndex = GTAOHilbertIndex((uint)(mp.x & 63),
                                         (uint)(mp.y & 63));
    if (histCount >= 3.5)
        spatialIndex += 288u * ((uint)EE_GTAO4.w & 63u);
    float2 noise = frac(0.5 + float(spatialIndex) *
                        float2(0.75487766624669276005,
                               0.5698402909980532659114));
    float rnd = noise.x;
    float sampleNoise = noise.y;
    /* Distance falloff (as in XeGTAO): a sample counts fully inside
       radius * (1 - 0.615), fades to nothing at the radius, and a faded sample
       pulls the horizon back toward the unoccluded one instead of being dropped
       on a hard edge. The old hard cutoff at 2x radius made every pixel that
       could see a silhouette take its full occlusion, which drew a fan of dark
       ground in front of a thin occluder such as the player. */
    float falloffRange = radiusCm * 0.615;
    float falloffMul = -1.0 / falloffRange;
    float falloffAdd = (radiusCm - falloffRange) / falloffRange + 1.0;
    const float kPi = 3.14159265;
    float sliceStep = kPi / float(slices);
    float angleOffset = rnd * sliceStep;
    float cosStep = cos(sliceStep);
    float sinStep = sin(sliceStep);
    float cosPhi = cos(angleOffset);
    float sinPhi = sin(angleOffset);
    float visibility = 0.0;
    /* XeGTAO small-screen-radius fade: tiny AO radii fade out smoothly
       instead of popping off at a hard cutoff (the gap is divided by the
       slice count below, as in XeGTAO). */
    visibility += saturate((10.0 - radiusPx) / 100.0) * 0.5;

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
                       where contact occlusion lives; the R1 sequence adds a
                       distinct per-(slice, step) jitter as in XeGTAO. */
                    float stepBaseNoise = (float(s) + float(i * steps)) *
                                          0.6180339887498948482;
                    float stepNoise = frac(sampleNoise + stepBaseNoise);
                    float u = (float(i) + stepNoise) / float(steps);
                    float t = u * u;
                    float2 spf = float2(dp) +
                                 signSide * dir2 * (radiusPx * t + 1.5);
                    if (spf.x < 0.0 || spf.y < 0.0 ||
                        spf.x >= float(dsize.x) || spf.y >= float(dsize.y))
                        continue;
                    int2 sp = clamp(int2(spf), int2(0, 0), dsize - 1);
                    float ds = GTAODeviceZ(SceneDepthTex.Load(int3(sp, 0)));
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
    /* XeGTAO clamps final visibility to >= 0.03: a visible pixel is never
       fully occluded, which avoids crushing already-dark contacts. */
    float ao = max(0.03, saturate(visibility / float(slices)));
    ao = lerp(1.0, ao, distanceFade);
    return float4(ao, saturate(wC / 10000.0), 0.0, 1.0);
}
