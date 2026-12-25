/* Enslaved Enhanced - shared GTAO parameters (F-299).
   Bound identically to the half-res AO mask/blur passes and the full-res HDR
   apply pass. World units are engine cm. */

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
};
