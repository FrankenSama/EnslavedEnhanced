/* ---- D3D10 native post-AA: SMAA 1x (F-294) --------------------------------
   Replaces the simplified CMAA local-shape pass with the MIT-licensed SMAA 1x
   reference algorithm (edge detection -> blending weights -> neighborhood
   blending), compiled for SM4 from src/shaders/postaa/ee_postaa_smaa.hlsl
   (SMAA_PRESET_HIGH, luma edge detection; rebuild with
   src/shaders/postaa/rebuild.ps1). Runs over the finished LDR
   backbuffer at Present, before the HUD overlay composite so the HUD and F10
   panel stay untouched. Off by default (visuals.ini PostAA=1 or the F10
   Visuals tab). Only Present-time device state is touched and restored. */
#include "d3d10_smaa_data.inc"

struct D3D10PostAAState {
    ID3D10Device* ownerDevice;
    UINT width;
    UINT height;
    DXGI_FORMAT format;
    ID3D10Texture2D* sceneCopy;
    ID3D10ShaderResourceView* sceneSrv;
    ID3D10Texture2D* edgesTexture;
    ID3D10RenderTargetView* edgesRtv;
    ID3D10ShaderResourceView* edgesSrv;
    ID3D10Texture2D* blendTexture;
    ID3D10RenderTargetView* blendRtv;
    ID3D10ShaderResourceView* blendSrv;
    ID3D10Texture2D* areaTexture;
    ID3D10ShaderResourceView* areaSrv;
    ID3D10Texture2D* searchTexture;
    ID3D10ShaderResourceView* searchSrv;
    ID3D10VertexShader* vs;
    ID3D10PixelShader* edgePs;
    ID3D10PixelShader* weightPs;
    ID3D10PixelShader* finalPs;
    ID3D10SamplerState* linearSampler;
    ID3D10SamplerState* pointSampler;
    ID3D10RasterizerState* raster;
    ID3D10DepthStencilState* depth;
    ID3D10Buffer* params;
    bool failed;
    bool targetFailed;
    UINT failedWidth;
    UINT failedHeight;
    DXGI_FORMAT failedFormat;
    bool loggedActive;
    bool loggedUnsupportedFormat;
};
D3D10PostAAState g_d3d10PostAA;

void ReleaseD3D10PostAATargets() {
    D3D10PostAAState& s = g_d3d10PostAA;
    if (s.sceneSrv) { s.sceneSrv->Release(); s.sceneSrv = NULL; }
    if (s.sceneCopy) { s.sceneCopy->Release(); s.sceneCopy = NULL; }
    if (s.edgesRtv) { s.edgesRtv->Release(); s.edgesRtv = NULL; }
    if (s.edgesSrv) { s.edgesSrv->Release(); s.edgesSrv = NULL; }
    if (s.edgesTexture) { s.edgesTexture->Release(); s.edgesTexture = NULL; }
    if (s.blendRtv) { s.blendRtv->Release(); s.blendRtv = NULL; }
    if (s.blendSrv) { s.blendSrv->Release(); s.blendSrv = NULL; }
    if (s.blendTexture) { s.blendTexture->Release(); s.blendTexture = NULL; }
    s.width = 0;
    s.height = 0;
    s.format = DXGI_FORMAT_UNKNOWN;
}

void ReleaseD3D10PostAAStates() {
    D3D10PostAAState& s = g_d3d10PostAA;
    ReleaseD3D10PostAATargets();
    if (s.areaSrv) { s.areaSrv->Release(); s.areaSrv = NULL; }
    if (s.areaTexture) { s.areaTexture->Release(); s.areaTexture = NULL; }
    if (s.searchSrv) { s.searchSrv->Release(); s.searchSrv = NULL; }
    if (s.searchTexture) { s.searchTexture->Release(); s.searchTexture = NULL; }
    if (s.vs) { s.vs->Release(); s.vs = NULL; }
    if (s.edgePs) { s.edgePs->Release(); s.edgePs = NULL; }
    if (s.weightPs) { s.weightPs->Release(); s.weightPs = NULL; }
    if (s.finalPs) { s.finalPs->Release(); s.finalPs = NULL; }
    if (s.linearSampler) { s.linearSampler->Release(); s.linearSampler = NULL; }
    if (s.pointSampler) { s.pointSampler->Release(); s.pointSampler = NULL; }
    if (s.raster) { s.raster->Release(); s.raster = NULL; }
    if (s.depth) { s.depth->Release(); s.depth = NULL; }
    if (s.params) { s.params->Release(); s.params = NULL; }
    s.ownerDevice = NULL;
    s.failed = false;
    s.targetFailed = false;
    s.failedWidth = 0;
    s.failedHeight = 0;
    s.failedFormat = DXGI_FORMAT_UNKNOWN;
}

bool CreateD3D10PostAAStates(D3D10DeviceEntry* entry) {
    D3D10PostAAState& s = g_d3d10PostAA;
    if (!entry || !entry->device) {
        return false;
    }
    ID3D10Device* device = entry->device;
    if (s.ownerDevice && s.ownerDevice != device) {
        ReleaseD3D10PostAAStates();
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
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: vertex shader "
                "creation failed; post-AA disabled");
            return false;
        }
    }
    if (!s.edgePs) {
        if (!realPS || FAILED(realPS(device, kD3D10SMAAEdgePS,
                                     sizeof(kD3D10SMAAEdgePS), &s.edgePs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: SMAA edge shader "
                "creation failed; post-AA disabled");
            return false;
        }
    }
    if (!s.weightPs) {
        if (!realPS || FAILED(realPS(device, kD3D10SMAAWeightPS,
                                     sizeof(kD3D10SMAAWeightPS),
                                     &s.weightPs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: SMAA weight shader "
                "creation failed; post-AA disabled");
            return false;
        }
    }
    if (!s.finalPs) {
        if (!realPS || FAILED(realPS(device, kD3D10SMAANeighborhoodPS,
                                     sizeof(kD3D10SMAANeighborhoodPS),
                                     &s.finalPs))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: SMAA neighborhood "
                "shader creation failed; post-AA disabled");
            return false;
        }
    }
    if (!s.linearSampler) {
        D3D10_SAMPLER_DESC sd;
        ZeroMemory(&sd, sizeof(sd));
        sd.Filter = D3D10_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU = D3D10_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D10_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D10_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D10_COMPARISON_NEVER;
        sd.MaxLOD = D3D10_FLOAT32_MAX;
        if (!realSampler || FAILED(realSampler(device, &sd, &s.linearSampler))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: linear sampler "
                "creation failed; post-AA disabled");
            return false;
        }
    }
    if (!s.pointSampler) {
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
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: point sampler "
                "creation failed; post-AA disabled");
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
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: rasterizer state "
                "creation failed; post-AA disabled");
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
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: depth-stencil state "
                "creation failed; post-AA disabled");
            return false;
        }
    }
    if (!s.params) {
        D3D10_BUFFER_DESC buffer;
        ZeroMemory(&buffer, sizeof(buffer));
        buffer.ByteWidth = sizeof(float) * 4;
        buffer.Usage = D3D10_USAGE_DEFAULT;
        buffer.BindFlags = D3D10_BIND_CONSTANT_BUFFER;
        if (FAILED(device->CreateBuffer(&buffer, NULL, &s.params))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: constant buffer "
                "creation failed; post-AA disabled");
            return false;
        }
    }
    if (!s.areaTexture) {
        D3D10_TEXTURE2D_DESC td;
        ZeroMemory(&td, sizeof(td));
        td.Width = 160;
        td.Height = 560;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D10_USAGE_DEFAULT;
        td.BindFlags = D3D10_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&td, NULL, &s.areaTexture)) ||
            !s.areaTexture ||
            FAILED(device->CreateShaderResourceView(s.areaTexture, NULL,
                                                    &s.areaSrv)) ||
            !s.areaSrv) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: SMAA area texture "
                "creation failed; post-AA disabled");
            return false;
        }
        device->UpdateSubresource(s.areaTexture, 0, NULL, kD3D10SMAAAreaTex,
                                  160 * 2, 0);
    }
    if (!s.searchTexture) {
        D3D10_TEXTURE2D_DESC td;
        ZeroMemory(&td, sizeof(td));
        td.Width = 64;
        td.Height = 16;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D10_USAGE_DEFAULT;
        td.BindFlags = D3D10_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&td, NULL, &s.searchTexture)) ||
            !s.searchTexture ||
            FAILED(device->CreateShaderResourceView(s.searchTexture, NULL,
                                                    &s.searchSrv)) ||
            !s.searchSrv) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA: SMAA search texture "
                "creation failed; post-AA disabled");
            return false;
        }
        device->UpdateSubresource(s.searchTexture, 0, NULL,
                                  kD3D10SMAASearchTex, 64, 0);
    }
    return true;
}

bool EnsureD3D10PostAATargets(D3D10DeviceEntry* entry, UINT width,
                              UINT height, DXGI_FORMAT format) {
    D3D10PostAAState& s = g_d3d10PostAA;
    if (s.sceneCopy && s.sceneSrv && s.edgesTexture && s.edgesRtv &&
        s.edgesSrv && s.blendTexture && s.blendRtv && s.blendSrv &&
        s.width == width && s.height == height && s.format == format) {
        return true;
    }
    /* Do not retry (and log) a failing target allocation every frame for the
       same size/format; wait until the backbuffer changes. */
    if (s.targetFailed && s.failedWidth == width &&
        s.failedHeight == height && s.failedFormat == format) {
        return false;
    }
    s.targetFailed = false;
    ReleaseD3D10PostAATargets();
    if (!entry || !entry->device || !width || !height) {
        return false;
    }
    if (format != DXGI_FORMAT_R8G8B8A8_UNORM &&
        format != DXGI_FORMAT_R10G10B10A2_UNORM) {
        if (!s.loggedUnsupportedFormat) {
            s.loggedUnsupportedFormat = true;
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA skipped: backbuffer "
                "format %u is not supported", (unsigned)format);
        }
        return false;
    }
    UINT support = 0;
    if (FAILED(entry->device->CheckFormatSupport(format, &support)) ||
        !(support & D3D10_FORMAT_SUPPORT_SHADER_SAMPLE)) {
        if (!s.loggedUnsupportedFormat) {
            s.loggedUnsupportedFormat = true;
            Log(EE_LEVEL_WARN, "display: D3D10 post-AA skipped: backbuffer "
                "format %u is not shader-sampleable", (unsigned)format);
        }
        return false;
    }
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
    if (FAILED(device->CreateTexture2D(&td, NULL, &s.sceneCopy)) ||
        !s.sceneCopy ||
        FAILED(device->CreateShaderResourceView(s.sceneCopy, NULL,
                                                &s.sceneSrv)) ||
        !s.sceneSrv) {
        Log(EE_LEVEL_WARN, "display: D3D10 post-AA: scene copy target "
            "creation failed (%ux%u fmt=%u); disabled until the backbuffer "
            "size/format changes", width, height, (unsigned)format);
        ReleaseD3D10PostAATargets();
        s.targetFailed = true;
        s.failedWidth = width;
        s.failedHeight = height;
        s.failedFormat = format;
        return false;
    }
    D3D10_TEXTURE2D_DESC ed = td;
    ed.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    ed.BindFlags = D3D10_BIND_RENDER_TARGET | D3D10_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&ed, NULL, &s.edgesTexture)) ||
        !s.edgesTexture ||
        FAILED(device->CreateRenderTargetView(s.edgesTexture, NULL,
                                              &s.edgesRtv)) ||
        !s.edgesRtv ||
        FAILED(device->CreateShaderResourceView(s.edgesTexture, NULL,
                                                &s.edgesSrv)) ||
        !s.edgesSrv ||
        FAILED(device->CreateTexture2D(&ed, NULL, &s.blendTexture)) ||
        !s.blendTexture ||
        FAILED(device->CreateRenderTargetView(s.blendTexture, NULL,
                                              &s.blendRtv)) ||
        !s.blendRtv ||
        FAILED(device->CreateShaderResourceView(s.blendTexture, NULL,
                                                &s.blendSrv)) ||
        !s.blendSrv) {
        Log(EE_LEVEL_WARN, "display: D3D10 post-AA: SMAA intermediate target "
            "creation failed (%ux%u); disabled until the backbuffer size/format "
            "changes", width, height);
        ReleaseD3D10PostAATargets();
        s.targetFailed = true;
        s.failedWidth = width;
        s.failedHeight = height;
        s.failedFormat = format;
        return false;
    }
    s.width = width;
    s.height = height;
    s.format = format;
    return true;
}

void ResetD3D10PostAAFailure() {
    g_d3d10PostAA.targetFailed = false;
}

D3D10DeviceEntry* FindD3D10PostAADevice() {
    /* The live swap-chain device is the only one guaranteed alive; stale
       probe entries may remain in the table. */
    if (g_d3d10LiveDevice) {
        for (int i = 0; i < g_d3d10DeviceCount; ++i) {
            if (g_d3d10Devices[i].device == g_d3d10LiveDevice) {
                return &g_d3d10Devices[i];
            }
        }
    }
    for (int i = 0; i < g_d3d10DeviceCount; ++i) {
        if (g_d3d10Devices[i].device &&
            (g_d3d10Devices[i].overlay.usedThisFrame ||
             g_d3d10Devices[i].canvasOverlay.usedThisFrame)) {
            return &g_d3d10Devices[i];
        }
    }
    for (int i = g_d3d10DeviceCount - 1; i >= 0; --i) {
        if (g_d3d10Devices[i].device) {
            return &g_d3d10Devices[i];
        }
    }
    return NULL;
}

void RunD3D10PostAA(IDXGISwapChain* swapChain) {
    D3D10PostAAState& s = g_d3d10PostAA;
    if (!g_visuals.postAA || !swapChain || g_inD3D10InternalCall) {
        return;
    }
    D3D10DeviceEntry* entry = FindD3D10PostAADevice();
    if (!entry || !entry->device) {
        return;
    }
    if (s.failed && s.ownerDevice == entry->device) {
        return;
    }
    ID3D10Device* device = entry->device;
    D3D10_TEXTURE2D_DESC bbDesc;
    ZeroMemory(&bbDesc, sizeof(bbDesc));
    ID3D10Texture2D* backbuffer = NULL;   /* borrowed from the RTV cache */
    ID3D10RenderTargetView* bbRtv =
        AcquireD3D10BackBufferRtv(device, swapChain, &bbDesc, &backbuffer);
    if (!bbRtv || !backbuffer) {
        return;
    }
    if (bbDesc.SampleDesc.Count > 1 || !bbDesc.Width || !bbDesc.Height) {
        return;
    }
    if (!CreateD3D10PostAAStates(entry) ||
        !EnsureD3D10PostAATargets(entry, bbDesc.Width, bbDesc.Height,
                                  bbDesc.Format)) {
        return;
    }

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
    ID3D10ShaderResourceView* savedSRVs[5] = { NULL, NULL, NULL, NULL, NULL };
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
    device->PSGetShaderResources(0, 5, savedSRVs);
    device->PSGetConstantBuffers(0, 1, &savedCB);
    device->IAGetPrimitiveTopology(&savedTopology);
    device->RSGetViewports(&savedViewportCount, savedViewports);

    const float params[4] = {
        1.0f / (float)bbDesc.Width, 1.0f / (float)bbDesc.Height,
        (float)bbDesc.Width, (float)bbDesc.Height
    };
    device->UpdateSubresource(s.params, 0, NULL, params, 0, 0);
    D3D10_VIEWPORT vp;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = bbDesc.Width;
    vp.Height = bbDesc.Height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    device->RSSetViewports(1, &vp);
    device->IASetInputLayout(NULL);
    device->IASetPrimitiveTopology(D3D10_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    device->GSSetShader(NULL);
    device->VSSetShader(s.vs);
    ID3D10SamplerState* samplers[2] = { s.linearSampler, s.pointSampler };
    device->PSSetSamplers(0, 2, samplers);
    device->PSSetConstantBuffers(0, 1, &s.params);
    device->OMSetBlendState(NULL, NULL, 0xFFFFFFFF);
    device->OMSetDepthStencilState(s.depth, 0);
    device->RSSetState(s.raster);

    const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    /* Pass 1: luma edge detection -> edgesTex. */
    device->OMSetRenderTargets(1, &s.edgesRtv, NULL);
    device->ClearRenderTargetView(s.edgesRtv, clear);
    device->CopyResource(s.sceneCopy, backbuffer);
    device->PSSetShader(s.edgePs);
    device->PSSetShaderResources(0, 1, &s.sceneSrv);
    device->Draw(3, 0);

    /* Pass 2: blending weights -> blendTex (edgesTex + area/search LUTs).
       The weight shader has no discard and overwrites every pixel, so the
       old blendTex content does not need a full-res clear. */
    device->OMSetRenderTargets(1, &s.blendRtv, NULL);
    device->PSSetShader(s.weightPs);
    device->PSSetShaderResources(1, 1, &s.edgesSrv);
    device->PSSetShaderResources(3, 1, &s.areaSrv);
    device->PSSetShaderResources(4, 1, &s.searchSrv);
    device->Draw(3, 0);

    /* Pass 3: neighborhood blending -> backbuffer. */
    device->OMSetRenderTargets(1, &bbRtv, NULL);
    device->PSSetShader(s.finalPs);
    device->PSSetShaderResources(0, 1, &s.sceneSrv);
    device->PSSetShaderResources(2, 1, &s.blendSrv);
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
    device->PSSetShaderResources(0, 5, savedSRVs);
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
    for (int i = 0; i < 5; ++i) {
        if (savedSRVs[i]) savedSRVs[i]->Release();
    }
    if (savedCB) savedCB->Release();
    /* bbRtv/backbuffer are owned by the shared backbuffer RTV cache. */

    if (!s.loggedActive) {
        s.loggedActive = true;
        Log(EE_LEVEL_INFO, "display: D3D10 post-AA active: SMAA 1x HIGH "
            "(edge/weights/neighborhood) at %ux%u (format %u, before HUD "
            "overlay)", bbDesc.Width, bbDesc.Height, (unsigned)bbDesc.Format);
    }
}
