/* ---- D3D10 shared scene depth, camera and light capture (Wave 2, F-295; F-297) ----
   The main scene depth is snapshotted right before the engine clears it (the
   second ClearDepthStencilView of the frame, after the scene passes) into a
   shared R32_FLOAT device-Z texture that depth-dependent visual passes sample
   at Present through tools/shadercompile/ee_scene_depth.hlsl.
   Primary source (F-297): the real main scene depth resource (R24G8_TYPELESS,
   viewed as R24_UNORM_X8_TYPELESS), copied by a full-res draw. The F-295 probe
   reported zero because it bound the depth SRV while the scene DSV was still
   active; switching OM to the copy target (DSV unbound) first makes direct
   sampling and CopyResource read valid 24-bit depth under DXVK 3.2.
   Fallback (MSAA / unsupported formats): the engine's scene-colour alpha.
   EncodeFloatW stores alpha = DepthMul + DepthAdd / W; for this infinite-far
   projection that is alpha = linearB - deviceZ (NOT 1/W: the F-295 decode
   multiplied alpha by linearA again, shrinking the decoded world ~10x and
   making every world-unit parameter ~10x too large). The corrected fallback
   decodes deviceZ = linearB - alpha.

   The main view-projection, camera basis and directional light direction come
   from the engine's constant-buffer uploads already observed for the water-
   reflection and shader work:
     - 96-byte VSOffsetConstants: 4x4 ViewProjection, padding, then
       PreViewTranslation (x, y, z, 1);
     - 2560-byte global shader-constants buffer: -PreViewTranslation at byte
       offset 128 and the directional light travel direction at byte offset
       176 (x, y, z; world Z up).
   Single-sample scene depth uses the raw R24 depth buffer; MSAA targets fall
   back to the resolved scene-colour alpha converted with linearA/linearB.
   The depth-dependent passes stay off unless enabled and fail open when the
   view or light data is unavailable. */

#include "d3d10_depth_data.inc"

struct D3D10SceneDepthState {
    ID3D10Device* ownerDevice;
    ID3D10Texture2D* hdrCopy;
    ID3D10ShaderResourceView* hdrCopySrv;
    ID3D10Resource* hdrSrcResource;
    ID3D10ShaderResourceView* hdrSrcSrv;
    ID3D10Resource* depthSrcResource;
    ID3D10ShaderResourceView* depthSrcSrv;
    ID3D10Texture2D* copyTexture;
    ID3D10RenderTargetView* copyRtv;
    ID3D10ShaderResourceView* copySrv;
    UINT width;
    UINT height;
    ID3D10VertexShader* vs;
    ID3D10PixelShader* ps;
    ID3D10PixelShader* psRaw;
    bool usingRawDepth;
    ID3D10SamplerState* pointSampler;
    ID3D10RasterizerState* raster;
    ID3D10DepthStencilState* depth;
    ID3D10Buffer* params;
    bool failed;
    bool loggedActive;
    bool loggedLight;
    bool loggedUnsupported;
    /* Per-frame captured view data, valid when serial == g_d3d10FrameSerial. */
    bool valid;
    bool viewValid;
    bool lightValid;
    UINT serial;
    UINT srcWidth;
    UINT srcHeight;
    float viewProj[16];
    float invViewProj[16];
    float forward[3];
    float camPos[3];
    float linearA;
    float linearB;
    float towardLight[3];
};
D3D10SceneDepthState g_d3d10SceneDepth;
UINT g_d3d10FrameSerial = 0;

/* Latest main-view ViewProjection + PreViewTranslation from the 96-byte
   VSOffsetConstants uploads (positive determinant = non-mirrored view). */
float g_d3d10MainViewProj[16];
float g_d3d10MainPreTranslation[3];
bool g_d3d10MainViewProjValid = false;

/* Per-frame histogram of directional-light candidates seen in the engine's
   global constants buffer; the most frequent unit vector is the sun (a few
   unrelated uploads carry other unit vectors in the same slot). */
struct D3D10LightCandidate {
    float dir[3];
    unsigned count;
};
const int kD3D10MaxLightCandidates = 8;
D3D10LightCandidate g_d3d10LightCandidates[kD3D10MaxLightCandidates];
int g_d3d10LightCandidateCount = 0;

bool D3D10InvertMatrix4(const float* m, float* out) {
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

/* Row-vector homogeneous unprojection: clip = [ndc, z, 1] @ invViewProj,
   world = clip.xyz / clip.w (matching ee_scene_depth.hlsl). */
void D3D10UnprojectCPU(const float* invViewProj, float nx, float ny, float z,
                       float out[3]) {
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

void D3D10DepthAddLightCandidate(float x, float y, float z) {
    for (int i = 0; i < g_d3d10LightCandidateCount; ++i) {
        D3D10LightCandidate& c = g_d3d10LightCandidates[i];
        const float d = c.dir[0] * x + c.dir[1] * y + c.dir[2] * z;
        if (d > 0.9995f) {
            c.count++;
            return;
        }
    }
    if (g_d3d10LightCandidateCount < kD3D10MaxLightCandidates) {
        D3D10LightCandidate& c =
            g_d3d10LightCandidates[g_d3d10LightCandidateCount++];
        c.dir[0] = x;
        c.dir[1] = y;
        c.dir[2] = z;
        c.count = 1;
    } else {
        int weakest = 0;
        for (int i = 1; i < g_d3d10LightCandidateCount; ++i) {
            if (g_d3d10LightCandidates[i].count <
                g_d3d10LightCandidates[weakest].count) {
                weakest = i;
            }
        }
        if (g_d3d10LightCandidates[weakest].count <= 1) {
            D3D10LightCandidate& c = g_d3d10LightCandidates[weakest];
            c.dir[0] = x;
            c.dir[1] = y;
            c.dir[2] = z;
            c.count = 1;
        }
    }
}

bool D3D10DepthGetLightDir(float out[3], unsigned* samples) {
    if (g_d3d10LightCandidateCount <= 0) {
        return false;
    }
    int best = 0;
    for (int i = 1; i < g_d3d10LightCandidateCount; ++i) {
        if (g_d3d10LightCandidates[i].count >
            g_d3d10LightCandidates[best].count) {
            best = i;
        }
    }
    const D3D10LightCandidate& c = g_d3d10LightCandidates[best];
    out[0] = c.dir[0];
    out[1] = c.dir[1];
    out[2] = c.dir[2];
    if (samples) {
        *samples = c.count;
    }
    return true;
}

/* Called from the UpdateSubresource detour for every non-internal upload. */
void D3D10DepthOnConstantsUpload(const void* srcData, UINT srcRowPitch,
                                 UINT srcDepthPitch) {
    if (!srcData) {
        return;
    }
    if (srcRowPitch == 96 && (srcDepthPitch == 96 || srcDepthPitch == 0)) {
        const float* cb = (const float*)srcData;
        if (cb[16] == 0.0f && cb[17] == 0.0f && cb[18] == 0.0f &&
            cb[19] == 1.0f && cb[23] == 1.0f) {
            const float det = D3D10MatrixDet4(cb);
            if (det > 1e-6f) {
                memcpy(g_d3d10MainViewProj, cb, sizeof(g_d3d10MainViewProj));
                g_d3d10MainPreTranslation[0] = cb[20];
                g_d3d10MainPreTranslation[1] = cb[21];
                g_d3d10MainPreTranslation[2] = cb[22];
                g_d3d10MainViewProjValid = true;
            }
        }
        return;
    }
    if (srcRowPitch == 2560 && srcDepthPitch == 2560) {
        const float* f = (const float*)srcData;
        /* The engine's global shader-constants buffer carries the main
           directional light travel direction at byte offset 176 (world Z up).
           The per-frame histogram's most frequent unit vector is the sun; a
           few unrelated uploads put other unit vectors in the same slot. */
        float x = f[44];
        float y = f[45];
        float z = f[46];
        const float len = sqrtf(x * x + y * y + z * z);
        if (len > 0.95f && len < 1.05f && x == x && y == y && z == z) {
            D3D10DepthAddLightCandidate(x / len, y / len, z / len);
        }
    }
}

void ReleaseD3D10SceneDepthTargets() {
    D3D10SceneDepthState& s = g_d3d10SceneDepth;
    if (s.copySrv) { s.copySrv->Release(); s.copySrv = NULL; }
    if (s.copyRtv) { s.copyRtv->Release(); s.copyRtv = NULL; }
    if (s.copyTexture) { s.copyTexture->Release(); s.copyTexture = NULL; }
    if (s.depthSrcSrv) { s.depthSrcSrv->Release(); s.depthSrcSrv = NULL; }
    if (s.depthSrcResource) { s.depthSrcResource->Release(); s.depthSrcResource = NULL; }
    if (s.hdrCopySrv) { s.hdrCopySrv->Release(); s.hdrCopySrv = NULL; }
    if (s.hdrCopy) { s.hdrCopy->Release(); s.hdrCopy = NULL; }
    if (s.hdrSrcSrv) { s.hdrSrcSrv->Release(); s.hdrSrcSrv = NULL; }
    if (s.hdrSrcResource) { s.hdrSrcResource->Release(); s.hdrSrcResource = NULL; }
    s.width = 0;
    s.height = 0;
}

void ReleaseD3D10SceneDepthAll() {
    D3D10SceneDepthState& s = g_d3d10SceneDepth;
    ReleaseD3D10SceneDepthTargets();
    if (s.vs) { s.vs->Release(); s.vs = NULL; }
    if (s.ps) { s.ps->Release(); s.ps = NULL; }
    if (s.psRaw) { s.psRaw->Release(); s.psRaw = NULL; }
    if (s.pointSampler) { s.pointSampler->Release(); s.pointSampler = NULL; }
    if (s.raster) { s.raster->Release(); s.raster = NULL; }
    if (s.depth) { s.depth->Release(); s.depth = NULL; }
    if (s.params) { s.params->Release(); s.params = NULL; }
    s.ownerDevice = NULL;
    s.failed = false;
    s.loggedActive = false;
    s.loggedLight = false;
    s.loggedUnsupported = false;
    s.usingRawDepth = false;
    s.valid = false;
    s.viewValid = false;
    s.lightValid = false;
    s.serial = 0;
    s.srcWidth = 0;
    s.srcHeight = 0;
}

void ReleaseD3D10DepthResources() {
    ReleaseD3D10SceneDepthAll();
    g_d3d10MainViewProjValid = false;
    g_d3d10LightCandidateCount = 0;
}

bool CreateD3D10SceneDepthStates(D3D10DeviceEntry* entry) {
    D3D10SceneDepthState& s = g_d3d10SceneDepth;
    if (!entry || !entry->device) {
        return false;
    }
    ID3D10Device* device = entry->device;
    if (s.ownerDevice && s.ownerDevice != device) {
        ReleaseD3D10SceneDepthAll();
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
            Log(EE_LEVEL_WARN, "display: D3D10 scene depth: vertex shader "
                "creation failed; depth copy disabled");
            return false;
        }
    }
    if (!s.ps) {
        if (!realPS || FAILED(realPS(device, kD3D10DepthCopyPS,
                                     sizeof(kD3D10DepthCopyPS), &s.ps))) {
            s.failed = true;
            Log(EE_LEVEL_WARN, "display: D3D10 scene depth: copy pixel shader "
                "creation failed; depth copy disabled");
            return false;
        }
    }
    if (!s.psRaw) {
        if (realPS && SUCCEEDED(realPS(device, kD3D10DepthCopyRawPS,
                                       sizeof(kD3D10DepthCopyRawPS),
                                       &s.psRaw)) && s.psRaw) {
            /* raw depth source available */
        } else {
            s.psRaw = NULL;
            Log(EE_LEVEL_WARN, "display: D3D10 scene depth: raw depth copy "
                "pixel shader creation failed; using scene alpha fallback");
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
            Log(EE_LEVEL_WARN, "display: D3D10 scene depth: sampler creation "
                "failed; depth copy disabled");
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
            Log(EE_LEVEL_WARN, "display: D3D10 scene depth: rasterizer state "
                "creation failed; depth copy disabled");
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
            Log(EE_LEVEL_WARN, "display: D3D10 scene depth: depth-stencil "
                "state creation failed; depth copy disabled");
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
            Log(EE_LEVEL_WARN, "display: D3D10 scene depth: constant buffer "
                "creation failed; depth copy disabled");
            return false;
        }
    }
    return true;
}

bool EnsureD3D10SceneDepthTargets(D3D10DeviceEntry* entry, UINT width,
                                  UINT height) {
    D3D10SceneDepthState& s = g_d3d10SceneDepth;
    if (s.copyTexture && s.copyRtv && s.copySrv && s.width == width &&
        s.height == height) {
        return true;
    }
    ReleaseD3D10SceneDepthTargets();
    ID3D10Device* device = entry->device;

    /* Shared depth texture: device Z (0 near .. 1 far) in R32_FLOAT. */
    D3D10_TEXTURE2D_DESC td;
    ZeroMemory(&td, sizeof(td));
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D10_USAGE_DEFAULT;
    td.BindFlags = D3D10_BIND_SHADER_RESOURCE | D3D10_BIND_RENDER_TARGET;
    if (FAILED(device->CreateTexture2D(&td, NULL, &s.copyTexture)) ||
        !s.copyTexture ||
        FAILED(device->CreateRenderTargetView(s.copyTexture, NULL,
                                              &s.copyRtv)) || !s.copyRtv ||
        FAILED(device->CreateShaderResourceView(s.copyTexture, NULL,
                                                &s.copySrv)) || !s.copySrv) {
        Log(EE_LEVEL_WARN, "display: D3D10 scene depth: depth copy target "
            "creation failed (%ux%u)", width, height);
        ReleaseD3D10SceneDepthTargets();
        return false;
    }
    s.width = width;
    s.height = height;
    return true;
}

bool EnsureD3D10SceneDepthHdrCopy(D3D10DeviceEntry* entry, UINT width,
                                  UINT height) {
    D3D10SceneDepthState& s = g_d3d10SceneDepth;
    if (s.hdrCopy && s.hdrCopySrv && s.width == width && s.height == height) {
        return true;
    }
    if (s.hdrCopySrv) { s.hdrCopySrv->Release(); s.hdrCopySrv = NULL; }
    if (s.hdrCopy) { s.hdrCopy->Release(); s.hdrCopy = NULL; }
    ID3D10Device* device = entry->device;
    D3D10_TEXTURE2D_DESC hd;
    ZeroMemory(&hd, sizeof(hd));
    hd.Width = width;
    hd.Height = height;
    hd.MipLevels = 1;
    hd.ArraySize = 1;
    hd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    hd.SampleDesc.Count = 1;
    hd.Usage = D3D10_USAGE_DEFAULT;
    hd.BindFlags = D3D10_BIND_SHADER_RESOURCE | D3D10_BIND_RENDER_TARGET;
    if (FAILED(device->CreateTexture2D(&hd, NULL, &s.hdrCopy)) || !s.hdrCopy ||
        FAILED(device->CreateShaderResourceView(s.hdrCopy, NULL,
                                                &s.hdrCopySrv)) ||
        !s.hdrCopySrv) {
        Log(EE_LEVEL_WARN, "display: D3D10 scene depth: scene colour copy "
            "creation failed (%ux%u)", width, height);
        if (s.hdrCopySrv) { s.hdrCopySrv->Release(); s.hdrCopySrv = NULL; }
        if (s.hdrCopy) { s.hdrCopy->Release(); s.hdrCopy = NULL; }
        return false;
    }
    return true;
}

/* Returns an SRV holding the engine scene colour target (alpha = linearA/W =
   linearB - deviceZ) for the MSAA/unsupported fallback. Prefers
   sampling the target directly; resolves/copies to hdrCopy for MSAA targets or
   targets created without the shader-resource bind flag. Caller holds
   g_inD3D10InternalCall when the device is touched. */
ID3D10ShaderResourceView* PrepareD3D10SceneHdrSource(
    D3D10DeviceEntry* entry, ID3D10Texture2D* hdr,
    const D3D10_TEXTURE2D_DESC& hdesc) {
    D3D10SceneDepthState& s = g_d3d10SceneDepth;
    if (hdesc.SampleDesc.Count == 1 && s.hdrSrcSrv &&
        s.hdrSrcResource == (ID3D10Resource*)hdr) {
        return s.hdrSrcSrv;
    }
    if (hdesc.SampleDesc.Count == 1 &&
        (hdesc.BindFlags & D3D10_BIND_SHADER_RESOURCE)) {
        if (s.hdrSrcSrv) { s.hdrSrcSrv->Release(); s.hdrSrcSrv = NULL; }
        if (s.hdrSrcResource) { s.hdrSrcResource->Release(); s.hdrSrcResource = NULL; }
        D3D10_SHADER_RESOURCE_VIEW_DESC sd;
        ZeroMemory(&sd, sizeof(sd));
        sd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        sd.ViewDimension = D3D10_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MostDetailedMip = 0;
        sd.Texture2D.MipLevels = 1;
        ID3D10ShaderResourceView* srv = NULL;
        if (SUCCEEDED(entry->device->CreateShaderResourceView(hdr, &sd, &srv)) &&
            srv) {
            ((ID3D10Resource*)hdr)->AddRef();
            s.hdrSrcResource = (ID3D10Resource*)hdr;
            s.hdrSrcSrv = srv;
            return srv;
        }
    }
    if (!EnsureD3D10SceneDepthHdrCopy(entry, hdesc.Width, hdesc.Height)) {
        return NULL;
    }
    if (hdesc.SampleDesc.Count > 1) {
        entry->device->ResolveSubresource(s.hdrCopy, 0, hdr, 0,
                                          DXGI_FORMAT_R16G16B16A16_FLOAT);
    } else {
        entry->device->CopyResource(s.hdrCopy, hdr);
    }
    return s.hdrCopySrv;
}

/* Returns an SRV over the engine's main scene depth resource (R24G8 typeless
   viewed as R24_UNORM_X8_TYPELESS), cached per resource. Must be called after
   the scene DSV has been unbound from OM: binding a depth SRV while its
   resource is still the active DSV reads back zero under DXVK 3.2 (F-297). */
ID3D10ShaderResourceView* PrepareD3D10SceneDepthRawSource(
    D3D10DeviceEntry* entry, ID3D10DepthStencilView* dsv) {
    D3D10SceneDepthState& s = g_d3d10SceneDepth;
    if (!entry || !entry->device || !dsv || !s.psRaw) {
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
    if (FAILED(res->QueryInterface(__uuidof(ID3D10Texture2D), (void**)&tex)) ||
        !tex) {
        res->Release();
        return NULL;
    }
    D3D10_TEXTURE2D_DESC desc;
    ZeroMemory(&desc, sizeof(desc));
    tex->GetDesc(&desc);
    tex->Release();
    if (desc.SampleDesc.Count != 1) {
        res->Release();
        return NULL;
    }
    DXGI_FORMAT srvFmt = DXGI_FORMAT_UNKNOWN;
    if (desc.Format == DXGI_FORMAT_R24G8_TYPELESS ||
        desc.Format == DXGI_FORMAT_R24_UNORM_X8_TYPELESS) {
        srvFmt = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    } else if (desc.Format == DXGI_FORMAT_R32_TYPELESS ||
               desc.Format == DXGI_FORMAT_R32_FLOAT) {
        srvFmt = DXGI_FORMAT_R32_FLOAT;
    } else if (desc.Format == DXGI_FORMAT_R16_TYPELESS ||
               desc.Format == DXGI_FORMAT_R16_UNORM) {
        srvFmt = DXGI_FORMAT_R16_UNORM;
    }
    if (srvFmt == DXGI_FORMAT_UNKNOWN) {
        res->Release();
        return NULL;
    }
    D3D10_SHADER_RESOURCE_VIEW_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.Format = srvFmt;
    sd.ViewDimension = D3D10_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MostDetailedMip = 0;
    sd.Texture2D.MipLevels = 1;
    ID3D10ShaderResourceView* srv = NULL;
    if (FAILED(entry->device->CreateShaderResourceView(res, &sd, &srv)) ||
        !srv) {
        res->Release();
        return NULL;
    }
    if (s.depthSrcSrv) s.depthSrcSrv->Release();
    if (s.depthSrcResource) s.depthSrcResource->Release();
    s.depthSrcResource = res;
    s.depthSrcSrv = srv;
    return srv;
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

void RunD3D10SceneDepthCapture(D3D10DeviceEntry* entry) {
    D3D10SceneDepthState& s = g_d3d10SceneDepth;
    if (!entry || !entry->device || g_inD3D10InternalCall) {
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
            Log(EE_LEVEL_WARN, "display: D3D10 scene depth: no full-size HDR "
                "scene target tracked; depth effects disabled");
        }
        return;
    }

    /* Compute the main-view reconstruction parameters before the copy so the
       alpha fallback decode and depth linearization share the same constants. */
    float invViewProj[16];
    float forward[3] = { 0, 0, 0 };
    float linearA = 0.0f;
    float linearB = 1.0f;
    bool viewOk = false;
    if (g_d3d10MainViewProjValid &&
        D3D10InvertMatrix4(g_d3d10MainViewProj, invViewProj)) {
        float p0[3], p5[3];
        D3D10UnprojectCPU(invViewProj, 0.0f, 0.0f, 0.0f, p0);
        D3D10UnprojectCPU(invViewProj, 0.0f, 0.0f, 0.5f, p5);
        float fx = p5[0] - p0[0];
        float fy = p5[1] - p0[1];
        float fz = p5[2] - p0[2];
        const float flen = sqrtf(fx * fx + fy * fy + fz * fz);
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
                forward[0] = fx;
                forward[1] = fy;
                forward[2] = fz;
                viewOk = true;
            }
        }
    }
    if (!viewOk) {
        if (!s.loggedUnsupported) {
            s.loggedUnsupported = true;
            Log(EE_LEVEL_WARN, "display: D3D10 scene depth: main view "
                "projection not captured; depth effects disabled");
        }
        return;
    }
    if (!CreateD3D10SceneDepthStates(entry) ||
        !EnsureD3D10SceneDepthTargets(entry, entry->mainHdrWidth,
                                      entry->mainHdrHeight)) {
        return;
    }

    ID3D10Device* device = entry->device;
    D3D10_TEXTURE2D_DESC hdesc;
    ZeroMemory(&hdesc, sizeof(hdesc));
    hdr->GetDesc(&hdesc);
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
    ID3D10SamplerState* savedSampler = NULL;
    ID3D10ShaderResourceView* savedSRV = NULL;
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
    device->PSGetSamplers(0, 1, &savedSampler);
    device->PSGetShaderResources(0, 1, &savedSRV);
    device->PSGetConstantBuffers(0, 1, &savedCB);
    device->IAGetPrimitiveTopology(&savedTopology);
    device->RSGetViewports(&savedViewportCount, savedViewports);

    const float copyParams[4] = { linearA, linearB, 0.0f, 0.0f };
    device->UpdateSubresource(s.params, 0, NULL, copyParams, 0, 0);

    D3D10_VIEWPORT vp;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = s.width;
    vp.Height = s.height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    device->RSSetViewports(1, &vp);
    device->IASetInputLayout(NULL);
    device->IASetPrimitiveTopology(D3D10_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    device->GSSetShader(NULL);
    device->VSSetShader(s.vs);
    device->OMSetBlendState(NULL, NULL, 0xFFFFFFFF);
    device->OMSetDepthStencilState(s.depth, 0);
    device->RSSetState(s.raster);
    /* Switch OM before binding any source SRV: a depth SRV bound while its
       resource is still the active scene DSV reads back zero under DXVK
       (F-297); the F-295 probe bound it too early. */
    device->OMSetRenderTargets(1, &s.copyRtv, NULL);

    ID3D10ShaderResourceView* rawSrv =
        PrepareD3D10SceneDepthRawSource(entry, entry->mainSceneDsv);
    const bool useRaw = (rawSrv != NULL);
    ID3D10ShaderResourceView* hdrSourceSrv = NULL;
    if (!useRaw) {
        hdrSourceSrv = PrepareD3D10SceneHdrSource(entry, hdr, hdesc);
    }
    ID3D10ShaderResourceView* srcSrv = useRaw ? rawSrv : hdrSourceSrv;
    if (srcSrv) {
        device->PSSetShader(useRaw ? s.psRaw : s.ps);
        device->PSSetSamplers(0, 1, &s.pointSampler);
        device->PSSetConstantBuffers(0, 1, &s.params);
        device->PSSetShaderResources(0, 1, &srcSrv);
        device->Draw(3, 0);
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
    device->PSSetShaderResources(0, 1, &savedSRV);
    device->PSSetSamplers(0, 1, &savedSampler);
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
    if (savedSampler) savedSampler->Release();
    if (savedSRV) savedSRV->Release();
    if (savedCB) savedCB->Release();

    if (!srcSrv) {
        return;
    }
    s.usingRawDepth = useRaw;

    /* Capture the main view data for this frame. */
    s.valid = true;
    s.serial = g_d3d10FrameSerial;
    s.srcWidth = s.width;
    s.srcHeight = s.height;
    s.viewValid = viewOk;
    memcpy(s.viewProj, g_d3d10MainViewProj, sizeof(s.viewProj));
    memcpy(s.invViewProj, invViewProj, sizeof(s.invViewProj));
    memcpy(s.forward, forward, sizeof(s.forward));
    s.camPos[0] = 0.0f;
    s.camPos[1] = 0.0f;
    s.camPos[2] = 0.0f;
    s.linearA = linearA;
    s.linearB = linearB;
    float travel[3];
    unsigned lightSamples = 0;
    if (D3D10DepthGetLightDir(travel, &lightSamples) && lightSamples >= 4) {
        s.towardLight[0] = -travel[0];
        s.towardLight[1] = -travel[1];
        s.towardLight[2] = -travel[2];
        s.lightValid = true;
    }
    /* If this frame's histogram had no clear winner, keep the previous
       frame's captured light direction and s.lightValid instead of dropping
       the effect for a frame (which flickered); D3D10DepthEndFrame resets
       only the per-frame histogram. */
    if (!s.loggedActive) {
        s.loggedActive = true;
        Log(EE_LEVEL_INFO, "display: D3D10 scene depth: shared R32_FLOAT copy "
            "active at %ux%u (%s -> device Z, %ux MSAA source, view %s, "
            "light %s)", s.width, s.height,
            s.usingRawDepth ? "raw depth SRV" : "scene alpha fallback",
            entry->mainHdrSampleDesc.Count, s.viewValid ? "ok" : "missing",
            s.lightValid ? "ok" : "missing");
    }
    if (s.viewValid && s.lightValid && !s.loggedLight) {
        s.loggedLight = true;
        Log(EE_LEVEL_INFO, "display: D3D10 shared depth: toward-light "
            "(%.3f, %.3f, %.3f) [%u samples], W=%.2f/(%.3f-z)",
            s.towardLight[0], s.towardLight[1], s.towardLight[2],
            lightSamples, s.linearA, s.linearB);
    }
}

void D3D10DepthOnDraw(D3D10DeviceEntry* entry) {
    if (!entry || g_inD3D10InternalCall || entry->redirectMode != 0) {
        return;
    }
    if (entry->mainSceneDsv && entry->engineDsv == entry->mainSceneDsv) {
        entry->mainSceneDepthDirty = true;
    }
}

void D3D10DepthOnClear(D3D10DeviceEntry* entry,
                       ID3D10DepthStencilView* dsv, UINT flags) {
    if (!entry || !dsv || !entry->mainSceneDsv ||
        !(flags & D3D10_CLEAR_DEPTH)) {
        return;
    }
    if (!entry->mainSceneDepthDirty) {
        return;
    }
    if (!g_visuals.contactShadows && g_visuals.contactDebug == 0) {
        entry->mainSceneDepthDirty = false;
        return;
    }
    if (!D3D10SameDepthResource(entry->mainSceneDsv, dsv)) {
        return;
    }
    RunD3D10SceneDepthCapture(entry);
    entry->mainSceneDepthDirty = false;
}

void D3D10DepthEndFrame() {
    g_d3d10FrameSerial++;
    g_d3d10LightCandidateCount = 0;
    for (int i = 0; i < g_d3d10DeviceCount; ++i) {
        g_d3d10Devices[i].mainSceneDepthDirty = false;
    }
}
