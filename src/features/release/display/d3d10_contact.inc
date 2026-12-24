/* ---- D3D10 true contact shadows (Wave 2, F-295; F-297) --------------------
   Three-pass screen-space ray march toward the main directional light using
   the shared scene depth copy (d3d10_depth.inc) and the captured main view-
   projection:
     1. half-resolution occlusion mask (RGBA16F) - reconstruct position and
        surface normal from depth, fade with distance, march each short ray
        toward the sun with depth-scaled bias/thickness;
     2. half-resolution depth-aware bilateral blur of the mask (averages the
        per-pixel ray jitter without bleeding across silhouettes);
     3. full-resolution depth-aware upsample + apply over a copy of the
        finished LDR backbuffer - skips sky pixels, rejects mask taps from a
        different surface, darkens the scene.
   Runs at Present before SMAA and the HUD overlay composite, so the HUD/F10
   panel stay untouched. Off by default; hidden visuals.ini keys
   (ContactShadows / ContactStrength / ContactDistance / ContactThickness /
   ContactBias / ContactFadeStart / ContactFadeEnd / ContactSteps /
   ContactDebug) tune it live. */

struct D3D10ContactState {
    ID3D10Device* ownerDevice;
    ID3D10Texture2D* colorCopy;
    ID3D10ShaderResourceView* colorCopySrv;
    ID3D10Texture2D* maskTexture;
    ID3D10RenderTargetView* maskRtv;
    ID3D10ShaderResourceView* maskSrv;
    ID3D10Texture2D* blurTexture;
    ID3D10RenderTargetView* blurRtv;
    ID3D10ShaderResourceView* blurSrv;
    UINT width;
    UINT height;
    UINT maskWidth;
    UINT maskHeight;
    DXGI_FORMAT format;
    ID3D10VertexShader* vs;
    ID3D10PixelShader* maskPs;
    ID3D10PixelShader* blurPs;
    ID3D10PixelShader* applyPs;
    ID3D10SamplerState* pointSampler;
    ID3D10SamplerState* linearSampler;
    ID3D10RasterizerState* raster;
    ID3D10DepthStencilState* depth;
    ID3D10Buffer* params;
    bool failed;
    bool loggedActive;
    bool loggedNoLight;
};
D3D10ContactState g_d3d10Contact;

struct EEContactConstants {
    float viewProj[16];
    float invViewProj[16];
    float c0[4];   /* x strength, y max distance, z thickness, w depth bias */
    float c1[4];   /* x unused, y steps, z unused, w debug mode */
    float c2[4];   /* xyz toward light, w fade start */
    float c3[4];   /* xy 1/backbuffer, zw mask size */
    float c4[4];   /* x depth width, y depth height, z linear A, w linear B */
    float c5[4];   /* xyz camera forward, w fade end */
    float c6[4];   /* xyz camera position */
};

void ReleaseD3D10ContactTargets() {
    D3D10ContactState& s = g_d3d10Contact;
    if (s.blurSrv) { s.blurSrv->Release(); s.blurSrv = NULL; }
    if (s.blurRtv) { s.blurRtv->Release(); s.blurRtv = NULL; }
    if (s.blurTexture) { s.blurTexture->Release(); s.blurTexture = NULL; }
    if (s.maskSrv) { s.maskSrv->Release(); s.maskSrv = NULL; }
    if (s.maskRtv) { s.maskRtv->Release(); s.maskRtv = NULL; }
    if (s.maskTexture) { s.maskTexture->Release(); s.maskTexture = NULL; }
    if (s.colorCopySrv) { s.colorCopySrv->Release(); s.colorCopySrv = NULL; }
    if (s.colorCopy) { s.colorCopy->Release(); s.colorCopy = NULL; }
    s.width = 0;
    s.height = 0;
    s.maskWidth = 0;
    s.maskHeight = 0;
    s.format = DXGI_FORMAT_UNKNOWN;
}

void ReleaseD3D10ContactAll() {
    D3D10ContactState& s = g_d3d10Contact;
    ReleaseD3D10ContactTargets();
    if (s.vs) { s.vs->Release(); s.vs = NULL; }
    if (s.maskPs) { s.maskPs->Release(); s.maskPs = NULL; }
    if (s.blurPs) { s.blurPs->Release(); s.blurPs = NULL; }
    if (s.applyPs) { s.applyPs->Release(); s.applyPs = NULL; }
    if (s.pointSampler) { s.pointSampler->Release(); s.pointSampler = NULL; }
    if (s.linearSampler) { s.linearSampler->Release(); s.linearSampler = NULL; }
    if (s.raster) { s.raster->Release(); s.raster = NULL; }
    if (s.depth) { s.depth->Release(); s.depth = NULL; }
    if (s.params) { s.params->Release(); s.params = NULL; }
    s.ownerDevice = NULL;
    s.failed = false;
    s.loggedNoLight = false;
}

bool CreateD3D10ContactStates(D3D10DeviceEntry* entry) {
    D3D10ContactState& s = g_d3d10Contact;
    if (!entry || !entry->device) {
        return false;
    }
    ID3D10Device* device = entry->device;
    if (s.ownerDevice && s.ownerDevice != device) {
        ReleaseD3D10ContactAll();
    }
    s.ownerDevice = device;
    if (s.failed) {
        return false;
    }
    CreateVertexShader10Fn realVS = entry->createVertexShader
        ? entry->createVertexShader : g_realD3D10CreateVertexShader;
    CreatePixelShader10Fn realPS = entry->createPixelShader
        ? entry->createPixelShader : g_realD3D10CreatePixelShader;
    CreateSamplerState10Fn realSampler = entry->createSamplerState
        ? entry->createSamplerState : g_realD3D10CreateSamplerState;
    if (!s.vs) {
        if (!realVS || FAILED(realVS(device, kD3D10OverlayVS,
                                     sizeof(kD3D10OverlayVS), &s.vs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: vertex shader "
                "creation failed; contact shadows disabled");
            return false;
        }
    }
    if (!s.maskPs) {
        if (!realPS || FAILED(realPS(device, kD3D10ContactMaskPS,
                                     sizeof(kD3D10ContactMaskPS), &s.maskPs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: mask pixel "
                "shader creation failed; contact shadows disabled");
            return false;
        }
    }
    if (!s.blurPs) {
        if (!realPS || FAILED(realPS(device, kD3D10ContactBlurPS,
                                     sizeof(kD3D10ContactBlurPS), &s.blurPs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: blur pixel "
                "shader creation failed; contact shadows disabled");
            return false;
        }
    }
    if (!s.applyPs) {
        if (!realPS || FAILED(realPS(device, kD3D10ContactApplyPS,
                                     sizeof(kD3D10ContactApplyPS), &s.applyPs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: apply pixel "
                "shader creation failed; contact shadows disabled");
            return false;
        }
    }
    if (!s.pointSampler || !s.linearSampler) {
        D3D10_SAMPLER_DESC sd;
        ZeroMemory(&sd, sizeof(sd));
        sd.Filter = D3D10_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = D3D10_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D10_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D10_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D10_COMPARISON_NEVER;
        sd.MaxLOD = D3D10_FLOAT32_MAX;
        if (!realSampler || FAILED(realSampler(device, &sd, &s.pointSampler))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: point sampler "
                "creation failed; contact shadows disabled");
            return false;
        }
        sd.Filter = D3D10_FILTER_MIN_MAG_MIP_LINEAR;
        if (FAILED(realSampler(device, &sd, &s.linearSampler))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: linear sampler "
                "creation failed; contact shadows disabled");
            return false;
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
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: rasterizer "
                "state creation failed; contact shadows disabled");
            return false;
        }
    }
    if (!s.depth) {
        D3D10_DEPTH_STENCIL_DESC depth;
        ZeroMemory(&depth, sizeof(depth));
        depth.DepthEnable = FALSE;
        depth.StencilEnable = FALSE;
        if (FAILED(device->CreateDepthStencilState(&depth, &s.depth))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: depth-stencil "
                "state creation failed; contact shadows disabled");
            return false;
        }
    }
    if (!s.params) {
        D3D10_BUFFER_DESC buffer;
        ZeroMemory(&buffer, sizeof(buffer));
        buffer.ByteWidth = sizeof(EEContactConstants);
        buffer.Usage = D3D10_USAGE_DEFAULT;
        buffer.BindFlags = D3D10_BIND_CONSTANT_BUFFER;
        if (FAILED(device->CreateBuffer(&buffer, NULL, &s.params))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: constant "
                "buffer creation failed; contact shadows disabled");
            return false;
        }
    }
    return true;
}

bool EnsureD3D10ContactTargets(D3D10DeviceEntry* entry, UINT width,
                               UINT height, DXGI_FORMAT format) {
    D3D10ContactState& s = g_d3d10Contact;
    const UINT maskWidth = (width + 1) / 2;
    const UINT maskHeight = (height + 1) / 2;
    if (s.colorCopy && s.colorCopySrv && s.maskTexture && s.maskRtv &&
        s.maskSrv && s.blurTexture && s.blurRtv && s.blurSrv &&
        s.width == width && s.height == height &&
        s.maskWidth == maskWidth && s.maskHeight == maskHeight &&
        s.format == format) {
        return true;
    }
    ReleaseD3D10ContactTargets();
    ID3D10Device* device = entry->device;
    D3D10_TEXTURE2D_DESC td;
    ZeroMemory(&td, sizeof(td));
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = format;
    td.SampleDesc.Count = 1;
    td.Usage = D3D10_USAGE_DEFAULT;
    td.BindFlags = D3D10_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&td, NULL, &s.colorCopy)) ||
        !s.colorCopy ||
        FAILED(device->CreateShaderResourceView(s.colorCopy, NULL,
                                                &s.colorCopySrv)) ||
        !s.colorCopySrv) {
        Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: scene copy "
            "creation failed (%ux%u fmt %u)", width, height, (unsigned)format);
        ReleaseD3D10ContactTargets();
        return false;
    }
    D3D10_TEXTURE2D_DESC md;
    ZeroMemory(&md, sizeof(md));
    md.Width = maskWidth;
    md.Height = maskHeight;
    md.MipLevels = 1;
    md.ArraySize = 1;
    md.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    md.SampleDesc.Count = 1;
    md.Usage = D3D10_USAGE_DEFAULT;
    md.BindFlags = D3D10_BIND_RENDER_TARGET | D3D10_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&md, NULL, &s.maskTexture)) ||
        !s.maskTexture ||
        FAILED(device->CreateRenderTargetView(s.maskTexture, NULL,
                                              &s.maskRtv)) || !s.maskRtv ||
        FAILED(device->CreateShaderResourceView(s.maskTexture, NULL,
                                                &s.maskSrv)) || !s.maskSrv) {
        Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: occlusion mask "
            "creation failed (%ux%u)", maskWidth, maskHeight);
        ReleaseD3D10ContactTargets();
        return false;
    }
    md.BindFlags = D3D10_BIND_RENDER_TARGET | D3D10_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&md, NULL, &s.blurTexture)) ||
        !s.blurTexture ||
        FAILED(device->CreateRenderTargetView(s.blurTexture, NULL,
                                              &s.blurRtv)) || !s.blurRtv ||
        FAILED(device->CreateShaderResourceView(s.blurTexture, NULL,
                                                &s.blurSrv)) || !s.blurSrv) {
        Log(EE_LEVEL_WARN, "display: D3D10 contact shadows: blur mask "
            "creation failed (%ux%u)", maskWidth, maskHeight);
        ReleaseD3D10ContactTargets();
        return false;
    }
    s.width = width;
    s.height = height;
    s.maskWidth = maskWidth;
    s.maskHeight = maskHeight;
    s.format = format;
    return true;
}

void RunD3D10ContactShadows(IDXGISwapChain* swapChain) {
    D3D10ContactState& c = g_d3d10Contact;
    if ((!g_visuals.contactShadows && g_visuals.contactDebug == 0) ||
        !swapChain || g_inD3D10InternalCall) {
        return;
    }
    const D3D10SceneDepthState& d = g_d3d10SceneDepth;
    if (!d.ownerDevice || !d.valid || !d.viewValid ||
        d.serial != g_d3d10FrameSerial) {
        return;
    }
    D3D10DeviceEntry* entry = NULL;
    for (int i = 0; i < g_d3d10DeviceCount; ++i) {
        if (g_d3d10Devices[i].device == d.ownerDevice) {
            entry = &g_d3d10Devices[i];
            break;
        }
    }
    if (!entry || !entry->device) {
        return;
    }
    const int debugMode = (int)(g_visuals.contactDebug < 0 ? 0 :
                                (g_visuals.contactDebug > 3 ? 3 :
                                 g_visuals.contactDebug));
    if (!d.lightValid && debugMode != 2 && debugMode != 3) {
        if (!c.loggedNoLight) {
            c.loggedNoLight = true;
            Log(EE_LEVEL_WARN, "display: D3D10 contact shadows skipped: no "
                "directional light direction was captured from the engine");
        }
        return;
    }
    if (c.failed && c.ownerDevice == entry->device) {
        return;
    }
    ID3D10Texture2D* backbuffer = NULL;
    if (FAILED(swapChain->GetBuffer(0, __uuidof(ID3D10Texture2D),
                                    (void**)&backbuffer)) || !backbuffer) {
        return;
    }
    D3D10_TEXTURE2D_DESC bbDesc;
    ZeroMemory(&bbDesc, sizeof(bbDesc));
    backbuffer->GetDesc(&bbDesc);
    if (bbDesc.SampleDesc.Count > 1 || !bbDesc.Width || !bbDesc.Height ||
        (bbDesc.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
         bbDesc.Format != DXGI_FORMAT_R10G10B10A2_UNORM)) {
        backbuffer->Release();
        return;
    }
    if (!CreateD3D10ContactStates(entry) ||
        !EnsureD3D10ContactTargets(entry, bbDesc.Width, bbDesc.Height,
                                   bbDesc.Format)) {
        backbuffer->Release();
        return;
    }
    ID3D10RenderTargetView* bbRtv = NULL;
    if (FAILED(entry->device->CreateRenderTargetView(backbuffer, NULL, &bbRtv)) ||
        !bbRtv) {
        backbuffer->Release();
        return;
    }

    const float strength = (g_visuals.contactStrength < 0.0f) ? 0.0f :
        ((g_visuals.contactStrength > 1.0f) ? 1.0f : g_visuals.contactStrength);
    const float maxDist = (g_visuals.contactDistance < 1.0f) ? 1.0f :
        ((g_visuals.contactDistance > 500.0f) ? 500.0f : g_visuals.contactDistance);
    const float thickness = (g_visuals.contactThickness < 1.0f) ? 1.0f :
        ((g_visuals.contactThickness > 500.0f) ? 500.0f : g_visuals.contactThickness);
    const float bias = (g_visuals.contactBias < 0.0f) ? 0.0f :
        ((g_visuals.contactBias > 50.0f) ? 50.0f : g_visuals.contactBias);
    float fadeStart = g_visuals.contactFadeStart;
    if (fadeStart < 50.0f) fadeStart = 50.0f;
    float fadeEnd = g_visuals.contactFadeEnd;
    if (fadeEnd < fadeStart + 50.0f) fadeEnd = fadeStart + 50.0f;
    int steps = g_visuals.contactSteps;
    if (steps < 2) steps = 2;
    if (steps > 48) steps = 48;

    EEContactConstants k;
    ZeroMemory(&k, sizeof(k));
    memcpy(k.viewProj, d.viewProj, sizeof(k.viewProj));
    memcpy(k.invViewProj, d.invViewProj, sizeof(k.invViewProj));
    k.c0[0] = strength;
    k.c0[1] = maxDist;
    k.c0[2] = thickness;
    k.c0[3] = bias;
    k.c1[0] = 0.0f;
    k.c1[1] = (float)steps;
    k.c1[2] = 0.0f;
    k.c1[3] = (float)debugMode;
    k.c2[0] = d.towardLight[0];
    k.c2[1] = d.towardLight[1];
    k.c2[2] = d.towardLight[2];
    k.c2[3] = fadeStart;
    k.c3[0] = 1.0f / (float)bbDesc.Width;
    k.c3[1] = 1.0f / (float)bbDesc.Height;
    k.c3[2] = (float)c.maskWidth;
    k.c3[3] = (float)c.maskHeight;
    k.c4[0] = (float)d.width;
    k.c4[1] = (float)d.height;
    k.c4[2] = d.linearA;
    k.c4[3] = d.linearB;
    k.c5[0] = d.forward[0];
    k.c5[1] = d.forward[1];
    k.c5[2] = d.forward[2];
    k.c5[3] = fadeEnd;
    k.c6[0] = d.camPos[0];
    k.c6[1] = d.camPos[1];
    k.c6[2] = d.camPos[2];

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
    ID3D10SamplerState* savedSamplers[2] = { NULL, NULL };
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
    device->PSGetSamplers(0, 2, savedSamplers);
    device->PSGetShaderResources(0, 3, savedSRVs);
    device->PSGetConstantBuffers(0, 1, &savedCB);
    device->IAGetPrimitiveTopology(&savedTopology);
    device->RSGetViewports(&savedViewportCount, savedViewports);

    device->CopyResource(c.colorCopy, backbuffer);
    device->UpdateSubresource(c.params, 0, NULL, &k, 0, 0);

    device->IASetInputLayout(NULL);
    device->IASetPrimitiveTopology(D3D10_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    device->GSSetShader(NULL);
    device->VSSetShader(c.vs);
    device->OMSetBlendState(NULL, NULL, 0xFFFFFFFF);
    device->OMSetDepthStencilState(c.depth, 0);
    device->RSSetState(c.raster);
    device->PSSetConstantBuffers(0, 1, &c.params);

    /* Pass 1: half-resolution occlusion mask. */
    D3D10_VIEWPORT maskVp;
    maskVp.TopLeftX = 0;
    maskVp.TopLeftY = 0;
    maskVp.Width = c.maskWidth;
    maskVp.Height = c.maskHeight;
    maskVp.MinDepth = 0.0f;
    maskVp.MaxDepth = 1.0f;
    device->RSSetViewports(1, &maskVp);
    device->PSSetShader(c.maskPs);
    device->PSSetSamplers(0, 1, &c.pointSampler);
    device->PSSetShaderResources(0, 1, &d.copySrv);
    device->OMSetRenderTargets(1, &c.maskRtv, NULL);
    device->Draw(3, 0);

    /* Pass 2: half-resolution depth-aware bilateral blur. Switch the render
       target before binding the mask SRV: binding an SRV whose resource is
       still an active render target makes D3D10 silently null the SRV slot. */
    device->OMSetRenderTargets(1, &c.blurRtv, NULL);
    device->PSSetShader(c.blurPs);
    ID3D10ShaderResourceView* blurSrvs[2] = { c.maskSrv, d.copySrv };
    device->PSSetShaderResources(0, 2, blurSrvs);
    device->Draw(3, 0);

    /* Pass 3: full-resolution depth-aware apply over the copied scene colour. */
    D3D10_VIEWPORT vp;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = bbDesc.Width;
    vp.Height = bbDesc.Height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    device->RSSetViewports(1, &vp);
    device->OMSetRenderTargets(1, &bbRtv, NULL);
    device->PSSetShader(c.applyPs);
    ID3D10SamplerState* samplers[2] = { c.pointSampler, c.linearSampler };
    device->PSSetSamplers(0, 2, samplers);
    ID3D10ShaderResourceView* srvs[3] = { c.colorCopySrv, c.blurSrv,
                                          d.copySrv };
    device->PSSetShaderResources(0, 3, srvs);
    device->Draw(3, 0);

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
    device->PSSetSamplers(0, 2, savedSamplers);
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
    if (savedSamplers[0]) savedSamplers[0]->Release();
    if (savedSamplers[1]) savedSamplers[1]->Release();
    for (int i = 0; i < 3; ++i) {
        if (savedSRVs[i]) savedSRVs[i]->Release();
    }
    if (savedCB) savedCB->Release();
    bbRtv->Release();
    backbuffer->Release();

    if (!c.loggedActive && debugMode == 0) {
        c.loggedActive = true;
        Log(EE_LEVEL_INFO, "display: D3D10 contact shadows active: screen-"
            "space ray march toward the sun at %ux%u (mask %ux%u + depth-"
            "aware blur, strength=%.2f distance=%.1f thickness=%.1f "
            "bias=%.2f fade=%.0f..%.0f steps=%d; before SMAA and the HUD "
            "overlay)", bbDesc.Width, bbDesc.Height, c.maskWidth,
            c.maskHeight, strength, maxDist, thickness, bias, fadeStart,
            fadeEnd, steps);
    }
}
