/* Enslaved Enhanced - D3D10 GTAO temporal resolve (quarter resolution).
   Reprojects last frame's accumulated AO into the current frame and blends
   it with the new noisy mask, so the per-frame jittered samples average out
   over time instead of showing as shimmer. Reprojection needs no motion
   vectors: the static-world camera motion is fully described by the two
   view-projection matrices and the PreViewTranslation delta, folded into
   EE_GTAOR0..3 on the CPU. Moving characters and disocclusions are rejected
   by comparing the reprojected view depth with the depth stored in the
   history, and ghosting is limited by clamping the history to the local
   mean +/- 1.5 sigma of the new frame. Packed RGBA16F:
   R = AO, G = view depth W / 10000, B = accumulated sample count. */

#include "ee_gtao_common.hlsl"

Texture2D<float4> CurTex  : register(t0);
Texture2D<float4> HistTex : register(t1);

float4 TemporalMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    int2 mp = int2(pos.xy);
    int2 asize = max(int2(EE_GTAO2.zw), int2(1, 1));
    mp = clamp(mp, int2(0, 0), asize - 1);
    float4 cur = CurTex.Load(int3(mp, 0));
    float wC = cur.y * 10000.0;
    if (EE_GTAO4.z < 0.5 || cur.y >= 0.9999)
        return float4(cur.x, cur.y, 1.0, 1.0);

    /* Rebuild the device depth of the texel the mask pass sampled. */
    float2 dsize = max(EE_GTAO2.xy, float2(1.0, 1.0));
    float2 dpf = floor((float2(mp) + 0.5) * dsize / float2(asize)) + 0.5;
    float2 ndc = float2(dpf.x / dsize.x * 2.0 - 1.0, 1.0 - dpf.y / dsize.y * 2.0);
    float dev = EE_GTAO3.y - EE_GTAO3.x / max(wC, 1.0);
    float4 h = ndc.x * EE_GTAOR0 + ndc.y * EE_GTAOR1 + dev * EE_GTAOR2 + EE_GTAOR3;
    /* The unprojected point is homogeneous: [ndc, dev, 1] is the current
       clip position divided by its w = W, so h = prevClip / W_cur. Thus
       h.w = W_prev / W_cur (1 for a static camera), not W_prev itself;
       the previous linear view depth is h.w * wC. (Checking h.w < 1
       would also reject every forward-moving frame, where W_prev < W_cur.) */
    float expectedW = h.w * wC;
    if (h.w <= 0.0 || expectedW < 1.0)
        return float4(cur.x, cur.y, 1.0, 1.0);
    float2 pndc = h.xy / h.w;
    float2 puv = float2(pndc.x * 0.5 + 0.5, 0.5 - pndc.y * 0.5);

    /* Neighbourhood statistics of the new frame (depth-matched taps only).
       A looser relative gate keeps the clamp band wide enough when the
       quarter-res depth guide is noisy on detailed/grazing geometry; the
       minimum band keeps history from collapsing onto one raw sample. */
    float sum = 0.0, sum2 = 0.0, cnt = 0.0;
    [unroll]
    for (int oy = -1; oy <= 1; ++oy)
    {
        [unroll]
        for (int ox = -1; ox <= 1; ++ox)
        {
            float4 t = CurTex.Load(int3(clamp(mp + int2(ox, oy), int2(0, 0), asize - 1), 0));
            if (abs(t.y * 10000.0 - wC) > max(8.0, wC * 0.10))
                continue;
            sum += t.x;
            sum2 += t.x * t.x;
            cnt += 1.0;
        }
    }
    float mean = sum / max(cnt, 1.0);
    float sigma = sqrt(max(sum2 / max(cnt, 1.0) - mean * mean, 0.0));

    /* Depth-checked bilinear history fetch. The previous texel depths are
       point samples four full-res pixels apart, so a moving camera's sub-texel
       offset makes neighbouring taps differ by the local depth gradient. A
       20% relative gate covers that quarter-res footprint (half-res GTAO
       uses ~10%); the neighbourhood clamp below bounds any wrong-surface
       reuse. */
    float2 hp = puv * float2(asize) - 0.5;
    int2 h0 = int2(floor(hp));
    float2 f = hp - floor(hp);
    float tol = max(8.0, expectedW * 0.20);
    float hAO = 0.0, hCnt = 0.0, hW = 0.0, hCov = 0.0;
    [unroll]
    for (int iy = 0; iy < 2; ++iy)
    {
        [unroll]
        for (int ix = 0; ix < 2; ++ix)
        {
            int2 q = h0 + int2(ix, iy);
            if (q.x < 0 || q.y < 0 || q.x >= asize.x || q.y >= asize.y)
                continue;
            float bw = (ix == 0 ? 1.0 - f.x : f.x) * (iy == 0 ? 1.0 - f.y : f.y);
            float4 t = HistTex.Load(int3(q, 0));
            float dw = abs(t.y * 10000.0 - expectedW);
            if (dw > tol)
                continue;
            float wgt = bw * (1.0 - dw / tol);
            hAO += t.x * wgt;
            hCnt += t.z * wgt;
            hW += wgt;
            hCov += bw;
        }
    }
    if (hW < 1e-4 || hCov < 0.05)
        return float4(cur.x, cur.y, 1.0, 1.0);
    hAO /= hW;
    hCnt /= hW;

    float band = max(1.5 * sigma, 0.04) + 0.02;
    float lo = mean - band;
    float hi = mean + band;
    hAO = clamp(hAO, lo, hi);

    /* Keep the count whenever the history was usable. Scaling it by the
       depth-error-weighted hW (or by bilinear coverage) made it decay every
       frame under camera motion: the sub-texel offset splits the 2x2 fetch
       between surfaces/depths, so the history never converged in moving
       shots/cutscenes and the rotating dither stayed visible as flicker.
       Only a nearly absent bilinear footprint restarts accumulation. */
    hCnt *= saturate(hCov * 8.0);
    float count = min(hCnt + 1.0, 16.0);
    float alpha = max(1.0 / count, 0.0625);
    float ao = lerp(hAO, cur.x, alpha);
    return float4(ao, cur.y, count, 1.0);
}
