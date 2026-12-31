/* ---------------------------------------------------------------------------
   Enslaved Enhanced - in-game settings panel
   ---------------------------------------------------------------------------
   Draws a Dear ImGui window over the game and edits `hudscale.ini` while the
   game runs. It exists because tuning a dozen values through F6/F7/F8 hotkeys
   works for one number and falls apart for twenty: there is no label, no
   visible range, and no way to compare two values at once.

   How it fits together
     - This plugin owns the drawing and the input. It changes nothing inside the
       game's own code: the hooks are Direct3D's Present (to draw), the window
       procedure (to route keys and clicks to the panel while it is open) and
       DirectInput's device readers (to stop those same keys reaching the game
       at the same time).
     - It writes values to `hudscale.ini`. `hudscale` re-reads that file when
       its timestamp changes, so an edit lands within a frame or two and no
       restart is needed. The two plugins stay independent: the panel does not
       know how the HUD is implemented, only which keys it has.

   Why DirectInput has to be intercepted
     The game does not read the keyboard and mouse through window messages, it
     polls DirectInput devices. Blocking messages alone leaves the camera
     spinning behind the panel, which is exactly what happened on the first
     attempt - the panel worked and the game kept playing underneath it. While
     the panel is open, GetDeviceState and GetDeviceData return "nothing
     pressed", and the devices are unacquired so nothing accumulates either.

   Opening it
     F10 by default, configurable in hudgui.ini. The panel's own size is
     `UiScale`, in percent, because a 1440p screen makes a 13 px interface
     unreadable.
   --------------------------------------------------------------------------- */
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <float.h>
#include <winhttp.h>
#include <wincodec.h>
#include <d3d9.h>
#include <d3d10.h>
#include <dxgi.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <xinput.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <intrin.h>
#include <string>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"

#include "core/hook.h"
#include "include/eeloader_api.h"
#include "include/ee_input.h"
#include "include/visual_defaults.h"
#include "loader/version.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg,
                                                            WPARAM wParam,
                                                            LPARAM lParam);

namespace {

const EELoaderApi* g_api = NULL;
std::string g_iniPath;
std::string g_hudIniPath;
std::string g_displayIniPath;
std::string g_visualsIniPath;
std::string g_framecapIniPath;
std::string g_inputIniPath;
std::string g_photoIniPath;
std::string g_audioIniPath;
std::string g_comfortIniPath;
std::string g_glyphsIniPath;
std::string g_logFolder;
std::string g_logPath;
ImFont* g_fontPhoto = NULL;
ImFont* g_fontPhotoBold = NULL;

/* Shared input hub exports, resolved lazily (input.asi loads after hudgui). */
EEInputSetBlockFn g_inputSetBlock = NULL;
EEInputGetRawStateFn g_inputGetRawState = NULL;
EEInputGetUiStateFn g_inputGetUiState = NULL;
EEInputGetMenuCursorTextureFn g_inputGetMenuCursorTexture = NULL;
EEInputGetGameViewportFullscreenFn g_inputGetGameViewportFullscreen = NULL;
EEInputReloadSettingsFn g_inputReloadSettings = NULL;
EEInputInjectDebugCamToggleFn g_inputInjectDebugCam = NULL;
EEInputTakePhotoChordFn g_inputTakePhotoChord = NULL;
typedef int (__cdecl *EEInputBeginCaptureFn)(int kind);
typedef void (__cdecl *EEInputCancelCaptureFn)(void);
typedef int (__cdecl *EEInputCaptureActiveFn)(void);
typedef int (__cdecl *EEInputTakeCapturedInputFn)(char* out, int outSize);
typedef int (__cdecl *EEInputGetKbmOriginalKeysFn)(int actionIndex, char* out,
                                                   int outSize);
typedef int (__cdecl *EEInputWalkModeActiveFn)(void);
EEInputBeginCaptureFn g_inputBeginCapture = NULL;
EEInputCancelCaptureFn g_inputCancelCapture = NULL;
EEInputCaptureActiveFn g_inputCaptureActive = NULL;
EEInputTakeCapturedInputFn g_inputTakeCapturedInput = NULL;
EEInputGetKbmOriginalKeysFn g_inputGetKbmOriginalKeys = NULL;
EEInputWalkModeActiveFn g_inputWalkModeActive = NULL;
EEInputTakePhotoWheelFn g_inputTakePhotoWheel = NULL;
EEInputTakePhotoPadFovFn g_inputPhotoPadFov = NULL;
EEInputTakePhotoPadPresetFn g_inputPhotoPadPreset = NULL;
EEInputTakePhotoPadRollFn g_inputPhotoPadRoll = NULL;
EEInputTakePhotoPadFlagsFn g_inputPhotoPadFlags = NULL;
EEInputPhotoGameplayFovFn g_inputPhotoGameplayFov = NULL;
EEInputPhotoSetActiveFn g_inputPhotoSetActive = NULL;
EEInputPhotoConfigureFn g_inputPhotoConfigure = NULL;
EEInputPhotoSetRollFn g_inputPhotoSetRoll = NULL;
EEInputPhotoGetStateFn g_inputPhotoGetState = NULL;
EEInputPhotoRequestStepFn g_inputPhotoRequestStep = NULL;
EEInputPhotoGetStepCountFn g_inputPhotoStepCount = NULL;
EEInputPhotoGetStepDeltaFn g_inputPhotoStepDelta = NULL;

/* Panel-only translations (English source strings are lookup keys). */
#include "hudgui_i18n.inl"

typedef int (__cdecl *SubtitleFontGetFn)(void);
typedef int (__cdecl *SubtitleFontSetFn)(int);
SubtitleFontGetFn g_subtitleFontGet = NULL;
SubtitleFontSetFn g_subtitleFontSet = NULL;

typedef unsigned (__cdecl *HudTileTickFn)(void);
typedef int (__cdecl *HideUiGetFn)(void);
typedef void (__cdecl *HideUiSetFn)(int);
HudTileTickFn g_hudTileTick = NULL;
HideUiGetFn g_hudGetHideUi = NULL;
HideUiSetFn g_hudSetHideUi = NULL;
bool g_hudScaleLookedUp = false;

void ResolveHudScale() {
    if (g_hudScaleLookedUp) {
        return;
    }
    HMODULE hud = GetModuleHandleA("hudscale.asi");
    if (!hud) {
        return;
    }
    g_hudScaleLookedUp = true;
    g_hudTileTick = (HudTileTickFn)GetProcAddress(hud, "EELastHudTileTick");
    g_hudGetHideUi = (HideUiGetFn)GetProcAddress(hud, "EEGetHideUi");
    g_hudSetHideUi = (HideUiSetFn)GetProcAddress(hud, "EESetHideUi");
}

void ResolveSubtitleFont() {
    if (g_subtitleFontGet) {
        return;
    }
    HMODULE hud = GetModuleHandleA("hudscale.asi");
    if (!hud) {
        return;
    }
    g_subtitleFontGet =
        (SubtitleFontGetFn)GetProcAddress(hud, "EEGetSubtitleFont");
    g_subtitleFontSet =
        (SubtitleFontSetFn)GetProcAddress(hud, "EESetSubtitleFont");
}

struct PanelSettings {
    bool     enabled;
    int      toggleKey;
    unsigned uiScale;      /* extra size percent on top of automatic resolution scaling */
    float    opacity;      /* panel background opacity, 0.35-1.00 */
    int      statsAlways;  /* keep the top-right stats box visible while closed */
    char     language[24]; /* auto / en / es / fr / de / it / pt-BR */
};

PanelSettings g_settings = { true, VK_F10, 100, 0.85f, 0, "auto" };

const char* kDefaultIni =
    "; Enslaved Enhanced - in-game settings panel\r\n"
    "; Draws a window over the game and edits the plugin inis while it runs.\r\n"
    "[Panel]\r\n"
    "; Master switch: 0 turns the panel off completely.\r\n"
    "Enabled=1\r\n"
    "\r\n"
    "; Panel size percent on top of automatic resolution scaling; 100 = the same size at every resolution.\r\n"
    "UiScale=100\r\n"
    "; Panel background opacity, 0.35-1.00.\r\n"
    "Opacity=0.85\r\n"
    "; Keep the top-right stats box visible while the panel is closed (0/1).\r\n"
    "StatsAlways=0\r\n"
    "\r\n"
    "; Virtual-key code that opens the panel; 0x79 is F10.\r\n"
    "ToggleKey=0x79\r\n"
    "; Panel language: auto (Windows display language), en, es, fr, de, it, pt-BR, cs, hu, id, pl or ru.\r\n"
    "Language=auto\r\n";

float g_uiScale = 1.0f;
bool g_pendingUiScale = false;
float g_autoScale = 1.0f;
unsigned g_panelWindowWidth = 0;
unsigned g_panelWindowHeight = 0;
unsigned g_panelBackbufferWidth = 0;
unsigned g_panelBackbufferHeight = 0;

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

/* WritePrivateProfileStringA returns 0 on read-only/locked/full files; the
   old flush helpers ignored that and marked the value as saved anyway. */
bool g_iniWriteError = false;
DWORD g_iniWriteErrorTick = 0;
char g_iniWriteErrorFile[64] = "";

void MarkIniWriteResult(bool ok, const char* fileName) {
    if (ok) {
        return;
    }
    const DWORD now = GetTickCount();
    const bool wasError = g_iniWriteError &&
                          now - g_iniWriteErrorTick < 8000;
    g_iniWriteError = true;
    g_iniWriteErrorTick = now;
    if (fileName && strcmp(g_iniWriteErrorFile, fileName) != 0) {
        _snprintf_s(g_iniWriteErrorFile, sizeof(g_iniWriteErrorFile),
                    _TRUNCATE, "%s", fileName);
    }
    if (!wasError) {
        Log(EE_LEVEL_WARN, "hudgui: could not save %s - is the file read-only "
            "or locked by another program? Changes stay pending and will be "
            "retried.",
            (fileName && fileName[0]) ? fileName : "an INI file");
    }
}

bool WriteIniValue(const char* section, const char* key, const char* value,
                   const std::string& path, const char* fileName) {
    if (path.empty()) {
        MarkIniWriteResult(false, fileName);
        return false;
    }
    const bool ok =
        WritePrivateProfileStringA(section, key, value, path.c_str()) != 0;
    MarkIniWriteResult(ok, fileName);
    return ok;
}

bool WriteIniInt(const char* section, const char* key, int value,
                 const std::string& path, const char* fileName) {
    char text[16];
    _snprintf_s(text, sizeof(text), _TRUNCATE, "%d", value);
    return WriteIniValue(section, key, text, path, fileName);
}

bool WriteIniFloat(const char* section, const char* key, float value,
                   const std::string& path, const char* fileName,
                   const char* format = "%.3f") {
    char text[32];
    _snprintf_s(text, sizeof(text), _TRUNCATE, format, value);
    return WriteIniValue(section, key, text, path, fileName);
}

void LoadSettings(const std::string& path) {
    const char* ini = path.empty() ? NULL : path.c_str();
    g_settings.enabled = GetPrivateProfileIntA("Panel", "Enabled", 1, ini) != 0;
    /* GetPrivateProfileInt does not understand "0x79", so a hex value would
       read as 0 and silently fall back to F10. Parse the text ourselves:
       hexadecimal only with a 0x/0X prefix, otherwise decimal (so "010" is 10,
       not octal 8). */
    char keyText[32] = { 0 };
    GetPrivateProfileStringA("Panel", "ToggleKey", "", keyText, sizeof(keyText), ini);
    const char* keyStart = keyText;
    while (*keyStart == ' ' || *keyStart == '\t') {
        ++keyStart;
    }
    const int keyBase =
        keyStart[0] == '0' && (keyStart[1] == 'x' || keyStart[1] == 'X') ? 16 : 10;
    char* keyEnd = NULL;
    const long keyValue = keyStart[0] ? strtol(keyStart, &keyEnd, keyBase) : 0;
    while (keyEnd && (*keyEnd == ' ' || *keyEnd == '\t')) {
        ++keyEnd;
    }
    const bool keyValid = keyStart[0] && keyEnd && keyEnd != keyStart &&
                          *keyEnd == '\0';
    g_settings.toggleKey = (keyValid && keyValue > 0 && keyValue <= 0xFF)
                               ? (int)keyValue
                               : VK_F10;
    if (keyStart[0] && (!keyValid || keyValue <= 0 || keyValue > 0xFF)) {
        Log(EE_LEVEL_WARN, "hudgui: ToggleKey \"%s\" is not a virtual-key code "
            "(1-255, decimal or 0x..); using F10", keyText);
    }
    g_settings.uiScale = (unsigned)GetPrivateProfileIntA("Panel", "UiScale", 100, ini);
    if (g_settings.uiScale < 60) g_settings.uiScale = 60;
    if (g_settings.uiScale > 300) g_settings.uiScale = 300;
    char buffer[32];
    GetPrivateProfileStringA("Panel", "Opacity", "0.85", buffer, sizeof(buffer), ini);
    g_settings.opacity = (float)atof(buffer);
    if (g_settings.opacity < 0.35f) g_settings.opacity = 0.35f;
    if (g_settings.opacity > 1.0f) g_settings.opacity = 1.0f;
    g_settings.statsAlways = GetPrivateProfileIntA("Panel", "StatsAlways", 0, ini) != 0 ? 1 : 0;
    GetPrivateProfileStringA("Panel", "Language", "auto", g_settings.language,
                             sizeof(g_settings.language), ini);
    if (!g_settings.language[0]) {
        _snprintf_s(g_settings.language, sizeof(g_settings.language), _TRUNCATE,
                    "auto");
    }
    g_panelLanguage = ResolveUiLanguage(g_settings.language);
    g_uiScale = ((float)g_settings.uiScale / 100.0f) * g_autoScale;
}

/* ---- the values this panel edits ------------------------------------------ */
struct HudValues {
    int enabled;
    int scalePercent, barIconScale, tripsStatusScale;
    int barIconOffsetX, barIconOffsetY;
    int orbTextDX, orbTextDY, debugOrb, debugOrbValue;
    int subtitleScale, captionDX;
    int subtitleBoxOpacity, subtitleOffsetX, subtitleOffsetY, subtitleSafeMarginX;
    int textScale;
    int uiTextScale;
    int overlayScale;
    float overlayOffsetX, overlayOffsetY;
    int overlayIconScale;
    int commandOffsetX, commandOffsetY;
    int hudMode;
    int dynamicHudDelayMs;
    int hideHud;
};

HudValues g_values;
HudValues g_written;

int ReadKey(const char* key, int fallback) {
    return GetPrivateProfileIntA("HUD", key, fallback, g_hudIniPath.c_str());
}

/* New names first, then the key this value had before the elements were named
   after the game's own classes, so an older ini still loads. */
int ReadKeyCompat(const char* key, const char* legacy, int fallback) {
    const int missing = -123456789;
    int value = ReadKey(key, missing);
    if (value == missing) {
        value = ReadKey(legacy, fallback);
    }
    return value;
}

float ReadKeyFloat(const char* key, float fallback) {
    char buffer[64] = "";
    if (!g_hudIniPath.empty()) {
        GetPrivateProfileStringA("HUD", key, "", buffer, sizeof(buffer),
                                 g_hudIniPath.c_str());
    }
    if (buffer[0] == '\0') {
        return fallback;
    }
    return (float)atof(buffer);
}

bool WriteKey(const char* key, int value) {
    return WriteIniInt("HUD", key, value, g_hudIniPath, "hudscale.ini");
}

bool WriteKeyFloat(const char* key, float value) {
    return WriteIniFloat("HUD", key, value, g_hudIniPath, "hudscale.ini",
                         "%g");
}

void LoadHudValues() {
    /* Fallbacks match the shipped hudscale.ini template (F-325). */
    g_values.enabled         = ReadKey("Enabled", 1) != 0 ? 1 : 0;
    g_values.scalePercent    = ReadKey("ScalePercent", 92);
    g_values.barIconScale      = ReadKeyCompat("BarIconScale", "IconScale", 68);
    g_values.tripsStatusScale  = ReadKeyCompat("TripsStatusScale", "CornerIconScale", 81);
    g_values.barIconOffsetX    = ReadKeyCompat("BarIconOffsetX", "IconOffsetX", -3);
    g_values.barIconOffsetY    = ReadKeyCompat("BarIconOffsetY", "IconOffsetY", -7);
    g_values.orbTextDX       = ReadKey("OrbTextDX", 50);
    g_values.orbTextDY       = ReadKey("OrbTextDY", 39);
    g_values.debugOrb        = ReadKey("DebugOrb", 0) != 0 ? 1 : 0;
    g_values.debugOrbValue   = ReadKey("DebugOrbValue", 1234);
    g_values.subtitleScale   = ReadKey("SubtitleScale", 130);
    g_values.subtitleBoxOpacity = ReadKey("SubtitleBoxOpacity", 0);
    if (g_values.subtitleBoxOpacity < 0) g_values.subtitleBoxOpacity = 0;
    if (g_values.subtitleBoxOpacity > 100) g_values.subtitleBoxOpacity = 100;
    g_values.subtitleOffsetX = ReadKey("SubtitleOffsetX", 0);
    if (g_values.subtitleOffsetX < -25) g_values.subtitleOffsetX = -25;
    if (g_values.subtitleOffsetX > 25) g_values.subtitleOffsetX = 25;
    g_values.subtitleOffsetY = ReadKey("SubtitleOffsetY", 0);
    if (g_values.subtitleOffsetY < -25) g_values.subtitleOffsetY = -25;
    if (g_values.subtitleOffsetY > 25) g_values.subtitleOffsetY = 25;
    g_values.subtitleSafeMarginX = ReadKey("SubtitleSafeMarginX", 0);
    if (g_values.subtitleSafeMarginX < 0) g_values.subtitleSafeMarginX = 0;
    if (g_values.subtitleSafeMarginX > 25) g_values.subtitleSafeMarginX = 25;
    g_values.textScale       = ReadKey("TextScale", 100);
    g_values.uiTextScale     = ReadKey("UiTextScale", 100);
    g_values.captionDX       = ReadKey("CaptionDX", 0);
    g_values.overlayScale    = ReadKey("OverlayScale", 70);
    g_values.overlayOffsetX  = ReadKeyFloat("OverlayOffsetX", -12.0f);
    if (g_values.overlayOffsetX < -25.0f) g_values.overlayOffsetX = -25.0f;
    if (g_values.overlayOffsetX > 25.0f) g_values.overlayOffsetX = 25.0f;
    g_values.overlayOffsetY  = ReadKeyFloat("OverlayOffsetY", -17.0f);
    if (g_values.overlayOffsetY < -25.0f) g_values.overlayOffsetY = -25.0f;
    if (g_values.overlayOffsetY > 25.0f) g_values.overlayOffsetY = 25.0f;
    g_values.overlayIconScale = ReadKey("OverlayIconScale", 300);
    if (g_values.overlayIconScale < 0) {
        g_values.overlayIconScale = 0;
    }
    if (g_values.overlayIconScale > 300) {
        g_values.overlayIconScale = 300;
    }
    g_values.commandOffsetX = ReadKey("CommandOffsetX", 0);
    g_values.commandOffsetY = ReadKey("CommandOffsetY", 0);
    g_values.hudMode        = ReadKey("HudMode", -1);
    if (g_values.hudMode < 0 || g_values.hudMode > 2) {
        g_values.hudMode = ReadKey("HideHud", 0) != 0 ? 2 : 0;
    }
    g_values.dynamicHudDelayMs = ReadKey("DynamicHudDelayMs", 3000);
    if (g_values.dynamicHudDelayMs < 500) g_values.dynamicHudDelayMs = 500;
    if (g_values.dynamicHudDelayMs > 15000) g_values.dynamicHudDelayMs = 15000;
    g_values.hideHud        = g_values.hudMode == 2 ? 1 : 0;
    g_written = g_values;
}

/* A slider changes on every frame of a drag, and each write makes hudscale
   re-read the whole file. 120 ms is fast enough to look live and turns a drag
   into a handful of writes instead of one per frame. `force` is used when the
   panel closes, so no final value is left pending. */
DWORD g_lastFlush = 0;
bool g_hudFlushFailed = false;

bool FlushHudValues(bool force) {
    if (memcmp(&g_values, &g_written, sizeof(g_values)) == 0) {
        return true;
    }
    const DWORD now = GetTickCount();
    if (!force && now - g_lastFlush < 120) {
        return false;
    }
    if (force && g_hudFlushFailed && now - g_lastFlush < 1000) {
        return false;
    }
    g_lastFlush = now;

    bool ok = true;
    if (g_values.enabled != g_written.enabled)
        ok &= WriteKey("Enabled", g_values.enabled);
    if (g_values.scalePercent != g_written.scalePercent)
        ok &= WriteKey("ScalePercent", g_values.scalePercent);
    if (g_values.barIconScale != g_written.barIconScale)
        ok &= WriteKey("BarIconScale", g_values.barIconScale);
    if (g_values.tripsStatusScale != g_written.tripsStatusScale)
        ok &= WriteKey("TripsStatusScale", g_values.tripsStatusScale);
    if (g_values.barIconOffsetX != g_written.barIconOffsetX)
        ok &= WriteKey("BarIconOffsetX", g_values.barIconOffsetX);
    if (g_values.barIconOffsetY != g_written.barIconOffsetY)
        ok &= WriteKey("BarIconOffsetY", g_values.barIconOffsetY);
    if (g_values.orbTextDX != g_written.orbTextDX)
        ok &= WriteKey("OrbTextDX", g_values.orbTextDX);
    if (g_values.orbTextDY != g_written.orbTextDY)
        ok &= WriteKey("OrbTextDY", g_values.orbTextDY);
    if (g_values.debugOrb != g_written.debugOrb)
        ok &= WriteKey("DebugOrb", g_values.debugOrb);
    if (g_values.debugOrbValue != g_written.debugOrbValue)
        ok &= WriteKey("DebugOrbValue", g_values.debugOrbValue);
    if (g_values.subtitleScale != g_written.subtitleScale)
        ok &= WriteKey("SubtitleScale", g_values.subtitleScale);
    if (g_values.textScale != g_written.textScale)
        ok &= WriteKey("TextScale", g_values.textScale);
    if (g_values.uiTextScale != g_written.uiTextScale)
        ok &= WriteKey("UiTextScale", g_values.uiTextScale);
    if (g_values.captionDX != g_written.captionDX)
        ok &= WriteKey("CaptionDX", g_values.captionDX);
    if (g_values.subtitleBoxOpacity != g_written.subtitleBoxOpacity)
        ok &= WriteKey("SubtitleBoxOpacity", g_values.subtitleBoxOpacity);
    if (g_values.subtitleOffsetX != g_written.subtitleOffsetX)
        ok &= WriteKey("SubtitleOffsetX", g_values.subtitleOffsetX);
    if (g_values.subtitleOffsetY != g_written.subtitleOffsetY)
        ok &= WriteKey("SubtitleOffsetY", g_values.subtitleOffsetY);
    if (g_values.subtitleSafeMarginX != g_written.subtitleSafeMarginX)
        ok &= WriteKey("SubtitleSafeMarginX", g_values.subtitleSafeMarginX);
    if (g_values.overlayScale != g_written.overlayScale)
        ok &= WriteKey("OverlayScale", g_values.overlayScale);
    if (g_values.overlayOffsetX != g_written.overlayOffsetX)
        ok &= WriteKeyFloat("OverlayOffsetX", g_values.overlayOffsetX);
    if (g_values.overlayOffsetY != g_written.overlayOffsetY)
        ok &= WriteKeyFloat("OverlayOffsetY", g_values.overlayOffsetY);
    if (g_values.overlayIconScale != g_written.overlayIconScale)
        ok &= WriteKey("OverlayIconScale", g_values.overlayIconScale);
    if (g_values.commandOffsetX != g_written.commandOffsetX)
        ok &= WriteKey("CommandOffsetX", g_values.commandOffsetX);
    if (g_values.commandOffsetY != g_written.commandOffsetY)
        ok &= WriteKey("CommandOffsetY", g_values.commandOffsetY);
    if (g_values.hudMode != g_written.hudMode)
        ok &= WriteKey("HudMode", g_values.hudMode);
    if (g_values.dynamicHudDelayMs != g_written.dynamicHudDelayMs)
        ok &= WriteKey("DynamicHudDelayMs", g_values.dynamicHudDelayMs);
    if (g_values.hideHud != g_written.hideHud)
        ok &= WriteKey("HideHud", g_values.hideHud);
    g_hudFlushFailed = !ok;
    if (ok) {
        g_written = g_values;
    }
    return ok;
}

/* ---- input hub values (plugins\input.ini, [MenuMouse]) -------------------- */
void ResolveInputHub();

struct InputValues {
    int menuCursorSize;
    int rawMouseInput;
    int rawMouseSensitivity;
    int rawMouseAcceleration;
    int rawMouseInvertX;
    int rawMouseInvertY;
    int stickDeadzonePercent;
    int stickResponsePercent;
    char toggleWalkKey[40];
    char toggleWalkPad[16];
};

InputValues g_inputValues;
InputValues g_inputWritten;

void LoadInputValues() {
    const char* ini = g_inputIniPath.empty() ? NULL : g_inputIniPath.c_str();
    g_inputValues.menuCursorSize =
        GetPrivateProfileIntA("MenuMouse", "CursorSize", 150, ini);
    if (g_inputValues.menuCursorSize < 25) g_inputValues.menuCursorSize = 25;
    if (g_inputValues.menuCursorSize > 400) g_inputValues.menuCursorSize = 400;
    g_inputValues.rawMouseInput =
        GetPrivateProfileIntA("Controls", "RawMouseInput", 1, ini) != 0 ? 1 : 0;
    g_inputValues.rawMouseSensitivity =
        GetPrivateProfileIntA("Controls", "RawMouseSensitivity", 100, ini);
    if (g_inputValues.rawMouseSensitivity < 10) g_inputValues.rawMouseSensitivity = 10;
    if (g_inputValues.rawMouseSensitivity > 500) g_inputValues.rawMouseSensitivity = 500;
    g_inputValues.rawMouseAcceleration =
        GetPrivateProfileIntA("Controls", "RawMouseAcceleration", 0, ini);
    if (g_inputValues.rawMouseAcceleration < 0) g_inputValues.rawMouseAcceleration = 0;
    if (g_inputValues.rawMouseAcceleration > 100) g_inputValues.rawMouseAcceleration = 100;
    g_inputValues.rawMouseInvertX =
        GetPrivateProfileIntA("Controls", "RawMouseInvertX", 0, ini) != 0 ? 1 : 0;
    g_inputValues.rawMouseInvertY =
        GetPrivateProfileIntA("Controls", "RawMouseInvertY", 0, ini) != 0 ? 1 : 0;
    g_inputValues.stickDeadzonePercent =
        GetPrivateProfileIntA("Controls", "StickDeadzonePercent", 100, ini);
    if (g_inputValues.stickDeadzonePercent < 0) g_inputValues.stickDeadzonePercent = 0;
    if (g_inputValues.stickDeadzonePercent > 300) g_inputValues.stickDeadzonePercent = 300;
    g_inputValues.stickResponsePercent =
        GetPrivateProfileIntA("Controls", "StickResponsePercent", 100, ini);
    if (g_inputValues.stickResponsePercent < 50) g_inputValues.stickResponsePercent = 50;
    if (g_inputValues.stickResponsePercent > 200) g_inputValues.stickResponsePercent = 200;
    g_inputValues.toggleWalkKey[0] = 0;
    {
        char buffer[40] = { 0 };
        GetPrivateProfileStringA("Controls", "ToggleWalkKey", "", buffer,
                                 sizeof(buffer), ini);
        strncpy_s(g_inputValues.toggleWalkKey, sizeof(g_inputValues.toggleWalkKey),
                  buffer, _TRUNCATE);
    }
    g_inputValues.toggleWalkPad[0] = 0;
    {
        char buffer[16] = { 0 };
        GetPrivateProfileStringA("Controls", "ToggleWalkPad", "", buffer,
                                 sizeof(buffer), ini);
        strncpy_s(g_inputValues.toggleWalkPad, sizeof(g_inputValues.toggleWalkPad),
                  buffer, _TRUNCATE);
    }
    g_inputWritten = g_inputValues;
}

void ReloadInputHub() {
    ResolveInputHub();
    if (g_inputReloadSettings) {
        g_inputReloadSettings();
    }
}

DWORD g_lastInputFlush = 0;
bool g_inputFlushFailed = false;

bool FlushInputValues(bool force) {
    if (memcmp(&g_inputValues, &g_inputWritten, sizeof(g_inputValues)) == 0) {
        return true;
    }
    const DWORD now = GetTickCount();
    if (!force && now - g_lastInputFlush < 120) {
        return false;
    }
    if (force && g_inputFlushFailed && now - g_lastInputFlush < 1000) {
        return false;
    }
    g_lastInputFlush = now;
    bool ok = true;
    if (g_inputValues.menuCursorSize != g_inputWritten.menuCursorSize) {
        ok &= WriteIniInt("MenuMouse", "CursorSize", g_inputValues.menuCursorSize,
                          g_inputIniPath, "input.ini");
    }
    if (g_inputValues.rawMouseInput != g_inputWritten.rawMouseInput) {
        ok &= WriteIniInt("Controls", "RawMouseInput", g_inputValues.rawMouseInput,
                          g_inputIniPath, "input.ini");
    }
    if (g_inputValues.rawMouseSensitivity != g_inputWritten.rawMouseSensitivity) {
        ok &= WriteIniInt("Controls", "RawMouseSensitivity",
                          g_inputValues.rawMouseSensitivity, g_inputIniPath,
                          "input.ini");
    }
    if (g_inputValues.rawMouseAcceleration != g_inputWritten.rawMouseAcceleration) {
        ok &= WriteIniInt("Controls", "RawMouseAcceleration",
                          g_inputValues.rawMouseAcceleration, g_inputIniPath,
                          "input.ini");
    }
    if (g_inputValues.rawMouseInvertX != g_inputWritten.rawMouseInvertX) {
        ok &= WriteIniInt("Controls", "RawMouseInvertX",
                          g_inputValues.rawMouseInvertX, g_inputIniPath, "input.ini");
    }
    if (g_inputValues.rawMouseInvertY != g_inputWritten.rawMouseInvertY) {
        ok &= WriteIniInt("Controls", "RawMouseInvertY",
                          g_inputValues.rawMouseInvertY, g_inputIniPath, "input.ini");
    }
    if (g_inputValues.stickDeadzonePercent != g_inputWritten.stickDeadzonePercent) {
        ok &= WriteIniInt("Controls", "StickDeadzonePercent",
                          g_inputValues.stickDeadzonePercent, g_inputIniPath,
                          "input.ini");
    }
    if (g_inputValues.stickResponsePercent != g_inputWritten.stickResponsePercent) {
        ok &= WriteIniInt("Controls", "StickResponsePercent",
                          g_inputValues.stickResponsePercent, g_inputIniPath,
                          "input.ini");
    }
    g_inputFlushFailed = !ok;
    if (ok) {
        g_inputWritten = g_inputValues;
        ReloadInputHub();
    }
    return ok;
}

/* ---- rebindable controls profile (input.ini [Bindings], Wave 3 F-358) ----- */
const int kBindKbmCount = 19;
const int kBindPadCount = 15;
const char* kBindKbmIds[kBindKbmCount] = {
    "MoveForward", "MoveBack", "MoveLeft", "MoveRight", "Jump", "Attack",
    "HeavyAttack", "Grab", "Block", "Aim", "Locator", "Distract", "Cloud",
    "Back", "Pause", "DPadUp", "DPadDown", "DPadLeft", "DPadRight"
};
const char* kBindPadIds[kBindPadCount] = {
    "Jump", "Grab", "Attack", "HeavyAttack", "Locator", "Distract", "Aim",
    "Block", "Cloud", "Back", "Start", "DPadUp", "DPadDown",
    "DPadLeft", "DPadRight"
};
const char* kBindPadDefaults[kBindPadCount] = {
    "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "R3", "Back", "Start",
    "DUp", "DDown", "DLeft", "DRight"
};
/* Valid gamepad tokens (a physical button may be assigned to any action;
   L3 is still a valid source token even though the game has no sprint). */
const char* kBindPadTokens[16] = {
    "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "L3", "R3", "Back", "Start",
    "DUp", "DDown", "DLeft", "DRight"
};
/* Popular PC keyboard/mouse preset (Steam guide "Keyboard/mouse controls"):
   WASD movement, arrows D-pad, mouse look/attack, F heavy, E action, Shift
   block, Space jump, C cloud.  Entries that name the action's canonical
   stock key are neutral (the hub keeps the action's original binding). */
const char* kKbmPresetEnhanced[kBindKbmCount] = {
    "W", "S", "A", "D",
    "SpaceBar", "LeftMouseButton", "F", "E", "LeftShift", "RightMouseButton",
    "MiddleMouseButton", "Q", "C", "BackSpace", "Escape",
    "Up", "Down", "Left", "Right"
};
struct BindingValues {
    char kbm[kBindKbmCount][40];
    char pad[kBindPadCount][16];
};
BindingValues g_bindValues;
int g_bindCaptureRow = -1;
int g_bindCaptureCol = -1;   /* 0 = keyboard/mouse, 1 = gamepad */
/* Rebind table rows (the Walk toggle row sits where Sprint used to be; it
   uses both columns: the keyboard/mouse column stores [Controls] ToggleWalkKey
   and the gamepad column stores [Controls] ToggleWalkPad). kbm >= 0 =
   Kbm_* action index, kWalkBindKbm = walk toggle, -1 = no keyboard/mouse
   binding; pad >= 0 = Pad_* action index, kWalkBindPad = walk toggle gamepad
   button, -1 = no gamepad binding. */
const int kWalkBindKbm = -2;
const int kWalkBindPad = -2;
struct BindRowDef { const char* label; int kbm; int pad; };
const int kBindRowCount = 20;
const BindRowDef kBindRows[kBindRowCount] = {
    { "Move forward", 0, -1 }, { "Move back", 1, -1 },
    { "Move left", 2, -1 }, { "Move right", 3, -1 },
    { "Jump", 4, 0 }, { "Attack", 5, 2 }, { "Heavy attack", 6, 3 },
    { "Grab / Interact", 7, 1 }, { "Block", 8, 7 }, { "Aim", 9, 6 },
    { "Locator Trip", 10, 4 }, { "Distract", 11, 5 },
    { "Cloud", 12, 8 },
    { "Walk toggle", kWalkBindKbm, kWalkBindPad },
    { "Back / Skip cutscene", 13, 9 }, { "Pause", 14, 10 },
    { "D-pad Up", 15, 11 }, { "D-pad Down", 16, 12 },
    { "D-pad Left", 17, 13 }, { "D-pad Right", 18, 14 },
};

bool IsPadTokenValid(const char* token) {
    if (!token) return false;
    for (int i = 0; i < 16; ++i) {
        if (strcmp(token, kBindPadTokens[i]) == 0) return true;
    }
    return false;
}

bool WriteWalkToggleKey(const char* token) {
    if (!WriteIniValue("Controls", "ToggleWalkKey", token ? token : "",
                       g_inputIniPath, "input.ini")) {
        return false;
    }
    strncpy_s(g_inputValues.toggleWalkKey, sizeof(g_inputValues.toggleWalkKey),
              token ? token : "", _TRUNCATE);
    strncpy_s(g_inputWritten.toggleWalkKey, sizeof(g_inputWritten.toggleWalkKey),
              token ? token : "", _TRUNCATE);
    ReloadInputHub();
    return true;
}

bool WriteWalkTogglePad(const char* token) {
    if (!WriteIniValue("Controls", "ToggleWalkPad", token ? token : "",
                       g_inputIniPath, "input.ini")) {
        return false;
    }
    strncpy_s(g_inputValues.toggleWalkPad, sizeof(g_inputValues.toggleWalkPad),
              token ? token : "", _TRUNCATE);
    strncpy_s(g_inputWritten.toggleWalkPad, sizeof(g_inputWritten.toggleWalkPad),
              token ? token : "", _TRUNCATE);
    ReloadInputHub();
    return true;
}


/* ---- controller glyph style (glyphs.asi, Wave 4) --------------------------- */
int GetGlyphStyle() {
    const char* ini = g_glyphsIniPath.empty() ? NULL : g_glyphsIniPath.c_str();
    int style = GetPrivateProfileIntA("Glyphs", "Style", 0, ini);
    if (style < 0) style = 0;
    if (style > 5) style = 5;
    /* Legacy six-style list (StylesVersion < 2): map to Xbox/PlayStation/
       Steam Deck/Switch Pro the same way glyphs.asi does. */
    if (GetPrivateProfileIntA("Glyphs", "StylesVersion", 0, ini) < 2) {
        if (style == 4) style = 1;
        else if (style == 5) style = 3;
        else if (style != 2) style = 0;
    }
    if (style > 3) style = 0;
    return style;
}

void SetGlyphStyle(int style) {
    if (style < 0) style = 0;
    if (style > 3) style = 3;
    WriteIniInt("Glyphs", "StylesVersion", 2, g_glyphsIniPath, "glyphs.ini");
    if (WriteIniInt("Glyphs", "Style", style, g_glyphsIniPath, "glyphs.ini")) {
        HMODULE glyphs = GetModuleHandleA("glyphs.asi");
        if (glyphs) {
            typedef int (__cdecl *GlyphsSetStyleFn)(int);
            GlyphsSetStyleFn setStyle =
                (GlyphsSetStyleFn)GetProcAddress(glyphs, "EEGlyphsSetStyle");
            if (setStyle) setStyle(style);
        }
        Log(EE_LEVEL_INFO, "hudgui: glyph style set to %d", style);
    }
}

void LoadBindingValues() {
    const char* ini = g_inputIniPath.empty() ? NULL : g_inputIniPath.c_str();
    for (int i = 0; i < kBindKbmCount; ++i) {
        char key[64];
        _snprintf_s(key, sizeof(key), _TRUNCATE, "Kbm_%s", kBindKbmIds[i]);
        g_bindValues.kbm[i][0] = 0;
        GetPrivateProfileStringA("Bindings", key, "", g_bindValues.kbm[i], 40, ini);
        if (strlen(g_bindValues.kbm[i]) == 0) g_bindValues.kbm[i][0] = 0;
    }
    for (int i = 0; i < kBindPadCount; ++i) {
        char key[64];
        _snprintf_s(key, sizeof(key), _TRUNCATE, "Pad_%s", kBindPadIds[i]);
        char buffer[32] = { 0 };
        GetPrivateProfileStringA("Bindings", key, kBindPadDefaults[i], buffer,
                                 sizeof(buffer), ini);
        const char* chosen = IsPadTokenValid(buffer) ? buffer : kBindPadDefaults[i];
        strncpy_s(g_bindValues.pad[i], sizeof(g_bindValues.pad[i]), chosen, _TRUNCATE);
    }
}

void CancelBindingCapture() {
    if (g_bindCaptureRow >= 0) {
        ResolveInputHub();
        if (g_inputCancelCapture) g_inputCancelCapture();
        g_bindCaptureRow = -1;
        g_bindCaptureCol = -1;
    }
}

bool WriteKbmBinding(int index, const char* token) {
    if (index < 0 || index >= kBindKbmCount) return false;
    if (strcmp(g_bindValues.kbm[index], token) == 0) return true;
    char key[64];
    _snprintf_s(key, sizeof(key), _TRUNCATE, "Kbm_%s", kBindKbmIds[index]);
    if (!WriteIniValue("Bindings", key, token, g_inputIniPath, "input.ini")) {
        Log(EE_LEVEL_WARN, "hudgui: kbm write failed for %s", key);
        return false;
    }
    strncpy_s(g_bindValues.kbm[index], 40, token, _TRUNCATE);
    return true;
}

bool WritePadBinding(int index, const char* token) {
    if (index < 0 || index >= kBindPadCount) return false;
    if (strcmp(g_bindValues.pad[index], token) == 0) return true;
    char key[64];
    _snprintf_s(key, sizeof(key), _TRUNCATE, "Pad_%s", kBindPadIds[index]);
    if (!WriteIniValue("Bindings", key, token, g_inputIniPath, "input.ini")) {
        return false;
    }
    strncpy_s(g_bindValues.pad[index], sizeof(g_bindValues.pad[index]), token,
              _TRUNCATE);
    return true;
}

/* Splits "A / B / C" into tokens. Returns count. */
int SplitBindingTokens(const char* text, char tokens[4][40]) {
    int count = 0;
    if (!text) return 0;
    const char* p = text;
    while (*p && count < 4) {
        while (*p == ' ') ++p;
        const char* start = p;
        while (*p && !(p[0] == ' ' && p[1] == '/' && p[2] == ' ')) ++p;
        size_t len = (size_t)(p - start);
        if (len > 0) {
            if (len > 39) len = 39;
            memcpy(tokens[count], start, len);
            tokens[count][len] = 0;
            ++count;
        }
        if (p[0] == ' ' && p[1] == '/' && p[2] == ' ') p += 3;
        else break;
    }
    return count;
}

void KbmOriginalTokens(int kbmIndex, char tokens[4][40], int* outCount) {
    *outCount = 0;
    if (!g_inputGetKbmOriginalKeys || kbmIndex < 0) return;
    char buffer[160] = { 0 };
    if (g_inputGetKbmOriginalKeys(kbmIndex, buffer, sizeof(buffer))) {
        *outCount = SplitBindingTokens(buffer, tokens);
    }
}

bool KbmEffectiveTokens(int kbmIndex, char tokens[4][40], int* outCount) {
    if (g_bindValues.kbm[kbmIndex][0]) {
        strncpy_s(tokens[0], 40, g_bindValues.kbm[kbmIndex], _TRUNCATE);
        *outCount = 1;
        return true;
    }
    KbmOriginalTokens(kbmIndex, tokens, outCount);
    return *outCount > 0;
}

bool KbmUsesToken(int kbmIndex, const char* token) {
    char tokens[4][40];
    int count = 0;
    KbmEffectiveTokens(kbmIndex, tokens, &count);
    for (int i = 0; i < count; ++i) {
        if (strcmp(tokens[i], token) == 0) return true;
    }
    return false;
}

void KbmDisplay(int kbmIndex, char* shortOut, size_t shortSize, char* fullOut,
                size_t fullSize) {
    char tokens[4][40];
    int count = 0;
    KbmEffectiveTokens(kbmIndex, tokens, &count);
    if (count <= 0) {
        strncpy_s(shortOut, shortSize, "?", _TRUNCATE);
        strncpy_s(fullOut, fullSize, "?", _TRUNCATE);
        return;
    }
    size_t used = 0;
    fullOut[0] = 0;
    for (int i = 0; i < count; ++i) {
        const int n = _snprintf_s(fullOut + used, fullSize - used, _TRUNCATE,
                                  "%s%s", used ? " / " : "", tokens[i]);
        if (n > 0) used += (size_t)n;
        if (used >= fullSize - 1) break;
    }
    if (count > 1) {
        _snprintf_s(shortOut, shortSize, _TRUNCATE, "%s +", tokens[0]);
    } else {
        strncpy_s(shortOut, shortSize, tokens[0], _TRUNCATE);
    }
}

void ApplyCapturedBinding(const char* token) {
    if (g_bindCaptureRow < 0 || !token || !token[0]) return;
    const int row = g_bindCaptureRow;
    if (row < 0 || row >= kBindRowCount) return;
    const BindRowDef& def = kBindRows[row];
    bool changed = false;
    if (g_bindCaptureCol == 0) {
        if (def.kbm == kWalkBindKbm) {
            /* Capturing the walk toggle key already in use clears it. */
            WriteWalkToggleKey(strcmp(g_inputValues.toggleWalkKey, token) == 0
                                   ? "" : token);
            return;
        }
        const int k = def.kbm;
        if (k < 0) return;
        if (KbmUsesToken(k, token)) {
            /* Back to the game's own binding when the captured key already
               belongs to this action. */
            changed |= WriteKbmBinding(k, "");
        } else {
            int conflict = -1;
            for (int b = 0; b < kBindKbmCount; ++b) {
                if (b != k && KbmUsesToken(b, token)) { conflict = b; break; }
            }
            if (conflict >= 0) {
                char oldTokens[4][40];
                int oldCount = 0;
                KbmEffectiveTokens(k, oldTokens, &oldCount);
                const char* oldPrimary = oldCount > 0 ? oldTokens[0] : "";
                changed |= WriteKbmBinding(k, token);
                if (oldPrimary[0]) changed |= WriteKbmBinding(conflict, oldPrimary);
            } else {
                changed |= WriteKbmBinding(k, token);
            }
        }
    } else if (g_bindCaptureCol == 1) {
        if (def.pad == kWalkBindPad) {
            /* Capturing the walk toggle button already in use clears it. */
            WriteWalkTogglePad(strcmp(g_inputValues.toggleWalkPad, token) == 0
                                   ? "" : token);
            return;
        }
        const int p = def.pad;
        if (p < 0) return;
        const char* old = g_bindValues.pad[p];
        if (strcmp(old, token) == 0) return;
        int conflict = -1;
        for (int q = 0; q < kBindPadCount; ++q) {
            if (q != p && strcmp(g_bindValues.pad[q], token) == 0) {
                conflict = q;
                break;
            }
        }
        char oldCopy[16];
        strncpy_s(oldCopy, sizeof(oldCopy), old, _TRUNCATE);
        if (WritePadBinding(p, token)) changed = true;
        if (conflict >= 0) changed |= WritePadBinding(conflict, oldCopy);
    }
    if (changed) {
        ReloadInputHub();
    }
}

int KbmPresetState() {
    bool allEmpty = true;
    bool enhanced = true;
    for (int i = 0; i < kBindKbmCount; ++i) {
        if (g_bindValues.kbm[i][0]) allEmpty = false;
        if (strcmp(g_bindValues.kbm[i], kKbmPresetEnhanced[i]) != 0) {
            enhanced = false;
        }
    }
    if (enhanced) return 1;
    if (allEmpty) return 0;
    return 2;
}

void ApplyKbmPreset(int preset) {
    bool changed = false;
    for (int i = 0; i < kBindKbmCount; ++i) {
        changed |= WriteKbmBinding(i, preset == 1 ? kKbmPresetEnhanced[i] : "");
    }
    if (changed) ReloadInputHub();
    CancelBindingCapture();
}

/* ---- Photo Mode values (plugins\photo.ini, [Photo]) ----------------------- */
struct PhotoValues {
    int enabled;
    int showInterface; /* 1 = info/help bars + framing grid shown in Photo Mode */
    int grid;        /* 0 off, 1 rule of thirds, 2 golden ratio */
    int fov;         /* degrees */
    int moveSpeed;   /* percent of the debug camera's default speed */
    int roll;        /* roll / tilt in degrees, -90..+90 (0 = level) */
};

PhotoValues g_photoValues;
PhotoValues g_photoWritten;
extern bool g_photoActive;
void PhotoApplyHubConfiguration();

const char* kPhotoIniDefaults =
    "; Enslaved Enhanced - Photo Mode settings\r\n"
    "[Photo]\r\n"
    "; 1 = Photo Mode hotkey (P / Select+R3) active. It only changes\r\n"
    "; anything while Photo Mode is toggled on in gameplay.\r\n"
    "Enabled=1\r\n"
    "; 1 = show the Photo Mode info/help bars and framing grid; 0 starts with\r\n"
    "; them hidden. H (keyboard) or Start (gamepad) toggles it live in Photo Mode.\r\n"
    "ShowInterface=1\r\n"
    "; Framing grid: 0 = off, 1 = rule of thirds, 2 = golden ratio.\r\n"
    "Grid=0\r\n"
    "; Field of view in degrees (30-110). 65 is the default; mouse wheel or [ ]\r\n"
    "; adjusts it live, R / Reset FOV returns to the live gameplay FOV.\r\n"
    "Fov=65\r\n"
    "; Roll / tilt in degrees (-90..90, 0 = level). Z/C or gamepad D-pad\r\n"
    "; left/right tilt, V / R3 snaps 0/+90/-90, X / L3 resets to 0.\r\n"
    "Roll=0\r\n"
    "; Debug camera movement speed percent (100 = game default).\r\n"
    "MoveSpeed=100\r\n";

void LoadPhotoValues() {
    const char* ini = g_photoIniPath.empty() ? NULL : g_photoIniPath.c_str();
    g_photoValues.enabled =
        GetPrivateProfileIntA("Photo", "Enabled", 1, ini) != 0 ? 1 : 0;
    g_photoValues.showInterface =
        GetPrivateProfileIntA("Photo", "ShowInterface", 1, ini) != 0 ? 1 : 0;
    g_photoValues.grid = GetPrivateProfileIntA("Photo", "Grid", 0, ini);
    if (g_photoValues.grid < 0) g_photoValues.grid = 0;
    if (g_photoValues.grid > 2) g_photoValues.grid = 2;
    g_photoValues.fov = GetPrivateProfileIntA("Photo", "Fov", 65, ini);
    if (g_photoValues.fov < 30) g_photoValues.fov = 30;
    if (g_photoValues.fov > 110) g_photoValues.fov = 110;
    g_photoValues.moveSpeed =
        GetPrivateProfileIntA("Photo", "MoveSpeed", 100, ini);
    if (g_photoValues.moveSpeed < 25) g_photoValues.moveSpeed = 25;
    if (g_photoValues.moveSpeed > 400) g_photoValues.moveSpeed = 400;
    g_photoValues.roll = GetPrivateProfileIntA("Photo", "Roll", 0, ini);
    if (g_photoValues.roll < -90) g_photoValues.roll = -90;
    if (g_photoValues.roll > 90) g_photoValues.roll = 90;
    g_photoWritten = g_photoValues;
}

void ApplyPhotoSettingsToHub() {
    ResolveInputHub();
    if (g_inputPhotoConfigure) {
        g_inputPhotoConfigure((float)g_photoValues.fov,
                              (float)g_photoValues.moveSpeed, 1);
    }
    if (g_inputPhotoSetRoll) {
        g_inputPhotoSetRoll(g_photoValues.roll);
    }
}

DWORD g_lastPhotoFlush = 0;
bool g_photoFlushFailed = false;

bool FlushPhotoValues(bool force) {
    if (memcmp(&g_photoValues, &g_photoWritten, sizeof(g_photoValues)) == 0) {
        return true;
    }
    const DWORD now = GetTickCount();
    if (!force && now - g_lastPhotoFlush < 120) {
        return false;
    }
    if (force && g_photoFlushFailed && now - g_lastPhotoFlush < 1000) {
        return false;
    }
    g_lastPhotoFlush = now;
    bool ok = true;
    if (g_photoValues.enabled != g_photoWritten.enabled) {
        ok &= WriteIniInt("Photo", "Enabled", g_photoValues.enabled,
                          g_photoIniPath, "photo.ini");
    }
    if (g_photoValues.showInterface != g_photoWritten.showInterface) {
        ok &= WriteIniInt("Photo", "ShowInterface", g_photoValues.showInterface,
                          g_photoIniPath, "photo.ini");
    }
    if (g_photoValues.grid != g_photoWritten.grid) {
        ok &= WriteIniInt("Photo", "Grid", g_photoValues.grid,
                          g_photoIniPath, "photo.ini");
    }
    if (g_photoValues.fov != g_photoWritten.fov) {
        ok &= WriteIniInt("Photo", "Fov", g_photoValues.fov,
                          g_photoIniPath, "photo.ini");
    }
    if (g_photoValues.moveSpeed != g_photoWritten.moveSpeed) {
        ok &= WriteIniInt("Photo", "MoveSpeed", g_photoValues.moveSpeed,
                          g_photoIniPath, "photo.ini");
    }
    if (g_photoValues.roll != g_photoWritten.roll) {
        ok &= WriteIniInt("Photo", "Roll", g_photoValues.roll,
                          g_photoIniPath, "photo.ini");
    }
    g_photoFlushFailed = !ok;
    if (ok) {
        g_photoWritten = g_photoValues;
        ApplyPhotoSettingsToHub();
    }
    return ok;
}

/* ---- audio accessibility values (plugins\audio.ini, [Audio]) --------------- */

struct AudioValues {
    int mono;
};

AudioValues g_audioValues;
AudioValues g_audioWritten;

const char* kAudioIniDefaults =
    "; Enslaved Enhanced - audio accessibility settings\r\n"
    "; Volume stays in the game's own Audio Options (Effects, Music; dialogue\r\n"
    "; follows Effects).\r\n"
    "[Audio]\r\n"
    "; 1 = apply the setting below; 0 restores stock behaviour.\r\n"
    "Enabled=1\r\n"
    "; 1 = fold all output channels to mono on every channel. 0 = pass through.\r\n"
    "MonoDownmix=0\r\n";

void LoadAudioValues() {
    const char* ini = g_audioIniPath.empty() ? NULL : g_audioIniPath.c_str();
    g_audioValues.mono = GetPrivateProfileIntA("Audio", "MonoDownmix", 0, ini) != 0 ? 1 : 0;
    g_audioWritten = g_audioValues;
}

DWORD g_lastAudioFlush = 0;
bool g_audioFlushFailed = false;

bool FlushAudioValues(bool force) {
    if (memcmp(&g_audioValues, &g_audioWritten, sizeof(g_audioValues)) == 0) {
        return true;
    }
    const DWORD now = GetTickCount();
    if (!force && now - g_lastAudioFlush < 120) {
        return false;
    }
    if (force && g_audioFlushFailed && now - g_lastAudioFlush < 1000) {
        return false;
    }
    g_lastAudioFlush = now;
    bool ok = true;
    if (g_audioValues.mono != g_audioWritten.mono) {
        ok &= WriteIniInt("Audio", "MonoDownmix", g_audioValues.mono,
                          g_audioIniPath, "audio.ini");
    }
    g_audioFlushFailed = !ok;
    if (ok) {
        g_audioWritten = g_audioValues;
    }
    return ok;
}

/* ---- motion / visual comfort values (plugins\comfort.ini, [Comfort]) ------ */

struct ComfortValues {
    int screenShake;
    int cameraBob;
    int speedFov;
    int flashing;
    int colourblind;
};

ComfortValues g_comfortValues;
ComfortValues g_comfortWritten;

const char* kComfortIniDefaults =
    "; Enslaved Enhanced - motion and visual comfort settings\r\n"
    "[Comfort]\r\n"
    "; 1 = apply the settings below; 0 restores stock behaviour.\r\n"
    "Enabled=1\r\n"
    "; Camera screen-shake intensity, percent (0 = no shake, 100 = authored).\r\n"
    "ScreenShakePercent=100\r\n"
    "; Walking/running camera sway (bob) amplitude, percent (0 = still, 100 = authored).\r\n"
    "CameraBobPercent=100\r\n"
    "; Speed/boost field-of-view widening toward the base FOV, percent (0 = none, 100 = authored).\r\n"
    "SpeedFovPercent=100\r\n"
    "; 1 = suppress the pulsing pain/damage full-screen overlay (mi_painDamage).\r\n"
    "FlashingReduction=0\r\n"
    "; Colour-blind HUD tint preset: 0 = off, 1 = deuteranopia, 2 = protanopia, 3 = tritanopia.\r\n"
    "ColourblindPreset=0\r\n";

void LoadComfortValues() {
    const char* ini = g_comfortIniPath.empty() ? NULL : g_comfortIniPath.c_str();
    g_comfortValues.screenShake = GetPrivateProfileIntA("Comfort", "ScreenShakePercent", 100, ini);
    if (g_comfortValues.screenShake < 0) g_comfortValues.screenShake = 0;
    if (g_comfortValues.screenShake > 100) g_comfortValues.screenShake = 100;
    g_comfortValues.cameraBob = GetPrivateProfileIntA("Comfort", "CameraBobPercent", 100, ini);
    if (g_comfortValues.cameraBob < 0) g_comfortValues.cameraBob = 0;
    if (g_comfortValues.cameraBob > 100) g_comfortValues.cameraBob = 100;
    g_comfortValues.speedFov = GetPrivateProfileIntA("Comfort", "SpeedFovPercent", 100, ini);
    if (g_comfortValues.speedFov < 0) g_comfortValues.speedFov = 0;
    if (g_comfortValues.speedFov > 100) g_comfortValues.speedFov = 100;
    g_comfortValues.flashing = GetPrivateProfileIntA("Comfort", "FlashingReduction", 0, ini) != 0 ? 1 : 0;
    g_comfortValues.colourblind = GetPrivateProfileIntA("Comfort", "ColourblindPreset", 0, ini);
    if (g_comfortValues.colourblind < 0) g_comfortValues.colourblind = 0;
    if (g_comfortValues.colourblind > 3) g_comfortValues.colourblind = 3;
    g_comfortWritten = g_comfortValues;
}

DWORD g_lastComfortFlush = 0;
bool g_comfortFlushFailed = false;

bool FlushComfortValues(bool force) {
    if (memcmp(&g_comfortValues, &g_comfortWritten, sizeof(g_comfortValues)) == 0) {
        return true;
    }
    const DWORD now = GetTickCount();
    if (!force && now - g_lastComfortFlush < 120) {
        return false;
    }
    if (force && g_comfortFlushFailed && now - g_lastComfortFlush < 1000) {
        return false;
    }
    g_lastComfortFlush = now;
    bool ok = true;
    if (g_comfortValues.screenShake != g_comfortWritten.screenShake) {
        ok &= WriteIniInt("Comfort", "ScreenShakePercent", g_comfortValues.screenShake,
                          g_comfortIniPath, "comfort.ini");
    }
    if (g_comfortValues.cameraBob != g_comfortWritten.cameraBob) {
        ok &= WriteIniInt("Comfort", "CameraBobPercent", g_comfortValues.cameraBob,
                          g_comfortIniPath, "comfort.ini");
    }
    if (g_comfortValues.speedFov != g_comfortWritten.speedFov) {
        ok &= WriteIniInt("Comfort", "SpeedFovPercent", g_comfortValues.speedFov,
                          g_comfortIniPath, "comfort.ini");
    }
    if (g_comfortValues.flashing != g_comfortWritten.flashing) {
        ok &= WriteIniInt("Comfort", "FlashingReduction", g_comfortValues.flashing,
                          g_comfortIniPath, "comfort.ini");
    }
    if (g_comfortValues.colourblind != g_comfortWritten.colourblind) {
        ok &= WriteIniInt("Comfort", "ColourblindPreset", g_comfortValues.colourblind,
                          g_comfortIniPath, "comfort.ini");
    }
    g_comfortFlushFailed = !ok;
    if (ok) {
        g_comfortWritten = g_comfortValues;
    }
    return ok;
}

/* ---- display values -------------------------------------------------------
   Resolution and the rest of the display settings are written to display.ini
   and applied on the next launch. The engine's live resize path crashes with a
   world loaded, so there is deliberately no Apply-now path; Save flushes the
   file and the panel says so. */
struct DisplayValues {
    int enabled;
    int autoResolution;
    int width, height;
    int refreshHz;
    int fullscreen;   /* -1 leave, 0 windowed, 1 fullscreen */
    int borderless;   /* windowed, no frame, monitor-sized */
    int borderlessFallback; /* ini-only by request: a missing fullscreen mode
                               becomes borderless at that render size */
    int vsync;        /* -1 leave, 0 off, 1 on */
    int keepResolutionOnReset;
    int keepEngineSize;
    int d3d10MaxMsaa; /* 1 = off, 2/4/8 = D3D10 MSAA sample cap */
};

DisplayValues g_displayValues;
DisplayValues g_displayWritten;

int g_frameLock = 0;
int g_frameMaxFps = 60;
int g_frameMaxFpsWritten = 60;

int ReadDisplayKey(const char* key, int fallback) {
    return GetPrivateProfileIntA("Display", key, fallback,
                                 g_displayIniPath.c_str());
}

bool WriteDisplayKey(const char* key, int value) {
    return WriteIniInt("Display", key, value, g_displayIniPath, "display.ini");
}

const int kDisplayMinWidth = 320;
const int kDisplayMinHeight = 200;
const int kDisplayMaxDim = 16384;
const int kDisplayMaxRefreshHz = 1000;

int ClampDisplayFlag(int v) {
    return v != 0 ? 1 : 0;
}

bool DisplayResolutionValid(int width, int height) {
    if (width == 0 && height == 0) {
        return true;
    }
    return width >= kDisplayMinWidth && width <= kDisplayMaxDim &&
           height >= kDisplayMinHeight && height <= kDisplayMaxDim;
}

void LoadDisplayValues() {
    g_displayValues.enabled = ClampDisplayFlag(ReadDisplayKey("Enabled", 1));
    g_displayValues.autoResolution =
        ClampDisplayFlag(ReadDisplayKey("AutoResolution", 1));
    g_displayValues.width      = ReadDisplayKey("Width", 0);
    g_displayValues.height     = ReadDisplayKey("Height", 0);
    if (g_displayValues.width < 0) g_displayValues.width = 0;
    if (g_displayValues.height < 0) g_displayValues.height = 0;
    if (g_displayValues.width > kDisplayMaxDim)
        g_displayValues.width = kDisplayMaxDim;
    if (g_displayValues.height > kDisplayMaxDim)
        g_displayValues.height = kDisplayMaxDim;
    if ((g_displayValues.width == 0) != (g_displayValues.height == 0)) {
        g_displayValues.width = 0;
        g_displayValues.height = 0;
    } else if (g_displayValues.width > 0) {
        if (g_displayValues.width < kDisplayMinWidth)
            g_displayValues.width = kDisplayMinWidth;
        if (g_displayValues.height < kDisplayMinHeight)
            g_displayValues.height = kDisplayMinHeight;
    }
    g_displayValues.refreshHz = ReadDisplayKey("RefreshHz", 0);
    if (g_displayValues.refreshHz < 0) g_displayValues.refreshHz = 0;
    if (g_displayValues.refreshHz > kDisplayMaxRefreshHz)
        g_displayValues.refreshHz = kDisplayMaxRefreshHz;
    g_displayValues.fullscreen = ReadDisplayKey("Fullscreen", -1);
    if (g_displayValues.fullscreen < -1) g_displayValues.fullscreen = -1;
    if (g_displayValues.fullscreen > 1) g_displayValues.fullscreen = 1;
    g_displayValues.borderless =
        ClampDisplayFlag(ReadDisplayKey("Borderless", 0));
    g_displayValues.borderlessFallback =
        ClampDisplayFlag(ReadDisplayKey("BorderlessFallback", 1));
    g_displayValues.vsync = ReadDisplayKey("VSync", 0);
    if (g_displayValues.vsync < 0) g_displayValues.vsync = 0;
    if (g_displayValues.vsync > 1) g_displayValues.vsync = 1;
    g_displayValues.keepResolutionOnReset =
        ClampDisplayFlag(ReadDisplayKey("KeepResolutionOnReset", 1));
    g_displayValues.keepEngineSize =
        ClampDisplayFlag(ReadDisplayKey("KeepEngineSize", 1));
    g_displayValues.d3d10MaxMsaa = ReadDisplayKey("D3D10MaxMsaa", 1);
    if (g_displayValues.d3d10MaxMsaa != 0 &&
        g_displayValues.d3d10MaxMsaa != 1 &&
        g_displayValues.d3d10MaxMsaa != 2 &&
        g_displayValues.d3d10MaxMsaa != 4 &&
        g_displayValues.d3d10MaxMsaa != 8) {
        g_displayValues.d3d10MaxMsaa = 1;
    }
    g_displayWritten = g_displayValues;
}

DWORD g_displayLastFlush = 0;
bool g_displayFlushFailed = false;

/* Returns true when there is nothing left to write and all changed keys were
   written successfully. An invalid Width/Height pair is left for the user to
   finish editing: it and AutoResolution are held back, the rest is written. */
bool FlushDisplayValues(bool force = true) {
    if (memcmp(&g_displayValues, &g_displayWritten, sizeof(g_displayValues)) == 0) {
        return true;
    }
    const bool resolutionValid = DisplayResolutionValid(g_displayValues.width,
                                                        g_displayValues.height);
    const DWORD now = GetTickCount();
    if (!force && now - g_displayLastFlush < 120) {
        return false;
    }
    if (force && g_displayFlushFailed && now - g_displayLastFlush < 1000) {
        return false;
    }
    g_displayLastFlush = now;
    bool ok = true;
    if (g_displayValues.enabled != g_displayWritten.enabled)
        ok &= WriteDisplayKey("Enabled", g_displayValues.enabled);
    if (resolutionValid &&
        g_displayValues.autoResolution != g_displayWritten.autoResolution)
        ok &= WriteDisplayKey("AutoResolution", g_displayValues.autoResolution);
    if (resolutionValid && g_displayValues.width != g_displayWritten.width)
        ok &= WriteDisplayKey("Width", g_displayValues.width);
    if (resolutionValid && g_displayValues.height != g_displayWritten.height)
        ok &= WriteDisplayKey("Height", g_displayValues.height);
    if (g_displayValues.refreshHz != g_displayWritten.refreshHz)
        ok &= WriteDisplayKey("RefreshHz", g_displayValues.refreshHz);
    if (g_displayValues.fullscreen != g_displayWritten.fullscreen)
        ok &= WriteDisplayKey("Fullscreen", g_displayValues.fullscreen);
    if (g_displayValues.borderless != g_displayWritten.borderless)
        ok &= WriteDisplayKey("Borderless", g_displayValues.borderless);
    if (g_displayValues.borderlessFallback != g_displayWritten.borderlessFallback)
        ok &= WriteDisplayKey("BorderlessFallback",
                              g_displayValues.borderlessFallback);
    if (g_displayValues.vsync != g_displayWritten.vsync)
        ok &= WriteDisplayKey("VSync", g_displayValues.vsync);
    if (g_displayValues.keepResolutionOnReset !=
        g_displayWritten.keepResolutionOnReset)
        ok &= WriteDisplayKey("KeepResolutionOnReset",
                              g_displayValues.keepResolutionOnReset);
    if (g_displayValues.keepEngineSize != g_displayWritten.keepEngineSize)
        ok &= WriteDisplayKey("KeepEngineSize", g_displayValues.keepEngineSize);
    if (g_displayValues.d3d10MaxMsaa != g_displayWritten.d3d10MaxMsaa)
        ok &= WriteDisplayKey("D3D10MaxMsaa", g_displayValues.d3d10MaxMsaa);
    g_displayFlushFailed = !ok;
    if (ok) {
        const DisplayValues previous = g_displayWritten;
        g_displayWritten = g_displayValues;
        if (!resolutionValid) {
            g_displayWritten.autoResolution = previous.autoResolution;
            g_displayWritten.width = previous.width;
            g_displayWritten.height = previous.height;
        }
    }
    return ok && resolutionValid;
}

/* ---- visual values --------------------------------------------------------
   Written to visuals.ini; display.asi polls it four times a second and pushes
   the GT7 strength/saturation into constant c10 of the modified uber post. */
struct VisualValues {
    int tonemapEnabled;
    float tonemapStrength;
    float saturation;
    int msaa;
    int renderScale;
    int postAA;
    int bloomEnabled;
    float bloomThreshold;
    float bloomKnee;
    float bloomKaris;
    float bloomStrength;
    float mipBias;
    int modelLodBias;
    int shadowPCSS;
    float shadowPCSSScale;
    float shadowPCSSMinRadius;
    float shadowPCSSMaxRadius;
    float shadowPCSSSearchRadius;
    int gtao;
    float gtaoStrength;
    float gtaoRadius;
    float gtaoBias;
    int specularAAMode;     /* D3D10 Specular AA algorithm: 0 classic, 1 Toksvig */
    int skinWrapMode;       /* D3D10 material lighting preset: 0 Classic, 1 Enhanced */
    int reshadeLightingMode;  /* D3D10 material lighting preset: 0 Classic, 1 Enhanced */
};
VisualValues g_visualValues = { 1, 0.5f, 1.05f, 0, 100, 0, 1, 1.15f, 0.8f, 1.0f, 1.0f, 0.0f, 0, EE_PCSS_DEFAULT_ENABLED, (float)EE_PCSS_DEFAULT_SCALE, (float)EE_PCSS_DEFAULT_MIN_RADIUS, (float)EE_PCSS_DEFAULT_MAX_RADIUS, (float)EE_PCSS_DEFAULT_SEARCH_RADIUS, 0, 1.0f, 120.0f, 4.0f, 0, EE_MATERIAL_PRESET_CLASSIC, EE_MATERIAL_PRESET_CLASSIC };
VisualValues g_visualWritten = { 1, 0.5f, 1.05f, 0, 100, 0, 1, 1.15f, 0.8f, 1.0f, 1.0f, 0.0f, 0, EE_PCSS_DEFAULT_ENABLED, (float)EE_PCSS_DEFAULT_SCALE, (float)EE_PCSS_DEFAULT_MIN_RADIUS, (float)EE_PCSS_DEFAULT_MAX_RADIUS, (float)EE_PCSS_DEFAULT_SEARCH_RADIUS, 0, 1.0f, 120.0f, 4.0f, 0, EE_MATERIAL_PRESET_CLASSIC, EE_MATERIAL_PRESET_CLASSIC };

float ClampVisualFloat(float v, float fallback, float lo, float hi) {
    if (!_finite(v)) v = fallback;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

void LoadVisualValues() {
    if (g_visualsIniPath.empty()) {
        return;
    }
    char buffer[32];
    g_visualValues.tonemapEnabled = GetPrivateProfileIntA(
        "Visuals", "TonemapEnabled", 1, g_visualsIniPath.c_str());
    GetPrivateProfileStringA("Visuals", "TonemapStrength", "0.5", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.tonemapStrength = ClampVisualFloat((float)atof(buffer), 0.5f, 0.0f, 1.0f);
    GetPrivateProfileStringA("Visuals", "Saturation", "1.05", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.saturation = ClampVisualFloat((float)atof(buffer), 1.05f, 0.5f, 2.0f);
    g_visualValues.msaa = GetPrivateProfileIntA("Visuals", "MSAA", 0,
                                                g_visualsIniPath.c_str());
    if (g_visualValues.msaa != 0 && g_visualValues.msaa != 2 &&
        g_visualValues.msaa != 4 && g_visualValues.msaa != 8) {
        g_visualValues.msaa = 0;
    }
    g_visualValues.renderScale = GetPrivateProfileIntA(
        "Visuals", "Supersampling", 100, g_visualsIniPath.c_str());
    if (g_visualValues.renderScale < 100) g_visualValues.renderScale = 100;
    if (g_visualValues.renderScale > 400) g_visualValues.renderScale = 400;
    g_visualValues.postAA = GetPrivateProfileIntA(
        "Visuals", "PostAA", 0, g_visualsIniPath.c_str()) != 0 ? 1 : 0;
    g_visualValues.bloomEnabled = GetPrivateProfileIntA("Visuals", "Bloom", 1,
                                                        g_visualsIniPath.c_str());
    GetPrivateProfileStringA("Visuals", "BloomThreshold", "1.15", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.bloomThreshold = ClampVisualFloat((float)atof(buffer), 1.15f, 0.5f, 4.0f);
    GetPrivateProfileStringA("Visuals", "BloomKnee", "0.8", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.bloomKnee = ClampVisualFloat((float)atof(buffer), 0.8f, 0.05f, 3.0f);
    GetPrivateProfileStringA("Visuals", "BloomKaris", "1.0", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.bloomKaris = ClampVisualFloat((float)atof(buffer), 1.0f, 0.0f, 1.0f);
    GetPrivateProfileStringA("Visuals", "BloomStrength", "1.0", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.bloomStrength = ClampVisualFloat((float)atof(buffer), 1.0f, 0.0f, 2.0f);
    GetPrivateProfileStringA("Visuals", "MipBias", "0.0", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.mipBias = ClampVisualFloat((float)atof(buffer), 0.0f, -1.0f, 1.0f);
    if (g_visualValues.mipBias < -1.0f) {
        g_visualValues.mipBias = -1.0f;
    }
    if (g_visualValues.mipBias > 1.0f) {
        g_visualValues.mipBias = 1.0f;
    }
    g_visualValues.modelLodBias = GetPrivateProfileIntA(
        "Visuals", "ModelLodBias", 0, g_visualsIniPath.c_str());
    if (g_visualValues.modelLodBias < -3) {
        g_visualValues.modelLodBias = -3;
    }
    if (g_visualValues.modelLodBias > 3) {
        g_visualValues.modelLodBias = 3;
    }
    const EEPcssSettings pcss = EEReadPcssSettings(g_visualsIniPath.c_str());
    g_visualValues.shadowPCSS = pcss.enabled;
    g_visualValues.shadowPCSSScale = pcss.scale;
    g_visualValues.shadowPCSSMinRadius = pcss.minRadius;
    g_visualValues.shadowPCSSMaxRadius = pcss.maxRadius;
    g_visualValues.shadowPCSSSearchRadius = pcss.searchRadius;
    g_visualValues.gtao = GetPrivateProfileIntA(
        "Visuals", "GTAO", 0, g_visualsIniPath.c_str()) != 0 ? 1 : 0;
    GetPrivateProfileStringA("Visuals", "GTAOStrength", "1.0", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.gtaoStrength = ClampVisualFloat((float)atof(buffer), 1.0f, 0.0f, 2.0f);
    if (g_visualValues.gtaoStrength < 0.0f) g_visualValues.gtaoStrength = 0.0f;
    if (g_visualValues.gtaoStrength > 2.0f) g_visualValues.gtaoStrength = 2.0f;
    GetPrivateProfileStringA("Visuals", "GTAORadius", "120", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.gtaoRadius = ClampVisualFloat((float)atof(buffer), 120.0f, 5.0f, 400.0f);
    if (g_visualValues.gtaoRadius < 5.0f) g_visualValues.gtaoRadius = 5.0f;
    if (g_visualValues.gtaoRadius > 400.0f) g_visualValues.gtaoRadius = 400.0f;
    GetPrivateProfileStringA("Visuals", "GTAOBias", "4.0", buffer,
                             sizeof(buffer), g_visualsIniPath.c_str());
    g_visualValues.gtaoBias = ClampVisualFloat((float)atof(buffer), 4.0f, 0.0f, 50.0f);
    if (g_visualValues.gtaoBias < 0.0f) g_visualValues.gtaoBias = 0.0f;
    if (g_visualValues.gtaoBias > 50.0f) g_visualValues.gtaoBias = 50.0f;
    g_visualValues.specularAAMode =
        GetPrivateProfileIntA("Visuals", "SpecularAAMode", 0,
                              g_visualsIniPath.c_str()) != 0 ? 1 : 0;
    g_visualValues.skinWrapMode =
        GetPrivateProfileIntA("Visuals", "SkinWrapMode",
                              EE_MATERIAL_PRESET_CLASSIC,
                              g_visualsIniPath.c_str()) != 0
            ? EE_MATERIAL_PRESET_ENHANCED : EE_MATERIAL_PRESET_CLASSIC;
    g_visualValues.reshadeLightingMode =
        GetPrivateProfileIntA("Visuals", "ReshadeLightingMode",
                              EE_MATERIAL_PRESET_CLASSIC,
                              g_visualsIniPath.c_str()) != 0
            ? EE_MATERIAL_PRESET_ENHANCED : EE_MATERIAL_PRESET_CLASSIC;
    g_visualWritten = g_visualValues;
}

bool WriteVisualFloat(const char* key, float value) {
    return WriteIniFloat("Visuals", key, value, g_visualsIniPath,
                         "visuals.ini");
}

bool WriteVisualInt(const char* key, int value) {
    return WriteIniInt("Visuals", key, value, g_visualsIniPath,
                       "visuals.ini");
}

bool g_visualFlushFailed = false;

bool FlushVisualValues(bool force) {
    if (memcmp(&g_visualValues, &g_visualWritten,
               sizeof(g_visualValues)) == 0) {
        return true;
    }
    static DWORD last = 0;
    const DWORD now = GetTickCount();
    if (!force && now - last < 120) {
        return false;
    }
    if (force && g_visualFlushFailed && now - last < 1000) {
        return false;
    }
    last = now;
    bool ok = true;
    if (g_visualValues.tonemapEnabled != g_visualWritten.tonemapEnabled) {
        ok &= WriteVisualInt("TonemapEnabled", g_visualValues.tonemapEnabled);
    }
    if (g_visualValues.tonemapStrength != g_visualWritten.tonemapStrength) {
        ok &= WriteVisualFloat("TonemapStrength", g_visualValues.tonemapStrength);
    }
    if (g_visualValues.saturation != g_visualWritten.saturation) {
        ok &= WriteVisualFloat("Saturation", g_visualValues.saturation);
    }
    if (g_visualValues.msaa != g_visualWritten.msaa) {
        ok &= WriteVisualInt("MSAA", g_visualValues.msaa);
    }
    if (g_visualValues.renderScale != g_visualWritten.renderScale) {
        ok &= WriteVisualInt("Supersampling", g_visualValues.renderScale);
    }
    if (g_visualValues.postAA != g_visualWritten.postAA) {
        ok &= WriteVisualInt("PostAA", g_visualValues.postAA);
    }
    if (g_visualValues.bloomEnabled != g_visualWritten.bloomEnabled) {
        ok &= WriteVisualInt("Bloom", g_visualValues.bloomEnabled);
    }
    if (g_visualValues.bloomThreshold != g_visualWritten.bloomThreshold) {
        ok &= WriteVisualFloat("BloomThreshold", g_visualValues.bloomThreshold);
    }
    if (g_visualValues.bloomKnee != g_visualWritten.bloomKnee) {
        ok &= WriteVisualFloat("BloomKnee", g_visualValues.bloomKnee);
    }
    if (g_visualValues.bloomKaris != g_visualWritten.bloomKaris) {
        ok &= WriteVisualFloat("BloomKaris", g_visualValues.bloomKaris);
    }
    if (g_visualValues.bloomStrength != g_visualWritten.bloomStrength) {
        ok &= WriteVisualFloat("BloomStrength", g_visualValues.bloomStrength);
    }
    if (g_visualValues.mipBias != g_visualWritten.mipBias) {
        ok &= WriteVisualFloat("MipBias", g_visualValues.mipBias);
    }
    if (g_visualValues.modelLodBias != g_visualWritten.modelLodBias) {
        ok &= WriteVisualInt("ModelLodBias", g_visualValues.modelLodBias);
    }
    if (g_visualValues.shadowPCSS != g_visualWritten.shadowPCSS) {
        ok &= WriteVisualInt("ShadowPCSS", g_visualValues.shadowPCSS);
    }
    if (g_visualValues.shadowPCSSScale != g_visualWritten.shadowPCSSScale) {
        ok &= WriteVisualFloat("ShadowPCSSScale", g_visualValues.shadowPCSSScale);
    }
    if (g_visualValues.shadowPCSSMinRadius !=
        g_visualWritten.shadowPCSSMinRadius) {
        ok &= WriteVisualFloat("ShadowPCSSMinRadius",
                               g_visualValues.shadowPCSSMinRadius);
    }
    if (g_visualValues.shadowPCSSMaxRadius !=
        g_visualWritten.shadowPCSSMaxRadius) {
        ok &= WriteVisualFloat("ShadowPCSSMaxRadius",
                               g_visualValues.shadowPCSSMaxRadius);
    }
    if (g_visualValues.shadowPCSSSearchRadius !=
        g_visualWritten.shadowPCSSSearchRadius) {
        ok &= WriteVisualFloat("ShadowPCSSSearchRadius",
                               g_visualValues.shadowPCSSSearchRadius);
    }
    if (g_visualValues.gtao != g_visualWritten.gtao) {
        ok &= WriteVisualInt("GTAO", g_visualValues.gtao);
    }
    if (g_visualValues.gtaoStrength != g_visualWritten.gtaoStrength) {
        ok &= WriteVisualFloat("GTAOStrength", g_visualValues.gtaoStrength);
    }
    if (g_visualValues.gtaoRadius != g_visualWritten.gtaoRadius) {
        ok &= WriteVisualFloat("GTAORadius", g_visualValues.gtaoRadius);
    }
    if (g_visualValues.gtaoBias != g_visualWritten.gtaoBias) {
        ok &= WriteVisualFloat("GTAOBias", g_visualValues.gtaoBias);
    }
    if (g_visualValues.specularAAMode != g_visualWritten.specularAAMode) {
        ok &= WriteVisualInt("SpecularAAMode", g_visualValues.specularAAMode);
    }
    if (g_visualValues.skinWrapMode != g_visualWritten.skinWrapMode) {
        ok &= WriteVisualInt("SkinWrapMode", g_visualValues.skinWrapMode);
    }
    if (g_visualValues.reshadeLightingMode !=
        g_visualWritten.reshadeLightingMode) {
        ok &= WriteVisualInt("ReshadeLightingMode",
                             g_visualValues.reshadeLightingMode);
    }
    g_visualFlushFailed = !ok;
    if (ok) {
        g_visualWritten = g_visualValues;
    }
    return ok;
}

/* ---- frame cap values -----------------------------------------------------
   `framecap.asi` polls framecap.ini once a second, so these edits are live
   without touching the device or the engine. */
int ReadFramecapKey(const char* section, const char* key, int fallback) {
    return GetPrivateProfileIntA(section, key, fallback,
                                 g_framecapIniPath.c_str());
}

bool WriteFramecapKey(const char* section, const char* key, int value) {
    return WriteIniInt(section, key, value, g_framecapIniPath, "framecap.ini");
}

void LoadFrameValues() {
    g_frameLock = ReadFramecapKey("Cap", "LockFps", 0) != 0 ? 1 : 0;
    g_frameMaxFps = ReadFramecapKey("Cap", "MaxFps", 60);
    if (g_frameMaxFps < 20) {
        g_frameMaxFps = 20;
    }
    if (g_frameMaxFps > 300) {
        g_frameMaxFps = 300;
    }
    g_frameMaxFpsWritten = g_frameMaxFps;
}

bool g_frameFlushFailed = false;

bool FlushFrameValues(bool force) {
    if (g_frameMaxFps == g_frameMaxFpsWritten) {
        return true;
    }
    static DWORD last = 0;
    const DWORD now = GetTickCount();
    if (!force && now - last < 120) {
        return false;
    }
    if (force && g_frameFlushFailed && now - last < 1000) {
        return false;
    }
    last = now;
    const bool ok = WriteFramecapKey("Cap", "MaxFps", g_frameMaxFps);
    g_frameFlushFailed = !ok;
    if (ok) {
        g_frameMaxFpsWritten = g_frameMaxFps;
    }
    return ok;
}

/* ---- panel state ---------------------------------------------------------- */
bool g_open = false;
/* Every open/close path must go through ApplyPanelOpen so the shared input
   hub's capture block is released (B/Start/Esc, the title-bar X and the Close
   button used to assign g_open directly and left the game without input). */
void ApplyPanelOpen(bool open);
bool g_imguiReady = false;
bool g_padToggleHeld = false;
bool g_focusContentFirst = false;
bool g_focusShowCursor = false;
bool g_hadActiveOrPopup = false;
bool g_keyWasDown = false;
WNDPROC g_originalProc = NULL;
IDirect3DDevice9* g_device = NULL;
HWND g_window = NULL;

/* Which renderer the panel is drawing through. A D3D9 run only ever installs
   the Direct3D 9 hooks; the D3D10 path installs the D3D10/DXGI hooks instead
   and renders from display.asi's D3D10 Present detour. */
enum PanelBackend {
    kPanelBackendNone = 0,
    kPanelBackendDx9 = 1,
    kPanelBackendDx10 = 2
};
int g_backend = kPanelBackendNone;
ID3D10Device* g_device10 = NULL;
ID3D10Device* g_lastDevice10 = NULL;
IDXGISwapChain* g_swapChain10 = NULL;
HWND g_d3d10PanelWindow = NULL;
bool g_dx10InitTried = false;
ImGuiStyle g_baseStyle;

/* The game warps/clips the system cursor for gameplay. While the panel is
   open it must not fight the player for the pointer, so these two Win32 calls
   are neutralised until the panel closes. */
typedef BOOL (WINAPI* SetCursorPosFn)(int, int);
typedef BOOL (WINAPI* ClipCursorFn)(const RECT*);
SetCursorPosFn g_realSetCursorPos = NULL;
ClipCursorFn g_realClipCursor = NULL;

BOOL WINAPI SetCursorPosDetour(int x, int y) {
    if (g_open) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            Log(EE_LEVEL_INFO, "hudgui: game cursor warp blocked while the "
                "panel is open");
        }
        return TRUE;
    }
    return g_realSetCursorPos ? g_realSetCursorPos(x, y) : FALSE;
}

BOOL WINAPI ClipCursorDetour(const RECT* rect) {
    if (g_open) {
        return g_realClipCursor ? g_realClipCursor(NULL) : FALSE;
    }
    return g_realClipCursor ? g_realClipCursor(rect) : FALSE;
}

/* The shared input hub (input.asi, Phase 3) owns the XInputGetState and
   DirectInput detours. While the panel is open it feeds the game a neutral
   controller and empty DirectInput state; ImGui polls its own xinput1_4
   handle and still sees the real pad. The hub also hides the L3+R3 panel chord
   from the game and synthesises L3+R3 for the LB+RB debug-camera chord.
   Resolved lazily because plugin load order puts hudgui
   before input.asi. */
typedef DWORD (WINAPI* XInputGetStateFn)(DWORD, XINPUT_STATE*);
XInputGetStateFn g_fallbackXInputGetState = NULL;
DWORD g_inputHubLastLookup = 0;
bool g_inputHubLookedUp = false;
bool g_inputHubWarned = false;

void ResolveInputHub() {
    if (g_inputSetBlock && g_inputGetRawState && g_inputGetUiState &&
        g_inputGetMenuCursorTexture && g_inputGetGameViewportFullscreen &&
        g_inputReloadSettings && g_inputInjectDebugCam && g_inputTakePhotoChord &&
        g_inputPhotoSetActive && g_inputPhotoConfigure && g_inputPhotoGetState) {
        return;
    }
    const DWORD now = GetTickCount();
    if (g_inputHubLookedUp && now - g_inputHubLastLookup < 1000) {
        return;
    }
    g_inputHubLastLookup = now;
    g_inputHubLookedUp = true;
    HMODULE hub = GetModuleHandleA("input.asi");
    if (!hub) {
        return;
    }
    if (!g_inputSetBlock) {
        g_inputSetBlock =
            (EEInputSetBlockFn)GetProcAddress(hub, "EEInputSetBlock");
    }
    if (!g_inputGetRawState) {
        g_inputGetRawState =
            (EEInputGetRawStateFn)GetProcAddress(hub, "EEInputGetRawState");
    }
    if (!g_inputGetUiState) {
        g_inputGetUiState =
            (EEInputGetUiStateFn)GetProcAddress(hub, "EEInputGetUiState");
    }
    if (!g_inputGetMenuCursorTexture) {
        g_inputGetMenuCursorTexture = (EEInputGetMenuCursorTextureFn)GetProcAddress(
            hub, "EEInputGetMenuCursorTexture");
    }
    if (!g_inputGetGameViewportFullscreen) {
        g_inputGetGameViewportFullscreen =
            (EEInputGetGameViewportFullscreenFn)GetProcAddress(
                hub, "EEInputGetGameViewportFullscreen");
    }
    if (!g_inputReloadSettings) {
        g_inputReloadSettings =
            (EEInputReloadSettingsFn)GetProcAddress(hub, "EEInputReloadSettings");
    }
    if (!g_inputInjectDebugCam) {
        g_inputInjectDebugCam = (EEInputInjectDebugCamToggleFn)GetProcAddress(
            hub, "EEInputInjectDebugCamToggle");
    }
    if (!g_inputTakePhotoChord) {
        g_inputTakePhotoChord = (EEInputTakePhotoChordFn)GetProcAddress(
            hub, "EEInputTakePhotoChord");
    }
    if (!g_inputTakePhotoWheel) {
        g_inputTakePhotoWheel = (EEInputTakePhotoWheelFn)GetProcAddress(
            hub, "EEInputTakePhotoWheel");
    }
    if (!g_inputPhotoPadFov) {
        g_inputPhotoPadFov = (EEInputTakePhotoPadFovFn)GetProcAddress(
            hub, "EEInputTakePhotoPadFov");
    }
    if (!g_inputPhotoPadPreset) {
        g_inputPhotoPadPreset = (EEInputTakePhotoPadPresetFn)GetProcAddress(
            hub, "EEInputTakePhotoPadPreset");
    }
    if (!g_inputPhotoPadRoll) {
        g_inputPhotoPadRoll = (EEInputTakePhotoPadRollFn)GetProcAddress(
            hub, "EEInputTakePhotoPadRoll");
    }
    if (!g_inputPhotoPadFlags) {
        g_inputPhotoPadFlags = (EEInputTakePhotoPadFlagsFn)GetProcAddress(
            hub, "EEInputTakePhotoPadFlags");
    }
    if (!g_inputPhotoGameplayFov) {
        g_inputPhotoGameplayFov = (EEInputPhotoGameplayFovFn)GetProcAddress(
            hub, "EEInputPhotoGetGameplayFov");
    }
    if (!g_inputPhotoSetActive) {
        g_inputPhotoSetActive = (EEInputPhotoSetActiveFn)GetProcAddress(
            hub, "EEInputPhotoSetActive");
    }
    if (!g_inputPhotoConfigure) {
        g_inputPhotoConfigure = (EEInputPhotoConfigureFn)GetProcAddress(
            hub, "EEInputPhotoConfigure");
    }
    if (!g_inputPhotoSetRoll) {
        g_inputPhotoSetRoll = (EEInputPhotoSetRollFn)GetProcAddress(
            hub, "EEInputPhotoSetRoll");
    }
    if (!g_inputPhotoGetState) {
        g_inputPhotoGetState = (EEInputPhotoGetStateFn)GetProcAddress(
            hub, "EEInputPhotoGetState");
    }
    if (!g_inputPhotoRequestStep) {
        g_inputPhotoRequestStep = (EEInputPhotoRequestStepFn)GetProcAddress(
            hub, "EEInputPhotoRequestStep");
    }
    if (!g_inputPhotoStepCount) {
        g_inputPhotoStepCount = (EEInputPhotoGetStepCountFn)GetProcAddress(
            hub, "EEInputPhotoGetStepCount");
    }
    if (!g_inputPhotoStepDelta) {
        g_inputPhotoStepDelta = (EEInputPhotoGetStepDeltaFn)GetProcAddress(
            hub, "EEInputPhotoGetStepDelta");
    }
    if (!g_inputBeginCapture) {
        g_inputBeginCapture =
            (EEInputBeginCaptureFn)GetProcAddress(hub, "EEInputBeginCapture");
    }
    if (!g_inputCancelCapture) {
        g_inputCancelCapture = (EEInputCancelCaptureFn)GetProcAddress(
            hub, "EEInputCancelCapture");
    }
    if (!g_inputCaptureActive) {
        g_inputCaptureActive = (EEInputCaptureActiveFn)GetProcAddress(
            hub, "EEInputCaptureActive");
    }
    if (!g_inputTakeCapturedInput) {
        g_inputTakeCapturedInput = (EEInputTakeCapturedInputFn)GetProcAddress(
            hub, "EEInputTakeCapturedInput");
    }
    if (!g_inputGetKbmOriginalKeys) {
        g_inputGetKbmOriginalKeys = (EEInputGetKbmOriginalKeysFn)GetProcAddress(
            hub, "EEInputGetKbmOriginalKeys");
    }
    if (!g_inputWalkModeActive) {
        g_inputWalkModeActive =
            (EEInputWalkModeActiveFn)GetProcAddress(hub, "EEInputWalkModeActive");
    }
    if (g_inputSetBlock && g_inputGetRawState && !g_inputHubWarned) {
        g_inputHubWarned = true;
        Log(EE_LEVEL_INFO, "hudgui: using the shared input hub (input.asi)");
    }
}

int PhotoGameplayFov() {
    ResolveInputHub();
    if (g_inputPhotoGameplayFov) {
        const float live = g_inputPhotoGameplayFov();
        if (live > 20.0f && live < 150.0f) {
            return (int)(live + 0.5f);
        }
    }
    return 65;
}

void CancelBindingCapture();
void SetPanelInputBlock(bool blocked) {
    ResolveInputHub();
    if (!blocked) {
        CancelBindingCapture();
    }
    if (g_inputSetBlock) {
        g_inputSetBlock(EE_INPUT_BLOCK_PANEL, blocked ? 1 : 0);
    } else if (blocked) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            Log(EE_LEVEL_WARN, "hudgui: input.asi is not loaded - the game may "
                "keep receiving input while the panel is open");
        }
    }
}

DWORD PollRawPad(DWORD index, XINPUT_STATE* state) {
    ResolveInputHub();
    if (g_inputGetRawState && state) {
        return g_inputGetRawState(index, state);
    }
    /* Fallback only: read the real pad through xinput1_4 (ImGui's own DLL). */
    if (!g_fallbackXInputGetState) {
        HMODULE xinput = GetModuleHandleA("xinput1_4.dll");
        if (!xinput) {
            xinput = LoadLibraryA("xinput1_4.dll");
        }
        if (xinput) {
            g_fallbackXInputGetState =
                (XInputGetStateFn)GetProcAddress(xinput, "XInputGetState");
        }
    }
    return g_fallbackXInputGetState
               ? g_fallbackXInputGetState(index, state)
               : ERROR_DEVICE_NOT_CONNECTED;
}

/* ImGui 1.92+ scales text with `style.FontScaleMain`; the font itself is added
   once at its default size. Re-adding it at a different size later trips an
   assertion inside AddFontDefault, because its font-selection heuristic depends
   on the size passed - which is exactly the crash the first version produced. */
/* ---- theme --------------------------------------------------------------- */
ImU32 Col(float r, float g, float b, float a = 1.0f) {
    return IM_COL32((int)(r * 255.0f + 0.5f), (int)(g * 255.0f + 0.5f),
                    (int)(b * 255.0f + 0.5f), (int)(a * 255.0f + 0.5f));
}

const ImVec4 kTextColor = ImVec4(0.88f, 0.92f, 0.97f, 1.0f);
const ImVec4 kDimTextColor = ImVec4(0.52f, 0.63f, 0.78f, 1.0f);
const ImVec4 kAccentColor = ImVec4(0.14f, 0.42f, 0.76f, 1.0f);
const ImVec4 kAccentBright = ImVec4(0.22f, 0.56f, 0.93f, 1.0f);
const ImVec4 kAccentHover = ImVec4(0.28f, 0.63f, 0.98f, 1.0f);
const ImVec4 kAccentPressed = ImVec4(0.10f, 0.32f, 0.58f, 1.0f);
const ImVec4 kSelectedColor = ImVec4(0.11f, 0.36f, 0.66f, 0.95f);
const ImVec4 kHoverColor = ImVec4(0.08f, 0.24f, 0.44f, 0.85f);
const ImVec4 kBorderColor = ImVec4(0.17f, 0.35f, 0.60f, 0.95f);
const ImVec4 kTrackColor = ImVec4(0.07f, 0.22f, 0.40f, 0.95f);
const ImVec4 kTrackHover = ImVec4(0.09f, 0.27f, 0.48f, 0.98f);
const ImVec4 kTrackActive = ImVec4(0.08f, 0.24f, 0.44f, 1.0f);

void ApplyBaseTheme() {
    ImGuiStyle& st = ImGui::GetStyle();
    ImGui::StyleColorsDark();
    st.WindowPadding = ImVec2(6.0f, 4.0f);
    st.FramePadding = ImVec2(6.0f, 3.0f);
    st.ItemSpacing = ImVec2(8.0f, 6.0f);
    st.ItemInnerSpacing = ImVec2(6.0f, 4.0f);
    st.WindowRounding = 0.0f;
    st.ChildRounding = 0.0f;
    st.FrameRounding = 0.0f;
    st.PopupRounding = 0.0f;
    st.ScrollbarRounding = 0.0f;
    st.GrabRounding = 0.0f;
    st.WindowBorderSize = 1.0f;
    st.ChildBorderSize = 1.0f;
    st.FrameBorderSize = 0.0f;
    st.PopupBorderSize = 1.0f;
    st.ScrollbarSize = 7.0f;
    st.GrabMinSize = 12.0f;
    st.FontSizeBase = 15.0f;
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = kTextColor;
    c[ImGuiCol_TextDisabled] = kDimTextColor;
    c[ImGuiCol_WindowBg] = ImVec4(0.035f, 0.055f, 0.094f, 0.88f);
    c[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_PopupBg] = ImVec4(0.040f, 0.065f, 0.110f, 0.98f);
    c[ImGuiCol_Border] = kBorderColor;
    c[ImGuiCol_FrameBg] = kTrackColor;
    c[ImGuiCol_FrameBgHovered] = kTrackHover;
    c[ImGuiCol_FrameBgActive] = kTrackActive;
    c[ImGuiCol_SliderGrab] = kAccentBright;
    c[ImGuiCol_SliderGrabActive] = kAccentHover;
    c[ImGuiCol_CheckMark] = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    c[ImGuiCol_Button] = kAccentColor;
    c[ImGuiCol_ButtonHovered] = kAccentBright;
    c[ImGuiCol_ButtonActive] = kAccentPressed;
    c[ImGuiCol_Header] = kSelectedColor;
    c[ImGuiCol_HeaderHovered] = kHoverColor;
    c[ImGuiCol_HeaderActive] = kSelectedColor;
    c[ImGuiCol_Separator] = kBorderColor;
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.12f, 0.30f, 0.52f, 0.8f);
    c[ImGuiCol_ScrollbarGrabHovered] = kAccentColor;
    c[ImGuiCol_ScrollbarGrabActive] = kAccentBright;
    c[ImGuiCol_ResizeGrip] = kAccentColor;
    c[ImGuiCol_ResizeGripHovered] = kAccentBright;
    c[ImGuiCol_ResizeGripActive] = kAccentHover;
    c[ImGuiCol_NavCursor] = ImVec4(0.92f, 0.96f, 1.0f, 1.0f);
}

void ApplyUiScale(float scale) {
    ImGui::GetStyle() = g_baseStyle;
    ImGui::GetStyle().ScaleAllSizes(scale);
    ImGui::GetStyle().FontScaleMain = scale;
}

void RecomputeUiScale() {
    float scale = g_autoScale * ((float)g_settings.uiScale / 100.0f);
    if (scale < 0.35f) {
        scale = 0.35f;
    }
    if (scale > 4.0f) {
        scale = 4.0f;
    }
    if (fabsf(scale - g_uiScale) > 0.001f) {
        g_uiScale = scale;
        ApplyUiScale(g_uiScale);
    }
}

void SetCursorVisible(bool visible) {
    if (visible) {
        while (ShowCursor(TRUE) < 0) { }
    } else {
        ShowCursor(FALSE);
    }
}

/* ---- performance stats box ------------------------------------------------ */
double g_fps = 0.0;
double g_frameMs = 0.0;
double g_statAccum = 0.0;
int g_statFrames = 0;
/* Incremented once per presented frame in UpdateFrameStats. hudscale.asi
   reads it through EEHudGuiFrameCounter to batch subtitle lines drawn inside
   the same frame (a wrapped caption is several draw calls in one frame). */
LONG g_presentFrameCounter = 0;
int g_statClockReady = 0;
LARGE_INTEGER g_statFreq;
LARGE_INTEGER g_statLast;
DWORD g_lastSysQuery = 0;
unsigned g_vaUsedMiB = 0;
unsigned g_vaTotalMiB = 0;
unsigned g_freeBlockMiB = 0;
unsigned g_vramFreeMiB = 0;
bool g_vramValid = false;

void UpdateFrameStats() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!g_statClockReady) {
        QueryPerformanceFrequency(&g_statFreq);
        g_statLast = now;
        g_statClockReady = 1;
        return;
    }
    const double dt = (double)(now.QuadPart - g_statLast.QuadPart) /
                      (double)g_statFreq.QuadPart;
    g_statLast = now;
    if (dt <= 0.0) {
        return;
    }
    g_statAccum += dt;
    g_statFrames++;
    if (g_statAccum >= 0.5) {
        g_fps = (double)g_statFrames / g_statAccum;
        g_frameMs = 1000.0 * g_statAccum / (double)g_statFrames;
        g_statAccum = 0.0;
        g_statFrames = 0;
    }
}

void UpdateSystemStats(IDirect3DDevice9* device) {
    const DWORD now = GetTickCount();
    if (g_lastSysQuery != 0 && now - g_lastSysQuery < 1000) {
        return;
    }
    g_lastSysQuery = now;
    g_vramValid = false;
    if (device) {
        const UINT avail = device->GetAvailableTextureMem();
        g_vramFreeMiB = avail / (1024u * 1024u);
        g_vramValid = true;
    }
    unsigned totalMiB = 0;
    MEMORYSTATUSEX ms;
    ZeroMemory(&ms, sizeof(ms));
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        totalMiB = (unsigned)(ms.ullTotalVirtual / (1024ull * 1024ull));
    }
    unsigned long long freeBytes = 0;
    unsigned long long largest = 0;
    uintptr_t addr = 0x10000u;
    while (addr < 0xFFF00000u) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi)) == 0) {
            break;
        }
        if (mbi.State == MEM_FREE) {
            freeBytes += (unsigned long long)mbi.RegionSize;
            if ((unsigned long long)mbi.RegionSize > largest) {
                largest = (unsigned long long)mbi.RegionSize;
            }
        }
        const uintptr_t next =
            (uintptr_t)mbi.BaseAddress + (uintptr_t)mbi.RegionSize;
        if (next <= addr) {
            break;
        }
        addr = next;
    }
    unsigned freeMiB = (unsigned)(freeBytes / (1024ull * 1024ull));
    if (totalMiB == 0 || freeMiB > totalMiB) {
        totalMiB = freeMiB;
    }
    g_vaTotalMiB = totalMiB;
    g_vaUsedMiB = (totalMiB > freeMiB) ? (totalMiB - freeMiB) : 0;
    g_freeBlockMiB = (unsigned)(largest / (1024ull * 1024ull));
}

void DrawStatsBox() {
    const float s = g_uiScale;
    ImGuiIO& io = ImGui::GetIO();
    const unsigned pct = g_vaTotalMiB > 0
                             ? (g_vaUsedMiB * 100u) / g_vaTotalMiB
                             : 0u;
    char line2[96];
    _snprintf_s(line2, sizeof(line2), _TRUNCATE, "%u / %u MiB (%u%%)",
                g_vaUsedMiB, g_vaTotalMiB, pct);
    char line3[160];
    if (g_vramValid) {
        TrFormat(line3, (int)sizeof(line3),
                 "Free Block: %u MiB  |  VRAM: %u MiB free",
                 g_freeBlockMiB, g_vramFreeMiB);
    } else {
        /* D3D10 panel has no IDirect3DDevice9 texture-memory query; do not
           show a misleading "0 MiB free" (F-325). */
        TrFormat(line3, (int)sizeof(line3), "Free Block: %u MiB",
                 g_freeBlockMiB);
    }
    const float padX = 13.0f * s;
    const float padY = 9.0f * s;
    ImGui::PushFont(NULL, 14.0f);
    const float lineH = ImGui::GetTextLineHeight();
    const float spacing = 4.0f * s;
    float width = ImGui::CalcTextSize(line3).x;
    const float w2 = ImGui::CalcTextSize(line2).x +
                     ImGui::CalcTextSize(Tr("32-bit VA:")).x +
                     ImGui::CalcTextSize(" (4GB LAA)").x + 4.0f * s;
    const float w1 = ImGui::CalcTextSize("000.0 FPS (00.00 ms)").x;
    if (w2 > width) {
        width = w2;
    }
    if (w1 > width) {
        width = w1;
    }
    width += padX * 2.0f + 4.0f * s;
    const float height = padY * 2.0f + lineH * 3.0f + spacing * 2.0f;
    ImVec2 pos(io.DisplaySize.x - width - 16.0f * s, 14.0f * s);
    if (pos.x < 0.0f) {
        pos.x = 0.0f;
    }
    if (pos.y < 0.0f) {
        pos.y = 0.0f;
    }
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f * s);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f * s);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f * s, spacing));
    ImGui::PushStyleColor(ImGuiCol_WindowBg,
                          ImVec4(0.035f, 0.055f, 0.094f, 0.80f));
    ImGui::PushStyleColor(ImGuiCol_Border, kBorderColor);
    ImGui::Begin("##statsbox", NULL,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::TextColored(ImVec4(0.68f, 0.87f, 1.0f, 1.0f),
                       "%.1f FPS (%.2f ms)", g_fps, g_frameMs);
    ImGui::TextColored(ImVec4(0.45f, 0.86f, 0.62f, 1.0f), "%s", Tr("32-bit VA:"));
    ImGui::SameLine(0.0f, 4.0f * s);
    ImGui::TextUnformatted(line2);
    ImGui::SameLine(0.0f, 6.0f * s);
    ImGui::TextDisabled("(%s)", g_vaTotalMiB > 2048 ? "4GB LAA" : "2GB");
    ImGui::TextColored(ImVec4(0.58f, 0.80f, 1.0f, 1.0f), "%s", line3);
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(4);
    ImGui::PopFont();
}

/* ---- custom controls ----------------------------------------------------- */
struct RowMetrics {
    ImVec2 pos;
    float labelWidth;
    float controlWidth;
    float liveX;
    float gap;
    float scale;
    float labelHeight;
};

RowMetrics BeginRow(const char* label) {
    RowMetrics m;
    const float s = g_uiScale;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float gap = 8.0f * s;
    const float liveW = 44.0f * s;
    const float labelW = floorf(avail * 0.42f);
    m.pos = ImGui::GetCursorScreenPos();
    m.labelWidth = labelW;
    m.controlWidth = avail - labelW - liveW - gap * 2.0f;
    if (m.controlWidth < 70.0f * s) {
        m.controlWidth = 70.0f * s;
    }
    m.liveX = m.pos.x + labelW + m.controlWidth + gap * 1.5f;
    m.gap = gap;
    m.scale = s;
    m.labelHeight = 0.0f;
    const float labelLocalX = ImGui::GetCursorPosX();
    ImGui::PushStyleColor(ImGuiCol_Text, kTextColor);
    ImGui::PushTextWrapPos(labelLocalX + labelW - gap);
    ImGui::TextUnformatted(label);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    m.labelHeight = ImGui::GetItemRectSize().y;
    if (m.labelHeight < ImGui::GetTextLineHeight()) {
        m.labelHeight = ImGui::GetTextLineHeight();
    }
    ImGui::SetCursorScreenPos(ImVec2(m.pos.x + labelW, m.pos.y));
    return m;
}

void EndRow(const RowMetrics& m, float controlHeight, const char* live) {
    const float s = m.scale;
    const float rowH =
        m.labelHeight > controlHeight ? m.labelHeight : controlHeight;
    if (live && live[0]) {
        const float lineH = ImGui::GetTextLineHeight();
        const bool isLive = strcmp(live, "live") == 0;
        const ImU32 col = isLive ? Col(0.45f, 0.86f, 0.62f, 1.0f)
                                 : Col(0.62f, 0.74f, 0.90f, 1.0f);
        ImGui::GetWindowDrawList()->AddText(
            ImVec2(m.liveX, m.pos.y + (rowH - lineH) * 0.5f), col, live);
    }
    ImGui::SetCursorScreenPos(ImVec2(m.pos.x, m.pos.y + rowH + 7.0f * s));
}

bool BlueButton(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f)) {
    const bool clicked = ImGui::Button(label, size);
    return clicked;
}

bool RowCheckbox(const char* label, bool* value, const char* live = "live") {
    RowMetrics m = BeginRow(label);
    const float box = 17.0f * m.scale;
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float lineH = ImGui::GetTextLineHeight();
    if (lineH > box) {
        p.y += (lineH - box) * 0.5f;
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::PushID(label);
    const bool clicked = ImGui::InvisibleButton(
        "##cb", ImVec2(box, box), ImGuiButtonFlags_EnableNav);
    ImGui::PopID();
    const bool hovered = ImGui::IsItemHovered();
    const bool focused = ImGui::IsItemFocused();
    if (clicked) {
        *value = !*value;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a = p;
    const ImVec2 b(p.x + box, p.y + box);
    const ImU32 fill = *value
                           ? Col(0.22f, 0.57f, 0.94f, 1.0f)
                           : ((hovered || focused) ? Col(0.10f, 0.27f, 0.48f, 1.0f)
                                                   : Col(0.07f, 0.19f, 0.35f, 1.0f));
    dl->AddRectFilled(a, b, fill);
    dl->AddRect(a, b,
                *value ? Col(0.34f, 0.68f, 1.0f, 1.0f)
                       : Col(0.16f, 0.36f, 0.62f, 1.0f),
                0.0f, 0, 1.0f * m.scale);
    if (focused) {
        const float pad = 2.0f * m.scale;
        const float thickness = 1.5f * m.scale > 2.0f ? 1.5f * m.scale : 2.0f;
        dl->AddRect(ImVec2(a.x - pad, a.y - pad),
                    ImVec2(b.x + pad, b.y + pad),
                    Col(0.92f, 0.96f, 1.0f, 1.0f), 0.0f, 0, thickness);
    }
    if (*value) {
        const ImU32 tick = Col(0.96f, 0.98f, 1.0f, 1.0f);
        const float th = 2.0f * m.scale;
        const ImVec2 p1(p.x + box * 0.22f, p.y + box * 0.52f);
        const ImVec2 p2(p.x + box * 0.43f, p.y + box * 0.73f);
        const ImVec2 p3(p.x + box * 0.80f, p.y + box * 0.27f);
        dl->AddLine(p1, p2, tick, th);
        dl->AddLine(p2, p3, tick, th);
    }
    const float labelLineH = ImGui::GetTextLineHeight();
    EndRow(m, box > labelLineH ? box : labelLineH, live);
    return clicked;
}

bool RowSliderInt(const char* label, int* value, int minV, int maxV,
                  const char* format = "%d", const char* live = "live") {
    RowMetrics m = BeginRow(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(m.controlWidth);
    const bool changed = ImGui::SliderInt("##v", value, minV, maxV, format);
    ImGui::PopID();
    const float h = ImGui::GetItemRectSize().y;
    EndRow(m, h, live);
    return changed;
}

bool RowSliderFloat(const char* label, float* value, float minV, float maxV,
                    const char* format = "%.2f",
                    const char* live = "live") {
    RowMetrics m = BeginRow(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(m.controlWidth);
    const bool changed = ImGui::SliderFloat("##v", value, minV, maxV, format);
    ImGui::PopID();
    const float h = ImGui::GetItemRectSize().y;
    EndRow(m, h, live);
    return changed;
}

bool RowCombo(const char* label, int* current, const char* const items[],
              int count, const char* live = "") {
    RowMetrics m = BeginRow(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(m.controlWidth);
    const bool changed = ImGui::Combo("##v", current, items, count, count);
    ImGui::PopID();
    const float h = ImGui::GetItemRectSize().y;
    EndRow(m, h, live);
    return changed;
}

bool RowInputInt(const char* label, int* value, const char* live = "",
                 int gamepadStep = 1) {
    RowMetrics m = BeginRow(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(m.controlWidth);
    const bool changed = ImGui::InputInt("##v", value, 0, 0);
    const bool focused = ImGui::IsItemFocused();
    const bool active = ImGui::IsItemActive();
    ImGui::PopID();
    bool adjusted = false;
    const ImGuiIO& io = ImGui::GetIO();
    const bool padActive =
        (io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) != 0 &&
        (io.BackendFlags & ImGuiBackendFlags_HasGamepad) != 0;
    if (padActive && focused && !active) {
        int delta = 0;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true)) {
            delta += gamepadStep;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true)) {
            delta -= gamepadStep;
        }
        if (delta != 0) {
            *value += delta;
            adjusted = true;
        }
    }
    const float h = ImGui::GetItemRectSize().y;
    EndRow(m, h, live);
    return changed || adjusted;
}

void Hint(const char* text) {
    const float s = g_uiScale;
    ImGui::PushStyleColor(ImGuiCol_Text, kDimTextColor);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0.0f, 3.0f * s));
}

/* Colored status line for the update checker (wrapped like a hint). */
void Notice(const char* text, const ImVec4& color) {
    const float s = g_uiScale;
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0.0f, 3.0f * s));
}

void SectionHeader(const char* title) {
    const float s = g_uiScale;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float avail = ImGui::GetContentRegionAvail().x;
    const float lineH = ImGui::GetTextLineHeight();
    const float yMid = p.y + lineH * 0.5f;
    float x = p.x;
    dl->AddRectFilled(ImVec2(x, yMid - 2.0f * s),
                      ImVec2(x + 8.0f * s, yMid + 2.0f * s),
                      Col(0.28f, 0.60f, 0.95f, 1.0f));
    x += 13.0f * s;
    const ImVec2 ts = ImGui::CalcTextSize(title);
    dl->AddText(ImVec2(x, p.y), Col(0.90f, 0.94f, 0.99f, 1.0f), title);
    x += ts.x + 8.0f * s;
    if (x < p.x + avail) {
        dl->AddLine(ImVec2(x, yMid), ImVec2(p.x + avail, yMid),
                    Col(0.17f, 0.35f, 0.60f, 0.75f), 1.0f * s);
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + lineH + 7.0f * s));
}

/* ---- categories ---------------------------------------------------------- */
void DrawHudPage() {
    const float s = g_uiScale;
    Hint(Tr("Edits hudscale.ini; the game applies it live."));

    SectionHeader(Tr("HUD"));
    bool hudOn = g_values.enabled != 0;
    if (RowCheckbox(Tr("HUD fixes enabled"), &hudOn, "live")) {
        g_values.enabled = hudOn ? 1 : 0;
    }
    if (!hudOn) {
        Hint(Tr("Off: the game's original HUD is drawn."));
    }
    {
        const char* visibilityItems[] = {
            Tr("Always on"), Tr("Dynamic (auto-hide)"), Tr("Always off")
        };
        int mode = g_values.hudMode;
        if (RowCombo(Tr("HUD visibility"), &mode, visibilityItems, 3, "live")) {
            if (mode < 0) mode = 0;
            if (mode > 2) mode = 2;
            g_values.hudMode = mode;
            g_values.hideHud = (mode == 2) ? 1 : 0;
        }
    }
    if (g_values.hudMode == 1) {
        RowSliderInt(Tr("Idle delay"), &g_values.dynamicHudDelayMs, 500, 15000, "%d ms", "live");
        Hint(Tr("Fades out after this idle time and returns on aiming, combat, damage, item pickups, D-pad ammo selection or the LB locator ring. Photo Mode still hides everything; subtitles never hide."));
    } else if (g_values.hudMode == 2) {
        Hint(Tr("Health, ring, orb, prompts and reticle; menus and subtitles stay visible."));
    } else {
        Hint(Tr("The HUD is always visible."));
    }

    SectionHeader(Tr("Size"));
    RowSliderInt(Tr("Whole HUD %"), &g_values.scalePercent, 10, 400, "%d%%", "live");
    Hint(Tr("Applies to every element below."));

    SectionHeader(Tr("Health & shield bars"));
    RowSliderInt(Tr("Glyph size %"), &g_values.barIconScale, 25, 300, "%d%%", "live");
    RowSliderInt(Tr("Glyph offset X"), &g_values.barIconOffsetX, -100, 100, "%d", "live");
    RowSliderInt(Tr("Glyph offset Y"), &g_values.barIconOffsetY, -100, 100, "%d", "live");
    Hint(Tr("Top-left vitals. The bars follow the HUD size; these are their glyphs."));

    SectionHeader(Tr("Trip's Status"));
    RowSliderInt(Tr("Status size %"), &g_values.tripsStatusScale, 25, 300, "%d%%", "live");
    RowSliderInt(Tr("Locator ring %"), &g_values.overlayScale, 25, 200, "%d%%", "live");
    RowSliderFloat(Tr("Ring offset X %"), &g_values.overlayOffsetX, -25.0f, 25.0f, "%.1f%%", "live");
    g_values.overlayOffsetX = floorf(g_values.overlayOffsetX * 2.0f + 0.5f) / 2.0f;
    RowSliderFloat(Tr("Ring offset Y %"), &g_values.overlayOffsetY, -25.0f, 25.0f, "%.1f%%", "live");
    g_values.overlayOffsetY = floorf(g_values.overlayOffsetY * 2.0f + 0.5f) / 2.0f;
    RowSliderInt(Tr("Command icon %"), &g_values.overlayIconScale, 0, 300, "%d%%", "live");
    RowSliderInt(Tr("Wheel offset X %"), &g_values.commandOffsetX, -25, 25, "%d%%", "live");
    RowSliderInt(Tr("Wheel offset Y %"), &g_values.commandOffsetY, -25, 25, "%d%%", "live");
    Hint(Tr("Bottom-left condition, Decoy ring and EMP meter. Ring and icon offsets are percent of the screen."));

    SectionHeader(Tr("Orb counter"));
    Hint(Tr("The counter is hidden until you pick an orb up."));
    bool debug = g_values.debugOrb != 0;
    if (RowCheckbox(Tr("Hold the counter on"), &debug, "live")) {
        g_values.debugOrb = debug ? 1 : 0;
    }
    if (debug) {
        RowSliderInt(Tr("Shown value"), &g_values.debugOrbValue, 0, 9999, "%d", "live");
        Hint(Tr("A fixed number, so its text can be placed without waiting for a pickup."));
    }
    RowSliderInt(Tr("Text X"), &g_values.orbTextDX, -100, 200, "%d", "live");
    RowSliderInt(Tr("Text Y"), &g_values.orbTextDY, -100, 200, "%d", "live");

    SectionHeader(Tr("HUD text"));
    RowSliderInt(Tr("HUD text %"), &g_values.textScale, 50, 300, "%d%%", "live");
    RowSliderInt(Tr("UI text %"), &g_values.uiTextScale, 50, 300, "%d%%", "live");
    Hint(Tr("Plain Canvas text (tips, prompts, orb number) and UI scene text (menus, EXTRAS, tutorial tips)."));

    ImGui::Dummy(ImVec2(0.0f, 5.0f * s));
    if (BlueButton(Tr("Reset HUD to established defaults"))) {
        g_values.enabled = 1;
        g_values.scalePercent = 92;
        g_values.barIconScale = 68;
        g_values.tripsStatusScale = 81;
        g_values.barIconOffsetX = -3;
        g_values.barIconOffsetY = -7;
        g_values.orbTextDX = 50;
        g_values.orbTextDY = 39;
        g_values.debugOrb = 0;
        g_values.debugOrbValue = 1234;
        g_values.captionDX = 0;
        g_values.textScale = 100;
        g_values.uiTextScale = 100;
        g_values.overlayScale = 70;
        g_values.overlayOffsetX = -12.0f;
        g_values.overlayOffsetY = -17.0f;
        g_values.overlayIconScale = 300;
        g_values.commandOffsetX = 0;
        g_values.commandOffsetY = 0;
        g_values.hudMode = 0;
        g_values.dynamicHudDelayMs = 3000;
        g_values.hideHud = 0;
    }
    Hint(Tr("92% HUD, bars 68/-3/-7, status 81, ring 70, offset -12/-17, "
            "icon 300, UI text 100."));
}

char g_displaySaveNote[256] = "";
bool g_displaySaveNoteOk = true;

void DrawDisplayPage() {
    const float s = g_uiScale;
    const DisplayValues beforeEdits = g_displayValues;
    Hint(Tr("Changes are saved to display.ini and apply on the next launch."));

    SectionHeader(Tr("Display"));
    bool displayOn = g_displayValues.enabled != 0;
    if (RowCheckbox(Tr("Manage the game's display"), &displayOn, "")) {
        g_displayValues.enabled = displayOn ? 1 : 0;
    }
    if (!displayOn) {
        Hint(Tr("Off: the game's own display options are in charge."));
    }
    bool autoResolution = g_displayValues.autoResolution != 0;
    if (RowCheckbox(Tr("Match my monitor on startup"), &autoResolution, "")) {
        g_displayValues.autoResolution = autoResolution ? 1 : 0;
    }
    Hint(Tr("Picks the 16:9, 16:10 or 21:9 preset that matches the primary monitor's current mode at the next launch."));

    SectionHeader(Tr("Resolution"));
    {
        RowMetrics m = BeginRow(Tr("16:9 presets"));
        const float bw = 58.0f * s;
        const float bh = 22.0f * s;
        if (ImGui::Button("720p##169", ImVec2(bw, bh))) {
            g_displayValues.width = 1280;
            g_displayValues.height = 720;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        ImGui::SameLine(0.0f, 5.0f * s);
        if (ImGui::Button("1080p##169", ImVec2(bw, bh))) {
            g_displayValues.width = 1920;
            g_displayValues.height = 1080;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        ImGui::SameLine(0.0f, 5.0f * s);
        if (ImGui::Button("1440p##169", ImVec2(bw, bh))) {
            g_displayValues.width = 2560;
            g_displayValues.height = 1440;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        ImGui::SameLine(0.0f, 5.0f * s);
        if (ImGui::Button("4K##169", ImVec2(bw, bh))) {
            g_displayValues.width = 3840;
            g_displayValues.height = 2160;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        EndRow(m, bh, "");
    }
    {
        RowMetrics m = BeginRow(Tr("16:10 presets"));
        const float bw = 58.0f * s;
        const float bh = 22.0f * s;
        if (ImGui::Button("800p##1610", ImVec2(bw, bh))) {
            g_displayValues.width = 1280;
            g_displayValues.height = 800;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        ImGui::SameLine(0.0f, 5.0f * s);
        if (ImGui::Button("1200p##1610", ImVec2(bw, bh))) {
            g_displayValues.width = 1920;
            g_displayValues.height = 1200;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        ImGui::SameLine(0.0f, 5.0f * s);
        if (ImGui::Button("1600p##1610", ImVec2(bw, bh))) {
            g_displayValues.width = 2560;
            g_displayValues.height = 1600;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        ImGui::SameLine(0.0f, 5.0f * s);
        if (ImGui::Button("2400p##1610", ImVec2(bw, bh))) {
            g_displayValues.width = 3840;
            g_displayValues.height = 2400;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        EndRow(m, bh, "");
    }
    {
        RowMetrics m = BeginRow(Tr("21:9 presets"));
        const float bw = 58.0f * s;
        const float bh = 22.0f * s;
        if (ImGui::Button("720p##219", ImVec2(bw, bh))) {
            g_displayValues.width = 1680;
            g_displayValues.height = 720;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        ImGui::SameLine(0.0f, 5.0f * s);
        if (ImGui::Button("1080p##219", ImVec2(bw, bh))) {
            g_displayValues.width = 2560;
            g_displayValues.height = 1080;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        ImGui::SameLine(0.0f, 5.0f * s);
        if (ImGui::Button("1440p##219", ImVec2(bw, bh))) {
            g_displayValues.width = 3440;
            g_displayValues.height = 1440;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        ImGui::SameLine(0.0f, 5.0f * s);
        if (ImGui::Button("1600p##219", ImVec2(bw, bh))) {
            g_displayValues.width = 3840;
            g_displayValues.height = 1600;
            g_displayValues.autoResolution = 0;
            g_values.overlayIconScale = 300;
        }
        EndRow(m, bh, "");
    }
    const int oldWidth = g_displayValues.width;
    const int oldHeight = g_displayValues.height;
    RowInputInt(Tr("Width"), &g_displayValues.width, "", 16);
    RowInputInt(Tr("Height"), &g_displayValues.height, "", 8);
    if (g_displayValues.width < 0) g_displayValues.width = 0;
    if (g_displayValues.height < 0) g_displayValues.height = 0;
    if (g_displayValues.width > kDisplayMaxDim)
        g_displayValues.width = kDisplayMaxDim;
    if (g_displayValues.height > kDisplayMaxDim)
        g_displayValues.height = kDisplayMaxDim;
    /* 0 x 0 means "the game's choice": when one field is cleared, clear the
       other too so the pair stays meaningful. */
    if (oldWidth != 0 && g_displayValues.width == 0)
        g_displayValues.height = 0;
    if (oldHeight != 0 && g_displayValues.height == 0)
        g_displayValues.width = 0;
    if (g_displayValues.width != oldWidth || g_displayValues.height != oldHeight) {
        g_displayValues.autoResolution = 0;
    }
    if (!DisplayResolutionValid(g_displayValues.width, g_displayValues.height)) {
        Hint(Tr("Width and Height must both be set (minimum 320 x 200), or both "
                "0 for the game's choice."));
    } else {
        Hint(Tr("0 x 0 = the game's choice. With a gamepad, focus a field and "
                "press left/right to adjust it; A edits the number."));
    }

    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
    if (BlueButton(Tr("Save display settings"))) {
        if (!DisplayResolutionValid(g_displayValues.width,
                                    g_displayValues.height)) {
            FlushDisplayValues(true);   /* the other keys still save */
            _snprintf_s(g_displaySaveNote, sizeof(g_displaySaveNote),
                        _TRUNCATE, "%s",
                        Tr("Width and Height must both be set (minimum 320 x 200), "
                           "or both 0 for the game's choice."));
            g_displaySaveNoteOk = false;
        } else if (FlushDisplayValues(true)) {
            if (g_displayValues.autoResolution != 0) {
                _snprintf_s(g_displaySaveNote, sizeof(g_displaySaveNote),
                            _TRUNCATE, "%s",
                            Tr("Saved. The matching monitor preset will be chosen at the next launch."));
            } else {
                TrFormat(g_displaySaveNote, (int)sizeof(g_displaySaveNote),
                         "Saved. Restart the game to apply %dx%d.",
                         g_displayValues.width, g_displayValues.height);
            }
            g_displaySaveNoteOk = true;
        } else {
            TrFormat(g_displaySaveNote, (int)sizeof(g_displaySaveNote),
                     "Could not save %s. Check that the file is not "
                     "read-only or locked.",
                     "display.ini");
            g_displaySaveNoteOk = false;
        }
    }
    if (g_displaySaveNote[0]) {
        if (g_displaySaveNoteOk) {
            Hint(g_displaySaveNote);
        } else {
            Notice(g_displaySaveNote, ImVec4(0.96f, 0.62f, 0.42f, 1.0f));
        }
    }
    if (g_backend == kPanelBackendDx10 && g_swapChain10) {
        DXGI_SWAP_CHAIN_DESC desc;
        ZeroMemory(&desc, sizeof(desc));
        if (SUCCEEDED(g_swapChain10->GetDesc(&desc))) {
            char nowText[128];
            TrFormat(nowText, (int)sizeof(nowText), "Now: %ux%u %s",
                     desc.BufferDesc.Width, desc.BufferDesc.Height,
                     desc.Windowed ? TrRaw("windowed") : TrRaw("fullscreen"));
            const size_t nowLen = strlen(nowText);
            _snprintf_s(nowText + nowLen, sizeof(nowText) - nowLen,
                        _TRUNCATE, " (D3D10)");
            ImGui::TextColored(ImVec4(0.76f, 0.86f, 0.96f, 1.0f), "%s", nowText);
        }
        char desktopText[128];
        ImGui::TextColored(kDimTextColor, "%s",
                           TrFormat(desktopText, (int)sizeof(desktopText),
                                    "Desktop: %ux%u",
                                    (unsigned)GetSystemMetrics(SM_CXSCREEN),
                                    (unsigned)GetSystemMetrics(SM_CYSCREEN)));
    } else if (g_device) {
        IDirect3DSwapChain9* chain = NULL;
        D3DPRESENT_PARAMETERS present;
        ZeroMemory(&present, sizeof(present));
        if (SUCCEEDED(g_device->GetSwapChain(0, &chain)) && chain) {
            if (SUCCEEDED(chain->GetPresentParameters(&present))) {
                char nowText[128];
                TrFormat(nowText, (int)sizeof(nowText), "Now: %ux%u %s",
                         present.BackBufferWidth, present.BackBufferHeight,
                         present.Windowed ? TrRaw("windowed")
                                          : TrRaw("fullscreen"));
                ImGui::TextColored(ImVec4(0.76f, 0.86f, 0.96f, 1.0f), "%s", nowText);
            }
            chain->Release();
        }
        D3DDISPLAYMODE mode;
        ZeroMemory(&mode, sizeof(mode));
        if (SUCCEEDED(g_device->GetDisplayMode(0, &mode))) {
            char desktopText[128];
            ImGui::TextColored(kDimTextColor, "%s",
                               TrFormat(desktopText, (int)sizeof(desktopText),
                                        "Desktop: %ux%u @%u Hz", mode.Width,
                                        mode.Height, mode.RefreshRate));
        }
    }

    SectionHeader(Tr("Window"));
    const char* windowModes[] = { Tr("As the game asked"), Tr("Borderless"),
                                  Tr("Windowed"), Tr("Fullscreen") };
    int windowMode = 0;
    if (g_displayValues.fullscreen == 1) {
        windowMode = 3;
    } else if (g_displayValues.fullscreen == 0 &&
               g_displayValues.borderless != 0) {
        windowMode = 1;
    } else if (g_displayValues.fullscreen == 0) {
        windowMode = 2;
    }
    if (RowCombo(Tr("Window Mode"), &windowMode, windowModes, 4, "")) {
        switch (windowMode) {
            case 1:
                g_displayValues.fullscreen = 0;
                g_displayValues.borderless = 1;
                break;
            case 2:
                g_displayValues.fullscreen = 0;
                g_displayValues.borderless = 0;
                break;
            case 3:
                g_displayValues.fullscreen = 1;
                g_displayValues.borderless = 0;
                break;
            default:
                g_displayValues.fullscreen = -1;
                g_displayValues.borderless = 0;
                break;
        }
    }
    bool vsync = g_displayValues.vsync == 1;
    if (RowCheckbox("VSync", &vsync, "")) {
        g_displayValues.vsync = vsync ? 1 : 0;
    }
    Hint(Tr("Uses the patch's swap interval."));

    SectionHeader(Tr("Frame rate"));
    Hint(Tr("Applies immediately."));
    bool lock = g_frameLock != 0;
    if (RowCheckbox(Tr("Lock frame rate"), &lock, "live")) {
        g_frameLock = lock ? 1 : 0;
        WriteFramecapKey("Cap", "LockFps", g_frameLock);
    }
    RowSliderInt(Tr("Target FPS"), &g_frameMaxFps, 20, 300, "%d", "live");
    Hint(Tr("20-300 FPS. The Chapter 13 softlock guard uses 60 FPS while it is armed, then returns to this setting."));
    Hint(Tr("Restart the game to apply. The game's RESOLUTION row stays inert while this is on."));
    if (memcmp(&beforeEdits, &g_displayValues, sizeof(g_displayValues)) != 0) {
        g_displaySaveNote[0] = '\0';
    }
}

void DrawVisualsPage() {
    const float s = g_uiScale;
    SectionHeader(Tr("GT7 tonemap"));
    bool tonemap = g_visualValues.tonemapEnabled != 0;
    if (RowCheckbox(Tr("Enable GT7 tonemap"), &tonemap, "live")) {
        g_visualValues.tonemapEnabled = tonemap ? 1 : 0;
    }
    RowSliderFloat(Tr("GT7 strength"), &g_visualValues.tonemapStrength, 0.0f, 1.0f,
                   "%.2f", "live");
    RowSliderFloat(Tr("Saturation"), &g_visualValues.saturation, 0.5f, 2.0f,
                   "%.2f", "live");

    SectionHeader(Tr("Supersampling"));
    /* display.asi reads Supersampling once at launch: the engine viewport is
       sized at startup, so changing it mid-session would only resize the
       backbuffer on a later Reset. */
    RowSliderInt(Tr("Supersampling (% pixels)"), &g_visualValues.renderScale, 100,
                 400, "%d%%", "restart");
    const float linearScale =
        sqrtf((float)g_visualValues.renderScale / 100.0f);
    char scaleNote[320];
    TrFormat(scaleNote, (int)sizeof(scaleNote),
             "Renders above the window, then downsamples. 100%% = off. "
             "Current linear scale: %.2fx. Applies on the next launch.",
             (double)linearScale);
    Hint(scaleNote);

    if (g_backend == kPanelBackendDx10) {
        /* Native D3D10 MSAA, directly under SSAA: stored in display.ini
           [Display] D3D10MaxMsaa (0 = game default, 1/2/4/8) and applied on
           the next launch. */
        SectionHeader(Tr("Anti-aliasing"));
        const char* msaaItems[] = { Tr("Game default"), Tr("Off"), "2x", "4x",
                                    "8x" };
        const int msaaSamples[] = { 0, 1, 2, 4, 8 };
        int msaaIndex = 0;
        for (int i = 0; i < 5; ++i) {
            if (msaaSamples[i] == g_displayValues.d3d10MaxMsaa) {
                msaaIndex = i;
            }
        }
        if (RowCombo(Tr("MSAA"), &msaaIndex, msaaItems, 5, "")) {
            g_displayValues.d3d10MaxMsaa = msaaSamples[msaaIndex];
        }
        Hint(Tr("Smooths geometry edges. 4x is a good balance; 8x is heavy at 4K. "
                "Applies on the next launch."));
        bool postAA = g_visualValues.postAA != 0;
        if (RowCheckbox(Tr("SMAA"), &postAA, "live")) {
            g_visualValues.postAA = postAA ? 1 : 0;
        }
        Hint(Tr("Smooths remaining jagged edges in screen space after "
                "tonemapping. Off = stock; on costs a little GPU time, "
                "especially at 4K with supersampling. Live."));
    } else {
        /* D3D9 fallback only: offscreen world MSAA via visuals.ini. */
        SectionHeader(Tr("MSAA (experimental)"));
        const char* msaaItems[] = { Tr("Off"), "2x", "4x", "8x" };
        const int msaaSamples[] = { 0, 2, 4, 8 };
        int msaaIndex = 0;
        for (int i = 0; i < 4; ++i) {
            if (msaaSamples[i] == g_visualValues.msaa) {
                msaaIndex = i;
            }
        }
        if (RowCombo(Tr("Offscreen world MSAA"), &msaaIndex, msaaItems, 4, "load")) {
            g_visualValues.msaa = msaaSamples[msaaIndex];
        }
        Hint(Tr("Multisamples the world render target before the post chain. "
                "The pair is built once: enabling needs a restart, off is live. "
                "MSAA shifts depth at geometric edges (AO/fog/shadows)."));
    }

    SectionHeader(Tr("Bloom"));
    bool bloom = g_visualValues.bloomEnabled != 0;
    if (RowCheckbox(Tr("Enable Bloom"), &bloom, "live")) {
        g_visualValues.bloomEnabled = bloom ? 1 : 0;
    }

    SectionHeader(Tr("Shadows (PCSS)"));
    bool pcss = g_visualValues.shadowPCSS != 0;
    if (RowCheckbox(Tr("Enable PCSS soft shadows"), &pcss, "live")) {
        g_visualValues.shadowPCSS = pcss ? 1 : 0;
    }
    Hint(Tr("Makes shadows crisp near an object and softer farther away, like "
            "real sunlight; off keeps the simpler uniform softness."));
    /* F-309: the tuned PCSS scale/radius/search values stay in visuals.ini
       (defaults restored by Reset category) but are no longer panel sliders. */

    SectionHeader(Tr("Ambient occlusion (GTAO)"));
    {
        bool gtao = g_visualValues.gtao != 0;
        if (RowCheckbox(Tr("Enable GTAO"), &gtao, "live")) {
            g_visualValues.gtao = gtao ? 1 : 0;
        }
        Hint(Tr("Adds natural darkening in cracks, corners, grass roots and "
                "where objects meet, so the scene looks grounded and less "
                "flat; off keeps the original look without the extra "
                "darkening."));
        /* F-309: AO strength/radius/bias stay in visuals.ini (defaults
           restored by Reset category) but are no longer panel sliders. */
    }

    if (g_backend == kPanelBackendDx10) {
        SectionHeader(Tr("Material lighting (D3D10)"));
        const char* materialPresetItems[] = { Tr("Classic"), Tr("Enhanced") };
        RowCombo(Tr("Skin wrap"), &g_visualValues.skinWrapMode,
                 materialPresetItems, 2, "live");
        Hint(Tr("Enhanced softly wraps warm light around shadowed skin so "
                "faces and bodies look less harshly lit."));
        RowCombo(Tr("Reshaded lighting"),
                 &g_visualValues.reshadeLightingMode, materialPresetItems, 2,
                 "live");
        Hint(Tr("Enhanced adds a subtle glossy sheen on angled surfaces so "
                "metal, armor and wet areas catch the light more naturally."));
        const char* specAAModeItems[] = { Tr("Classic"), Tr("Toksvig") };
        RowCombo(Tr("Specular AA algorithm"),
                 &g_visualValues.specularAAMode, specAAModeItems, 2, "live");
        Hint(Tr("Toksvig calms sparkling highlights on detailed surfaces more "
                "gently than Classic, keeping reflections cleaner."));
    }

    SectionHeader(Tr("Texture"));
    RowSliderFloat(Tr("Texture LOD bias"), &g_visualValues.mipBias, -1.0f, 1.0f,
                   "%.2f", "live");

    SectionHeader(Tr("Models"));
    RowSliderInt(Tr("Model LOD bias"), &g_visualValues.modelLodBias, -3, 3, "%d",
                 "live");
    Hint(Tr("Negative values keep higher-detail model LODs at longer distances "
            "(up to 8x at -3); positive values switch to lower-detail LODs "
            "sooner (down to 1/8 at +3). 0 = the game's default. Applies to "
            "models with multiple LODs."));

    ImGui::Dummy(ImVec2(0.0f, 8.0f * s));
    if (BlueButton(Tr("Reset category to defaults"))) {
        g_visualValues.tonemapEnabled = 1;
        g_visualValues.tonemapStrength = 0.5f;
        g_visualValues.saturation = 1.05f;
        g_visualValues.msaa = 0;
        g_visualValues.renderScale = 100;
        g_visualValues.postAA = 0;
        g_visualValues.bloomEnabled = 1;
        g_visualValues.bloomThreshold = 1.15f;
        g_visualValues.bloomKnee = 0.8f;
        g_visualValues.bloomKaris = 1.0f;
        g_visualValues.bloomStrength = 1.0f;
        g_visualValues.mipBias = 0.0f;
        g_visualValues.modelLodBias = 0;
        g_visualValues.shadowPCSS = EE_PCSS_DEFAULT_ENABLED;
        g_visualValues.shadowPCSSScale = (float)EE_PCSS_DEFAULT_SCALE;
        g_visualValues.shadowPCSSMinRadius = (float)EE_PCSS_DEFAULT_MIN_RADIUS;
        g_visualValues.shadowPCSSMaxRadius = (float)EE_PCSS_DEFAULT_MAX_RADIUS;
        g_visualValues.shadowPCSSSearchRadius = (float)EE_PCSS_DEFAULT_SEARCH_RADIUS;
        g_visualValues.gtao = 0;
        g_visualValues.gtaoStrength = 1.0f;
        g_visualValues.gtaoRadius = 120.0f;
        g_visualValues.gtaoBias = 4.0f;
        g_visualValues.specularAAMode = 0;
        g_visualValues.skinWrapMode = EE_MATERIAL_PRESET_CLASSIC;
        g_visualValues.reshadeLightingMode = EE_MATERIAL_PRESET_CLASSIC;
    }
}

/* GitHub release update check and its Panel-tab section. */
#include "hudgui_update.inl"

/* Phase 3: preset profiles and config backups (Panel page). */
#include "hudgui_config.inl"

void DrawPanelPage() {
    const float s = g_uiScale;
    {
        char versionLine[96];
        _snprintf_s(versionLine, sizeof(versionLine), _TRUNCATE, "%s %s%s",
                    EE_PRODUCT_NAME, EE_VERSION,
                    g_backend == kPanelBackendDx10 ? " - DXVK edition" : "");
        ImGui::TextColored(kDimTextColor, "%s", versionLine);
        ImGui::Separator();
    }
    SectionHeader(Tr("Panel"));
    int scale = (int)g_settings.uiScale;
    if (RowSliderInt(Tr("Panel size %"), &scale, 60, 300, "%d%%", "live")) {
        g_settings.uiScale = (unsigned)scale;
        WriteIniInt("Panel", "UiScale", scale, g_iniPath, "hudgui.ini");
        g_pendingUiScale = true;
    }
    Hint(Tr("100% = the same panel size at every resolution; the layout scales with the render height."));

    if (RowSliderFloat(Tr("Opacity"), &g_settings.opacity, 0.35f, 1.0f, "%.2f",
                       "live")) {
        WriteIniFloat("Panel", "Opacity", g_settings.opacity, g_iniPath,
                      "hudgui.ini", "%.2f");
    }

    bool stats = g_settings.statsAlways != 0;
    if (RowCheckbox(Tr("Stats box while closed"), &stats, "live")) {
        g_settings.statsAlways = stats ? 1 : 0;
        WriteIniValue("Panel", "StatsAlways",
                      g_settings.statsAlways ? "1" : "0", g_iniPath,
                      "hudgui.ini");
    }
    Hint(Tr("Top-right box: FPS and frame time, 32-bit address space, largest free block and free VRAM. "
            "It is always shown while this panel is open."));

    SectionHeader(Tr("Language"));
    {
        const char* languageItems[kUiLanguageCount + 1];
        languageItems[0] = Tr("Automatic (Windows language)");
        /* The Arabic native name needs shaping too, so it reads correctly in
           the dropdown whichever panel language is active. */
        static char arabicNativeName[64];
        for (int i = 0; i < kUiLanguageCount; ++i) {
            if (strcmp(kUiLanguages[i].code, "ar") == 0) {
                ShapeArabicText(kUiLanguages[i].nativeName, arabicNativeName,
                                (int)sizeof(arabicNativeName));
                languageItems[i + 1] = arabicNativeName;
            } else {
                languageItems[i + 1] = kUiLanguages[i].nativeName;
            }
        }
        int languageIndex = 0;
        if (_stricmp(g_settings.language, "auto") != 0) {
            const int found = FindUiLanguageByCode(g_settings.language);
            if (found >= 0) {
                languageIndex = found + 1;
            }
        }
        if (RowCombo(Tr("Panel language"), &languageIndex, languageItems,
                     kUiLanguageCount + 1, "")) {
            if (languageIndex <= 0) {
                _snprintf_s(g_settings.language, sizeof(g_settings.language),
                            _TRUNCATE, "auto");
                g_panelLanguage = DetectUiLanguage();
            } else {
                _snprintf_s(g_settings.language, sizeof(g_settings.language),
                            _TRUNCATE, "%s", kUiLanguages[languageIndex - 1].code);
                g_panelLanguage = languageIndex - 1;
            }
            WriteIniValue("Panel", "Language", g_settings.language, g_iniPath,
                          "hudgui.ini");
            Log(EE_LEVEL_INFO, "hudgui: language %s (%s, from %s)",
                kUiLanguages[g_panelLanguage].code,
                kUiLanguages[g_panelLanguage].nativeName, g_settings.language);
        }
    }
    Hint(Tr("The panel language only; the game's own text and subtitles are not changed."));

    DrawProfileSection();
    DrawBackupSection();

    DrawUpdateSection();

    SectionHeader(Tr("Troubleshooting"));
    if (BlueButton(Tr("Open log folder")) && !g_logFolder.empty()) {
        ShellExecuteA(NULL, "open", g_logFolder.c_str(), NULL, NULL,
                      SW_SHOWNORMAL);
    }
    ImGui::SameLine(0.0f, 6.0f * s);
    if (BlueButton(Tr("Copy log path")) && !g_logPath.empty()) {
        ImGui::SetClipboardText(g_logPath.c_str());
    }
    Hint(Tr("Attach EnslavedEnhanced.log and its .previous.log."));
    Hint(Tr("F10 opens and closes this panel; Esc, B or Start closes it. "
            "Hold L3+R3 to open or close it with a gamepad."));
    Hint(Tr("Gamepad: D-pad or left stick moves, A toggles buttons or tweaks "
            "sliders, left/right adjusts, LB/RB switches page."));
    Hint(Tr("On a slider: A starts adjusting with left/right (hold LB/RB for "
            "slow/fast); A confirms, B reverts."));
}

ImVec2 g_panelPos = ImVec2(0.0f, 0.0f);
bool g_panelPosInit = false;

void DrawControlsPage() {
    const float s = g_uiScale;
    ImGui::Dummy(ImVec2(0.0f, 2.0f * s));
    SectionHeader(Tr("Mouse in menus"));
    RowSliderInt(Tr("Menu cursor size %"), &g_inputValues.menuCursorSize, 50, 400,
                 "%d%%", "live");
    Hint(Tr("Scales the drawn menu cursor in every window mode (100% = 18 px "
            "tall at 1080p, 36 px at 4K)."));
    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
    Hint(Tr("Moving the mouse switches menus to keyboard/mouse control; the "
            "first controller button switches back. Gameplay keeps the "
            "controller untouched."));

    ImGui::Dummy(ImVec2(0.0f, 6.0f * s));
    SectionHeader(Tr("Mouse"));
    bool rawMouse = g_inputValues.rawMouseInput != 0;
    if (RowCheckbox(Tr("Raw mouse input"), &rawMouse, "live")) {
        g_inputValues.rawMouseInput = rawMouse ? 1 : 0;
    }
    RowSliderInt(Tr("Mouse sensitivity %"), &g_inputValues.rawMouseSensitivity,
                 10, 500, "%d%%", "live");
    RowSliderInt(Tr("Mouse acceleration %"), &g_inputValues.rawMouseAcceleration,
                 0, 100, "%d%%", "live");
    Hint(Tr("Raw mouse input drives the camera directly from mouse movement: "
            "no virtual-stick speed cap or smoothing, and total turn follows "
            "total movement. 100% sensitivity is the calibrated default; the "
            "game's own Mouse Sensitivity slider still scales it. Acceleration "
            "0% is linear (no acceleration). Aiming, menus, Photo Mode and "
            "cutscenes keep the stock mouse."));
    bool rawInvertX = g_inputValues.rawMouseInvertX != 0;
    if (RowCheckbox(Tr("Invert raw mouse X"), &rawInvertX, "live")) {
        g_inputValues.rawMouseInvertX = rawInvertX ? 1 : 0;
    }
    bool rawInvertY = g_inputValues.rawMouseInvertY != 0;
    if (RowCheckbox(Tr("Invert raw mouse Y"), &rawInvertY, "live")) {
        g_inputValues.rawMouseInvertY = rawInvertY ? 1 : 0;
    }
    Hint(Tr("Raw mouse follows the game's own Invert X/Y toggles; these flip "
            "the raw mouse axes only, so mouse and gamepad can use different "
            "directions (both set = raw mouse back to normal, gamepad inverted)."));
    ImGui::Dummy(ImVec2(0.0f, 6.0f * s));

    SectionHeader(Tr("Sticks"));
    RowSliderInt(Tr("Stick deadzone %"), &g_inputValues.stickDeadzonePercent,
                 0, 300, "%d%%", "live");
    RowSliderInt(Tr("Stick response %"), &g_inputValues.stickResponsePercent,
                 50, 200, "%d%%", "live");
    Hint(Tr("Scales the game's shared stick deadzone and response curve: 100% "
            "is the authored feel (deadzone 0.2, exponent 2.0). Deadzone 0% "
            "removes the centre deadzone; lower response % reacts sooner to "
            "small deflections, higher gives finer control near the centre. "
            "The game applies one shared deadzone and curve to both sticks."));

    ImGui::Dummy(ImVec2(0.0f, 6.0f * s));
    SectionHeader(Tr("Controller glyphs"));
    {
        int glyphStyle = GetGlyphStyle();
        const char* glyphItems[4] = {
            Tr("Xbox"), Tr("PlayStation"), Tr("Steam Deck"), Tr("Switch Pro") };
        if (RowCombo(Tr("Glyph style"), &glyphStyle, glyphItems, 4, "live")) {
            SetGlyphStyle(glyphStyle);
        }
        Hint(Tr("Modern high-resolution controller button prompts for tutorials, "
                "interactions and menu callouts. Xbox keeps the stock art. "
                "Applies immediately."));
    }

    ImGui::Dummy(ImVec2(0.0f, 6.0f * s));
    SectionHeader(Tr("Rebind controls"));
    if (BlueButton(Tr("Rebind controls"))) {
        g_bindCaptureRow = -1;
        g_bindCaptureCol = -1;
        ImGui::OpenPopup("##rebind_popup");
    }
    Hint(Tr("Keyboard/mouse and gamepad buttons can be rebound here. Defaults "
            "use the Enhanced keyboard/mouse layout and leave the game's own "
            "bindings untouched. Prompts follow your bindings."));

    ResolveInputHub();
    if (g_bindCaptureRow >= 0) {
        char token[40] = { 0 };
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            CancelBindingCapture();
        } else if (g_inputTakeCapturedInput &&
                   g_inputTakeCapturedInput(token, (int)sizeof(token))) {
            ApplyCapturedBinding(token);
            g_bindCaptureRow = -1;
            g_bindCaptureCol = -1;
        } else if (g_inputCaptureActive && !g_inputCaptureActive()) {
            g_bindCaptureRow = -1;
            g_bindCaptureCol = -1;
        }
    }
    ImGui::SetNextWindowSize(ImVec2(760.0f * s, 640.0f * s), ImGuiCond_Always);
    if (ImGui::BeginPopupModal("##rebind_popup", NULL,
                               ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoCollapse)) {
        ImGui::TextUnformatted(Tr("Rebind controls"));
        ImGui::Dummy(ImVec2(0.0f, 2.0f * s));
        if (g_bindCaptureRow >= 0) {
            const bool padMode = g_bindCaptureCol == 1;
            Notice(padMode ?
                       Tr("Press a gamepad button... (Esc cancels)") :
                       Tr("Press a key or mouse button... (Esc cancels)"),
                   ImVec4(0.95f, 0.82f, 0.40f, 1.0f));
        } else {
            Hint(Tr("Click a binding, then press the new key, mouse button or "
                    "gamepad button. Choosing an input already in use swaps the "
                    "two actions. Esc cancels. Keyboard/mouse remaps apply to "
                    "gameplay only; the game's own bindings are left untouched."));
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(Tr("Keyboard/mouse preset"));
        ImGui::SameLine();
        if (BlueButton(Tr("Original"))) ApplyKbmPreset(0);
        ImGui::SameLine();
        if (BlueButton(Tr("Enhanced"))) ApplyKbmPreset(1);
        ImGui::SameLine();
        {
            const int preset = KbmPresetState();
            ImGui::TextUnformatted(preset == 0 ? Tr("Current: Original") :
                                   preset == 1 ? Tr("Current: Enhanced") :
                                                 Tr("Current: Custom"));
        }
        Hint(Tr("Enhanced (default) = popular PC layout: WASD move, mouse "
                "attack/aim, F heavy attack, E action, Shift block, Space jump, "
                "arrow keys D-pad. Original = the game's own layout."));
        ImGui::BeginChild("##bindlist", ImVec2(0.0f, 340.0f * s), true);
        ImGui::Columns(3, "##bindcols", false);
        ImGui::SetColumnWidth(0, 240.0f * s);
        ImGui::SetColumnWidth(1, 235.0f * s);
        ImGui::SetColumnWidth(2, 175.0f * s);
        ImGui::TextUnformatted("");
        ImGui::NextColumn();
        ImGui::TextUnformatted(Tr("Keyboard / mouse"));
        ImGui::NextColumn();
        ImGui::TextUnformatted(Tr("Gamepad"));
        ImGui::NextColumn();
        ImGui::Separator();
        for (int r = 0; r < kBindRowCount; ++r) {
            ImGui::PushID(r);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(Tr(kBindRows[r].label));
            ImGui::NextColumn();
            if (kBindRows[r].kbm >= 0) {
                char shortLabel[64] = { 0 };
                char fullLabel[192] = { 0 };
                KbmDisplay(kBindRows[r].kbm, shortLabel, sizeof(shortLabel),
                           fullLabel, sizeof(fullLabel));
                const bool capturing = g_bindCaptureRow == r &&
                                       g_bindCaptureCol == 0;
                if (capturing) {
                    ImGui::TextUnformatted(Tr("Press a key..."));
                } else if (ImGui::Button(shortLabel, ImVec2(-1.0f, 0.0f))) {
                    g_bindCaptureRow = r;
                    g_bindCaptureCol = 0;
                    if (g_inputBeginCapture) g_inputBeginCapture(0);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s%s", fullLabel,
                                      g_bindValues.kbm[kBindRows[r].kbm][0] ? " *" : "");
                }
            } else if (kBindRows[r].kbm == kWalkBindKbm) {
                const bool capturing = g_bindCaptureRow == r &&
                                       g_bindCaptureCol == 0;
                if (capturing) {
                    ImGui::TextUnformatted(Tr("Press a key..."));
                } else if (ImGui::Button(
                               g_inputValues.toggleWalkKey[0]
                                   ? g_inputValues.toggleWalkKey
                                   : Tr("Not set"),
                               ImVec2(-1.0f, 0.0f))) {
                    g_bindCaptureRow = r;
                    g_bindCaptureCol = 0;
                    if (g_inputBeginCapture) g_inputBeginCapture(0);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(
                        "%s\n%s",
                        Tr("Optional: press the toggle key or button in "
                           "gameplay to switch walking on or off. While walk "
                           "mode is on, left-stick / movement input is capped "
                           "to a walk instead of a run. Empty = off."),
                        (g_inputWalkModeActive && g_inputWalkModeActive())
                            ? Tr("Walk mode: on") : Tr("Walk mode: off"));
                }
            }
            ImGui::NextColumn();
            if (kBindRows[r].pad >= 0) {
                const bool capturing = g_bindCaptureRow == r &&
                                       g_bindCaptureCol == 1;
                if (capturing) {
                    ImGui::TextUnformatted(Tr("Press a button..."));
                } else if (ImGui::Button(g_bindValues.pad[kBindRows[r].pad],
                                         ImVec2(-1.0f, 0.0f))) {
                    g_bindCaptureRow = r;
                    g_bindCaptureCol = 1;
                    if (g_inputBeginCapture) g_inputBeginCapture(1);
                }
            } else if (kBindRows[r].pad == kWalkBindPad) {
                const bool capturing = g_bindCaptureRow == r &&
                                       g_bindCaptureCol == 1;
                if (capturing) {
                    ImGui::TextUnformatted(Tr("Press a button..."));
                } else if (ImGui::Button(
                               g_inputValues.toggleWalkPad[0]
                                   ? g_inputValues.toggleWalkPad
                                   : Tr("Not set"),
                               ImVec2(-1.0f, 0.0f))) {
                    g_bindCaptureRow = r;
                    g_bindCaptureCol = 1;
                    if (g_inputBeginCapture) g_inputBeginCapture(1);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(
                        "%s\n%s",
                        Tr("Optional: press the toggle key or button in "
                           "gameplay to switch walking on or off. While walk "
                           "mode is on, left-stick / movement input is capped "
                           "to a walk instead of a run. Empty = off."),
                        (g_inputWalkModeActive && g_inputWalkModeActive())
                            ? Tr("Walk mode: on") : Tr("Walk mode: off"));
                }
            }
            ImGui::NextColumn();
            ImGui::PopID();
        }
        ImGui::Columns(1);
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
        if (BlueButton(Tr("Reset bindings to defaults"))) {
            bool changed = false;
            for (int i = 0; i < kBindKbmCount; ++i) {
                changed |= WriteKbmBinding(i, kKbmPresetEnhanced[i]);
            }
            for (int i = 0; i < kBindPadCount; ++i) {
                changed |= WritePadBinding(i, kBindPadDefaults[i]);
            }
            if (g_inputValues.toggleWalkKey[0]) {
                WriteWalkToggleKey("");
            }
            if (g_inputValues.toggleWalkPad[0]) {
                WriteWalkTogglePad("");
            }
            if (changed) ReloadInputHub();
            CancelBindingCapture();
        }
        ImGui::SameLine();
        if (BlueButton(Tr("Close"))) {
            CancelBindingCapture();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    } else if (g_bindCaptureRow >= 0) {
        CancelBindingCapture();
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
}

void DrawPhotoPage() {
    const float s = g_uiScale;
    Hint(Tr("Photo Mode freezes the game, opens the built-in debug camera and "
            "hides the HUD for clean captures."));

    SectionHeader(Tr("Photo Mode"));
    bool photoEnabled = g_photoValues.enabled != 0;
    if (RowCheckbox(Tr("Enable Photo Mode (P / Select+R3)"), &photoEnabled,
                    "live")) {
        g_photoValues.enabled = photoEnabled ? 1 : 0;
    }
    bool photoInterface = g_photoValues.showInterface != 0;
    if (RowCheckbox(Tr("Show Photo Mode interface"), &photoInterface, "live")) {
        g_photoValues.showInterface = photoInterface ? 1 : 0;
    }
    Hint(Tr("H (keyboard) or Start (gamepad) hides and shows the Photo Mode "
            "info bars, help bars and framing grid while composing; captures "
            "never include the interface."));
    Hint(Tr("In Photo Mode: WASD/QE move, mouse or right stick looks, Shift "
            "moves faster, Enter captures, G cycles the grid, H hides or shows "
            "the interface, mouse wheel or [ ] adjusts FOV, 1-4 pick "
            "24/35/50/85 mm, R resets FOV, P exits."));
    Hint(Tr("Roll / tilt: Z / C tilt left/right (1 degree, hold repeats), "
            "V snaps 0/+90/-90 degrees, X resets to level."));
    Hint(Tr("Gamepad: D-pad up/down adjusts FOV (hold X for fine steps), "
            "D-pad left/right tilts (hold repeats), hold X with D-pad "
            "left/right to cycle 24/35/50/85 mm, R3 snaps roll 0/+90/-90 "
            "degrees, L3 resets roll, B resets FOV, Y moves faster, A "
            "captures, RB cycles the grid, Start hides or shows the interface."));
    Hint(Tr("Frame stepping: F (keyboard) or LB (gamepad) advances the paused "
            "simulation by one frame, for impacts, animation or effects."));

    SectionHeader(Tr("Framing"));
    int gridChoice = g_photoValues.grid;
    const char* grids[] = { Tr("Off"), Tr("Rule of thirds"),
                            Tr("Golden ratio") };
    if (RowCombo(Tr("Framing grid"), &gridChoice, grids, 3, "live")) {
        g_photoValues.grid = gridChoice;
    }
    RowSliderInt(Tr("Field of view (degrees)"), &g_photoValues.fov, 30, 110,
                 "%d", "live");
    if (BlueButton(Tr("Reset FOV to gameplay FOV"))) {
        g_photoValues.fov = PhotoGameplayFov();
        PhotoApplyHubConfiguration();
    }
    RowSliderInt(Tr("Roll / tilt (degrees)"), &g_photoValues.roll, -90, 90,
                 "%d", "live");
    if (BlueButton(Tr("Reset roll to level"))) {
        g_photoValues.roll = 0;
        PhotoApplyHubConfiguration();
    }
    Hint(Tr("Captures are saved as PNG in Pictures\\Enslaved Enhanced without "
            "the grid or overlay."));

    SectionHeader(Tr("Camera"));
    RowSliderInt(Tr("Movement speed %"), &g_photoValues.moveSpeed, 25, 400,
                 "%d%%", "live");
    if (g_photoActive) {
        Notice(Tr("Photo Mode is active."), ImVec4(0.62f, 0.90f, 0.66f, 1.0f));
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
}

void DrawAudioPage() {
    const float s = g_uiScale;
    SectionHeader(Tr("Mono downmix"));
    bool mono = g_audioValues.mono != 0;
    if (RowCheckbox(Tr("Mono downmix"), &mono, "live")) {
        g_audioValues.mono = mono ? 1 : 0;
    }
    Hint(Tr("Folds every output channel into one mono signal on all channels, "
            "for single-sided hearing or mono speakers. Applied at the "
            "DirectSound output buffer in audio.asi; off leaves the mix as "
            "authored."));

    ImGui::Dummy(ImVec2(0.0f, 6.0f * s));
    SectionHeader(Tr("Subtitles"));
    RowSliderInt(Tr("Text size %"), &g_values.subtitleScale, 50, 300, "%d%%", "live");
    Hint(Tr("Scales dialogue and cutscene subtitles live. 130% matches the console."));
    RowSliderInt(Tr("Backing box %"), &g_values.subtitleBoxOpacity, 0, 100, "%d%%", "live");
    RowSliderInt(Tr("Horizontal shift %"), &g_values.subtitleOffsetX, -25, 25, "%d%%", "live");
    RowSliderInt(Tr("Vertical shift %"), &g_values.subtitleOffsetY, -25, 25, "%d%%", "live");
    RowSliderInt(Tr("Side safe margin %"), &g_values.subtitleSafeMarginX, 0, 25, "%d%%", "live");
    Hint(Tr("Shift and safe margin move every subtitle and its box; safe margin keeps lines inside the screen edges (for 16:10, 21:9 and 2:1)."));
    ResolveSubtitleFont();
    if (g_subtitleFontGet && g_subtitleFontSet) {
        int choice = g_subtitleFontGet() == 0 ? 1 : 0;
        const char* fonts[] = { Tr("Game default"), "Eurostile" };
        if (RowCombo(Tr("Font"), &choice, fonts, 2, "")) {
            if (!g_subtitleFontSet(choice == 0 ? 1 : 0)) {
                Hint(Tr("Could not save the font choice; see the log."));
            }
        }
        Hint(Tr("Applies on the next launch; the size is live."));
    } else {
        Hint(Tr("Font choice: hudscale not ready yet."));
    }
    ImGui::Dummy(ImVec2(0.0f, 5.0f * s));
    if (BlueButton(Tr("Reset subtitles to defaults"))) {
        g_values.subtitleScale = 130;
        g_values.captionDX = 0;
        g_values.subtitleBoxOpacity = 0;
        g_values.subtitleOffsetX = 0;
        g_values.subtitleOffsetY = 0;
        g_values.subtitleSafeMarginX = 0;
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
}

void DrawComfortPage() {
    const float s = g_uiScale;
    SectionHeader(Tr("Motion"));
    RowSliderInt(Tr("Screen shake %"), &g_comfortValues.screenShake, 0, 100,
                 "%d%%", "live");
    RowSliderInt(Tr("Camera bob %"), &g_comfortValues.cameraBob, 0, 100,
                 "%d%%", "live");
    RowSliderInt(Tr("Speed FOV %"), &g_comfortValues.speedFov, 0, 100,
                 "%d%%", "live");
    Hint(Tr("100% is the authored camera motion. Screen shake scales combat and "
            "scripted shakes, Camera bob scales walking sway, Speed FOV scales "
            "the sprint/boost field-of-view widening (base FOV and cutscene "
            "zooms are untouched)."));

    ImGui::Dummy(ImVec2(0.0f, 6.0f * s));
    SectionHeader(Tr("Flashing and colour"));
    bool flashing = g_comfortValues.flashing != 0;
    if (RowCheckbox(Tr("Flashing / strobe reduction"), &flashing, "live")) {
        g_comfortValues.flashing = flashing ? 1 : 0;
    }
    Hint(Tr("Zeroes the pulsing pain/hit full-screen overlay (mi_painDamage). "
            "Explosion, muzzle and world-light flashes are asset-driven and "
            "stay as authored."));
    const char* presets[] = { Tr("Off"), Tr("Deuteranopia"), Tr("Protanopia"),
                              Tr("Tritanopia") };
    int preset = g_comfortValues.colourblind;
    if (RowCombo(Tr("Colour-blind HUD tint"), &preset, presets, 4, "live")) {
        g_comfortValues.colourblind = preset;
    }
    Hint(Tr("Hue-rotates the HUD and hologram overlay while keeping white and "
            "grey text unchanged (D3D10 renderer). Menus drawn on the same "
            "overlay are tinted too; the F10 panel is not."));
    ImGui::Dummy(ImVec2(0.0f, 4.0f * s));
}

void DrawMainPanel() {
    const float s = g_uiScale;
    ImGuiIO& io = ImGui::GetIO();
    static int activeCategory = 0;
    const char* const categories[] = { Tr("HUD"), Tr("Display"),
                                       Tr("Visuals"), Tr("Controls"),
                                       Tr("Audio"), Tr("Comfort"), Tr("Photo"),
                                       Tr("Panel") };
    const int categoryCount =
        (int)(sizeof(categories) / sizeof(categories[0]));
    const ImVec2 display = io.DisplaySize;
    float winW = 820.0f * s;
    /* Every page (including Controls, which carries mouse-in-menus, raw
       mouse, stick tuning, glyphs, walk toggle and rebinding) uses the same
       panel height; its content child scrolls with the scrollbar / wheel. */
    float winH = 540.0f * s;
    const float margin = 12.0f * s;
    if (winW > display.x - margin * 2.0f) {
        winW = display.x - margin * 2.0f;
    }
    if (winH > display.y - margin * 2.0f) {
        winH = display.y - margin * 2.0f;
    }
    if (winW < 320.0f * s) {
        winW = 320.0f * s;
    }
    if (winH < 220.0f * s) {
        winH = 220.0f * s;
    }
    if (!g_panelPosInit) {
        g_panelPos = ImVec2((display.x - winW) * 0.5f, (display.y - winH) * 0.5f);
        g_panelPosInit = true;
    }
    if (g_panelPos.x < 0.0f) {
        g_panelPos.x = 0.0f;
    }
    if (g_panelPos.y < 0.0f) {
        g_panelPos.y = 0.0f;
    }
    if (g_panelPos.x + winW > display.x) {
        g_panelPos.x = display.x - winW;
    }
    if (g_panelPos.y + winH > display.y) {
        g_panelPos.y = display.y - winH;
    }

    ImGui::SetNextWindowPos(g_panelPos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const float opacity = g_settings.opacity;
    ImGui::PushStyleColor(ImGuiCol_WindowBg,
                          ImVec4(0.035f, 0.055f, 0.094f, opacity));
    ImGui::PushStyleColor(ImGuiCol_Border, kBorderColor);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus;
    const bool open = ImGui::Begin("##enhanced_panel", NULL, flags);
    const ImVec2 wp = ImGui::GetWindowPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float titleH = 34.0f * s;
    const float barH = 32.0f * s;
    const float sideW = 190.0f * s;
    if (open) {
        const bool padNav =
            (io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) != 0 &&
            (io.BackendFlags & ImGuiBackendFlags_HasGamepad) != 0;
        const bool canSwitchPage =
            !ImGui::IsAnyItemActive() &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId |
                                        ImGuiPopupFlags_AnyPopupLevel);
        if (padNav && canSwitchPage) {
            /* L3+R3 is the panel open/close chord; a single bumper (LB/RB)
               switches pages only while the other one is up. */
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) &&
                !ImGui::IsKeyDown(ImGuiKey_GamepadR1)) {
                activeCategory = (activeCategory + categoryCount - 1) % categoryCount;
                g_focusContentFirst = true;
                g_focusShowCursor = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) &&
                !ImGui::IsKeyDown(ImGuiKey_GamepadL1)) {
                activeCategory = (activeCategory + 1) % categoryCount;
                g_focusContentFirst = true;
                g_focusShowCursor = true;
            }
        }
        const float chromeA = opacity < 0.98f ? opacity : 0.98f;
        dl->AddRectFilled(ImVec2(wp.x + 1.0f, wp.y + 1.0f),
                          ImVec2(wp.x + winW - 1.0f, wp.y + titleH),
                          Col(0.050f, 0.082f, 0.135f, chromeA));
        dl->AddLine(ImVec2(wp.x + 1.0f, wp.y + titleH),
                    ImVec2(wp.x + winW - 1.0f, wp.y + titleH),
                    Col(0.17f, 0.35f, 0.60f, 0.95f), 1.0f * s);
        dl->AddRectFilled(ImVec2(wp.x + 1.0f, wp.y + titleH + 1.0f),
                          ImVec2(wp.x + winW - 1.0f, wp.y + titleH + barH),
                          Col(0.030f, 0.050f, 0.086f, chromeA));
        dl->AddLine(ImVec2(wp.x + 1.0f, wp.y + titleH + barH),
                    ImVec2(wp.x + winW - 1.0f, wp.y + titleH + barH),
                    Col(0.17f, 0.35f, 0.60f, 0.95f), 1.0f * s);
        const float bodyY = wp.y + titleH + barH + 1.0f;
        const float bodyH = winH - titleH - barH - 3.0f;
        dl->AddRectFilled(ImVec2(wp.x + 1.0f, bodyY),
                          ImVec2(wp.x + sideW, bodyY + bodyH),
                          Col(0.025f, 0.042f, 0.074f, chromeA));
        dl->AddLine(ImVec2(wp.x + sideW, bodyY),
                    ImVec2(wp.x + sideW, bodyY + bodyH),
                    Col(0.17f, 0.35f, 0.60f, 0.95f), 1.0f * s);

        const char* title = Tr("Enslaved Enhanced Settings");
        const ImVec2 titleSize = ImGui::CalcTextSize(title);
        dl->AddText(ImVec2(wp.x + 14.0f * s,
                           wp.y + (titleH - titleSize.y) * 0.5f),
                    Col(0.90f, 0.94f, 0.99f, 1.0f), title);

        const float closeBox = 22.0f * s;
        const ImVec2 cmin(wp.x + winW - 12.0f * s - closeBox,
                          wp.y + (titleH - closeBox) * 0.5f);
        ImGui::SetCursorScreenPos(cmin);
        ImGui::PushID("##close_square");
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        const bool closeClicked =
            ImGui::InvisibleButton("##x", ImVec2(closeBox, closeBox));
        const bool closeHover = ImGui::IsItemHovered();
        ImGui::PopItemFlag();
        ImGui::PopID();
        dl->AddRectFilled(cmin, ImVec2(cmin.x + closeBox, cmin.y + closeBox),
                          closeHover ? Col(0.18f, 0.42f, 0.72f, 0.95f)
                                     : Col(0.08f, 0.17f, 0.30f, 0.80f));
        dl->AddRect(cmin, ImVec2(cmin.x + closeBox, cmin.y + closeBox),
                    Col(0.25f, 0.50f, 0.80f, 0.95f), 0.0f, 0, 1.0f * s);
        const float xpad = 6.0f * s;
        const ImU32 xcol = Col(0.90f, 0.94f, 0.99f, 1.0f);
        dl->AddLine(ImVec2(cmin.x + xpad, cmin.y + xpad),
                    ImVec2(cmin.x + closeBox - xpad, cmin.y + closeBox - xpad),
                    xcol, 1.6f * s);
        dl->AddLine(ImVec2(cmin.x + closeBox - xpad, cmin.y + xpad),
                    ImVec2(cmin.x + xpad, cmin.y + closeBox - xpad),
                    xcol, 1.6f * s);
        if (closeClicked) {
            ApplyPanelOpen(false);
        }

        ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y));
        ImGui::PushID("##title_drag_area");
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::InvisibleButton("##drag",
                               ImVec2(winW - closeBox - 24.0f * s, titleH));
        if (ImGui::IsItemActive() &&
            (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
            g_panelPos = ImVec2(g_panelPos.x + io.MouseDelta.x,
                                g_panelPos.y + io.MouseDelta.y);
            ImGui::SetWindowPos(g_panelPos);
        }
        ImGui::PopItemFlag();
        ImGui::PopID();

        const ImVec2 barOrigin(wp.x, wp.y + titleH);
        const float opSliderW = 120.0f * s;
        const float opSliderH = 20.0f * s;
        ImGui::SetCursorScreenPos(
            ImVec2(barOrigin.x + 14.0f * s,
                   barOrigin.y + (barH - opSliderH) * 0.5f));
        ImGui::SetNextItemWidth(opSliderW);
        ImGui::PushID("##toolbar_opacity");
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ImGui::SliderFloat("##op", &g_settings.opacity, 0.35f, 1.0f,
                               "%.2f")) {
            WriteIniFloat("Panel", "Opacity", g_settings.opacity, g_iniPath,
                          "hudgui.ini", "%.2f");
        }
        ImGui::PopItemFlag();
        ImGui::PopID();
        const ImVec2 opItemMin = ImGui::GetItemRectMin();
        const ImVec2 opItemMax = ImGui::GetItemRectMax();
        dl->AddText(ImVec2(opItemMax.x + 8.0f * s,
                           opItemMin.y +
                               (opItemMax.y - opItemMin.y -
                                ImGui::GetTextLineHeight()) *
                                   0.5f),
                    Col(0.70f, 0.80f, 0.93f, 1.0f), Tr("Opacity"));

        const float closeH = 22.0f * s;
        const char* closeLabelBase = Tr("Close");
        float closeW = 60.0f * s;
        {
            const float closeTextW = ImGui::CalcTextSize(closeLabelBase).x;
            if (closeTextW + 18.0f * s > closeW) {
                closeW = closeTextW + 18.0f * s;
            }
        }
        const char* closeHint = Tr("F10 / Esc closes");
        const ImVec2 chSize = ImGui::CalcTextSize(closeHint);
        const float closeBtnX = wp.x + winW - 14.0f * s - closeW;
        dl->AddText(ImVec2(closeBtnX - 12.0f * s - chSize.x,
                           barOrigin.y + (barH - chSize.y) * 0.5f),
                    Col(0.60f, 0.71f, 0.85f, 1.0f), closeHint);
        ImGui::SetCursorScreenPos(
            ImVec2(closeBtnX, barOrigin.y + (barH - closeH) * 0.5f));
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        char closeLabel[80];
        _snprintf_s(closeLabel, sizeof(closeLabel), _TRUNCATE, "%s##top",
                    closeLabelBase);
        if (BlueButton(closeLabel, ImVec2(closeW, closeH))) {
            ApplyPanelOpen(false);
        }
        ImGui::PopItemFlag();

        const float catH = 30.0f * s;
        const float catGap = 4.0f * s;
        float catY = bodyY + 10.0f * s;
        for (int i = 0; i < categoryCount; ++i) {
            const ImVec2 p(wp.x + 8.0f * s, catY);
            const ImVec2 sz(sideW - 16.0f * s, catH);
            ImGui::SetCursorScreenPos(p);
            ImGui::PushID(i);
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            const bool clicked = ImGui::InvisibleButton("##cat", sz);
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopItemFlag();
            ImGui::PopID();
            if (activeCategory == i) {
                dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y),
                                  Col(0.11f, 0.36f, 0.66f, 0.95f));
            } else if (hovered) {
                dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y),
                                  Col(0.08f, 0.24f, 0.44f, 0.80f));
            }
            const ImVec2 ts = ImGui::CalcTextSize(categories[i]);
            const ImU32 tc =
                activeCategory == i
                    ? Col(0.95f, 0.97f, 1.0f, 1.0f)
                    : (hovered ? Col(0.88f, 0.92f, 0.97f, 1.0f)
                               : Col(0.68f, 0.78f, 0.90f, 1.0f));
            dl->AddText(ImVec2(p.x + 12.0f * s, p.y + (catH - ts.y) * 0.5f),
                        tc, categories[i]);
            if (clicked && activeCategory != i) {
                activeCategory = i;
                g_focusContentFirst = true;
                g_focusShowCursor = false;
            }
            catY += catH + catGap;
        }

        ImGui::SetCursorScreenPos(ImVec2(wp.x + sideW + 1.0f, bodyY));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                            ImVec2(24.0f * s, 12.0f * s));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        /* ImGui only honours WindowPadding on a borderless child when
           AlwaysUseWindowPadding is passed; without it the child forces the
           horizontal padding to zero and the page text touches the sidebar. */
        if (g_focusContentFirst) {
            /* The content child is shared by every tab; start each page
               (and every panel open) at the top of its scroll range. */
            ImGui::SetNextWindowScroll(ImVec2(0.0f, 0.0f));
        }
        ImGui::BeginChild("##content", ImVec2(winW - sideW - 2.0f, bodyH),
                          ImGuiChildFlags_AlwaysUseWindowPadding);
        if (g_focusContentFirst) {
            g_focusContentFirst = false;
            /* Put keyboard/gamepad focus inside the page and initialise it on
               the first item. SetKeyboardFocusHere() would activate an
               inputable first item (the Panel page starts with a slider) and
               open text entry, so use a plain navigation-init request. */
            ImGuiWindow* child = ImGui::GetCurrentWindow();
            ImGui::FocusWindow(child);
            ImGui::NavInitWindow(child, true);
            if (g_focusShowCursor) {
                ImGui::SetNavCursorVisible(true);
            }
            g_focusShowCursor = false;
        }
        switch (activeCategory) {
            case 0:
                DrawHudPage();
                break;
            case 1:
                DrawDisplayPage();
                break;
            case 2:
                DrawVisualsPage();
                break;
            case 3:
                DrawControlsPage();
                break;
            case 4:
                DrawAudioPage();
                break;
            case 5:
                DrawComfortPage();
                break;
            case 6:
                DrawPhotoPage();
                break;
            default:
                DrawPanelPage();
                break;
        }
        if (g_iniWriteError &&
            GetTickCount() - g_iniWriteErrorTick < 8000) {
            char writeError[256];
            TrFormat(writeError, (int)sizeof(writeError),
                     "Could not save %s. Check that the file is not "
                     "read-only or locked.",
                     g_iniWriteErrorFile[0] ? g_iniWriteErrorFile
                                            : "the INI file");
            Notice(writeError, ImVec4(0.96f, 0.62f, 0.42f, 1.0f));
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        const ImVec2 br(wp.x + winW - 2.0f, wp.y + winH - 2.0f);
        const float gsz = 10.0f * s;
        dl->AddTriangleFilled(ImVec2(br.x, br.y - gsz),
                              ImVec2(br.x - gsz, br.y), br,
                              Col(0.24f, 0.56f, 0.92f, 0.95f));
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
}

void DrawPanel() {
    const bool padCancel = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    /* Esc / Start cancel a popup or bind capture first; only a second press
       (when no popup is open) closes the panel. */
    const bool popupOpen =
        ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId |
                                   ImGuiPopupFlags_AnyPopupLevel) ||
        g_bindCaptureRow >= 0;
    if (g_open && ((ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !popupOpen) ||
                   (ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false) && !popupOpen) ||
                   (padCancel && !g_hadActiveOrPopup))) {
        ApplyPanelOpen(false);
    }
    if (g_open || g_settings.statsAlways) {
        DrawStatsBox();
    }
    if (g_open) {
        DrawMainPanel();
    }

    /* While the panel stays open the plugins pick these ini edits up on their
       own timers; Flush* is throttled to 120 ms and is a no-op when nothing
       changed. Force the last drag out when the panel closes. */
    FlushHudValues(!g_open);
    FlushDisplayValues(false);
    FlushVisualValues(!g_open);
    FlushFrameValues(!g_open);
    FlushInputValues(!g_open);
    FlushPhotoValues(!g_open);
    FlushAudioValues(!g_open);
    FlushComfortValues(!g_open);
}

/* Mouse messages carry window-client pixels; the overlay is laid out in
   backbuffer pixels (Present sets io.DisplaySize from the swap chain). ImGui
   1.93 turns queued Win32 events into io.MousePos inside ImGui::NewFrame, so
   writing io.MousePos in Present is overwritten. Scale the message before the
   backend queues it instead: click position, delta and drag origin then all
   stay in the same coordinate space. */
bool OverlayMouseScale(float* scaleX, float* scaleY) {
    if (!scaleX || !scaleY || g_panelWindowWidth == 0 ||
        g_panelWindowHeight == 0 || g_panelBackbufferWidth == 0 ||
        g_panelBackbufferHeight == 0) {
        return false;
    }
    *scaleX = (float)g_panelBackbufferWidth / (float)g_panelWindowWidth;
    *scaleY = (float)g_panelBackbufferHeight / (float)g_panelWindowHeight;
    return *scaleX != 1.0f || *scaleY != 1.0f;
}

void ScaleMouseLParam(LPARAM* lParam) {
    float scaleX = 1.0f, scaleY = 1.0f;
    if (!lParam || !OverlayMouseScale(&scaleX, &scaleY)) {
        return;
    }
    POINT position = { GET_X_LPARAM(*lParam), GET_Y_LPARAM(*lParam) };
    position.x = (LONG)(position.x * scaleX + 0.5f);
    position.y = (LONG)(position.y * scaleY + 0.5f);
    *lParam = MAKELPARAM(position.x, position.y);
}

LRESULT CALLBACK PanelWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_imguiReady && msg == WM_DEVICECHANGE) {
        /* Keep ImGui's gamepad availability check alive even while the panel
           is closed, so a controller connected after launch is picked up. */
        ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
    } else if (g_open && g_imguiReady) {
        if (msg == WM_MOUSEMOVE) {
            ScaleMouseLParam(&lParam);
        }
        if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
            return 1;
        }
        /* Swallow the input messages as well: the panel owns the keyboard and
           mouse while it is open, and letting these through lets the game
           navigate its menus behind it. */
        switch (msg) {
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        case WM_CHAR: case WM_SYSCHAR:
        case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MBUTTONDOWN:
        case WM_MBUTTONUP: case WM_MOUSEWHEEL: case WM_LBUTTONDBLCLK:
            return 0;
        default:
            break;
        }
    }
    return g_originalProc
               ? CallWindowProcW(g_originalProc, hwnd, msg, wParam, lParam)
               : DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ApplyPanelOpen(bool open) {
    if (g_open == open) {
        return;
    }
    if (!open) {
        FlushHudValues(true);   /* do not lose the last drag */
        FlushDisplayValues(true);
        FlushVisualValues(true);
        FlushFrameValues(true);
        FlushInputValues(true);
        FlushPhotoValues(true);
        FlushAudioValues(true);
        FlushComfortValues(true);
    }
    g_open = open;
    SetPanelInputBlock(open);
    SetCursorVisible(!open);
    Log(EE_LEVEL_INFO, "hudgui: panel %s", open ? "opened" : "closed");
    if (open) {
        g_displaySaveNote[0] = '\0';
        LoadHudValues();
        LoadDisplayValues();
        LoadFrameValues();
        LoadVisualValues();
        LoadInputValues();
        LoadPhotoValues();
        g_focusContentFirst = true;
        g_focusShowCursor = true;
        /* ImGui's Win32 backend samples the cursor only until its first
           WM_MOUSEMOVE. Give it one now, scaled by the window procedure,
           so the cursor is aligned on the first frame the panel is
           visible even if the pointer has not moved yet. */
        if (g_window) {
            POINT position = { 0, 0 };
            if (GetCursorPos(&position) &&
                ScreenToClient(g_window, &position)) {
                LPARAM message = MAKELPARAM(position.x, position.y);
                ScaleMouseLParam(&message);
                ImGui_ImplWin32_WndProcHandler(g_window, WM_MOUSEMOVE,
                                               0, message);
            }
        }
    }
}

/* Draw the panel pointer directly into the back buffer after ImGui. This
   guarantees it is above the translucent panel on every backend (including
   Proton/Wine on the Steam Deck) instead of relying on the OS/software
   cursor layer. A full state block captures and restores the game's device
   state so drawing the overlay neither leaks fixed-function state nor breaks
   the game's MSAA/render settings. */
void DrawPanelCursor(IDirect3DDevice9* device, const ImVec2& pos, float scale) {
    if (!device) {
        return;
    }
    IDirect3DStateBlock9* block = NULL;
    if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &block)) || !block) {
        return;
    }
    if (FAILED(block->Capture())) {
        block->Release();
        return;
    }
    struct CursorVertex {
        float x, y, z, rhw;
        D3DCOLOR color;
    };
    /* Local arrow silhouette: a head triangle plus a small tail quad. */
    static const float head[3][2] = {
        { 0.0f, 0.0f }, { 0.0f, 16.0f }, { 10.5f, 10.8f }
    };
    static const float tail[4][2] = {
        { 3.8f, 11.4f }, { 6.9f, 17.8f }, { 9.8f, 16.6f }, { 6.7f, 10.3f }
    };
    const ImGuiIO& io = ImGui::GetIO();
    D3DVIEWPORT9 vp;
    vp.X = 0;
    vp.Y = 0;
    vp.Width = (DWORD)(io.DisplaySize.x > 1.0f ? io.DisplaySize.x : 1.0f);
    vp.Height = (DWORD)(io.DisplaySize.y > 1.0f ? io.DisplaySize.y : 1.0f);
    vp.MinZ = 0.0f;
    vp.MaxZ = 1.0f;
    device->SetViewport(&vp);
    device->SetVertexShader(NULL);
    device->SetPixelShader(NULL);
    device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    device->SetTexture(0, NULL);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    device->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    device->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    device->SetRenderState(D3DRS_CLIPPING, FALSE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE,
                           D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                               D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
    device->SetStreamSource(0, NULL, 0, 0);
    device->SetIndices(NULL);
    auto emit = [&](float ox, float oy, D3DCOLOR color) {
        CursorVertex v[9];
        const float baseX = pos.x - 0.5f + ox;
        const float baseY = pos.y - 0.5f + oy;
        for (int i = 0; i < 3; ++i) {
            v[i].x = baseX + head[i][0] * scale;
            v[i].y = baseY + head[i][1] * scale;
            v[i].z = 0.5f;
            v[i].rhw = 1.0f;
            v[i].color = color;
        }
        const int order[6] = { 0, 1, 2, 0, 2, 3 };
        for (int i = 0; i < 6; ++i) {
            const int k = order[i];
            v[3 + i].x = baseX + tail[k][0] * scale;
            v[3 + i].y = baseY + tail[k][1] * scale;
            v[3 + i].z = 0.5f;
            v[3 + i].rhw = 1.0f;
            v[3 + i].color = color;
        }
        device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 3, v, sizeof(CursorVertex));
    };
    emit(1.5f * scale, 1.5f * scale, D3DCOLOR_ARGB(150, 0, 0, 0));
    emit(0.0f, 0.0f, D3DCOLOR_ARGB(255, 248, 250, 252));
    block->Apply();
    block->Release();
}

/* ---- D3D10 panel backend ---------------------------------------------------
   The native D3D10 renderer draws through ID3D10Device and a DXGI swap chain,
   which the D3D9 ImGui backend cannot touch. This backend renders ImGui's draw
   data with precompiled SM4 shaders (hudgui_d3d10_shaders.inc; nothing is
   compiled at runtime), a dynamic vertex/index buffer, one linear-clamp
   sampler and the usual alpha blend. Every device state it changes is saved
   and restored because the engine's D3D10 RHI caches its own state between
   passes. display.asi calls EEHudGuiRender10 from its D3D10 Present detour,
   after the HUD overlay composite and before the real Present, so the panel
   always draws on top of the frame. */
#include "hudgui_d3d10_shaders.inc"

struct ImGui10Texture {
    ID3D10Texture2D* texture;
    ID3D10ShaderResourceView* srv;
};

bool g_imgui10Ready = false;
ID3D10VertexShader* g_imgui10VS = NULL;
ID3D10PixelShader* g_imgui10PS = NULL;
ID3D10InputLayout* g_imgui10IL = NULL;
ID3D10Buffer* g_imgui10VB = NULL;
UINT g_imgui10VBSize = 0;
ID3D10Buffer* g_imgui10IB = NULL;
UINT g_imgui10IBSize = 0;
ID3D10Buffer* g_imgui10CB = NULL;
ID3D10BlendState* g_imgui10Blend = NULL;
ID3D10RasterizerState* g_imgui10Raster = NULL;
ID3D10DepthStencilState* g_imgui10Depth = NULL;
ID3D10SamplerState* g_imgui10Sampler = NULL;
IDXGISwapChain* g_imgui10RtvSwapChain = NULL;
ID3D10Texture2D* g_imgui10RtvBackBuffer = NULL;
ID3D10RenderTargetView* g_imgui10Rtv = NULL;

void ReleaseImGui10RtvCache() {
    if (g_imgui10Rtv) {
        g_imgui10Rtv->Release();
        g_imgui10Rtv = NULL;
    }
    if (g_imgui10RtvBackBuffer) {
        g_imgui10RtvBackBuffer->Release();
        g_imgui10RtvBackBuffer = NULL;
    }
    g_imgui10RtvSwapChain = NULL;
}

bool InitD3D10ImGuiRenderer(ID3D10Device* device) {
    if (!device) {
        return false;
    }
    if (FAILED(device->CreateVertexShader(kHudGuiD3D10VS,
                                          sizeof(kHudGuiD3D10VS),
                                          &g_imgui10VS))) {
        return false;
    }
    if (FAILED(device->CreatePixelShader(kHudGuiD3D10PS,
                                         sizeof(kHudGuiD3D10PS),
                                         &g_imgui10PS))) {
        return false;
    }
    const D3D10_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0,
          D3D10_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8,
          D3D10_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16,
          D3D10_INPUT_PER_VERTEX_DATA, 0 },
    };
    if (FAILED(device->CreateInputLayout(layout, 3, kHudGuiD3D10VS,
                                         sizeof(kHudGuiD3D10VS),
                                         &g_imgui10IL))) {
        return false;
    }
    D3D10_BUFFER_DESC cb;
    ZeroMemory(&cb, sizeof(cb));
    cb.ByteWidth = 64;
    cb.Usage = D3D10_USAGE_DEFAULT;
    cb.BindFlags = D3D10_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&cb, NULL, &g_imgui10CB))) {
        return false;
    }
    D3D10_BLEND_DESC blend;
    ZeroMemory(&blend, sizeof(blend));
    blend.BlendEnable[0] = TRUE;
    blend.SrcBlend = D3D10_BLEND_SRC_ALPHA;
    blend.DestBlend = D3D10_BLEND_INV_SRC_ALPHA;
    blend.BlendOp = D3D10_BLEND_OP_ADD;
    blend.SrcBlendAlpha = D3D10_BLEND_ONE;
    blend.DestBlendAlpha = D3D10_BLEND_INV_SRC_ALPHA;
    blend.BlendOpAlpha = D3D10_BLEND_OP_ADD;
    blend.RenderTargetWriteMask[0] = D3D10_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBlendState(&blend, &g_imgui10Blend))) {
        return false;
    }
    D3D10_RASTERIZER_DESC raster;
    ZeroMemory(&raster, sizeof(raster));
    raster.FillMode = D3D10_FILL_SOLID;
    raster.CullMode = D3D10_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    raster.ScissorEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&raster, &g_imgui10Raster))) {
        return false;
    }
    D3D10_DEPTH_STENCIL_DESC depth;
    ZeroMemory(&depth, sizeof(depth));
    depth.DepthEnable = FALSE;
    depth.DepthWriteMask = D3D10_DEPTH_WRITE_MASK_ZERO;
    depth.DepthFunc = D3D10_COMPARISON_ALWAYS;
    depth.StencilEnable = FALSE;
    if (FAILED(device->CreateDepthStencilState(&depth, &g_imgui10Depth))) {
        return false;
    }
    D3D10_SAMPLER_DESC sampler;
    ZeroMemory(&sampler, sizeof(sampler));
    sampler.Filter = D3D10_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D10_TEXTURE_ADDRESS_CLAMP;
    sampler.AddressV = D3D10_TEXTURE_ADDRESS_CLAMP;
    sampler.AddressW = D3D10_TEXTURE_ADDRESS_CLAMP;
    sampler.ComparisonFunc = D3D10_COMPARISON_NEVER;
    sampler.MaxAnisotropy = 1;
    sampler.MinLOD = -FLT_MAX;
    sampler.MaxLOD = FLT_MAX;
    if (FAILED(device->CreateSamplerState(&sampler, &g_imgui10Sampler))) {
        return false;
    }
    ImGuiIO& io = ImGui::GetIO();
    io.BackendRendererName = "hudgui_d3d10";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    platformIo.Renderer_TextureMaxWidth = 4096;
    platformIo.Renderer_TextureMaxHeight = 4096;
    g_imgui10Ready = true;
    return true;
}

bool UploadImGui10Texture(ImTextureData* tex) {
    if (!tex || !tex->BackendUserData) {
        return false;
    }
    ImGui10Texture* wrapper = (ImGui10Texture*)tex->BackendUserData;
    D3D10_MAPPED_TEXTURE2D mapped;
    ZeroMemory(&mapped, sizeof(mapped));
    if (FAILED(wrapper->texture->Map(0, D3D10_MAP_WRITE_DISCARD, 0, &mapped))) {
        return false;
    }
    const unsigned char* src = (const unsigned char*)tex->GetPixels();
    const unsigned rowBytes = (unsigned)tex->Width * 4u;
    for (int y = 0; y < tex->Height; ++y) {
        memcpy((unsigned char*)mapped.pData + (size_t)y * mapped.RowPitch,
               src + (size_t)y * rowBytes, rowBytes);
    }
    wrapper->texture->Unmap(0);
    return true;
}

void UpdateImGui10Texture(ImTextureData* tex) {
    if (!tex || !g_device10) {
        return;
    }
    if (tex->Status == ImTextureStatus_WantCreate) {
        D3D10_TEXTURE2D_DESC desc;
        ZeroMemory(&desc, sizeof(desc));
        desc.Width = (UINT)tex->Width;
        desc.Height = (UINT)tex->Height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D10_USAGE_DYNAMIC;
        desc.BindFlags = D3D10_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = D3D10_CPU_ACCESS_WRITE;
        ImGui10Texture* wrapper = new ImGui10Texture();
        wrapper->texture = NULL;
        wrapper->srv = NULL;
        if (FAILED(g_device10->CreateTexture2D(&desc, NULL, &wrapper->texture)) ||
            !wrapper->texture ||
            FAILED(g_device10->CreateShaderResourceView(wrapper->texture, NULL,
                                                        &wrapper->srv)) ||
            !wrapper->srv) {
            if (wrapper->texture) {
                wrapper->texture->Release();
            }
            delete wrapper;
            tex->SetStatus(ImTextureStatus_Destroyed);
            return;
        }
        tex->BackendUserData = wrapper;
        tex->SetTexID((ImTextureID)(intptr_t)wrapper->srv);
        UploadImGui10Texture(tex);
        tex->SetStatus(ImTextureStatus_OK);
    } else if (tex->Status == ImTextureStatus_WantUpdates) {
        UploadImGui10Texture(tex);
        tex->SetStatus(ImTextureStatus_OK);
    } else if (tex->Status == ImTextureStatus_WantDestroy) {
        ImGui10Texture* wrapper = (ImGui10Texture*)tex->BackendUserData;
        if (wrapper) {
            if (wrapper->srv) {
                wrapper->srv->Release();
            }
            if (wrapper->texture) {
                wrapper->texture->Release();
            }
            delete wrapper;
            tex->BackendUserData = NULL;
        }
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
}

bool EnsureImGui10Buffers(ImDrawData* draw_data) {
    const UINT needVtx = (UINT)(draw_data->TotalVtxCount + 5000);
    const UINT needIdx = (UINT)(draw_data->TotalIdxCount + 10000);
    if (!g_imgui10VB || g_imgui10VBSize < (UINT)draw_data->TotalVtxCount) {
        if (g_imgui10VB) {
            g_imgui10VB->Release();
            g_imgui10VB = NULL;
        }
        D3D10_BUFFER_DESC desc;
        ZeroMemory(&desc, sizeof(desc));
        desc.ByteWidth = needVtx * (UINT)sizeof(ImDrawVert);
        desc.Usage = D3D10_USAGE_DYNAMIC;
        desc.BindFlags = D3D10_BIND_VERTEX_BUFFER;
        desc.CPUAccessFlags = D3D10_CPU_ACCESS_WRITE;
        if (FAILED(g_device10->CreateBuffer(&desc, NULL, &g_imgui10VB))) {
            g_imgui10VB = NULL;
            return false;
        }
        g_imgui10VBSize = needVtx;
    }
    if (!g_imgui10IB || g_imgui10IBSize < (UINT)draw_data->TotalIdxCount) {
        if (g_imgui10IB) {
            g_imgui10IB->Release();
            g_imgui10IB = NULL;
        }
        D3D10_BUFFER_DESC desc;
        ZeroMemory(&desc, sizeof(desc));
        desc.ByteWidth = needIdx * (UINT)sizeof(ImDrawIdx);
        desc.Usage = D3D10_USAGE_DYNAMIC;
        desc.BindFlags = D3D10_BIND_INDEX_BUFFER;
        desc.CPUAccessFlags = D3D10_CPU_ACCESS_WRITE;
        if (FAILED(g_device10->CreateBuffer(&desc, NULL, &g_imgui10IB))) {
            g_imgui10IB = NULL;
            return false;
        }
        g_imgui10IBSize = needIdx;
    }
    return true;
}

void RenderImGui10(IDXGISwapChain* swapChain, ImDrawData* draw_data) {
    if (!draw_data || !g_device10 || !g_imgui10Ready || !swapChain) {
        return;
    }
    if (draw_data->DisplaySize.x <= 0.0f || draw_data->DisplaySize.y <= 0.0f ||
        draw_data->TotalVtxCount <= 0 || draw_data->TotalIdxCount <= 0) {
        return;
    }
    if (draw_data->Textures) {
        for (ImTextureData* tex : *draw_data->Textures) {
            if (tex->Status != ImTextureStatus_OK) {
                UpdateImGui10Texture(tex);
            }
        }
    }
    if (!EnsureImGui10Buffers(draw_data)) {
        return;
    }
    /* Cache the backbuffer RTV: it stayed constant across frames and every
       F10 panel frame used to create and destroy a new view (F-325). */
    ID3D10Texture2D* backBuffer = NULL;
    if (FAILED(swapChain->GetBuffer(0, __uuidof(ID3D10Texture2D),
                                    (void**)&backBuffer)) || !backBuffer) {
        return;
    }
    if (g_imgui10RtvSwapChain != swapChain ||
        g_imgui10RtvBackBuffer != backBuffer) {
        ReleaseImGui10RtvCache();
        const HRESULT rtvResult =
            g_device10->CreateRenderTargetView(backBuffer, NULL, &g_imgui10Rtv);
        if (FAILED(rtvResult) || !g_imgui10Rtv) {
            if (g_imgui10Rtv) {
                g_imgui10Rtv->Release();
                g_imgui10Rtv = NULL;
            }
            backBuffer->Release();
            return;
        }
        g_imgui10RtvSwapChain = swapChain;
        g_imgui10RtvBackBuffer = backBuffer;   /* keeps the GetBuffer ref */
    } else {
        backBuffer->Release();   /* cache already owns a reference */
    }
    ID3D10RenderTargetView* rtv = g_imgui10Rtv;

    void* vbMapped = NULL;
    void* ibMapped = NULL;
    if (FAILED(g_imgui10VB->Map(D3D10_MAP_WRITE_DISCARD, 0, &vbMapped)) ||
        FAILED(g_imgui10IB->Map(D3D10_MAP_WRITE_DISCARD, 0, &ibMapped))) {
        if (vbMapped) {
            g_imgui10VB->Unmap();
        }
        return;
    }
    ImDrawIdx* idxDst = (ImDrawIdx*)ibMapped;
    ImDrawVert* vtxDst = (ImDrawVert*)vbMapped;
    for (const ImDrawList* drawList : draw_data->CmdLists) {
        if (drawList->VtxBuffer.Size > 0) {
            memcpy(vtxDst, drawList->VtxBuffer.Data,
                   (size_t)drawList->VtxBuffer.Size * sizeof(ImDrawVert));
            vtxDst += drawList->VtxBuffer.Size;
        }
        if (drawList->IdxBuffer.Size > 0) {
            memcpy(idxDst, drawList->IdxBuffer.Data,
                   (size_t)drawList->IdxBuffer.Size * sizeof(ImDrawIdx));
            idxDst += drawList->IdxBuffer.Size;
        }
    }
    g_imgui10VB->Unmap();
    g_imgui10IB->Unmap();

    {
        const float L = draw_data->DisplayPos.x;
        const float R = draw_data->DisplayPos.x + draw_data->DisplaySize.x;
        const float T = draw_data->DisplayPos.y;
        const float B = draw_data->DisplayPos.y + draw_data->DisplaySize.y;
        const float matrix[16] = {
            2.0f / (R - L), 0.0f, 0.0f, 0.0f,
            0.0f, 2.0f / (T - B), 0.0f, 0.0f,
            0.0f, 0.0f, 0.5f, 0.0f,
            (L + R) / (L - R), (T + B) / (B - T), 0.5f, 1.0f
        };
        g_device10->UpdateSubresource(g_imgui10CB, 0, NULL, matrix, 0, 0);
    }

    /* Save every state touched below so the engine's cached D3D10 RHI state
       stays valid after the overlay draw. */
    ID3D10RenderTargetView* savedRtv[8] = { NULL };
    ID3D10DepthStencilView* savedDsv = NULL;
    g_device10->OMGetRenderTargets(8, savedRtv, &savedDsv);
    ID3D10BlendState* savedBlend = NULL;
    FLOAT savedBlendFactor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    UINT savedSampleMask = 0xFFFFFFFF;
    g_device10->OMGetBlendState(&savedBlend, savedBlendFactor, &savedSampleMask);
    ID3D10DepthStencilState* savedDepth = NULL;
    UINT savedStencilRef = 0;
    g_device10->OMGetDepthStencilState(&savedDepth, &savedStencilRef);
    ID3D10RasterizerState* savedRaster = NULL;
    g_device10->RSGetState(&savedRaster);
    UINT savedVpCount = 1;
    D3D10_VIEWPORT savedVp;
    ZeroMemory(&savedVp, sizeof(savedVp));
    g_device10->RSGetViewports(&savedVpCount, &savedVp);
    UINT savedScissorCount = 8;
    D3D10_RECT savedScissors[8];
    ZeroMemory(savedScissors, sizeof(savedScissors));
    g_device10->RSGetScissorRects(&savedScissorCount, savedScissors);
    ID3D10InputLayout* savedLayout = NULL;
    g_device10->IAGetInputLayout(&savedLayout);
    ID3D10Buffer* savedVb = NULL;
    UINT savedVbStride = 0;
    UINT savedVbOffset = 0;
    g_device10->IAGetVertexBuffers(0, 1, &savedVb, &savedVbStride, &savedVbOffset);
    ID3D10Buffer* savedIb = NULL;
    DXGI_FORMAT savedIbFormat = DXGI_FORMAT_UNKNOWN;
    UINT savedIbOffset = 0;
    g_device10->IAGetIndexBuffer(&savedIb, &savedIbFormat, &savedIbOffset);
    D3D10_PRIMITIVE_TOPOLOGY savedTopology = D3D10_PRIMITIVE_TOPOLOGY_UNDEFINED;
    g_device10->IAGetPrimitiveTopology(&savedTopology);
    ID3D10VertexShader* savedVs = NULL;
    g_device10->VSGetShader(&savedVs);
    ID3D10Buffer* savedVsCb = NULL;
    g_device10->VSGetConstantBuffers(0, 1, &savedVsCb);
    ID3D10GeometryShader* savedGs = NULL;
    g_device10->GSGetShader(&savedGs);
    ID3D10PixelShader* savedPs = NULL;
    g_device10->PSGetShader(&savedPs);
    ID3D10ShaderResourceView* savedSrv = NULL;
    g_device10->PSGetShaderResources(0, 1, &savedSrv);
    ID3D10SamplerState* savedSampler = NULL;
    g_device10->PSGetSamplers(0, 1, &savedSampler);
    ID3D10Buffer* savedPsCb = NULL;
    g_device10->PSGetConstantBuffers(0, 1, &savedPsCb);

    const UINT viewWidth = (UINT)(draw_data->DisplaySize.x > 1.0f ? draw_data->DisplaySize.x : 1.0f);
    const UINT viewHeight = (UINT)(draw_data->DisplaySize.y > 1.0f ? draw_data->DisplaySize.y : 1.0f);
    D3D10_VIEWPORT vp;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = viewWidth;
    vp.Height = viewHeight;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    g_device10->RSSetViewports(1, &vp);
    D3D10_RECT full = { 0, 0, (LONG)viewWidth, (LONG)viewHeight };
    g_device10->RSSetScissorRects(1, &full);
    g_device10->OMSetRenderTargets(1, &rtv, NULL);
    const FLOAT blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    g_device10->OMSetBlendState(g_imgui10Blend, blendFactor, 0xFFFFFFFF);
    g_device10->OMSetDepthStencilState(g_imgui10Depth, 0);
    g_device10->RSSetState(g_imgui10Raster);
    g_device10->IASetInputLayout(g_imgui10IL);
    const UINT stride = (UINT)sizeof(ImDrawVert);
    const UINT vertexOffset = 0;
    g_device10->IASetVertexBuffers(0, 1, &g_imgui10VB, &stride, &vertexOffset);
    g_device10->IASetIndexBuffer(g_imgui10IB,
                                 sizeof(ImDrawIdx) == 2 ? DXGI_FORMAT_R16_UINT
                                                        : DXGI_FORMAT_R32_UINT,
                                 0);
    g_device10->IASetPrimitiveTopology(D3D10_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_device10->VSSetShader(g_imgui10VS);
    g_device10->VSSetConstantBuffers(0, 1, &g_imgui10CB);
    g_device10->GSSetShader(NULL);
    g_device10->PSSetShader(g_imgui10PS);
    g_device10->PSSetSamplers(0, 1, &g_imgui10Sampler);
    g_device10->PSSetConstantBuffers(0, 1, &g_imgui10CB);

    const ImVec2 clipOffset = draw_data->DisplayPos;
    int globalVtxOffset = 0;
    int globalIdxOffset = 0;
    for (const ImDrawList* drawList : draw_data->CmdLists) {
        for (int i = 0; i < drawList->CmdBuffer.Size; ++i) {
            const ImDrawCmd* cmd = &drawList->CmdBuffer[i];
            if (cmd->UserCallback) {
                cmd->UserCallback(drawList, cmd);
                continue;
            }
            ImVec2 clipMin(cmd->ClipRect.x - clipOffset.x,
                           cmd->ClipRect.y - clipOffset.y);
            ImVec2 clipMax(cmd->ClipRect.z - clipOffset.x,
                           cmd->ClipRect.w - clipOffset.y);
            if (clipMax.x <= clipMin.x || clipMax.y <= clipMin.y) {
                continue;
            }
            if (clipMin.x < 0.0f) {
                clipMin.x = 0.0f;
            }
            if (clipMin.y < 0.0f) {
                clipMin.y = 0.0f;
            }
            if (clipMax.x > (float)viewWidth) {
                clipMax.x = (float)viewWidth;
            }
            if (clipMax.y > (float)viewHeight) {
                clipMax.y = (float)viewHeight;
            }
            if (clipMax.x <= clipMin.x || clipMax.y <= clipMin.y) {
                continue;
            }
            D3D10_RECT rect;
            rect.left = (LONG)clipMin.x;
            rect.top = (LONG)clipMin.y;
            rect.right = (LONG)clipMax.x;
            rect.bottom = (LONG)clipMax.y;
            g_device10->RSSetScissorRects(1, &rect);
            ID3D10ShaderResourceView* srv =
                (ID3D10ShaderResourceView*)(intptr_t)cmd->GetTexID();
            g_device10->PSSetShaderResources(0, 1, &srv);
            g_device10->DrawIndexed(cmd->ElemCount,
                                    (UINT)(cmd->IdxOffset + globalIdxOffset),
                                    (INT)(cmd->VtxOffset + globalVtxOffset));
        }
        globalIdxOffset += drawList->IdxBuffer.Size;
        globalVtxOffset += drawList->VtxBuffer.Size;
    }

    /* Restore the engine's state. */
    g_device10->OMSetRenderTargets(8, savedRtv, savedDsv);
    for (int i = 0; i < 8; ++i) {
        if (savedRtv[i]) {
            savedRtv[i]->Release();
        }
    }
    if (savedDsv) {
        savedDsv->Release();
    }
    g_device10->OMSetBlendState(savedBlend, savedBlendFactor, savedSampleMask);
    if (savedBlend) {
        savedBlend->Release();
    }
    g_device10->OMSetDepthStencilState(savedDepth, savedStencilRef);
    if (savedDepth) {
        savedDepth->Release();
    }
    g_device10->RSSetState(savedRaster);
    if (savedRaster) {
        savedRaster->Release();
    }
    if (savedVpCount == 0) {
        savedVpCount = 1;
    }
    if (savedVpCount > 1) {
        savedVpCount = 1;   /* RSGetViewports only filled one slot */
    }
    g_device10->RSSetViewports(savedVpCount, &savedVp);
    if (savedScissorCount == 0) {
        savedScissorCount = 1;
    }
    if (savedScissorCount > 8) {
        savedScissorCount = 8;
    }
    g_device10->RSSetScissorRects(savedScissorCount, savedScissors);
    g_device10->IASetInputLayout(savedLayout);
    if (savedLayout) {
        savedLayout->Release();
    }
    if (savedVb) {
        g_device10->IASetVertexBuffers(0, 1, &savedVb, &savedVbStride,
                                       &savedVbOffset);
        savedVb->Release();
    } else {
        ID3D10Buffer* nullVb = NULL;
        g_device10->IASetVertexBuffers(0, 1, &nullVb, &savedVbStride,
                                       &savedVbOffset);
    }
    g_device10->IASetIndexBuffer(savedIb, savedIbFormat, savedIbOffset);
    if (savedIb) {
        savedIb->Release();
    }
    g_device10->IASetPrimitiveTopology(savedTopology);
    g_device10->VSSetShader(savedVs);
    if (savedVs) {
        savedVs->Release();
    }
    g_device10->VSSetConstantBuffers(0, 1, &savedVsCb);
    if (savedVsCb) {
        savedVsCb->Release();
    }
    g_device10->GSSetShader(savedGs);
    if (savedGs) {
        savedGs->Release();
    }
    g_device10->PSSetShader(savedPs);
    if (savedPs) {
        savedPs->Release();
    }
    g_device10->PSSetShaderResources(0, 1, &savedSrv);
    if (savedSrv) {
        savedSrv->Release();
    }
    g_device10->PSSetSamplers(0, 1, &savedSampler);
    if (savedSampler) {
        savedSampler->Release();
    }
    g_device10->PSSetConstantBuffers(0, 1, &savedPsCb);
    if (savedPsCb) {
        savedPsCb->Release();
    }
}

void AddPanelCursor10(const ImVec2& pos, float scale) {
    ImDrawList* drawList = ImGui::GetForegroundDrawList();
    if (!drawList) {
        return;
    }
    static const float head[3][2] = {
        { 0.0f, 0.0f }, { 0.0f, 16.0f }, { 10.5f, 10.8f }
    };
    static const float tail[4][2] = {
        { 3.8f, 11.4f }, { 6.9f, 17.8f }, { 9.8f, 16.6f }, { 6.7f, 10.3f }
    };
    auto emit = [&](float ox, float oy, ImU32 color) {
        const float baseX = pos.x - 0.5f + ox;
        const float baseY = pos.y - 0.5f + oy;
        ImVec2 h[3];
        for (int i = 0; i < 3; ++i) {
            h[i] = ImVec2(baseX + head[i][0] * scale,
                          baseY + head[i][1] * scale);
        }
        drawList->AddTriangleFilled(h[0], h[1], h[2], color);
        ImVec2 q[4];
        for (int i = 0; i < 4; ++i) {
            q[i] = ImVec2(baseX + tail[i][0] * scale,
                          baseY + tail[i][1] * scale);
        }
        drawList->AddQuadFilled(q[0], q[1], q[2], q[3], color);
    };
    emit(1.5f * scale, 1.5f * scale, IM_COL32(0, 0, 0, 150));
    emit(0.0f, 0.0f, IM_COL32(248, 250, 252, 255));
}

void CreateImGuiContext(HWND window) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.IniFilename = NULL;   /* never write imgui.ini next to the game */

    /* The conflicting-ID popup is a development aid. Every control here has a
       unique label (two were both "Size %" once, which is what it caught), so
       it has nothing left to report, and a player should never see a Dear
       ImGui banner over the game. */
    io.ConfigDebugHighlightIdConflicts = false;

    ApplyBaseTheme();
    g_baseStyle = ImGui::GetStyle();

    /* The vector default is chosen explicitly. `AddFontDefault()` guesses
       between the bitmap and vector font from `13 x FontScaleMain x dpi >= 15`,
       stores that answer, and re-checks it on frame 2; anything that changes the
       DPI or the scale in between makes the two answers disagree and asserts -
       which is the dialog that appeared on boot. The explicit call is not
       tracked by that check at all, and the vector glyphs stay sharp when
       scaled, so it is the right default for a panel that is usually above
       100%. */
    ApplyUiScale(g_uiScale);
    ImGui::GetIO().Fonts->AddFontDefaultVector();
    /* The embedded vector font covers ASCII; merge the Windows UI font as a
       fallback so accented characters in the panel translations render. */
    {
        char winDir[MAX_PATH] = { 0 };
        const UINT winLen = GetWindowsDirectoryA(winDir, MAX_PATH);
        if (winLen > 0 && winLen < MAX_PATH) {
            const std::string fontPath =
                std::string(winDir) + "\\Fonts\\segoeui.ttf";
            if (GetFileAttributesA(fontPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                ImFontConfig fallback;
                fallback.MergeMode = true;
                fallback.SizePixels = 13.0f;
                ImFont* merged = io.Fonts->AddFontFromFileTTF(
                    fontPath.c_str(), 13.0f, &fallback);
                if (!merged) {
                    Log(EE_LEVEL_WARN, "hudgui: could not load the fallback "
                        "font for translated panel text");
                }
            }
            /* Photo Mode overlay: a matching regular/bold pair so button and
               key prompts stand out from their functions. Falls back to the
               panel font when the Windows fonts are unavailable. */
            auto loadPhotoFont = [&](const char* fileName) -> ImFont* {
                const std::string path =
                    std::string(winDir) + "\\Fonts\\" + fileName;
                if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    return NULL;
                }
                ImFontConfig cfg;
                cfg.Flags |= ImFontFlags_NoLoadError;
                return io.Fonts->AddFontFromFileTTF(path.c_str(), 13.0f, &cfg);
            };
            g_fontPhoto = loadPhotoFont("segoeui.ttf");
            g_fontPhotoBold = loadPhotoFont("segoeuib.ttf");
            if (!g_fontPhotoBold) {
                g_fontPhotoBold = loadPhotoFont("seguisb.ttf");
            }
            if (!g_fontPhotoBold) {
                g_fontPhotoBold = loadPhotoFont("arialbd.ttf");
            }
            if (!g_fontPhotoBold) {
                Log(EE_LEVEL_WARN, "hudgui: no bold font found for the Photo "
                    "Mode prompts; prompts will use regular weight");
            }
        }
    }

    ImGui_ImplWin32_Init(window);
}

void InitialiseImGui(HWND window, IDirect3DDevice9* device) {
    CreateImGuiContext(window);
    g_backend = kPanelBackendDx9;
    ImGui_ImplDX9_Init(device);
    g_window = window;

    g_originalProc = (WNDPROC)SetWindowLongPtrW(window, GWLP_WNDPROC,
                                                (LONG_PTR)&PanelWndProc);
    if (!g_originalProc) {
        Log(EE_LEVEL_WARN, "hudgui: could not subclass the game window; "
                           "the panel may not receive mouse input");
    }
    g_imguiReady = true;
    LoadHudValues();
    Log(EE_LEVEL_INFO, "hudgui: panel ready on window %08X (toggle key %02X, "
        "scale %u%%), editing %s", (unsigned)(uintptr_t)window,
        g_settings.toggleKey, g_settings.uiScale, g_hudIniPath.c_str());
}

void InitialiseImGui10(HWND window, ID3D10Device* device) {
    CreateImGuiContext(window);
    g_backend = kPanelBackendDx10;
    const bool rendererReady = InitD3D10ImGuiRenderer(device);
    g_window = window;
    g_originalProc = (WNDPROC)SetWindowLongPtrW(window, GWLP_WNDPROC,
                                                (LONG_PTR)&PanelWndProc);
    if (!g_originalProc) {
        Log(EE_LEVEL_WARN, "hudgui: could not subclass the game window; "
                           "the panel may not receive mouse input");
    }
    g_imguiReady = rendererReady;
    if (!rendererReady) {
        Log(EE_LEVEL_WARN, "hudgui: D3D10 panel renderer could not be created; "
                           "the F10 panel is unavailable on the D3D10 path");
        return;
    }
    LoadHudValues();
    Log(EE_LEVEL_INFO, "hudgui: D3D10 panel ready on window %08X (toggle key "
        "%02X, scale %u%%), editing %s", (unsigned)(uintptr_t)window,
        g_settings.toggleKey, g_settings.uiScale, g_hudIniPath.c_str());
}

/* DirectInput blocking moved to the shared input hub (input.asi, Phase 3). */

/* ---- Direct3D ------------------------------------------------------------- */
typedef HRESULT (STDMETHODCALLTYPE *PresentFn)(IDirect3DDevice9*, const RECT*,
                                               const RECT*, HWND, const RGNDATA*);
typedef HRESULT (STDMETHODCALLTYPE *ResetFn)(IDirect3DDevice9*,
                                             D3DPRESENT_PARAMETERS*);
typedef HRESULT (STDMETHODCALLTYPE *CreateDeviceFn)(IDirect3D9*, UINT, D3DDEVTYPE,
                                                    HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                                    IDirect3DDevice9**);
typedef IDirect3D9* (WINAPI *Direct3DCreate9Fn)(UINT);

PresentFn         g_realPresent = NULL;
ResetFn           g_realReset = NULL;
CreateDeviceFn    g_realCreateDevice = NULL;
Direct3DCreate9Fn g_realDirect3DCreate9 = NULL;

HRESULT STDMETHODCALLTYPE PresentDetour(IDirect3DDevice9* device, const RECT* source,
                                        const RECT* dest, HWND window,
                                        const RGNDATA* dirty);

HRESULT STDMETHODCALLTYPE ResetDetour(IDirect3DDevice9* device,
                                      D3DPRESENT_PARAMETERS* parameters) {
    if (!g_realReset) {
        return D3DERR_INVALIDCALL;
    }
    const bool imguiReady = g_imguiReady;
    if (imguiReady) {
        ImGui_ImplDX9_InvalidateDeviceObjects();
    }
    const HRESULT result = g_realReset(device, parameters);
    if (imguiReady && SUCCEEDED(result)) {
        ImGui_ImplDX9_CreateDeviceObjects();
    }
    Log(SUCCEEDED(result) ? EE_LEVEL_INFO : EE_LEVEL_WARN,
        "hudgui: Reset -> 0x%08X; overlay device objects rebuilt",
        (unsigned)result);
    return result;
}

HRESULT STDMETHODCALLTYPE CreateDeviceDetour(IDirect3D9* self, UINT adapter,
                                             D3DDEVTYPE type, HWND window, DWORD flags,
                                             D3DPRESENT_PARAMETERS* parameters,
                                             IDirect3DDevice9** device) {
    if (!g_realCreateDevice) {
        return D3DERR_INVALIDCALL;
    }
    const HRESULT result = g_realCreateDevice(self, adapter, type, window, flags,
                                              parameters, device);
    if (SUCCEEDED(result) && device && *device && !g_realPresent) {
        void** vtable = *(void***)(*device);
        if (vtable) {
            g_realPresent = (PresentFn)hook::PatchVtable(vtable, 17,
                                                         (void*)&PresentDetour);
            if (g_realPresent) {
                g_device = *device;
                Log(EE_LEVEL_INFO, "hudgui: Present hooked on device %08X",
                    (unsigned)(uintptr_t)*device);
            }
            if (!g_realReset) {
                g_realReset = (ResetFn)hook::PatchVtable(vtable, 16,
                                                         (void*)&ResetDetour);
                if (g_realReset) {
                    Log(EE_LEVEL_INFO, "hudgui: Reset hooked on device %08X",
                        (unsigned)(uintptr_t)*device);
                }
            }
        }
    }
    return result;
}

IDirect3D9* WINAPI Direct3DCreate9Detour(UINT sdkVersion) {
    if (!g_realDirect3DCreate9) {
        return NULL;
    }
    IDirect3D9* d3d = g_realDirect3DCreate9(sdkVersion);
    if (d3d) {
        void** vtable = *(void***)d3d;
        if (vtable && !g_realCreateDevice) {
            g_realCreateDevice = (CreateDeviceFn)hook::PatchVtable(
                vtable, 16, (void*)&CreateDeviceDetour);
        }
    }
    return d3d;
}

/* ---- Photo Mode (Wave 1) --------------------------------------------------
   P / Select+R3 enters the game's own debug camera through the shared input
   hub, freezes the world (TimeDilation 0), sets FOV/speed, hides the debug HUD
   and draws only our framing grid + help over the frame. Enter captures the
   clean D3D10 backbuffer (before our overlay is drawn) as a PNG under
   Pictures\Enslaved Enhanced. */
bool g_photoActive = false;
DWORD g_photoEnterTick = 0;
char g_photoStatus[512] = "";
DWORD g_photoStatusTick = 0;
bool g_photoPWasDown = false;
bool g_photoEnterWasDown = false;
bool g_photoGWasDown = false;
bool g_photoBracketLWasDown = false;
bool g_photoBracketRWasDown = false;
bool g_photoRWasDown = false;
bool g_photoFWasDown = false;
bool g_photoVWasDown = false;
bool g_photoXWasDown = false;
bool g_photoHWasDown = false;
bool g_photoRollLeftWasDown = false;
bool g_photoRollRightWasDown = false;
DWORD g_photoRollLeftNextTick = 0;
DWORD g_photoRollRightNextTick = 0;
bool g_photoNumWasDown[4] = { false, false, false, false };
int g_photoLastStepCount = -1;

int PhotoClampRoll(int roll) {
    if (roll < -90) return -90;
    if (roll > 90) return 90;
    return roll;
}

/* Snap cycle shared by keyboard V and gamepad R3: 0 -> +90 -> -90 -> 0.
   Any intermediate tilt (from continuous Z/C or D-pad steps) returns to 0
   first. */
int PhotoNextRollSnap(int roll) {
    if (roll == 0) return 90;
    if (roll == 90) return -90;
    return 0;
}

bool KeyPressedEdge(int vk, bool* wasDown) {
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool pressed = down && !*wasDown;
    *wasDown = down;
    return pressed;
}

void PhotoSetStatus(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    _vsnprintf_s(g_photoStatus, sizeof(g_photoStatus), _TRUNCATE, fmt, args);
    va_end(args);
    g_photoStatusTick = GetTickCount();
}

void PhotoSetRollStatus(int roll) {
    if (roll > 0) {
        PhotoSetStatus("Roll +%d deg", roll);
    } else {
        PhotoSetStatus("Roll %d deg", roll);
    }
}

void PhotoApplyHubConfiguration() {
    ResolveInputHub();
    if (g_inputPhotoConfigure) {
        g_inputPhotoConfigure((float)g_photoValues.fov,
                              (float)g_photoValues.moveSpeed, 1);
    }
    if (g_inputPhotoSetRoll) {
        g_inputPhotoSetRoll(g_photoValues.roll);
    }
}

bool g_photoHidGameUi = false;
bool g_photoPrevHideUi = false;

void EnterPhotoMode() {
    if (g_photoActive) return;
    ResolveInputHub();
    ResolveHudScale();
    if (!g_inputPhotoSetActive) {
        return;
    }
    const unsigned uiState = g_inputGetUiState ? g_inputGetUiState() : 0;
    const bool menuOpen = (uiState & EE_INPUT_UI_RENDER_CURSOR) != 0;
    const bool cinematic = (uiState & EE_INPUT_UI_CINEMATIC) != 0;
    const bool foreground = (uiState & EE_INPUT_UI_FOREGROUND) != 0;
    const bool debugCamActive =
        (uiState & (EE_INPUT_UI_DEBUG_MODE1 | EE_INPUT_UI_DEBUG_MODE2)) != 0;
    bool gameplayHudLive = true;
    if (g_hudTileTick) {
        const unsigned tick = g_hudTileTick();
        gameplayHudLive = tick != 0 && GetTickCount() - tick < 1000;
    }
    /* The hub's live-gameplay bit (input enabled, gameplay UIScene on top,
       player pawn valid, foreground, not blocked) covers the moment right
       after a cutscene or load when the HUD tiles have not drawn yet; the
       tile clock remains as the fallback if no hub is loaded. */
    const bool hubGameplayLive = (uiState & EE_INPUT_UI_GAMEPLAY_LIVE) != 0;
    if (!foreground || menuOpen || cinematic || debugCamActive ||
        (!gameplayHudLive && !hubGameplayLive)) {
        Log(EE_LEVEL_INFO, "photo: ignored (foreground=%d menu=%d cinematic=%d "
            "debugCam=%d hudLive=%d hubLive=%d)", foreground ? 1 : 0,
            menuOpen ? 1 : 0, cinematic ? 1 : 0, debugCamActive ? 1 : 0,
            gameplayHudLive ? 1 : 0, hubGameplayLive ? 1 : 0);
        return;
    }
    g_photoActive = true;
    g_photoEnterTick = GetTickCount();
    g_photoStatus[0] = '\0';
    g_photoLastStepCount = -1;
    if (g_hudSetHideUi && (!g_hudGetHideUi || !g_hudGetHideUi())) {
        g_photoPrevHideUi = false;
        g_hudSetHideUi(1);
        g_photoHidGameUi = true;
    }
    PhotoApplyHubConfiguration();
    /* The hub enters and owns the debug camera from this desired state on its
       next game-thread service pass (no separate toggle request). */
    g_inputPhotoSetActive(1);
    Log(EE_LEVEL_INFO, "photo: Photo Mode on (FOV %d, speed %d%%, grid %d, interface %d)",
        g_photoValues.fov, g_photoValues.moveSpeed, g_photoValues.grid,
        g_photoValues.showInterface);
}

void ExitPhotoMode(bool automatic) {
    if (!g_photoActive) return;
    g_photoActive = false;
    g_photoStatus[0] = '\0';
    g_photoLastStepCount = -1;
    ResolveInputHub();
    ResolveHudScale();
    if (g_hudSetHideUi && g_photoHidGameUi) {
        g_hudSetHideUi(g_photoPrevHideUi ? 1 : 0);
        g_photoHidGameUi = false;
    }
    if (g_inputPhotoSetActive) {
        /* The hub restores the freeze and exits the debug camera it owns for
           Photo Mode on its next game-thread service pass. */
        g_inputPhotoSetActive(0);
    }
    Log(EE_LEVEL_INFO, "photo: Photo Mode off%s", automatic ? " (debug camera closed)" : "");
}

int PhotoFocalFromFov(int fovDegrees) {
    const double half = (double)fovDegrees * 3.14159265358979323846 / 360.0;
    const double t = tan(half);
    if (t < 1e-6) return 0;
    return (int)(18.0 / t + 0.5);
}

bool SavePhotoPng10(IDXGISwapChain* swapChain, const std::wstring& path) {
    if (!swapChain || !g_device10) {
        return false;
    }
    ID3D10Texture2D* back = NULL;
    if (FAILED(swapChain->GetBuffer(0, __uuidof(ID3D10Texture2D),
                                    (void**)&back)) || !back) {
        return false;
    }
    D3D10_TEXTURE2D_DESC desc;
    back->GetDesc(&desc);
    D3D10_TEXTURE2D_DESC stagingDesc = desc;
    stagingDesc.Usage = D3D10_USAGE_STAGING;
    stagingDesc.BindFlags = 0;
    stagingDesc.CPUAccessFlags = D3D10_CPU_ACCESS_READ;
    stagingDesc.MiscFlags = 0;
    stagingDesc.ArraySize = 1;
    stagingDesc.MipLevels = 1;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.SampleDesc.Quality = 0;
    ID3D10Texture2D* staging = NULL;
    if (FAILED(g_device10->CreateTexture2D(&stagingDesc, NULL, &staging)) ||
        !staging) {
        back->Release();
        return false;
    }
    g_device10->CopyResource(staging, back);
    back->Release();
    D3D10_MAPPED_TEXTURE2D mapped;
    ZeroMemory(&mapped, sizeof(mapped));
    if (FAILED(staging->Map(0, D3D10_MAP_READ, 0, &mapped))) {
        staging->Release();
        return false;
    }
    const unsigned width = desc.Width;
    const unsigned height = desc.Height;
    const size_t rowBytes = (size_t)width * 3;
    unsigned char* bgr = (unsigned char*)malloc(rowBytes * (size_t)height);
    bool ok = false;
    if (bgr) {
        const bool srcBgra =
            desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
            desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        const bool srcRgba =
            desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
            desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        if (srcBgra || srcRgba) {
            for (unsigned y = 0; y < height; ++y) {
                const unsigned char* src =
                    (const unsigned char*)mapped.pData + (size_t)y * mapped.RowPitch;
                unsigned char* dst = bgr + (size_t)y * rowBytes;
                for (unsigned x = 0; x < width; ++x) {
                    if (srcBgra) {
                        dst[0] = src[0];
                        dst[1] = src[1];
                        dst[2] = src[2];
                    } else {
                        dst[0] = src[2];
                        dst[1] = src[1];
                        dst[2] = src[0];
                    }
                    src += 4;
                    dst += 3;
                }
            }
            static bool comInitialised = false;
            if (!comInitialised) {
                HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
                if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
                    comInitialised = true;
                }
            }
            IWICImagingFactory* factory = NULL;
            if (comInitialised &&
                SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, NULL,
                                           CLSCTX_INPROC_SERVER,
                                           IID_IWICImagingFactory,
                                           (void**)&factory)) && factory) {
                IWICStream* stream = NULL;
                IWICBitmapEncoder* encoder = NULL;
                IWICBitmapFrameEncode* frame = NULL;
                if (SUCCEEDED(factory->CreateStream(&stream)) && stream &&
                    SUCCEEDED(stream->InitializeFromFilename(path.c_str(),
                                                             GENERIC_WRITE)) &&
                    SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng,
                                                     NULL, &encoder)) &&
                    encoder && SUCCEEDED(encoder->Initialize(
                        stream, WICBitmapEncoderNoCache)) &&
                    SUCCEEDED(encoder->CreateNewFrame(&frame, NULL)) && frame &&
                    SUCCEEDED(frame->Initialize(NULL)) &&
                    SUCCEEDED(frame->SetSize(width, height))) {
                    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
                    if (SUCCEEDED(frame->SetPixelFormat(&format)) &&
                        IsEqualGUID(format, GUID_WICPixelFormat24bppBGR) &&
                        SUCCEEDED(frame->WritePixels(
                            height, (UINT)rowBytes,
                            (UINT)(rowBytes * (size_t)height), bgr)) &&
                        SUCCEEDED(frame->Commit()) &&
                        SUCCEEDED(encoder->Commit())) {
                        ok = true;
                    }
                }
                if (frame) frame->Release();
                if (encoder) encoder->Release();
                if (stream) stream->Release();
                factory->Release();
            }
        }
        free(bgr);
    }
    staging->Unmap(0);
    staging->Release();
    return ok;
}

std::wstring PhotoPicturesFolder() {
    PWSTR pictures = NULL;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, NULL, &pictures)) ||
        !pictures) {
        if (pictures) CoTaskMemFree(pictures);
        return std::wstring();
    }
    std::wstring folder(pictures);
    CoTaskMemFree(pictures);
    folder += L"\\Enslaved Enhanced";
    CreateDirectoryW(folder.c_str(), NULL);
    return folder;
}

void TakePhotoCapture(IDXGISwapChain* swapChain10) {
    char status[512];
    if (!swapChain10 || !g_device10) {
        _snprintf_s(status, sizeof(status), _TRUNCATE,
                    "Capture failed: D3D10 backbuffer unavailable");
        PhotoSetStatus("%s", status);
        Log(EE_LEVEL_WARN, "photo: %s", status);
        return;
    }
    const std::wstring folder = PhotoPicturesFolder();
    if (folder.empty()) {
        PhotoSetStatus("Capture failed: Pictures folder unavailable");
        Log(EE_LEVEL_WARN, "photo: Pictures folder unavailable");
        return;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t baseName[128];
    _snwprintf_s(baseName, _countof(baseName), _TRUNCATE,
                 L"Enslaved Enhanced %04u-%02u-%02u %02u-%02u-%02u",
                 (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
                 (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);
    std::wstring path = folder + L"\\" + baseName + L".png";
    for (int index = 2; index < 100; ++index) {
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            break;
        }
        wchar_t suffix[16];
        _snwprintf_s(suffix, _countof(suffix), _TRUNCATE, L" (%d)", index);
        path = folder + L"\\" + baseName + suffix + L".png";
    }
    if (SavePhotoPng10(swapChain10, path)) {
        char utf8[1024] = { 0 };
        WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, utf8,
                            (int)sizeof(utf8), NULL, NULL);
        const wchar_t* leaf = wcsrchr(path.c_str(), L'\\');
        leaf = leaf ? leaf + 1 : path.c_str();
        char leafUtf8[256] = { 0 };
        WideCharToMultiByte(CP_UTF8, 0, leaf, -1, leafUtf8,
                            (int)sizeof(leafUtf8), NULL, NULL);
        PhotoSetStatus("Saved %s", leafUtf8);
        Log(EE_LEVEL_INFO, "photo: saved %s", utf8);
    } else {
        PhotoSetStatus("Capture failed: could not write PNG");
        Log(EE_LEVEL_WARN, "photo: could not write PNG in %ls", folder.c_str());
    }
}

/* Photo Mode overlay rich text. Prompts use **bold** markers and separators
   use ~~dim~~ markers so button/key names stand apart from their functions.
   Each paragraph is parsed into styled text and wrapped at word boundaries to
   the screen width, so the long guide bars stay complete on 16:10 / 800p
   screens and at larger panel sizes instead of running off both edges. */
enum PhotoInlineStyle {
    kPhotoInlineNormal = 0,
    kPhotoInlineBold,
    kPhotoInlineDim
};

ImFont* PhotoRegularFont() {
    return g_fontPhoto ? g_fontPhoto : ImGui::GetFont();
}

ImFont* PhotoBoldFont() {
    return g_fontPhotoBold ? g_fontPhotoBold : PhotoRegularFont();
}

float PhotoLineHeight(float fontSize) {
    ImFont* regular = PhotoRegularFont();
    ImFont* bold = PhotoBoldFont();
    float height = regular->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, "Ag").y;
    const float boldHeight = bold->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, "Ag").y;
    if (boldHeight > height) height = boldHeight;
    return height;
}

struct PhotoParagraph {
    char text[1024];
    unsigned char styles[1024];
    int textLength;
    int lineCount;
    int lineStart[16];
    int lineEnd[16];
    float lineWidth[16];
    float maxLineWidth;
};

float PhotoRangeWidth(const char* text, const unsigned char* styles,
                      int begin, int end, float fontSize) {
    float width = 0.0f;
    int i = begin;
    while (i < end) {
        const int style = styles[i];
        int j = i + 1;
        while (j < end && styles[j] == style) ++j;
        ImFont* font = style == kPhotoInlineBold ? PhotoBoldFont()
                                                  : PhotoRegularFont();
        width += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text + i,
                                     text + j).x;
        i = j;
    }
    return width;
}

void PhotoLayoutParagraph(const char* markup, float fontSize, float maxWidth,
                          PhotoParagraph* out) {
    out->textLength = 0;
    out->lineCount = 0;
    out->maxLineWidth = 0.0f;
    int style = kPhotoInlineNormal;
    const char* p = markup ? markup : "";
    while (*p && out->textLength < (int)sizeof(out->text) - 1) {
        if (p[0] == '*' && p[1] == '*') {
            style = style == kPhotoInlineBold ? kPhotoInlineNormal
                                              : kPhotoInlineBold;
            p += 2;
        } else if (p[0] == '~' && p[1] == '~') {
            style = style == kPhotoInlineDim ? kPhotoInlineNormal
                                             : kPhotoInlineDim;
            p += 2;
        } else {
            const int index = out->textLength++;
            out->text[index] = *p++;
            out->styles[index] = (unsigned char)style;
        }
    }
    out->text[out->textLength] = '\0';
    /* Split into guide segments at the standalone "|" separators, then pack
       whole segments per line: a key and its function never get split. */
    int wordStart[128];
    int wordEnd[128];
    bool wordIsPipe[128];
    int wordCount = 0;
    int i = 0;
    while (i < out->textLength && wordCount < 128) {
        while (i < out->textLength && out->text[i] == ' ') ++i;
        if (i >= out->textLength) break;
        const int start = i;
        while (i < out->textLength && out->text[i] != ' ') ++i;
        wordStart[wordCount] = start;
        wordEnd[wordCount] = i;
        wordIsPipe[wordCount] =
            (i - start == 1 && out->text[start] == '|');
        ++wordCount;
    }
    int segStart[64];
    int segEnd[64];
    int segCount = 0;
    int w = 0;
    while (w < wordCount && segCount < 64) {
        if (wordIsPipe[w]) {
            ++w;
            continue;
        }
        const int start = wordStart[w];
        int end = wordEnd[w];
        ++w;
        while (w < wordCount && !wordIsPipe[w]) {
            end = wordEnd[w];
            ++w;
        }
        segStart[segCount] = start;
        segEnd[segCount] = end;
        ++segCount;
    }
    int lineFirst = 0;
    while (lineFirst < segCount && out->lineCount < 16) {
        int lineLast = lineFirst;
        while (lineLast + 1 < segCount) {
            const float candidate = PhotoRangeWidth(
                out->text, out->styles, segStart[lineFirst],
                segEnd[lineLast + 1], fontSize);
            if (candidate > maxWidth) break;
            ++lineLast;
        }
        out->lineStart[out->lineCount] = segStart[lineFirst];
        out->lineEnd[out->lineCount] = segEnd[lineLast];
        ++out->lineCount;
        lineFirst = lineLast + 1;
    }
    for (int line = 0; line < out->lineCount; ++line) {
        out->lineWidth[line] = PhotoRangeWidth(
            out->text, out->styles, out->lineStart[line], out->lineEnd[line],
            fontSize);
        if (out->lineWidth[line] > out->maxLineWidth) {
            out->maxLineWidth = out->lineWidth[line];
        }
    }
}

float PhotoParagraphHeight(const PhotoParagraph& para, float fontSize,
                           float lineGap) {
    if (para.lineCount <= 0) return 0.0f;
    return (float)para.lineCount * PhotoLineHeight(fontSize) +
           (float)(para.lineCount - 1) * lineGap;
}

float DrawPhotoParagraph(ImDrawList* dl, const PhotoParagraph& para,
                         float anchorX, float topY, bool centered,
                         float uiScale, ImU32 bgColor, ImU32 normalColor,
                         ImU32 boldColor, ImU32 dimColor) {
    if (para.lineCount <= 0) return 0.0f;
    const float fontSize = ImGui::GetFontSize();
    const float lineH = PhotoLineHeight(fontSize);
    const float lineGap = 3.0f * uiScale;
    const float padX = 12.0f * uiScale;
    const float padY = 5.0f * uiScale;
    const float blockH = PhotoParagraphHeight(para, fontSize, lineGap);
    const float boxLeft = centered ? anchorX - para.maxLineWidth * 0.5f
                                   : anchorX;
    dl->AddRectFilled(ImVec2(boxLeft - padX, topY - padY),
                      ImVec2(boxLeft + para.maxLineWidth + padX,
                             topY + blockH + padY),
                      bgColor, 4.0f * uiScale);
    for (int line = 0; line < para.lineCount; ++line) {
        const float y = topY + (float)line * (lineH + lineGap);
        float x = centered ? anchorX - para.lineWidth[line] * 0.5f : anchorX;
        int i = para.lineStart[line];
        const int end = para.lineEnd[line];
        while (i < end) {
            const int style = para.styles[i];
            int j = i + 1;
            while (j < end && para.styles[j] == style) ++j;
            ImFont* font = style == kPhotoInlineBold ? PhotoBoldFont()
                                                      : PhotoRegularFont();
            const ImU32 color = style == kPhotoInlineBold ? boldColor :
                                (style == kPhotoInlineDim ? dimColor :
                                                            normalColor);
            dl->AddText(font, fontSize, ImVec2(x, y), color,
                        para.text + i, para.text + j);
            x += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f,
                                     para.text + i, para.text + j).x;
            i = j;
        }
    }
    return blockH;
}

void DrawPhotoOverlay() {
    if (!g_photoActive || !g_photoValues.showInterface) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (!dl) return;
    const ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x;
    const float H = io.DisplaySize.y;
    if (g_photoValues.grid == 1 || g_photoValues.grid == 2) {
        const float f1 = g_photoValues.grid == 1 ? 1.0f / 3.0f : 0.381966f;
        const float f2 = g_photoValues.grid == 1 ? 2.0f / 3.0f : 0.618034f;
        const float thick = (H / 1080.0f) * 2.0f;
        const float shadow = thick * 2.0f;
        const ImU32 shadowCol = IM_COL32(0, 0, 0, 120);
        const ImU32 lineCol = IM_COL32(255, 255, 255, 120);
        const float xs[2] = { W * f1, W * f2 };
        const float ys[2] = { H * f1, H * f2 };
        for (int i = 0; i < 2; ++i) {
            dl->AddLine(ImVec2(xs[i] + shadow * 0.5f, 0.0f),
                        ImVec2(xs[i] + shadow * 0.5f, H), shadowCol, shadow);
            dl->AddLine(ImVec2(xs[i], 0.0f), ImVec2(xs[i], H), lineCol, thick);
            dl->AddLine(ImVec2(0.0f, ys[i] + shadow * 0.5f),
                        ImVec2(W, ys[i] + shadow * 0.5f), shadowCol, shadow);
            dl->AddLine(ImVec2(0.0f, ys[i]), ImVec2(W, ys[i]), lineCol, thick);
        }
    }
    const float uiScale = g_autoScale > 0.1f ? g_autoScale : 1.0f;
    const char* gridName = g_photoValues.grid == 1 ? "Thirds" :
                           (g_photoValues.grid == 2 ? "Golden" : "Off");
    const ImU32 normalColor = IM_COL32(214, 224, 238, 238);
    const ImU32 boldColor = IM_COL32(250, 252, 255, 255);
    const ImU32 dimColor = IM_COL32(140, 156, 178, 190);
    const ImU32 barColor = IM_COL32(0, 0, 0, 145);

    char rollText[16];
    _snprintf_s(rollText, sizeof(rollText), _TRUNCATE,
                g_photoValues.roll > 0 ? "+%d" : "%d", g_photoValues.roll);
    char info[256];
    _snprintf_s(info, sizeof(info), _TRUNCATE,
                "**PHOTO MODE**   FOV %d deg (~%d mm)   Roll: %s deg   Grid: %s   Speed %d%%",
                g_photoValues.fov, PhotoFocalFromFov(g_photoValues.fov),
                rollText, gridName, g_photoValues.moveSpeed);

    const char* padHelp =
        "**Gamepad:**  **L-stick** move  ~~|~~  **R-stick** look  ~~|~~  "
        "**LT/RT** down/up  ~~|~~  **D-pad \xE2\x86\x91/\xE2\x86\x93** FOV "
        "(**X** fine)  ~~|~~  **D-pad \xE2\x86\x90/\xE2\x86\x92** roll  ~~|~~  "
        "**X+D-pad \xE2\x86\x90/\xE2\x86\x92** focal length  ~~|~~  "
        "**R3** roll 0/\xC2\xB1" "90  ~~|~~  **L3** roll 0  ~~|~~  **B** reset FOV  ~~|~~  "
        "**Y** faster  ~~|~~  **A** capture  ~~|~~  **LB** step frame  ~~|~~  **RB** grid  ~~|~~  "
        "**Start** hide UI";
    const char* kbHelp =
        "**KB/M:**  **WASD/\xE2\x86\x91\xE2\x86\x93** move  ~~|~~  **Q/E** down/up  ~~|~~  "
        "**\xE2\x86\x90/\xE2\x86\x92** turn  ~~|~~  **Mouse** look  ~~|~~  "
        "**Z/C** roll  ~~|~~  **V** roll 0/\xC2\xB1" "90  ~~|~~  **X** roll 0  ~~|~~  "
        "**Shift** faster  ~~|~~  **Enter** capture  ~~|~~  **F** step frame  ~~|~~  "
        "**G** grid  ~~|~~  **H** hide UI  ~~|~~  **Wheel / [ ]** FOV  ~~|~~  "
        "**1-4** 24/35/50/85 mm  ~~|~~  **R** reset FOV  ~~|~~  **P** exit";

    /* Lay the bars out to the screen width (wrapping at words when needed) and
       stack them from the bottom edge up so nothing overlaps or gets clipped
       at any resolution, aspect ratio or panel scale. */
    const float fontSize = ImGui::GetFontSize();
    const float padY = 5.0f * uiScale;
    const float gap = 6.0f * uiScale;
    const float sideMargin = 24.0f * uiScale;
    const float bottomMargin = 20.0f * uiScale;
    const float lineGap = 3.0f * uiScale;
    float maxWidth = W - sideMargin * 2.0f;
    if (maxWidth < 64.0f) maxWidth = 64.0f;

    PhotoParagraph infoPara;
    PhotoLayoutParagraph(info, fontSize, maxWidth, &infoPara);
    DrawPhotoParagraph(dl, infoPara, sideMargin, 24.0f * uiScale, false,
                       uiScale, barColor, normalColor, boldColor, dimColor);

    PhotoParagraph padPara;
    PhotoParagraph kbPara;
    PhotoLayoutParagraph(padHelp, fontSize, maxWidth, &padPara);
    PhotoLayoutParagraph(kbHelp, fontSize, maxWidth, &kbPara);
    const float kbBoxH = PhotoParagraphHeight(kbPara, fontSize, lineGap) +
                         padY * 2.0f;
    const float padBoxH = PhotoParagraphHeight(padPara, fontSize, lineGap) +
                          padY * 2.0f;
    const float kbBoxTop = H - bottomMargin - kbBoxH;
    const float padBoxTop = kbBoxTop - gap - padBoxH;
    DrawPhotoParagraph(dl, padPara, W * 0.5f, padBoxTop + padY, true, uiScale,
                       barColor, normalColor, boldColor, dimColor);
    DrawPhotoParagraph(dl, kbPara, W * 0.5f, kbBoxTop + padY, true, uiScale,
                       barColor, normalColor, boldColor, dimColor);
    if (g_photoStatus[0] && GetTickCount() - g_photoStatusTick < 3500) {
        PhotoParagraph statusPara;
        PhotoLayoutParagraph(g_photoStatus, fontSize, maxWidth, &statusPara);
        const float statusBoxH =
            PhotoParagraphHeight(statusPara, fontSize, lineGap) + padY * 2.0f;
        const float statusBoxTop = padBoxTop - gap - statusBoxH;
        DrawPhotoParagraph(dl, statusPara, W * 0.5f, statusBoxTop + padY, true,
                           uiScale, IM_COL32(0, 0, 0, 160),
                           IM_COL32(190, 240, 190, 255),
                           IM_COL32(190, 240, 190, 255),
                           IM_COL32(150, 200, 150, 220));
    }
}

void PollPhotoFrameSteps() {
    if (!g_photoActive || !g_inputPhotoStepCount) return;
    const int count = g_inputPhotoStepCount();
    if (g_photoLastStepCount < 0) {
        g_photoLastStepCount = count;
        return;
    }
    if (count > g_photoLastStepCount) {
        g_photoLastStepCount = count;
        const float delta = g_inputPhotoStepDelta ? g_inputPhotoStepDelta() : 0.0f;
        if (delta > 0.0005f && delta < 1.0f) {
            PhotoSetStatus("Frame %d  (+%.3f s)", count, delta);
        } else {
            PhotoSetStatus("Frame %d", count);
        }
    } else if (count < g_photoLastStepCount) {
        /* The hub resets its counter when Photo Mode is applied. */
        g_photoLastStepCount = count;
    }
}

void HandlePhotoHotkeys(IDXGISwapChain* swapChain10) {
    if (!g_photoActive || g_open) return;
    bool changed = false;
    if (KeyPressedEdge(VK_RETURN, &g_photoEnterWasDown)) {
        TakePhotoCapture(swapChain10);
    }
    if (KeyPressedEdge('F', &g_photoFWasDown) && g_inputPhotoRequestStep) {
        g_inputPhotoRequestStep();
    }
    /* Roll / tilt: Z/C tilt left/right (1 degree, hold repeats), V snaps
       0/+90/-90 degrees, X returns to level. The hub writes the value into
       the debug camera's POV rotation roll on the game thread. */
    const DWORD rollNow = GetTickCount();
    const bool zDown = (GetAsyncKeyState('Z') & 0x8000) != 0;
    if (zDown && g_photoValues.roll > -90) {
        if (!g_photoRollLeftWasDown) {
            g_photoValues.roll = PhotoClampRoll(g_photoValues.roll - 1);
            g_photoRollLeftNextTick = rollNow + 320;
            changed = true;
        } else if ((LONG)(rollNow - g_photoRollLeftNextTick) >= 0) {
            g_photoValues.roll = PhotoClampRoll(g_photoValues.roll - 1);
            g_photoRollLeftNextTick = rollNow + 30;
            changed = true;
        }
    }
    g_photoRollLeftWasDown = zDown;
    const bool cDown = (GetAsyncKeyState('C') & 0x8000) != 0;
    if (cDown && g_photoValues.roll < 90) {
        if (!g_photoRollRightWasDown) {
            g_photoValues.roll = PhotoClampRoll(g_photoValues.roll + 1);
            g_photoRollRightNextTick = rollNow + 320;
            changed = true;
        } else if ((LONG)(rollNow - g_photoRollRightNextTick) >= 0) {
            g_photoValues.roll = PhotoClampRoll(g_photoValues.roll + 1);
            g_photoRollRightNextTick = rollNow + 30;
            changed = true;
        }
    }
    g_photoRollRightWasDown = cDown;
    if (KeyPressedEdge('V', &g_photoVWasDown)) {
        const int next = PhotoNextRollSnap(g_photoValues.roll);
        if (next != g_photoValues.roll) {
            g_photoValues.roll = next;
            PhotoSetRollStatus(next);
            changed = true;
        }
    }
    if (KeyPressedEdge('X', &g_photoXWasDown)) {
        if (g_photoValues.roll != 0) {
            g_photoValues.roll = 0;
            PhotoSetRollStatus(0);
            changed = true;
        }
    }
    if (KeyPressedEdge('G', &g_photoGWasDown)) {
        g_photoValues.grid = (g_photoValues.grid + 1) % 3;
        changed = true;
    }
    if (KeyPressedEdge('H', &g_photoHWasDown)) {
        g_photoValues.showInterface = g_photoValues.showInterface ? 0 : 1;
        PhotoSetStatus(g_photoValues.showInterface ? "Interface shown"
                                                   : "Interface hidden");
        changed = true;
    }
    if (KeyPressedEdge(VK_OEM_4, &g_photoBracketLWasDown)) {
        if (g_photoValues.fov > 30) {
            g_photoValues.fov -= 2;
            if (g_photoValues.fov < 30) g_photoValues.fov = 30;
            changed = true;
        }
    }
    if (KeyPressedEdge(VK_OEM_6, &g_photoBracketRWasDown)) {
        if (g_photoValues.fov < 110) {
            g_photoValues.fov += 2;
            if (g_photoValues.fov > 110) g_photoValues.fov = 110;
            changed = true;
        }
    }
    if (g_inputTakePhotoWheel) {
        static int wheelRemainder = 0;
        wheelRemainder += g_inputTakePhotoWheel();
        while (wheelRemainder >= 120 || wheelRemainder <= -120) {
            const int notch = wheelRemainder > 0 ? 1 : -1;
            wheelRemainder -= notch * 120;
            /* Wheel up (positive) zooms in: lower FOV. */
            const int next = g_photoValues.fov - notch * 2;
            if (next != g_photoValues.fov) {
                g_photoValues.fov = next < 30 ? 30 : (next > 110 ? 110 : next);
                changed = true;
            }
        }
    }
    /* Gamepad mapping from the hub (Unreal Engine Unlocker style):
       D-pad up/down = FOV steps (hold repeats; X = fine), D-pad left/right
       = roll steps (hold repeats) or, with X held, focal-length presets;
       R3 = roll snap 0/+90/-90, L3 = roll reset, B = reset FOV, A = capture,
       RB = grid. */
    if (g_inputPhotoPadFov) {
        const int delta = g_inputPhotoPadFov();
        if (delta != 0) {
            int next = g_photoValues.fov + delta;
            if (next < 30) next = 30;
            if (next > 110) next = 110;
            if (next != g_photoValues.fov) {
                g_photoValues.fov = next;
                changed = true;
            }
        }
    }
    if (g_inputPhotoPadPreset) {
        const int steps = g_inputPhotoPadPreset();
        if (steps != 0) {
            static const int kCycleFov[4] = { 74, 54, 40, 24 }; /* 24/35/50/85 mm */
            int index = 0;
            int best = 1000;
            for (int i = 0; i < 4; ++i) {
                int d = kCycleFov[i] - g_photoValues.fov;
                if (d < 0) d = -d;
                if (d == 0) { index = i; break; }
                if (d < best) { best = d; index = i; }
            }
            int count = steps % 4;
            index = (index + count + 4 * 4) % 4;
            const int next = kCycleFov[index];
            if (next != g_photoValues.fov) {
                g_photoValues.fov = next;
                PhotoSetStatus("%d mm  FOV %d deg",
                               PhotoFocalFromFov(next), next);
                changed = true;
            }
        }
    }
    if (g_inputPhotoPadRoll) {
        const int delta = g_inputPhotoPadRoll();
        if (delta != 0) {
            const int next = PhotoClampRoll(g_photoValues.roll + delta);
            if (next != g_photoValues.roll) {
                g_photoValues.roll = next;
                changed = true;
            }
        }
    }
    if (g_inputPhotoPadFlags) {
        const unsigned flags = g_inputPhotoPadFlags();
        if (flags & EE_PHOTO_PAD_FLAG_RESET) {
            const int gameplayFov = PhotoGameplayFov();
            if (g_photoValues.fov != gameplayFov) {
                g_photoValues.fov = gameplayFov;
                changed = true;
            }
        }
        if (flags & EE_PHOTO_PAD_FLAG_ROLL_RESET) {
            if (g_photoValues.roll != 0) {
                g_photoValues.roll = 0;
                PhotoSetRollStatus(0);
                changed = true;
            }
        }
        if (flags & EE_PHOTO_PAD_FLAG_ROLL_SNAP) {
            const int next = PhotoNextRollSnap(g_photoValues.roll);
            if (next != g_photoValues.roll) {
                g_photoValues.roll = next;
                PhotoSetRollStatus(next);
                changed = true;
            }
        }
        if (flags & EE_PHOTO_PAD_FLAG_GRID) {
            g_photoValues.grid = (g_photoValues.grid + 1) % 3;
            changed = true;
        }
        if (flags & EE_PHOTO_PAD_FLAG_INTERFACE) {
            g_photoValues.showInterface = g_photoValues.showInterface ? 0 : 1;
            PhotoSetStatus(g_photoValues.showInterface ? "Interface shown"
                                                       : "Interface hidden");
            changed = true;
        }
        if (flags & EE_PHOTO_PAD_FLAG_CAPTURE) {
            TakePhotoCapture(swapChain10);
        }
    }
    if (KeyPressedEdge('R', &g_photoRWasDown)) {
        const int gameplayFov = PhotoGameplayFov();
        if (g_photoValues.fov != gameplayFov) {
            g_photoValues.fov = gameplayFov;
            changed = true;
        }
    }
    static const int kPresetFov[4] = { 74, 54, 40, 24 }; /* 24/35/50/85 mm */
    const int presetKeys[4] = { '1', '2', '3', '4' };
    for (int i = 0; i < 4; ++i) {
        if (KeyPressedEdge(presetKeys[i], &g_photoNumWasDown[i])) {
            if (g_photoValues.fov != kPresetFov[i]) {
                g_photoValues.fov = kPresetFov[i];
                changed = true;
            }
        }
    }
    if (changed) {
        PhotoApplyHubConfiguration();
        FlushPhotoValues(true);
    }
}

/* ---- native menu cursor in every window mode (Wave 1 feedback) ------------
   The game's UI cursor is its own texture (Cursors.Arrow, held in
   GameUISceneClient.CurrentMouseCursor at +0xF4, a 32x32 UITexture). In
   UISceneClient::PostRender the engine checks FViewport::IsFullscreen() right
   after computing the render-cursor state and skips the cursor draw when it
   is false, which is why only exclusive fullscreen ever showed it: display.asi
   correctly tells the engine the viewport is a window in borderless/windowed
   mode. The same PostRender builds a texture draw request from MousePosition
   with the cursor's native size and sends it to UITexture::Draw (the virtual
   at UITexture vtable +0x12C, RVA 0x009AF8C0).

   What the plugin hooks (all byte-verified against this exe; if a check
   fails the synthetic overlay stays as the fallback):
     1. RVA 0x009B67E6: the `je` after the IsFullscreen call is replaced with
        six NOPs, so borderless/windowed take the same cursor draw path as
        fullscreen. The engine's own bRenderCursor / CurrentMouseCursor checks
        still decide whether a cursor belongs on screen.
     2. RVA 0x009AF8C0 (UITexture::Draw, jump hook): picks the cursor draw
        out via the hub's EEInputGetMenuCursorTexture and hides it while the
        hub parks the cursor for a pad takeover (EE_INPUT_UI_CURSOR_SUPPRESSED),
        the panel or Photo Mode owns input.
     3. Arrow Texture2D surface-size getters (Texture2D vtable +0x124/+0x128,
        wrapped lazily when the cursor texture is first seen): the draw
        request's width/height is overwritten inside UITexture::Draw by this
        texture size, so scaling the getters is what scales the drawn cursor.
        Scale = backbufferHeight / 1920 * CursorSize / 100, which keeps the
        documented CursorSize meaning (100% = 18 px at 1080p, 36 px at 4K;
        the 32x32 Arrow texture grows by 36/32 at 2160p). Top-left stays
        anchored at MousePosition.
     4. RVA 0x01189090 (FViewport cursor-position getter, jump hook): only
        for GameUISceneClient's per-frame poll (return address 0x009A670B),
        maps raw client pixels into backbuffer pixels when borderless renders
        below the monitor size (for example 1080p on a 4K desktop). Without this the engine's MousePosition, hover,
        clicks and native cursor were all off by the stretch ratio.

   The native cursor is used instead of the old synthetic overlay arrow in
   all window modes (mouse in menus is always on). */
typedef void (__fastcall *UiTextureDrawFn)(void* self, void* unused,
                                           void* list, void* params);
typedef float (__fastcall *TextureSurfaceSizeFn)(void* self, void* unused);
typedef void (__fastcall *ViewportGetMousePosFn)(void* self, void* unused,
                                                 int* outPos);
UiTextureDrawFn g_realUiTextureDraw = NULL;
TextureSurfaceSizeFn g_realTextureSurfaceWidth = NULL;
TextureSurfaceSizeFn g_realTextureSurfaceHeight = NULL;
ViewportGetMousePosFn g_realViewportGetMousePos = NULL;
void* g_menuCursorArrowTexture = NULL;
bool g_menuCursorArrowHooked = false;
bool g_nativeMenuCursorHooked = false;
bool g_nativeMenuCursorGatePatched = false;
uintptr_t g_nativeCursorBase = 0;
const uintptr_t kRvaUiTextureDraw = 0x009AF8C0u;
const uintptr_t kRvaUiPostRenderCursorGate = 0x009B67E6u;
const uintptr_t kRvaViewportGetMousePos = 0x01189090u;
const uintptr_t kRvaUiMousePositionPollReturn = 0x009A670Bu;

bool QueryMenuCursorBackbufferSize(int* outWidth, int* outHeight) {
    if (g_backend == kPanelBackendDx10 && g_swapChain10) {
        DXGI_SWAP_CHAIN_DESC desc;
        ZeroMemory(&desc, sizeof(desc));
        if (SUCCEEDED(g_swapChain10->GetDesc(&desc)) &&
            desc.BufferDesc.Width > 0 && desc.BufferDesc.Height > 0) {
            if (outWidth) *outWidth = (int)desc.BufferDesc.Width;
            if (outHeight) *outHeight = (int)desc.BufferDesc.Height;
            return true;
        }
    } else if (g_device) {
        IDirect3DSwapChain9* chain = NULL;
        if (SUCCEEDED(g_device->GetSwapChain(0, &chain)) && chain) {
            D3DPRESENT_PARAMETERS present;
            ZeroMemory(&present, sizeof(present));
            const bool ok = SUCCEEDED(chain->GetPresentParameters(&present)) &&
                            present.BackBufferWidth > 0 &&
                            present.BackBufferHeight > 0;
            const int width = (int)present.BackBufferWidth;
            const int height = (int)present.BackBufferHeight;
            chain->Release();
            if (ok) {
                if (outWidth) *outWidth = width;
                if (outHeight) *outHeight = height;
                return true;
            }
        }
    }
    return false;
}

float MenuCursorBackbufferHeight() {
    int width = 0, height = 0;
    if (QueryMenuCursorBackbufferSize(&width, &height) && height > 0) {
        return (float)height;
    }
    return g_autoScale > 0.1f ? g_autoScale * 1080.0f : 1080.0f;
}

float MenuCursorScale() {
    float scale = (MenuCursorBackbufferHeight() / 1920.0f) *
        ((float)g_inputValues.menuCursorSize / 100.0f);
    if (scale < 0.05f) scale = 0.05f;
    if (scale > 8.0f) scale = 8.0f;
    return scale;
}

bool IsMenuCursorTexture(void* self) {
    if (!self) {
        return false;
    }
    ResolveInputHub();
    void* cursorTexture = g_inputGetMenuCursorTexture
        ? g_inputGetMenuCursorTexture() : NULL;
    return cursorTexture && self == cursorTexture;
}

/* How the native cursor actually gets its drawn size:
   UISceneClient::PostRender first asks the cursor UITexture for its image size
   and fills a draw request (X, Y, width, height = MousePosition + 32x32), then
   calls UITexture::Draw. Inside Draw, its helper (RVA 0x009A7360) looks at the
   request context's explicit-size fields (+0x20/+0x24) or, when those are 0,
   asks the underlying ImageTexture (Texture2D, UITexture +0xCC) for
   GetSurfaceWidth/GetSurfaceHeight (Texture2D vtable +0x124/+0x128) and
   overwrites the local width/height with that result. Changing the request's
   width/height (or UITexture::GetImageSize) is therefore overwritten before
   anything is drawn; scaling the Arrow Texture2D's surface-size getters is
   what resizes the cursor. Those two shared vtable slots are wrapped lazily
   when the cursor texture is first seen; every other Texture2D forwards
   straight through. */
float __fastcall ArrowTextureWidthDetour(void* self, void* unused) {
    const float width = g_realTextureSurfaceWidth
        ? g_realTextureSurfaceWidth(self, unused) : 0.0f;
    if (self && self == g_menuCursorArrowTexture) {
        return width * MenuCursorScale();
    }
    return width;
}

float __fastcall ArrowTextureHeightDetour(void* self, void* unused) {
    const float height = g_realTextureSurfaceHeight
        ? g_realTextureSurfaceHeight(self, unused) : 0.0f;
    if (self && self == g_menuCursorArrowTexture) {
        return height * MenuCursorScale();
    }
    return height;
}

void EnsureMenuCursorArrowHooked(void* cursorTexture) {
    if (g_menuCursorArrowHooked || !cursorTexture) {
        return;
    }
    void* arrowTexture =
        *(void* const*)((const unsigned char*)cursorTexture + 0xCC);
    if (!arrowTexture) {
        return;
    }
    void** vtable = *(void***)arrowTexture;
    if (!vtable) {
        return;
    }
    void* previousWidth = hook::PatchVtable(
        vtable, 0x124 / 4, (void*)&ArrowTextureWidthDetour);
    if (!previousWidth) {
        Log(EE_LEVEL_WARN, "hudgui: could not hook the cursor texture's width "
            "getter - native cursor scaling left off");
        return;
    }
    g_realTextureSurfaceWidth = (TextureSurfaceSizeFn)previousWidth;
    void* previousHeight = hook::PatchVtable(
        vtable, 0x128 / 4, (void*)&ArrowTextureHeightDetour);
    if (!previousHeight) {
        Log(EE_LEVEL_WARN, "hudgui: could not hook the cursor texture's height "
            "getter - native cursor scaling left off");
        return;
    }
    g_realTextureSurfaceHeight = (TextureSurfaceSizeFn)previousHeight;
    g_menuCursorArrowTexture = arrowTexture;
    g_menuCursorArrowHooked = true;
    Log(EE_LEVEL_INFO, "hudgui: native cursor texture hooked (Arrow "
        "Texture2D %08X, surface-size getters +0x124/+0x128)",
        (unsigned)(uintptr_t)arrowTexture);
}

/* In borderless mode with a render size below the monitor (for example
   1080p on a 4K monitor) display.asi stretches a 1920x1080 backbuffer over
   the 3840x2160 window, while the game fills UISceneClient.MousePosition
   from FViewport::GetCursorPosition (RVA 0x01189090) in raw client pixels.
   Hover, clicks and the engine-drawn cursor would all be off by that ratio.
   This hook only adjusts the call made by GameUISceneClient's per-frame
   mouse update (return address RVA 0x009A670B), mapping client pixels into
   backbuffer pixels; other viewport callers
   (gameplay mouse look) are untouched. */
void __fastcall ViewportGetMousePosDetour(void* self, void* unused,
                                          int* outPos) {
    if (g_realViewportGetMousePos) {
        g_realViewportGetMousePos(self, unused, outPos);
    }
    if (!outPos || !self || !g_nativeCursorBase ||
        _ReturnAddress() != (void*)(g_nativeCursorBase +
                                    kRvaUiMousePositionPollReturn)) {
        return;
    }
    int backWidth = 0, backHeight = 0;
    if (!QueryMenuCursorBackbufferSize(&backWidth, &backHeight) ||
        backWidth <= 0 || backHeight <= 0) {
        return;
    }
    const HWND hwnd = *(const HWND*)((const unsigned char*)self + 0x64);
    RECT client = { 0, 0, 0, 0 };
    if (!hwnd || !GetClientRect(hwnd, &client)) {
        return;
    }
    const int clientWidth = client.right - client.left;
    const int clientHeight = client.bottom - client.top;
    if (clientWidth <= 0 || clientHeight <= 0 ||
        (clientWidth == backWidth && clientHeight == backHeight)) {
        return;
    }
    const float sx = (float)backWidth / (float)clientWidth;
    const float sy = (float)backHeight / (float)clientHeight;
    outPos[0] = (int)lroundf((float)outPos[0] * sx);
    outPos[1] = (int)lroundf((float)outPos[1] * sy);
    static bool logged = false;
    if (!logged) {
        logged = true;
        Log(EE_LEVEL_INFO, "hudgui: menu mouse coordinates mapped from "
            "%dx%d client to %dx%d backbuffer (%.3fx/%.3fx)",
            clientWidth, clientHeight, backWidth, backHeight, sx, sy);
    }
}

void __fastcall UiTextureDrawDetour(void* self, void* unused, void* list,
                                    void* params) {
    if (self && IsMenuCursorTexture(self)) {
        bool draw = true;
        if (!g_nativeMenuCursorGatePatched) {
            /* Gate patch failed: the engine only draws in fullscreen;
               the synthetic overlay fallback covers every mode. */
            draw = false;
        } else {
            const unsigned bits = g_inputGetUiState
                ? g_inputGetUiState() : 0;
            if (g_open || g_photoActive ||
                (bits & (EE_INPUT_UI_BLOCKED |
                         EE_INPUT_UI_CURSOR_SUPPRESSED)) != 0) {
                draw = false;
            }
        }
        if (!draw) {
            return;
        }
        EnsureMenuCursorArrowHooked(self);
        static bool logged = false;
        if (!logged) {
            logged = true;
            Log(EE_LEVEL_INFO, "hudgui: native menu cursor in every "
                "window mode (render height %.0f px, CursorSize %d%% "
                "-> %.2fx)", MenuCursorBackbufferHeight(),
                g_inputValues.menuCursorSize, MenuCursorScale());
        }
    }
    if (g_realUiTextureDraw) {
        g_realUiTextureDraw(self, unused, list, params);
    }
}

bool InstallNativeMenuCursorHooks(uintptr_t base) {
    if (!base) {
        return false;
    }
    unsigned char* drawTarget = (unsigned char*)(base + kRvaUiTextureDraw);
    /* sub esp,0x68; mov eax,[0x0234BA00] (8 position-independent bytes). */
    static const unsigned char expectedDraw[8] = {
        0x83, 0xEC, 0x68, 0xA1, 0x00, 0xBA, 0x34, 0x02
    };
    for (int i = 0; i < 8; ++i) {
        if (drawTarget[i] != expectedDraw[i]) {
            Log(EE_LEVEL_WARN, "hudgui: UITexture::Draw at %08X does not match "
                "this build - native menu cursor scaling left off (synthetic "
                "overlay stays)", (unsigned)(uintptr_t)drawTarget);
            return false;
        }
    }
    unsigned char* gate = (unsigned char*)(base + kRvaUiPostRenderCursorGate);
    /* je 0x009B6A00 after the FViewport::IsFullscreen call. */
    static const unsigned char expectedGate[6] = {
        0x0F, 0x84, 0x14, 0x02, 0x00, 0x00
    };
    for (int i = 0; i < 6; ++i) {
        if (gate[i] != expectedGate[i]) {
            Log(EE_LEVEL_WARN, "hudgui: cursor fullscreen gate at %08X does not "
                "match this build - native menu cursor left off (synthetic "
                "overlay stays)", (unsigned)(uintptr_t)gate);
            return false;
        }
    }
    unsigned char* mousePosTarget =
        (unsigned char*)(base + kRvaViewportGetMousePos);
    /* sub esp,8; push esi; lea eax,[esp+4] (8 position-independent bytes). */
    static const unsigned char expectedMousePos[8] = {
        0x83, 0xEC, 0x08, 0x56, 0x8D, 0x44, 0x24, 0x04
    };
    for (int i = 0; i < 8; ++i) {
        if (mousePosTarget[i] != expectedMousePos[i]) {
            Log(EE_LEVEL_WARN, "hudgui: FViewport::GetCursorPosition at %08X "
                "does not match this build - menu mouse coordinate scaling in "
                "non-native borderless sizes left off",
                (unsigned)(uintptr_t)mousePosTarget);
            return false;
        }
    }
    g_nativeCursorBase = base;
    void* mouseTrampoline = hook::InstallJmpHook(
        mousePosTarget, (void*)&ViewportGetMousePosDetour, 8);
    if (!mouseTrampoline) {
        Log(EE_LEVEL_WARN, "hudgui: could not hook FViewport mouse position - "
            "menu mouse coordinate scaling in non-native borderless sizes left "
            "off");
        return false;
    }
    g_realViewportGetMousePos = (ViewportGetMousePosFn)mouseTrampoline;
    void* trampoline = hook::InstallJmpHook(drawTarget,
                                            (void*)&UiTextureDrawDetour, 8);
    if (!trampoline) {
        Log(EE_LEVEL_WARN, "hudgui: could not hook UITexture::Draw - native "
            "menu cursor scaling left off (synthetic overlay stays)");
        return false;
    }
    g_realUiTextureDraw = (UiTextureDrawFn)trampoline;
    g_nativeMenuCursorHooked = true;
    static const unsigned char nops[6] = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
    if (!hook::WriteBytes(gate, nops, 6)) {
        Log(EE_LEVEL_WARN, "hudgui: could not patch the cursor fullscreen gate "
            "- native cursor stays fullscreen-only (synthetic overlay covers "
            "borderless/windowed)");
        return true;
    }
    g_nativeMenuCursorGatePatched = true;
    Log(EE_LEVEL_INFO, "hudgui: native menu cursor hooked (UITexture::Draw at "
        "%08X, fullscreen gate at %08X, mouse position at %08X); "
        "borderless/windowed cursor enabled, scaled by CursorSize",
        (unsigned)(uintptr_t)drawTarget, (unsigned)(uintptr_t)gate,
        (unsigned)(uintptr_t)mousePosTarget);
    return true;
}

void RunPanelFrame(HWND window, IDXGISwapChain* swapChain10) {
    /* Count every presented frame even when the panel is closed and the
       hidden-panel fast path below returns early; hudscale.asi reads this to
       batch subtitle lines drawn inside one frame. */
    InterlockedIncrement(&g_presentFrameCounter);
    if (!g_settings.enabled) {
        return;
    }
    const bool dx10 = (g_backend == kPanelBackendDx10);
    if (!g_imguiReady) {
        if (dx10) {
            if (!g_dx10InitTried && g_device10 && window) {
                g_dx10InitTried = true;
                InitialiseImGui10(window, g_device10);
            }
        } else if (g_device) {
            D3DDEVICE_CREATION_PARAMETERS params;
            if (SUCCEEDED(g_device->GetCreationParameters(&params)) &&
                params.hFocusWindow) {
                InitialiseImGui(params.hFocusWindow, g_device);
            }
        }
    }

    if (!g_imguiReady) {
        return;
    }

    const bool foreground = !g_window || GetForegroundWindow() == g_window;
    const bool down = foreground &&
        (GetAsyncKeyState(g_settings.toggleKey) & 0x8000) != 0;
    if (down && !g_keyWasDown) {
        ApplyPanelOpen(!g_open);
    }
    g_keyWasDown = down;

    /* Photo Mode toggle (P or Select+R3) and in-photo hotkeys. The hub
       consumes the gamepad chord and exposes it as a counter. */
    ResolveInputHub();
    bool photoToggleRequest = false;
    const bool photoP = KeyPressedEdge('P', &g_photoPWasDown);
    if (!g_open && foreground && g_photoValues.enabled && photoP &&
        !GetAsyncKeyState(VK_CONTROL) && !GetAsyncKeyState(VK_MENU)) {
        photoToggleRequest = true;
    }
    if (g_inputTakePhotoChord) {
        const unsigned chord = g_inputTakePhotoChord();
        if (chord && !g_open && foreground && g_photoValues.enabled) {
            photoToggleRequest = true;
        }
    }
    if (photoToggleRequest) {
        if (g_photoActive) {
            ExitPhotoMode(false);
        } else {
            EnterPhotoMode();
        }
    }
    if (g_photoActive && g_inputPhotoGetState &&
        GetTickCount() - g_photoEnterTick > 2000 &&
        !(g_inputPhotoGetState() & EE_INPUT_PHOTO_STATE_DEBUG_ACTIVE)) {
        ExitPhotoMode(true);
    }
    if (g_photoActive && foreground) {
        HandlePhotoHotkeys(swapChain10);
    }
    if (g_photoActive) {
        PollPhotoFrameSteps();
    }

    /* Menu-in-menus cursor overlay (Wave 1): shown while the game's UI is in
       keyboard/mouse mode and expects a cursor, outside gameplay. The panel,
       when open, draws its own cursor instead. */
    const unsigned uiState = g_inputGetUiState ? g_inputGetUiState() : 0;
    const bool mouseIsUiDevice =
        (uiState & EE_INPUT_UI_HOTSWAP_MOUSE) ||
        !(uiState & EE_INPUT_UI_PAD_CONNECTED);
    /* Once the native cursor hooks are active the engine draws (and this
       plugin scales) the game's own cursor in every window mode, so the
       synthetic overlay arrow is only a fallback for an unsupported exe. */
    const bool menuCursor = !g_open && !g_photoActive &&
        !g_nativeMenuCursorGatePatched &&
        (uiState & EE_INPUT_UI_MENU_MOUSE_ON) &&
        (uiState & EE_INPUT_UI_FOREGROUND) &&
        !(uiState & EE_INPUT_UI_BLOCKED) &&
        !(uiState & EE_INPUT_UI_CURSOR_SUPPRESSED) &&
        mouseIsUiDevice &&
        (uiState & EE_INPUT_UI_RENDER_CURSOR);
    /* Hidden-panel fast path: with the panel closed, the stats box off and no
       menu cursor overlay to draw, there is nothing to draw, so skip ImGui's
       frame, font atlas upload and full-screen overlay pass entirely. The
       keyboard toggle above and a direct XInput poll cover opening; once open
       the normal ImGui path takes over. */
    if (!g_open && !g_settings.statsAlways && !menuCursor && !g_photoActive) {
        if (g_hudFlushFailed) FlushHudValues(true);
        if (g_displayFlushFailed) FlushDisplayValues(true);
        if (g_visualFlushFailed) FlushVisualValues(true);
        if (g_frameFlushFailed) FlushFrameValues(true);
        if (g_inputFlushFailed) FlushInputValues(true);
        if (g_photoFlushFailed) FlushPhotoValues(true);
        if (g_audioFlushFailed) FlushAudioValues(true);
        if (g_comfortFlushFailed) FlushComfortValues(true);
        bool padCombo = false;
        if (foreground) {
            for (DWORD index = 0; index < XUSER_MAX_COUNT && !padCombo;
                 ++index) {
                /* Polling an empty slot is slow, so look again only every
                   two seconds. */
                static DWORD emptySince[XUSER_MAX_COUNT] = { 0 };
                const DWORD now = GetTickCount();
                if (emptySince[index] && now - emptySince[index] < 2000) {
                    continue;
                }
                XINPUT_STATE state;
                ZeroMemory(&state, sizeof(state));
                if (PollRawPad(index, &state) != ERROR_SUCCESS) {
                    emptySince[index] = now ? now : 1;
                    continue;
                }
                emptySince[index] = 0;
                const WORD buttons = state.Gamepad.wButtons;
                if ((buttons & XINPUT_GAMEPAD_LEFT_THUMB) &&
                    (buttons & XINPUT_GAMEPAD_RIGHT_THUMB)) {
                    padCombo = true;
                }
            }
        }
        if (padCombo && !g_padToggleHeld) {
            ApplyPanelOpen(true);
        }
        g_padToggleHeld = padCombo;
        if (!g_open) {
            return;
        }
    }

    /* The game hides the system cursor and keeps it hidden, so a single
       ShowCursor on open is cancelled a frame later - which is why the
       pointer was invisible over the panel. A solid pointer is drawn into the
       back buffer after the panel, and the system one is pushed back down
       every frame while the panel is open so the two never appear together. */
    ImGui::GetIO().MouseDrawCursor = false;
    if (g_open) {
        while (ShowCursor(FALSE) >= 0) { }
    }

    if (!dx10) {
        ImGui_ImplDX9_NewFrame();
    }
    ImGui_ImplWin32_NewFrame();

    /* In borderless mode the window client is the monitor (for example
       2560x1440) while the backbuffer is the render resolution (for example
       3840x2160, or larger with supersampling). The Win32 backend sizes ImGui
       from the window, so size the overlay from the actual backbuffer. The
       mouse is scaled in PanelWndProc, before the backend queues it: writing
       io.MousePos here is overwritten when ImGui::NewFrame processes the
       event queue. */
    unsigned backbufferWidth = 0;
    unsigned backbufferHeight = 0;
    if (dx10) {
        if (swapChain10) {
            DXGI_SWAP_CHAIN_DESC desc;
            ZeroMemory(&desc, sizeof(desc));
            if (SUCCEEDED(swapChain10->GetDesc(&desc)) &&
                desc.BufferDesc.Width > 0 && desc.BufferDesc.Height > 0) {
                backbufferWidth = desc.BufferDesc.Width;
                backbufferHeight = desc.BufferDesc.Height;
            }
        }
    } else if (g_device) {
        IDirect3DSwapChain9* chain = NULL;
        D3DPRESENT_PARAMETERS present;
        ZeroMemory(&present, sizeof(present));
        if (SUCCEEDED(g_device->GetSwapChain(0, &chain)) && chain) {
            if (SUCCEEDED(chain->GetPresentParameters(&present)) &&
                present.BackBufferWidth > 0 && present.BackBufferHeight > 0) {
                backbufferWidth = present.BackBufferWidth;
                backbufferHeight = present.BackBufferHeight;
            }
            chain->Release();
        }
    }
    if (backbufferWidth > 0 && backbufferHeight > 0) {
        g_autoScale = (float)backbufferHeight / 1080.0f;
        RecomputeUiScale();
        ImGuiIO& io = ImGui::GetIO();
        const float windowW = io.DisplaySize.x;
        const float windowH = io.DisplaySize.y;
        g_panelWindowWidth = (unsigned)windowW;
        g_panelWindowHeight = (unsigned)windowH;
        g_panelBackbufferWidth = backbufferWidth;
        g_panelBackbufferHeight = backbufferHeight;
        if (windowW > 0.0f && windowH > 0.0f &&
            ((unsigned)windowW != backbufferWidth ||
             (unsigned)windowH != backbufferHeight)) {
            io.DisplaySize = ImVec2((float)backbufferWidth,
                                    (float)backbufferHeight);
            static bool logged = false;
            if (!logged) {
                logged = true;
                Log(EE_LEVEL_INFO, "hudgui: overlay sized to the "
                    "%ux%u backbuffer (window %gx%g)",
                    backbufferWidth, backbufferHeight, windowW, windowH);
            }
        }
    }

    UpdateFrameStats();
    if (g_open || g_settings.statsAlways) {
        UpdateSystemStats(dx10 ? NULL : g_device);
    }
    /* NewFrame processes the B/Start/Escape cancel request. Remember
       whether a widget or popup was open beforehand so B closes a
       combo/slider first and the panel only on the next press. */
    g_hadActiveOrPopup =
        ImGui::IsAnyItemActive() ||
        ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId |
                                   ImGuiPopupFlags_AnyPopupLevel);
    ImGui::NewFrame();

    {
        ImGuiIO& padIo = ImGui::GetIO();
        const bool padActive =
            (padIo.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) != 0 &&
            (padIo.BackendFlags & ImGuiBackendFlags_HasGamepad) != 0;
        static int lastPadActive = -1;
        const int padState = padActive ? 1 : 0;
        if (padState != lastPadActive) {
            lastPadActive = padState;
            Log(EE_LEVEL_INFO, "hudgui: gamepad %s",
                padActive ? "detected" : "not available");
        }
        const bool padCombo = foreground && padActive &&
            ImGui::IsKeyDown(ImGuiKey_GamepadL3) &&
            ImGui::IsKeyDown(ImGuiKey_GamepadR3);
        if (padCombo && !g_padToggleHeld) {
            ApplyPanelOpen(!g_open);
        }
        g_padToggleHeld = padCombo;
    }

    const bool wasOpen = g_open;
    DrawPanel();
    if (g_pendingUiScale) {
        g_pendingUiScale = false;
        RecomputeUiScale();
    }
    if (wasOpen && !g_open) {
        /* Closed with the title-bar X, not the F10 key: flush and put
           the system cursor back. */
        FlushHudValues(true);
        FlushDisplayValues(true);
        FlushVisualValues(true);
        FlushFrameValues(true);
        FlushInputValues(true);
        FlushPhotoValues(true);
        FlushAudioValues(true);
        FlushComfortValues(true);
        SetCursorVisible(true);
    }
    ImVec2 menuCursorPos(0.0f, 0.0f);
    float menuCursorScale = 1.0f;
    bool haveMenuCursorPos = false;
    if (menuCursor && g_window) {
        POINT pointer = { 0, 0 };
        RECT client = { 0, 0, 0, 0 };
        const ImGuiIO& cursorIo = ImGui::GetIO();
        if (GetCursorPos(&pointer) && ScreenToClient(g_window, &pointer) &&
            GetClientRect(g_window, &client)) {
            const float clientW = (float)(client.right - client.left);
            const float clientH = (float)(client.bottom - client.top);
            if (clientW > 0.0f && clientH > 0.0f &&
                cursorIo.DisplaySize.x > 0.0f && cursorIo.DisplaySize.y > 0.0f) {
                menuCursorPos.x = (float)pointer.x * cursorIo.DisplaySize.x / clientW;
                menuCursorPos.y = (float)pointer.y * cursorIo.DisplaySize.y / clientH;
                haveMenuCursorPos = true;
            }
        }
        menuCursorScale = g_autoScale *
            ((float)g_inputValues.menuCursorSize / 100.0f);
        if (menuCursorScale < 0.25f) {
            menuCursorScale = 0.25f;
        }
    }
    if (dx10) {
        if (g_open) {
            ImGuiIO& io = ImGui::GetIO();
            const ImVec2 mp = io.MousePos;
            if (mp.x > -100000.0f && mp.y > -100000.0f &&
                mp.x < io.DisplaySize.x + 64.0f &&
                mp.y < io.DisplaySize.y + 64.0f) {
                AddPanelCursor10(mp, g_uiScale > 1.0f ? g_uiScale : 1.0f);
            }
        } else if (menuCursor && haveMenuCursorPos) {
            AddPanelCursor10(menuCursorPos, menuCursorScale);
        }
    }
    if (g_photoActive) {
        DrawPhotoOverlay();
    }
    ImGui::Render();

    if (dx10) {
        RenderImGui10(swapChain10, ImGui::GetDrawData());
    } else if (g_device) {
        g_device->SetVertexDeclaration(NULL);
        g_device->SetPixelShader(NULL);
        ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
        if (g_open) {
            ImGuiIO& io = ImGui::GetIO();
            const ImVec2 mp = io.MousePos;
            if (mp.x > -100000.0f && mp.y > -100000.0f &&
                mp.x < io.DisplaySize.x + 64.0f &&
                mp.y < io.DisplaySize.y + 64.0f) {
                DrawPanelCursor(g_device, mp,
                                g_uiScale > 1.0f ? g_uiScale : 1.0f);
            }
        } else if (menuCursor && haveMenuCursorPos) {
            DrawPanelCursor(g_device, menuCursorPos, menuCursorScale);
        }
    }
}

HRESULT STDMETHODCALLTYPE PresentDetour(IDirect3DDevice9* device, const RECT* source,
                                        const RECT* dest, HWND window,
                                        const RGNDATA* dirty) {
    if (g_settings.enabled && device) {
        g_device = device;
        RunPanelFrame(window, NULL);
    }
    if (!g_realPresent) {
        return D3DERR_INVALIDCALL;
    }
    return g_realPresent(device, source, dest, window, dirty);
}

/* ---- Direct3D 10 path ------------------------------------------------------
   Only installed when the game is actually going to run its D3D10 renderer
   (-d3d10 or AllowD3D10=True), so a D3D9 run never loads d3d10.dll or dxgi.dll
   or installs these hooks. display.asi composites its HUD overlay and then
   calls EEHudGuiRender10 from its own D3D10 Present detour. */
typedef HRESULT (WINAPI *D3D10CreateDevicePanelFn)(
    IDXGIAdapter*, D3D10_DRIVER_TYPE, HMODULE, UINT, UINT, ID3D10Device**);
typedef HRESULT (WINAPI *CreateDXGIFactoryPanelFn)(REFIID, void**);
typedef HRESULT (STDMETHODCALLTYPE *CreateSwapChainPanelFn)(
    IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);

D3D10CreateDevicePanelFn g_realD3D10CreateDevice = NULL;
CreateDXGIFactoryPanelFn g_realCreateDXGIFactory10 = NULL;
CreateSwapChainPanelFn g_realCreateSwapChain10 = NULL;

HRESULT WINAPI D3D10CreateDevicePanelDetour(IDXGIAdapter* adapter,
                                            D3D10_DRIVER_TYPE driverType,
                                            HMODULE software, UINT flags,
                                            UINT sdkVersion,
                                            ID3D10Device** device) {
    if (!g_realD3D10CreateDevice) {
        return E_FAIL;
    }
    const HRESULT result = g_realD3D10CreateDevice(adapter, driverType,
                                                   software, flags, sdkVersion,
                                                   device);
    if (SUCCEEDED(result) && device && *device) {
        /* The game creates and releases a probe device first; remember the
           latest one, and prefer the device passed to CreateSwapChain below
           when the real swap chain is created. */
        if (g_lastDevice10 != *device) {
            if (g_lastDevice10) {
                g_lastDevice10->Release();
            }
            g_lastDevice10 = *device;
            g_lastDevice10->AddRef();
        }
    }
    return result;
}

HRESULT STDMETHODCALLTYPE CreateSwapChainPanelDetour(
    IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc,
    IDXGISwapChain** swapChain) {
    if (!g_realCreateSwapChain10) {
        return DXGI_ERROR_INVALID_CALL;
    }
    const HRESULT result = g_realCreateSwapChain10(factory, device, desc,
                                                    swapChain);
    if (SUCCEEDED(result) && swapChain && *swapChain) {
        if (g_swapChain10 != *swapChain) {
            ReleaseImGui10RtvCache();
            if (g_swapChain10) {
                g_swapChain10->Release();
            }
            g_swapChain10 = *swapChain;
            g_swapChain10->AddRef();
        }
        /* The IUnknown* DXGI receives in CreateSwapChain is not the
           ID3D10Device pointer the game calls (under ReShade it is the inner
           device pointer, 0x10 before the wrapper). Draw through the device
           returned by D3D10CreateDevice, which is the one the engine and
           display.asi use. */
        ID3D10Device* activeDevice = g_lastDevice10;
        if (!activeDevice) {
            activeDevice = (ID3D10Device*)device;
        }
        if (activeDevice && g_device10 != activeDevice) {
            ReleaseImGui10RtvCache();
            if (g_device10) {
                g_device10->Release();
            }
            g_device10 = activeDevice;
            g_device10->AddRef();
        }
        g_backend = kPanelBackendDx10;
        if (desc && desc->OutputWindow) {
            g_d3d10PanelWindow = desc->OutputWindow;
        }
        static bool logged = false;
        if (!logged) {
            logged = true;
            Log(EE_LEVEL_INFO, "hudgui: D3D10 swap chain %08X %ux%u %s "
                "(device %08X, window %08X); the panel renders from display's "
                "D3D10 Present", (unsigned)(uintptr_t)*swapChain,
                desc ? desc->BufferDesc.Width : 0u,
                desc ? desc->BufferDesc.Height : 0u,
                (desc && desc->Windowed) ? "windowed" : "fullscreen",
                (unsigned)(uintptr_t)activeDevice,
                (unsigned)(uintptr_t)g_d3d10PanelWindow);
        }
    }
    return result;
}

HRESULT WINAPI CreateDXGIFactoryPanelDetour(REFIID riid, void** factory) {
    if (!g_realCreateDXGIFactory10) {
        return E_FAIL;
    }
    const HRESULT result = g_realCreateDXGIFactory10(riid, factory);
    if (SUCCEEDED(result) && factory && *factory) {
        void** vtable = *(void***)*factory;
        if (vtable && vtable[10] != (void*)&CreateSwapChainPanelDetour) {
            void* previous = hook::PatchVtable(
                vtable, 10, (void*)&CreateSwapChainPanelDetour);
            if (previous) {
                g_realCreateSwapChain10 = (CreateSwapChainPanelFn)previous;
                Log(EE_LEVEL_INFO, "hudgui: DXGI CreateSwapChain hooked for the "
                    "D3D10 panel");
            }
        }
    }
    return result;
}

bool CommandLineMentionsD3D10Panel() {
    const char* commandLine = GetCommandLineA();
    if (!commandLine) {
        return false;
    }
    for (const char* p = commandLine; *p; ++p) {
        if (_strnicmp(p, "d3d10", 5) == 0) {
            return true;
        }
    }
    return false;
}

bool WantsD3D10Panel() {
    if (CommandLineMentionsD3D10Panel()) {
        return true;
    }
    char documents[MAX_PATH] = { 0 };
    if (FAILED(SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL, 0, documents))) {
        return false;
    }
    char path[MAX_PATH];
    if (_snprintf_s(path, sizeof(path), _TRUNCATE,
                    "%s\\My Games\\UnrealEngine3\\MonkeyGame\\Config\\MonkeyEngine.ini",
                    documents) < 0) {
        return false;
    }
    char value[32] = { 0 };
    GetPrivateProfileStringA("SystemSettings", "AllowD3D10", "", value,
                             sizeof(value), path);
    if (!value[0]) {
        return false;
    }
    return !(_stricmp(value, "false") == 0 || strcmp(value, "0") == 0);
}

} // namespace

extern "C" __declspec(dllexport) int __cdecl EEPluginInitialize(const EELoaderApi* api) {
    if (!api || api->version < EE_LOADER_API_VERSION) {
        return 0;
    }
    g_api = api;

    const std::string directory = ModuleDirectory();
    g_iniPath = directory.empty() ? std::string() : directory + "\\hudgui.ini";
    g_hudIniPath = directory.empty() ? std::string() : directory + "\\hudscale.ini";
    g_displayIniPath = directory.empty() ? std::string() : directory + "\\display.ini";
    g_visualsIniPath = directory.empty() ? std::string() : directory + "\\visuals.ini";
    g_framecapIniPath = directory.empty() ? std::string() : directory + "\\framecap.ini";
    g_inputIniPath = directory.empty() ? std::string() : directory + "\\input.ini";
    g_photoIniPath = directory.empty() ? std::string() : directory + "\\photo.ini";
    g_audioIniPath = directory.empty() ? std::string() : directory + "\\audio.ini";
    g_comfortIniPath = directory.empty() ? std::string() : directory + "\\comfort.ini";
    g_glyphsIniPath = directory.empty() ? std::string() : directory + "\\glyphs.ini";
    if (!directory.empty()) {
        const size_t slash = directory.find_last_of("\\/");
        g_logFolder = (slash == std::string::npos) ? directory
                                                   : directory.substr(0, slash);
        g_logPath = g_logFolder + "\\EnslavedEnhanced.log";
    }
    LoadFrameValues();
    LoadVisualValues();
    LoadInputValues();
    if (!g_photoIniPath.empty() &&
        GetFileAttributesA(g_photoIniPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        HANDLE file = CreateFileA(g_photoIniPath.c_str(), GENERIC_WRITE, 0, NULL,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, kPhotoIniDefaults, (DWORD)strlen(kPhotoIniDefaults),
                      &written, NULL);
            CloseHandle(file);
        }
    }
    if (!g_audioIniPath.empty() &&
        GetFileAttributesA(g_audioIniPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        HANDLE file = CreateFileA(g_audioIniPath.c_str(), GENERIC_WRITE, 0, NULL,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, kAudioIniDefaults, (DWORD)strlen(kAudioIniDefaults),
                      &written, NULL);
            CloseHandle(file);
        }
    }
    if (!g_comfortIniPath.empty() &&
        GetFileAttributesA(g_comfortIniPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        HANDLE file = CreateFileA(g_comfortIniPath.c_str(), GENERIC_WRITE, 0, NULL,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, kComfortIniDefaults, (DWORD)strlen(kComfortIniDefaults),
                      &written, NULL);
            CloseHandle(file);
        }
    }
    LoadPhotoValues();
    LoadAudioValues();
    LoadComfortValues();
    LoadBindingValues();
    WriteDefaultIniIfMissing(g_iniPath);
    LoadSettings(g_iniPath);

    if (!g_settings.enabled) {
        Log(EE_LEVEL_INFO, "hudgui: disabled in hudgui.ini");
        return 1;
    }

    const uintptr_t mainModule = (uintptr_t)GetModuleHandleA(NULL);

    g_realSetCursorPos = (SetCursorPosFn)hook::PatchIat(
        mainModule, "user32.dll", "SetCursorPos", (void*)&SetCursorPosDetour);
    g_realClipCursor = (ClipCursorFn)hook::PatchIat(
        mainModule, "user32.dll", "ClipCursor", (void*)&ClipCursorDetour);
    if (!g_realSetCursorPos || !g_realClipCursor) {
        Log(EE_LEVEL_WARN, "hudgui: could not intercept the game's cursor "
            "warp/clip imports");
    }

    /* Native menu cursor in borderless/windowed (RVA-verified engine patches;
       no-ops with a warning when the exe does not match). */
    InstallNativeMenuCursorHooks(mainModule);

    /* Input capture/blocking and the L3+R3 F10 chord are owned by the shared
       input hub (input.asi); hudgui resolves its exports on first use. */

    if (WantsD3D10Panel()) {
        void* previousFactory = hook::PatchDelayIat(
            mainModule, "dxgi.dll", "CreateDXGIFactory",
            (void*)&CreateDXGIFactoryPanelDetour);
        void* previousDevice = hook::PatchDelayIat(
            mainModule, "d3d10.dll", "D3D10CreateDevice",
            (void*)&D3D10CreateDevicePanelDetour);
        g_realCreateDXGIFactory10 = (CreateDXGIFactoryPanelFn)previousFactory;
        g_realD3D10CreateDevice = (D3D10CreateDevicePanelFn)previousDevice;
        if (!g_realCreateDXGIFactory10) {
            HMODULE dxgi = GetModuleHandleA("dxgi.dll");
            if (!dxgi) {
                dxgi = LoadLibraryA("dxgi.dll");
            }
            g_realCreateDXGIFactory10 = (CreateDXGIFactoryPanelFn)(dxgi
                ? GetProcAddress(dxgi, "CreateDXGIFactory") : NULL);
        }
        if (!g_realD3D10CreateDevice) {
            HMODULE d3d10 = GetModuleHandleA("d3d10.dll");
            if (!d3d10) {
                d3d10 = LoadLibraryA("d3d10.dll");
            }
            g_realD3D10CreateDevice = (D3D10CreateDevicePanelFn)(d3d10
                ? GetProcAddress(d3d10, "D3D10CreateDevice") : NULL);
        }
        if (!g_realCreateDXGIFactory10 || !g_realD3D10CreateDevice) {
            Log(EE_LEVEL_ERROR, "hudgui: D3D10 or DXGI entry points not found "
                "- no panel on the D3D10 path");
            return 0;
        }
        Log(EE_LEVEL_INFO, "hudgui: D3D10 panel armed (v%s, DXVK edition; "
            "AllowD3D10 / -d3d10); panel enabled, toggle key %02X, scale %u%%, "
            "editing %s", EE_VERSION, g_settings.toggleKey, g_settings.uiScale,
            g_hudIniPath.c_str());
        return 1;
    }

    g_realDirect3DCreate9 = (Direct3DCreate9Fn)hook::PatchIat(
        mainModule, "d3d9.dll", "Direct3DCreate9", (void*)&Direct3DCreate9Detour);
    if (!g_realDirect3DCreate9) {
        Log(EE_LEVEL_ERROR, "hudgui: Direct3DCreate9 is not in the import table "
            "- no panel");
        return 0;
    }

    Log(EE_LEVEL_INFO, "hudgui: panel enabled (v%s), toggle key %02X, scale %u%%, "
        "language %s (%s, setting %s), updating %s", EE_VERSION,
        g_settings.toggleKey, g_settings.uiScale,
        kUiLanguages[g_panelLanguage].code, kUiLanguages[g_panelLanguage].nativeName,
        g_settings.language, g_hudIniPath.c_str());
    return 1;
}

/* Called by display.asi before IDXGISwapChain::ResizeBuffers. DXGI requires
   every reference to the old backbuffer (including an RTV) to be released
   before the resize, or ResizeBuffers fails with DXGI_ERROR_INVALID_CALL. */
extern "C" __declspec(dllexport) void __cdecl EEHudGuiReleaseD3D10BackBuffer() {
    ReleaseImGui10RtvCache();
}

/* Called by display.asi from its D3D10 swap-chain Present detour, after the
   HUD overlay composite and before the real Present. */
extern "C" __declspec(dllexport) void __cdecl EEHudGuiRender10(
    IDXGISwapChain* swapChain) {
    if (g_settings.enabled && g_backend == kPanelBackendDx10 && swapChain) {
        RunPanelFrame(g_d3d10PanelWindow, swapChain);
    }
}

/* Monotonic presented-frame counter, read by hudscale.asi to tell frames
   apart while batching subtitle backing boxes. */
extern "C" __declspec(dllexport) unsigned __cdecl EEHudGuiFrameCounter(void) {
    return (unsigned)InterlockedCompareExchange(&g_presentFrameCounter, 0, 0);
}
