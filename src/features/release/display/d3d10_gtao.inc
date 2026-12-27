/* ---- D3D10 GTAO (ground-truth ambient occlusion) (F-299) ----------------
   Runs inside the engine's pre-clear ClearDepthStencilView hook, while the
   main scene depth buffer and the finished HDR scene target are both valid.
   The raw R24 scene depth SRV is bound only after OM is switched off the
   scene DSV (binding order verified in F-297 under DXVK 3.2). Passes:
     1. quarter-resolution GTAO mask: Algorithm 1 of Jimenez et al. 2016
        (slices around the view vector, horizon search, analytic cosine-
        weighted inner integral) with XeGTAO-style 4-neighbour edge-weighted
        normals, small-screen-radius fade / 0.03 minimum-visibility clamp and
        a 64x64 Hilbert+R2 noise tile; packed RGBA16F R = AO, G = view W;
     2. quarter-res temporal resolve against the reprojected previous frame
        (camera motion from the captured view matrices + PreViewTranslation
        delta, no motion vectors; camera cuts/teleports reset history),
        packed R = AO, G = W, B = sample count. History is depth-checked per
        bilinear tap with a quarter-res-aware relative tolerance, the count
        is kept whenever the footprint is usable, and the mask pass freezes
        its dither pattern on pixels whose history is short/reset;
     3. quarter-res edge-aware 5x5 denoise (XeGTAO-style LRTB edge weights
        derived from the 5x5 packed depth grid, neighbour symmetrisation,
        leak term and sharp 1.2 centre weight; keeps count in B);
     4. full-res depth-aware bilinear upsample + alpha-preserving multiply
        blend into the engine HDR target before DOF/bloom/tonemap run.
   HDR alpha (the engine's 1/W depth encoding for DOF/motion blur) is kept
   untouched by the blend (RGB = DEST_COLOR * src, alpha = DEST alpha).
   F-322: MSAA scene targets (2x/4x/8x) are supported. The raw multisampled
   depth is read with Texture2DMS (sample 0) and resolved into a
   single-sample full-res R32F device-depth texture (pass 0); the
   mask/temporal/blur/apply passes then run unchanged on that 1x depth and
   the apply pass multiply-blends into the engine's MSAA HDR target (the
   engine's own resolve averages the identical AO shade per sample). Off by
   default; live visuals.ini keys drive it. GTAODebug=4 shows the temporal
   count. */

#include "d3d10_gtao_data.inc"

struct EEGTAOConstants {
    float c0[4];   /* x radius cm, y bias cm, z strength, w steps */
    float c1[4];   /* x slices, y max screen radius fraction, z debug */
    float c2[4];   /* x depthW, y depthH, z AO width, w AO height */
    float c3[4];   /* x linearA, y linearB, z projX, w projY */
    float c4[4];   /* x fade start, y fade end, z history valid, w frame */
    float c5[4];   /* reprojection matrix rows (cur clip -> prev clip) */
    float c6[4];
    float c7[4];
    float c8[4];
    float c9[4];   /* x reversed depth flag (1 = raw depth is 1 - deviceZ) */
};

struct D3D10GTAOState {
    ID3D10Device* ownerDevice;
    ID3D10VertexShader* vs;
    ID3D10PixelShader* maskPs;
    ID3D10PixelShader* blurPs;
    ID3D10PixelShader* applyPs;
    ID3D10PixelShader* temporalPs;
    ID3D10PixelShader* depthResolve2Ps;
    ID3D10PixelShader* depthResolve4Ps;
    ID3D10PixelShader* depthResolve8Ps;
    ID3D10RasterizerState* raster;
    ID3D10DepthStencilState* depthState;
    ID3D10BlendState* multiplyBlend;
    ID3D10BlendState* replaceRgbBlend;
    ID3D10Buffer* params;
    bool failed;
    bool targetFailed;
    UINT failedWidth;
    UINT failedHeight;
    DXGI_FORMAT failedFormat;
    UINT failedSamples;
    bool depthResolveAttempted[3];   /* 2x, 4x, 8x shader slot */
    bool loggedResolveSkip;
    bool loggedActive;
    bool loggedUnsupported;
    bool loggedMsaaSkip;
    bool loggedMsaaActive;
    bool loggedDepthDiag;
    UINT width;
    UINT height;
    DXGI_FORMAT format;
    UINT samples;         /* MSAA sample count of the HDR/depth scene */
    UINT aoWidth;
    UINT aoHeight;
    ID3D10Resource* hdrSrcResource;
    ID3D10RenderTargetView* hdrRtv;
    ID3D10Texture2D* depth1xTexture;
    ID3D10RenderTargetView* depth1xRtv;
    ID3D10ShaderResourceView* depth1xSrv;
    ID3D10Texture2D* aoTexture;
    ID3D10RenderTargetView* aoRtv;
    ID3D10ShaderResourceView* aoSrv;
    ID3D10Texture2D* aoBlurTexture;
    ID3D10RenderTargetView* aoBlurRtv;
    ID3D10ShaderResourceView* aoBlurSrv;
    ID3D10Resource* depthSrcResource;
    ID3D10ShaderResourceView* depthSrcSrv;
    ID3D10Texture2D* histTexture[2];
    ID3D10RenderTargetView* histRtv[2];
    ID3D10ShaderResourceView* histSrv[2];
    int histCur;          /* index of the texture written this frame */
    bool histValid;       /* history holds a frame reprojectable by prev* */
    bool histRanThisFrame;/* AO ran since the last Present (else history
                             is stale after a gap and must be reset) */
    UINT frameIndex;
    float prevViewProj[16];
    float prevTrans[3];
};
D3D10GTAOState g_d3d10GTAO;
float g_d3d10GTAOViewProj[16];
bool g_d3d10GTAOViewProjValid = false;
float g_d3d10GTAOTrans[3];

void D3D10GTAOOnViewProj(const float* m) {
    if (!m) {
        return;
    }
    memcpy(g_d3d10GTAOViewProj, m, sizeof(g_d3d10GTAOViewProj));
    /* PreViewTranslation sits at floats 20..22 of the VSOffsetConstants. */
    memcpy(g_d3d10GTAOTrans, m + 20, sizeof(g_d3d10GTAOTrans));
    g_d3d10GTAOViewProjValid = true;
}

bool D3D10GTAOInvertMatrix4(const float* m, float* out) {
    float a[4][8];
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            a[r][c] = m[r * 4 + c];
            a[r][c + 4] = (r == c) ? 1.0f : 0.0f;
        }
    }
    for (int col = 0; col < 4; ++col) {
        int pivot = col;
        float best = fabsf(a[pivot][col]);
        for (int r = col + 1; r < 4; ++r) {
            const float v = fabsf(a[r][col]);
            if (v > best) {
                best = v;
                pivot = r;
            }
        }
        if (best < 1e-9f) {
            return false;
        }
        if (pivot != col) {
            for (int c = 0; c < 8; ++c) {
                const float t = a[col][c];
                a[col][c] = a[pivot][c];
                a[pivot][c] = t;
            }
        }
        const float inv = 1.0f / a[col][col];
        for (int c = 0; c < 8; ++c) {
            a[col][c] *= inv;
        }
        for (int r = 0; r < 4; ++r) {
            if (r == col) {
                continue;
            }
            const float f = a[r][col];
            if (f != 0.0f) {
                for (int c = 0; c < 8; ++c) {
                    a[r][c] -= f * a[col][c];
                }
            }
        }
    }
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[r * 4 + c] = a[r][c + 4];
        }
    }
    return true;
}

void D3D10GTAOUnprojectCPU(const float* invViewProj, float nx, float ny,
                           float z, float out[3]) {
    const float v[4] = { nx, ny, z, 1.0f };
    float h[4];
    for (int c = 0; c < 4; ++c) {
        h[c] = v[0] * invViewProj[0 * 4 + c] +
               v[1] * invViewProj[1 * 4 + c] +
               v[2] * invViewProj[2 * 4 + c] +
               v[3] * invViewProj[3 * 4 + c];
    }
    const float w = (fabsf(h[3]) > 1e-12f) ? 1.0f / h[3] : 0.0f;
    out[0] = h[0] * w;
    out[1] = h[1] * w;
    out[2] = h[2] * w;
}

bool D3D10SameDepthResource(ID3D10DepthStencilView* a,
                            ID3D10DepthStencilView* b) {
    if (!a || !b) {
        return false;
    }
    if (a == b) {
        return true;
    }
    ID3D10Resource* ra = NULL;
    ID3D10Resource* rb = NULL;
    a->GetResource(&ra);
    b->GetResource(&rb);
    const bool same = ra && rb && ra == rb;
    if (ra) ra->Release();
    if (rb) rb->Release();
    return same;
}

void ReleaseD3D10GTAOTargets() {
    D3D10GTAOState& s = g_d3d10GTAO;
    if (s.depthSrcSrv) { s.depthSrcSrv->Release(); s.depthSrcSrv = NULL; }
    if (s.depthSrcResource) { s.depthSrcResource->Release(); s.depthSrcResource = NULL; }
    for (int i = 0; i < 2; ++i) {
        if (s.histSrv[i]) { s.histSrv[i]->Release(); s.histSrv[i] = NULL; }
        if (s.histRtv[i]) { s.histRtv[i]->Release(); s.histRtv[i] = NULL; }
        if (s.histTexture[i]) { s.histTexture[i]->Release(); s.histTexture[i] = NULL; }
    }
    s.histValid = false;
    s.histRanThisFrame = false;
    s.histCur = 0;
    if (s.aoBlurSrv) { s.aoBlurSrv->Release(); s.aoBlurSrv = NULL; }
    if (s.aoBlurRtv) { s.aoBlurRtv->Release(); s.aoBlurRtv = NULL; }
    if (s.aoBlurTexture) { s.aoBlurTexture->Release(); s.aoBlurTexture = NULL; }
    if (s.aoSrv) { s.aoSrv->Release(); s.aoSrv = NULL; }
    if (s.aoRtv) { s.aoRtv->Release(); s.aoRtv = NULL; }
    if (s.aoTexture) { s.aoTexture->Release(); s.aoTexture = NULL; }
    if (s.hdrRtv) { s.hdrRtv->Release(); s.hdrRtv = NULL; }
    if (s.hdrSrcResource) { s.hdrSrcResource->Release(); s.hdrSrcResource = NULL; }
    if (s.depth1xSrv) { s.depth1xSrv->Release(); s.depth1xSrv = NULL; }
    if (s.depth1xRtv) { s.depth1xRtv->Release(); s.depth1xRtv = NULL; }
    if (s.depth1xTexture) { s.depth1xTexture->Release(); s.depth1xTexture = NULL; }
    s.width = 0;
    s.height = 0;
    s.aoWidth = 0;
    s.aoHeight = 0;
    s.format = DXGI_FORMAT_UNKNOWN;
    s.samples = 1;
}

void ReleaseD3D10GTAOAll() {
    D3D10GTAOState& s = g_d3d10GTAO;
    ReleaseD3D10GTAOTargets();
    if (s.vs) { s.vs->Release(); s.vs = NULL; }
    if (s.maskPs) { s.maskPs->Release(); s.maskPs = NULL; }
    if (s.blurPs) { s.blurPs->Release(); s.blurPs = NULL; }
    if (s.applyPs) { s.applyPs->Release(); s.applyPs = NULL; }
    if (s.temporalPs) { s.temporalPs->Release(); s.temporalPs = NULL; }
    if (s.depthResolve2Ps) { s.depthResolve2Ps->Release(); s.depthResolve2Ps = NULL; }
    if (s.depthResolve4Ps) { s.depthResolve4Ps->Release(); s.depthResolve4Ps = NULL; }
    if (s.depthResolve8Ps) { s.depthResolve8Ps->Release(); s.depthResolve8Ps = NULL; }
    if (s.raster) { s.raster->Release(); s.raster = NULL; }
    if (s.depthState) { s.depthState->Release(); s.depthState = NULL; }
    if (s.multiplyBlend) { s.multiplyBlend->Release(); s.multiplyBlend = NULL; }
    if (s.replaceRgbBlend) { s.replaceRgbBlend->Release(); s.replaceRgbBlend = NULL; }
    if (s.params) { s.params->Release(); s.params = NULL; }
    s.ownerDevice = NULL;
    s.failed = false;
    s.targetFailed = false;
    s.failedWidth = 0;
    s.failedHeight = 0;
    s.failedFormat = DXGI_FORMAT_UNKNOWN;
    s.failedSamples = 0;
    s.depthResolveAttempted[0] = false;
    s.depthResolveAttempted[1] = false;
    s.depthResolveAttempted[2] = false;
    s.loggedResolveSkip = false;
    s.loggedActive = false;
    s.loggedUnsupported = false;
    s.loggedMsaaSkip = false;
    s.loggedMsaaActive = false;
    s.loggedDepthDiag = false;
    g_d3d10GTAOViewProjValid = false;
}

bool CreateD3D10GTAOStates(D3D10DeviceEntry* entry) {
    D3D10GTAOState& s = g_d3d10GTAO;
    if (!entry || !entry->device) {
        return false;
    }
    ID3D10Device* device = entry->device;
    if (s.ownerDevice && s.ownerDevice != device) {
        ReleaseD3D10GTAOAll();
    }
    s.ownerDevice = device;
    if (s.failed) {
        return false;
    }
    CreateVertexShader10Fn realVS = entry->createVertexShader
        ? entry->createVertexShader : g_realD3D10CreateVertexShader;
    CreatePixelShader10Fn realPS = entry->createPixelShader
        ? entry->createPixelShader : g_realD3D10CreatePixelShader;
    if (!s.vs) {
        if (!realVS || FAILED(realVS(device, kD3D10OverlayVS,
                                     sizeof(kD3D10OverlayVS), &s.vs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: vertex shader creation "
                "failed; AO disabled");
            return false;
        }
    }
    if (!s.maskPs) {
        if (!realPS || FAILED(realPS(device, kD3D10GTAOMaskPS,
                                     sizeof(kD3D10GTAOMaskPS), &s.maskPs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: AO mask shader "
                "creation failed; AO disabled");
            return false;
        }
    }
    if (!s.blurPs) {
        if (!realPS || FAILED(realPS(device, kD3D10GTAOBlurPS,
                                     sizeof(kD3D10GTAOBlurPS), &s.blurPs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: blur shader "
                "creation failed; AO disabled");
            return false;
        }
    }
    if (!s.applyPs) {
        if (!realPS || FAILED(realPS(device, kD3D10GTAOApplyPS,
                                     sizeof(kD3D10GTAOApplyPS), &s.applyPs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: apply shader "
                "creation failed; AO disabled");
            return false;
        }
    }
    if (!s.temporalPs) {
        if (!realPS || FAILED(realPS(device, kD3D10GTAOTemporalPS,
                                     sizeof(kD3D10GTAOTemporalPS),
                                     &s.temporalPs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: temporal shader "
                "creation failed; AO disabled");
            return false;
        }
    }
    /* MSAA depth-resolve shaders are per sample count: a failure for one
       count must not disable 1x or the other MSAA modes. Try each once. */
    if (!s.depthResolve2Ps && !s.depthResolveAttempted[0]) {
        s.depthResolveAttempted[0] = true;
        if (!realPS || FAILED(realPS(device, kD3D10GTAODepthResolve2PS,
                                     sizeof(kD3D10GTAODepthResolve2PS),
                                     &s.depthResolve2Ps))) {
            s.depthResolve2Ps = NULL;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: MSAA 2x depth-resolve "
                "shader creation failed; 2x MSAA AO skipped, other modes "
                "unaffected");
        }
    }
    if (!s.depthResolve4Ps && !s.depthResolveAttempted[1]) {
        s.depthResolveAttempted[1] = true;
        if (!realPS || FAILED(realPS(device, kD3D10GTAODepthResolve4PS,
                                     sizeof(kD3D10GTAODepthResolve4PS),
                                     &s.depthResolve4Ps))) {
            s.depthResolve4Ps = NULL;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: MSAA 4x depth-resolve "
                "shader creation failed; 4x MSAA AO skipped, other modes "
                "unaffected");
        }
    }
    if (!s.depthResolve8Ps && !s.depthResolveAttempted[2]) {
        s.depthResolveAttempted[2] = true;
        if (!realPS || FAILED(realPS(device, kD3D10GTAODepthResolve8PS,
                                     sizeof(kD3D10GTAODepthResolve8PS),
                                     &s.depthResolve8Ps))) {
            s.depthResolve8Ps = NULL;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: MSAA 8x depth-resolve "
                "shader creation failed; 8x MSAA AO skipped, other modes "
                "unaffected");
        }
    }
    if (!s.raster) {
        if (!entry->createRasterizerState) {
            s.failed = true;
            return false;
        }
        D3D10_RASTERIZER_DESC raster;
        ZeroMemory(&raster, sizeof(raster));
        raster.FillMode = D3D10_FILL_SOLID;
        raster.CullMode = D3D10_CULL_NONE;
        raster.DepthClipEnable = FALSE;
        if (FAILED(entry->createRasterizerState(device, &raster, &s.raster))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: rasterizer state "
                "creation failed; AO disabled");
            return false;
        }
    }
    if (!s.depthState) {
        D3D10_DEPTH_STENCIL_DESC depth;
        ZeroMemory(&depth, sizeof(depth));
        depth.DepthEnable = FALSE;
        depth.StencilEnable = FALSE;
        if (FAILED(device->CreateDepthStencilState(&depth, &s.depthState))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: depth-stencil state "
                "creation failed; AO disabled");
            return false;
        }
    }
    if (!s.multiplyBlend || !s.replaceRgbBlend) {
        D3D10_BLEND_DESC bd;
        ZeroMemory(&bd, sizeof(bd));
        bd.BlendEnable[0] = TRUE;
        bd.BlendOp = D3D10_BLEND_OP_ADD;
        bd.BlendOpAlpha = D3D10_BLEND_OP_ADD;
        bd.RenderTargetWriteMask[0] = D3D10_COLOR_WRITE_ENABLE_ALL;
        /* RGB *= source colour; alpha preserved (ZERO / ONE). */
        bd.SrcBlend = D3D10_BLEND_DEST_COLOR;
        bd.DestBlend = D3D10_BLEND_ZERO;
        bd.SrcBlendAlpha = D3D10_BLEND_ZERO;
        bd.DestBlendAlpha = D3D10_BLEND_ONE;
        if (!s.multiplyBlend &&
            (FAILED(device->CreateBlendState(&bd, &s.multiplyBlend)) ||
             !s.multiplyBlend)) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: multiply blend state "
                "creation failed; AO disabled");
            return false;
        }
        /* RGB replaced by source colour; alpha preserved (debug views). */
        bd.SrcBlend = D3D10_BLEND_ONE;
        bd.DestBlend = D3D10_BLEND_ZERO;
        if (!s.replaceRgbBlend &&
            (FAILED(device->CreateBlendState(&bd, &s.replaceRgbBlend)) ||
             !s.replaceRgbBlend)) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: replace blend state "
                "creation failed; AO disabled");
            return false;
        }
    }
    if (!s.params) {
        D3D10_BUFFER_DESC buffer;
        ZeroMemory(&buffer, sizeof(buffer));
        buffer.ByteWidth = sizeof(EEGTAOConstants);
        buffer.Usage = D3D10_USAGE_DEFAULT;
        buffer.BindFlags = D3D10_BIND_CONSTANT_BUFFER;
        if (FAILED(device->CreateBuffer(&buffer, NULL, &s.params))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: constant buffer "
                "creation failed; AO disabled");
            return false;
        }
    }
    return true;
}

void MarkD3D10GTAOTargetsFailed(UINT width, UINT height, DXGI_FORMAT format,
                                UINT samples) {
    D3D10GTAOState& s = g_d3d10GTAO;
    s.targetFailed = true;
    s.failedWidth = width;
    s.failedHeight = height;
    s.failedFormat = format;
    s.failedSamples = samples;
}

bool EnsureD3D10GTAOTargets(D3D10DeviceEntry* entry, UINT width, UINT height,
                            DXGI_FORMAT format, UINT samples) {
    D3D10GTAOState& s = g_d3d10GTAO;
    /* Quarter-resolution AO mask: keeps the horizon pass near ~1 ms at 4K
       on the target laptop (half-res was much heavier); the raw R24 depth is
       sampled directly at 1x, or resolved into depth1x (full-res R32F) once
       per frame for MSAA scene targets. */
    const UINT aoWidth = (width + 3) / 4;
    const UINT aoHeight = (height + 3) / 4;
    if (s.aoTexture && s.aoBlurTexture &&
        (samples <= 1 || s.depth1xTexture) &&
        s.width == width && s.height == height && s.aoWidth == aoWidth &&
        s.aoHeight == aoHeight && s.format == format &&
        s.samples == samples) {
        return true;
    }
    /* One log/attempt per scene target configuration, not every frame. */
    if (s.targetFailed && s.failedWidth == width &&
        s.failedHeight == height && s.failedFormat == format &&
        s.failedSamples == samples) {
        return false;
    }
    s.targetFailed = false;
    ReleaseD3D10GTAOTargets();
    ID3D10Device* device = entry->device;

    D3D10_TEXTURE2D_DESC ad;
    ZeroMemory(&ad, sizeof(ad));
    ad.Width = aoWidth;
    ad.Height = aoHeight;
    ad.MipLevels = 1;
    ad.ArraySize = 1;
    ad.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    ad.SampleDesc.Count = 1;
    ad.Usage = D3D10_USAGE_DEFAULT;
    ad.BindFlags = D3D10_BIND_RENDER_TARGET | D3D10_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&ad, NULL, &s.aoTexture)) ||
        !s.aoTexture ||
        FAILED(device->CreateRenderTargetView(s.aoTexture, NULL, &s.aoRtv)) ||
        !s.aoRtv ||
        FAILED(device->CreateShaderResourceView(s.aoTexture, NULL, &s.aoSrv)) ||
        !s.aoSrv) {
        Log(EE_LEVEL_WARN, "display: D3D10 GTAO: AO mask target creation "
            "failed (%ux%u); AO disabled until the scene target changes",
            aoWidth, aoHeight);
        ReleaseD3D10GTAOTargets();
        MarkD3D10GTAOTargetsFailed(width, height, format, samples);
        return false;
    }
    if (FAILED(device->CreateTexture2D(&ad, NULL, &s.aoBlurTexture)) ||
        !s.aoBlurTexture ||
        FAILED(device->CreateRenderTargetView(s.aoBlurTexture, NULL,
                                              &s.aoBlurRtv)) || !s.aoBlurRtv ||
        FAILED(device->CreateShaderResourceView(s.aoBlurTexture, NULL,
                                                &s.aoBlurSrv)) || !s.aoBlurSrv) {
        Log(EE_LEVEL_WARN, "display: D3D10 GTAO: AO blur target creation "
            "failed (%ux%u); AO disabled until the scene target changes",
            aoWidth, aoHeight);
        ReleaseD3D10GTAOTargets();
        MarkD3D10GTAOTargetsFailed(width, height, format, samples);
        return false;
    }
    for (int i = 0; i < 2; ++i) {
        if (FAILED(device->CreateTexture2D(&ad, NULL, &s.histTexture[i])) ||
            !s.histTexture[i] ||
            FAILED(device->CreateRenderTargetView(s.histTexture[i], NULL,
                                                  &s.histRtv[i])) ||
            !s.histRtv[i] ||
            FAILED(device->CreateShaderResourceView(s.histTexture[i], NULL,
                                                    &s.histSrv[i])) ||
            !s.histSrv[i]) {
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: history target creation "
                "failed (%ux%u); AO disabled until the scene target changes",
                aoWidth, aoHeight);
            ReleaseD3D10GTAOTargets();
            MarkD3D10GTAOTargetsFailed(width, height, format, samples);
            return false;
        }
    }
    if (samples > 1) {
        D3D10_TEXTURE2D_DESC dd;
        ZeroMemory(&dd, sizeof(dd));
        dd.Width = width;
        dd.Height = height;
        dd.MipLevels = 1;
        dd.ArraySize = 1;
        dd.Format = DXGI_FORMAT_R32_FLOAT;
        dd.SampleDesc.Count = 1;
        dd.Usage = D3D10_USAGE_DEFAULT;
        dd.BindFlags = D3D10_BIND_RENDER_TARGET | D3D10_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&dd, NULL, &s.depth1xTexture)) ||
            !s.depth1xTexture ||
            FAILED(device->CreateRenderTargetView(s.depth1xTexture, NULL,
                                                  &s.depth1xRtv)) ||
            !s.depth1xRtv ||
            FAILED(device->CreateShaderResourceView(s.depth1xTexture, NULL,
                                                    &s.depth1xSrv)) ||
            !s.depth1xSrv) {
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: MSAA depth resolve target "
                "creation failed (%ux%u); AO disabled until the scene target "
                "changes", width, height);
            ReleaseD3D10GTAOTargets();
            MarkD3D10GTAOTargetsFailed(width, height, format, samples);
            return false;
        }
    }
    s.histValid = false;
    s.width = width;
    s.height = height;
    s.aoWidth = aoWidth;
    s.aoHeight = aoHeight;
    s.format = format;
    s.samples = samples;
    return true;
}

bool EnsureD3D10GTAOHdrRtv(D3D10DeviceEntry* entry, ID3D10Texture2D* hdr) {
    D3D10GTAOState& s = g_d3d10GTAO;
    if (s.hdrRtv && s.hdrSrcResource == (ID3D10Resource*)hdr) {
        return true;
    }
    if (s.hdrRtv) { s.hdrRtv->Release(); s.hdrRtv = NULL; }
    if (s.hdrSrcResource) { s.hdrSrcResource->Release(); s.hdrSrcResource = NULL; }
    if (FAILED(entry->device->CreateRenderTargetView(hdr, NULL, &s.hdrRtv)) ||
        !s.hdrRtv) {
        if (s.hdrRtv) { s.hdrRtv->Release(); s.hdrRtv = NULL; }
        return false;
    }
    hdr->AddRef();
    s.hdrSrcResource = (ID3D10Resource*)hdr;
    return true;
}

ID3D10ShaderResourceView* PrepareD3D10GTAODepthSRV(
    D3D10DeviceEntry* entry, ID3D10DepthStencilView* dsv) {
    D3D10GTAOState& s = g_d3d10GTAO;
    if (!entry || !entry->device || !dsv) {
        return NULL;
    }
    ID3D10Resource* res = NULL;
    dsv->GetResource(&res);
    if (!res) {
        return NULL;
    }
    if (s.depthSrcSrv && s.depthSrcResource == res) {
        res->Release();
        return s.depthSrcSrv;
    }
    ID3D10Texture2D* tex = NULL;
    const HRESULT hrQi =
        res->QueryInterface(__uuidof(ID3D10Texture2D), (void**)&tex);
    if (FAILED(hrQi) || !tex) {
        if (!s.loggedDepthDiag) {
            s.loggedDepthDiag = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: depth resource QI "
                "ID3D10Texture2D failed hr=0x%08X", (unsigned)hrQi);
        }
        res->Release();
        return NULL;
    }
    D3D10_TEXTURE2D_DESC desc;
    ZeroMemory(&desc, sizeof(desc));
    tex->GetDesc(&desc);
    tex->Release();
    DXGI_FORMAT srvFmt = DXGI_FORMAT_UNKNOWN;
    if (desc.Format == DXGI_FORMAT_R24G8_TYPELESS ||
        desc.Format == DXGI_FORMAT_R24_UNORM_X8_TYPELESS ||
        desc.Format == DXGI_FORMAT_D24_UNORM_S8_UINT) {
        srvFmt = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    } else if (desc.Format == DXGI_FORMAT_R32_TYPELESS ||
               desc.Format == DXGI_FORMAT_R32_FLOAT ||
               desc.Format == DXGI_FORMAT_D32_FLOAT) {
        srvFmt = DXGI_FORMAT_R32_FLOAT;
    } else if (desc.Format == DXGI_FORMAT_R32G8X24_TYPELESS ||
               desc.Format == DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS ||
               desc.Format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT) {
        srvFmt = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    } else if (desc.Format == DXGI_FORMAT_R16_TYPELESS ||
               desc.Format == DXGI_FORMAT_R16_UNORM ||
               desc.Format == DXGI_FORMAT_D16_UNORM) {
        srvFmt = DXGI_FORMAT_R16_UNORM;
    }
    if (srvFmt == DXGI_FORMAT_UNKNOWN) {
        if (!s.loggedDepthDiag) {
            s.loggedDepthDiag = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: unsupported depth "
                "resource %ux%u fmt=%d sample=%ux%u bind=0x%X; AO skipped",
                desc.Width, desc.Height, (int)desc.Format,
                desc.SampleDesc.Count, desc.SampleDesc.Quality,
                desc.BindFlags);
        }
        res->Release();
        return NULL;
    }
    D3D10_SHADER_RESOURCE_VIEW_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.Format = srvFmt;
    if (desc.SampleDesc.Count > 1) {
        /* MSAA scene depth: Texture2DMS<T, N>.Load in the depth-resolve pass. */
        sd.ViewDimension = D3D10_SRV_DIMENSION_TEXTURE2DMS;
    } else {
        sd.ViewDimension = D3D10_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MostDetailedMip = 0;
        sd.Texture2D.MipLevels = 1;
    }
    ID3D10ShaderResourceView* srv = NULL;
    const HRESULT hrSrv =
        entry->device->CreateShaderResourceView(res, &sd, &srv);
    if (FAILED(hrSrv) || !srv) {
        if (!s.loggedDepthDiag) {
            s.loggedDepthDiag = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: depth SRV creation "
                "failed hr=0x%08X (%ux%u resource fmt=%d bind=0x%X -> srv "
                "fmt=%d sample=%ux%u); AO skipped", (unsigned)hrSrv,
                desc.Width, desc.Height, (int)desc.Format, desc.BindFlags,
                (int)srvFmt, desc.SampleDesc.Count, desc.SampleDesc.Quality);
        }
        res->Release();
        return NULL;
    }
    if (s.depthSrcSrv) s.depthSrcSrv->Release();
    if (s.depthSrcResource) s.depthSrcResource->Release();
    s.depthSrcResource = res;
    s.depthSrcSrv = srv;
    return srv;
}

bool D3D10GTAOIsCameraCut(const float* cur, const float* curTrans,
                           const float* prev, const float* prevTrans) {
    /* ViewProjection column 3 is the view forward axis. A large rotation
       or a teleport between consecutive AO frames is a cutscene camera cut:
       reset history explicitly instead of trusting the depth test alone
       across unrelated shots. Smooth zooms are left to the exact inverse-VP
       reprojection (which handles projection changes). */
    const float cfx = cur[3], cfy = cur[7], cfz = cur[11];
    const float pfx = prev[3], pfy = prev[7], pfz = prev[11];
    const float cl = sqrtf(cfx * cfx + cfy * cfy + cfz * cfz);
    const float pl = sqrtf(pfx * pfx + pfy * pfy + pfz * pfz);
    if (cl > 1e-6f && pl > 1e-6f) {
        const float c = (cfx * pfx + cfy * pfy + cfz * pfz) / (cl * pl);
        if (c < 0.985f) { /* > ~10 degrees in one frame */
            return true;
        }
    }
    const float dx = curTrans[0] - prevTrans[0];
    const float dy = curTrans[1] - prevTrans[1];
    const float dz = curTrans[2] - prevTrans[2];
    if (dx * dx + dy * dy + dz * dz > 150.0f * 150.0f) {
        return true;
    }
    return false;
}

void SetD3D10GTAOViewport(ID3D10Device* device, UINT width, UINT height) {
    D3D10_VIEWPORT vp;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = width;
    vp.Height = height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    device->RSSetViewports(1, &vp);
}

ID3D10PixelShader* D3D10GTAODepthResolveShader(const D3D10GTAOState& s,
                                               UINT samples) {
    switch (samples) {
    case 2: return s.depthResolve2Ps;
    case 4: return s.depthResolve4Ps;
    case 8: return s.depthResolve8Ps;
    default: return NULL;
    }
}

void RunD3D10GTAO(D3D10DeviceEntry* entry, ID3D10DepthStencilView* dsv) {
    D3D10GTAOState& s = g_d3d10GTAO;
    if (!entry || !entry->device || !dsv || g_inD3D10InternalCall) {
        return;
    }
    if (s.failed && s.ownerDevice == entry->device) {
        return;
    }
    ID3D10Texture2D* hdr = entry->mainHdrTexture;
    if (!hdr || entry->mainHdrWidth < 640 || entry->mainHdrHeight < 360 ||
        entry->mainHdrFormat != DXGI_FORMAT_R16G16B16A16_FLOAT) {
        if (!s.loggedUnsupported) {
            s.loggedUnsupported = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: no full-size HDR scene "
                "target tracked; AO disabled");
        }
        return;
    }
    const UINT hdrSamples = entry->mainHdrSampleDesc.Count;
    if (hdrSamples != 1 && hdrSamples != 2 && hdrSamples != 4 &&
        hdrSamples != 8) {
        if (!s.loggedMsaaSkip) {
            s.loggedMsaaSkip = true;
            Log(EE_LEVEL_INFO, "display: D3D10 GTAO: skipped on %ux MSAA "
                "scene target (only 1x/2x/4x/8x supported)",
                hdrSamples);
        }
        return;
    }
    D3D10_TEXTURE2D_DESC hdesc;
    ZeroMemory(&hdesc, sizeof(hdesc));
    hdr->GetDesc(&hdesc);
    if (hdesc.Width < 640 || hdesc.Height < 360 ||
        hdesc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT ||
        hdesc.SampleDesc.Count != hdrSamples) {
        return;
    }
    UINT depthW = 0, depthH = 0;
    DXGI_SAMPLE_DESC depthSamples = { 1, 0 };
    if (!DescribeD3D10DSV(dsv, &depthW, &depthH, &depthSamples) ||
        depthW != hdesc.Width || depthH != hdesc.Height ||
        depthSamples.Count != hdesc.SampleDesc.Count) {
        return;
    }

    if (!g_d3d10GTAOViewProjValid) {
        /* The first depth clear of the session can fire before the engine's
           first main-view VSOffsetConstants upload; just wait for it rather
           than logging a spurious startup warning. */
        return;
    }
    float invViewProj[16];
    float linearA = 0.0f;
    float linearB = 1.0f;
    if (!D3D10GTAOInvertMatrix4(g_d3d10GTAOViewProj, invViewProj)) {
        if (!s.loggedUnsupported) {
            s.loggedUnsupported = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: main view projection "
                "is not invertible; AO disabled");
        }
        return;
    }
    float p0[3], p5[3];
    D3D10GTAOUnprojectCPU(invViewProj, 0.0f, 0.0f, 0.0f, p0);
    D3D10GTAOUnprojectCPU(invViewProj, 0.0f, 0.0f, 0.5f, p5);
    float fx = p5[0] - p0[0];
    float fy = p5[1] - p0[1];
    float fz = p5[2] - p0[2];
    const float flen = sqrtf(fx * fx + fy * fy + fz * fz);
    bool viewOk = false;
    if (flen > 1e-6f) {
        fx /= flen;
        fy /= flen;
        fz /= flen;
        const float w0 = p0[0] * fx + p0[1] * fy + p0[2] * fz;
        const float w5 = p5[0] * fx + p5[1] * fy + p5[2] * fz;
        const float denom = w5 - w0;
        if (w0 > 0.0f && w5 > w0 + 1e-4f && denom > 1e-6f) {
            linearB = 0.5f * w5 / denom;
            linearA = w0 * linearB;
            viewOk = true;
        }
    }
    const float* m = g_d3d10GTAOViewProj;
    const float projX = sqrtf(m[0] * m[0] + m[4] * m[4] + m[8] * m[8]);
    const float projY = sqrtf(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]);
    if (!viewOk || projX < 0.1f || projY < 0.1f ||
        linearA <= 0.0f || linearB <= 0.0f) {
        if (!s.loggedUnsupported) {
            s.loggedUnsupported = true;
            Log(EE_LEVEL_WARN, "display: D3D10 GTAO: main view projection "
                "not usable; AO disabled");
        }
        return;
    }
    if (!CreateD3D10GTAOStates(entry) ||
        !EnsureD3D10GTAOTargets(entry, hdesc.Width, hdesc.Height,
                                hdesc.Format, hdrSamples) ||
        !EnsureD3D10GTAOHdrRtv(entry, hdr)) {
        return;
    }

    const float strength = (g_visuals.gtaoStrength < 0.0f) ? 0.0f :
        ((g_visuals.gtaoStrength > 2.0f) ? 2.0f : g_visuals.gtaoStrength);
    float radius = (g_visuals.gtaoRadius < 5.0f) ? 5.0f :
        ((g_visuals.gtaoRadius > 400.0f) ? 400.0f : g_visuals.gtaoRadius);
    float bias = (g_visuals.gtaoBias < 0.0f) ? 0.0f :
        ((g_visuals.gtaoBias > 50.0f) ? 50.0f : g_visuals.gtaoBias);
    int steps = g_visuals.gtaoSteps;
    if (steps < 2) steps = 2;
    if (steps > 16) steps = 16;
    int slices = g_visuals.gtaoSlices;
    if (slices < 2) slices = 2;
    if (slices > 8) slices = 8;
    float fadeStart = g_visuals.gtaoFadeStart;
    if (fadeStart < 100.0f) fadeStart = 100.0f;
    float fadeEnd = g_visuals.gtaoFadeEnd;
    if (fadeEnd < fadeStart + 100.0f) fadeEnd = fadeStart + 100.0f;
    int debugMode = g_visuals.gtaoDebug;
    if (debugMode < 0) debugMode = 0;
    if (debugMode > 4) debugMode = 4;

    EEGTAOConstants k;
    ZeroMemory(&k, sizeof(k));
    k.c0[0] = radius;
    k.c0[1] = bias;
    k.c0[2] = strength;
    k.c0[3] = (float)steps;
    k.c1[0] = (float)slices;
    k.c1[1] = 0.30f;
    k.c1[2] = (float)debugMode;
    k.c1[3] = 0.0f;
    k.c2[0] = (float)s.width;
    k.c2[1] = (float)s.height;
    k.c2[2] = (float)s.aoWidth;
    k.c2[3] = (float)s.aoHeight;
    k.c3[0] = linearA;
    k.c3[1] = linearB;
    k.c3[2] = projX;
    k.c3[3] = projY;
    k.c4[0] = fadeStart;
    k.c4[1] = fadeEnd;
    /* Reprojection: cur clip -> cur translated world -> prev translated
       world (PreViewTranslation delta) -> prev clip (row-vector matrices). */
    const bool cutDetected = s.histValid &&
        D3D10GTAOIsCameraCut(g_d3d10GTAOViewProj, g_d3d10GTAOTrans,
                             s.prevViewProj, s.prevTrans);
    const bool useHistory = s.histValid && !cutDetected;
    k.c4[2] = useHistory ? 1.0f : 0.0f;
    k.c4[3] = (float)(s.frameIndex & 1023u);
    if (useHistory) {
        float td[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0,
                         s.prevTrans[0] - g_d3d10GTAOTrans[0],
                         s.prevTrans[1] - g_d3d10GTAOTrans[1],
                         s.prevTrans[2] - g_d3d10GTAOTrans[2], 1 };
        float tmp[16], reproj[16];
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                float a = 0.0f;
                for (int i = 0; i < 4; ++i) {
                    a += invViewProj[r * 4 + i] * td[i * 4 + c];
                }
                tmp[r * 4 + c] = a;
            }
        }
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                float a = 0.0f;
                for (int i = 0; i < 4; ++i) {
                    a += tmp[r * 4 + i] * s.prevViewProj[i * 4 + c];
                }
                reproj[r * 4 + c] = a;
            }
        }
        memcpy(k.c5, reproj + 0, sizeof(k.c5));
        memcpy(k.c6, reproj + 4, sizeof(k.c6));
        memcpy(k.c7, reproj + 8, sizeof(k.c7));
        memcpy(k.c8, reproj + 12, sizeof(k.c8));
    }
    k.c9[0] = g_d3d10ReverseDepthActive ? 1.0f : 0.0f;

    ID3D10Device* device = entry->device;
    g_inD3D10InternalCall = true;

    ID3D10RenderTargetView* savedRTVs[D3D10_SIMULTANEOUS_RENDER_TARGET_COUNT];
    ZeroMemory(savedRTVs, sizeof(savedRTVs));
    UINT savedRTVCount = 0;
    ID3D10DepthStencilView* savedDSV = NULL;
    ID3D10VertexShader* savedVS = NULL;
    ID3D10PixelShader* savedPS = NULL;
    ID3D10GeometryShader* savedGS = NULL;
    ID3D10InputLayout* savedLayout = NULL;
    ID3D10BlendState* savedBlend = NULL;
    FLOAT savedBlendFactor[4] = { 1, 1, 1, 1 };
    UINT savedSampleMask = 0xFFFFFFFF;
    ID3D10DepthStencilState* savedDepth = NULL;
    UINT savedStencilRef = 0;
    ID3D10RasterizerState* savedRaster = NULL;
    ID3D10ShaderResourceView* savedSRVs[3] = { NULL, NULL, NULL };
    ID3D10Buffer* savedCB = NULL;
    D3D10_PRIMITIVE_TOPOLOGY savedTopology = D3D10_PRIMITIVE_TOPOLOGY_UNDEFINED;
    UINT savedViewportCount = 16;
    D3D10_VIEWPORT savedViewports[16];
    ZeroMemory(savedViewports, sizeof(savedViewports));

    device->OMGetRenderTargets(D3D10_SIMULTANEOUS_RENDER_TARGET_COUNT,
                               savedRTVs, &savedDSV);
    for (UINT i = 0; i < D3D10_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i) {
        if (savedRTVs[i]) {
            savedRTVCount = i + 1;
        }
    }
    device->VSGetShader(&savedVS);
    device->PSGetShader(&savedPS);
    device->GSGetShader(&savedGS);
    device->IAGetInputLayout(&savedLayout);
    device->OMGetBlendState(&savedBlend, savedBlendFactor, &savedSampleMask);
    device->OMGetDepthStencilState(&savedDepth, &savedStencilRef);
    device->RSGetState(&savedRaster);
    device->PSGetShaderResources(0, 3, savedSRVs);
    device->PSGetConstantBuffers(0, 1, &savedCB);
    device->IAGetPrimitiveTopology(&savedTopology);
    device->RSGetViewports(&savedViewportCount, savedViewports);

    device->UpdateSubresource(s.params, 0, NULL, &k, 0, 0);
    device->IASetInputLayout(NULL);
    device->IASetPrimitiveTopology(D3D10_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    device->GSSetShader(NULL);
    device->VSSetShader(s.vs);
    device->OMSetBlendState(NULL, NULL, 0xFFFFFFFF);
    device->OMSetDepthStencilState(s.depthState, 0);
    device->RSSetState(s.raster);
    device->PSSetConstantBuffers(0, 1, &s.params);

    /* Switch OM off the engine scene target/DSV before binding the raw depth
       SRV: binding a depth SRV while its DSV is still active reads zero under
       DXVK (F-297). */
    device->OMSetRenderTargets(1, &s.aoRtv, NULL);
    ID3D10ShaderResourceView* depthSrc = PrepareD3D10GTAODepthSRV(entry, dsv);
    ID3D10ShaderResourceView* depthForPasses = depthSrc;
    bool resolveUnavailable = false;
    if (depthSrc && hdrSamples > 1) {
        ID3D10PixelShader* resolvePs =
            D3D10GTAODepthResolveShader(s, hdrSamples);
        if (resolvePs && s.depth1xRtv && s.depth1xSrv) {
            /* Pass 0 (MSAA only): resolve the raw multisampled depth into the
               single-sample full-res R32F depth texture the other passes read.
               Unbind PS SRVs first so no view overlaps the new RTV. */
            ID3D10ShaderResourceView* nullSrvs[2] = { NULL, NULL };
            device->PSSetShaderResources(0, 2, nullSrvs);
            device->OMSetRenderTargets(1, &s.depth1xRtv, NULL);
            SetD3D10GTAOViewport(device, s.width, s.height);
            device->PSSetShader(resolvePs);
            device->PSSetShaderResources(0, 1, &depthSrc);
            device->Draw(3, 0);
            depthForPasses = s.depth1xSrv;
            if (!s.loggedMsaaActive) {
                s.loggedMsaaActive = true;
                Log(EE_LEVEL_INFO, "display: D3D10 GTAO: MSAA %ux depth "
                    "resolve active (sample 0 -> 1x R32F %ux%u; mask/blur/"
                    "apply run on the resolved depth)", hdrSamples, s.width,
                    s.height);
            }
        } else {
            depthForPasses = NULL;
            resolveUnavailable = true;
            if (!s.loggedResolveSkip) {
                s.loggedResolveSkip = true;
                Log(EE_LEVEL_INFO, "display: D3D10 GTAO: %ux MSAA depth-resolve "
                    "shader unavailable; AO skipped for this MSAA mode",
                    hdrSamples);
            }
        }
    }
    if (depthForPasses) {
        /* Pass 1: quarter-res horizon AO mask from raw R24 depth (1x) or the
           resolved 1x depth (MSAA). The previous history is bound on t1 so
           pixels with an empty/short history can freeze the dither pattern
           instead of rotating it. */
        device->OMSetRenderTargets(1, &s.aoRtv, NULL);
        SetD3D10GTAOViewport(device, s.aoWidth, s.aoHeight);
        device->PSSetShader(s.maskPs);
        const int histPrev = 1 - s.histCur;
        const int histNew = s.histCur;
        ID3D10ShaderResourceView* maskSrvs[2] = { depthForPasses,
                                                  s.histSrv[histPrev] };
        device->PSSetShaderResources(0, 2, maskSrvs);
        device->Draw(3, 0);

        /* Pass 2: temporal resolve against the reprojected previous frame. */
        device->OMSetRenderTargets(1, &s.histRtv[histNew], NULL);
        device->PSSetShader(s.temporalPs);
        ID3D10ShaderResourceView* tSrvs[2] = { s.aoSrv, s.histSrv[histPrev] };
        device->PSSetShaderResources(0, 2, tSrvs);
        device->Draw(3, 0);

        /* Pass 3: quarter-res depth-aware bilateral blur (packed AO+depth). */
        device->OMSetRenderTargets(1, &s.aoBlurRtv, NULL);
        device->PSSetShader(s.blurPs);
        device->PSSetShaderResources(0, 1, &s.histSrv[histNew]);
        device->Draw(3, 0);

        /* Pass 4: depth-aware AO upsample multiplied into the engine HDR
           target with alpha-preserving additive blending (no HDR copy and
           no scene colour read). */
        device->OMSetRenderTargets(1, &s.hdrRtv, NULL);
        SetD3D10GTAOViewport(device, s.width, s.height);
        device->PSSetShader(s.applyPs);
        ID3D10ShaderResourceView* applySrvs[2] = { s.aoBlurSrv,
                                                   depthForPasses };
        device->PSSetShaderResources(0, 2, applySrvs);
        device->OMSetBlendState(debugMode != 0 ? s.replaceRgbBlend
                                               : s.multiplyBlend,
                                NULL, 0xFFFFFFFF);
        device->Draw(3, 0);
    } else if (!resolveUnavailable && !s.loggedUnsupported) {
        s.loggedUnsupported = true;
        Log(EE_LEVEL_INFO, "display: D3D10 GTAO: raw depth resource is not "
            "usable; AO skipped");
    }

    if (savedRTVCount > 0) {
        device->OMSetRenderTargets(savedRTVCount, savedRTVs, savedDSV);
    } else {
        device->OMSetRenderTargets(0, NULL, savedDSV);
    }
    if (savedViewportCount > 0) {
        device->RSSetViewports(savedViewportCount, savedViewports);
    }
    device->IASetInputLayout(savedLayout);
    device->IASetPrimitiveTopology(savedTopology);
    device->GSSetShader(savedGS);
    device->VSSetShader(savedVS);
    device->PSSetShader(savedPS);
    device->PSSetConstantBuffers(0, 1, &savedCB);
    device->PSSetShaderResources(0, 3, savedSRVs);
    device->OMSetBlendState(savedBlend, savedBlendFactor, savedSampleMask);
    device->OMSetDepthStencilState(savedDepth, savedStencilRef);
    device->RSSetState(savedRaster);
    g_inD3D10InternalCall = false;

    for (UINT i = 0; i < D3D10_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i) {
        if (savedRTVs[i]) savedRTVs[i]->Release();
    }
    if (savedDSV) savedDSV->Release();
    if (savedVS) savedVS->Release();
    if (savedPS) savedPS->Release();
    if (savedGS) savedGS->Release();
    if (savedLayout) savedLayout->Release();
    if (savedBlend) savedBlend->Release();
    if (savedDepth) savedDepth->Release();
    if (savedRaster) savedRaster->Release();
    for (int i = 0; i < 3; ++i) {
        if (savedSRVs[i]) savedSRVs[i]->Release();
    }
    if (savedCB) savedCB->Release();

    if (!depthForPasses) {
        return;
    }
    s.histCur = 1 - s.histCur;
    s.histValid = true;
    s.histRanThisFrame = true;
    memcpy(s.prevViewProj, g_d3d10GTAOViewProj, sizeof(s.prevViewProj));
    memcpy(s.prevTrans, g_d3d10GTAOTrans, sizeof(s.prevTrans));
    ++s.frameIndex;
    if (!s.loggedActive) {
        s.loggedActive = true;
        Log(EE_LEVEL_INFO, "display: D3D10 GTAO active: quarter-res horizon "
            "AO + temporal resolve at %ux%u (mask %ux%u + edge-aware 5x5 "
            "denoise, Hilbert64+R2 noise, edge-weighted normals; %s; "
            "radius=%.0fcm bias=%.1f strength=%.2f steps=%d slices=%d "
            "fade=%.0f..%.0f; HDR pre-post multiply blend, scene alpha "
            "preserved)",
            s.width, s.height, s.aoWidth, s.aoHeight,
            hdrSamples > 1 ? "MSAA depth resolved to 1x R32F"
                           : "raw R24 depth",
            radius, bias, strength, steps, slices, fadeStart, fadeEnd);
    }
}

/* Called at the end of the four draw detours: a draw into the main scene
   depth resource means the depth prepass/scene passes produced fresh depth
   that the next main-scene depth clear should snapshot for AO. */
void D3D10GTAOOnDraw(D3D10DeviceEntry* entry) {
    if (!entry || g_inD3D10InternalCall || entry->redirectMode != 0) {
        return;
    }
    if (!g_visuals.gtao && g_visuals.gtaoDebug == 0) {
        return;
    }
    if (entry->mainSceneDsv && entry->engineDsv == entry->mainSceneDsv) {
        entry->mainSceneDepthDirty = true;
    }
}

void D3D10GTAOOnClear(D3D10DeviceEntry* entry, ID3D10DepthStencilView* dsv,
                      UINT flags) {
    if (!entry || !dsv || !entry->mainSceneDsv ||
        !(flags & D3D10_CLEAR_DEPTH)) {
        return;
    }
    if (!entry->mainSceneDepthDirty) {
        return;
    }
    if (!g_visuals.gtao && g_visuals.gtaoDebug == 0) {
        entry->mainSceneDepthDirty = false;
        return;
    }
    if (!D3D10SameDepthResource(entry->mainSceneDsv, dsv)) {
        return;
    }
    RunD3D10GTAO(entry, dsv);
    entry->mainSceneDepthDirty = false;
}

void D3D10GTAOEndFrame() {
    for (int i = 0; i < g_d3d10DeviceCount; ++i) {
        g_d3d10Devices[i].mainSceneDepthDirty = false;
    }
    /* A present without an AO pass (feature toggled off, MSAA/cinematic
       skip, startup) means the history no longer matches prevViewProj /
       prevTrans; restart accumulation on the next AO frame instead of
       reprojecting a stale history. */
    D3D10GTAOState& s = g_d3d10GTAO;
    if (!s.histRanThisFrame) {
        s.histValid = false;
    }
    s.histRanThisFrame = false;
}

void STDMETHODCALLTYPE D3D10ClearDepthStencilViewDetour(
    ID3D10Device* device, ID3D10DepthStencilView* dsv, UINT flags,
    FLOAT depth, UINT stencil) {
    D3D10DeviceEntry* entry = FindD3D10Device(device);
    if (entry && !g_inD3D10InternalCall) {
        D3D10GTAOOnClear(entry, dsv, flags);
        if ((flags & D3D10_CLEAR_DEPTH) != 0 && D3D10DsvIsReversed(dsv)) {
            /* The engine clears the depth buffer before uploading the next
               view's ViewProjection, so defer the depth part until the next
               main/reflection VP upload decides the depth convention. The
               stencil part clears immediately. */
            UINT cw = 0, ch = 0;
            DXGI_SAMPLE_DESC cs = { 1, 0 };
            DescribeD3D10DSV(dsv, &cw, &ch, &cs);
            const bool mainDepth = (entry->mainSceneDsv &&
                                    dsv == entry->mainSceneDsv) ||
                (cw && ch &&
                 ((g_outputWidth && cw == g_outputWidth && ch == g_outputHeight) ||
                  (g_d3d10SwapWidth && cw == g_d3d10SwapWidth &&
                   ch == g_d3d10SwapHeight)));
            if (mainDepth) {
                entry->pendingDepthClear = true;
                entry->pendingDepthClearDsv = dsv;
                entry->pendingDepthClearDepth = depth;
                entry->pendingDepthClearStencil = stencil;
                if ((flags & D3D10_CLEAR_STENCIL) != 0) {
                    ClearDepthStencilView10Fn realStencil =
                        (entry && entry->clearDepthStencilView)
                            ? entry->clearDepthStencilView
                            : g_realD3D10ClearDepthStencilView;
                    if (realStencil) {
                        realStencil(device, dsv, D3D10_CLEAR_STENCIL, depth,
                                    stencil);
                    }
                }
                return;
            }
            depth = 1.0f - depth;
        }
    }
    ClearDepthStencilView10Fn real = (entry && entry->clearDepthStencilView)
        ? entry->clearDepthStencilView : g_realD3D10ClearDepthStencilView;
    if (real) {
        real(device, dsv, flags, depth, stencil);
    }
}
