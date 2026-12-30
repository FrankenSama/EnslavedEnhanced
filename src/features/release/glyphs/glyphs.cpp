/* ---------------------------------------------------------------------------
   Enslaved Enhanced - modern controller glyphs (Phase 3, Wave 4)

   The game draws its tutorial and interaction button prompts as text in the
   UI rich-text pipeline using dedicated "button" fonts (Eurostile30Buttons,
   Eurostile30LargeButtons, FontSmallButtons and the Pigsy DLC
   Eurostile30LargeButtons2). The button pictures are glyph cells on page 2
   of those fonts (512x256; FontSmallButtons is 128x128) addressed by
   normalised UV rects from the UFont Characters table.

   This plugin replaces those page textures at draw time on the D3D10 device:
   the device's PSSetShaderResources / VSSetShaderResources /
   GSSetShaderResources vtable slots are wrapped; when a shader resource view
   that is one of the stock Xbox 360 button pages is bound, it is swapped for
   the selected style's atlas. Every atlas keeps the exact normalised cell
   layout of the stock pages at 4x resolution (2048x1024 / 512x512 BC3), so
   glyph metrics, UVs, text layout and HUD scaling are untouched and the
   glyphs are crisp at any resolution. The replacement texture is created with
   the same sRGB/linear format as the page it replaces. Style 1 (PlayStation)
   uses the game's own shipped PS3 Eurostile30 button art and PS3 skin A/B
   callout icons re-laid into the 360 cell layout (atlas assets only, no code
   path difference); styles 2 and 3 (Steam Deck, Switch Pro) are own-generated
   atlases.

   Page views are classified lazily the first time they are bound (only when a
   non-stock style is active): BC3/BC1 512x256 and 128x128 textures are read
   back to a staging texture (mip 0) and checked for the Xbox 360 button art
   cells (green A, red B, blue X, amber Y, plus the LB/RB, LT/RT, D-pad/stick
   and Pigsy cells that tell the four sheets apart). The PS3 font pages and
   the regular font text pages fail the colour check and pass through.

   Menu / pause callouts: frontend button hints ("A SELECT", "B BACK" and
   every other UICalloutButton prompt) do not use the button fonts. Their
   UIStyle_Image AButton/BButton styles draw small DXT5 alpha icon textures
   (64x64 and 32x32 glossy green A / red B) through the
   mi_bespoke_aButton / mi_bespoke_bButton materials. Those stock icons are
   recognised by their decoded pixel hash and swapped for the selected
   style's 256x256 menu_a.dds / menu_b.dds (the PS3 skin's a/b_button_alpha_ps3
   icons for PlayStation), so main menu, pause and dialog callouts follow the
   style too.

   Style selector: glyphs.ini [Glyphs] Style=0..3 (0 = Xbox, stock art
   pass-through; 1 PlayStation; 2 Steam Deck; 3 Switch Pro). F10 Controls
   edits it through the EEGlyphsGetStyle / EEGlyphsSetStyle exports. Assets
   live in EnslavedEnhanced\glyphs\<style>\{buttons,large,small,dlc2,menu_a,menu_b}.dds
   (folders playstation, steamdeck, switchpro; Xbox uses the stock art).

   Prompt truthfulness (Wave 3 rebinds in input.ini [Bindings]):
   - controller: the live 360 button UFont Character entries are repointed so
     each logical prompt slot draws the physical button's cell (the modern
     atlases carry extra cells for triggers, D-pad, Start/Back, L3/R3);
   - keyboard/mouse: the UI text-node renderer (RVA 0x811810) swaps in a copy
     of the prompt string with stock [ KeyName ] tokens replaced by the bound
     key's short name for the duration of the draw call. hudscale.asi hooks
     the same function at load, so this hook is installed lazily from the
     first D3D10 bind and chains onto hudscale's jump.

   The D3D10 device is captured by chaining onto the game's delay-loaded
   D3D10CreateDevice import (display.asi hooks it first; hook::PatchDelayIat
   returns the previous detour so both work). D3D9 sessions are left stock.
   --------------------------------------------------------------------------- */
#include <windows.h>
#include <d3d10.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <string>

#include "core/hook.h"
#include "include/eeloader_api.h"

namespace {

const EELoaderApi* g_api = NULL;
std::string g_iniPath;
std::string g_glyphsDir;

const char* kDefaultIni =
    "; Controller glyphs - modern controller button prompts (Phase 3, Wave 4)\r\n"
    "; The prompt art comes from EnslavedEnhanced\\glyphs\\<style>\\\r\n"
    "[Glyphs]\r\n"
    "; 1 = use the selected glyph style (0 = stock art); 0 = stock art only.\r\n"
    "Enabled=1\r\n"
    "; Style: 0 = Xbox (stock art), 1 = PlayStation, 2 = Steam Deck, 3 = Switch Pro.\r\n"
    "; StylesVersion tracks the style list version (2 = Xbox/PlayStation/Steam Deck/Switch Pro).\r\n"
    "StylesVersion=2\r\n"
    "Style=0\r\n";

void Log(int level, const char* format, ...) {
    char buffer[1024];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(buffer, sizeof(buffer), _TRUNCATE, format, args);
    va_end(args);
    if (g_api && g_api->Log) {
        g_api->Log(level, buffer);
    }
}

std::string ModuleDirectory() {
    HMODULE self = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)&ModuleDirectory, &self) || !self) {
        return std::string();
    }
    char path[MAX_PATH];
    const DWORD length = GetModuleFileNameA(self, path, (DWORD)sizeof(path));
    if (length == 0 || length >= sizeof(path)) {
        return std::string();
    }
    const std::string full(path, length);
    const size_t slash = full.find_last_of("\\/");
    return (slash == std::string::npos) ? std::string() : full.substr(0, slash);
}

void WriteDefaultIniIfMissing(const std::string& path) {
    if (path.empty() || GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return;
    }
    HANDLE file = CreateFileA(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    DWORD written = 0;
    WriteFile(file, kDefaultIni, (DWORD)strlen(kDefaultIni), &written, NULL);
    CloseHandle(file);
}

/* ---- settings ------------------------------------------------------------- */
struct GlyphSettings {
    int enabled;
    int style;
    bool migrated;   /* legacy 6-style glyphs.ini remapped to the 4-style list */
};

GlyphSettings g_settings = { 1, 0, false };

bool ReadSettingsFile(const std::string& path, GlyphSettings* out) {
    if (!out) return false;
    FILE* file = NULL;
    if (fopen_s(&file, path.c_str(), "rb") != 0 || !file) {
        return false;
    }
    char text[4096];
    const size_t count = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[count] = 0;
    int enabled = 1;
    int style = 0;
    int stylesVersion = 0;
    const char* p = text;
    while (*p) {
        const char* line = p;
        while (*p && *p != '\n' && *p != '\r') ++p;
        const char* end = p;
        while (*p == '\n' || *p == '\r') ++p;
        while (line < end && (*line == ' ' || *line == '\t')) ++line;
        if (line >= end || *line == ';' || *line == '#' || *line == '[') continue;
        const char* eq = line;
        while (eq < end && *eq != '=') ++eq;
        if (eq >= end) continue;
        const char* keyEnd = eq;
        while (keyEnd > line && (keyEnd[-1] == ' ' || keyEnd[-1] == '\t')) --keyEnd;
        const size_t keyLen = (size_t)(keyEnd - line);
        const char* value = eq + 1;
        while (value < end && (*value == ' ' || *value == '\t')) ++value;
        int number = 0;
        bool hasNumber = false;
        while (value < end && *value >= '0' && *value <= '9') {
            number = number * 10 + (*value - '0');
            hasNumber = true;
            ++value;
        }
        if (!hasNumber) continue;
        if (keyLen == 7 && _strnicmp(line, "Enabled", 7) == 0) {
            enabled = number != 0 ? 1 : 0;
        } else if (keyLen == 5 && _strnicmp(line, "Style", 5) == 0) {
            if (number < 0) number = 0;
            if (number > 5) number = 5;
            style = number;
        } else if (keyLen == 13 && _strnicmp(line, "StylesVersion", 13) == 0) {
            stylesVersion = number;
        }
    }
    /* Legacy (StylesVersion < 2) six-style list: 0 Xbox 360 stock, 1 Original
       PS3, 2 Steam Deck, 3 Xbox Series, 4 DualSense, 5 Switch Pro. The current
       list is 0 Xbox (stock), 1 PlayStation (the game's shipped PS3 art), 2
       Steam Deck, 3 Switch Pro: keep Steam Deck, map DualSense -> PlayStation,
       Switch Pro -> 3, and the removed Original PS3 / Xbox Series -> Xbox. */
    bool migrated = false;
    if (stylesVersion < 2) {
        migrated = true;
        switch (style) {
        case 2: style = 2; break;
        case 4: style = 1; break;
        case 5: style = 3; break;
        default: style = 0; break;
        }
    }
    if (style < 0 || style > 3) style = 0;
    out->enabled = enabled;
    out->style = style;
    out->migrated = migrated;
    return true;
}

bool WriteStyleToIni(const std::string& path, int style) {
    if (path.empty()) return false;
    char value[16];
    _snprintf_s(value, sizeof(value), _TRUNCATE, "%d", style);
    if (WritePrivateProfileStringA("Glyphs", "Style", value, path.c_str())) {
        return true;
    }
    FILE* file = NULL;
    if (fopen_s(&file, path.c_str(), "rb") != 0 || !file) {
        return false;
    }
    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (size < 0 || size > 16384) {
        fclose(file);
        return false;
    }
    std::string text((size_t)size, '\0');
    if (size > 0) {
        const size_t got = fread(&text[0], 1, (size_t)size, file);
        text.resize(got);
    }
    fclose(file);
    std::string out;
    bool replaced = false;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t eol = text.find('\n', pos);
        std::string line = text.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        std::string trimmed = line;
        while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t')) trimmed.erase(trimmed.begin());
        if (trimmed.size() >= 6 && _strnicmp(trimmed.c_str(), "Style", 5) == 0 && trimmed[5] == '=') {
            out += "Style=";
            out += value;
            out += "\r\n";
            replaced = true;
        } else {
            out += line;
            if (eol != std::string::npos) out += "\r\n";
        }
        if (eol == std::string::npos) break;
        pos = eol + 1;
    }
    if (!replaced) {
        out += "Style=";
        out += value;
        out += "\r\n";
    }
    if (fopen_s(&file, path.c_str(), "wb") != 0 || !file) {
        return false;
    }
    fwrite(out.data(), 1, out.size(), file);
    fclose(file);
    return true;
}

/* ---- atlas sheets ----------------------------------------------------------- */
enum SheetKind {
    SHEET_BUTTONS = 1,   /* Eurostile30Buttons page 2 (A/B/X/Y, LB/RB) */
    SHEET_LARGE = 2,     /* Eurostile30LargeButtons page 2 (adds LT/RT, D-pad, sticks, R3) */
    SHEET_SMALL = 3,     /* FontSmallButtons page (small A/B/X/Y) */
    SHEET_DLC2 = 4,      /* DLC Eurostile30LargeButtons2 page 2 (Pigsy slots) */
    SHEET_MENU_A = 5,    /* menu/pause callout confirm icon (stock 64x64 / 32x32 A) */
    SHEET_MENU_B = 6,    /* menu/pause callout back icon (stock 64x64 / 32x32 B) */
    SHEET_COUNT = 6,
};

const char* kSheetFiles[SHEET_COUNT] = { "buttons.dds", "large.dds", "small.dds", "dlc2.dds",
                                         "menu_a.dds", "menu_b.dds" };
const UINT kSheetWidth[SHEET_COUNT] = { 2048, 2048, 512, 2048, 256, 256 };
const UINT kSheetHeight[SHEET_COUNT] = { 1024, 1024, 512, 1024, 256, 256 };
const char* kStyleFolders[4] = { "", "playstation", "steamdeck", "switchpro" };
const char* kStyleNames[4] = { "Xbox", "PlayStation", "Steam Deck", "Switch Pro" };

struct StyleAssets {
    int style;
    ID3D10Texture2D* textures[SHEET_COUNT][2];          /* [sheet][srgb 0/1] */
    ID3D10ShaderResourceView* srvs[SHEET_COUNT][2];
    bool loggedMissing[SHEET_COUNT];
};

StyleAssets g_style = { 0, { { NULL } }, { { NULL } }, { false } };
bool g_styleFailed[4] = { false };
bool g_fontsDirty = true;
DWORD g_initTick = 0;

struct RetiredAssets {
    ID3D10Texture2D* textures[SHEET_COUNT][2];
    ID3D10ShaderResourceView* srvs[SHEET_COUNT][2];
    DWORD tick;
};
RetiredAssets g_retired[8];
int g_retiredCount = 0;

void ReleaseAssets(ID3D10Texture2D* textures[SHEET_COUNT][2],
                   ID3D10ShaderResourceView* srvs[SHEET_COUNT][2]) {
    for (int i = 0; i < SHEET_COUNT; ++i) {
        for (int s = 0; s < 2; ++s) {
            if (srvs && srvs[i][s]) { srvs[i][s]->Release(); srvs[i][s] = NULL; }
            if (textures && textures[i][s]) { textures[i][s]->Release(); textures[i][s] = NULL; }
        }
    }
}

void RetireCurrentStyle(DWORD now) {
    if (g_style.style == 0) return;
    bool any = false;
    for (int i = 0; i < SHEET_COUNT; ++i)
        for (int s = 0; s < 2; ++s)
            if (g_style.textures[i][s] || g_style.srvs[i][s]) any = true;
    if (!any) return;
    if (g_retiredCount >= 8) {
        ReleaseAssets(g_retired[0].textures, g_retired[0].srvs);
        for (int i = 1; i < g_retiredCount; ++i) g_retired[i - 1] = g_retired[i];
        g_retiredCount--;
    }
    RetiredAssets& slot = g_retired[g_retiredCount++];
    memset(&slot, 0, sizeof(slot));
    slot.tick = now;
    for (int i = 0; i < SHEET_COUNT; ++i) {
        for (int s = 0; s < 2; ++s) {
            slot.textures[i][s] = g_style.textures[i][s];
            slot.srvs[i][s] = g_style.srvs[i][s];
            g_style.textures[i][s] = NULL;
            g_style.srvs[i][s] = NULL;
        }
    }
    g_style.style = 0;
}

void FreeExpiredRetired(DWORD now) {
    int write = 0;
    for (int i = 0; i < g_retiredCount; ++i) {
        if (now - g_retired[i].tick >= 3000) {
            ReleaseAssets(g_retired[i].textures, g_retired[i].srvs);
        } else {
            if (write != i) g_retired[write] = g_retired[i];
            ++write;
        }
    }
    g_retiredCount = write;
}

bool LoadDdsFile(const std::string& path, std::string* out) {
    FILE* file = NULL;
    if (fopen_s(&file, path.c_str(), "rb") != 0 || !file) return false;
    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (size < 128 || size > 8 * 1024 * 1024) {
        fclose(file);
        return false;
    }
    out->resize((size_t)size);
    const size_t got = fread(&(*out)[0], 1, (size_t)size, file);
    fclose(file);
    return got == (size_t)size;
}

/* Creates one atlas texture for `style`/`kind`. `srgb` selects the texture
   format (BC3_UNORM_SRGB) so the replacement is sampled in the same colour
   space as the page it replaces. */
bool CreateSheetFromDds(ID3D10Device* device, const std::string& path, int kind, bool srgb,
                        ID3D10Texture2D** outTexture, ID3D10ShaderResourceView** outSrv) {
    *outTexture = NULL;
    *outSrv = NULL;
    std::string data;
    if (!LoadDdsFile(path, &data)) return false;
    if (memcmp(data.data(), "DDS ", 4) != 0) return false;
    const unsigned char* b = (const unsigned char*)data.data();
    UINT height = 0, width = 0;
    memcpy(&height, b + 12, 4);
    memcpy(&width, b + 16, 4);
    if (memcmp(b + 84, "DXT5", 4) != 0) return false;
    if (width != kSheetWidth[kind] || height != kSheetHeight[kind]) {
        Log(EE_LEVEL_WARN, "glyphs: %s is %ux%u, expected %ux%u - sheet skipped",
            path.c_str(), width, height, kSheetWidth[kind], kSheetHeight[kind]);
        return false;
    }
    const size_t expected = (size_t)(width / 4) * (height / 4) * 16;
    if (data.size() < 128 + expected) return false;
    D3D10_TEXTURE2D_DESC desc;
    memset(&desc, 0, sizeof(desc));
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = srgb ? DXGI_FORMAT_BC3_UNORM_SRGB : DXGI_FORMAT_BC3_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D10_USAGE_IMMUTABLE;
    desc.BindFlags = D3D10_BIND_SHADER_RESOURCE;
    D3D10_SUBRESOURCE_DATA init;
    memset(&init, 0, sizeof(init));
    init.pSysMem = b + 128;
    init.SysMemPitch = (width / 4) * 16;
    ID3D10Texture2D* texture = NULL;
    if (FAILED(device->CreateTexture2D(&desc, &init, &texture)) || !texture) {
        return false;
    }
    ID3D10ShaderResourceView* srv = NULL;
    if (FAILED(device->CreateShaderResourceView(texture, NULL, &srv)) || !srv) {
        texture->Release();
        return false;
    }
    *outTexture = texture;
    *outSrv = srv;
    return true;
}

void EnsureStyle(ID3D10Device* device, int style, DWORD now) {
    if (style < 1 || style > 3) style = 0;
    if (g_style.style == style) return;
    RetireCurrentStyle(now);
    g_fontsDirty = true;
    if (style == 0) return;
    if (g_styleFailed[style]) return;
    const std::string dir = g_glyphsDir + "\\" + kStyleFolders[style];
    int present = 0;
    for (int i = 0; i < SHEET_COUNT; ++i) {
        const std::string path = dir + "\\" + kSheetFiles[i];
        /* Validate the sheet once by creating the sRGB variant (all stock
           pages are sRGB); the linear variant is created on demand. */
        if (CreateSheetFromDds(device, path, i, true, &g_style.textures[i][1], &g_style.srvs[i][1])) {
            ++present;
        } else if (!g_style.loggedMissing[i]) {
            g_style.loggedMissing[i] = true;
            Log(EE_LEVEL_WARN, "glyphs: style %d (%s): could not load %s",
                style, kStyleNames[style], path.c_str());
        }
    }
    if (present == 0) {
        g_styleFailed[style] = true;
        Log(EE_LEVEL_WARN, "glyphs: style %d (%s): no sheets loaded from %s - "
            "stock glyphs stay in use", style, kStyleNames[style], dir.c_str());
        g_style.style = 0;
        return;
    }
    g_style.style = style;
    Log(EE_LEVEL_INFO, "glyphs: style %d (%s) loaded (%d/%d sheets from %s)",
        style, kStyleNames[style], present, SHEET_COUNT, dir.c_str());
}

ID3D10ShaderResourceView* StyleSrvFor(ID3D10Device* device, int kind, bool srgb) {
    if (kind < 1 || kind > SHEET_COUNT) return NULL;
    const int s = srgb ? 1 : 0;
    if (g_style.srvs[kind - 1][s]) return g_style.srvs[kind - 1][s];
    const std::string path = g_glyphsDir + "\\" + kStyleFolders[g_style.style] + "\\" + kSheetFiles[kind - 1];
    if (CreateSheetFromDds(device, path, kind - 1, srgb, &g_style.textures[kind - 1][s], &g_style.srvs[kind - 1][s])) {
        return g_style.srvs[kind - 1][s];
    }
    return NULL;
}

void ReloadSettingsOnChange(DWORD now) {
    static DWORD lastCheck = 0;
    static bool first = true;
    if (!first && now - lastCheck < 400) return;
    lastCheck = now;
    first = false;
    GlyphSettings s = { 1, 0, false };
    if (!ReadSettingsFile(g_iniPath, &s)) {
        s.enabled = 1;
        s.style = 0;
    }
    if (s.migrated) {
        WriteStyleToIni(g_iniPath, s.style);
        WritePrivateProfileStringA("Glyphs", "StylesVersion", "2", g_iniPath.c_str());
        Log(EE_LEVEL_INFO, "glyphs: legacy glyphs.ini style migrated to Style=%d (%s)",
            s.style, kStyleNames[s.style]);
        s.migrated = false;
    }
    if (s.enabled != g_settings.enabled || s.style != g_settings.style) {
        Log(EE_LEVEL_INFO, "glyphs: settings reloaded (Enabled=%d Style=%d %s)",
            s.enabled, s.style, kStyleNames[s.style]);
    }
    g_settings = s;
}

/* ---- BC1 / BC3 readback classification -------------------------------------- */
void Expand565(unsigned int c, int* r, int* g, int* bl) {
    const int r5 = (int)((c >> 11) & 31), g6 = (int)((c >> 5) & 63), b5 = (int)(c & 31);
    *r = (r5 << 3) | (r5 >> 2);
    *g = (g6 << 2) | (g6 >> 4);
    *bl = (b5 << 3) | (b5 >> 2);
}

void DecodeBC3Block(const unsigned char* b, unsigned char out[16][4]) {
    const int a0 = b[0];
    const int a1 = b[1];
    unsigned char pa[8];
    pa[0] = (unsigned char)a0;
    pa[1] = (unsigned char)a1;
    if (a0 > a1) {
        for (int i = 1; i < 7; ++i) {
            pa[1 + i] = (unsigned char)(((7 - i) * a0 + i * a1) / 7);
        }
    } else {
        for (int i = 1; i < 5; ++i) {
            pa[1 + i] = (unsigned char)(((5 - i) * a0 + i * a1) / 5);
        }
        pa[6] = 0;
        pa[7] = 255;
    }
    unsigned long long abits = 0;
    for (int i = 0; i < 6; ++i) {
        abits |= (unsigned long long)b[2 + i] << (8 * i);
    }
    const unsigned int c0 = (unsigned int)b[8] | ((unsigned int)b[9] << 8);
    const unsigned int c1 = (unsigned int)b[10] | ((unsigned int)b[11] << 8);
    int r[4], g[4], bl[4];
    Expand565(c0, &r[0], &g[0], &bl[0]);
    Expand565(c1, &r[1], &g[1], &bl[1]);
    if (c0 > c1) {
        r[2] = (2 * r[0] + r[1]) / 3; g[2] = (2 * g[0] + g[1]) / 3; bl[2] = (2 * bl[0] + bl[1]) / 3;
        r[3] = (r[0] + 2 * r[1]) / 3; g[3] = (g[0] + 2 * g[1]) / 3; bl[3] = (bl[0] + 2 * bl[1]) / 3;
    } else {
        r[2] = (r[0] + r[1]) / 2; g[2] = (g[0] + g[1]) / 2; bl[2] = (bl[0] + bl[1]) / 2;
        r[3] = g[3] = bl[3] = 0;
    }
    unsigned int cbits = 0;
    for (int i = 0; i < 4; ++i) {
        cbits |= (unsigned int)b[12 + i] << (8 * i);
    }
    for (int p = 0; p < 16; ++p) {
        out[p][3] = pa[(abits >> (3 * p)) & 7];
        const int ci = (int)((cbits >> (2 * p)) & 3);
        out[p][0] = (unsigned char)r[ci];
        out[p][1] = (unsigned char)g[ci];
        out[p][2] = (unsigned char)bl[ci];
    }
}

void DecodeBC1Block(const unsigned char* b, unsigned char out[16][4]) {
    const unsigned int c0 = (unsigned int)b[0] | ((unsigned int)b[1] << 8);
    const unsigned int c1 = (unsigned int)b[2] | ((unsigned int)b[3] << 8);
    int r[4], g[4], bl[4], a[4];
    Expand565(c0, &r[0], &g[0], &bl[0]);
    Expand565(c1, &r[1], &g[1], &bl[1]);
    a[0] = a[1] = 255;
    if (c0 > c1) {
        r[2] = (2 * r[0] + r[1]) / 3; g[2] = (2 * g[0] + g[1]) / 3; bl[2] = (2 * bl[0] + bl[1]) / 3;
        r[3] = (r[0] + 2 * r[1]) / 3; g[3] = (g[0] + 2 * g[1]) / 3; bl[3] = (bl[0] + 2 * bl[1]) / 3;
        a[2] = a[3] = 255;
    } else {
        r[2] = (r[0] + r[1]) / 2; g[2] = (g[0] + g[1]) / 2; bl[2] = (bl[0] + bl[1]) / 2;
        a[2] = 255;
        r[3] = g[3] = bl[3] = 0;
        a[3] = 0;
    }
    unsigned int cbits = 0;
    for (int i = 0; i < 4; ++i) {
        cbits |= (unsigned int)b[4 + i] << (8 * i);
    }
    for (int p = 0; p < 16; ++p) {
        const int ci = (int)((cbits >> (2 * p)) & 3);
        out[p][0] = (unsigned char)r[ci];
        out[p][1] = (unsigned char)g[ci];
        out[p][2] = (unsigned char)bl[ci];
        out[p][3] = (unsigned char)a[ci];
    }
}

struct TexReader {
    const unsigned char* data;
    UINT rowPitch;
    UINT width;
    UINT height;
    bool bc1;
};

bool SamplePixel(const TexReader& t, int x, int y, unsigned char out[4]) {
    if (!t.data || x < 0 || y < 0 || (UINT)x >= t.width || (UINT)y >= t.height) return false;
    const size_t offset = (size_t)(y / 4) * t.rowPitch + (size_t)(x / 4) * (t.bc1 ? 8 : 16);
    unsigned char block[16][4];
    if (t.bc1) DecodeBC1Block(t.data + offset, block);
    else DecodeBC3Block(t.data + offset, block);
    const int p = (y % 4) * 4 + (x % 4);
    memcpy(out, block[p], 4);
    return true;
}

void AverageCell(const TexReader& t, int x, int y, int w, int h, float out[4]) {
    double sum[4] = { 0, 0, 0, 0 };
    int count = 0;
    for (int j = 0; j < 6; ++j) {
        for (int i = 0; i < 6; ++i) {
            const int px = x + (int)((i + 0.5) * w / 6.0);
            const int py = y + (int)((j + 0.5) * h / 6.0);
            unsigned char p[4];
            if (SamplePixel(t, px, py, p)) {
                for (int k = 0; k < 4; ++k) sum[k] += p[k];
                ++count;
            }
        }
    }
    if (count == 0) {
        for (int k = 0; k < 4; ++k) out[k] = 0.0f;
        return;
    }
    for (int k = 0; k < 4; ++k) out[k] = (float)(sum[k] / count);
}

int ClassifyPage(const TexReader& t, UINT width, UINT height) {
    float a[4], b[4], x[4], y[4];
    if (width == 128 && height == 128) {
        AverageCell(t, 0, 0, 29, 29, a);
        AverageCell(t, 29, 0, 29, 29, b);
        AverageCell(t, 0, 29, 29, 29, x);
        AverageCell(t, 29, 29, 29, 29, y);
        const bool xboxColors =
            a[1] > a[0] + 12.0f && a[1] > a[2] + 15.0f && a[3] > 90.0f &&
            b[0] > b[1] + 40.0f && b[0] > b[2] + 40.0f && b[3] > 90.0f &&
            x[2] > x[0] + 40.0f && x[2] > x[1] + 30.0f && x[3] > 90.0f &&
            y[0] > y[2] + 40.0f && y[1] > y[2] + 20.0f && y[3] > 90.0f;
        return xboxColors ? SHEET_SMALL : 0;
    }
    if (width != 512 || height != 256) return 0;
    AverageCell(t, 60, 135, 48, 48, a);
    AverageCell(t, 108, 135, 48, 48, b);
    AverageCell(t, 156, 135, 48, 48, x);
    AverageCell(t, 204, 135, 48, 48, y);
    const bool xboxColors =
        a[1] > a[0] + 12.0f && a[1] > a[2] + 15.0f && a[3] > 90.0f &&
        b[0] > b[1] + 40.0f && b[0] > b[2] + 40.0f && b[3] > 90.0f &&
        x[2] > x[0] + 40.0f && x[2] > x[1] + 30.0f && x[3] > 90.0f &&
        y[0] > y[2] + 40.0f && y[1] > y[2] + 20.0f && y[3] > 90.0f;
    if (!xboxColors) return 0;
    float cell[4];
    AverageCell(t, 32, 33, 76, 91, cell);          /* Pigsy DLC slot 3 (D-pad up) */
    if (cell[3] > 40.0f) return SHEET_DLC2;
    AverageCell(t, 249, 42, 66, 76, cell);         /* neutral left stick (LargeButtons only) */
    if (cell[3] > 40.0f) return SHEET_LARGE;
    AverageCell(t, 0, 183, 104, 44, cell);         /* LB pill */
    if (cell[3] > 40.0f) return SHEET_BUTTONS;
    return 0;
}

/* FNV-1a over the decoded RGBA pixels of a small texture, in block/pixel order.
   The stock menu callout icons (64x64 and 32x32 DXT5) are recognised by this
   content hash so unrelated UI textures of the same size pass through. */
unsigned HashDecodedTexture(const TexReader& t) {
    unsigned h = 2166136261u;
    for (UINT by = 0; by + 4 <= t.height; by += 4) {
        for (UINT bx = 0; bx + 4 <= t.width; bx += 4) {
            for (UINT py = 0; py < 4; ++py) {
                for (UINT px = 0; px < 4; ++px) {
                    unsigned char c[4];
                    if (!SamplePixel(t, (int)bx + (int)px, (int)by + (int)py, c)) continue;
                    for (int k = 0; k < 4; ++k) {
                        h ^= c[k];
                        h *= 16777619u;
                    }
                }
            }
        }
    }
    return h;
}

const unsigned kMenuIconHashA64 = 0x0A483695u;  /* a_button_alpha_xbox2 / _frontend 64x64 */
const unsigned kMenuIconHashA32 = 0x9219F650u;  /* 32x32 A callout icon */
const unsigned kMenuIconHashB64 = 0x8D5C86E8u;  /* b_button_alpha_xbox2 / _frontend 64x64 */
const unsigned kMenuIconHashB32 = 0xC8AB0872u;  /* 32x32 B callout icon */

int ClassifySrv(ID3D10Device* device, ID3D10ShaderResourceView* srv, bool* outSrgb) {
    if (outSrgb) *outSrgb = false;
    if (!device || !srv) return 0;
    ID3D10Resource* res = NULL;
    srv->GetResource(&res);
    if (!res) return 0;
    D3D10_RESOURCE_DIMENSION dim = D3D10_RESOURCE_DIMENSION_UNKNOWN;
    res->GetType(&dim);
    if (dim != D3D10_RESOURCE_DIMENSION_TEXTURE2D) {
        res->Release();
        return 0;
    }
    ID3D10Texture2D* tex = NULL;
    if (FAILED(res->QueryInterface(__uuidof(ID3D10Texture2D), (void**)&tex)) || !tex) {
        res->Release();
        return 0;
    }
    D3D10_TEXTURE2D_DESC desc;
    tex->GetDesc(&desc);
    if (outSrgb) {
        *outSrgb = desc.Format == DXGI_FORMAT_BC3_UNORM_SRGB ||
                   desc.Format == DXGI_FORMAT_BC1_UNORM_SRGB;
    }
    int kind = 0;
    const bool bc3 = desc.Format == DXGI_FORMAT_BC3_UNORM || desc.Format == DXGI_FORMAT_BC3_UNORM_SRGB;
    const bool bc1 = desc.Format == DXGI_FORMAT_BC1_UNORM || desc.Format == DXGI_FORMAT_BC1_UNORM_SRGB;
    const bool single = desc.SampleDesc.Count == 1 && desc.ArraySize == 1;
    const bool pageCandidate = single && (bc3 || bc1) &&
        ((desc.Width == 512 && desc.Height == 256) || (desc.Width == 128 && desc.Height == 128));
    const bool menuCandidate = single && bc3 &&
        ((desc.Width == 64 && desc.Height == 64) || (desc.Width == 32 && desc.Height == 32));
    if (pageCandidate || menuCandidate) {
        D3D10_TEXTURE2D_DESC sd = desc;
        sd.Usage = D3D10_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D10_CPU_ACCESS_READ;
        sd.MiscFlags = 0;
        ID3D10Texture2D* staging = NULL;
        if (SUCCEEDED(device->CreateTexture2D(&sd, NULL, &staging)) && staging) {
            device->CopyResource(staging, tex);
            D3D10_MAPPED_TEXTURE2D mapped;
            memset(&mapped, 0, sizeof(mapped));
            if (SUCCEEDED(staging->Map(0, D3D10_MAP_READ, 0, &mapped)) && mapped.pData) {
                TexReader reader;
                reader.data = (const unsigned char*)mapped.pData;
                reader.rowPitch = mapped.RowPitch;
                reader.width = desc.Width;
                reader.height = desc.Height;
                reader.bc1 = bc1;
                if (pageCandidate) {
                    kind = ClassifyPage(reader, desc.Width, desc.Height);
                } else {
                    const unsigned hash = HashDecodedTexture(reader);
                    if (hash == kMenuIconHashA64 || hash == kMenuIconHashA32) {
                        kind = SHEET_MENU_A;
                    } else if (hash == kMenuIconHashB64 || hash == kMenuIconHashB32) {
                        kind = SHEET_MENU_B;
                    }
                }
                staging->Unmap(0);
            }
            staging->Release();
        }
    }
    tex->Release();
    res->Release();
    return kind;
}

/* ---- SRV substitution map --------------------------------------------------- */
struct SrvEntry {
    ID3D10ShaderResourceView* srv;
    unsigned char kind;    /* 0 = monitored, not a button page; 1..SHEET_COUNT = sheet */
    unsigned char srgb;    /* original page was sRGB */
};
const unsigned kSrvMapSize = 16384;
SrvEntry g_srvMap[kSrvMapSize];
unsigned g_srvMapUsed = 0;
unsigned g_classified = 0;

unsigned HashSrv(ID3D10ShaderResourceView* srv) {
    const uintptr_t v = (uintptr_t)srv;
    return (unsigned)(((v >> 4) * 2654435761u) & (kSrvMapSize - 1));
}

ID3D10ShaderResourceView* SubstituteSrv(ID3D10Device* device, ID3D10ShaderResourceView* srv) {
    if (!srv) return srv;
    const unsigned start = HashSrv(srv);
    for (unsigned probe = 0; probe < 64; ++probe) {
        const unsigned slot = (start + probe) & (kSrvMapSize - 1);
        SrvEntry& e = g_srvMap[slot];
        if (e.srv == srv) {
            if (e.kind == 0 || g_style.style == 0) return srv;
            ID3D10ShaderResourceView* repl = StyleSrvFor(device, e.kind, e.srgb != 0);
            return repl ? repl : srv;
        }
        if (e.srv == NULL) {
            if (g_srvMapUsed >= kSrvMapSize) return srv;
            bool srgb = false;
            const int kind = ClassifySrv(device, srv, &srgb);
            e.srv = srv;
            e.kind = (unsigned char)kind;
            e.srgb = srgb ? 1 : 0;
            ++g_srvMapUsed;
            if (kind != 0) {
                ++g_classified;
                if (kind == SHEET_MENU_A || kind == SHEET_MENU_B) {
                    Log(EE_LEVEL_INFO, "glyphs: menu callout icon view %p classified as %s "
                        "(%u classified so far)", (void*)srv,
                        kind == SHEET_MENU_A ? "A" : "B", g_classified);
                } else {
                    Log(EE_LEVEL_INFO, "glyphs: button page view %p classified as sheet %d%s "
                        "(%u classified so far)", (void*)srv, kind, srgb ? " sRGB" : "", g_classified);
                }
                if (g_style.style != 0) {
                    ID3D10ShaderResourceView* repl = StyleSrvFor(device, kind, srgb);
                    return repl ? repl : srv;
                }
            }
            return srv;
        }
    }
    return srv;
}

/* ---- prompt truthfulness: Wave 3 rebinds (input.ini [Bindings]) -------------
   Pad_<Action>=token permutations are inverted (logical -> physical token) and
   applied by rewriting the live UFont Characters tables of the Xbox 360 button
   fonts: a logical prompt slot (e.g. Jump = A cell) points at the cell of the
   physical button that now triggers it (with our atlas extra cells for tokens
   a sheet never had). Kbm_<Action> overrides are applied to keyboard-mode
   prompt text in the glyph blitter: the stock [KeyName] tokens are replaced by
   the bound key's short display name. */
std::string g_inputIniPath;

enum PadTokenIndex {
    PT_A = 0, PT_B, PT_X, PT_Y, PT_LB, PT_RB, PT_LT, PT_RT,
    PT_L3, PT_R3, PT_BACK, PT_START, PT_DUP, PT_DDOWN, PT_DLEFT, PT_DRIGHT, PT_COUNT
};
const char* kPadTokenNames[PT_COUNT] = {
    "A", "B", "X", "Y", "LB", "RB", "LT", "RT",
    "L3", "R3", "Back", "Start", "DUp", "DDown", "DLeft", "DRight"
};
struct PadActionDef { const char* id; int logical; };
const PadActionDef kPadActions[15] = {
    { "Jump", PT_A }, { "Grab", PT_B }, { "Attack", PT_X }, { "HeavyAttack", PT_Y },
    { "Locator", PT_LB }, { "Distract", PT_RB }, { "Aim", PT_LT }, { "Block", PT_RT },
    { "Cloud", PT_R3 }, { "Back", PT_BACK }, { "Start", PT_START },
    { "DPadUp", PT_DUP }, { "DPadDown", PT_DDOWN },
    { "DPadLeft", PT_DLEFT }, { "DPadRight", PT_DRIGHT },
};
int g_physFor[PT_COUNT];
bool g_padRemapActive = false;

struct KbmRule { char stock[28]; char display[40]; };
KbmRule g_kbmRules[19];
int g_kbmRuleCount = 0;

struct KbmActionDef { const char* id; const char* stock; };
const KbmActionDef kKbmActions[19] = {
    { "MoveForward", "Up" }, { "MoveBack", "Down" }, { "MoveLeft", "Left" },
    { "MoveRight", "Right" }, { "Jump", "SpaceBar" }, { "Attack", "Z" },
    { "HeavyAttack", "X" }, { "Grab", "E" }, { "Block", "A" },
    { "Aim", "RightMouseButton" }, { "Locator", "S" }, { "Distract", "Q" },
    { "Cloud", "Tab" }, { "Back", "BackSpace" }, { "Pause", "Escape" },
    { "DPadUp", "W" }, { "DPadDown", "D" }, { "DPadLeft", "V" }, { "DPadRight", "C" },
};

void DisplayKeyName(const char* token, char* out, size_t outSize) {
    struct Alias { const char* token; const char* display; };
    static const Alias kAliases[] = {
        { "LeftMouseButton", "LMB" }, { "RightMouseButton", "RMB" },
        { "MiddleMouseButton", "MMB" }, { "ThumbMouseButton", "MB4" },
        { "ThumbMouseButton2", "MB5" }, { "LeftShift", "Shift" },
        { "RightShift", "RShift" }, { "LeftControl", "Ctrl" },
        { "RightControl", "RCtrl" }, { "LeftAlt", "Alt" }, { "RightAlt", "Alt" },
        { "SpaceBar", "Space" }, { "BackSpace", "Backspace" },
        { "Escape", "Esc" }, { "Enter", "Enter" }, { "Tab", "Tab" },
        { "Up", "Up" }, { "Down", "Down" }, { "Left", "Left" }, { "Right", "Right" },
        { "Tilde", "~" }, { "Semicolon", ";" }, { "Equals", "=" },
        { "Comma", "," }, { "Minus", "-" }, { "Period", "." }, { "Slash", "/" },
        { "LeftBracket", "[" }, { "Backslash", "\\" }, { "RightBracket", "]" },
        { "Quote", "'" }, { "PageUp", "PgUp" }, { "PageDown", "PgDn" },
        { "Insert", "Ins" }, { "Delete", "Del" },
    };
    for (size_t i = 0; i < sizeof(kAliases) / sizeof(kAliases[0]); ++i) {
        if (strcmp(token, kAliases[i].token) == 0) {
            _snprintf_s(out, outSize, _TRUNCATE, "%s", kAliases[i].display);
            return;
        }
    }
    _snprintf_s(out, outSize, _TRUNCATE, "%s", token);
}

int TokenIndexFromName(const char* name) {
    for (int i = 0; i < PT_COUNT; ++i) {
        if (strcmp(name, kPadTokenNames[i]) == 0) return i;
    }
    return -1;
}

/* Parses the [Bindings] section of input.ini. Returns true when anything changed. */
bool ReloadBindingsFromIni() {
    int phys[PT_COUNT];
    for (int i = 0; i < PT_COUNT; ++i) phys[i] = i;
    KbmRule rules[19];
    int ruleCount = 0;
    FILE* file = NULL;
    if (!g_inputIniPath.empty() && fopen_s(&file, g_inputIniPath.c_str(), "rb") == 0 && file) {
        char text[16384];
        const size_t count = fread(text, 1, sizeof(text) - 1, file);
        fclose(file);
        text[count] = 0;
        bool inBindings = false;
        const char* p = text;
        while (*p) {
            const char* line = p;
            while (*p && *p != '\n' && *p != '\r') ++p;
            const char* end = p;
            while (*p == '\n' || *p == '\r') ++p;
            while (line < end && (*line == ' ' || *line == '\t')) ++line;
            if (line < end && *line == ';') continue;
            if (line < end && *line == '[') {
                inBindings = (end - line >= 10) && _strnicmp(line, "[Bindings]", 10) == 0;
                continue;
            }
            if (!inBindings) continue;
            const char* eq = line;
            while (eq < end && *eq != '=') ++eq;
            if (eq >= end) continue;
            char key[64];
            size_t keyLen = (size_t)(eq - line);
            while (keyLen > 0 && (line[keyLen - 1] == ' ' || line[keyLen - 1] == '\t')) --keyLen;
            if (keyLen == 0 || keyLen >= sizeof(key)) continue;
            memcpy(key, line, keyLen);
            key[keyLen] = 0;
            const char* value = eq + 1;
            while (value < end && (*value == ' ' || *value == '\t')) ++value;
            const char* valueEnd = end;
            while (valueEnd > value && (valueEnd[-1] == ' ' || valueEnd[-1] == '\t')) --valueEnd;
            char val[48];
            size_t valLen = (size_t)(valueEnd - value);
            if (valLen >= sizeof(val)) valLen = sizeof(val) - 1;
            memcpy(val, value, valLen);
            val[valLen] = 0;
            if (_strnicmp(key, "Pad_", 4) == 0) {
                for (size_t a = 0; a < sizeof(kPadActions) / sizeof(kPadActions[0]); ++a) {
                    if (_stricmp(key + 4, kPadActions[a].id) == 0) {
                        /* tokens are case-insensitive in input.ini; normalise via a scan */
                        for (int t = 0; t < PT_COUNT; ++t) {
                            if (_stricmp(val, kPadTokenNames[t]) == 0) {
                                const int idx = TokenIndexFromName(kPadTokenNames[t]);
                                if (idx == t) phys[kPadActions[a].logical] = t;
                                break;
                            }
                        }
                        break;
                    }
                }
            } else if (_strnicmp(key, "Kbm_", 4) == 0 && val[0]) {
                for (size_t a = 0; a < sizeof(kKbmActions) / sizeof(kKbmActions[0]); ++a) {
                    if (_stricmp(key + 4, kKbmActions[a].id) == 0) {
                        if (strcmp(val, kKbmActions[a].stock) != 0 && ruleCount < 19) {
                            KbmRule& r = rules[ruleCount];
                            memset(&r, 0, sizeof(r));
                            _snprintf_s(r.stock, sizeof(r.stock), _TRUNCATE, "%s", kKbmActions[a].stock);
                            DisplayKeyName(val, r.display, sizeof(r.display));
                            if (strcmp(r.display, r.stock) != 0) ++ruleCount;
                        }
                        break;
                    }
                }
            }
        }
    }
    bool changed = (ruleCount != g_kbmRuleCount);
    if (!changed) {
        for (int i = 0; i < ruleCount; ++i) {
            if (strcmp(rules[i].stock, g_kbmRules[i].stock) != 0 ||
                strcmp(rules[i].display, g_kbmRules[i].display) != 0) { changed = true; break; }
        }
    }
    if (changed) {
        g_kbmRuleCount = ruleCount;
        for (int i = 0; i < ruleCount; ++i) g_kbmRules[i] = rules[i];
    }
    bool padActive = false;
    for (int i = 0; i < PT_COUNT; ++i) {
        if (phys[i] != i) padActive = true;
        if (g_physFor[i] != phys[i]) {
            changed = true;
            g_physFor[i] = phys[i];
            g_fontsDirty = true;
        }
    }
    if (padActive != g_padRemapActive) {
        g_padRemapActive = padActive;
        changed = true;
        g_fontsDirty = true;
    }
    return changed;
}

/* ---- live UFont Characters patching (gamepad prompt truthfulness) ----------- */
const uintptr_t kRvaGNames = 0x0202B954;
const uintptr_t kRvaGObjects = 0x0202B984;
uintptr_t g_mainBase = 0;

struct CellDef { int token; int u, v, w, h; bool extra; };
const CellDef kCellsButtons[] = {
    { PT_A, 60, 135, 48, 48, false }, { PT_B, 108, 135, 48, 48, false },
    { PT_X, 156, 135, 48, 48, false }, { PT_Y, 204, 135, 48, 48, false },
    { PT_LB, 0, 183, 104, 44, false }, { PT_RB, 103, 183, 104, 44, false },
    { PT_START, 2, 8, 92, 40, true }, { PT_BACK, 96, 8, 92, 40, true },
    { PT_DUP, 2, 56, 58, 54, true }, { PT_DDOWN, 62, 56, 58, 54, true },
    { PT_DLEFT, 122, 56, 58, 54, true }, { PT_DRIGHT, 182, 56, 58, 54, true },
    { PT_LT, 220, 198, 40, 54, true }, { PT_RT, 262, 198, 40, 54, true },
    { PT_L3, 306, 198, 54, 54, true }, { PT_R3, 362, 198, 54, 54, true },
};
const CellDef kCellsLarge[] = {
    { PT_A, 60, 135, 48, 48, false }, { PT_B, 108, 135, 48, 48, false },
    { PT_X, 156, 135, 48, 48, false }, { PT_Y, 204, 135, 48, 48, false },
    { PT_LB, 0, 183, 104, 44, false }, { PT_RB, 103, 183, 104, 44, false },
    { PT_LT, 290, 118, 39, 75, false }, { PT_RT, 252, 118, 39, 75, false },
    { PT_DLEFT, 329, 118, 91, 76, false }, { PT_DRIGHT, 419, 118, 91, 76, false },
    { PT_R3, 314, 33, 66, 85, false },
    { PT_L3, 220, 198, 54, 54, true }, { PT_START, 2, 8, 92, 40, true },
    { PT_BACK, 96, 8, 92, 40, true }, { PT_DUP, 2, 56, 58, 54, true },
    { PT_DDOWN, 62, 56, 58, 54, true },
};
const CellDef kCellsDlc2[] = {
    { PT_A, 60, 135, 48, 48, false }, { PT_B, 108, 135, 48, 48, false },
    { PT_X, 156, 135, 48, 48, false }, { PT_Y, 204, 135, 48, 48, false },
    { PT_L3, 183, 33, 66, 85, false }, { PT_DDOWN, 107, 33, 76, 91, false },
    { PT_DUP, 32, 33, 76, 91, false }, { PT_RT, 252, 118, 39, 75, false },
    { PT_DLEFT, 329, 118, 91, 76, false }, { PT_DRIGHT, 419, 118, 91, 76, false },
    { PT_R3, 314, 33, 66, 85, false },
    { PT_LB, 214, 202, 58, 36, true }, { PT_RB, 274, 202, 58, 36, true },
    { PT_LT, 334, 198, 30, 52, true }, { PT_START, 366, 202, 58, 36, true },
    { PT_BACK, 426, 202, 58, 36, true },
};
const CellDef kCellsSmall[] = {
    { PT_A, 0, 0, 29, 29, false }, { PT_B, 29, 0, 29, 29, false },
    { PT_X, 0, 29, 29, 29, false }, { PT_Y, 29, 29, 29, 29, false },
    { PT_START, 62, 2, 64, 22, true }, { PT_BACK, 62, 26, 64, 22, true },
    { PT_LT, 62, 56, 30, 20, true }, { PT_RT, 94, 56, 30, 20, true },
    { PT_LB, 62, 78, 30, 20, true }, { PT_RB, 94, 78, 30, 20, true },
    { PT_L3, 62, 100, 30, 20, true }, { PT_R3, 94, 100, 30, 20, true },
    { PT_DUP, 2, 60, 28, 28, true }, { PT_DDOWN, 30, 60, 28, 28, true },
    { PT_DLEFT, 2, 90, 28, 28, true }, { PT_DRIGHT, 30, 90, 28, 28, true },
};

bool FindTokenCell(int kind, int token, CellDef* out) {
    const CellDef* list = NULL;
    size_t count = 0;
    switch (kind) {
        case SHEET_BUTTONS: list = kCellsButtons; count = sizeof(kCellsButtons) / sizeof(kCellsButtons[0]); break;
        case SHEET_LARGE: list = kCellsLarge; count = sizeof(kCellsLarge) / sizeof(kCellsLarge[0]); break;
        case SHEET_DLC2: list = kCellsDlc2; count = sizeof(kCellsDlc2) / sizeof(kCellsDlc2[0]); break;
        case SHEET_SMALL: list = kCellsSmall; count = sizeof(kCellsSmall) / sizeof(kCellsSmall[0]); break;
        default: return false;
    }
    for (size_t i = 0; i < count; ++i) {
        if (list[i].token == token) { *out = list[i]; return true; }
    }
    return false;
}

struct PromptSlot { int code; int logical; };
const PromptSlot kSlotsButtons[] = {
    { 65, PT_A }, { 66, PT_B }, { 88, PT_X }, { 89, PT_Y }, { 49, PT_LB }, { 50, PT_RB },
    { 1, PT_A }, { 2, PT_B }, { 3, PT_X }, { 4, PT_Y },
};
const PromptSlot kSlotsLarge[] = {
    { 65, PT_A }, { 66, PT_B }, { 88, PT_X }, { 89, PT_Y }, { 49, PT_LB }, { 50, PT_RB },
    { 51, PT_LT }, { 52, PT_RT }, { 53, PT_DLEFT }, { 54, PT_DRIGHT }, { 57, PT_R3 },
};
const PromptSlot kSlotsSmall[] = {
    { 65, PT_A }, { 66, PT_B }, { 88, PT_X }, { 89, PT_Y },
};
const PromptSlot kSlotsDlc2[] = {
    { 65, PT_A }, { 66, PT_B }, { 88, PT_X }, { 89, PT_Y }, { 49, PT_L3 }, { 50, PT_DDOWN },
    { 51, PT_DUP }, { 52, PT_RT }, { 53, PT_DLEFT }, { 54, PT_DRIGHT }, { 57, PT_R3 },
};

void GetSlotsForKind(int kind, const PromptSlot** slots, int* count) {
    switch (kind) {
        case SHEET_BUTTONS: *slots = kSlotsButtons; *count = (int)(sizeof(kSlotsButtons) / sizeof(kSlotsButtons[0])); break;
        case SHEET_LARGE: *slots = kSlotsLarge; *count = (int)(sizeof(kSlotsLarge) / sizeof(kSlotsLarge[0])); break;
        case SHEET_DLC2: *slots = kSlotsDlc2; *count = (int)(sizeof(kSlotsDlc2) / sizeof(kSlotsDlc2[0])); break;
        case SHEET_SMALL: *slots = kSlotsSmall; *count = (int)(sizeof(kSlotsSmall) / sizeof(kSlotsSmall[0])); break;
        default: *slots = NULL; *count = 0; break;
    }
}

struct FontPatch {
    unsigned char* obj;
    int kind;
    unsigned char* charsData;
    int count;
    unsigned char orig[16][24];   /* original entries for the slots (saved order) */
    int slotCount;
    bool saved;
};
FontPatch g_fonts[8];
int g_fontCount = 0;
int g_fontsScannedStyle = -1;
bool g_promptRemapApplied = false;
DWORD g_lastFontScan = 0;

bool ReadGName(int idx, char* out, size_t outSize) {
    if (!out || outSize < 2 || idx < 0 || !g_mainBase) return false;
    const unsigned char* table = (const unsigned char*)(g_mainBase + kRvaGNames);
    const unsigned char* entries = *(const unsigned char* const*)table;
    const unsigned count = *(const unsigned*)(table + 4);
    if (!entries || (unsigned)idx >= count) return false;
    const unsigned char* entry = *(const unsigned char* const*)(entries + (size_t)idx * 4);
    if (!entry) return false;
    const char* text = (const char*)(entry + 0x10);
    size_t n = 0;
    while (n + 1 < outSize) {
        const char c = text[n];
        if (c == '\0') break;
        out[n++] = c;
    }
    out[n] = 0;
    return n > 0;
}

bool ObjectName(unsigned char* obj, char* out, size_t outSize) {
    if (!obj) return false;
    return ReadGName(*(const int*)(obj + 0x28), out, outSize);
}

int ClassifyFontObject(unsigned char* obj) {
    char clsName[64];
    unsigned char* cls = *(unsigned char**)(obj + 0x30);
    if (!cls || !ObjectName(cls, clsName, sizeof(clsName))) return 0;
    if (strcmp(clsName, "Font") != 0) return 0;
    char name[64];
    if (!ObjectName(obj, name, sizeof(name))) return 0;
    unsigned char* chars = *(unsigned char**)(obj + 0x38);
    const int count = *(const int*)(obj + 0x3c);
    if (!chars || count < 90 || count > 512) return 0;
    const unsigned char* e65 = chars + 65 * 24;
    const unsigned char* e49 = chars + 49 * 24;
    const int us49 = *(const int*)(e49 + 8), vs49 = *(const int*)(e49 + 12);
    const int us65 = *(const int*)(e65 + 8), tex65 = e65[16];
    if (strcmp(name, "Eurostile30Buttons") == 0) {
        /* 360: '1' = LB pill (104x44) on page 1; PS3 lacks it. */
        if (us49 == 104 && vs49 == 44 && e49[16] == 1 && us65 > 0 && tex65 == 1) return SHEET_BUTTONS;
        return 0;
    }
    if (strcmp(name, "Eurostile30LargeButtons") == 0) {
        /* 360: '1' = LB pill (104x44); PS3 LargeButtons '1' is a 64x87 stick. */
        if (us49 == 104 && vs49 == 44 && e49[16] == 1 && us65 > 0 && tex65 == 1) return SHEET_LARGE;
        return 0;
    }
    if (strcmp(name, "FontSmallButtons") == 0) {
        /* Single 128x128 page (TextureIndex 0): A = 29x29 at (0,0). */
        if (us65 == 29 && *(const int*)(e65 + 12) == 29) return SHEET_SMALL;
        return 0;
    }
    if (strcmp(name, "Eurostile30LargeButtons2") == 0) {
        /* 360 Pigsy DLC font: '1' = L3 cell (183,33,66x85). */
        if (us49 == 66 && vs49 == 85 && *(const int*)(e49) == 183 && *(const int*)(e49 + 4) == 33) return SHEET_DLC2;
        return 0;
    }
    return 0;
}

void ScanFonts() {
    if (!g_mainBase) return;
    const unsigned char* objTable = (const unsigned char*)(g_mainBase + kRvaGObjects);
    const unsigned char* const* entries = *(const unsigned char* const* const*)objTable;
    const unsigned count = *(const unsigned*)(objTable + 4);
    if (!entries || count == 0 || count > 500000) return;
    int added = 0;
    for (unsigned i = 0; i < count && g_fontCount < 8; ++i) {
        __try {
            unsigned char* obj = (unsigned char*)entries[i];
            if (!obj) continue;
            bool known = false;
            for (int k = 0; k < g_fontCount; ++k) {
                if (g_fonts[k].obj == obj) { known = true; break; }
            }
            if (known) continue;
            char name[64];
            if (!ObjectName(obj, name, sizeof(name))) continue;
            if (strncmp(name, "Eurostile", 9) != 0 && strncmp(name, "FontSmallButtons", 16) != 0) continue;
            const int kind = ClassifyFontObject(obj);
            if (kind != 0) {
                FontPatch& fp = g_fonts[g_fontCount];
                memset(&fp, 0, sizeof(fp));
                fp.obj = obj;
                fp.kind = kind;
                fp.charsData = *(unsigned char**)(obj + 0x38);
                fp.count = *(const int*)(obj + 0x3c);
                const PromptSlot* slots = NULL;
                GetSlotsForKind(kind, &slots, &fp.slotCount);
                if (fp.slotCount > 16) fp.slotCount = 16;
                for (int s = 0; s < fp.slotCount; ++s) {
                    memcpy(fp.orig[s], fp.charsData + slots[s].code * 24, 24);
                }
                fp.saved = true;
                ++g_fontCount;
                ++added;
                g_fontsDirty = true;
                Log(EE_LEVEL_INFO, "glyphs: prompt font %s found at %p (sheet %d, %d slots)",
                    name, (void*)obj, kind, fp.slotCount);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    (void)added;
}

void ApplyPadRemapToFonts() {
    const bool styleHasExtras = g_style.style != 0;
    for (int f = 0; f < g_fontCount; ++f) {
        FontPatch& fp = g_fonts[f];
        if (!fp.saved || !fp.charsData) continue;
        const PromptSlot* slots = NULL;
        int slotCount = 0;
        GetSlotsForKind(fp.kind, &slots, &slotCount);
        __try {
            for (int s = 0; s < slotCount; ++s) {
                if (s >= fp.slotCount) break;
                unsigned char* entry = fp.charsData + slots[s].code * 24;
                unsigned char next[24];
                memcpy(next, fp.orig[s], 24);
                if (g_padRemapActive) {
                    const int logical = slots[s].logical;
                    const int target = g_physFor[logical];
                    if (target != logical) {
                        CellDef cell;
                        if (FindTokenCell(fp.kind, target, &cell) && (!cell.extra || styleHasExtras)) {
                            const int u = cell.u, v = cell.v, w = cell.w, h = cell.h;
                            memcpy(next + 0, &u, 4);
                            memcpy(next + 4, &v, 4);
                            memcpy(next + 8, &w, 4);
                            memcpy(next + 12, &h, 4);
                            next[16] = (fp.kind == SHEET_SMALL) ? 0 : 1;
                        }
                    }
                }
                hook::WriteBytes(entry, next, 24);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}

/* Called from the 400 ms poll: keeps the live font tables in sync with the pad
   remap and the active glyph style (extra cells exist only with our atlas). */
void UpdatePromptTruthfulness(DWORD now) {
    const int styleNow = (g_settings.enabled ? g_settings.style : 0);
    if (g_padRemapActive) {
        /* Rescan until the core 360 button fonts are found, then slowly for the
           Pigsy DLC font (Eurostile30LargeButtons2), which only loads with the
           DLC content. */
        const DWORD interval = (g_fontCount < 4) ? 1500 : 8000;
        if (g_fontCount < 5 && now - g_lastFontScan >= interval) {
            g_lastFontScan = now;
            ScanFonts();
        }
        if (styleNow != g_fontsScannedStyle) {
            g_fontsScannedStyle = styleNow;
            g_fontsDirty = true;
        }
        if (!g_fontsDirty && g_promptRemapApplied) return;
        ApplyPadRemapToFonts();
        g_fontsDirty = false;
        g_promptRemapApplied = true;
    } else if (g_promptRemapApplied) {
        ApplyPadRemapToFonts();
        g_fontsDirty = false;
        g_promptRemapApplied = false;
        g_fontsScannedStyle = styleNow;
    }
}

/* ---- keyboard prompt truthfulness (text-node renderer, RVA 0x811810) --------
   The UI rich-text text-node renderer (RVA 0x811810: ecx = node, [esp+4] = arg1,
   [esp+8] = FCanvasTextItem*) reads the node's display string from
   node+0x2C (wide pointer) / +0x30 (count incl. NUL) / +0x34 (capacity). We
   swap in a translated copy for the duration of the call when the string
   contains a stock [KeyName] token that input.ini Kbm_* overrides.

   hudscale.asi loads after this plugin and inline-hooks the same function
   (6-byte prologue jump) for its frontend-overlay scaling. So the hook is
   installed lazily from the first D3D10 shader-resource bind - long after
   hudscale's startup install - and chains onto the jump it finds there
   (5 bytes); when hudscale is absent the stock 6-byte prologue is hooked. */
const uintptr_t kRvaTextNodeRender = 0x811810;
typedef void (__fastcall *TextNodeRenderFn)(void* self, void* edx, unsigned arg1, unsigned item);
TextNodeRenderFn g_textNodeNext = NULL;
bool g_promptHookTried = false;
bool g_loggedFirstKbmSwap = false;

bool TranslatePromptText(const wchar_t* str, wchar_t* out, int cap) {
    if (!str || !out || cap < 4 || g_kbmRuleCount == 0) return false;
    bool hasBracket = false;
    for (const wchar_t* p = str; *p; ++p) {
        if (*p == L'[') { hasBracket = true; break; }
    }
    if (!hasBracket) return false;
    const int maxOut = cap - 1;
    int outLen = 0;
    bool changed = false;
    const wchar_t* p = str;
    while (*p && outLen < maxOut) {
        if (*p == L'[') {
            const wchar_t* close = p + 1;
            while (*close && *close != L']' && close - p < 32) ++close;
            if (*close == L']') {
                /* MKTutorialParser writes tokens padded with spaces: [ Z ]. */
                const wchar_t* core = p + 1;
                const wchar_t* coreEnd = close;
                while (core < coreEnd && (*core == L' ' || *core == L'\t')) ++core;
                while (coreEnd > core && (coreEnd[-1] == L' ' || coreEnd[-1] == L'\t')) --coreEnd;
                const int n = (int)(coreEnd - core);
                if (n > 0 && n < 27) {
                    char token[28];
                    bool ascii = true;
                    for (int i = 0; i < n; ++i) {
                        const wchar_t c = core[i];
                        if (c < 32 || c > 126) { ascii = false; break; }
                        token[i] = (char)c;
                    }
                    token[n] = 0;
                    if (ascii) {
                        for (int r = 0; r < g_kbmRuleCount; ++r) {
                            if (strcmp(token, g_kbmRules[r].stock) == 0) {
                                const char* disp = g_kbmRules[r].display;
                                const int lead = (int)(core - (p + 1));
                                const int trail = (int)(close - coreEnd);
                                const int need = 2 + lead + (int)strlen(disp) + trail;
                                if (outLen + need <= maxOut) {
                                    out[outLen++] = L'[';
                                    for (int i = 0; i < lead; ++i) out[outLen++] = L' ';
                                    for (const char* d = disp; *d; ++d) {
                                        out[outLen++] = (wchar_t)(unsigned char)*d;
                                    }
                                    for (int i = 0; i < trail; ++i) out[outLen++] = L' ';
                                    out[outLen++] = L']';
                                }
                                p = close + 1;
                                changed = true;
                                goto next_char;
                            }
                        }
                    }
                }
            }
        }
        out[outLen++] = *p++;
    next_char:;
    }
    out[outLen] = 0;
    return changed;
}

void PreviewWide(const wchar_t* text, char* out, size_t outSize) {
    size_t n = 0;
    if (text && outSize > 1) {
        for (const wchar_t* p = text; *p && n + 1 < outSize; ++p) {
            out[n++] = (*p >= 32 && *p <= 126) ? (char)*p : '?';
        }
    }
    out[n] = 0;
}

} // namespace

void __fastcall TextNodeRenderDetour(void* self, void* edx, unsigned arg1, unsigned item);

namespace {

bool EnsurePromptTextHook() {
    if (g_promptHookTried) return g_textNodeNext != NULL;
    if (!g_mainBase) return false;
    if (GetTickCount() - g_initTick < 2000) return false;
    g_promptHookTried = true;
    unsigned char* site = (unsigned char*)(g_mainBase + kRvaTextNodeRender);
    static const unsigned char kStockHead[6] = { 0x83, 0xEC, 0x3C, 0x57, 0x8B, 0xF9 };
    if (site[0] == 0xE9) {
        /* hudscale.asi (or another plugin) already hooked the prologue with a
           5-byte relative jump. Resolve its destination and replace the jump
           with our own; the copied jump itself is NOT position independent, so
           it must never be moved into a trampoline. */
        int32_t rel = 0;
        memcpy(&rel, site + 1, 4);
        void* next = (void*)(site + 5 + rel);
        unsigned char patch[5];
        patch[0] = 0xE9;
        const intptr_t forward = (intptr_t)&TextNodeRenderDetour - ((intptr_t)site + 5);
        if (forward < INT32_MIN || forward > INT32_MAX) {
            Log(EE_LEVEL_WARN, "glyphs: text-node renderer at %p is out of jump range - "
                "keyboard prompt translation is off", (void*)site);
            return false;
        }
        const int32_t forward32 = (int32_t)forward;
        memcpy(patch + 1, &forward32, 4);
        if (!hook::WriteBytes(site, patch, sizeof(patch))) {
            Log(EE_LEVEL_WARN, "glyphs: could not hook the text-node renderer at %p - "
                "keyboard prompt translation is off", (void*)site);
            return false;
        }
        g_textNodeNext = (TextNodeRenderFn)next;
        Log(EE_LEVEL_INFO, "glyphs: text-node renderer hooked at %p (chained onto %p) for "
            "keyboard prompt truthfulness", (void*)site, next);
        return true;
    }
    if (memcmp(site, kStockHead, sizeof(kStockHead)) != 0) {
        Log(EE_LEVEL_WARN, "glyphs: text-node renderer at %p has an unexpected prologue "
            "(%02X %02X %02X %02X) - keyboard prompt translation is off",
            (void*)site, site[0], site[1], site[2], site[3]);
        return false;
    }
    void* trampoline = hook::InstallJmpHook(site, (void*)&TextNodeRenderDetour, 6);
    if (!trampoline) {
        Log(EE_LEVEL_WARN, "glyphs: could not hook the text-node renderer at %p - "
            "keyboard prompt translation is off", (void*)site);
        return false;
    }
    g_textNodeNext = (TextNodeRenderFn)trampoline;
    Log(EE_LEVEL_INFO, "glyphs: text-node renderer hooked at %p (stock prologue) for "
        "keyboard prompt truthfulness", (void*)site);
    return true;
}

} // namespace

void __fastcall TextNodeRenderDetour(void* self, void* edx, unsigned arg1, unsigned item) {
    static DWORD lastPoll = 0;
    const DWORD now = GetTickCount();
    if (now - lastPoll >= 400) {
        lastPoll = now;
        ReloadSettingsOnChange(now);
        if (ReloadBindingsFromIni()) {
            g_fontsDirty = true;
        }
        UpdatePromptTruthfulness(now);
    }
    wchar_t trans[1536];
    wchar_t* savedData = NULL;
    int savedCount = 0;
    int savedMax = 0;
    bool swapped = false;
    if (g_kbmRuleCount > 0 && self) {
        __try {
            unsigned char* node = (unsigned char*)self;
            wchar_t* data = *(wchar_t**)(node + 0x2c);
            const int count = *(const int*)(node + 0x30);
            if (data && count > 0 && count < 2048) {
                if (TranslatePromptText(data, trans, (int)(sizeof(trans) / sizeof(trans[0])))) {
                    const int len = (int)wcslen(trans) + 1;
                    savedData = data;
                    savedCount = count;
                    savedMax = *(const int*)(node + 0x34);
                    *(wchar_t**)(node + 0x2c) = trans;
                    *(int*)(node + 0x30) = len;
                    *(int*)(node + 0x34) = len;
                    swapped = true;
                    if (!g_loggedFirstKbmSwap) {
                        g_loggedFirstKbmSwap = true;
                        char from[120], to[120];
                        PreviewWide(data, from, sizeof(from));
                        PreviewWide(trans, to, sizeof(to));
                        Log(EE_LEVEL_INFO, "glyphs: first keyboard prompt translated: \"%s\" -> \"%s\"",
                            from, to);
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            swapped = false;
        }
    }
    if (g_textNodeNext) {
        g_textNodeNext(self, edx, arg1, item);
    }
    if (swapped) {
        __try {
            unsigned char* node = (unsigned char*)self;
            *(wchar_t**)(node + 0x2c) = savedData;
            *(int*)(node + 0x30) = savedCount;
            *(int*)(node + 0x34) = savedMax;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}

namespace {

/* ---- D3D10 device hooks ----------------------------------------------------- */
typedef HRESULT (WINAPI *D3D10CreateDeviceFn)(IDXGIAdapter*, D3D10_DRIVER_TYPE,
                                              HMODULE, UINT, UINT, ID3D10Device**);
typedef void (STDMETHODCALLTYPE *SetShaderResourcesFn)(
    ID3D10Device*, UINT, UINT, ID3D10ShaderResourceView* const*);

D3D10CreateDeviceFn g_realCreateDevice = NULL;
ID3D10Device* g_device = NULL;
SetShaderResourcesFn g_prevPS = NULL;
SetShaderResourcesFn g_prevVS = NULL;
SetShaderResourcesFn g_prevGS = NULL;
bool g_hooksInstalled = false;
bool g_loggedFirstBind = false;
bool g_loggedFirstCall = false;
unsigned g_substitutions = 0;

void STDMETHODCALLTYPE SetShaderResourcesCommon(SetShaderResourcesFn real,
                                                ID3D10Device* self, UINT startSlot,
                                                UINT numViews,
                                                ID3D10ShaderResourceView* const* views) {
    if (!real) return;
    if (!g_loggedFirstCall) {
        g_loggedFirstCall = true;
        Log(EE_LEVEL_INFO, "glyphs: first SetShaderResources call (self %p slot %u views %u)",
            (void*)self, startSlot, numViews);
    }
    if (numViews == 0 || !views || !g_device) {
        real(self, startSlot, numViews, views);
        return;
    }
    if (!g_promptHookTried) {
        EnsurePromptTextHook();
    }
    const DWORD now = GetTickCount();
    ReloadSettingsOnChange(now);
    static DWORD lastBindPoll = 0;
    if (now - lastBindPoll >= 400) {
        lastBindPoll = now;
        if (ReloadBindingsFromIni()) {
            g_fontsDirty = true;
        }
        UpdatePromptTruthfulness(now);
    }
    FreeExpiredRetired(now);
    if (!g_settings.enabled) {
        real(self, startSlot, numViews, views);
        return;
    }
    EnsureStyle(self, g_settings.style, now);
    if (g_style.style == 0) {
        real(self, startSlot, numViews, views);
        return;
    }
    if (numViews > 32) {
        real(self, startSlot, numViews, views);
        return;
    }
    ID3D10ShaderResourceView* local[32];
    bool changed = false;
    for (UINT i = 0; i < numViews; ++i) {
        ID3D10ShaderResourceView* v = views[i];
        ID3D10ShaderResourceView* r = SubstituteSrv(self, v);
        local[i] = r;
        if (r != v) changed = true;
    }
    if (changed) {
        ++g_substitutions;
        if (!g_loggedFirstBind) {
            g_loggedFirstBind = true;
            Log(EE_LEVEL_INFO, "glyphs: first button-page substitution on device %p "
                "(style %d %s)", (void*)self, g_style.style,
                kStyleNames[g_style.style]);
        }
    }
    real(self, startSlot, numViews, changed ? local : views);
}

void STDMETHODCALLTYPE GraphPSSetShaderResources(ID3D10Device* self, UINT startSlot,
                                                 UINT numViews,
                                                 ID3D10ShaderResourceView* const* views) {
    SetShaderResourcesCommon(g_prevPS, self, startSlot, numViews, views);
}

void STDMETHODCALLTYPE GraphVSSetShaderResources(ID3D10Device* self, UINT startSlot,
                                                 UINT numViews,
                                                 ID3D10ShaderResourceView* const* views) {
    SetShaderResourcesCommon(g_prevVS, self, startSlot, numViews, views);
}

void STDMETHODCALLTYPE GraphGSSetShaderResources(ID3D10Device* self, UINT startSlot,
                                                 UINT numViews,
                                                 ID3D10ShaderResourceView* const* views) {
    SetShaderResourcesCommon(g_prevGS, self, startSlot, numViews, views);
}

void RegisterDevice(ID3D10Device* device) {
    if (!device) return;
    g_device = device;
    if (g_hooksInstalled) return;
    void** vtable = *(void***)device;
    if (!vtable) return;
    g_prevPS = (SetShaderResourcesFn)hook::PatchVtable(vtable, 4, (void*)&GraphPSSetShaderResources);
    g_prevVS = (SetShaderResourcesFn)hook::PatchVtable(vtable, 19, (void*)&GraphVSSetShaderResources);
    g_prevGS = (SetShaderResourcesFn)hook::PatchVtable(vtable, 22, (void*)&GraphGSSetShaderResources);
    if (g_prevPS && g_prevVS && g_prevGS) {
        g_hooksInstalled = true;
        Log(EE_LEVEL_INFO, "glyphs: D3D10 device %p hooked (PS/VS/GS SetShaderResources "
            "%p %p %p)", (void*)device, (void*)g_prevPS, (void*)g_prevVS, (void*)g_prevGS);
    } else {
        Log(EE_LEVEL_WARN, "glyphs: could not hook the D3D10 device shader-resource slots "
            "(%p %p %p) - stock glyphs stay in use",
            (void*)g_prevPS, (void*)g_prevVS, (void*)g_prevGS);
    }
}

HRESULT WINAPI CreateDeviceDetour(IDXGIAdapter* adapter, D3D10_DRIVER_TYPE driverType,
                                  HMODULE software, UINT flags, UINT sdkVersion,
                                  ID3D10Device** device) {
    if (!g_realCreateDevice) return E_FAIL;
    const HRESULT result = g_realCreateDevice(adapter, driverType, software, flags,
                                              sdkVersion, device);
    if (SUCCEEDED(result) && device && *device) {
        RegisterDevice(*device);
    }
    return result;
}

} // namespace

extern "C" __declspec(dllexport) int __cdecl EEGlyphsGetStyle(void) {
    GlyphSettings s = { 1, 0, false };
    if (ReadSettingsFile(g_iniPath, &s)) {
        return s.style;
    }
    return g_settings.style;
}

extern "C" __declspec(dllexport) int __cdecl EEGlyphsGetEnabled(void) {
    GlyphSettings s = { 1, 0, false };
    if (ReadSettingsFile(g_iniPath, &s)) {
        return s.enabled;
    }
    return g_settings.enabled;
}

extern "C" __declspec(dllexport) int __cdecl EEGlyphsSetStyle(int style) {
    if (style < 0) style = 0;
    if (style > 3) style = 3;
    if (!WriteStyleToIni(g_iniPath, style)) {
        Log(EE_LEVEL_WARN, "glyphs: could not write Style=%d to %s", style, g_iniPath.c_str());
    }
    WritePrivateProfileStringA("Glyphs", "StylesVersion", "2", g_iniPath.c_str());
    g_settings.style = style;
    g_styleFailed[style] = false;
    return style;
}

extern "C" __declspec(dllexport) int __cdecl EEGlyphsGetStyleCount(void) {
    return 4;
}

extern "C" __declspec(dllexport) const char* __cdecl EEGlyphsGetStyleName(int style) {
    if (style < 0 || style > 3) return "";
    return kStyleNames[style];
}

extern "C" __declspec(dllexport) int __cdecl EEGlyphsReload(void) {
    GlyphSettings s = { 1, 0, false };
    if (ReadSettingsFile(g_iniPath, &s)) {
        if (s.migrated) {
            WriteStyleToIni(g_iniPath, s.style);
            WritePrivateProfileStringA("Glyphs", "StylesVersion", "2", g_iniPath.c_str());
            s.migrated = false;
        }
        g_settings = s;
    }
    return g_settings.style;
}

extern "C" __declspec(dllexport) int __cdecl EEPluginInitialize(const EELoaderApi* api) {
    if (!api || api->version < EE_LOADER_API_VERSION) {
        return 0;
    }
    g_api = api;

    const std::string directory = ModuleDirectory();
    g_iniPath = directory.empty() ? std::string() : directory + "\\glyphs.ini";
    std::string parent = directory;
    const size_t slash = parent.find_last_of("\\/");
    if (slash != std::string::npos) parent = parent.substr(0, slash);
    g_glyphsDir = parent.empty() ? std::string() : parent + "\\glyphs";

    WriteDefaultIniIfMissing(g_iniPath);
    GlyphSettings s = { 1, 0, false };
    if (!ReadSettingsFile(g_iniPath, &s)) {
        s.enabled = 1;
        s.style = 0;
        s.migrated = false;
    }
    if (s.migrated) {
        WriteStyleToIni(g_iniPath, s.style);
        WritePrivateProfileStringA("Glyphs", "StylesVersion", "2", g_iniPath.c_str());
        s.migrated = false;
    }
    g_settings = s;

    g_inputIniPath = directory.empty() ? std::string() : directory + "\\input.ini";

    const uintptr_t mainModule = (uintptr_t)GetModuleHandleA(NULL);
    if (!mainModule) {
        Log(EE_LEVEL_WARN, "glyphs: no main module - stock glyphs stay in use");
        return 1;
    }
    g_mainBase = mainModule;
    g_initTick = GetTickCount();
    for (int i = 0; i < PT_COUNT; ++i) g_physFor[i] = i;
    ReloadBindingsFromIni();
    void* previous = hook::PatchDelayIat(mainModule, "d3d10.dll", "D3D10CreateDevice",
                                         (void*)&CreateDeviceDetour);
    if (previous) {
        g_realCreateDevice = (D3D10CreateDeviceFn)previous;
    } else {
        HMODULE d3d10 = GetModuleHandleA("d3d10.dll");
        if (!d3d10) d3d10 = LoadLibraryA("d3d10.dll");
        g_realCreateDevice = d3d10 ? (D3D10CreateDeviceFn)GetProcAddress(d3d10, "D3D10CreateDevice") : NULL;
    }
    if (!g_realCreateDevice) {
        Log(EE_LEVEL_WARN, "glyphs: could not resolve D3D10CreateDevice - stock glyphs stay in use");
        return 1;
    }
    Log(EE_LEVEL_INFO, "glyphs: ready - Enabled=%d Style=%d (%s)%s; assets %s",
        g_settings.enabled, g_settings.style, kStyleNames[g_settings.style],
        g_settings.style == 0 ? " (stock pass-through)" : "", g_glyphsDir.c_str());
    return 1;
}
