/* Enslaved Enhanced - shared GTAO parameters (F-299).
   Bound identically to the half-res AO mask/blur passes and the full-res HDR
   apply pass. World units are engine cm.

   Edge-weight / normal / Hilbert helpers below are adapted from XeGTAO
   (https://github.com/GameTechDev/XeGTAO).

   XeGTAO - Copyright (C) 2016-2021, Intel Corporation

   Permission is hereby granted, free of charge, to any person obtaining a copy
   of this software and associated documentation files (the "Software"), to
   deal in the Software without restriction, including without limitation the
   rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
   sell copies of the Software, and to permit persons to whom the Software is
   furnished to do so, subject to the following conditions:

   The above copyright notice and this permission notice shall be included in
   all copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
   IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
   AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
   LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
   FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
   DEALINGS IN THE SOFTWARE. */

cbuffer EEGTAOParams : register(b0)
{
    float4 EE_GTAO0;  /* x radius (cm), y bias (cm), z strength, w steps */
    float4 EE_GTAO1;  /* x slices, y max screen radius fraction, z debug, w unused */
    float4 EE_GTAO2;  /* x depth width, y depth height, z AO width, w AO height */
    float4 EE_GTAO3;  /* x linearA, y linearB, z projX, w projY */
    float4 EE_GTAO4;  /* x fade start (cm), y fade end (cm), z history valid, w frame index */
    float4 EE_GTAOR0; /* rows of invViewProj(cur) * translate(prev - cur) * viewProj(prev) */
    float4 EE_GTAOR1;
    float4 EE_GTAOR2;
    float4 EE_GTAOR3;
    float4 EE_GTAO5;  /* x reversed depth flag: raw depth is 1 - deviceZ */
};

/* Reversed depth (F-326): the engine's ViewProjection stores
   clip.z = w - z, so the hardware depth buffer holds 1 - deviceZ. Convert
   back to the engine's standard deviceZ before the existing far tests and
   linearization, leaving reprojection and the rest of the GTAO math as is. */
float GTAODeviceZ(float raw)
{
    return (EE_GTAO5.x > 0.5) ? (1.0 - raw) : raw;
}

/* XeGTAO edge weights LRTB from view-space linear depths. spacingX/Y is the
   distance between the compared depth texels in full-res pixels (1 for
   normal reconstruction, ~4 on the quarter-res denoise grid). */
float4 GTAOEdgeWeights(float centerZ, float leftZ, float rightZ,
                       float topZ, float bottomZ,
                       float spacingX, float spacingY)
{
    float4 e = float4(leftZ, rightZ, topZ, bottomZ) - centerZ;
    float slopeLR = (e.y - e.x) * 0.5;
    float slopeTB = (e.w - e.z) * 0.5;
    float4 adjusted = e + float4(slopeLR, -slopeLR, slopeTB, -slopeTB);
    e = min(abs(e), abs(adjusted));
    float4 denom = max(centerZ * 0.011, 1e-4) *
                   float4(spacingX, spacingX, spacingY, spacingY);
    return saturate(1.25 - e / denom);
}

float3 GTAOSafeNormalize(float3 v)
{
    float len = length(v);
    return (len > 1e-6) ? (v / len) : float3(0.0, 0.0, 0.0);
}

/* XeGTAO 4-neighbour edge-weighted normal: four adjacent triangles around
   the centre, weighted by the product of their edge weights (+0.01 floor
   so a sky/edge side contributes only a little). */
/* Hilbert curve index for a 64x64 tile (XeGTAO's 6-level variant). */
uint GTAOHilbertIndex(uint posX, uint posY)
{
    uint index = 0u;
    for (uint curLevel = 32u; curLevel > 0u; curLevel /= 2u)
    {
        uint regionX = (posX & curLevel) > 0u ? 1u : 0u;
        uint regionY = (posY & curLevel) > 0u ? 1u : 0u;
        index += curLevel * curLevel * ((3u * regionX) ^ regionY);
        if (regionY == 0u)
        {
            if (regionX == 1u)
            {
                posX = 63u - posX;
                posY = 63u - posY;
            }
            uint temp = posX;
            posX = posY;
            posY = temp;
        }
    }
    return index;
}

float3 GTAOEdgeWeightedNormal(float3 P, float3 pL, float3 pR,
                              float3 pT, float3 pB, float4 edges,
                              out bool ok)
{
    float4 accepted = saturate(float4(edges.x * edges.z,
                                      edges.z * edges.y,
                                      edges.y * edges.w,
                                      edges.w * edges.x) + 0.01);
    float3 vL = GTAOSafeNormalize(pL - P);
    float3 vR = GTAOSafeNormalize(pR - P);
    float3 vT = GTAOSafeNormalize(pT - P);
    float3 vB = GTAOSafeNormalize(pB - P);
    float3 n = accepted.x * cross(vL, vT) +
               accepted.y * cross(vT, vR) +
               accepted.z * cross(vR, vB) +
               accepted.w * cross(vB, vL);
    float len2 = dot(n, n);
    ok = len2 > 1e-12;
    return ok ? (n * rsqrt(len2)) : float3(0.0, 0.0, 1.0);
}
