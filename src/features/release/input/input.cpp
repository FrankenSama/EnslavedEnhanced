/* ---------------------------------------------------------------------------
   Enslaved Enhanced - shared input hub
   ---------------------------------------------------------------------------
   The game reads its controller through XInput (ordinal 2 of XINPUT1_3.dll)
   and keyboard/mouse through DirectInput 8. This plugin is the single owner
   of the detours on both: the F10 panel and Photo Mode ask it to neutralise
   input while they own the device, and Wave 1 mouse-in-menus lives here too.

   While any block is active the game sees a neutral pad (fake packet number)
   and empty DirectInput state/data. ImGui polls its own xinput1_4 handle, so
   the panel keeps reading the real controller.

   Chords (Wave 1 swap, 2026-12-27):
   - F10 panel: L3 + R3 (hidden from the game while both are held).
   - Debug camera: LB + RB (LB/RB hidden). Entering calls
     NTPlayerController.EnableDebugCamera() and leaving mode 1 calls
     NTCam_DebugCamController.disableDebugCam() directly, so the game's
     static debug-camera mode 2 is never entered; the synthetic L3 ->
     L3+R3 chord pulses remain as a fallback if those calls fail.
   - Photo Mode: Select/Back + R3 (hidden from the game; hudgui takes the toggle
     through EEInputTakePhotoChord). EEInputInjectDebugCamToggle lets Photo
     Mode toggle the debug camera from any input device.

   Mouse in menus (Wave 1; always on - default since the 1.0.0 cleanup):
   - hotswap: when the mouse or keyboard is the active device in a menu, the
     pad is reported absent so the game switches to its keyboard/mouse UI;
     the first pad input is reported connected in that same call. Gameplay
     (hudscale's HUD tick updating recently) leaves the pad completely alone.
   - the game's own native cursor texture is drawn scaled in every window
     mode by hudgui.asi; this hub exports the UI state bits it needs
     (EEInputGetUiState), the native cursor texture and the game viewport's
     fullscreen bit.
   - menu mouse clicks: on prompt-only confirmation dialogs left-click =
     Enter (OK) and right-click = Escape (Back); right-click also acts as
     Back in every other menu scene (see PollMenuMouseClicks).
   --------------------------------------------------------------------------- */
#include <windows.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <xinput.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <wchar.h>
#include <string>

#include "core/hook.h"
#include "include/eeloader_api.h"
#include "include/ee_input.h"

namespace {

const EELoaderApi* g_api = NULL;
uintptr_t g_mainBase = 0;
std::string g_iniPath;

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

/* ---- capture block mask --------------------------------------------------- */
volatile LONG g_blockMask = 0;

/* Photo Mode active flag (defined in the Photo Mode section below). */
extern volatile LONG g_photoActive;

/* Raw mouse input enabled flag (Wave 3, F-356; set from input.ini). */
volatile LONG g_rawInputEnabled = 0;

/* ---- settings (plugins\input.ini) ---------------------------------------- */
void LoadBindingProfile(const char* ini);
bool IsKbmToken(const char* token);
int PadTokenIndex(const char* token);

struct HubSettings {
    int cursorSize;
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

HubSettings g_settings = { 150, 1, 100, 0, 0, 0, 100, 100, { 0 }, { 0 } };
DWORD g_lastSettingsLoad = 0;
int g_loggedSettingsValid = 0;

const char* kDefaultIni =
    "; Enslaved Enhanced shared input hub settings.\r\n"
    "[MenuMouse]\r\n"
    "; Mouse in menus is always on: the last device used wins in menus - moving the\r\n"
    "; mouse switches the game to keyboard/mouse menus immediately (with the game's\r\n"
    "; native cursor in every window mode) and the first controller input switches\r\n"
    "; back. Hotswap only acts while a menu is waiting for the mouse, so gameplay\r\n"
    "; always keeps the controller exactly as the game intends.\r\n"
    "; Native menu cursor height in percent of the 1080p design (100 = 18 px at\r\n"
    "; 1080p, 36 px at 4K); scales with the render height.\r\n"
    "CursorSize=150\r\n"
    "[Controls]\r\n"
    "; 1 = raw mouse input for the gameplay camera (default): Windows Raw Input\r\n"
    "; (unaccelerated, full report rate) drives the chase camera yaw and vertical\r\n"
    "; curve by mouse displacement instead of the stock mouse-as-virtual-stick\r\n"
    "; path. 0 = stock.\r\n"
    "; Menu cursor, aiming, Photo Mode and cutscenes keep their stock mouse input.\r\n"
    "RawMouseInput=1\r\n"
    "; Raw mouse look sensitivity in percent (100 = calibrated default). The game's\r\n"
    "; own Mouse Sensitivity slider still scales the result.\r\n"
    "RawMouseSensitivity=100\r\n"
    "; Optional raw mouse acceleration curve in percent (0 = linear, no acceleration).\r\n"
    "RawMouseAcceleration=0\r\n"
    "; Extra inversion for the raw mouse only, XOR with the game's own Invert X/Y toggles\r\n"
    "; (lets the mouse and the gamepad use different axis directions).\r\n"
    "RawMouseInvertX=0\r\n"
    "RawMouseInvertY=0\r\n"
    "; Stick radial deadzone as percent of the game's authored value (100 = stock; 0 = no\r\n"
    "; deadzone; the game applies one shared deadzone to both sticks).\r\n"
    "StickDeadzonePercent=100\r\n"
    "; Stick response exponent as percent of the game's authored curve (100 = stock; lower is\r\n"
    "; more linear near the centre, higher gives finer control near the centre).\r\n"
    "StickResponsePercent=100\r\n"
    "; Optional walk toggle key (UE3 key name, e.g. CapsLock). Pressing it in gameplay\r\n"
    "; toggles walking: left-stick / movement speed is capped to a walk. Empty = off.\r\n"
    "ToggleWalkKey=\r\n"
    "; Optional walk toggle controller button (pad token: A B X Y LB RB LT RT L3 R3\r\n"
    "; Back Start DUp DDown DLeft DRight). Set from the Rebind controls popup's\r\n"
    "; Walk toggle row (gamepad column). Empty = off.\r\n"
    "ToggleWalkPad=\r\n"
    "; Default gameplay keyboard/mouse layout = the Enhanced preset (F10 -> Controls\r\n"
    "; -> Rebind controls -> Enhanced): WASD move, mouse attack/aim, F heavy attack,\r\n"
    "; E action, Shift block, Space jump, arrow keys D-pad. Click Original in Rebind\r\n"
    "; controls for the game's own layout (clears the Kbm_* keys).\r\n"
    "[Bindings]\r\n"
    "Kbm_MoveForward=W\r\n"
    "Kbm_MoveBack=S\r\n"
    "Kbm_MoveLeft=A\r\n"
    "Kbm_MoveRight=D\r\n"
    "Kbm_Jump=SpaceBar\r\n"
    "Kbm_Attack=LeftMouseButton\r\n"
    "Kbm_HeavyAttack=F\r\n"
    "Kbm_Grab=E\r\n"
    "Kbm_Block=LeftShift\r\n"
    "Kbm_Aim=RightMouseButton\r\n"
    "Kbm_Locator=MiddleMouseButton\r\n"
    "Kbm_Distract=Q\r\n"
    "Kbm_Cloud=C\r\n"
    "Kbm_Back=BackSpace\r\n"
    "Kbm_Pause=Escape\r\n"
    "Kbm_DPadUp=Up\r\n"
    "Kbm_DPadDown=Down\r\n"
    "Kbm_DPadLeft=Left\r\n"
    "Kbm_DPadRight=Right\r\n";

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

void LoadSettings() {
    const char* ini = g_iniPath.empty() ? NULL : g_iniPath.c_str();
    HubSettings next;
    next.cursorSize =
        GetPrivateProfileIntA("MenuMouse", "CursorSize", 150, ini);
    if (next.cursorSize < 25) next.cursorSize = 25;
    if (next.cursorSize > 400) next.cursorSize = 400;
    next.rawMouseInput =
        GetPrivateProfileIntA("Controls", "RawMouseInput", 1, ini) != 0 ? 1 : 0;
    next.rawMouseSensitivity =
        GetPrivateProfileIntA("Controls", "RawMouseSensitivity", 100, ini);
    if (next.rawMouseSensitivity < 10) next.rawMouseSensitivity = 10;
    if (next.rawMouseSensitivity > 500) next.rawMouseSensitivity = 500;
    next.rawMouseAcceleration =
        GetPrivateProfileIntA("Controls", "RawMouseAcceleration", 0, ini);
    if (next.rawMouseAcceleration < 0) next.rawMouseAcceleration = 0;
    if (next.rawMouseAcceleration > 100) next.rawMouseAcceleration = 100;
    next.rawMouseInvertX =
        GetPrivateProfileIntA("Controls", "RawMouseInvertX", 0, ini) != 0 ? 1 : 0;
    next.rawMouseInvertY =
        GetPrivateProfileIntA("Controls", "RawMouseInvertY", 0, ini) != 0 ? 1 : 0;
    next.stickDeadzonePercent =
        GetPrivateProfileIntA("Controls", "StickDeadzonePercent", 100, ini);
    if (next.stickDeadzonePercent < 0) next.stickDeadzonePercent = 0;
    if (next.stickDeadzonePercent > 300) next.stickDeadzonePercent = 300;
    next.stickResponsePercent =
        GetPrivateProfileIntA("Controls", "StickResponsePercent", 100, ini);
    if (next.stickResponsePercent < 50) next.stickResponsePercent = 50;
    if (next.stickResponsePercent > 200) next.stickResponsePercent = 200;
    next.toggleWalkKey[0] = 0;
    {
        char walkKey[40] = { 0 };
        GetPrivateProfileStringA("Controls", "ToggleWalkKey", "", walkKey,
                                 sizeof(walkKey), ini);
        if (IsKbmToken(walkKey)) {
            strncpy_s(next.toggleWalkKey, sizeof(next.toggleWalkKey), walkKey,
                      _TRUNCATE);
        }
    }
    next.toggleWalkPad[0] = 0;
    {
        char walkPad[16] = { 0 };
        GetPrivateProfileStringA("Controls", "ToggleWalkPad", "", walkPad,
                                 sizeof(walkPad), ini);
        if (PadTokenIndex(walkPad) >= 0) {
            strncpy_s(next.toggleWalkPad, sizeof(next.toggleWalkPad), walkPad,
                      _TRUNCATE);
        }
    }
    const bool changed = !g_loggedSettingsValid ||
        strcmp(next.toggleWalkKey, g_settings.toggleWalkKey) != 0 ||
        strcmp(next.toggleWalkPad, g_settings.toggleWalkPad) != 0 ||
        next.cursorSize != g_settings.cursorSize ||
        next.rawMouseInput != g_settings.rawMouseInput ||
        next.rawMouseSensitivity != g_settings.rawMouseSensitivity ||
        next.rawMouseAcceleration != g_settings.rawMouseAcceleration ||
        next.rawMouseInvertX != g_settings.rawMouseInvertX ||
        next.rawMouseInvertY != g_settings.rawMouseInvertY ||
        next.stickDeadzonePercent != g_settings.stickDeadzonePercent ||
        next.stickResponsePercent != g_settings.stickResponsePercent;
    g_settings = next;
    if (changed) {
        g_loggedSettingsValid = 1;
        Log(EE_LEVEL_INFO, "input: mouse-in-menus on (cursor %d%%); raw mouse %s "
            "(sensitivity %d%%, acceleration %d%%, invert X/Y %d/%d); sticks "
            "deadzone %d%%, response %d%%; walk toggle key %s, pad %s",
            g_settings.cursorSize,
            g_settings.rawMouseInput ? "on" : "off",
            g_settings.rawMouseSensitivity,
            g_settings.rawMouseAcceleration,
            g_settings.rawMouseInvertX,
            g_settings.rawMouseInvertY,
            g_settings.stickDeadzonePercent,
            g_settings.stickResponsePercent,
            g_settings.toggleWalkKey[0] ? g_settings.toggleWalkKey : "off",
            g_settings.toggleWalkPad[0] ? g_settings.toggleWalkPad : "off");
    }
    InterlockedExchange(&g_rawInputEnabled, g_settings.rawMouseInput ? 1 : 0);
    LoadBindingProfile(ini);
}

/* ---- foreground game window ---------------------------------------------- */
HWND g_gameWindow = NULL;

BOOL CALLBACK FindGameWindowProc(HWND window, LPARAM lParam) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(window)) {
        return TRUE;
    }
    char cls[128];
    if (GetClassNameA(window, cls, (int)sizeof(cls)) > 0 &&
        strcmp(cls, "LaunchUnrealUWindowsClient") == 0) {
        *(HWND*)lParam = window;
        return FALSE;
    }
    return TRUE;
}

HWND GameWindow() {
    if (!g_gameWindow || !IsWindow(g_gameWindow)) {
        HWND found = NULL;
        EnumWindows(&FindGameWindowProc, (LPARAM)&found);
        g_gameWindow = found;
    }
    return g_gameWindow;
}

bool GameIsForeground() {
    const HWND window = GameWindow();
    return !window || GetForegroundWindow() == window;
}

/* ---- XInput ---------------------------------------------------------------
   The layouts match XINPUT_STATE exactly; using them locally keeps this plugin
   free of a link dependency on xinput.lib. */
struct GamepadState {
    WORD  buttons;
    BYTE  leftTrigger;
    BYTE  rightTrigger;
    SHORT leftX, leftY, rightX, rightY;
};
struct XInputState {
    DWORD        packetNumber;
    GamepadState gamepad;
};

typedef DWORD (WINAPI *XInputGetStateFn)(DWORD userIndex, void* state);
XInputGetStateFn g_realGetState = NULL;
volatile LONG g_fakeXInputPacket = 0;

enum ActiveDevice { ActiveUnknown, ActivePad, ActiveKeyboard };
ActiveDevice g_active = ActiveUnknown;
DWORD g_lastUiCacheTick = 0;
bool g_padConnected = false;
volatile LONG g_uiStateBits = 0;

/* Dynamic HUD activity clocks (GetTickCount): the last raw player input and
   the last clean combat/aim/damage signal read from the player pawn. */
volatile LONG g_lastActivityTick = 0;
volatile LONG g_lastCombatTick = 0;
volatile LONG g_lastLocatorTick = 0;   /* LB locator ring / UsingTripMenu */
volatile LONG g_lastPickupTick = 0;    /* health pack / tech orb pickup (m_Health / m_iNumTechOrbs rise) */
volatile LONG g_lastAmmoTick = 0;      /* D-pad left/right ammo selection */

void NotePlayerActivity() {
    InterlockedExchange(&g_lastActivityTick, (LONG)GetTickCount());
}

/* Menu cursor parking for mouse -> pad switches (see ServiceMenuHotswap): the
   frontend pointer indicator follows the mouse-hovered item while the
   highlight bar follows the pad selection, so the cursor is parked on a blank
   corner while the pad owns the menus and restored (original position + motion
   accumulated while parked) when the mouse takes over again. */
bool g_padSwitchPending = false;
DWORD g_padSwitchTick = 0;
bool g_cursorParked = false;
POINT g_cursorParkPos = { 0, 0 };
POINT g_cursorRestorePos = { 0, 0 };

bool PadIsActive(const XInputState* state) {
    const GamepadState& p = state->gamepad;
    if (p.buttons != 0) {
        return true;
    }
    if (p.leftTrigger > 30 || p.rightTrigger > 30) {
        return true;
    }
    const int threshold = 8000;
    return p.leftX > threshold || p.leftX < -threshold ||
           p.leftY > threshold || p.leftY < -threshold ||
           p.rightX > threshold || p.rightX < -threshold ||
           p.rightY > threshold || p.rightY < -threshold;
}

/* True when any ordinary keyboard key is currently held. GetAsyncKeyState is
   the API the game itself imports and polls for the keyboard; GetKeyboardState
   (the per-thread message-queue state) missed real hardware key presses even
   though synthetic key events updated it, so keyboard input could not take
   over from the pad in real use. Covers modifiers, Enter/Esc/Space/Tab/
   Backspace, arrows and nav keys, digits, numpad, letters, F1-F24 and OEM
   punctuation. The result is cached for 4 ms so the two per-frame poll paths
   share one scan. */
bool AnyKeyboardKeyDown() {
    static DWORD lastTick = 0;
    static bool lastResult = false;
    const DWORD now = GetTickCount();
    if (lastTick != 0 && now - lastTick < 4) {
        return lastResult;
    }
    lastTick = now;
    bool down = false;
    for (int vk = 0x08; vk <= 0x0D && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
    for (int vk = 0x10; vk <= 0x12 && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
    for (int vk = 0x1B; vk <= 0x28 && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
    if (!down) {
        down = ((GetAsyncKeyState(0x2D) | GetAsyncKeyState(0x2E)) & 0x8000) != 0;
    }
    for (int vk = 0x30; vk <= 0x39 && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
    for (int vk = 0x41; vk <= 0x5C && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;   /* A-Z, Win keys */
    }
    for (int vk = 0x60; vk <= 0x6F && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;   /* numpad */
    }
    for (int vk = 0x70; vk <= 0x87 && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;   /* F1-F24 */
    }
    for (int vk = 0x90; vk <= 0x92 && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
    for (int vk = 0xA0; vk <= 0xA5 && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;   /* L/R Shift/Ctrl/Alt */
    }
    for (int vk = 0xBA; vk <= 0xDF && !down; ++vk) {
        down = (GetAsyncKeyState(vk) & 0x8000) != 0;   /* OEM punctuation */
    }
    lastResult = down;
    return down;
}

/* Mouse or keyboard activity since the previous poll. The main mouse source
   is the game's own DirectInput mouse stream (see NoteMenuMouseActivity near
   the DirectInput detours): it sees every movement and click even when the
   game clips, hides or warps the Windows cursor while the pad is in control.
   Cursor position is kept as a fallback. A two-pixel threshold filters
   single-pixel jitter/aliasing, while any real mouse movement switches the
   menu on the very next poll. The cursor is only sampled while the game is
   foreground so an Alt+Tabbed pointer or another window's typing never
   switches the game's input mode. */
volatile LONG g_menuMouseAccum = 0;
POINT g_kbmLastCursor = { 0, 0 };
bool g_kbmHaveCursor = false;
int g_kbmCursorAccum = 0;
bool g_kbmLastMouse = false;   /* last KeyboardOrMouseActive() was mouse-driven */

void ResetKeyboardMouseTracking() {
    g_kbmHaveCursor = false;
    g_kbmCursorAccum = 0;
    g_kbmLastMouse = false;
    InterlockedExchange(&g_menuMouseAccum, 0);
}

bool KeyboardOrMouseActive() {
    bool mouseActive = false;

    const LONG rawMouse = InterlockedCompareExchange(&g_menuMouseAccum, 0, 0);
    if (rawMouse >= 2) {
        InterlockedExchange(&g_menuMouseAccum, 0);
        mouseActive = true;
    }

    POINT cursor;
    if (GetCursorPos(&cursor)) {
        if (!g_kbmHaveCursor) {
            g_kbmHaveCursor = true;
            g_kbmLastCursor = cursor;
        } else if (cursor.x != g_kbmLastCursor.x ||
                   cursor.y != g_kbmLastCursor.y) {
            int dx = cursor.x - g_kbmLastCursor.x;
            int dy = cursor.y - g_kbmLastCursor.y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            g_kbmCursorAccum += dx + dy;
            g_kbmLastCursor = cursor;
            if (g_kbmCursorAccum >= 2) {
                mouseActive = true;
            }
        }
    }

    bool active = mouseActive;
    if (!active && AnyKeyboardKeyDown()) {
        active = true;
    }
    g_kbmLastMouse = mouseActive;
    if (active) {
        g_kbmCursorAccum = 0;
        InterlockedExchange(&g_menuMouseAccum, 0);
    }
    return active;
}

/* ---- live UE3 objects for the UI state bits -------------------------------
   We only read three booleans from the running game:
     PlayerInput.bUsingGamepad (MKInput)
     UISceneClient.bRenderCursor (GameUISceneClient)
     GameViewportClient.bDisplayingUIMouseCursor (MKReplayGameViewportClient)
   The walk happens on the game thread inside the XInput poll and uses SEH so
   a level load reallocating the object array cannot crash the game. The
   render-thread caller only reads the cached bit field. */
const uintptr_t kRvaGNames = 0x0202B954;
const uintptr_t kRvaGObjObjects = 0x0202B984;

bool ReadObjectName(const void* object, char* out, size_t outSize) {
    if (!object || !g_mainBase || !out || outSize < 2) {
        return false;
    }
    const unsigned char* objectBytes = (const unsigned char*)object;
    const unsigned nameIndex = *(const unsigned*)(objectBytes + 0x28);
    const unsigned char* table = (const unsigned char*)(g_mainBase + kRvaGNames);
    const unsigned char* entries = *(const unsigned char* const*)table;
    const unsigned count = *(const unsigned*)(table + 4);
    if (!entries || nameIndex >= count) {
        return false;
    }
    const unsigned char* entry = *(const unsigned char* const*)(entries + nameIndex * 4);
    if (!entry) {
        return false;
    }
    const char* text = (const char*)(entry + 0x10);
    size_t length = 0;
    while (length + 1 < outSize) {
        const char c = text[length];
        if (c == '\0') {
            break;
        }
        out[length++] = c;
    }
    out[length] = '\0';
    return length > 0;
}

bool ClassChainContains(void* cls, void* root) {
    for (int depth = 0; depth < 40 && cls; ++depth) {
        if (cls == root) {
            return true;
        }
        void* super = *(void* const*)((const unsigned char*)cls + 0x38);
        if (!super || super == cls) {
            break;
        }
        cls = super;
    }
    return false;
}

struct UiLookup {
    void* mkInputClass;
    void* uiSceneClientClass;
    void* gameViewportClass;
    void* playerControllerClass;
    void* mkInput;
    void* uiSceneClient;
    void* gameViewport;
    void* playerController;
    int usingGamepadOff, usingGamepadMask;
    int invertMouseOff, invertMouseMask;
    int invertTurnOff, invertTurnMask;
    int mouseSensOff;         /* NTPlayerController.m_MouseSensitivity */
    int bindingsOff;          /* Input.Bindings (TArray<KeyBind>) */
    int keyboardBindingsOff;  /* Input.keyboardBindings (TArray<KeyboardBinding>) */
    int inputEnabledOff, inputEnabledMask; /* NTPlayerController.m_IsInputEnabled */
    int leftStickMagOff;      /* NTInput.m_fLeftStickMagnitude */
    int leftStickCamRelOff;   /* NTInput.m_vLeftStick_CamRel */
    int moveOverriddenOff, moveOverriddenMask; /* MKPlayerController.m_MovementOverridden */
    int overrideStickOff;     /* MKPlayerController.m_OverrideLeftStick (vector) */
    int overrideStickMagOff;  /* MKPlayerController.m_OverrideLeftStickMagnitude */
    int stickDeadzoneOff;     /* NTInput.m_RightInputDeadzone (shared by both sticks) */
    int stickExponentOff;     /* NTInput.m_RightInputExponent (shared by both sticks) */
    int renderCursorOff, renderCursorMask;
    int displayingCursorOff, displayingCursorMask;
    int cinematicOff, cinematicMask;
    int activeScenesOff;      /* GameUISceneClient.ActiveScenes (TArray<UIScene*>) */
    int childrenOff;          /* UIObject.Children (TArray<UIObject*>) */
    int positionOff;          /* UIObject.Position (X, Y, W, H screen fractions) */
    int cursorTextureOff;     /* UISceneClient.CurrentMouseCursor (UITexture*) */
    /* Dynamic HUD signals: player pawn combat/aim/health state. */
    void* mkPawnClass;        /* MKPawn_Monkey */
    void* moveComponentClass; /* MKMovementComponentMonkey */
    void* aimMoveTypeClass;   /* MKMovementType_Monkey_Aim */
    int pawnOff;              /* Controller.Pawn */
    int inCombatOff, inCombatMask;
    int healthOff;            /* NTPawn.m_Health */
    int numTechOrbsOff;       /* MKPawn_Monkey.m_iNumTechOrbs */
    int movementComponentOff; /* Pawn.MovementComponent */
    int activeMoveTypeOff;    /* MovementComponent.ActiveMovementType */
    void* trackedPawn;
    float trackedHealth;
    int trackedTechOrbs;
    /* Combat encounter tracking (F-350): enemies currently fighting the party. */
    void* worldInfoClass;     /* NTWorldInfo / WorldInfo */
    void* ntaiControllerClass;/* NTAIController */
    void* foeControllerClass; /* MKAIController_Foe */
    void* friendPawnClass;    /* MKPawn_Friend (Monkey, Trip, Pigsy) */
    int worldInfoOff;         /* PlayerController.WorldInfo */
    int controllerListOff;    /* WorldInfo.ControllerList */
    int nextControllerOff;    /* Controller.NextController */
    int combatTargetOff;      /* NTAIController.CombatTarget */
    int controllerPawnOff;    /* NTAIController.m_NTPawn */
    int lookAtTripOff;        /* MKPlayerController_Monkey.m_bIsLookingAtTrip */
    int lookAtTripMask;
};

UiLookup g_ui = { 0 };

struct ObjectArrayView {
    void** data;
    unsigned count;
};

bool ReadObjectArray(ObjectArrayView* view) {
    if (!view || !g_mainBase) {
        return false;
    }
    const unsigned char* table = (const unsigned char*)(g_mainBase + kRvaGObjObjects);
    view->data = *(void** const*)table;
    view->count = *(const unsigned*)(table + 4);
    return view->data && view->count > 0 && view->count < 2000000;
}

bool FindProperty(const void* cls, const char* name, int* outOffset, int* outMask) {
    const unsigned char* cur = (const unsigned char*)cls;
    for (int depth = 0; cur && depth < 40; ++depth) {
        const unsigned char* field = *(const unsigned char* const*)(cur + 0x48);
        for (int index = 0; field && index < 8192; ++index) {
            char fieldName[128];
            if (ReadObjectName(field, fieldName, sizeof(fieldName)) &&
                strcmp(fieldName, name) == 0) {
                if (outOffset) *outOffset = *(const int*)(field + 0x74);
                if (outMask) *outMask = *(const int*)(field + 0x78);
                return true;
            }
            field = *(const unsigned char* const*)(field + 0x3C);
        }
        cur = *(const unsigned char* const*)(cur + 0x38);
    }
    return false;
}

void* FindFunctionOnClass(void* cls, const char* name) {
    const unsigned char* cur = (const unsigned char*)cls;
    for (int depth = 0; cur && depth < 40; ++depth) {
        const unsigned char* field = *(const unsigned char* const*)(cur + 0x48);
        for (int index = 0; field && index < 8192; ++index) {
            char fieldName[128];
            if (ReadObjectName(field, fieldName, sizeof(fieldName)) &&
                strcmp(fieldName, name) == 0) {
                const unsigned char* fieldClass =
                    *(const unsigned char* const*)(field + 0x30);
                char className[64];
                if (fieldClass &&
                    ReadObjectName(fieldClass, className, sizeof(className)) &&
                    strcmp(className, "Function") == 0) {
                    return (void*)field;
                }
            }
            field = *(const unsigned char* const*)(field + 0x3C);
        }
        cur = *(const unsigned char* const*)(cur + 0x38);
    }
    return NULL;
}

void* FindClassObject(const char* className) {
    ObjectArrayView view = { 0, 0 };
    if (!ReadObjectArray(&view)) {
        return NULL;
    }
    for (unsigned i = 0; i < view.count; ++i) {
        void* obj = view.data[i];
        if (!obj) continue;
        void* cls = *(void* const*)((const unsigned char*)obj + 0x30);
        if (!cls) continue;
        char clsName[64];
        if (!ReadObjectName(cls, clsName, sizeof(clsName))) continue;
        if (strcmp(clsName, "Class") != 0) continue;
        char name[128];
        if (ReadObjectName(obj, name, sizeof(name)) &&
            strcmp(name, className) == 0) {
            return obj;
        }
    }
    return NULL;
}

void* FindInstanceOf(void* classObject) {
    if (!classObject) return NULL;
    ObjectArrayView view = { 0, 0 };
    if (!ReadObjectArray(&view)) return NULL;
    for (unsigned i = 0; i < view.count; ++i) {
        void* obj = view.data[i];
        if (!obj) continue;
        void* cls = *(void* const*)((const unsigned char*)obj + 0x30);
        if (!cls || !ClassChainContains(cls, classObject)) continue;
        char name[128];
        if (!ReadObjectName(obj, name, sizeof(name))) continue;
        if (strncmp(name, "Default__", 9) == 0) continue;
        return obj;
    }
    return NULL;
}

int DebugCameraModeFromCache();
bool TryDirectDebugCameraEnter(const char** reason);
bool TryDirectDebugCameraExit(const char** reason);

bool InstanceValid(void* obj, void* classObject) {
    if (!obj || !classObject) return false;
    void* cls = *(void* const*)((const unsigned char*)obj + 0x30);
    return cls && ClassChainContains(cls, classObject);
}

/* The controller the engine is actually driving: UGameEngine::GamePlayers[0]
   (UGameEngine at main+RVA 0x02039988, GamePlayers TArray at +0x444) ->
   ULocalPlayer::Actor (+0x3C). During Photo Mode the LocalPlayer Actor is the
   debug camera controller. A GObjects scan can return an older controller
   object left over from the previous level (its class pointer stays readable
   after teardown), so prefer this live reference whenever it is a player
   controller. */
void* LiveLocalPlayerActor() {
    if (!g_mainBase) return NULL;
    void* actor = NULL;
    __try {
        void* gengine = *(void**)((const unsigned char*)g_mainBase + 0x02039988u);
        if (!gengine) return NULL;
        void** players = *(void***)((unsigned char*)gengine + 0x444);
        const int count = *(const int*)((unsigned char*)gengine + 0x448);
        if (!players || count <= 0 || count > 4) return NULL;
        void* local = players[0];
        if (!local) return NULL;
        actor = *(void**)((unsigned char*)local + 0x3C);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return NULL;
    }
    return actor;
}

bool ReadBoolProperty(void* obj, int offset, int mask) {
    if (!obj || offset <= 0 || mask == 0) return false;
    const unsigned value = *(const unsigned*)((const unsigned char*)obj + offset);
    return (value & (unsigned)mask) != 0;
}

void PollMenuMouseClicks();

/* ---- raw mouse input (Wave 3, F-356) --------------------------------------
   Stock gameplay mouse goes through UE3's virtual right-stick pipeline:
   DirectInput deltas -> aTurn/aLookUp -> NTInput.NormaliseInput (which clamps
   any normal movement to a full unit stick deflection) -> camera stick
   smoothing -> the chase camera turns at its fixed stick rate. Fast swipes
   therefore under-rotate and slow movements still pivot at full speed.

   With [Controls] RawMouseInput=1 the hub reads the device-level DirectInput
   mouse deltas itself (inside the existing GetDeviceData / GetDeviceState
   detours, before the game sees them), hides those X/Y deltas from the game
   while the gameplay camera is in control, and adds a displacement-
   proportional yaw delta to the chase camera's GetTweakYaw result
   (MKCam_Chase vtable slot 0x13C) and a vertical delta to
   getNewCurvePosition (slot 0x158). Total rotation therefore follows total
   mouse movement, independent of frame rate. In-game mouse sensitivity still
   scales the result, Invert X/Y are honoured and an optional acceleration
   curve (per-frame speed) can be enabled.

   Why not the Windows Raw Input API (WM_INPUT)? Spike F-356: while the game
   holds its DirectInput mouse acquisition (exclusive), the OS suppresses
   WM_INPUT delivery to the game process (both a hidden RIDEV_INPUTSINK window
   and the subclassed game window received nothing, while another process's
   INPUTSINK window did receive the injected events). The DirectInput buffered
   stream already carries the device-level deltas the game reads, so the hub
   uses those directly. Menus, aiming, Photo Mode, cutscenes and the F10 panel
   keep their stock mouse paths. */
volatile LONG g_rawHookInstalled = 0;
volatile LONG g_rawDx = 0;
volatile LONG g_rawDy = 0;
volatile LONG g_rawAllowed = 0;
volatile LONG g_rawInvertX = 0;
volatile LONG g_rawInvertY = 0;
volatile LONG g_rawPlayerSensBits = 0;
volatile LONG g_rawYawLogs = 0;
volatile LONG g_rawPitchLogs = 0;
/* GetTickCount of the last camera hook call. Raw mode only hides the stock
   mouse X/Y while the hooked MKCam_Chase camera path is actually running, so
   a different camera (where our detours never run) falls back to stock mouse
   look instead of leaving the mouse dead. */
volatile LONG g_rawCamTick = 0;
volatile LONG g_rawStateLogged = -1;   /* 0 paused, 1 active (diagnostic) */

/* Authored stick deadzone / response exponent and the last values we applied
   (Wave 3, F-357). One shared pair drives both sticks in NTInput.NormaliseInput. */
void* g_stickTrackedInput = NULL;
float g_stickAuthoredDeadzone = 0.2f;
float g_stickAuthoredExponent = 2.0f;
float g_stickLastWrittenDeadzone = -1.0f;
float g_stickLastWrittenExponent = -1.0f;
float g_stickLoggedDeadzone = -1.0f;
float g_stickLoggedExponent = -1.0f;
bool g_stickLogged = false;

const float kRawYawUnitsPerCount = 8.0f;
const float kRawCurveUnitsPerCount = 0.00065f;
const float kRawAccelRefSpeed = 4000.0f;

float RawPlayerSensitivity() {
    const LONG bits = InterlockedCompareExchange(&g_rawPlayerSensBits, 0, 0);
    float value = 1.0f;
    memcpy(&value, &bits, sizeof(value));
    if (!(value > 0.05f) || value > 10.0f) {
        return 1.0f;
    }
    return value;
}

float RawAccelerationGain(int axisDelta, float dt) {
    const int pct = g_settings.rawMouseAcceleration;
    if (pct <= 0 || dt < 0.0005f) {
        return 1.0f;
    }
    float delta = (float)axisDelta;
    if (delta < 0.0f) delta = -delta;
    float factor = (delta / dt) / kRawAccelRefSpeed;
    if (factor > 2.0f) factor = 2.0f;
    return 1.0f + ((float)pct / 100.0f) * factor;
}

typedef float (__fastcall *RawGetTweakYawFn)(void* self, void* edx, float dt,
                                             float stickInput,
                                             float previousYaw);
typedef float (__fastcall *RawGetCurvePosFn)(void* self, void* edx,
                                             float stickInput,
                                             float oldCurvePosition, float dt);
RawGetTweakYawFn g_realRawGetTweakYaw = NULL;
RawGetCurvePosFn g_realRawGetCurvePos = NULL;

float __fastcall RawGetTweakYawDetour(void* self, void* edx, float dt,
                                      float stickInput, float previousYaw) {
    InterlockedExchange(&g_rawCamTick, (LONG)GetTickCount());
    const float result = g_realRawGetTweakYaw ?
        g_realRawGetTweakYaw(self, edx, dt, stickInput, previousYaw) : previousYaw;
    if (InterlockedCompareExchange(&g_rawInputEnabled, 0, 0) == 0) {
        return result;
    }
    const LONG dx = InterlockedExchange(&g_rawDx, 0);
    if (InterlockedCompareExchange(&g_rawAllowed, 0, 0) == 0 || dx == 0) {
        return result;
    }
    float delta = (float)dx * kRawYawUnitsPerCount *
        ((float)g_settings.rawMouseSensitivity / 100.0f) *
        RawPlayerSensitivity() * RawAccelerationGain((int)dx, dt);
    if ((InterlockedCompareExchange(&g_rawInvertX, 0, 0) != 0) ^
        (g_settings.rawMouseInvertX != 0)) {
        delta = -delta;
    }
    const float adjusted = result + delta;
    if (InterlockedIncrement(&g_rawYawLogs) <= 3) {
        Log(EE_LEVEL_INFO, "input: raw mouse yaw dx=%ld -> %+.1f units "
            "(dt %.3f, %.1f -> %.1f)", dx, delta, dt, result, adjusted);
    }
    return adjusted;
}

float __fastcall RawGetCurvePosDetour(void* self, void* edx, float stickInput,
                                      float oldCurvePosition, float dt) {
    InterlockedExchange(&g_rawCamTick, (LONG)GetTickCount());
    float result = g_realRawGetCurvePos ?
        g_realRawGetCurvePos(self, edx, stickInput, oldCurvePosition, dt) :
        oldCurvePosition;
    if (InterlockedCompareExchange(&g_rawInputEnabled, 0, 0) == 0) {
        return result;
    }
    const LONG dy = InterlockedExchange(&g_rawDy, 0);
    if (InterlockedCompareExchange(&g_rawAllowed, 0, 0) == 0 || dy == 0) {
        return result;
    }
    float delta = (float)dy * kRawCurveUnitsPerCount *
        ((float)g_settings.rawMouseSensitivity / 100.0f) *
        RawPlayerSensitivity() * RawAccelerationGain((int)dy, dt);
    if ((InterlockedCompareExchange(&g_rawInvertY, 0, 0) == 0) ^
        (g_settings.rawMouseInvertY != 0)) {
        delta = -delta;
    }
    float adjusted = result + delta;
    if (adjusted < 0.0f) adjusted = 0.0f;
    if (adjusted > 1.0f) adjusted = 1.0f;
    if (InterlockedIncrement(&g_rawPitchLogs) <= 3) {
        Log(EE_LEVEL_INFO, "input: raw mouse vertical dy=%ld -> %+.5f curve "
            "(dt %.3f, %.4f -> %.4f)", dy, delta, dt, result, adjusted);
    }
    return adjusted;
}

void* RawFindChaseCameraInstance(void* classObject) {
    ObjectArrayView view = { 0, 0 };
    if (!ReadObjectArray(&view)) {
        return NULL;
    }
    for (unsigned i = 0; i < view.count; ++i) {
        void* obj = view.data[i];
        if (!obj) continue;
        void* cls = *(void* const*)((const unsigned char*)obj + 0x30);
        if (!cls || !ClassChainContains(cls, classObject)) continue;
        char name[32];
        if (ReadObjectName(obj, name, sizeof(name)) &&
            strncmp(name, "Default__", 9) == 0) {
            continue;
        }
        return obj;
    }
    return NULL;
}

DWORD WINAPI RawMouseHookThread(void* parameter) {
    (void)parameter;
    Sleep(8000);
    void* chaseClass = NULL;
    for (int attempt = 0; attempt < 1800; ++attempt) {
        if (InterlockedCompareExchange(&g_rawHookInstalled, 0, 0) != 0) {
            break;
        }
        __try {
            if (!chaseClass) {
                chaseClass = FindClassObject("MKCam_Chase");
            }
            if (chaseClass) {
                void* instance = RawFindChaseCameraInstance(chaseClass);
                if (instance) {
                    void** vtable = *(void***)instance;
                    if (vtable) {
                        void* previousYaw = hook::PatchVtable(
                            vtable, 0x13C / 4, (void*)&RawGetTweakYawDetour);
                        void* previousCurve = hook::PatchVtable(
                            vtable, 0x158 / 4, (void*)&RawGetCurvePosDetour);
                        if (previousYaw && previousCurve) {
                            g_realRawGetTweakYaw = (RawGetTweakYawFn)previousYaw;
                            g_realRawGetCurvePos = (RawGetCurvePosFn)previousCurve;
                            InterlockedExchange(&g_rawHookInstalled, 1);
                            Log(EE_LEVEL_INFO, "input: raw mouse camera hooks "
                                "installed (MKCam_Chase vtable %08X, yaw 0x13C, "
                                "vertical 0x158)", (unsigned)(uintptr_t)vtable);
                            break;
                        } else if (attempt == 0) {
                            Log(EE_LEVEL_WARN, "input: raw mouse camera hook "
                                "patch failed (vtable %08X)",
                                (unsigned)(uintptr_t)vtable);
                        }
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            chaseClass = NULL;
        }
        Sleep(500);
    }
    if (InterlockedCompareExchange(&g_rawHookInstalled, 0, 0) == 0) {
        Log(EE_LEVEL_WARN, "input: raw mouse camera hooks were not installed "
            "(MKCam_Chase instance not found)");
    }
    return 0;
}

/* ---- rebindable controls (Wave 3, F-358; reworked 2026-12-29) ------------
   A persistent binding profile in input.ini ([Bindings] Kbm_<Action> and
   Pad_<Action>) with two device-specific translation layers:

   - Keyboard/mouse actions mirror 19 gameplay command groups (Move forward,
     back, left, right, Jump, Attack, Heavy attack, Grab, Block, Aim, Locator,
     Distract, Cloud, Back, Pause and the four D-pad commands).
     The PC port dispatches the stock keyboard layout through tables read when
     the profile loads: runtime edits of PlayerInput.Bindings /
     keyboardBindings do not reach the live keyboard path (verified live).
     The hub therefore never edits the game's bindings. It captures (read-only)
     each action's original keys from PlayerInput.Bindings (matched by
     normalised command) and its canonical key from
     PlayerInput.keyboardBindings. A non-empty Kbm_<Action>=Key override that
     is not one of the action's own original keys is applied in the game
     window's window procedure (hudgui forwards keyboard and mouse-button
     messages through EEInputRemapMessage): the new physical key/button is
     translated into the action's canonical original key and every original
     key of the overridden action is swallowed. Translation only runs in
     normal gameplay, never in menus, the F10 panel, Photo Mode or capture,
     so UI navigation keeps its stock keys. An empty entry leaves everything
     untouched, and the game's own bindings are never modified.
   - Gamepad actions permute the 15 XInput buttons/triggers (A, B, X, Y, LB,
     RB, LT, RT, R3, Back, Start, D-pad) inside XInputGetStateDetour before
     the game sees them; hub chords, Photo Mode and the debug camera keep the
     physical buttons. Neutral profiles touch nothing.

   The game still shows the original logical prompts; Wave 4 (glyphs) owns
   prompt truthfulness. */
volatile LONG g_kbmDirty = 1;
volatile LONG g_padRemapActive = 0;

const int kKbmActionCount = 19;
const int kPadActionCount = 15;
const int kKbmMaxOrigKeys = 4;

struct KbmActionDef {
    const char* id;
    const char* command;
    int padAction;
};
const KbmActionDef kKbmActions[kKbmActionCount] = {
    { "MoveForward", "Axis aBaseY Speed=1.0", -1 },
    { "MoveBack", "Axis aBaseY Speed=-1.0", -1 },
    { "MoveLeft", "Axis aStrafe Speed=-1.0", -1 },
    { "MoveRight", "Axis aStrafe Speed=+1.0", -1 },
    { "Jump", "JumpPressed | OnRelease JumpReleased", 0 },
    { "Attack", "DoAttack", 2 },
    { "HeavyAttack", "DoAttack2", 3 },
    { "Grab", "DoGrab", 1 },
    { "Block", "BlockPressed | OnRelease BlockReleased", 7 },
    { "Aim", "DoAim", 6 },
    { "Locator", "DoLookAtTrip", 4 },
    { "Distract", "DoMonkeyDistract", 5 },
    { "Cloud", "DoCloud", 9 },
    { "Back", "Ce SkipCutscene | CANCELMATINEE | BackPressed | OnRelease BackReleased", 10 },
    { "Pause", "DoPause", 11 },
    { "DPadUp", "DoDPadUp", 12 },
    { "DPadDown", "DoDPadDown", 13 },
    { "DPadLeft", "DoDPadLeft", 14 },
    { "DPadRight", "DoDPadRight", 15 },
};

enum PadInputIndex {
    PAD_A = 0, PAD_B, PAD_X, PAD_Y, PAD_LB, PAD_RB, PAD_LT, PAD_RT,
    PAD_L3, PAD_R3, PAD_BACK, PAD_START, PAD_DUP, PAD_DDOWN, PAD_DLEFT,
    PAD_DRIGHT, PAD_INPUT_COUNT
};
struct PadActionDef {
    const char* id;
    int defaultInput;   /* physical input used unless overridden */
    int logical;        /* logical pad input reported to the game */
};
/* The game has no sprint action, so L3 is not a remappable pad action
   (L3 + R3 is the hub panel chord and is handled before this mapping).
   An action may still be bound to the physical L3 button. */
const PadActionDef kPadActions[kPadActionCount] = {
    { "Jump", PAD_A, PAD_A }, { "Grab", PAD_B, PAD_B },
    { "Attack", PAD_X, PAD_X }, { "HeavyAttack", PAD_Y, PAD_Y },
    { "Locator", PAD_LB, PAD_LB }, { "Distract", PAD_RB, PAD_RB },
    { "Aim", PAD_LT, PAD_LT }, { "Block", PAD_RT, PAD_RT },
    { "Cloud", PAD_R3, PAD_R3 }, { "Back", PAD_BACK, PAD_BACK },
    { "Start", PAD_START, PAD_START }, { "DPadUp", PAD_DUP, PAD_DUP },
    { "DPadDown", PAD_DDOWN, PAD_DDOWN },
    { "DPadLeft", PAD_DLEFT, PAD_DLEFT },
    { "DPadRight", PAD_DRIGHT, PAD_DRIGHT },
};
const char* kPadTokens[PAD_INPUT_COUNT] = {
    "A", "B", "X", "Y", "LB", "RB", "LT", "RT",
    "L3", "R3", "Back", "Start", "DUp", "DDown", "DLeft", "DRight"
};
const WORD kPadBits[PAD_INPUT_COUNT] = {
    0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200, 0, 0,
    0x0040, 0x0080, 0x0020, 0x0010, 0x0001, 0x0002, 0x0004, 0x0008
};

char g_kbmBound[kKbmActionCount][40];
int g_padPhys[kPadActionCount];
int g_padPhysLoaded[kPadActionCount];

struct KbmToken {
    int vk;
    const char* name;
};
const KbmToken kKbmTokens[] = {
    { 'A', "A" }, { 'B', "B" }, { 'C', "C" }, { 'D', "D" }, { 'E', "E" },
    { 'F', "F" }, { 'G', "G" }, { 'H', "H" }, { 'I', "I" }, { 'J', "J" },
    { 'K', "K" }, { 'L', "L" }, { 'M', "M" }, { 'N', "N" }, { 'O', "O" },
    { 'P', "P" }, { 'Q', "Q" }, { 'R', "R" }, { 'S', "S" }, { 'T', "T" },
    { 'U', "U" }, { 'V', "V" }, { 'W', "W" }, { 'X', "X" }, { 'Y', "Y" },
    { 'Z', "Z" },
    { '0', "Zero" }, { '1', "One" }, { '2', "Two" }, { '3', "Three" },
    { '4', "Four" }, { '5', "Five" }, { '6', "Six" }, { '7', "Seven" },
    { '8', "Eight" }, { '9', "Nine" },
    { VK_SPACE, "SpaceBar" }, { VK_RETURN, "Enter" }, { VK_TAB, "Tab" },
    { VK_BACK, "BackSpace" }, { VK_ESCAPE, "Escape" },
    { VK_LSHIFT, "LeftShift" }, { VK_RSHIFT, "RightShift" },
    { VK_LCONTROL, "LeftControl" }, { VK_RCONTROL, "RightControl" },
    { VK_LMENU, "LeftAlt" }, { VK_RMENU, "RightAlt" },
    { VK_CAPITAL, "CapsLock" },
    { VK_UP, "Up" }, { VK_DOWN, "Down" }, { VK_LEFT, "Left" },
    { VK_RIGHT, "Right" }, { VK_INSERT, "Insert" }, { VK_DELETE, "Delete" },
    { VK_HOME, "Home" }, { VK_END, "End" }, { VK_PRIOR, "PageUp" },
    { VK_NEXT, "PageDown" },
    { VK_F1, "F1" }, { VK_F2, "F2" }, { VK_F3, "F3" }, { VK_F4, "F4" },
    { VK_F5, "F5" }, { VK_F6, "F6" }, { VK_F7, "F7" }, { VK_F8, "F8" },
    { VK_F9, "F9" }, { VK_F11, "F11" }, { VK_F12, "F12" },
    { VK_OEM_1, "Semicolon" }, { VK_OEM_PLUS, "Equals" },
    { VK_OEM_COMMA, "Comma" }, { VK_OEM_MINUS, "Minus" },
    { VK_OEM_PERIOD, "Period" }, { VK_OEM_2, "Slash" },
    { VK_OEM_3, "Tilde" }, { VK_OEM_4, "LeftBracket" },
    { VK_OEM_5, "Backslash" }, { VK_OEM_6, "RightBracket" },
    { VK_OEM_7, "Quote" },
    { VK_LBUTTON, "LeftMouseButton" }, { VK_RBUTTON, "RightMouseButton" },
    { VK_MBUTTON, "MiddleMouseButton" }, { VK_XBUTTON1, "ThumbMouseButton" },
    { VK_XBUTTON2, "ThumbMouseButton2" },
};
const int kKbmTokenCount = (int)(sizeof(kKbmTokens) / sizeof(kKbmTokens[0]));

bool IsKbmToken(const char* token) {
    if (!token || !token[0]) return false;
    for (int i = 0; i < kKbmTokenCount; ++i) {
        if (strcmp(kKbmTokens[i].name, token) == 0) return true;
    }
    return false;
}

int PadTokenIndex(const char* token) {
    if (!token || !token[0]) return -1;
    for (int i = 0; i < PAD_INPUT_COUNT; ++i) {
        if (strcmp(kPadTokens[i], token) == 0) return i;
    }
    return -1;
}

void NormalizeCommand(const char* in, char* out, size_t outSize) {
    if (!out || outSize == 0) return;
    size_t used = 0;
    bool pendingSpace = false;
    for (const char* p = in ? in : ""; *p; ++p) {
        const unsigned char c = (unsigned char)*p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (used > 0) pendingSpace = true;
            continue;
        }
        if (pendingSpace && used + 1 < outSize) out[used++] = ' ';
        pendingSpace = false;
        if (used + 1 < outSize) out[used++] = (char)c;
    }
    out[used] = 0;
}

void LoadBindingProfile(const char* ini) {
    bool kbmChanged = false;
    char buffer[64];
    for (int i = 0; i < kKbmActionCount; ++i) {
        char key[64];
        _snprintf_s(key, sizeof(key), _TRUNCATE, "Kbm_%s", kKbmActions[i].id);
        buffer[0] = '\0';
        GetPrivateProfileStringA("Bindings", key, "", buffer, sizeof(buffer), ini);
        const char* chosen = IsKbmToken(buffer) ? buffer : "";
        if (strcmp(g_kbmBound[i], chosen) != 0) {
            strncpy_s(g_kbmBound[i], sizeof(g_kbmBound[i]), chosen, _TRUNCATE);
            kbmChanged = true;
        }
    }
    bool padActive = false;
    for (int i = 0; i < kPadActionCount; ++i) {
        char key[64];
        _snprintf_s(key, sizeof(key), _TRUNCATE, "Pad_%s", kPadActions[i].id);
        buffer[0] = '\0';
        GetPrivateProfileStringA("Bindings", key, kPadTokens[kPadActions[i].defaultInput],
                                 buffer, sizeof(buffer), ini);
        int idx = PadTokenIndex(buffer);
        if (idx < 0) idx = kPadActions[i].defaultInput;
        g_padPhysLoaded[i] = idx;
        g_padPhys[i] = idx;
        if (idx != kPadActions[i].defaultInput) padActive = true;
    }
    InterlockedExchange(&g_padRemapActive, padActive ? 1 : 0);
    if (kbmChanged) InterlockedExchange(&g_kbmDirty, 1);
    static int loggedKbm = -1, loggedPad = -1;
    int changedKbm = 0, changedPad = 0;
    for (int i = 0; i < kKbmActionCount; ++i) if (g_kbmBound[i][0]) ++changedKbm;
    for (int i = 0; i < kPadActionCount; ++i)
        if (g_padPhys[i] != kPadActions[i].defaultInput) ++changedPad;
    if (changedKbm != loggedKbm || changedPad != loggedPad) {
        if (loggedKbm >= 0 || changedKbm > 0 || changedPad > 0) {
            Log(EE_LEVEL_INFO, "input: binding profile - %d KBM override(s), "
                "%d gamepad override(s)", changedKbm, changedPad);
        }
        loggedKbm = changedKbm;
        loggedPad = changedPad;
    }
}

void ApplyPadRemap(XINPUT_STATE* state, WORD srcButtons, BYTE srcLT, BYTE srcRT) {
    if (!state) return;
    WORD outButtons = 0;
    BYTE outLT = 0, outRT = 0;
    for (int a = 0; a < kPadActionCount; ++a) {
        const int p = g_padPhys[a];
        if (p < 0 || p >= PAD_INPUT_COUNT) continue;
        bool pressed = false;
        int analog = 0;
        if (p == PAD_LT) { analog = srcLT; pressed = srcLT > 64; }
        else if (p == PAD_RT) { analog = srcRT; pressed = srcRT > 64; }
        else { pressed = (srcButtons & kPadBits[p]) != 0; analog = pressed ? 255 : 0; }
        const int logical = kPadActions[a].logical;
        if (logical == PAD_LT) outLT = pressed ? (BYTE)analog : 0;
        else if (logical == PAD_RT) outRT = pressed ? (BYTE)analog : 0;
        else if (pressed) outButtons |= kPadBits[logical];
    }
    state->Gamepad.wButtons = outButtons;
    state->Gamepad.bLeftTrigger = outLT;
    state->Gamepad.bRightTrigger = outRT;
}

volatile LONG g_captureMode = 0;
volatile LONG g_captureResultReady = 0;
char g_captureResult[40] = { 0 };
DWORD g_captureStartTick = 0;
bool g_captureHavePrev = false;
unsigned char g_capturePrevKbm[sizeof(kKbmTokens) / sizeof(kKbmTokens[0])];
WORD g_capturePrevPadButtons = 0;
BYTE g_capturePrevLT = 0, g_capturePrevRT = 0;
bool g_capturePrevEsc = false;

void FinishCapture(const char* token) {
    strncpy_s(g_captureResult, sizeof(g_captureResult), token, _TRUNCATE);
    InterlockedExchange(&g_captureResultReady, 1);
    InterlockedExchange(&g_captureMode, 0);
}

void PollCapture(WORD padButtons, BYTE padLT, BYTE padRT) {
    const LONG mode = InterlockedCompareExchange(&g_captureMode, 0, 0);
    if (mode == 0) return;
    const DWORD now = GetTickCount();
    if (now - g_captureStartTick < 150) {
        g_captureHavePrev = false;
        return;
    }
    if (mode == 2) {
        const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (escDown && !g_capturePrevEsc) {
            InterlockedExchange(&g_captureMode, 0);
            return;
        }
        g_capturePrevEsc = escDown;
    }
    if (mode == 1) {
        bool states[kKbmTokenCount];
        int escIndex = -1;
        for (int i = 0; i < kKbmTokenCount; ++i) {
            states[i] = (GetAsyncKeyState(kKbmTokens[i].vk) & 0x8000) != 0;
            if (kKbmTokens[i].vk == VK_ESCAPE) escIndex = i;
        }
        if (escIndex >= 0 && states[escIndex] &&
            (!g_captureHavePrev || !g_capturePrevKbm[escIndex])) {
            InterlockedExchange(&g_captureMode, 0);
            return;
        }
        if (g_captureHavePrev) {
            for (int i = 0; i < kKbmTokenCount; ++i) {
                if (kKbmTokens[i].vk == VK_ESCAPE) continue;
                if (states[i] && !g_capturePrevKbm[i]) {
                    FinishCapture(kKbmTokens[i].name);
                    return;
                }
            }
        }
        for (int i = 0; i < kKbmTokenCount; ++i)
            g_capturePrevKbm[i] = states[i] ? 1 : 0;
        g_captureHavePrev = true;
        return;
    }
    if (mode == 2) {
        bool states[PAD_INPUT_COUNT];
        for (int p = 0; p < PAD_INPUT_COUNT; ++p) {
            if (p == PAD_LT) states[p] = padLT > 64;
            else if (p == PAD_RT) states[p] = padRT > 64;
            else states[p] = (padButtons & kPadBits[p]) != 0;
        }
        if (g_captureHavePrev) {
            for (int p = 0; p < PAD_INPUT_COUNT; ++p) {
                bool prev = false;
                if (p == PAD_LT) prev = g_capturePrevLT > 64;
                else if (p == PAD_RT) prev = g_capturePrevRT > 64;
                else prev = (g_capturePrevPadButtons & kPadBits[p]) != 0;
                if (states[p] && !prev) {
                    FinishCapture(kPadTokens[p]);
                    return;
                }
            }
        }
        g_capturePrevPadButtons = padButtons;
        g_capturePrevLT = padLT;
        g_capturePrevRT = padRT;
        g_captureHavePrev = true;
        return;
    }
}

const uintptr_t kRvaGNamesRebind = 0x0202B954;

bool GNameToString(int nameIndex, char* out, size_t outSize) {
    if (!out || outSize < 2 || nameIndex < 0) return false;
    const unsigned char* table = (const unsigned char*)(g_mainBase + kRvaGNamesRebind);
    void* const* entries = *(void* const* const*)table;
    const unsigned count = *(const unsigned*)(table + 4);
    if (!entries || (unsigned)nameIndex >= count) return false;
    const unsigned char* entry = (const unsigned char*)entries[nameIndex];
    if (!entry) return false;
    const unsigned flags = *(const unsigned*)(entry + 8);
    const unsigned char* text = entry + 0x10;
    size_t n = 0;
    if (flags & 1) {
        const wchar_t* wide = (const wchar_t*)text;
        while (n + 1 < outSize && wide[n]) {
            if (wide[n] < 32 || wide[n] > 126) return false;
            out[n] = (char)wide[n];
            ++n;
        }
    } else {
        while (n + 1 < outSize && text[n]) {
            if (text[n] < 32 || text[n] > 126) return false;
            out[n] = (char)text[n];
            ++n;
        }
    }
    out[n] = 0;
    return n > 0;
}

const unsigned char* BindingsArray(void* playerInput, int bindingsOffset,
                                   int* outCount) {
    if (outCount) *outCount = 0;
    if (!playerInput || bindingsOffset <= 0) return NULL;
    const unsigned char* array = (const unsigned char*)playerInput + bindingsOffset;
    const unsigned char* data = *(const unsigned char* const*)array;
    const int count = *(const int*)(array + 4);
    if (!data || count <= 0 || count > 4096) return NULL;
    if (outCount) *outCount = count;
    return data;
}

/* One keyboardBindings entry: FString KeyName (+0), FString EventString (+12),
   FString Desc (+24), bool bRemappable (+36); stride 40 bytes. */
bool ReadWideFStringAt(const unsigned char* field, wchar_t* out,
                       size_t outChars) {
    if (!field || !out || outChars < 2) return false;
    const wchar_t* data = *(const wchar_t* const*)field;
    const int count = *(const int*)(field + 4);
    if (!data || count <= 0) return false;
    size_t n = 0;
    const size_t limit = (size_t)count;
    while (n + 1 < outChars && n < limit && data[n]) {
        out[n] = data[n];
        ++n;
    }
    out[n] = 0;
    return n > 0;
}

bool WideToToken(const wchar_t* text, char* out, size_t outSize) {
    if (!text || !out || outSize < 2) return false;
    size_t n = 0;
    for (const wchar_t* p = text; *p; ++p) {
        if (*p < 32 || *p > 126 || n + 1 >= outSize) return false;
        out[n++] = (char)*p;
    }
    out[n] = 0;
    return n > 0;
}

struct KbmRuntime {
    void* playerInput;
    void* playerController;
    wchar_t command[kKbmActionCount][176];
    bool haveCommand[kKbmActionCount];
    char origKeys[kKbmActionCount][kKbmMaxOrigKeys][40];
    int origKeyCount[kKbmActionCount];
    char canonical[kKbmActionCount][40];
};
KbmRuntime g_kbm = { 0 };

bool CommandsEqual(const wchar_t* a, const wchar_t* b) {
    return a && b && wcscmp(a, b) == 0;
}

bool CommandMatchesSignature(const wchar_t* command, const char* signature) {
    if (!command || !signature) return false;
    char narrow[256] = { 0 };
    size_t n = 0;
    for (const wchar_t* p = command; *p && n + 1 < sizeof(narrow); ++p) {
        if (*p < 32 || *p > 126) return false;
        narrow[n++] = (char)*p;
    }
    narrow[n] = 0;
    char a[256] = { 0 }, b[256] = { 0 };
    NormalizeCommand(narrow, a, sizeof(a));
    NormalizeCommand(signature, b, sizeof(b));
    return strcmp(a, b) == 0;
}

int KbmTokenIndexByName(const char* token) {
    if (!token || !token[0]) return -1;
    for (int i = 0; i < kKbmTokenCount; ++i) {
        if (strcmp(kKbmTokens[i].name, token) == 0) return i;
    }
    return -1;
}

int KbmTokenIndexByVk(int vk) {
    for (int i = 0; i < kKbmTokenCount; ++i) {
        if (kKbmTokens[i].vk == vk) return i;
    }
    return -1;
}

int MouseButtonIndexOfToken(const char* token) {
    if (!token) return -1;
    if (strcmp(token, "LeftMouseButton") == 0) return 0;
    if (strcmp(token, "RightMouseButton") == 0) return 1;
    if (strcmp(token, "MiddleMouseButton") == 0) return 2;
    if (strcmp(token, "ThumbMouseButton") == 0) return 3;
    if (strcmp(token, "ThumbMouseButton2") == 0) return 4;
    return -1;
}

/* Read-only capture of the game's stock keyboard/mouse layout for each of
   our actions. Never writes to the game's bindings. */
void CaptureKbmOriginals(void* playerInput, int bindingsOffset,
                         int keyboardBindingsOffset) {
    memset(g_kbm.haveCommand, 0, sizeof(g_kbm.haveCommand));
    memset(g_kbm.origKeyCount, 0, sizeof(g_kbm.origKeyCount));
    memset(g_kbm.canonical, 0, sizeof(g_kbm.canonical));
    int count = 0;
    const unsigned char* data = BindingsArray(playerInput, bindingsOffset, &count);
    if (data) {
        for (int i = 0; i < count; ++i) {
            const unsigned char* entry = data + i * 24;
            const int nidx = *(const int*)entry;
            char keyName[40] = { 0 };
            if (!GNameToString(nidx, keyName, sizeof(keyName))) continue;
            if (!IsKbmToken(keyName)) continue;
            const int textCount = *(const int*)(entry + 12);
            const wchar_t* text = *(const wchar_t* const*)(entry + 8);
            if (!text || textCount <= 0) continue;
            for (int a = 0; a < kKbmActionCount; ++a) {
                if (!CommandMatchesSignature(text, kKbmActions[a].command)) continue;
                if (!g_kbm.haveCommand[a]) {
                    size_t n = 0;
                    while (n + 1 < 176 && n < (size_t)textCount && text[n]) {
                        g_kbm.command[a][n] = text[n];
                        ++n;
                    }
                    g_kbm.command[a][n] = 0;
                    g_kbm.haveCommand[a] = (n > 0);
                }
                int& keyCount = g_kbm.origKeyCount[a];
                bool duplicate = false;
                for (int k = 0; k < keyCount; ++k) {
                    if (strcmp(g_kbm.origKeys[a][k], keyName) == 0) {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate && keyCount < kKbmMaxOrigKeys) {
                    strncpy_s(g_kbm.origKeys[a][keyCount], 40, keyName, _TRUNCATE);
                    ++keyCount;
                }
                break;
            }
        }
    }
    /* Canonical key: the keyboardBindings entry whose EventString matches the
       action's command (this is the key the stock profile binds). */
    if (keyboardBindingsOffset > 0) {
        const unsigned char* array =
            (const unsigned char*)playerInput + keyboardBindingsOffset;
        const unsigned char* kbData = *(const unsigned char* const*)array;
        const int kbCount = *(const int*)(array + 4);
        if (kbData && kbCount > 0 && kbCount < 256) {
            for (int i = 0; i < kbCount; ++i) {
                const unsigned char* entry = kbData + i * 40;
                wchar_t eventText[256] = { 0 };
                if (!ReadWideFStringAt(entry + 12, eventText, 256)) continue;
                for (int a = 0; a < kKbmActionCount; ++a) {
                    if (g_kbm.canonical[a][0]) continue;
                    if (!CommandMatchesSignature(eventText, kKbmActions[a].command)) {
                        continue;
                    }
                    wchar_t keyText[64] = { 0 };
                    char token[40] = { 0 };
                    if (ReadWideFStringAt(entry, keyText, 64) &&
                        WideToToken(keyText, token, sizeof(token)) &&
                        IsKbmToken(token)) {
                        strncpy_s(g_kbm.canonical[a], 40, token, _TRUNCATE);
                    }
                    break;
                }
            }
        }
    }
}

/* ---- window-message remap tables (rebuilt when the profile or capture
   changes) ---------------------------------------------------------------- */
int g_kbmMapToken[kKbmTokenCount];       /* physical token -> emitted token */
bool g_kbmSwallowToken[kKbmTokenCount];
unsigned char g_kbmTokenDpad[kKbmTokenCount]; /* mapped action: 1 = DPadLeft, 2 = DPadRight */
void KbmInjectToken(int target, bool down);
void KbmReleaseInjectedKeys();
/* Track canonical keys/buttons injected down for each physical token so a
   key-up can never be lost when the remap context ends or the map changes.
   Values are target token index + 1 (0 = nothing injected down), so the
   zero-initialised array needs no initialisation. State shared with the
   low-level hook thread is protected by g_kbmInjectLock. The hook thread is
   the only thread that calls keybd_event/mouse_event (including releases
   queued by other threads, see KbmDrainInjectedReleases): concurrent
   injection from the game/render thread while the hook thread is busy with a
   real key repeat can deadlock the input path. */
SRWLOCK g_kbmInjectLock = SRWLOCK_INIT;
LONG g_kbmSentTargetPlus1[kKbmTokenCount];
/* Physical key state seen by the low-level hook (non-injected events only). */
volatile LONG g_kbmPhysDown[kKbmTokenCount];
/* Camera keys physically held when Photo Mode started: their auto-repeat
   keydowns and their final key-up are swallowed until release, so a key held
   from gameplay/combat (W/A/S/D, arrows, Q/E, Shift, F) cannot leak into the
   debug camera and make it fly on its own. A fresh press in Photo Mode works
   normally. */
volatile LONG g_photoKeyLatch[kKbmTokenCount];
volatile LONG g_kbmContextActive = 0;
/* Cross-thread key-up injection queue. keybd_event/mouse_event wait for the
   low-level hook thread to process the injected event; calling them from the
   game/render thread while that hook thread is busy with a real key repeat
   (combat movement, auto-repeat) can deadlock. Other threads therefore only
   enqueue release tokens under g_kbmInjectLock and wake the hook thread with
   kKbmDrainMessage; the hook thread injects the releases itself. */
const int kKbmInjectQueueMax = 1024;
int g_kbmInjectQueue[kKbmInjectQueueMax];
int g_kbmInjectQueueCount = 0;   /* protected by g_kbmInjectLock */
volatile LONG g_kbmDrainActive = 0;
DWORD g_kbmHookThreadId = 0;
const UINT kKbmDrainMessage = WM_APP + 0x4B;
bool KbmInjectionsPending() {
    AcquireSRWLockExclusive(&g_kbmInjectLock);
    const bool pending = g_kbmInjectQueueCount > 0 || g_kbmDrainActive != 0;
    ReleaseSRWLockExclusive(&g_kbmInjectLock);
    return pending;
}
void KbmPostDrainRequest() {
    const DWORD tid = g_kbmHookThreadId;
    if (tid) {
        PostThreadMessageW(tid, kKbmDrainMessage, 0, 0);
    }
}
void KbmQueueInjectUpLocked(int token) {
    if (token >= 0 && g_kbmInjectQueueCount < kKbmInjectQueueMax) {
        g_kbmInjectQueue[g_kbmInjectQueueCount++] = token;
    }
}
bool PhotoCameraKeyVk(int vk) {
    switch (vk) {
    case 'W': case 'A': case 'S': case 'D': case 'Q': case 'E': case 'F':
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
    case VK_LSHIFT: case VK_RSHIFT:
        return true;
    default:
        return false;
    }
}
int g_kbmActiveCount = 0;
char g_kbmRemapLogged[512] = { 0 };

void RebuildKbmRemap() {
    /* Context must be off while re-snapshotting and while the map arrays are
       rewritten: the hook re-checks the context inside the lock, so it will
       pass physical events through instead of injecting against a half-built
       map. UpdateUiStateCache re-evaluates the context right after. */
    InterlockedExchange(&g_kbmContextActive, 0);
    KbmReleaseInjectedKeys();
    AcquireSRWLockExclusive(&g_kbmInjectLock);
    for (int i = 0; i < kKbmTokenCount; ++i) {
        g_kbmMapToken[i] = -1;
        g_kbmSwallowToken[i] = false;
        g_kbmTokenDpad[i] = 0;
    }
    /* Physical keys that select the staff shot type (D-pad left/right actions,
       indices 17/18) feed the Dynamic HUD ammo clock. This works with or
       without an active remap: the bound key when the profile overrides the
       action, otherwise the captured canonical key (the game's own layout). */
    for (int a = 17; a <= 18; ++a) {
        const char* tokenName = g_kbmBound[a][0] ? g_kbmBound[a]
                                                 : g_kbm.canonical[a];
        if (!tokenName[0]) continue;
        const int ti = KbmTokenIndexByName(tokenName);
        if (ti >= 0) g_kbmTokenDpad[ti] = (unsigned char)(a == 17 ? 1 : 2);
    }
    bool eligible[kKbmActionCount];
    memset(eligible, 0, sizeof(eligible));
    for (int a = 0; a < kKbmActionCount; ++a) {
        if (!g_kbmBound[a][0]) continue;
        if (g_kbm.origKeyCount[a] == 0 && !g_kbm.canonical[a][0]) continue;
        /* Only the canonical keyboardBindings key is actually dispatched by
           the port's live keyboard path. Secondary Bindings aliases (for
           example LeftMouseButton/F/LeftShift/MiddleMouseButton for Attack,
           HeavyAttack, Block and Locator) are never honoured, so only the
           canonical key counts as neutral; anything else is remapped to it. */
        bool ownKey = false;
        if (g_kbm.canonical[a][0]) {
            ownKey = strcmp(g_kbmBound[a], g_kbm.canonical[a]) == 0;
        } else {
            for (int k = 0; k < g_kbm.origKeyCount[a] && !ownKey; ++k) {
                if (strcmp(g_kbmBound[a], g_kbm.origKeys[a][k]) == 0) ownKey = true;
            }
        }
        if (ownKey) continue;   /* already the action's dispatched stock key */
        const int bi = KbmTokenIndexByName(g_kbmBound[a]);
        if (bi < 0) continue;
        if (g_kbmMapToken[bi] >= 0) continue;   /* first action wins */
        int target = -1;
        if (g_kbm.canonical[a][0]) {
            target = KbmTokenIndexByName(g_kbm.canonical[a]);
        }
        if (target < 0) {
            for (int k = 0; k < g_kbm.origKeyCount[a]; ++k) {
                const int t = KbmTokenIndexByName(g_kbm.origKeys[a][k]);
                if (t >= 0) { target = t; break; }
            }
        }
        if (target < 0) continue;
        g_kbmMapToken[bi] = target;
        eligible[a] = true;
    }
    for (int a = 0; a < kKbmActionCount; ++a) {
        if (!eligible[a]) continue;
        for (int k = 0; k < g_kbm.origKeyCount[a]; ++k) {
            const int oi = KbmTokenIndexByName(g_kbm.origKeys[a][k]);
            if (oi >= 0 && g_kbmMapToken[oi] < 0) g_kbmSwallowToken[oi] = true;
        }
        if (g_kbm.canonical[a][0]) {
            const int oi = KbmTokenIndexByName(g_kbm.canonical[a]);
            if (oi >= 0 && g_kbmMapToken[oi] < 0) g_kbmSwallowToken[oi] = true;
        }
    }
    int active = 0;
    char summary[512] = { 0 };
    size_t used = 0;
    for (int a = 0; a < kKbmActionCount; ++a) {
        if (!eligible[a]) continue;
        ++active;
        const int n = _snprintf_s(summary + used, sizeof(summary) - used,
                                  _TRUNCATE, "%s%s=%s", used ? ", " : "",
                                  kKbmActions[a].id, g_kbmBound[a]);
        if (n > 0) used += (size_t)n;
        if (used >= sizeof(summary) - 1) break;
    }
    g_kbmActiveCount = active;
    ReleaseSRWLockExclusive(&g_kbmInjectLock);
    if (strcmp(summary, g_kbmRemapLogged) != 0) {
        strncpy_s(g_kbmRemapLogged, sizeof(g_kbmRemapLogged), summary,
                  _TRUNCATE);
        if (active > 0) {
            Log(EE_LEVEL_INFO, "input: kbm remap active (%d action(s)): %s",
                active, summary);
        } else {
            Log(EE_LEVEL_INFO, "input: kbm remap cleared");
        }
    }
}

void ApplyKbmBindings(void* playerController, void* playerInput,
                      int bindingsOffset) {
    if (!playerController || !playerInput || bindingsOffset <= 0) return;
    if (g_kbm.playerInput != playerInput ||
        g_kbm.playerController != playerController) {
        g_kbm.playerInput = playerInput;
        g_kbm.playerController = playerController;
        InterlockedExchange(&g_kbmDirty, 1);
    }
    if (InterlockedExchange(&g_kbmDirty, 0) == 0) return;
    CaptureKbmOriginals(playerInput, bindingsOffset,
                        g_ui.keyboardBindingsOff);
    RebuildKbmRemap();
}

bool TopSceneIsGameplay() {
    if (g_ui.activeScenesOff <= 0 && g_ui.uiSceneClientClass) {
        FindProperty(g_ui.uiSceneClientClass, "ActiveScenes",
                     &g_ui.activeScenesOff, NULL);
    }
    __try {
        /* InstanceValid dereferences the cached scene client, which can be a
           freed object for a poll or two around a level travel. */
        if (!InstanceValid(g_ui.uiSceneClient, g_ui.uiSceneClientClass) ||
            g_ui.activeScenesOff <= 0) {
            return false;
        }
        const unsigned char* client = (const unsigned char*)g_ui.uiSceneClient;
        void** scenes = *(void** const*)(client + g_ui.activeScenesOff);
        const unsigned sceneCount =
            *(const unsigned*)(client + g_ui.activeScenesOff + 4);
        if (!scenes || sceneCount == 0 || sceneCount > 64) return false;
        void* top = scenes[sceneCount - 1];
        if (!top) return false;
        void* sceneClass = *(void* const*)((const unsigned char*)top + 0x30);
        if (!sceneClass) return false;
        char name[128];
        if (!ReadObjectName(sceneClass, name, sizeof(name))) return false;
        return strcmp(name, "UIScene") == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool KbmRemapContextActive() {
    if (g_kbmActiveCount <= 0) return false;
    if (g_blockMask != 0 || g_photoActive) return false;
    if (InterlockedCompareExchange(&g_captureMode, 0, 0) != 0) return false;
    if (!GameIsForeground()) return false;
    if (!g_ui.playerController) return false;
    __try {
        if (g_ui.inputEnabledOff > 0 &&
            !ReadBoolProperty(g_ui.playerController, g_ui.inputEnabledOff,
                              g_ui.inputEnabledMask)) {
            return false;
        }
        return TopSceneIsGameplay();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_ui.playerController = NULL;
        return false;
    }
}

bool KbmVkIsExtended(int vk) {
    switch (vk) {
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
    case VK_PRIOR: case VK_NEXT: case VK_RCONTROL: case VK_RMENU:
    case VK_DIVIDE: case VK_NUMLOCK:
        return true;
    default:
        return false;
    }
}

/* ---- low-level keyboard / mouse-button remap (F-358) ----------------------
   The PC port's live keyboard path does not honour runtime edits of
   PlayerInput.Bindings/keyboardBindings and ignores translated window
   messages (both verified live), so the remap sits at the OS input layer:
   WH_KEYBOARD_LL + WH_MOUSE_LL hooks on a dedicated message-loop thread.
   They only act while g_kbmContextActive (normal gameplay, input enabled, no
   menu / panel / Photo Mode / capture):
   - a physical key/button mapped to an action's canonical original key is
     swallowed and the canonical key/button is injected as real input
     (keybd_event / mouse_event with our magic extra-info so it passes);
   - physical original keys of overridden actions are swallowed.
   Menus, prompts, the F10 panel and Photo Mode therefore keep stock input. */
const ULONG_PTR kKbmInjectMagic = 0x45454B42;   /* 'EEKB' */
volatile LONG g_kbmHooksReady = 0;
HHOOK g_kbmKbHook = NULL;
HHOOK g_kbmMouseHook = NULL;

void KbmReleaseInjectedKeys() {
    AcquireSRWLockExclusive(&g_kbmInjectLock);
    for (int i = 0; i < kKbmTokenCount; ++i) {
        const LONG v = g_kbmSentTargetPlus1[i];
        if (v > 0) {
            g_kbmSentTargetPlus1[i] = 0;
            KbmQueueInjectUpLocked((int)(v - 1));
        }
    }
    ReleaseSRWLockExclusive(&g_kbmInjectLock);
    KbmPostDrainRequest();
}

void KbmInjectToken(int target, bool down) {
    if (target < 0 || target >= kKbmTokenCount) return;
    const char* tname = kKbmTokens[target].name;
    const int mb = MouseButtonIndexOfToken(tname);
    if (mb >= 0) {
        DWORD flags = 0;
        DWORD data = 0;
        switch (mb) {
        case 0: flags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; break;
        case 1: flags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP; break;
        case 2: flags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; break;
        case 3:
            flags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            data = XBUTTON1;
            break;
        default:
            flags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            data = XBUTTON2;
            break;
        }
        mouse_event(flags, 0, 0, data, kKbmInjectMagic);
    } else {
        const int vk = kKbmTokens[target].vk;
        const UINT scan = MapVirtualKeyA((UINT)vk, MAPVK_VK_TO_VSC);
        DWORD flags = down ? 0 : KEYEVENTF_KEYUP;
        if (KbmVkIsExtended(vk)) flags |= KEYEVENTF_EXTENDEDKEY;
        keybd_event((BYTE)vk, (BYTE)scan, flags, kKbmInjectMagic);
    }
}

/* Runs on the low-level hook thread only: drains queued key-up requests from
   the game/render threads (see kKbmDrainMessage). */
void KbmDrainInjectedReleases() {
    int local[kKbmInjectQueueMax];
    int count = 0;
    AcquireSRWLockExclusive(&g_kbmInjectLock);
    count = g_kbmInjectQueueCount;
    if (count > kKbmInjectQueueMax) count = kKbmInjectQueueMax;
    for (int i = 0; i < count; ++i) {
        local[i] = g_kbmInjectQueue[i];
    }
    g_kbmInjectQueueCount = 0;
    if (count > 0) {
        InterlockedExchange(&g_kbmDrainActive, 1);
    }
    ReleaseSRWLockExclusive(&g_kbmInjectLock);
    for (int i = 0; i < count; ++i) {
        KbmInjectToken(local[i], false);
    }
    if (count > 0) {
        InterlockedExchange(&g_kbmDrainActive, 0);
    }
}

int KbmTokenForMouseMessage(UINT msg, WORD mouseData) {
    switch (msg) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        return KbmTokenIndexByName("LeftMouseButton");
    case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        return KbmTokenIndexByName("RightMouseButton");
    case WM_MBUTTONDOWN: case WM_MBUTTONUP:
        return KbmTokenIndexByName("MiddleMouseButton");
    case WM_XBUTTONDOWN: case WM_XBUTTONUP:
        return KbmTokenIndexByName(HIWORD(mouseData) == XBUTTON2
                                       ? "ThumbMouseButton2"
                                       : "ThumbMouseButton");
    default:
        return -1;
    }
}

bool KbmMouseMessageIsDown(UINT msg) {
    return msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN ||
           msg == WM_MBUTTONDOWN || msg == WM_XBUTTONDOWN;
}

/* Called from the low-level hooks with g_kbmInjectLock held. A physical press
   of the key bound to D-pad left/right (staff shot type swap) stamps the
   Dynamic HUD ammo clock while the hub reports live gameplay (not menus,
   cutscenes, Photo Mode or the panel). */
void NoteKbmTokenAmmo(int token) {
    if (token < 0 || token >= kKbmTokenCount) return;
    const unsigned char dir = g_kbmTokenDpad[token];
    if (dir == 0) return;
    const LONG bits = InterlockedCompareExchange(&g_uiStateBits, 0, 0);
    if (!(bits & EE_INPUT_UI_GAMEPLAY_LIVE)) return;
    const DWORD ammoNow = GetTickCount();
    InterlockedExchange(&g_lastAmmoTick, (LONG)ammoNow);
    static DWORD lastKbmAmmoLog = 0;
    if (lastKbmAmmoLog == 0 || ammoNow - lastKbmAmmoLog >= 250) {
        lastKbmAmmoLog = ammoNow;
        Log(EE_LEVEL_INFO, "input: D-pad %s ammo select (keyboard)",
            dir == 1 ? "left" : "right");
    }
}

LRESULT CALLBACK KbmLowLevelKeyboardProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && lParam &&
        (wParam == WM_KEYDOWN || wParam == WM_KEYUP ||
         wParam == WM_SYSKEYDOWN || wParam == WM_SYSKEYUP)) {
        const KBDLLHOOKSTRUCT* kb = (const KBDLLHOOKSTRUCT*)lParam;
        if (kb->dwExtraInfo != kKbmInjectMagic) {
            const int token = KbmTokenIndexByVk((int)kb->vkCode);
            if (token >= 0) {
                const bool down =
                    (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
                bool swallow = false;
                AcquireSRWLockExclusive(&g_kbmInjectLock);
                InterlockedExchange(&g_kbmPhysDown[token], down ? 1 : 0);
                if (down) NoteKbmTokenAmmo(token);
                if (InterlockedCompareExchange(&g_photoKeyLatch[token], 0, 0) != 0) {
                    /* Held from before Photo Mode: swallow repeats and the
                       final key-up until the key has been released once. */
                    if (!down) {
                        InterlockedExchange(&g_photoKeyLatch[token], 0);
                    }
                    swallow = true;
                } else if (InterlockedCompareExchange(&g_kbmContextActive, 0, 0) != 0) {
                    /* Re-check the context under the lock: Photo Mode / a
                       profile rebuild may have turned it off while this event
                       was on its way to the hook. */
                    const int target = g_kbmMapToken[token];
                    if (target >= 0 || g_kbmSwallowToken[token]) {
                        swallow = true;
                        if (target >= 0) {
                            const LONG sentPlus1 = g_kbmSentTargetPlus1[token];
                            const int sent = (sentPlus1 > 0)
                                ? (int)(sentPlus1 - 1) : -1;
                            if (down) {
                                if (sent >= 0 && sent != target) {
                                    KbmInjectToken(sent, false);
                                }
                                KbmInjectToken(target, true);
                                g_kbmSentTargetPlus1[token] = target + 1;
                            } else {
                                if (sent >= 0) {
                                    KbmInjectToken(sent, false);
                                } else {
                                    KbmInjectToken(target, false);
                                }
                                g_kbmSentTargetPlus1[token] = 0;
                            }
                        }
                    }
                }
                ReleaseSRWLockExclusive(&g_kbmInjectLock);
                if (swallow) {
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(g_kbmKbHook, code, wParam, lParam);
}

LRESULT CALLBACK KbmLowLevelMouseProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && lParam) {
        const MSLLHOOKSTRUCT* ms = (const MSLLHOOKSTRUCT*)lParam;
        if (ms->dwExtraInfo != kKbmInjectMagic) {
            const int token =
                KbmTokenForMouseMessage((UINT)wParam, (WORD)HIWORD(ms->mouseData));
            if (token >= 0) {
                const bool down = KbmMouseMessageIsDown((UINT)wParam);
                bool swallow = false;
                AcquireSRWLockExclusive(&g_kbmInjectLock);
                if (down) NoteKbmTokenAmmo(token);
                if (InterlockedCompareExchange(&g_kbmContextActive, 0, 0) != 0) {
                    const int target = g_kbmMapToken[token];
                    if (target >= 0 || g_kbmSwallowToken[token]) {
                        swallow = true;
                        if (target >= 0) {
                            const LONG sentPlus1 = g_kbmSentTargetPlus1[token];
                            const int sent = (sentPlus1 > 0)
                                ? (int)(sentPlus1 - 1) : -1;
                            if (down) {
                                if (sent >= 0 && sent != target) {
                                    KbmInjectToken(sent, false);
                                }
                                KbmInjectToken(target, true);
                                g_kbmSentTargetPlus1[token] = target + 1;
                            } else {
                                if (sent >= 0) {
                                    KbmInjectToken(sent, false);
                                } else {
                                    KbmInjectToken(target, false);
                                }
                                g_kbmSentTargetPlus1[token] = 0;
                            }
                        }
                    }
                }
                ReleaseSRWLockExclusive(&g_kbmInjectLock);
                if (swallow) {
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(g_kbmMouseHook, code, wParam, lParam);
}

DWORD WINAPI KbmLowLevelHookThread(LPVOID) {
    g_kbmHookThreadId = GetCurrentThreadId();
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&KbmLowLevelHookThread, &self);
    g_kbmKbHook = SetWindowsHookExW(WH_KEYBOARD_LL, KbmLowLevelKeyboardProc,
                                    self, 0);
    g_kbmMouseHook = SetWindowsHookExW(WH_MOUSE_LL, KbmLowLevelMouseProc,
                                       self, 0);
    if (g_kbmKbHook && g_kbmMouseHook) {
        InterlockedExchange(&g_kbmHooksReady, 1);
        Log(EE_LEVEL_INFO, "input: kbm low-level hooks installed (keyboard and "
            "mouse button remap)");
    } else {
        Log(EE_LEVEL_WARN, "input: kbm low-level hooks failed (keyboard %p, "
            "mouse %p)", (void*)g_kbmKbHook, (void*)g_kbmMouseHook);
    }
    KbmDrainInjectedReleases();
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == kKbmDrainMessage) {
            KbmDrainInjectedReleases();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

/* ---- walk toggle (experimental, optional [Controls] ToggleWalkKey) --------
   The movement speed is the normalised left-stick magnitude (0..1, 1 = full
   run). When walk mode is on, the hub takes the game's own movement override
   path (MKPlayerController.m_MovementOverridden / m_OverrideLeftStick /
   m_OverrideLeftStickMagnitude) and feeds it the normal stick direction with
   the magnitude capped to a walk (the Trip radial menu keeps its own override
   while m_bTripMenuEnabled). Switching walk mode off or leaving gameplay
   clears the override again. */
const float kWalkMaxMagnitude = 0.35f;
volatile LONG g_walkModeOn = 0;
bool g_walkPrevDown = false;
bool g_walkPadPrevDown = false;
bool g_walkOverrideOwned = false;

bool WalkContextActive() {
    if (g_blockMask != 0 || g_photoActive) return false;
    if (InterlockedCompareExchange(&g_captureMode, 0, 0) != 0) return false;
    if (!GameIsForeground()) return false;
    __try {
        if (g_ui.inputEnabledOff > 0 &&
            !ReadBoolProperty(g_ui.playerController, g_ui.inputEnabledOff,
                              g_ui.inputEnabledMask)) {
            return false;
        }
        return TopSceneIsGameplay();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_ui.playerController = NULL;
        return false;
    }
}

void ToggleWalkMode(const char* kind, const char* token) {
    const LONG was = InterlockedCompareExchange(&g_walkModeOn, 0, 0);
    const LONG nowOn = was ? 0 : 1;
    InterlockedExchange(&g_walkModeOn, nowOn);
    Log(EE_LEVEL_INFO, "input: walk mode %s (%s %s)",
        nowOn ? "on" : "off", kind, token);
}

/* Keyboard/mouse walk toggle key (polled here) and gamepad walk toggle button
   (polled in XInputGetStateDetour from the physical pad state). Either or both
   can be set; walk mode is only cleared when neither binding exists. */
void PollWalkToggle() {
    const int ti = KbmTokenIndexByName(g_settings.toggleWalkKey);
    const bool padConfigured = PadTokenIndex(g_settings.toggleWalkPad) >= 0;
    if (ti < 0) {
        if (!padConfigured && InterlockedExchange(&g_walkModeOn, 0) != 0) {
            Log(EE_LEVEL_INFO, "input: walk mode off (no toggle binding)");
        }
        g_walkPrevDown = false;
        if (!padConfigured) {
            return;
        }
    }
    if (ti < 0) {
        return;
    }
    const bool down = (GetAsyncKeyState(kKbmTokens[ti].vk) & 0x8000) != 0;
    const bool edge = down && !g_walkPrevDown;
    g_walkPrevDown = down;
    if (edge && WalkContextActive()) {
        ToggleWalkMode("key", g_settings.toggleWalkKey);
    }
}

void PollWalkPadToggle(WORD buttons, BYTE leftTrigger, BYTE rightTrigger) {
    const int pi = PadTokenIndex(g_settings.toggleWalkPad);
    bool down = false;
    if (pi >= 0) {
        if (pi == PAD_LT) {
            down = leftTrigger > 64;
        } else if (pi == PAD_RT) {
            down = rightTrigger > 64;
        } else {
            down = (buttons & kPadBits[pi]) != 0;
        }
    }
    const bool edge = down && !g_walkPadPrevDown;
    g_walkPadPrevDown = down;
    if (edge && WalkContextActive()) {
        ToggleWalkMode("pad", g_settings.toggleWalkPad);
    }
}

void UpdateWalkOverride() {
    if (!g_ui.playerController || !g_ui.mkInput) return;
    if (g_ui.moveOverriddenOff <= 0 || g_ui.moveOverriddenMask == 0 ||
        g_ui.overrideStickOff <= 0 || g_ui.overrideStickMagOff <= 0 ||
        g_ui.leftStickMagOff <= 0 || g_ui.leftStickCamRelOff <= 0) {
        return;
    }
    __try {
        unsigned char* pc = (unsigned char*)g_ui.playerController;
        const unsigned char* pi = (const unsigned char*)g_ui.mkInput;
        const bool walkOn = InterlockedCompareExchange(&g_walkModeOn, 0, 0) != 0;
        if (!walkOn || !WalkContextActive()) {
            if (g_walkOverrideOwned) {
                *(unsigned*)(pc + g_ui.moveOverriddenOff) &=
                    ~(unsigned)g_ui.moveOverriddenMask;
                float* vec = (float*)(pc + g_ui.overrideStickOff);
                vec[0] = vec[1] = vec[2] = 0.0f;
                *(float*)(pc + g_ui.overrideStickMagOff) = 0.0f;
                g_walkOverrideOwned = false;
            }
            return;
        }
        if (g_ui.lookAtTripOff > 0 &&
            ReadBoolProperty(g_ui.playerController, g_ui.lookAtTripOff,
                             g_ui.lookAtTripMask)) {
            /* The Trip radial menu (UsingTripMenu state) owns the movement
               override while it is open. */
            g_walkOverrideOwned = false;
            return;
        }
        if (!ReadBoolProperty(g_ui.playerController, g_ui.moveOverriddenOff,
                              g_ui.moveOverriddenMask)) {
            *(unsigned*)(pc + g_ui.moveOverriddenOff) |=
                (unsigned)g_ui.moveOverriddenMask;
            g_walkOverrideOwned = true;
        } else if (!g_walkOverrideOwned) {
            return;   /* someone else's override */
        }
        const float origMag = *(const float*)(pi + g_ui.leftStickMagOff);
        const float* camRel = (const float*)(pi + g_ui.leftStickCamRelOff);
        const float dx = camRel[0], dy = camRel[1], dz = camRel[2];
        const float len = sqrtf(dx * dx + dy * dy + dz * dz);
        float* vec = (float*)(pc + g_ui.overrideStickOff);
        if (len > 0.0001f) {
            vec[0] = dx / len;
            vec[1] = dy / len;
            vec[2] = dz / len;
        } else {
            vec[0] = vec[1] = vec[2] = 0.0f;
        }
        *(float*)(pc + g_ui.overrideStickMagOff) =
            (origMag > kWalkMaxMagnitude) ? kWalkMaxMagnitude : origMag;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_walkOverrideOwned = false;
    }
}


/* ---- combat encounter tracking (F-350) ------------------------------------
   MKPawn_Monkey.InCombat is only a short event timer (onStrikeImpactedOnMe,
   onStrikeBlockedByMe, onEnemySpottedYou -> SetTimer(CombatTimeout,
   StopCombat)). In a longer fight the timer expires while enemies are still
   alive and attacking, which made Dynamic HUD fade out mid-encounter.

   The AI already knows who it is fighting: NTAIController.CombatTarget points
   at the actor it is fighting (player pawn, Trip or Pigsy - all MKPawn_Friend
   subclasses) and is cleared by the controller on death / lost target. The
   hub walks WorldInfo.ControllerList (Controller.NextController) every UI
   cache update, latches every alive MKAIController_Foe enemy whose
   CombatTarget is a living friend, and keeps the combat clock alive while any
   latched encounter enemy is still alive. Latches drop immediately when the
   pawn dies/disappears, or after kCombatEnemyLatchLostTargetMs without a
   target (so fleeing an encounter cannot pin the HUD forever). While this
   tracker is available the timer-only InCombat flag is no longer used as a
   Dynamic HUD trigger; aiming and health drops still are. */

const DWORD kCombatEnemyLatchLostTargetMs = 6000;
struct CombatEnemyLatch {
    void* controller;
    void* pawn;
    DWORD lastTargetTick;
    DWORD lastSeenPass;
};
CombatEnemyLatch g_combatEnemies[64];
int g_combatEnemyCount = 0;
DWORD g_combatPass = 0;
bool g_combatLogged = false;

void PollCombatEncounter(DWORD now, bool* trackingReady) {
    if (trackingReady) {
        *trackingReady = false;
    }
    if (!g_ui.playerController || g_ui.worldInfoOff <= 0 ||
        g_ui.controllerListOff <= 0 || g_ui.nextControllerOff <= 0 ||
        g_ui.combatTargetOff <= 0 || g_ui.controllerPawnOff <= 0 ||
        !g_ui.foeControllerClass || !g_ui.friendPawnClass) {
        return;
    }
    __try {
        void* world = *(void* const*)((const unsigned char*)g_ui.playerController +
                                      g_ui.worldInfoOff);
        if (!world) {
            return;
        }
        void* controller = *(void* const*)((const unsigned char*)world +
                                           g_ui.controllerListOff);
        ++g_combatPass;
        if (g_combatPass == 0) {
            g_combatPass = 1;
        }
        const DWORD pass = g_combatPass;
        bool anyTargeting = false;
        unsigned visited = 0;
        while (controller && visited++ < 512) {
            void* cls = *(void* const*)((const unsigned char*)controller + 0x30);
            if (cls && ClassChainContains(cls, g_ui.foeControllerClass)) {
                void* pawn = *(void* const*)((const unsigned char*)controller +
                                             g_ui.controllerPawnOff);
                bool alive = false;
                if (pawn) {
                    float hp = 1.0f;
                    if (g_ui.healthOff > 0) {
                        hp = *(const float*)((const unsigned char*)pawn + g_ui.healthOff);
                    }
                    alive = hp > 0.01f;
                }
                if (!alive) {
                    pawn = NULL;
                }
                CombatEnemyLatch* latch = NULL;
                for (int i = 0; i < g_combatEnemyCount; ++i) {
                    if (g_combatEnemies[i].controller == controller) {
                        latch = &g_combatEnemies[i];
                        break;
                    }
                }
                if (pawn) {
                    void* target = *(void* const*)((const unsigned char*)controller +
                                                   g_ui.combatTargetOff);
                    bool targetFriend = false;
                    if (target) {
                        void* targetCls = *(void* const*)((const unsigned char*)target + 0x30);
                        if (targetCls && ClassChainContains(targetCls, g_ui.friendPawnClass)) {
                            float thp = 1.0f;
                            if (g_ui.healthOff > 0) {
                                thp = *(const float*)((const unsigned char*)target + g_ui.healthOff);
                            }
                            targetFriend = thp > 0.01f;
                        }
                    }
                    if (latch) {
                        latch->pawn = pawn;
                        latch->lastSeenPass = pass;
                        if (targetFriend) {
                            latch->lastTargetTick = now;
                            anyTargeting = true;
                        }
                    } else if (targetFriend) {
                        anyTargeting = true;
                        if (g_combatEnemyCount < 64) {
                            CombatEnemyLatch& e = g_combatEnemies[g_combatEnemyCount++];
                            e.controller = controller;
                            e.pawn = pawn;
                            e.lastTargetTick = now;
                            e.lastSeenPass = pass;
                        }
                    }
                }
            }
            void* next = *(void* const*)((const unsigned char*)controller +
                                         g_ui.nextControllerOff);
            if (!next || next == controller) {
                break;
            }
            controller = next;
        }
        bool latchActive = false;
        for (int i = 0; i < g_combatEnemyCount;) {
            CombatEnemyLatch& e = g_combatEnemies[i];
            bool alive = false;
            if (e.lastSeenPass == pass && e.pawn) {
                float hp = 1.0f;
                if (g_ui.healthOff > 0) {
                    hp = *(const float*)((const unsigned char*)e.pawn + g_ui.healthOff);
                }
                alive = hp > 0.01f;
            }
            const bool lostTooLong =
                (DWORD)(now - e.lastTargetTick) > kCombatEnemyLatchLostTargetMs;
            if (!alive || lostTooLong) {
                g_combatEnemies[i] = g_combatEnemies[g_combatEnemyCount - 1];
                --g_combatEnemyCount;
                continue;
            }
            latchActive = true;
            ++i;
        }
        const bool active = anyTargeting || latchActive;
        if (active) {
            InterlockedExchange(&g_lastCombatTick, (LONG)now);
        }
        if (trackingReady) {
            *trackingReady = true;
        }
        if (active && !g_combatLogged) {
            g_combatLogged = true;
            Log(EE_LEVEL_INFO, "input: combat encounter active (%d enemies tracked)",
                g_combatEnemyCount);
        } else if (!active && g_combatLogged) {
            g_combatLogged = false;
            Log(EE_LEVEL_INFO, "input: combat encounter cleared");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (trackingReady) {
            *trackingReady = false;
        }
    }
}

void UpdateWalkOverride();

void UpdateUiStateCache(DWORD now, bool force = false) {
    PollMenuMouseClicks();
    PollWalkToggle();
    UpdateWalkOverride();
    if (g_blockMask == 0 && AnyKeyboardKeyDown()) {
        NotePlayerActivity();
    }
    if (!g_mainBase) {
        return;
    }
    if (!force && now - g_lastUiCacheTick < 40) {
        return;
    }
    g_lastUiCacheTick = now;
    LONG bits = 0;
    bool aimingNow = false;
    if (g_active == ActiveKeyboard) bits |= EE_INPUT_UI_HOTSWAP_MOUSE;
    if (g_active == ActivePad) bits |= EE_INPUT_UI_HOTSWAP_PAD;
    bits |= EE_INPUT_UI_MENU_MOUSE_ON;
    if (g_padSwitchPending || g_cursorParked) bits |= EE_INPUT_UI_CURSOR_SUPPRESSED;
    if (g_padConnected) bits |= EE_INPUT_UI_PAD_CONNECTED;
    if (GameIsForeground()) bits |= EE_INPUT_UI_FOREGROUND;
    if (g_blockMask != 0) bits |= EE_INPUT_UI_BLOCKED;
    __try {
        if (!g_ui.mkInputClass) {
            g_ui.mkInputClass = FindClassObject("MKInput");
            if (g_ui.mkInputClass) {
                FindProperty(g_ui.mkInputClass, "bUsingGamepad",
                             &g_ui.usingGamepadOff, &g_ui.usingGamepadMask);
                FindProperty(g_ui.mkInputClass, "bInvertMouse",
                             &g_ui.invertMouseOff, &g_ui.invertMouseMask);
                FindProperty(g_ui.mkInputClass, "bInvertTurn",
                             &g_ui.invertTurnOff, &g_ui.invertTurnMask);
                FindProperty(g_ui.mkInputClass, "Bindings",
                             &g_ui.bindingsOff, NULL);
                FindProperty(g_ui.mkInputClass, "keyboardBindings",
                             &g_ui.keyboardBindingsOff, NULL);
                FindProperty(g_ui.mkInputClass, "m_fLeftStickMagnitude",
                             &g_ui.leftStickMagOff, NULL);
                FindProperty(g_ui.mkInputClass, "m_vLeftStick_CamRel",
                             &g_ui.leftStickCamRelOff, NULL);
                FindProperty(g_ui.mkInputClass, "m_RightInputDeadzone",
                             &g_ui.stickDeadzoneOff, NULL);
                FindProperty(g_ui.mkInputClass, "m_RightInputExponent",
                             &g_ui.stickExponentOff, NULL);
            }
        }
        if (!g_ui.uiSceneClientClass) {
            g_ui.uiSceneClientClass = FindClassObject("GameUISceneClient");
            if (g_ui.uiSceneClientClass) {
                FindProperty(g_ui.uiSceneClientClass, "bRenderCursor",
                             &g_ui.renderCursorOff, &g_ui.renderCursorMask);
                FindProperty(g_ui.uiSceneClientClass, "CurrentMouseCursor",
                             &g_ui.cursorTextureOff, NULL);
                FindProperty(g_ui.uiSceneClientClass, "ActiveScenes",
                             &g_ui.activeScenesOff, NULL);
            }
        }
        if (!g_ui.gameViewportClass) {
            g_ui.gameViewportClass = FindClassObject("MKReplayGameViewportClient");
            if (!g_ui.gameViewportClass) {
                g_ui.gameViewportClass = FindClassObject("GameViewportClient");
            }
            if (g_ui.gameViewportClass) {
                FindProperty(g_ui.gameViewportClass, "bDisplayingUIMouseCursor",
                             &g_ui.displayingCursorOff, &g_ui.displayingCursorMask);
            }
        }
        if (!g_ui.playerControllerClass) {
            g_ui.playerControllerClass = FindClassObject("MKPlayerController_Monkey");
            if (!g_ui.playerControllerClass) {
                g_ui.playerControllerClass = FindClassObject("MKPlayerController");
            }
            if (g_ui.playerControllerClass) {
                FindProperty(g_ui.playerControllerClass, "bCinematicMode",
                             &g_ui.cinematicOff, &g_ui.cinematicMask);
                /* This controller keeps the active pawn in m_NTPawn; the
                   generic Controller.Pawn is left null. Fall back to Pawn for
                   stock controllers. */
                if (!FindProperty(g_ui.playerControllerClass, "m_NTPawn",
                                  &g_ui.pawnOff, NULL) || g_ui.pawnOff <= 0) {
                    FindProperty(g_ui.playerControllerClass, "Pawn",
                                 &g_ui.pawnOff, NULL);
                }
                FindProperty(g_ui.playerControllerClass, "WorldInfo",
                             &g_ui.worldInfoOff, NULL);
                FindProperty(g_ui.playerControllerClass, "m_bIsLookingAtTrip",
                             &g_ui.lookAtTripOff, &g_ui.lookAtTripMask);
                FindProperty(g_ui.playerControllerClass, "m_MouseSensitivity",
                             &g_ui.mouseSensOff, NULL);
                FindProperty(g_ui.playerControllerClass, "m_IsInputEnabled",
                             &g_ui.inputEnabledOff, &g_ui.inputEnabledMask);
                FindProperty(g_ui.playerControllerClass, "m_MovementOverridden",
                             &g_ui.moveOverriddenOff, &g_ui.moveOverriddenMask);
                FindProperty(g_ui.playerControllerClass, "m_OverrideLeftStick",
                             &g_ui.overrideStickOff, NULL);
                FindProperty(g_ui.playerControllerClass,
                             "m_OverrideLeftStickMagnitude",
                             &g_ui.overrideStickMagOff, NULL);
            }
        }
        if (!g_ui.worldInfoClass) {
            g_ui.worldInfoClass = FindClassObject("NTWorldInfo");
            if (!g_ui.worldInfoClass) {
                g_ui.worldInfoClass = FindClassObject("WorldInfo");
            }
            if (g_ui.worldInfoClass) {
                FindProperty(g_ui.worldInfoClass, "ControllerList",
                             &g_ui.controllerListOff, NULL);
            }
        }
        if (g_ui.nextControllerOff <= 0) {
            void* controllerBase = FindClassObject("Controller");
            if (controllerBase) {
                FindProperty(controllerBase, "NextController",
                             &g_ui.nextControllerOff, NULL);
            }
        }
        if (!g_ui.ntaiControllerClass) {
            g_ui.ntaiControllerClass = FindClassObject("NTAIController");
            if (g_ui.ntaiControllerClass) {
                FindProperty(g_ui.ntaiControllerClass, "CombatTarget",
                             &g_ui.combatTargetOff, NULL);
                FindProperty(g_ui.ntaiControllerClass, "m_NTPawn",
                             &g_ui.controllerPawnOff, NULL);
            }
        }
        if (!g_ui.foeControllerClass) {
            g_ui.foeControllerClass = FindClassObject("MKAIController_Foe");
        }
        if (!g_ui.friendPawnClass) {
            g_ui.friendPawnClass = FindClassObject("MKPawn_Friend");
        }
        if (!g_ui.mkPawnClass) {
            g_ui.mkPawnClass = FindClassObject("MKPawn_Monkey");
            if (g_ui.mkPawnClass) {
                FindProperty(g_ui.mkPawnClass, "InCombat",
                             &g_ui.inCombatOff, &g_ui.inCombatMask);
                FindProperty(g_ui.mkPawnClass, "m_Health",
                             &g_ui.healthOff, NULL);
                FindProperty(g_ui.mkPawnClass, "m_iNumTechOrbs",
                             &g_ui.numTechOrbsOff, NULL);
                FindProperty(g_ui.mkPawnClass, "MovementComponent",
                             &g_ui.movementComponentOff, NULL);
            }
        }
        if (!g_ui.moveComponentClass) {
            g_ui.moveComponentClass = FindClassObject("MKMovementComponentMonkey");
            if (g_ui.moveComponentClass) {
                FindProperty(g_ui.moveComponentClass, "ActiveMovementType",
                             &g_ui.activeMoveTypeOff, NULL);
            }
        }
        if (!g_ui.aimMoveTypeClass) {
            g_ui.aimMoveTypeClass = FindClassObject("MKMovementType_Monkey_Aim");
        }
        if (!InstanceValid(g_ui.mkInput, g_ui.mkInputClass)) {
            g_ui.mkInput = FindInstanceOf(g_ui.mkInputClass);
        }
        if (!InstanceValid(g_ui.uiSceneClient, g_ui.uiSceneClientClass)) {
            g_ui.uiSceneClient = FindInstanceOf(g_ui.uiSceneClientClass);
        }
        if (!InstanceValid(g_ui.gameViewport, g_ui.gameViewportClass)) {
            g_ui.gameViewport = FindInstanceOf(g_ui.gameViewportClass);
        }
        if (g_ui.playerControllerClass) {
            void* livePc = LiveLocalPlayerActor();
            if (livePc && livePc != g_ui.playerController &&
                InstanceValid(livePc, g_ui.playerControllerClass)) {
                g_ui.playerController = livePc;
            }
        }
        if (!InstanceValid(g_ui.playerController, g_ui.playerControllerClass)) {
            g_ui.playerController = FindInstanceOf(g_ui.playerControllerClass);
        }
        if (ReadBoolProperty(g_ui.playerController, g_ui.cinematicOff,
                             g_ui.cinematicMask)) {
            bits |= EE_INPUT_UI_CINEMATIC;
        }
        /* LB locator ring: m_bIsLookingAtTrip is set for the whole
           UsingTripMenu state (any binding, not only raw LB), so Dynamic HUD
           can bring the ring and HUD back on the same press. */
        if (ReadBoolProperty(g_ui.playerController, g_ui.lookAtTripOff,
                             g_ui.lookAtTripMask)) {
            InterlockedExchange(&g_lastLocatorTick, (LONG)now);
        }
        /* Clean Dynamic HUD combat signals: MKPawn_Monkey.InCombat,
           IsAiming()'s active movement type, and a drop in NTPawn.m_Health. */
        if (g_ui.playerController && g_ui.pawnOff > 0 && g_ui.mkPawnClass) {
            void* pawn = *(void* const*)((const unsigned char*)g_ui.playerController +
                                         g_ui.pawnOff);
            if (pawn && InstanceValid(pawn, g_ui.mkPawnClass)) {
                const bool pawnChanged = (g_ui.trackedPawn != pawn);
                if (pawnChanged) {
                    g_ui.trackedPawn = pawn;
                    if (g_ui.healthOff > 0) {
                        g_ui.trackedHealth =
                            *(const float*)((const unsigned char*)pawn + g_ui.healthOff);
                    }
                    if (g_ui.numTechOrbsOff > 0) {
                        g_ui.trackedTechOrbs =
                            *(const int*)((const unsigned char*)pawn + g_ui.numTechOrbsOff);
                    }
                }
                if (g_ui.healthOff > 0) {
                    const float health = *(const float*)((const unsigned char*)pawn +
                                                         g_ui.healthOff);
                    if (!pawnChanged) {
                        if (health < g_ui.trackedHealth - 0.01f) {
                            InterlockedExchange(&g_lastCombatTick, (LONG)now);
                        } else if (health > g_ui.trackedHealth + 0.01f) {
                            /* Health pack pickup: MKTouchedPickup_Health.GiveTo ->
                               MKPawn_Monkey.Heal raises m_Health (only allowed
                               below max), so a rise is a health pack. */
                            InterlockedExchange(&g_lastPickupTick, (LONG)now);
                            Log(EE_LEVEL_INFO, "input: pickup health pack "
                                "(m_Health %.2f -> %.2f)",
                                g_ui.trackedHealth, health);
                        }
                    }
                    g_ui.trackedHealth = health;
                }
                if (g_ui.numTechOrbsOff > 0) {
                    const int orbs = *(const int*)((const unsigned char*)pawn +
                                                   g_ui.numTechOrbsOff);
                    if (!pawnChanged && orbs > g_ui.trackedTechOrbs) {
                        /* Tech orb pickup: MKPawn_Monkey.TechOrbCollected adds
                           to m_iNumTechOrbs; spending orbs only lowers it. */
                        InterlockedExchange(&g_lastPickupTick, (LONG)now);
                        static DWORD lastOrbLog = 0;
                        if (lastOrbLog == 0 || now - lastOrbLog >= 1000) {
                            lastOrbLog = now;
                            Log(EE_LEVEL_INFO, "input: pickup tech orbs "
                                "(m_iNumTechOrbs %d -> %d)",
                                g_ui.trackedTechOrbs, orbs);
                        }
                    }
                    g_ui.trackedTechOrbs = orbs;
                }
                if (g_ui.movementComponentOff > 0 && g_ui.activeMoveTypeOff > 0) {
                    void* move = *(void* const*)((const unsigned char*)pawn +
                                                 g_ui.movementComponentOff);
                    if (move) {
                        void* active = *(void* const*)((const unsigned char*)move +
                                                       g_ui.activeMoveTypeOff);
                        if (active) {
                            void* activeClass = *(void* const*)((const unsigned char*)active + 0x30);
                            if (activeClass && g_ui.aimMoveTypeClass &&
                                ClassChainContains(activeClass, g_ui.aimMoveTypeClass)) {
                                InterlockedExchange(&g_lastCombatTick, (LONG)now);
                                aimingNow = true;
                            }
                        }
                    }
                }
                /* F-350: keep the combat clock alive while any enemy of the
                   encounter is still alive and fighting the party. When this
                   tracker is operational it replaces the timer-only InCombat
                   flag, so the HUD only ends once the encounter is over. */
                bool encounterTrackingReady = false;
                PollCombatEncounter(now, &encounterTrackingReady);
                if (!encounterTrackingReady &&
                    ReadBoolProperty(pawn, g_ui.inCombatOff, g_ui.inCombatMask)) {
                    InterlockedExchange(&g_lastCombatTick, (LONG)now);
                }
            } else {
                g_ui.trackedPawn = NULL;
                PollCombatEncounter(now, NULL);
            }
        }
        const int debugMode = DebugCameraModeFromCache();
        if (debugMode == 1) bits |= EE_INPUT_UI_DEBUG_MODE1;
        if (debugMode == 2) bits |= EE_INPUT_UI_DEBUG_MODE2;
        if (ReadBoolProperty(g_ui.mkInput, g_ui.usingGamepadOff,
                             g_ui.usingGamepadMask)) {
            bits |= EE_INPUT_UI_USING_GAMEPAD;
        }
        if (ReadBoolProperty(g_ui.uiSceneClient, g_ui.renderCursorOff,
                             g_ui.renderCursorMask)) {
            bits |= EE_INPUT_UI_RENDER_CURSOR;
        }
        if (ReadBoolProperty(g_ui.gameViewport, g_ui.displayingCursorOff,
                             g_ui.displayingCursorMask)) {
            bits |= EE_INPUT_UI_DISPLAYING_CURSOR;
        }
        /* Live gameplay context for Photo Mode entry: the hub's own player
           controller/pawn/scene check, independent of HUD draw timing. */
        if ((bits & (EE_INPUT_UI_FOREGROUND | EE_INPUT_UI_BLOCKED |
                     EE_INPUT_UI_RENDER_CURSOR | EE_INPUT_UI_CINEMATIC |
                     EE_INPUT_UI_DEBUG_MODE1 | EE_INPUT_UI_DEBUG_MODE2)) ==
                EE_INPUT_UI_FOREGROUND &&
            InterlockedCompareExchange(&g_photoActive, 0, 0) == 0 &&
            g_ui.playerController && g_ui.pawnOff > 0 &&
            g_ui.inputEnabledOff > 0 && g_ui.mkPawnClass &&
            ReadBoolProperty(g_ui.playerController, g_ui.inputEnabledOff,
                             g_ui.inputEnabledMask) &&
            TopSceneIsGameplay()) {
            void* livePawn = *(void* const*)((const unsigned char*)g_ui.playerController +
                                             g_ui.pawnOff);
            if (livePawn && InstanceValid(livePawn, g_ui.mkPawnClass)) {
                bits |= EE_INPUT_UI_GAMEPLAY_LIVE;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_ui.mkInput = NULL;
        g_ui.uiSceneClient = NULL;
        g_ui.gameViewport = NULL;
        g_ui.playerController = NULL;
        aimingNow = false;
    }
    /* Raw mouse camera state: refreshed with the UI bits (40 ms). */
    if (g_ui.mkInput) {
        __try {
            const bool invertX = ReadBoolProperty(g_ui.mkInput,
                g_ui.invertTurnOff, g_ui.invertTurnMask);
            const bool invertY = ReadBoolProperty(g_ui.mkInput,
                g_ui.invertMouseOff, g_ui.invertMouseMask);
            InterlockedExchange(&g_rawInvertX, invertX ? 1 : 0);
            InterlockedExchange(&g_rawInvertY, invertY ? 1 : 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    if (g_ui.playerController && g_ui.mouseSensOff > 0) {
        __try {
            float sensitivity = *(const float*)((const unsigned char*)g_ui.playerController +
                                                g_ui.mouseSensOff);
            if (sensitivity > 0.05f && sensitivity < 10.0f) {
                LONG bitsSens = 0;
                memcpy(&bitsSens, &sensitivity, sizeof(bitsSens));
                InterlockedExchange(&g_rawPlayerSensBits, bitsSens);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    const bool foreground = (bits & EE_INPUT_UI_FOREGROUND) != 0;
    const LONG rawBlockBits = EE_INPUT_UI_RENDER_CURSOR | EE_INPUT_UI_CINEMATIC |
        EE_INPUT_UI_DEBUG_MODE1 | EE_INPUT_UI_DEBUG_MODE2;
    const LONG rawCamTick = InterlockedCompareExchange(&g_rawCamTick, 0, 0);
    const bool rawCamLive = rawCamTick != 0 &&
        (LONG)((LONG)now - rawCamTick) < 750;
    const bool rawHooksReady =
        InterlockedCompareExchange(&g_rawHookInstalled, 0, 0) != 0;
    const bool rawAllowed = g_settings.rawMouseInput && !g_photoActive &&
        g_blockMask == 0 && foreground && (bits & rawBlockBits) == 0 &&
        !aimingNow && rawHooksReady && rawCamLive;
    InterlockedExchange(&g_rawAllowed, rawAllowed ? 1 : 0);
    if (g_settings.rawMouseInput && rawHooksReady &&
        InterlockedExchange(&g_rawStateLogged, rawAllowed ? 1 : 0) !=
            (rawAllowed ? 1 : 0)) {
        Log(EE_LEVEL_INFO, "input: raw mouse camera %s",
            rawAllowed ? "active" : "paused (stock mouse)");
    }
    if (!rawAllowed) {
        InterlockedExchange(&g_rawDx, 0);
        InterlockedExchange(&g_rawDy, 0);
    }
    if (g_ui.mkInput && g_ui.stickDeadzoneOff > 0 && g_ui.stickExponentOff > 0) {
        __try {
            float* deadzone = (float*)((unsigned char*)g_ui.mkInput + g_ui.stickDeadzoneOff);
            float* exponent = (float*)((unsigned char*)g_ui.mkInput + g_ui.stickExponentOff);
            if (g_stickTrackedInput != g_ui.mkInput) {
                g_stickTrackedInput = g_ui.mkInput;
                g_stickAuthoredDeadzone = *deadzone;
                g_stickAuthoredExponent = *exponent;
                g_stickLastWrittenDeadzone = -1.0f;
                g_stickLastWrittenExponent = -1.0f;
                g_stickLoggedDeadzone = -1.0f;
                g_stickLoggedExponent = -1.0f;
            } else {
                if (g_stickLastWrittenDeadzone >= 0.0f &&
                    fabsf(*deadzone - g_stickLastWrittenDeadzone) > 0.0005f) {
                    g_stickAuthoredDeadzone = *deadzone;
                    g_stickLastWrittenDeadzone = -1.0f;
                }
                if (g_stickLastWrittenExponent >= 0.0f &&
                    fabsf(*exponent - g_stickLastWrittenExponent) > 0.0005f) {
                    g_stickAuthoredExponent = *exponent;
                    g_stickLastWrittenExponent = -1.0f;
                }
            }
            if (g_stickAuthoredDeadzone < 0.0f) g_stickAuthoredDeadzone = 0.0f;
            if (g_stickAuthoredDeadzone > 0.9f) g_stickAuthoredDeadzone = 0.9f;
            if (g_stickAuthoredExponent < 0.1f) g_stickAuthoredExponent = 0.1f;
            if (g_stickAuthoredExponent > 10.0f) g_stickAuthoredExponent = 10.0f;
            float targetDeadzone = g_stickAuthoredDeadzone *
                ((float)g_settings.stickDeadzonePercent / 100.0f);
            if (targetDeadzone > 0.85f) targetDeadzone = 0.85f;
            if (targetDeadzone < 0.0f) targetDeadzone = 0.0f;
            float targetExponent = g_stickAuthoredExponent *
                ((float)g_settings.stickResponsePercent / 100.0f);
            if (targetExponent < 0.25f) targetExponent = 0.25f;
            if (targetExponent > 8.0f) targetExponent = 8.0f;
            if (fabsf(*deadzone - targetDeadzone) > 0.0005f) {
                *deadzone = targetDeadzone;
            }
            if (fabsf(*exponent - targetExponent) > 0.0005f) {
                *exponent = targetExponent;
            }
            g_stickLastWrittenDeadzone = targetDeadzone;
            g_stickLastWrittenExponent = targetExponent;
            if (!g_stickLogged ||
                fabsf(targetDeadzone - g_stickLoggedDeadzone) > 0.0005f ||
                fabsf(targetExponent - g_stickLoggedExponent) > 0.0005f) {
                g_stickLogged = true;
                g_stickLoggedDeadzone = targetDeadzone;
                g_stickLoggedExponent = targetExponent;
                Log(EE_LEVEL_INFO, "input: stick deadzone %.3f -> %.3f (%d%%), "
                    "response exponent %.2f -> %.2f (%d%%)",
                    g_stickAuthoredDeadzone, targetDeadzone,
                    g_settings.stickDeadzonePercent,
                    g_stickAuthoredExponent, targetExponent,
                    g_settings.stickResponsePercent);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_stickTrackedInput = NULL;
        }
    }
    if (g_ui.mkInput && g_ui.playerController && g_ui.bindingsOff > 0) {
        __try {
            ApplyKbmBindings(g_ui.playerController, g_ui.mkInput,
                             g_ui.bindingsOff);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_kbm.playerInput = NULL;   /* force re-resolve on next poll */
            InterlockedExchange(&g_kbmDirty, 1);
        }
    }
    {
        const LONG wasActive = InterlockedExchange(&g_kbmContextActive,
                                KbmRemapContextActive() ? 1 : 0);
        if (wasActive != 0 &&
            InterlockedCompareExchange(&g_kbmContextActive, 0, 0) == 0) {
            KbmReleaseInjectedKeys();
        }
    }
    InterlockedExchange(&g_uiStateBits, bits);
}

/* ---- forced gamepad re-poll (instant mouse -> controller hotswap) --------
   The game's input update loops over its four gamepad slots (array pointer at
   main+RVA 0x206C4D4, count at +0x206C4D8, 0x1F0 bytes per slot). A slot with
   no device object (the XInput slots) only calls XInputGetState while its
   probe flag at slot+0x1EC is nonzero. A failed poll writes 0 there and the
   game then re-probes only occasionally (~every 2 s), which made the first
   controller press in mouse mode take up to 2 s to be noticed. While the hub
   reports the pad absent in mouse mode it polls the real pad from the
   DirectInput hooks (the game still polls mouse/keyboard every frame in
   menus), switches to the pad and sets the probe flag back to 1 so the next
   input update calls XInputGetState immediately and gets the connected state. */
const uintptr_t kRvaGamepadSlots = 0x0206C4D4;
const uintptr_t kRvaGamepadSlotCount = 0x0206C4D8;

void ForceGamepadRepoll() {
    if (!g_mainBase) return;
    __try {
        unsigned char* slots = *(unsigned char**)(g_mainBase + kRvaGamepadSlots);
        const int count = *(const int*)(g_mainBase + kRvaGamepadSlotCount);
        if (!slots || count <= 0) return;
        if (*(void**)slots == NULL) {
            *(int*)(slots + 0x1EC) = 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool PollRealPadForHotswap(XInputState* outState) {
    memset(outState, 0, sizeof(*outState));
    if (!g_realGetState) return false;
    XINPUT_STATE state;
    memset(&state, 0, sizeof(state));
    if (g_realGetState(0, &state) != ERROR_SUCCESS) return false;
    memcpy(outState, &state, sizeof(*outState));
    return true;
}

/* ---- menu cursor parking (mouse -> pad hover clearing) -------------------
   The frontend pointer indicator (chevron + line + ring notch) follows the
   mouse-hovered item, while the highlight bar follows the pad selection.
   After hovering an item, switching to pad with the cursor still over it
   leaves the indicator pinned to that item when the D-pad moves the
   highlight. Moving the cursor off the item while the game is still in mouse
   mode clears the hover; so the hub parks the Windows cursor on a blank
   corner as soon as pad input is seen, lets one frame pass (the game clears
   its hover while still in mouse mode), then completes the switch on the next
   DirectInput poll and forces the XInput re-poll. The cursor stays parked
   while the pad owns the menus (the game hides the system cursor and the
   overlay cursor is suppressed via EE_INPUT_UI_CURSOR_SUPPRESSED; extra mouse
   motion is accumulated), and is restored to its original position plus
   parked motion when the mouse takes over again / the menu closes / the
   window loses focus. */
void CancelPadSwitch() {
    g_padSwitchPending = false;
    g_padSwitchTick = 0;
}

bool MenuParkPoint(POINT* out) {
    HWND window = GameWindow();
    if (!window || !out) return false;
    POINT pt = { 8, 8 };
    if (!ClientToScreen(window, &pt)) return false;
    *out = pt;
    return true;
}

void ParkMenuCursor() {
    if (g_cursorParked) return;
    POINT cur;
    if (!GetCursorPos(&cur)) return;
    POINT park;
    if (!MenuParkPoint(&park)) return;
    g_cursorRestorePos = cur;
    g_cursorParkPos = park;
    g_cursorParked = true;
    SetCursorPos(park.x, park.y);
}

void KeepMenuCursorParked() {
    if (!g_cursorParked) return;
    POINT cur;
    if (!GetCursorPos(&cur)) return;
    if (cur.x != g_cursorParkPos.x || cur.y != g_cursorParkPos.y) {
        g_cursorRestorePos.x += cur.x - g_cursorParkPos.x;
        g_cursorRestorePos.y += cur.y - g_cursorParkPos.y;
        SetCursorPos(g_cursorParkPos.x, g_cursorParkPos.y);
    }
}

void UnparkMenuCursor() {
    if (!g_cursorParked) return;
    g_cursorParked = false;
    POINT cur;
    if (GetCursorPos(&cur) &&
        (cur.x != g_cursorParkPos.x || cur.y != g_cursorParkPos.y)) {
        /* Include motion made while the pad or keyboard owned the menus (the
           cursor may have moved freely from the park point). */
        g_cursorRestorePos.x += cur.x - g_cursorParkPos.x;
        g_cursorRestorePos.y += cur.y - g_cursorParkPos.y;
    }
    SetCursorPos(g_cursorRestorePos.x, g_cursorRestorePos.y);
}

/* Completes a mouse -> pad switch once at least one frame has passed with
   the cursor parked: the game's UI has cleared its mouse hover by then. If
   the pad tap ended before the switch completed, the pending state is
   cancelled and the cursor restored. */
void CompletePendingPadSwitch(DWORD now) {
    g_padSwitchPending = false;
    XInputState pad;
    const bool connected = PollRealPadForHotswap(&pad);
    g_padConnected = connected;
    if (!connected || !PadIsActive(&pad)) {
        UnparkMenuCursor();
        UpdateUiStateCache(now, true);
        return;
    }
    g_active = ActivePad;
    InterlockedExchange(&g_menuMouseAccum, 0);
    KeepMenuCursorParked();
    ForceGamepadRepoll();
    UpdateUiStateCache(now, true);
    Log(EE_LEVEL_INFO, "input: hotswap: controller is active - reporting it "
        "connected");
}

/* Runs from the DirectInput detours (every frame in menus) while mouse-in-menus
   is on. Keeps the UI state cache fresh, notices a controller when the game's
   XInput retry is slow (clearing the mouse hover first), and restores the pad
   immediately when a menu session ends (e.g., gameplay started with the
   mouse) so the controller is not left reported absent for up to 2 s. */
void ServiceMenuHotswap() {
    const DWORD now = GetTickCount();
    UpdateUiStateCache(now);
    const LONG uiBits = InterlockedCompareExchange(&g_uiStateBits, 0, 0);
    const bool menuContext = (uiBits & EE_INPUT_UI_RENDER_CURSOR) != 0;
    if (!GameIsForeground()) {
        CancelPadSwitch();
        UnparkMenuCursor();
        return;
    }
    if (g_active == ActiveKeyboard && !menuContext) {
        CancelPadSwitch();
        UnparkMenuCursor();
        g_active = ActiveUnknown;
        ForceGamepadRepoll();
        UpdateUiStateCache(now, true);
        Log(EE_LEVEL_INFO, "input: hotswap: left menu context - controller "
            "reported connected");
        return;
    }
    if (!menuContext) return;
    if (g_active == ActivePad) {
        KeepMenuCursorParked();
        return;
    }
    if (g_active != ActiveKeyboard) return;
    if (g_padSwitchPending) {
        if (now - g_padSwitchTick >= 12) {
            CompletePendingPadSwitch(now);
        }
        return;
    }
    if (g_cursorParked) {
        /* Keyboard owns the menus with the cursor parked; bring the cursor
           back only when the mouse is actually moved or clicked so keyboard
           navigation is not overridden by hover at the restored position. */
        bool mouseMoved = false;
        const LONG rawMouse = InterlockedCompareExchange(&g_menuMouseAccum, 0, 0);
        if (rawMouse >= 2) {
            InterlockedExchange(&g_menuMouseAccum, 0);
            mouseMoved = true;
        }
        POINT cur;
        if (!mouseMoved && GetCursorPos(&cur)) {
            int dx = cur.x - g_cursorParkPos.x;
            int dy = cur.y - g_cursorParkPos.y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            if (dx + dy >= 2) mouseMoved = true;
        }
        if (mouseMoved) {
            UnparkMenuCursor();
            UpdateUiStateCache(now, true);
        }
    }
    static DWORD lastPoll = 0;
    static bool lastConnected = false;
    const DWORD interval = lastConnected ? 4u : 100u;
    if (now - lastPoll < interval) return;
    lastPoll = now;
    XInputState pad;
    const bool connected = PollRealPadForHotswap(&pad);
    lastConnected = connected;
    g_padConnected = connected;
    if (!connected || !PadIsActive(&pad)) return;
    /* Pad input while the mouse owns the menus: park the cursor on the blank
       corner now and complete the switch on the next call (>= 12 ms later),
       after the game cleared its hover while still in mouse mode. */
    ParkMenuCursor();
    g_padSwitchPending = true;
    g_padSwitchTick = now;
    UpdateUiStateCache(now, true);
}

/* ---- menu mouse clicks: confirm OK / right-click Back ---------------------
   The game's UI takes mouse buttons from the Windows message stream, not from
   the DirectInput mouse data we wrap, so the hub watches the physical buttons
   with GetAsyncKeyState (the API the keyboard takeover uses as well) and,
   while the mouse owns a menu:
   - on a prompt-only confirmation dialog (TopSceneIsPromptOnlyConfirm)
     left-click = Enter (OK) and right-click = Escape (Back);
   - in every other menu scene right-click = Escape (Back), mirroring the
     controller's B button.
   The keys are injected as real keyboard input (keybd_event) on a short-lived
   worker thread so the game thread never blocks. This lets the mouse finish
   the pause menu's EXIT TO MAIN MENU warning dialog (it used to answer only
   Enter/A and Escape/B). Clicks in gameplay, Photo Mode, the F10 panel or
   while the pad owns the menus are left alone. */

/* Prompt-only confirmation dialogs (the pause menu's warning dialogs for
   EXIT TO MAIN MENU / RESTART FROM LAST CHECKPOINT and the main-menu
   confirmations) are instances of the generic FEAH confirm scene: it has a
   "btnConfirm" UIButton wired to the scene's confirm handler, but the button
   is parked below the screen (Position.Y >= 1.0), so only the prompt bar shows
   (ENTER OK / ESCAPE BACK). With the mouse there is nothing to hover or
   click: the dialog only answers Enter (accept) and Escape (back). */
bool TopSceneIsPromptOnlyConfirm() {
    if (!g_mainBase) {
        return false;
    }
    bool confirm = false;
    __try {
        if (!InstanceValid(g_ui.uiSceneClient, g_ui.uiSceneClientClass)) {
            return false;
        }
        if (g_ui.activeScenesOff == 0 &&
            !FindProperty(g_ui.uiSceneClientClass, "ActiveScenes",
                          &g_ui.activeScenesOff, NULL)) {
            return false;
        }
        const unsigned char* client = (const unsigned char*)g_ui.uiSceneClient;
        void** scenes = *(void** const*)(client + g_ui.activeScenesOff);
        const unsigned sceneCount =
            *(const unsigned*)(client + g_ui.activeScenesOff + 4);
        if (!scenes || sceneCount == 0 || sceneCount > 64) {
            return false;
        }
        void* top = scenes[sceneCount - 1];
        if (!top) {
            return false;
        }
        void* sceneClass = *(void* const*)((const unsigned char*)top + 0x30);
        if (!sceneClass) {
            return false;
        }
        if (g_ui.childrenOff == 0) {
            int off = 0;
            if (!FindProperty(sceneClass, "Children", &off, NULL)) {
                return false;
            }
            g_ui.childrenOff = off;
        }
        void** children =
            *(void** const*)((const unsigned char*)top + g_ui.childrenOff);
        const unsigned childCount =
            *(const unsigned*)((const unsigned char*)top + g_ui.childrenOff + 4);
        if (!children || childCount == 0 || childCount > 256) {
            return false;
        }
        for (unsigned i = 0; i < childCount && !confirm; ++i) {
            void* child = children[i];
            if (!child) continue;
            char name[128];
            if (!ReadObjectName(child, name, sizeof(name)) ||
                strcmp(name, "btnConfirm") != 0) {
                continue;
            }
            void* widgetClass =
                *(void* const*)((const unsigned char*)child + 0x30);
            if (!widgetClass) continue;
            if (g_ui.positionOff == 0) {
                int off = 0;
                if (!FindProperty(widgetClass, "Position", &off, NULL)) {
                    continue;
                }
                g_ui.positionOff = off;
            }
            const float y =
                *(const float*)((const unsigned char*)child + g_ui.positionOff + 4);
            if (y >= 1.0f) {
                confirm = true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        confirm = false;
    }
    return confirm;
}

bool MenuClickTranslationActive(bool* confirmModal) {
    if (g_blockMask != 0) return false;
    /* The mouse owns the menus when the pad does not: ActiveKeyboard with a
       controller present, or ActiveUnknown when no pad is connected at all
       (the game is natively in keyboard/mouse mode then). */
    if (g_active == ActivePad || g_cursorParked || g_padSwitchPending) {
        return false;
    }
    if (!GameIsForeground()) return false;
    const LONG uiBits = InterlockedCompareExchange(&g_uiStateBits, 0, 0);
    if ((uiBits & EE_INPUT_UI_RENDER_CURSOR) == 0) return false;
    if (confirmModal) *confirmModal = TopSceneIsPromptOnlyConfirm();
    return true;
}

DWORD WINAPI MenuKeyInjectThread(LPVOID param) {
    const BYTE vk = (BYTE)((uintptr_t)param & 0xFF);
    const BYTE scan = (BYTE)(((uintptr_t)param >> 8) & 0xFF);
    keybd_event(vk, scan, 0, 0);
    Sleep(60);
    keybd_event(vk, scan, KEYEVENTF_KEYUP, 0);
    return 0;
}

void InjectMenuKey(BYTE vk, BYTE scan) {
    const uintptr_t param = ((uintptr_t)scan << 8) | (uintptr_t)vk;
    HANDLE thread = CreateThread(NULL, 0, &MenuKeyInjectThread, (LPVOID)param,
                                 0, NULL);
    if (thread) {
        CloseHandle(thread);
    }
}

DWORD g_lastMenuClickInjectTick = 0;

void FlushMenuClickKeys(bool leftAccept, bool rightBack) {
    if (!leftAccept && !rightBack) {
        return;
    }
    g_lastMenuClickInjectTick = GetTickCount();
    if (leftAccept) {
        Log(EE_LEVEL_INFO, "input: menu mouse left-click confirms the prompt "
            "dialog (Enter)");
        InjectMenuKey(VK_RETURN, 0x1C);
    }
    if (rightBack) {
        Log(EE_LEVEL_INFO, "input: menu mouse right-click acts as Back (Escape)");
        InjectMenuKey(VK_ESCAPE, 0x01);
    }
}

/* Called on every game-thread poll (XInput / DirectInput). The low bit of
   GetAsyncKeyState reports a press since the previous call, so even a click
   shorter than a frame is not missed; the high bit covers the case where
   another caller already consumed the low bit. A short cooldown after an
   injected key keeps the second half of a double-click from activating
   whatever the scene shows once the first press has done its job. */
bool g_prevLeftDown = false;
bool g_prevRightDown = false;

void PollMenuMouseClicks() {
    const SHORT left = GetAsyncKeyState(VK_LBUTTON);
    const SHORT right = GetAsyncKeyState(VK_RBUTTON);
    const bool leftDown = (left & 0x8000) != 0;
    const bool rightDown = (right & 0x8000) != 0;
    const bool leftEdge = ((left & 0x0001) != 0) || (leftDown && !g_prevLeftDown);
    const bool rightEdge = ((right & 0x0001) != 0) || (rightDown && !g_prevRightDown);
    g_prevLeftDown = leftDown;
    g_prevRightDown = rightDown;
    if (!leftEdge && !rightEdge) {
        return;
    }
    if (g_lastMenuClickInjectTick != 0 &&
        GetTickCount() - g_lastMenuClickInjectTick < 350) {
        return;
    }
    bool confirmModal = false;
    if (!MenuClickTranslationActive(&confirmModal)) {
        return;
    }
    FlushMenuClickKeys(leftEdge && confirmModal, rightEdge);
}

/* ---- chord routing (Phase 3 Wave 1) --------------------------------------
   Panel chord  : L3 + R3  (hidden from the game while both are held).
   Debug camera : LB + RB  (LB/RB hidden; a synthetic L3 -> L3+R3 press sequence
                  is fed to the game's own debug-camera chord so the built-in
                  camera enters/leaves exactly as before).
   Photo Mode   : Select/Back + R3 (hidden from the game; hudgui takes the toggle
                  request through EEInputTakePhotoChord). */
bool g_lbRbChordHeld = false;
bool g_backR3ChordHeld = false;
volatile LONG g_photoChordCount = 0;

/* ---- Photo Mode gamepad mapping (Unreal Engine Unlocker style) -----------
   While Photo Mode is active the hub reads the real pad and the risky
   buttons the game's debug camera would see (A pickup/drop, X move pawn to
   camera, Y fracture test, LB/RB move Trip/Pigsy to camera, B MoreSpeed,
   D-pad movement) are hidden from the game:
     D-pad up/down    FOV zoom in/out, hold repeats (X held = 1 degree fine
                      steps instead of 2 degree steps)
     D-pad left/right roll / tilt left/right in 5 degree steps, hold repeats
     X + D-pad left/right
                      focal-length presets (24/35/50/85 mm cycle)
     B                reset FOV to the live gameplay FOV
     X (hold)         fine FOV modifier
     Y (hold)         speed boost (fed to the game as synthetic B, the debug
                      camera's MoreSpeed binding)
     A                capture photo
     RB               cycle framing grid
     L3               reset roll to 0 degrees
     R3               cycle roll snap 0 / +90 / -90 degrees
     Start            show / hide the Photo Mode interface (hudgui reads the
                      EE_PHOTO_PAD_FLAG_INTERFACE flag and hides Start from
                      the engine while Photo Mode is on)
   hudgui polls the counters through EEInputTakePhotoPadFov/Preset/Roll/Flags.
   Right-stick pitch is normalised against the installed DefaultInput.ini:
   see PhotoPadPitchInvert() below. */
volatile LONG g_photoPadFovDelta = 0;
volatile LONG g_photoPadPreset = 0;
volatile LONG g_photoPadRollDelta = 0;
volatile LONG g_photoPadFlags = 0;
WORD g_photoPadPrevButtons = 0;
WORD g_photoPadDirHeld = 0;   /* 1 = up, 2 = down */
WORD g_photoPadRollDirHeld = 0;   /* 1 = left, 2 = right */
DWORD g_photoPadNextTick = 0;
DWORD g_photoPadRollNextTick = 0;
bool g_photoPadWasActive = false;
DWORD g_photoVerticalTick = 0;
/* Set on Photo Mode entry: a pad stick/trigger already deflected when the
   photo was taken is neutralised until it has returned to rest once, so
   gameplay/combat stick input (or a held trigger) cannot drive the debug
   camera the moment Photo Mode starts. */
volatile LONG g_photoPadLatch = 0;

/* ---- Photo Mode right-stick pitch normalisation ---------------------------
   The debug camera's input class reads its pitch axis from
   <game>\MonkeyGame\Config\DefaultInput.ini, section
   [NTGameFramework.NTCam_DebugInput], XboxTypeS_RightY. The stock line is
   `Axis aLookup Speed=0.8 DeadZone=0.2`, where stick up looks down; the early
   F-213 PC workaround edited that file to Speed=-0.8 (stick up = look up).
   A fresh install (and the Steam Deck) therefore had the stock inverted pitch
   while the owner's Windows PC had the manual edit, so Photo Mode's right
   stick only looked inverted on Deck. Read the installed default once and
   negate sThumbRY in Photo Mode only when the authored speed is positive:
   both kinds of install then get natural stick-up = look-up without touching
   any game file. */
int g_photoPadPitchInvert = -1;   /* -1 = unread, 1 = invert RY, 0 = pass */

char AsciiLowerChar(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

std::string GameConfigPath(const char* leaf) {
    char exePath[MAX_PATH] = { 0 };
    const DWORD length = GetModuleFileNameA(NULL, exePath, (DWORD)sizeof(exePath));
    if (length == 0 || length >= sizeof(exePath)) {
        return std::string();
    }
    const std::string full(exePath, length);
    const size_t slash = full.find_last_of("\\/");
    if (slash == std::string::npos) {
        return std::string();
    }
    return full.substr(0, slash) + "\\..\\..\\MonkeyGame\\Config\\" + leaf;
}

bool FindDebugPitchSpeed(const std::string& content, float* outSpeed) {
    size_t pos = 0;
    bool inSection = false;
    while (pos <= content.size()) {
        size_t end = content.find('\n', pos);
        if (end == std::string::npos) {
            end = content.size();
        }
        std::string line = content.substr(pos, end - pos);
        if (!line.empty() && line[line.size() - 1] == '\r') {
            line.erase(line.size() - 1);
        }
        const size_t first = line.find_first_not_of(" \t");
        if (first != std::string::npos) {
            if (line[first] == '[') {
                const size_t close = line.find(']', first);
                std::string header = line.substr(
                    first, close == std::string::npos ? std::string::npos
                                                      : close - first + 1);
                for (size_t i = 0; i < header.size(); ++i) {
                    header[i] = AsciiLowerChar(header[i]);
                }
                inSection = header == "[ntgameframework.ntcam_debuginput]";
            } else if (inSection) {
                std::string lower = line;
                for (size_t i = 0; i < lower.size(); ++i) {
                    lower[i] = AsciiLowerChar(lower[i]);
                }
                const size_t axis = lower.find("alookup");
                if (axis != std::string::npos &&
                    lower.find("xboxtypes_righty") != std::string::npos) {
                    const size_t speed = lower.find("speed", axis);
                    if (speed != std::string::npos) {
                        const size_t eq = lower.find('=', speed + 5);
                        if (eq != std::string::npos) {
                            const double value =
                                strtod(line.c_str() + eq + 1, NULL);
                            if (value != 0.0) {
                                *outSpeed = (float)value;
                                return true;
                            }
                        }
                    }
                }
            }
        }
        if (end >= content.size()) {
            break;
        }
        pos = end + 1;
    }
    return false;
}

int PhotoPadPitchInvert() {
    if (g_photoPadPitchInvert >= 0) {
        return g_photoPadPitchInvert;
    }
    g_photoPadPitchInvert = 1;   /* stock DefaultInput.ini: stick up looks down */
    const std::string path = GameConfigPath("DefaultInput.ini");
    if (path.empty()) {
        Log(EE_LEVEL_INFO, "photo: cannot locate DefaultInput.ini - assuming the "
            "stock inverted debug-camera pitch, so right stick Y is inverted in "
            "Photo Mode");
        return g_photoPadPitchInvert;
    }
    HANDLE file = CreateFileA(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        Log(EE_LEVEL_INFO, "photo: could not open %s (error %lu) - assuming the "
            "stock inverted debug-camera pitch, so right stick Y is inverted in "
            "Photo Mode", path.c_str(), (unsigned long)GetLastError());
        return g_photoPadPitchInvert;
    }
    const DWORD size = GetFileSize(file, NULL);
    std::string content;
    if (size != INVALID_FILE_SIZE && size > 0 && size <= 1024u * 1024u) {
        content.resize((size_t)size);
        DWORD got = 0;
        if (ReadFile(file, &content[0], size, &got, NULL)) {
            content.resize((size_t)got);
        } else {
            content.clear();
        }
    }
    CloseHandle(file);
    float speed = 0.0f;
    if (!content.empty() && FindDebugPitchSpeed(content, &speed)) {
        g_photoPadPitchInvert = speed < 0.0f ? 0 : 1;
        Log(EE_LEVEL_INFO, "photo: debug-camera pitch binding Speed=%+.2f in %s "
            "-> right stick Y %s in Photo Mode", speed, path.c_str(),
            g_photoPadPitchInvert
                ? "inverted (stock file: stick up reads as look down)"
                : "passed through (file already reads stick up as look up)");
    } else {
        Log(EE_LEVEL_INFO, "photo: debug-camera pitch binding not found in %s - "
            "assuming the stock inverted pitch, so right stick Y is inverted in "
            "Photo Mode", path.c_str());
    }
    return g_photoPadPitchInvert;
}

bool g_debugInjectRequested = false;
DWORD g_debugInjectStart = 0;
int g_debugInjectChords = 1;

void RequestDebugCameraToggle() {
    g_debugInjectRequested = true;
}

/* ---- Photo Mode game-thread bridge ---------------------------------------
   hudgui owns the Photo Mode state, overlay and PNG capture. It asks the hub
   to freeze the world (TimeDilation 0), set the debug camera FOV / movement
   speed and hide the debug camera's helper HUD once the injected debug-camera
   chord has finished. Everything is applied and restored on the game thread
   from this XInput poll (the engine keeps polling XInput while time-dilated,
   including in the debug camera). */
volatile LONG g_photoActive = 0;
float g_photoWantFov = 65.0f;
float g_photoWantSpeed = 1.0f;
volatile LONG g_photoWantRoll = 0;
float g_photoGameplayFov = 65.0f;
int g_photoHideDebugHud = 1;
volatile LONG g_photoStateBits = 0;

struct PhotoGameObjects {
    void* playerControllerClass;
    void* playerController;
    int worldInfoRefOff;
    int pcFovAngleOff;
    int pcPlayerCameraOff;
    int ntdDebugCamOff;
    void* worldInfoBaseClass;
    void* worldInfo;
    void* worldInfoClass;
    int tdOff;
    int pauserOff;
    int timeSecondsOff;
    void* debugCamClass;
    void* debugCam;
    int activeOff, activeMask;
    int fovOff, desiredFovOff, speedOff, showHudOff, showHudMask;
    int customTimeDilationOff;
    void* cam;
    void* camClass;
    int camLockedFovOff, camLockedFovMask, camLockedFovValueOff;
    int camCacheOff;
    void* hud;
    void* hudClass;
    int hiddenOff, hiddenMask;
    int drawDebugHudOff, drawDebugHudMask;
    int frustumOff;
    int origControllerOff;
    void* cameraControllerClass;
    void* cameraController;
    int staticDebugCameraOff;
};

int DebugCameraModeFromCache();

PhotoGameObjects g_photoGame = { 0 };
bool g_photoApplied = false;
bool g_photoFrozen = false;
/* Photo Mode owns the debug camera while active: the hub enters it on
   EEInputPhotoSetActive(1) and exits it again on EEInputPhotoSetActive(0)
   (deterministic, game-thread reconciliation; no separate toggle request).
   g_photoEnterTried prevents retry loops if EnableDebugCamera did nothing. */
bool g_photoOwnedDebugCam = false;
bool g_photoEnterTried = false;
bool g_photoEnterByChord = false;   /* direct EnableDebugCamera failed; chord pulse pending */
void* g_photoPausedWorldInfo = NULL;
void* g_photoOrigPauser = NULL;
float g_photoOrigFov = 0.0f;
float g_photoOrigDesiredFov = 0.0f;
float g_photoOrigCamLockedFov = 0.0f;
unsigned g_photoOrigCamLockedFovDword = 0;
bool g_photoOrigCamLockedFovValid = false;
int g_photoOrigPovRoll = 0;
bool g_photoOrigPovRollValid = false;
float g_photoOrigSpeed = 0.0f;
float g_photoOrigTimeDilation = 1.0f;
float g_photoOrigCtd = 1.0f;
unsigned g_photoOrigShowHudDword = 0;
bool g_photoOrigShowHudValid = false;
unsigned g_photoOrigHudHiddenDword = 0;
bool g_photoOrigHudHiddenValid = false;
unsigned g_photoOrigDrawDebugHudDword = 0;
bool g_photoOrigDrawDebugHudValid = false;
float g_photoAppliedFov = -1.0f;
float g_photoAppliedSpeed = -1.0f;

/* Photo Mode frame stepping. While paused (g_photoFrozen with Pauser set to
   the debug camera controller), a step request releases Pauser back to its
   original value and watches WorldInfo.TimeSeconds. The first XInput poll that
   sees TimeSeconds advance (exactly one world tick) re-applies the pause, so
   the simulation advances one frame per request. Requests are queued from the
   keyboard (hudgui calls EEInputPhotoRequestStep) and from gamepad LB (edge
   detected in the hub). */
volatile LONG g_photoStepRequests = 0;
volatile LONG g_photoStepCount = 0;
float g_photoStepDelta = 0.0f;
bool g_photoStepActive = false;
float g_photoStepStartTime = 0.0f;

void StartDebugCameraToggle(DWORD now) {
    const int mode = DebugCameraModeFromCache();
    if (mode == 1) {
        const char* reason = "unknown";
        if (TryDirectDebugCameraExit(&reason)) {
            g_debugInjectStart = 0;
            g_debugInjectChords = 0;
            Log(EE_LEVEL_INFO, "input: debug camera exit mode 1 -> off "
                "(disableDebugCam called directly; mode now %d)",
                DebugCameraModeFromCache());
            return;
        }
        Log(EE_LEVEL_WARN, "input: direct debug camera exit unavailable (%s) "
            "- falling back to two chord pulses", reason);
        g_debugInjectChords = 2;
    } else if (mode == 0) {
        const char* reason = "unknown";
        if (TryDirectDebugCameraEnter(&reason)) {
            g_debugInjectStart = 0;
            g_debugInjectChords = 0;
            Log(EE_LEVEL_INFO, "input: debug camera enter mode 0 -> 1 "
                "(EnableDebugCamera called directly)");
            return;
        }
        Log(EE_LEVEL_WARN, "input: direct debug camera enter unavailable (%s) "
            "- falling back to one chord pulse", reason);
        g_debugInjectChords = 1;
    } else {
        /* Unexpected external static debug camera: one chord pulse exits it. */
        g_debugInjectChords = 1;
    }
    g_debugInjectStart = now ? now : 1;
}

/* Freeze: the engine's own pause. WorldInfo.Pauser set to the debug camera
   controller pauses the whole game world (time, AI, animations, physics,
   shaders) while the pausing PlayerController keeps ticking at real time, so
   the free camera still moves and looks normally. TimeDilation=0 is kept only
   as a fallback: it freezes the world but also starves PlayerController
   movement (delta floor), so it is not used when Pauser exists. */
void RestorePhotoFreeze() {
    if (!g_photoFrozen) return;
    void* wi = g_photoPausedWorldInfo ? g_photoPausedWorldInfo
                                      : g_photoGame.worldInfo;
    __try {
        if (wi) {
            if (g_photoGame.pauserOff > 0) {
                *(void**)((unsigned char*)wi + g_photoGame.pauserOff) =
                    g_photoOrigPauser;
            } else if (g_photoGame.tdOff > 0) {
                *(float*)((unsigned char*)wi + g_photoGame.tdOff) =
                    g_photoOrigTimeDilation;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    g_photoFrozen = false;
    g_photoPausedWorldInfo = NULL;
    g_photoOrigPauser = NULL;
    g_photoStepActive = false;
    InterlockedExchange(&g_photoStepRequests, 0);
}

/* The debug camera attaches its DrawFrustumComponent while it is active and
   the scene proxy draws a magenta 4:3 wireframe frame from its own transform
   and frustum parameters (the component's transform is only copied to the
   proxy when the camera is enabled, so poking the component does nothing).
   Moving the proxy's LocalToWorld translation far away relocates the whole
   wireframe out of view for clean Photo Mode frames; the original translation
   is restored before the debug camera is toggled off. UE3 layout for this
   build: UPrimitiveComponent::SceneInfo at +0x54, FPrimitiveSceneInfo::Proxy
   at +0x04, proxy back-reference to its SceneInfo at +0x10, proxy
   LocalToWorld at +0x20 (translation in the last matrix row, +0x50) and the
   proxy frustum angle/aspect/start/end at +0xA8/+0xAC/+0xB0/+0xB4. */
void* g_photoFrustumProxy = NULL;
void* g_photoFrustumSceneInfo = NULL;
float g_photoOrigFrustumTranslation[3] = { 0.0f, 0.0f, 0.0f };
bool g_photoFrustumHidden = false;

void HidePhotoFrustum() {
    if (!g_photoGame.debugCam || g_photoGame.frustumOff <= 0) return;
    unsigned char* dbg = (unsigned char*)g_photoGame.debugCam;
    unsigned char* comp = *(unsigned char**)(dbg + g_photoGame.frustumOff);
    if (!comp) return;
    unsigned char* sceneInfo = *(unsigned char**)(comp + 84);
    if (!sceneInfo) return;
    unsigned char* proxy = *(unsigned char**)(sceneInfo + 4);
    if (!proxy) return;
    if (*(void**)(proxy + 0x10) != (void*)sceneInfo) return;
    const float angle = *(float*)(proxy + 0xA8);
    const float aspect = *(float*)(proxy + 0xAC);
    const float start = *(float*)(proxy + 0xB0);
    const float end = *(float*)(proxy + 0xB4);
    if (!(angle > 0.0f && angle <= 180.0f) ||
        !(aspect > 0.01f && aspect < 16.0f) ||
        !(start >= 0.0f && start < 1000000.0f) ||
        !(end > 0.0f && end < 1000000.0f)) {
        return;
    }
    float* matrix = (float*)(proxy + 0x20);
    if (!g_photoFrustumHidden || g_photoFrustumProxy != proxy) {
        g_photoFrustumProxy = proxy;
        g_photoFrustumSceneInfo = sceneInfo;
        g_photoOrigFrustumTranslation[0] = matrix[12];
        g_photoOrigFrustumTranslation[1] = matrix[13];
        g_photoOrigFrustumTranslation[2] = matrix[14];
        g_photoFrustumHidden = true;
    }
    matrix[12] = 1000000.0f;
    matrix[13] = 1000000.0f;
    matrix[14] = 1000000.0f;
}

void RestorePhotoFrustum() {
    if (!g_photoFrustumHidden) return;
    __try {
        if (g_photoFrustumProxy && g_photoFrustumSceneInfo &&
            *(void**)((unsigned char*)g_photoFrustumSceneInfo + 4) ==
                g_photoFrustumProxy &&
            *(void**)((unsigned char*)g_photoFrustumProxy + 0x10) ==
                g_photoFrustumSceneInfo) {
            float* matrix = (float*)((unsigned char*)g_photoFrustumProxy + 0x20);
            matrix[12] = g_photoOrigFrustumTranslation[0];
            matrix[13] = g_photoOrigFrustumTranslation[1];
            matrix[14] = g_photoOrigFrustumTranslation[2];
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    g_photoFrustumHidden = false;
    g_photoFrustumProxy = NULL;
    g_photoFrustumSceneInfo = NULL;
}

void* FindInstanceOfExact(void* classObject) {
    if (!classObject) return NULL;
    ObjectArrayView view = { 0, 0 };
    if (!ReadObjectArray(&view)) return NULL;
    for (unsigned i = 0; i < view.count; ++i) {
        void* obj = view.data[i];
        if (!obj) continue;
        if (*(void* const*)((const unsigned char*)obj + 0x30) != classObject) continue;
        char name[128];
        if (!ReadObjectName(obj, name, sizeof(name))) continue;
        if (strncmp(name, "Default__", 9) == 0) continue;
        if (strcmp(name, "Class") == 0) continue;
        return obj;
    }
    return NULL;
}

bool ObjectClassIs(void* obj, void* classObject) {
    if (!obj || !classObject) return false;
    return *(void* const*)((const unsigned char*)obj + 0x30) == classObject;
}

void ReadObjectPointer(unsigned char* obj, int offset, void** out) {
    *out = offset > 0 ? *(void**)(obj + offset) : NULL;
}

/* ---- direct debug-camera exit (strip static debug camera mode 2) ---------
   Enslaved's L3+R3 chord handler (MKExecFunctions.CheckDebugCamChord) calls
   NTExecFunctions.TogglePMDebugCam, whose UnrealScript cycles
   off -> free debug camera (mode 1) -> static debug camera (mode 2) -> off:
   while MKCam_DebugCamController is active it calls disableDebugCam() and
   then NTCam_CameraController.startStaticDebugCamera(). To keep our LB+RB and
   Photo Mode toggles two-state, leaving mode 1 calls the controller's own
   script function NTCam_DebugCamController.disableDebugCam() directly via
   UObject::ProcessEvent instead of feeding two chord pulses. UObject vtable
   slot 64 (+0x100) is ProcessEvent on this engine family (thiscall:
   Function, Parms, Result); script functions have no native index. The
   double-pulse chord injection remains the fallback if the function or
   vtable cannot be resolved or the call faults. */
typedef void (__fastcall *ProcessEventFn)(void* self, void* edx, void* function,
                                          void* parms, void* result);

bool TryDirectDebugCameraEnter(const char** reason) {
    if (reason) *reason = "unknown";
    __try {
        void* pc = g_photoGame.playerController;
        if (!pc) {
            if (reason) *reason = "player controller not found";
            return false;
        }
        void* cls = *(void* const*)((const unsigned char*)pc + 0x30);
        if (!cls) {
            if (reason) *reason = "player controller class missing";
            return false;
        }
        void* function = FindFunctionOnClass(cls, "EnableDebugCamera");
        if (!function) {
            if (reason) *reason = "EnableDebugCamera UFunction not found";
            return false;
        }
        void* const* vtable = *(void* const* const*)pc;
        if (!vtable || !vtable[64]) {
            if (reason) *reason = "ProcessEvent vtable slot unavailable";
            return false;
        }
        unsigned char params[64];
        memset(params, 0, sizeof(params));
        ((ProcessEventFn)vtable[64])(pc, NULL, function, params, NULL);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (reason) *reason = "exception calling EnableDebugCamera";
        return false;
    }
}

bool TryDirectDebugCameraExit(const char** reason) {
    if (reason) *reason = "unknown";
    __try {
        void* debugCam = g_photoGame.debugCam;
        if (!debugCam && g_photoGame.debugCamClass) {
            debugCam = FindInstanceOfExact(g_photoGame.debugCamClass);
            g_photoGame.debugCam = debugCam;
        }
        if (!debugCam) {
            if (reason) *reason = "debug controller not found";
            return false;
        }
        void* cls = *(void* const*)((const unsigned char*)debugCam + 0x30);
        if (!cls) {
            if (reason) *reason = "debug controller class missing";
            return false;
        }
        if (g_photoGame.origControllerOff <= 0) {
            FindProperty(cls, "m_OriginalController",
                         &g_photoGame.origControllerOff, NULL);
        }
        if (g_photoGame.origControllerOff > 0 &&
            *(void**)((const unsigned char*)debugCam +
                      g_photoGame.origControllerOff) == NULL) {
            /* Not in mode 1 (the static camera is the controller's job). */
            return true;
        }
        void* function = FindFunctionOnClass(cls, "disableDebugCam");
        if (!function) {
            if (reason) *reason = "disableDebugCam UFunction not found";
            return false;
        }
        void* const* vtable = *(void* const* const*)debugCam;
        if (!vtable || !vtable[64]) {
            if (reason) *reason = "ProcessEvent vtable slot unavailable";
            return false;
        }
        unsigned char params[64];
        memset(params, 0, sizeof(params));
        ((ProcessEventFn)vtable[64])(debugCam, NULL, function, params, NULL);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (reason) *reason = "exception calling disableDebugCam";
        return false;
    }
}

void SetPhotoDebugCam(void* resolved) {
    if (resolved == g_photoGame.debugCam) return;
    g_photoGame.debugCam = resolved;
    g_photoGame.cam = NULL;
    g_photoGame.camClass = NULL;
    g_photoGame.camLockedFovOff = 0;
    g_photoGame.camLockedFovMask = 0;
    g_photoGame.camLockedFovValueOff = 0;
    g_photoGame.camCacheOff = 0;
    g_photoGame.hud = NULL;
    g_photoGame.hudClass = NULL;
    g_photoGame.hiddenOff = 0;
    g_photoGame.hiddenMask = 0;
    g_photoGame.drawDebugHudOff = 0;
    g_photoGame.drawDebugHudMask = 0;
}

/* The original player controller's m_NTDebugCamController reference is the
   exact controller EnableDebugCamera spawns/uses. Resolve the cached debug
   camera pointer from it (null clears it when no debug camera has been
   spawned yet or after the original controller changed). */
void RefreshPhotoDebugCamCache() {
    if (!g_photoGame.debugCamClass || !g_photoGame.playerController ||
        g_photoGame.ntdDebugCamOff <= 0) {
        return;
    }
    /* The cached controller can be freed by a level travel (checkpoint
       restart / return to main menu) before the next poll resolves the new
       one. ReconcilePhotoDebugCamera calls this on every XInput/DirectInput
       poll, outside ApplyPhotoState's guard, so never dereference the cached
       pointer unguarded: a stale controller must clear itself, not fault
       inside the input hook (F-370). */
    void* resolved = NULL;
    __try {
        if (!g_photoGame.playerControllerClass ||
            !InstanceValid(g_photoGame.playerController,
                           g_photoGame.playerControllerClass)) {
            g_photoGame.playerController = NULL;
            SetPhotoDebugCam(NULL);
            return;
        }
        resolved = *(void**)((unsigned char*)g_photoGame.playerController +
                             g_photoGame.ntdDebugCamOff);
        if (!ObjectClassIs(resolved, g_photoGame.debugCamClass)) {
            resolved = NULL;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_photoGame.playerController = NULL;
        resolved = NULL;
    }
    SetPhotoDebugCam(resolved);
}

void ApplyPhotoState(DWORD now) {
    (void)now;
    const bool active = g_photoActive != 0;
    LONG stateBits = 0;
    __try {
        /* The active world's WorldInfo is the subclass instance (NTWorldInfo)
           referenced by the player controller's WorldInfo property. The base
           WorldInfo class also has a template object in GObjects whose
           TimeDilation does nothing, so never look it up by class name. */
        if (!g_photoGame.playerControllerClass) {
            g_photoGame.playerControllerClass =
                FindClassObject("MKPlayerController_Monkey");
            if (!g_photoGame.playerControllerClass) {
                g_photoGame.playerControllerClass =
                    FindClassObject("MKPlayerController");
            }
            if (!g_photoGame.playerControllerClass) {
                g_photoGame.playerControllerClass =
                    FindClassObject("PlayerController");
            }
            if (g_photoGame.playerControllerClass) {
                FindProperty(g_photoGame.playerControllerClass, "WorldInfo",
                             &g_photoGame.worldInfoRefOff, NULL);
                FindProperty(g_photoGame.playerControllerClass, "FOVAngle",
                             &g_photoGame.pcFovAngleOff, NULL);
                FindProperty(g_photoGame.playerControllerClass, "PlayerCamera",
                             &g_photoGame.pcPlayerCameraOff, NULL);
                FindProperty(g_photoGame.playerControllerClass,
                             "m_NTDebugCamController",
                             &g_photoGame.ntdDebugCamOff, NULL);
            }
        }
        if (!g_photoGame.worldInfoBaseClass) {
            g_photoGame.worldInfoBaseClass = FindClassObject("WorldInfo");
        }
        if (g_photoGame.playerControllerClass && g_photoGame.worldInfoRefOff > 0) {
            bool changed = false;
            void* actor = LiveLocalPlayerActor();
            if (actor && actor != g_photoGame.playerController &&
                InstanceValid(actor, g_photoGame.playerControllerClass)) {
                g_photoGame.playerController = actor;
                changed = true;
            } else if (!InstanceValid(g_photoGame.playerController,
                                      g_photoGame.playerControllerClass)) {
                g_photoGame.playerController =
                    FindInstanceOf(g_photoGame.playerControllerClass);
                changed = true;
            }
            if (changed) {
                g_photoGame.worldInfo = NULL;
                g_photoGame.worldInfoClass = NULL;
                g_photoGame.tdOff = 0;
                g_photoGame.pauserOff = 0;
                g_photoGame.timeSecondsOff = 0;
            }
        }
        if (g_photoGame.playerController && g_photoGame.worldInfoRefOff > 0) {
            void* wi = *(void**)((unsigned char*)g_photoGame.playerController +
                                 g_photoGame.worldInfoRefOff);
            if (wi && wi != g_photoGame.worldInfo) {
                void* wiClass = *(void* const*)((const unsigned char*)wi + 0x30);
                if (wiClass && g_photoGame.worldInfoBaseClass &&
                    ClassChainContains(wiClass, g_photoGame.worldInfoBaseClass)) {
                    g_photoGame.worldInfo = wi;
                    g_photoGame.worldInfoClass = wiClass;
                    g_photoGame.tdOff = 0;
                    g_photoGame.pauserOff = 0;
                    g_photoGame.timeSecondsOff = 0;
                    FindProperty(wiClass, "TimeDilation", &g_photoGame.tdOff, NULL);
                    FindProperty(wiClass, "Pauser", &g_photoGame.pauserOff, NULL);
                    FindProperty(wiClass, "TimeSeconds",
                                 &g_photoGame.timeSecondsOff, NULL);
                }
            }
        }
        if (!g_photoGame.debugCamClass) {
            g_photoGame.debugCamClass = FindClassObject("MKCam_DebugCamController");
            if (g_photoGame.debugCamClass) {
                FindProperty(g_photoGame.debugCamClass, "m_bIsActive",
                             &g_photoGame.activeOff, &g_photoGame.activeMask);
                FindProperty(g_photoGame.debugCamClass, "FOVAngle",
                             &g_photoGame.fovOff, NULL);
                FindProperty(g_photoGame.debugCamClass, "DesiredFOV",
                             &g_photoGame.desiredFovOff, NULL);
                FindProperty(g_photoGame.debugCamClass, "SpectatorCameraSpeed",
                             &g_photoGame.speedOff, NULL);
                FindProperty(g_photoGame.debugCamClass, "bShowHUD",
                             &g_photoGame.showHudOff, &g_photoGame.showHudMask);
                FindProperty(g_photoGame.debugCamClass, "m_OriginalController",
                             &g_photoGame.origControllerOff, NULL);
                FindProperty(g_photoGame.debugCamClass, "m_DrawFrustum",
                             &g_photoGame.frustumOff, NULL);
                FindProperty(g_photoGame.debugCamClass, "CustomTimeDilation",
                             &g_photoGame.customTimeDilationOff, NULL);
            }
        }
        if (!g_photoGame.cameraControllerClass) {
            g_photoGame.cameraControllerClass =
                FindClassObject("MKCam_CameraController");
            if (g_photoGame.cameraControllerClass) {
                FindProperty(g_photoGame.cameraControllerClass,
                             "m_staticDebugCamera",
                             &g_photoGame.staticDebugCameraOff, NULL);
            }
        }
        if (g_photoGame.cameraControllerClass) {
            /* The original player controller's PlayerCamera is the
               authoritative MKCam_CameraController (its m_staticDebugCamera
               field decides mode 2). Fall back to the instance scan only if
               the property is unavailable or points at another class. */
            void* pcCam = NULL;
            if (g_photoGame.playerController &&
                g_photoGame.pcPlayerCameraOff > 0) {
                pcCam = *(void**)((unsigned char*)g_photoGame.playerController +
                                  g_photoGame.pcPlayerCameraOff);
            }
            if (pcCam && ObjectClassIs(pcCam, g_photoGame.cameraControllerClass)) {
                g_photoGame.cameraController = pcCam;
            } else if (!ObjectClassIs(g_photoGame.cameraController,
                                      g_photoGame.cameraControllerClass)) {
                g_photoGame.cameraController =
                    FindInstanceOfExact(g_photoGame.cameraControllerClass);
            }
        }
        if (g_photoGame.debugCamClass) {
            if (g_photoGame.playerController &&
                g_photoGame.ntdDebugCamOff > 0) {
                RefreshPhotoDebugCamCache();
            } else if (!ObjectClassIs(g_photoGame.debugCam,
                                      g_photoGame.debugCamClass)) {
                SetPhotoDebugCam(
                    FindInstanceOfExact(g_photoGame.debugCamClass));
            }
        }
        bool debugActive = false;
        if (g_photoGame.debugCam) {
            unsigned char* dbg = (unsigned char*)g_photoGame.debugCam;
            /* m_bIsActive is not cleared by disableDebugCam(), so the
               authoritative "free camera is driving the player" test is
               m_OriginalController != NULL (mode 1) without the static
               debug camera (mode 2). Stale m_bIsActive after a direct exit
               must not make Photo Mode think the free camera is active. */
            debugActive = DebugCameraModeFromCache() == 1 &&
                          ReadBoolProperty(dbg, g_photoGame.activeOff,
                                           g_photoGame.activeMask);
            if (!g_photoGame.camClass) {
                int camOff = 0;
                FindProperty(g_photoGame.debugCamClass, "PlayerCamera", &camOff, NULL);
                void* cam = NULL;
                ReadObjectPointer(dbg, camOff, &cam);
                g_photoGame.cam = cam;
                if (cam) {
                    g_photoGame.camClass =
                        *(void* const*)((const unsigned char*)cam + 0x30);
                    /* NTCam_DebugCamera's rendered FOV comes from its
                       bLockedFOV / LockedFOV pair; DefaultFOV and the debug
                       controller's FOVAngle are not read by the camera. */
                    FindProperty(g_photoGame.camClass, "bLockedFOV",
                                 &g_photoGame.camLockedFovOff,
                                 &g_photoGame.camLockedFovMask);
                    FindProperty(g_photoGame.camClass, "LockedFOV",
                                 &g_photoGame.camLockedFovValueOff, NULL);
                    /* CameraCache entry layout (verified live): TimeStamp
                       +0, POV.Location +4 (X/Y/Z), POV.Rotation +0x10
                       (Pitch/Yaw/Roll int32s), POV.FOV +0x1C. The rendered
                       view reads POV.Rotation directly; mouse/stick look
                       only updates Pitch/Yaw, so writing Roll there tilts
                       the frame without touching the camera's own look. */
                    FindProperty(g_photoGame.camClass, "CameraCache",
                                 &g_photoGame.camCacheOff, NULL);
                }
            }
            if (!g_photoGame.hudClass) {
                int hudOff = 0;
                FindProperty(g_photoGame.debugCamClass, "myHUD", &hudOff, NULL);
                void* hud = NULL;
                ReadObjectPointer(dbg, hudOff, &hud);
                g_photoGame.hud = hud;
                if (hud) {
                    g_photoGame.hudClass =
                        *(void* const*)((const unsigned char*)hud + 0x30);
                    FindProperty(g_photoGame.hudClass, "bHidden",
                                 &g_photoGame.hiddenOff, &g_photoGame.hiddenMask);
                    FindProperty(g_photoGame.hudClass, "bDrawDebugHUD",
                                 &g_photoGame.drawDebugHudOff,
                                 &g_photoGame.drawDebugHudMask);
                }
            }
        }
        if (debugActive) stateBits |= EE_INPUT_PHOTO_STATE_DEBUG_ACTIVE;

        if (g_photoGame.playerController && g_photoGame.pcFovAngleOff > 0) {
            /* The player controller's FOVAngle is the live gameplay FOV the
               game is using (already widened by the Hor+ mapping). */
            const float liveFov = *(float*)((unsigned char*)g_photoGame.playerController +
                                           g_photoGame.pcFovAngleOff);
            if (liveFov > 20.0f && liveFov < 150.0f) {
                g_photoGameplayFov = liveFov;
            }
        }

        if (active) {
            if (debugActive && !g_photoApplied && g_debugInjectStart == 0) {
                unsigned char* dbg = (unsigned char*)g_photoGame.debugCam;
                g_photoOrigFov = g_photoGame.fovOff > 0 ?
                    *(float*)(dbg + g_photoGame.fovOff) : 0.0f;
                g_photoOrigDesiredFov = g_photoGame.desiredFovOff > 0 ?
                    *(float*)(dbg + g_photoGame.desiredFovOff) : 0.0f;
                g_photoOrigCamLockedFovValid = false;
                if (g_photoGame.cam && g_photoGame.camLockedFovOff > 0 &&
                    g_photoGame.camLockedFovMask != 0 &&
                    g_photoGame.camLockedFovValueOff > 0) {
                    unsigned char* cam = (unsigned char*)g_photoGame.cam;
                    g_photoOrigCamLockedFovDword =
                        *(unsigned*)(cam + g_photoGame.camLockedFovOff);
                    g_photoOrigCamLockedFov =
                        *(float*)(cam + g_photoGame.camLockedFovValueOff);
                    g_photoOrigCamLockedFovValid = true;
                }
                g_photoOrigPovRollValid = false;
                if (g_photoGame.cam && g_photoGame.camCacheOff > 0) {
                    g_photoOrigPovRoll = *(int*)((unsigned char*)g_photoGame.cam +
                                                 g_photoGame.camCacheOff + 24);
                    g_photoOrigPovRollValid = true;
                }
                g_photoOrigCtd = 1.0f;
                if (g_photoGame.customTimeDilationOff > 0) {
                    g_photoOrigCtd =
                        *(float*)(dbg + g_photoGame.customTimeDilationOff);
                }
                g_photoOrigSpeed = g_photoGame.speedOff > 0 ?
                    *(float*)(dbg + g_photoGame.speedOff) : 0.0f;
                g_photoOrigShowHudValid = false;
                if (g_photoGame.showHudOff > 0 && g_photoGame.showHudMask != 0) {
                    g_photoOrigShowHudDword =
                        *(unsigned*)(dbg + g_photoGame.showHudOff);
                    g_photoOrigShowHudValid = true;
                }
                g_photoOrigHudHiddenValid = false;
                if (g_photoGame.hud && g_photoGame.hiddenOff > 0 &&
                    g_photoGame.hiddenMask != 0) {
                    unsigned char* hud = (unsigned char*)g_photoGame.hud;
                    g_photoOrigHudHiddenDword =
                        *(unsigned*)(hud + g_photoGame.hiddenOff);
                    g_photoOrigHudHiddenValid = true;
                }
                g_photoOrigDrawDebugHudValid = false;
                if (g_photoGame.hud && g_photoGame.drawDebugHudOff > 0 &&
                    g_photoGame.drawDebugHudMask != 0) {
                    unsigned char* hud = (unsigned char*)g_photoGame.hud;
                    g_photoOrigDrawDebugHudDword =
                        *(unsigned*)(hud + g_photoGame.drawDebugHudOff);
                    g_photoOrigDrawDebugHudValid = true;
                }
                g_photoOrigTimeDilation = 1.0f;
                if (g_photoGame.worldInfo && g_photoGame.tdOff > 0) {
                    g_photoOrigTimeDilation =
                        *(float*)((unsigned char*)g_photoGame.worldInfo + g_photoGame.tdOff);
                }
                g_photoOrigPauser = NULL;
                if (g_photoGame.worldInfo && g_photoGame.pauserOff > 0) {
                    g_photoOrigPauser =
                        *(void**)((unsigned char*)g_photoGame.worldInfo +
                                  g_photoGame.pauserOff);
                }
                g_photoPausedWorldInfo = NULL;
                g_photoFrozen = false;
                g_photoAppliedFov = -1.0f;
                g_photoAppliedSpeed = -1.0f;
                g_photoApplied = true;
                InterlockedExchange(&g_photoStepRequests, 0);
                InterlockedExchange(&g_photoStepCount, 0);
                g_photoStepDelta = 0.0f;
                g_photoStepActive = false;
            }
            if (g_photoApplied) {
                unsigned char* dbg = (unsigned char*)g_photoGame.debugCam;
                /* The debug camera's PlayerCamera can still be NULL on the
                   first poll after EnableDebugCamera: the engine assigns it
                   on its next tick, a few milliseconds later. The one-shot
                   entry capture above then marks the camera's bLockedFOV /
                   roll originals invalid, and FOV + roll would never apply
                   for that Photo Mode session (F-390: the FOV readout moved
                   but the view did not zoom). Capture those originals as
                   soon as the camera resolves, before the first write below. */
                if (active && debugActive && g_debugInjectStart == 0) {
                    if (!g_photoOrigCamLockedFovValid && g_photoGame.cam &&
                        g_photoGame.camLockedFovOff > 0 &&
                        g_photoGame.camLockedFovMask != 0 &&
                        g_photoGame.camLockedFovValueOff > 0) {
                        unsigned char* cam = (unsigned char*)g_photoGame.cam;
                        g_photoOrigCamLockedFovDword =
                            *(unsigned*)(cam + g_photoGame.camLockedFovOff);
                        g_photoOrigCamLockedFov =
                            *(float*)(cam + g_photoGame.camLockedFovValueOff);
                        g_photoOrigCamLockedFovValid = true;
                        Log(EE_LEVEL_INFO, "photo: debug camera resolved after "
                            "entry - LockedFOV original %.1f captured (FOV and "
                            "roll now apply)", g_photoOrigCamLockedFov);
                    }
                    if (!g_photoOrigPovRollValid && g_photoGame.cam &&
                        g_photoGame.camCacheOff > 0) {
                        g_photoOrigPovRoll = *(int*)((unsigned char*)g_photoGame.cam +
                                                     g_photoGame.camCacheOff + 24);
                        g_photoOrigPovRollValid = true;
                    }
                }
                if (g_photoGame.fovOff > 0 && g_photoAppliedFov != g_photoWantFov) {
                    *(float*)(dbg + g_photoGame.fovOff) = g_photoWantFov;
                    if (g_photoGame.desiredFovOff > 0) {
                        *(float*)(dbg + g_photoGame.desiredFovOff) = g_photoWantFov;
                    }
                    g_photoAppliedFov = g_photoWantFov;
                }
                if (g_photoOrigCamLockedFovValid && g_photoGame.cam) {
                    unsigned char* cam = (unsigned char*)g_photoGame.cam;
                    *(float*)(cam + g_photoGame.camLockedFovValueOff) =
                        g_photoWantFov;
                    unsigned* locked =
                        (unsigned*)(cam + g_photoGame.camLockedFovOff);
                    *locked |= (unsigned)g_photoGame.camLockedFovMask;
                }
                if (g_photoGame.speedOff > 0 && g_photoAppliedSpeed != g_photoWantSpeed) {
                    *(float*)(dbg + g_photoGame.speedOff) =
                        g_photoOrigSpeed * g_photoWantSpeed;
                    g_photoAppliedSpeed = g_photoWantSpeed;
                }
                if (debugActive && g_photoGame.cam && g_photoGame.camCacheOff > 0) {
                    /* Roll / tilt: CameraCache POV.Rotation.Roll sits 24
                       bytes after the CameraCache start (4 TimeStamp + 12
                       Location + 8 Pitch/Yaw). Mouse/stick look rewrites
                       only Pitch/Yaw, so the roll sticks while looking,
                       moving and frame-stepping; re-write it every poll in
                       case anything resets it. */
                    LONG rollDeg = InterlockedCompareExchange(&g_photoWantRoll, 0, 0);
                    if (rollDeg < -90) rollDeg = -90;
                    if (rollDeg > 90) rollDeg = 90;
                    const int rollUnits = (int)((rollDeg * 65536 +
                                                 (rollDeg >= 0 ? 180 : -180)) / 360);
                    int* roll = (int*)((unsigned char*)g_photoGame.cam +
                                       g_photoGame.camCacheOff + 24);
                    if (*roll != rollUnits) {
                        *roll = rollUnits;
                    }
                }
                if (g_photoHideDebugHud) {
                    if (g_photoGame.showHudOff > 0 && g_photoGame.showHudMask != 0) {
                        unsigned* field = (unsigned*)(dbg + g_photoGame.showHudOff);
                        *field &= ~(unsigned)g_photoGame.showHudMask;
                    }
                    if (g_photoGame.hud && g_photoGame.hiddenOff > 0 &&
                        g_photoGame.hiddenMask != 0) {
                        unsigned char* hud = (unsigned char*)g_photoGame.hud;
                        unsigned* field = (unsigned*)(hud + g_photoGame.hiddenOff);
                        *field |= (unsigned)g_photoGame.hiddenMask;
                    }
                    if (g_photoGame.hud && g_photoGame.drawDebugHudOff > 0 &&
                        g_photoGame.drawDebugHudMask != 0) {
                        unsigned char* hud = (unsigned char*)g_photoGame.hud;
                        unsigned* field = (unsigned*)(hud + g_photoGame.drawDebugHudOff);
                        *field &= ~(unsigned)g_photoGame.drawDebugHudMask;
                    }
                }
                HidePhotoFrustum();
                if (g_photoGame.worldInfo) {
                    unsigned char* wi = (unsigned char*)g_photoGame.worldInfo;
                    if (g_photoGame.pauserOff > 0 && g_photoGame.debugCam) {
                        /* Pause the world with the debug camera controller as
                           the pauser: the world stops completely while the
                           free camera keeps full-speed movement and look.
                           Frame stepping releases Pauser until the next poll
                           sees TimeSeconds advance by one tick, then pauses
                           again. */
                        void** pauser = (void**)(wi + g_photoGame.pauserOff);
                        float worldTime = 0.0f;
                        if (g_photoGame.timeSecondsOff > 0) {
                            worldTime = *(float*)(wi + g_photoGame.timeSecondsOff);
                        }
                        if (g_photoStepActive) {
                            if (g_photoGame.timeSecondsOff > 0 &&
                                worldTime != g_photoStepStartTime) {
                                *pauser = g_photoGame.debugCam;
                                const float delta =
                                    worldTime - g_photoStepStartTime;
                                g_photoStepActive = false;
                                g_photoStepDelta =
                                    (delta > 0.0f && delta < 1.0f) ? delta : 0.0f;
                                InterlockedIncrement(&g_photoStepCount);
                            } else {
                                /* Keep the world released until its tick. */
                                *pauser = g_photoOrigPauser;
                            }
                        } else {
                            *pauser = g_photoGame.debugCam;
                            if (g_photoGame.timeSecondsOff > 0 &&
                                g_photoOrigPauser == NULL &&
                                g_debugInjectStart == 0 &&
                                InterlockedCompareExchange(
                                    &g_photoStepRequests, 0, 0) > 0) {
                                InterlockedDecrement(&g_photoStepRequests);
                                g_photoStepStartTime = worldTime;
                                g_photoStepDelta = 0.0f;
                                g_photoStepActive = true;
                                *pauser = g_photoOrigPauser;
                            }
                        }
                        g_photoPausedWorldInfo = g_photoGame.worldInfo;
                        g_photoFrozen = true;
                    } else if (g_photoGame.tdOff > 0) {
                        *(float*)(wi + g_photoGame.tdOff) = 0.0f;
                        g_photoPausedWorldInfo = g_photoGame.worldInfo;
                        g_photoFrozen = true;
                    }
                    if (g_photoFrozen) {
                        stateBits |= EE_INPUT_PHOTO_STATE_FROZEN;
                    }
                }
            }
            if (!debugActive && g_photoFrozen) {
                /* Debug camera was left by some other path: never stay frozen. */
                RestorePhotoFreeze();
                RestorePhotoFrustum();
            }
        } else {
            RestorePhotoFreeze();
            RestorePhotoFrustum();
            if (g_photoApplied && g_photoGame.debugCam) {
                unsigned char* dbg = (unsigned char*)g_photoGame.debugCam;
                if (g_photoGame.fovOff > 0) {
                    *(float*)(dbg + g_photoGame.fovOff) = g_photoOrigFov;
                }
                if (g_photoGame.desiredFovOff > 0) {
                    *(float*)(dbg + g_photoGame.desiredFovOff) = g_photoOrigDesiredFov;
                }
                if (g_photoOrigCamLockedFovValid && g_photoGame.cam) {
                    unsigned char* cam = (unsigned char*)g_photoGame.cam;
                    *(float*)(cam + g_photoGame.camLockedFovValueOff) =
                        g_photoOrigCamLockedFov;
                    *(unsigned*)(cam + g_photoGame.camLockedFovOff) =
                        g_photoOrigCamLockedFovDword;
                }
                if (g_photoOrigPovRollValid && g_photoGame.cam &&
                    g_photoGame.camCacheOff > 0) {
                    *(int*)((unsigned char*)g_photoGame.cam +
                            g_photoGame.camCacheOff + 24) = g_photoOrigPovRoll;
                }
                g_photoOrigPovRollValid = false;
                if (g_photoGame.customTimeDilationOff > 0) {
                    *(float*)(dbg + g_photoGame.customTimeDilationOff) =
                        g_photoOrigCtd;
                }
                if (g_photoGame.speedOff > 0) {
                    *(float*)(dbg + g_photoGame.speedOff) = g_photoOrigSpeed;
                }
                if (g_photoOrigShowHudValid) {
                    *(unsigned*)(dbg + g_photoGame.showHudOff) = g_photoOrigShowHudDword;
                }
                if (g_photoOrigHudHiddenValid && g_photoGame.hud) {
                    unsigned char* hud = (unsigned char*)g_photoGame.hud;
                    *(unsigned*)(hud + g_photoGame.hiddenOff) = g_photoOrigHudHiddenDword;
                }
                if (g_photoOrigDrawDebugHudValid && g_photoGame.hud) {
                    unsigned char* hud = (unsigned char*)g_photoGame.hud;
                    *(unsigned*)(hud + g_photoGame.drawDebugHudOff) =
                        g_photoOrigDrawDebugHudDword;
                }
            }
            g_photoApplied = false;
            g_photoAppliedFov = -1.0f;
            g_photoAppliedSpeed = -1.0f;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_photoGame.worldInfo = NULL;
        /* Drop the cached controller / camera as well: after a level travel
           the old objects are freed, and keeping a stale pointer here used to
           fault later in RefreshPhotoDebugCamCache (unguarded) on the next
           XInput/ DirectInput poll. The next poll re-resolves the live one. */
        g_photoGame.playerController = NULL;
        g_photoGame.cameraController = NULL;
        g_photoGame.debugCam = NULL;
        g_photoGame.cam = NULL;
        g_photoGame.camClass = NULL;
        g_photoGame.hud = NULL;
        g_photoGame.hudClass = NULL;
        if (g_photoFrozen && g_photoGame.worldInfo && g_photoGame.tdOff > 0) {
            /* leave world unfrozen if anything went wrong */
            g_photoFrozen = false;
        }
    }
    InterlockedExchange(&g_photoStateBits, stateBits);
}

int DebugCameraModeFromCache() {
    int mode = 0;
    __try {
        if (g_photoGame.cameraController &&
            g_photoGame.staticDebugCameraOff > 0 &&
            *(void**)((unsigned char*)g_photoGame.cameraController +
                      g_photoGame.staticDebugCameraOff) != NULL) {
            mode = 2;
        } else if (g_photoGame.debugCam && g_photoGame.origControllerOff > 0 &&
                   *(void**)((unsigned char*)g_photoGame.debugCam +
                             g_photoGame.origControllerOff) != NULL) {
            mode = 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        mode = 0;
    }
    return mode;
}

/* Reconcile Photo Mode's ownership of the debug camera with the desired
   Photo Mode state (g_photoActive, set atomically by hudgui through
   EEInputPhotoSetActive). Runs on the game thread from ServicePhotoMode.
   Returns true when it changed the debug camera state (enter or exit).

   - Want on, no debug camera: enter it once via EnableDebugCamera and take
     ownership. If EnableDebugCamera leaves mode 0 (for example m_NTPawn is
     unavailable) mark the attempt so it is not retried every frame; hudgui's
     2 s guard then turns Photo Mode off.
   - Want off while owning mode 1: exit it via disableDebugCam and release
     ownership. If some other path already closed the debug camera (Alt+C),
     just drop ownership; Photo Mode is turned off by hudgui's guard (or the
     next P press).
   - An external debug camera not owned by Photo Mode is never hijacked. */
bool ReconcilePhotoDebugCameraInner(DWORD now) {
    (void)now;
    RefreshPhotoDebugCamCache();
    const bool want = InterlockedCompareExchange(&g_photoActive, 0, 0) != 0;
    const int mode = DebugCameraModeFromCache();
    if (!want) {
        g_photoEnterTried = false;
        if (g_photoEnterByChord) {
            g_photoEnterByChord = false;
            if (mode == 1) g_photoOwnedDebugCam = true;
        }
        if (!g_photoOwnedDebugCam) {
            return false;
        }
        if (mode == 0) {
            g_photoOwnedDebugCam = false;
            return false;
        }
        if (mode == 1) {
            const char* reason = "unknown";
            if (TryDirectDebugCameraExit(&reason)) {
                const int after = DebugCameraModeFromCache();
                if (after != 1) {
                    g_photoOwnedDebugCam = false;
                    Log(EE_LEVEL_INFO, "input: photo debug camera exit mode 1 -> "
                        "%d (disableDebugCam called directly)", after);
                    return true;
                }
                Log(EE_LEVEL_WARN, "input: photo debug camera exit left mode 1");
                return false;
            }
            Log(EE_LEVEL_WARN, "input: photo debug camera exit failed (%s) "
                "- falling back to debug-camera chord pulses", reason);
            if (g_debugInjectStart == 0) {
                g_debugInjectChords = 2;
                g_debugInjectStart = now ? now : 1;
            }
            return false;
        }
        /* Mode 2 while owned should not happen (we never enter mode 2); use
           the hub's fallback chord pulse once to leave the static camera. */
        if (g_debugInjectStart == 0) {
            StartDebugCameraToggle(now ? now : 1);
            g_photoOwnedDebugCam = false;
            return true;
        }
        return false;
    }
    if (g_photoOwnedDebugCam) {
        if (mode == 0) {
            /* Closed externally (Alt+C, etc.): stop claiming ownership and
               keep g_photoEnterTried set so we do not re-enter behind the
               user's back; hudgui's 2 s guard turns Photo Mode off. */
            g_photoOwnedDebugCam = false;
            g_photoEnterTried = true;
        }
        return false;
    }
    if (mode == 1) {
        if (g_photoEnterByChord) {
            g_photoEnterByChord = false;
            g_photoOwnedDebugCam = true;
            Log(EE_LEVEL_INFO, "input: photo debug camera enter mode 0 -> 1 "
                "(via debug-camera chord pulse fallback)");
            return true;
        }
        return false;
    }
    if (mode != 0 || g_photoEnterTried) {
        return false;
    }
    /* Wait for the hook thread to finish releasing the canonical keys and
       clearing the held camera keys captured on entry, so the fresh debug
       camera input cannot pick them up as still down on its first poll. */
    if (KbmInjectionsPending()) {
        return false;
    }
    g_photoEnterTried = true;
    const char* reason = "unknown";
    if (TryDirectDebugCameraEnter(&reason)) {
        RefreshPhotoDebugCamCache();
        const int after = DebugCameraModeFromCache();
        if (after == 1) {
            g_photoOwnedDebugCam = true;
            Log(EE_LEVEL_INFO, "input: photo debug camera enter mode 0 -> 1 "
                "(EnableDebugCamera called directly)");
            return true;
        }
        Log(EE_LEVEL_WARN, "input: photo debug camera enter call left mode %d "
            "(EnableDebugCamera did nothing) - falling back to chord pulse", after);
    } else {
        Log(EE_LEVEL_WARN, "input: photo debug camera enter failed (%s) "
            "- falling back to chord pulse", reason);
    }
    /* Fallback: inject the engine's own L3+R3 debug-camera chord pulse so the
       live controller enters the free camera through the game's script path
       (the cached controller / direct ProcessEvent can occasionally fail). */
    if (g_debugInjectStart == 0) {
        g_debugInjectChords = 1;
        g_debugInjectStart = now ? now : 1;
        g_photoEnterByChord = true;
    }
    return false;
}

/* SEH wrapper: ReconcilePhotoDebugCamera runs on every poll outside
   ApplyPhotoState's guard, so a stale object pointer around a level travel
   must never escape as an access violation inside the input hook. On a fault
   drop the cached controller / debug camera and let the next poll resolve
   them again (F-370). */
bool ReconcilePhotoDebugCamera(DWORD now) {
    bool changed = false;
    __try {
        changed = ReconcilePhotoDebugCameraInner(now);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_photoGame.playerController = NULL;
        g_photoGame.debugCam = NULL;
        g_photoEnterByChord = false;
        changed = false;
    }
    return changed;
}

/* Game-thread Photo Mode service. Called from the XInput and DirectInput
   detours: with no controller connected the engine only calls XInputGetState
   sporadically (slot probe), so Photo Mode entry/exit must also be serviced
   from the every-frame DirectInput polls. ApplyPhotoState first restores the
   freeze/camera fields on exit; then the debug camera is reconciled; on a
   transition ApplyPhotoState runs again so entry freezes and applies Photo
   Mode in the same frame. */
void ServicePhotoMode(DWORD now) {
    /* Photo Mode is never a KBM remap context: release any canonical key the
       remap injected down (for example W->Up held across the P press) so it
       cannot stay stuck down in the debug camera input. */
    if (InterlockedCompareExchange(&g_photoActive, 0, 0) != 0 &&
        InterlockedCompareExchange(&g_kbmContextActive, 0, 0) != 0) {
        InterlockedExchange(&g_kbmContextActive, 0);
        KbmReleaseInjectedKeys();
    }
    if (InterlockedCompareExchange(&g_photoActive, 0, 0) != 0) {
        /* Keep the engine polling XInput while Photo Mode drives the debug
           camera: the hub feeds a synthetic connected pad (keyboard mirroring
           + LT/RT/Q/E height), so the slot must not fall back to the slow
           no-controller re-probe. Switching to the debug controller's input
           system resets the slot's probe flag. */
        ForceGamepadRepoll();
    }
    ApplyPhotoState(now);
    if (ReconcilePhotoDebugCamera(now)) {
        ApplyPhotoState(now);
    }
}

/* Photo Mode gamepad/keyboard movement for the game.
   In Photo Mode the world is paused with the debug camera controller as the
   pauser. Its pad sticks keep working, but the engine never delivers LT/RT
   trigger movement or keyboard movement keys to the pausing controller, and
   the debug camera's vertical aUp axis is ignored while paused. The hub
   therefore rewrites the pad state the debug camera reads and drives height:
   - real D-pad, A/B/X/Y, LB/RB and L3/R3 are hidden (they drive Photo Mode
     FOV/roll/mm, reset, capture, grid, boost and roll snaps instead) and
     Y-held maps to B (MoreSpeed),
   - WASD and arrow up/down mirror into the left stick, arrow left/right into
     the right stick (look) and Shift adds B (boost) while the game window is
     foreground,
   - LT/RT (pad) and Q/E (keyboard) move the camera's POV height directly
     (down/up, same base speed as the game's free camera, 3x with Shift or
     Y boost held) because the engine's vertical axis does not run under the
     Photo Mode pause. */
void ApplyPhotoGamepadState(XINPUT_STATE* state, WORD realButtons) {
    if (!state) return;
    XINPUT_GAMEPAD* pad = &state->Gamepad;
    const XINPUT_GAMEPAD before = *pad;
    WORD buttons = pad->wButtons;
    buttons &= (WORD)~(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B |
                       XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y |
                       XINPUT_GAMEPAD_DPAD_UP |
                       XINPUT_GAMEPAD_DPAD_DOWN |
                       XINPUT_GAMEPAD_DPAD_LEFT |
                       XINPUT_GAMEPAD_DPAD_RIGHT |
                       XINPUT_GAMEPAD_START |
                       XINPUT_GAMEPAD_LEFT_SHOULDER |
                       XINPUT_GAMEPAD_RIGHT_SHOULDER |
                       XINPUT_GAMEPAD_LEFT_THUMB |
                       XINPUT_GAMEPAD_RIGHT_THUMB);
    if (realButtons & XINPUT_GAMEPAD_Y) {
        buttons |= XINPUT_GAMEPAD_B;   /* UUU-style Y = speed boost */
    }
    bool padLatched = false;
    if (InterlockedCompareExchange(&g_photoPadLatch, 0, 0) != 0) {
        const int lx = pad->sThumbLX < 0 ? -pad->sThumbLX : pad->sThumbLX;
        const int ly = pad->sThumbLY < 0 ? -pad->sThumbLY : pad->sThumbLY;
        const int rx = pad->sThumbRX < 0 ? -pad->sThumbRX : pad->sThumbRX;
        const int ry = pad->sThumbRY < 0 ? -pad->sThumbRY : pad->sThumbRY;
        const bool neutral = lx <= 10000 && ly <= 10000 &&
                             rx <= 7500 && ry <= 7500 &&
                             pad->bLeftTrigger <= XINPUT_GAMEPAD_TRIGGER_THRESHOLD &&
                             pad->bRightTrigger <= XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
        if (neutral) {
            InterlockedExchange(&g_photoPadLatch, 0);
        } else {
            padLatched = true;
        }
    }
    int vertical = 0;
    if (!padLatched) {
        if (pad->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) {
            vertical = -1;                          /* LT = down */
        }
        if (pad->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) {
            vertical = 1;                           /* RT = up */
        }
    }
    pad->bLeftTrigger = 0;
    pad->bRightTrigger = 0;
    if (padLatched) {
        /* Held from before Photo Mode: do not let the debug camera fly.
           Keyboard mirroring below still applies (including fresh keys). */
        pad->sThumbLX = 0;
        pad->sThumbLY = 0;
        pad->sThumbRX = 0;
        pad->sThumbRY = 0;
    }
    if (!padLatched && PhotoPadPitchInvert() != 0) {
        /* Stock DefaultInput.ini: negate the right stick's vertical axis so
           stick up looks up. Installs with the old manual Speed=-0.8 edit
           pass through untouched. */
        const int ry = pad->sThumbRY;
        pad->sThumbRY = (SHORT)(ry == -32768 ? 32767 : -ry);
    }
    bool boost = (realButtons & XINPUT_GAMEPAD_Y) != 0;
    if (GameIsForeground()) {
        const bool kW = (GetAsyncKeyState('W') & 0x8000) != 0;
        const bool kS = (GetAsyncKeyState('S') & 0x8000) != 0;
        const bool kA = (GetAsyncKeyState('A') & 0x8000) != 0;
        const bool kD = (GetAsyncKeyState('D') & 0x8000) != 0;
        const bool kQ = (GetAsyncKeyState('Q') & 0x8000) != 0;
        const bool kE = (GetAsyncKeyState('E') & 0x8000) != 0;
        const bool kUp = (GetAsyncKeyState(VK_UP) & 0x8000) != 0;
        const bool kDown = (GetAsyncKeyState(VK_DOWN) & 0x8000) != 0;
        const bool kLeft = (GetAsyncKeyState(VK_LEFT) & 0x8000) != 0;
        const bool kRight = (GetAsyncKeyState(VK_RIGHT) & 0x8000) != 0;
        const bool kShift = (GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0 ||
                            (GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0;
        if (kW || kUp) {
            pad->sThumbLY = 32767;
        } else if (kS || kDown) {
            pad->sThumbLY = -32768;
        }
        if (kD) {
            pad->sThumbLX = 32767;
        } else if (kA) {
            pad->sThumbLX = -32768;
        }
        if (kRight) {
            pad->sThumbRX = 32767;
        } else if (kLeft) {
            pad->sThumbRX = -32768;
        }
        if (kE) vertical = 1;                          /* E = up */
        if (kQ) vertical = -1;                         /* Q = down */
        if (kShift) {
            boost = true;
            buttons |= XINPUT_GAMEPAD_B;               /* Shift = faster */
        }
    }
    pad->wButtons = buttons;
    if (memcmp(&before, pad, sizeof(XINPUT_GAMEPAD)) != 0) {
        /* Synthetic changes must look like a fresh packet to the engine's
           XInput polling, otherwise button changes can be ignored. */
        state->dwPacketNumber =
            (DWORD)InterlockedIncrement(&g_fakeXInputPacket);
    }
    /* Vertical movement while paused: under the Photo Mode pause the engine
       does not apply the debug camera's aUp axis, so the hub shifts the
       camera's POV height directly. Base speed matches the free camera
       (~1000 units/s), tripled while boost (Shift / Y) is held. The POV
       location is the debug camera's authoritative position (horizontal
       stick movement integrates from it), so the offset sticks. */
    const DWORD now = GetTickCount();
    DWORD dt = now - g_photoVerticalTick;
    g_photoVerticalTick = now;
    if (vertical != 0 && g_photoFrozen && g_photoGame.cam) {
        if (dt > 50) dt = 50;
        const float step = 1000.0f * (boost ? 3.0f : 1.0f) *
                           (float)dt * 0.001f;
        __try {
            float* z = (float*)((unsigned char*)g_photoGame.cam + 864 + 4 + 8);
            *z += (float)vertical * step;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}

/* Dynamic HUD ammo clock: a fresh press of D-pad left/right (or the pad
   buttons a Pad_DPadLeft/Right rebind maps to them) while the game is in live
   gameplay. Menus, cutscenes, Photo Mode and the panel do not stamp it. */
WORD g_padAmmoPrevButtons = 0;

void NotePadAmmoSelect(WORD buttons, DWORD now) {
    const WORD cur = (WORD)(buttons & (XINPUT_GAMEPAD_DPAD_LEFT |
                                       XINPUT_GAMEPAD_DPAD_RIGHT));
    const WORD pressed = (WORD)(cur & ~g_padAmmoPrevButtons);
    g_padAmmoPrevButtons = cur;
    if (pressed == 0) {
        return;
    }
    const LONG bits = InterlockedCompareExchange(&g_uiStateBits, 0, 0);
    if (!(bits & EE_INPUT_UI_FOREGROUND)) {
        return;
    }
    if (bits & (EE_INPUT_UI_RENDER_CURSOR | EE_INPUT_UI_CINEMATIC)) {
        return;
    }
    if (g_blockMask != 0 ||
        InterlockedCompareExchange(&g_photoActive, 0, 0) != 0) {
        return;
    }
    InterlockedExchange(&g_lastAmmoTick, (LONG)now);
    Log(EE_LEVEL_INFO, "input: D-pad %s ammo select (pad)",
        (pressed & XINPUT_GAMEPAD_DPAD_LEFT) ? "left" : "right");
}

DWORD WINAPI XInputGetStateDetour(DWORD userIndex, XINPUT_STATE* state) {
    if (!g_realGetState) {
        return ERROR_DEVICE_NOT_CONNECTED;
    }
    const DWORD now = GetTickCount();
    if (now - g_lastSettingsLoad >= 500) {
        g_lastSettingsLoad = now;
        LoadSettings();
    }
    ServicePhotoMode(now);

    DWORD result = g_realGetState(userIndex, state);
    if (userIndex == 0) {
        g_padConnected = (result == ERROR_SUCCESS);
    }

    const bool realConnected = (result == ERROR_SUCCESS && state != NULL);
    const WORD realButtons = realConnected ? state->Gamepad.wButtons : 0;
    const BYTE realLT = realConnected ? state->Gamepad.bLeftTrigger : 0;
    const BYTE realRT = realConnected ? state->Gamepad.bRightTrigger : 0;
    const bool padActive = realConnected ?
        PadIsActive((const XInputState*)state) : false;
    if (userIndex == 0) {
        PollCapture(realConnected ? realButtons : 0, realLT, realRT);
        PollWalkPadToggle(realConnected ? realButtons : 0,
                          realConnected ? realLT : 0,
                          realConnected ? realRT : 0);
    }

    if (g_blockMask != 0) {
        if (realConnected) {
            memset(&state->Gamepad, 0, sizeof(state->Gamepad));
            state->dwPacketNumber = (DWORD)InterlockedIncrement(&g_fakeXInputPacket);
        }
        CancelPadSwitch();
        UnparkMenuCursor();
        ResetKeyboardMouseTracking();
        if (userIndex == 0) {
            NotePadAmmoSelect(0, now);
        }
        UpdateUiStateCache(now);
        return result;
    }

    if (userIndex == 0 && padActive) {
        NotePlayerActivity();
    }
    if (userIndex == 0 && realConnected &&
        (realButtons & XINPUT_GAMEPAD_LEFT_SHOULDER)) {
        InterlockedExchange(&g_lastLocatorTick, (LONG)now);
    }

    /* Photo Mode gamepad mapping (hub side; see the notes at the counters). */
    if (userIndex == 0) {
        if (g_photoActive && realConnected && state) {
            const WORD b = realButtons;
            if (!g_photoPadWasActive) {
                /* Entering with a button held: no edge events on this poll. */
                g_photoPadPrevButtons = b;
                g_photoPadDirHeld = (b & XINPUT_GAMEPAD_DPAD_UP) ? 1 :
                    ((b & XINPUT_GAMEPAD_DPAD_DOWN) ? 2 : 0);
                g_photoPadNextTick = now + 320;
                g_photoPadRollDirHeld = (b & XINPUT_GAMEPAD_DPAD_LEFT) ? 1 :
                    ((b & XINPUT_GAMEPAD_DPAD_RIGHT) ? 2 : 0);
                g_photoPadRollNextTick = now + 320;
            }
            const WORD pressed = (WORD)(b & ~g_photoPadPrevButtons);
            const bool fine = (b & XINPUT_GAMEPAD_X) != 0;
            const int dir = (b & XINPUT_GAMEPAD_DPAD_UP) ? 1 :
                ((b & XINPUT_GAMEPAD_DPAD_DOWN) ? 2 : 0);
            const LONG step = fine ? 1 : 2;
            if (dir != 0) {
                bool emit = false;
                if ((WORD)dir != g_photoPadDirHeld) {
                    g_photoPadDirHeld = (WORD)dir;
                    emit = true;
                    g_photoPadNextTick = now + 320;
                } else if ((LONG)(now - g_photoPadNextTick) >= 0) {
                    emit = true;
                    g_photoPadNextTick = now + (fine ? 140u : 80u);
                }
                if (emit) {
                    /* D-pad up = zoom in (lower FOV), down = zoom out. */
                    InterlockedExchangeAdd(&g_photoPadFovDelta,
                                           dir == 1 ? -step : step);
                }
            } else {
                g_photoPadDirHeld = 0;
            }
            /* D-pad left/right: roll/tilt in 5 degree steps (hold repeats).
               With X held the same D-pad pair cycles the focal-length presets
               instead (press edge only), as before. */
            if (fine) {
                if (pressed & XINPUT_GAMEPAD_DPAD_LEFT) {
                    InterlockedExchangeAdd(&g_photoPadPreset, -1);
                }
                if (pressed & XINPUT_GAMEPAD_DPAD_RIGHT) {
                    InterlockedExchangeAdd(&g_photoPadPreset, 1);
                }
                g_photoPadRollDirHeld = 0;
            } else {
                const int rollDir = (b & XINPUT_GAMEPAD_DPAD_LEFT) ? 1 :
                    ((b & XINPUT_GAMEPAD_DPAD_RIGHT) ? 2 : 0);
                if (rollDir != 0) {
                    bool emit = false;
                    if ((WORD)rollDir != g_photoPadRollDirHeld) {
                        g_photoPadRollDirHeld = (WORD)rollDir;
                        emit = true;
                        g_photoPadRollNextTick = now + 320;
                    } else if ((LONG)(now - g_photoPadRollNextTick) >= 0) {
                        emit = true;
                        g_photoPadRollNextTick = now + 50;
                    }
                    if (emit) {
                        InterlockedExchangeAdd(&g_photoPadRollDelta,
                                               rollDir == 1 ? -5 : 5);
                    }
                } else {
                    g_photoPadRollDirHeld = 0;
                }
            }
            LONG flags = 0;
            if (pressed & XINPUT_GAMEPAD_B) flags |= EE_PHOTO_PAD_FLAG_RESET;
            if (pressed & XINPUT_GAMEPAD_A) flags |= EE_PHOTO_PAD_FLAG_CAPTURE;
            if (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) {
                flags |= EE_PHOTO_PAD_FLAG_GRID;
            }
            if (pressed & XINPUT_GAMEPAD_START) {
                flags |= EE_PHOTO_PAD_FLAG_INTERFACE;
            }
            if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) {
                /* LB = advance the paused simulation one frame. */
                InterlockedIncrement(&g_photoStepRequests);
            }
            /* Roll snap/reset on stick clicks. Suppress them while the panel
               chord (L3+R3) or the Photo Mode exit chord (Select/Back+R3) is
               being completed so those chords never change the roll. */
            const bool bothThumbs =
                (b & XINPUT_GAMEPAD_LEFT_THUMB) &&
                (b & XINPUT_GAMEPAD_RIGHT_THUMB);
            const bool backHeld = (b & XINPUT_GAMEPAD_BACK) != 0;
            if (!bothThumbs && !backHeld) {
                if (pressed & XINPUT_GAMEPAD_LEFT_THUMB) {
                    flags |= EE_PHOTO_PAD_FLAG_ROLL_RESET;
                }
                if (pressed & XINPUT_GAMEPAD_RIGHT_THUMB) {
                    flags |= EE_PHOTO_PAD_FLAG_ROLL_SNAP;
                }
            }
            if (flags) {
                InterlockedExchangeAdd(&g_photoPadFlags, flags);
            }
            g_photoPadPrevButtons = b;
            g_photoPadWasActive = true;
        } else if (!g_photoActive) {
            g_photoPadWasActive = false;
            g_photoPadPrevButtons = 0;
            g_photoPadDirHeld = 0;
            g_photoPadRollDirHeld = 0;
        }
    }

    UpdateUiStateCache(now);
    bool hotswapChanged = false;
    if (userIndex == 0 && realConnected) {
        /* Hotswap acts only while the UI scene is asking for the mouse cursor
           (frontend, pause and other menus). In gameplay bRenderCursor is
           false, so the controller is left completely alone. */
        const LONG uiBits = InterlockedCompareExchange(&g_uiStateBits, 0, 0);
        const bool menuContext = (uiBits & EE_INPUT_UI_RENDER_CURSOR) != 0;
        if (!menuContext) {
            g_active = ActiveUnknown;
            CancelPadSwitch();
            UnparkMenuCursor();
            /* Drop the cursor baseline outside menus so pointer movement in
               gameplay (or while the menu is closed) is never mistaken for a
               menu switch on the first poll back. */
            ResetKeyboardMouseTracking();
        } else if (GameIsForeground() && g_padSwitchPending) {
            /* Mouse -> pad switch waiting for its hover-clearing frame;
               ServiceMenuHotswap completes or cancels it on the next
               DirectInput poll. Give up if that never happens. */
            if (now - g_padSwitchTick >= 200) {
                CancelPadSwitch();
                UnparkMenuCursor();
                hotswapChanged = true;
            }
        } else if (GameIsForeground()) {
            /* Strict last-device-wins in menus: a controller input wins the
               poll it arrives on, and genuine mouse/keyboard activity wins
               the poll it is noticed on. Going to the pad from mouse mode
               first parks the cursor (see ServiceMenuHotswap) so the game
               clears its mouse hover before the pad press is delivered. */
            const bool kbm = KeyboardOrMouseActive();
            if (padActive) {
                /* Drop any sub-threshold mouse residue so leftover 1 px
                   jitter cannot complete the threshold after the pad input. */
                InterlockedExchange(&g_menuMouseAccum, 0);
                if (g_active == ActiveKeyboard && menuContext) {
                    ParkMenuCursor();
                    g_padSwitchPending = true;
                    g_padSwitchTick = now;
                    hotswapChanged = true;
                } else if (g_active != ActivePad) {
                    g_active = ActivePad;
                    hotswapChanged = true;
                    Log(EE_LEVEL_INFO, "input: hotswap: controller is active - "
                        "reporting it connected");
                }
            } else if (kbm) {
                if (g_active != ActiveKeyboard) {
                    g_active = ActiveKeyboard;
                    /* Mouse movement restores the parked cursor; a keyboard
                       key leaves it parked (on the blank corner) so hover at
                       the old position cannot override keyboard navigation. */
                    if (g_kbmLastMouse) {
                        UnparkMenuCursor();
                    }
                    hotswapChanged = true;
                    Log(EE_LEVEL_INFO, "input: hotswap: mouse/keyboard is active - "
                        "reporting the controller as disconnected");
                } else if (g_kbmLastMouse && g_cursorParked) {
                    UnparkMenuCursor();
                    hotswapChanged = true;
                }
            }
        }
    }
    if (hotswapChanged) {
        /* Refresh the exported UI bits in this same poll so the overlay cursor
           and the hotswap state flip together (no 40 ms cache lag). */
        UpdateUiStateCache(now, true);
    }
    bool reportDisconnected = (g_active == ActiveKeyboard);

    /* Chords are driven by the real device state only.
       The game's built-in debug-camera chord cycles off -> free camera
       (mode 1) -> static camera (mode 2) -> off via NTExecFunctions.
       TogglePMDebugCam. StartDebugCameraToggle keeps it to mode 0 <-> mode 1
       by calling EnableDebugCamera / disableDebugCam directly; the chord
       pulses remain the fallback if a direct call is unavailable. */
    bool debugInjectActive = false;
    if (userIndex == 0 && g_debugInjectRequested) {
        g_debugInjectRequested = false;
        StartDebugCameraToggle(now);
    }
    if (userIndex == 0) {
        /* While Photo Mode is active LB/RB are hidden from the game and drive
           photo actions (RB = grid), so the debug-camera chord is off. */
        const bool lbRb = !g_photoActive && realConnected &&
            (realButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) &&
            (realButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER);
        if (lbRb && !g_lbRbChordHeld) {
            StartDebugCameraToggle(now);
        }
        g_lbRbChordHeld = lbRb;
        if (g_debugInjectStart) {
            if (now - g_debugInjectStart < (DWORD)g_debugInjectChords * 320) {
                debugInjectActive = true;
            } else {
                g_debugInjectStart = 0;
            }
        }
        const bool backR3 = realConnected &&
            (realButtons & XINPUT_GAMEPAD_BACK) &&
            (realButtons & XINPUT_GAMEPAD_RIGHT_THUMB);
        if (backR3 && !g_backR3ChordHeld) {
            InterlockedIncrement(&g_photoChordCount);
        }
        g_backR3ChordHeld = backR3;
    }

    if (debugInjectActive && state) {
        /* Feed the game's own debug-camera chord: L3 first, then L3 + R3,
           then release before the next pulse. If no pad is physically
           connected, report a temporary connected state for these frames. */
        static DWORD syntheticPacket = 0;
        if (result != ERROR_SUCCESS) {
            memset(state, 0, sizeof(XINPUT_STATE));
            result = ERROR_SUCCESS;
        }
        const DWORD elapsed = now - g_debugInjectStart;
        const DWORD within = elapsed % 320;
        WORD injectButtons = 0;
        if (within < 90) {
            injectButtons = XINPUT_GAMEPAD_LEFT_THUMB;
        } else if (within < 180) {
            injectButtons = (WORD)(XINPUT_GAMEPAD_LEFT_THUMB |
                                   XINPUT_GAMEPAD_RIGHT_THUMB);
        }
        WORD buttons = state->Gamepad.wButtons;
        buttons &= (WORD)~(XINPUT_GAMEPAD_LEFT_THUMB |
                           XINPUT_GAMEPAD_RIGHT_THUMB |
                           XINPUT_GAMEPAD_LEFT_SHOULDER |
                           XINPUT_GAMEPAD_RIGHT_SHOULDER);
        buttons |= injectButtons;
        state->Gamepad.wButtons = buttons;
        state->dwPacketNumber = (DWORD)InterlockedIncrement(&syntheticPacket);
        if (userIndex == 0) {
            NotePadAmmoSelect(0, now);
        }
        UpdateUiStateCache(now);
        return ERROR_SUCCESS;
    }

    /* Keep a neutral pad visible to the game while Photo Mode owns the debug
       camera: NTCam_DebugInput only keeps polling gamepad bindings when a pad
       is connected, and the exit chord is injected through them. */
    if (userIndex == 0 && g_photoActive && state && result != ERROR_SUCCESS) {
        memset(state, 0, sizeof(XINPUT_STATE));
        state->dwPacketNumber = (DWORD)InterlockedIncrement(&g_fakeXInputPacket);
        ApplyPhotoGamepadState(state, 0);
        NotePadAmmoSelect(0, now);
        UpdateUiStateCache(now);
        return ERROR_SUCCESS;
    }

    if (reportDisconnected) {
        if (userIndex == 0) {
            NotePadAmmoSelect(0, now);
        }
        UpdateUiStateCache(now);
        return ERROR_DEVICE_NOT_CONNECTED;
    }

    if (result == ERROR_SUCCESS && state) {
        WORD buttons = state->Gamepad.wButtons;
        if ((realButtons & XINPUT_GAMEPAD_LEFT_THUMB) &&
            (realButtons & XINPUT_GAMEPAD_RIGHT_THUMB)) {
            /* Hide the F10 panel chord (L3 + R3) from the game. */
            buttons &= (WORD)~(XINPUT_GAMEPAD_LEFT_THUMB |
                               XINPUT_GAMEPAD_RIGHT_THUMB);
        }
        if ((realButtons & XINPUT_GAMEPAD_BACK) &&
            (realButtons & XINPUT_GAMEPAD_RIGHT_THUMB)) {
            /* Photo Mode toggle chord (Select/Back + R3): consumed by the hub so
               the game does not run the R3 cloud action. */
            buttons &= (WORD)~(XINPUT_GAMEPAD_BACK |
                               XINPUT_GAMEPAD_RIGHT_THUMB);
        }
        state->Gamepad.wButtons = buttons;
        if (g_photoActive) {
            ApplyPhotoGamepadState(state, realButtons);
        } else if (userIndex == 0 &&
                   InterlockedCompareExchange(&g_padRemapActive, 0, 0) != 0 &&
                   (InterlockedCompareExchange(&g_uiStateBits, 0, 0) &
                    (EE_INPUT_UI_DEBUG_MODE1 | EE_INPUT_UI_DEBUG_MODE2)) == 0) {
            ApplyPadRemap(state, buttons, state->Gamepad.bLeftTrigger,
                          state->Gamepad.bRightTrigger);
        }
    }
    if (userIndex == 0) {
        WORD ammoButtons = 0;
        if (result == ERROR_SUCCESS && state && !g_photoActive) {
            ammoButtons = state->Gamepad.wButtons;
        }
        NotePadAmmoSelect(ammoButtons, now);
    }
    UpdateUiStateCache(now);
    return result;
}

/* ---- DirectInput 8 -------------------------------------------------------- */
typedef HRESULT (STDMETHODCALLTYPE *GetDeviceStateFn)(IDirectInputDevice8A*,
                                                      DWORD, LPVOID);
typedef HRESULT (STDMETHODCALLTYPE *GetDeviceDataFn)(IDirectInputDevice8A*,
                                                     DWORD,
                                                     DIDEVICEOBJECTDATA*, DWORD*,
                                                     DWORD);
typedef HRESULT (STDMETHODCALLTYPE *CreateInputDeviceFn)(IDirectInput8A*, REFGUID,
                                                         IDirectInputDevice8A**,
                                                         LPUNKNOWN);
typedef HRESULT (WINAPI* DirectInput8CreateFn)(HINSTANCE, DWORD, REFIID, LPVOID*,
                                               LPUNKNOWN);

GetDeviceStateFn     g_realGetDeviceState = NULL;
GetDeviceDataFn      g_realGetDeviceData = NULL;
CreateInputDeviceFn  g_realCreateInputDevice = NULL;
DirectInput8CreateFn g_realDirectInput8Create = NULL;

/* Describes each device the first time the game polls it (kept from hudgui:
   the log is how we know whether the game is polling keyboard and mouse). */
struct PolledDevice {
    IDirectInputDevice8A* device;
};
PolledDevice g_polled[16];
unsigned g_polledCount = 0;

/* The game creates the same DirectInput device object repeatedly; log the
   wrap once per object instead of filling the log with identical lines. */
IDirectInputDevice8A* g_wrapped[16];
unsigned g_wrappedCount = 0;

/* ---- Photo Mode mouse handling ------------------------------------------
   The game polls the mouse through DirectInput (buffered GetDeviceData, and
   GetDeviceState on some paths). While Photo Mode is active the vertical
   mouse delta is inverted (the debug camera's mouse pitch is inverted in the
   game) and the wheel is taken away from the game as a Photo Mode FOV
   control (hudgui polls EEInputTakePhotoWheel). Other devices and normal
   gameplay pass through untouched. */
IDirectInputDevice8A* g_mouseDevices[8] = { NULL, NULL, NULL, NULL,
                                            NULL, NULL, NULL, NULL };
unsigned g_mouseDeviceCount = 0;
volatile LONG g_photoWheelDelta = 0;

void NoteMouseDevice(IDirectInputDevice8A* device) {
    if (!device) return;
    for (unsigned i = 0; i < g_mouseDeviceCount; ++i) {
        if (g_mouseDevices[i] == device) return;
    }
    if (g_mouseDeviceCount < 8) {
        g_mouseDevices[g_mouseDeviceCount++] = device;
    }
}

bool IsMouseDevice(IDirectInputDevice8A* device) {
    for (unsigned i = 0; i < g_mouseDeviceCount; ++i) {
        if (g_mouseDevices[i] == device) return true;
    }
    return false;
}

bool NoteWrappedDevice(IDirectInputDevice8A* device) {
    for (unsigned i = 0; i < g_wrappedCount; ++i) {
        if (g_wrapped[i] == device) {
            return false;
        }
    }
    if (g_wrappedCount < 16) {
        g_wrapped[g_wrappedCount++] = device;
    }
    return true;
}

void NoteDevicePoll(IDirectInputDevice8A* device, DWORD stateSize) {
    for (unsigned i = 0; i < g_polledCount; ++i) {
        if (g_polled[i].device == device) {
            return;
        }
    }
    if (g_polledCount >= 16) {
        return;
    }
    g_polled[g_polledCount++].device = device;

    DIDEVCAPS caps;
    ZeroMemory(&caps, sizeof(caps));
    caps.dwSize = sizeof(caps);
    if (SUCCEEDED(device->GetCapabilities(&caps))) {
        const DWORD type = GET_DIDEVICE_TYPE(caps.dwDevType);
        Log(EE_LEVEL_INFO, "input: DirectInput device %08X type %u, state size "
            "%u", (unsigned)(uintptr_t)device, type, (unsigned)stateSize);
        if (type == DI8DEVTYPE_MOUSE) {
            NoteMouseDevice(device);
            Log(EE_LEVEL_INFO, "input: the game is polling the mouse device");
        }
        return;
    }

    Log(EE_LEVEL_INFO, "input: DirectInput device %08X polled, state size %u "
        "(capabilities unavailable)", (unsigned)(uintptr_t)device,
        (unsigned)stateSize);
    if (stateSize == 20 || stateSize == 24) {
        NoteMouseDevice(device);
        Log(EE_LEVEL_INFO, "input: the game is polling the mouse device");
    }
}

/* Record mouse movement / button presses from the game's own DirectInput
   reads for the menu hotswap (two-pixel threshold in KeyboardOrMouseActive).
   The game's polled mouse stream keeps running in menus even while the pad is
   in control, when the Windows cursor may be clipped/warped. */
void NoteMenuMouseActivity(IDirectInputDevice8A* device, DWORD size,
                           const void* data) {
    if (!data || !IsMouseDevice(device) || size < 12) {
        return;
    }
    const LONG* axes = (const LONG*)data;
    long move = 0;
    for (int i = 0; i < 2; ++i) {
        const LONG value = axes[i];
        move += (value < 0) ? (long)(-(long long)value) : (long)value;
    }
    if (move > 1000) move = 1000;
    if (move > 0) {
        InterlockedExchangeAdd(&g_menuMouseAccum, (LONG)move);
        NotePlayerActivity();
    }
    /* DIMOUSESTATE: lX, lY, lZ then rgbButtons[4] at byte 12; the 8-button
       DIMOUSESTATE2 adds four more bytes. Any button held counts. */
    if (size >= 16) {
        const unsigned char* buttons = (const unsigned char*)data + 12;
        const DWORD buttonCount = size >= 20 ? 8 : 4;
        for (DWORD i = 0; i < buttonCount; ++i) {
            if (buttons[i] & 0x80) {
                InterlockedExchangeAdd(&g_menuMouseAccum, 2);
                NotePlayerActivity();
                break;
            }
        }
    }
}

HRESULT STDMETHODCALLTYPE GetDeviceStateDetour(IDirectInputDevice8A* self,
                                               DWORD size, LPVOID data) {
    if (!g_realGetDeviceState) {
        return DIERR_NOTINITIALIZED;
    }
    NoteDevicePoll(self, size);
    if (InterlockedCompareExchange(&g_captureMode, 0, 0) == 1) {
        PollCapture(0, 0, 0);
    }
    if (g_blockMask == 0 && IsMouseDevice(self)) {
        ServiceMenuHotswap();
    }
    HRESULT result = g_realGetDeviceState(self, size, data);
    if (SUCCEEDED(result) && data) {
        if (g_blockMask != 0) {
            memset(data, 0, size);   /* nothing pressed, camera still */
        } else {
            if (IsMouseDevice(self)) {
                NoteMenuMouseActivity(self, size, data);
            } else {
                /* Keyboard (or another non-mouse DirectInput device): any
                   non-zero state byte is real gameplay input for the HUD. */
                const unsigned char* bytes = (const unsigned char*)data;
                const DWORD limit = size < 256 ? size : 256;
                for (DWORD i = 0; i < limit; ++i) {
                    if (bytes[i] != 0) {
                        NotePlayerActivity();
                        break;
                    }
                }
            }
            if (g_photoActive && IsMouseDevice(self) && size >= 12) {
                LONG* axes = (LONG*)data;   /* DIMOUSESTATE: lX, lY, lZ, ... */
                axes[1] = -axes[1];
                if (axes[2] != 0) {
                    InterlockedExchangeAdd(&g_photoWheelDelta, axes[2]);
                    axes[2] = 0;
                }
            } else if (g_rawAllowed && IsMouseDevice(self) && size >= 12) {
                /* Raw mouse camera mode: the device-level X/Y deltas feed the
                   raw camera path and are hidden from the stock virtual-stick
                   pipeline; buttons, wheel and the activity tracker still see
                   them. */
                LONG* axes = (LONG*)data;
                if (axes[0]) InterlockedExchangeAdd(&g_rawDx, axes[0]);
                if (axes[1]) InterlockedExchangeAdd(&g_rawDy, axes[1]);
                axes[0] = 0;
                axes[1] = 0;
            }
        }
    }
    if (g_photoActive || g_photoOwnedDebugCam) {
        ServicePhotoMode(GetTickCount());
    }
    return result;
}

HRESULT STDMETHODCALLTYPE GetDeviceDataDetour(IDirectInputDevice8A* self,
                                              DWORD size,
                                              DIDEVICEOBJECTDATA* data,
                                              DWORD* count, DWORD flags) {
    if (!g_realGetDeviceData) {
        return DIERR_NOTINITIALIZED;
    }
    NoteDevicePoll(self, 0);
    if (InterlockedCompareExchange(&g_captureMode, 0, 0) == 1) {
        PollCapture(0, 0, 0);
    }
    if (g_blockMask == 0 && IsMouseDevice(self)) {
        ServiceMenuHotswap();
    }
    HRESULT result = g_realGetDeviceData(self, size, data, count, flags);
    if (SUCCEEDED(result) && count) {
        if (g_blockMask != 0) {
            *count = 0;
        } else if (data && IsMouseDevice(self)) {
            for (DWORD i = 0; i < *count; ++i) {
                const DWORD ofs = data[i].dwOfs;
                if (ofs == DIMOFS_X || ofs == DIMOFS_Y) {
                    const LONG delta = (LONG)data[i].dwData;
                    long mag = (delta < 0) ? (long)(-(long long)delta) : (long)delta;
                    if (mag > 1000) mag = 1000;
                    if (mag > 0) {
                        InterlockedExchangeAdd(&g_menuMouseAccum, (LONG)mag);
                        NotePlayerActivity();
                    }
                } else if (ofs >= DIMOFS_BUTTON0 &&
                           ofs < DIMOFS_BUTTON0 + 8) {
                    if (data[i].dwData & 0x80) {
                        InterlockedExchangeAdd(&g_menuMouseAccum, 2);
                        NotePlayerActivity();
                    }
                }
                if (g_photoActive) {
                    if (data[i].dwOfs == DIMOFS_Y) {
                        data[i].dwData = (DWORD)(-(LONG)data[i].dwData);
                    } else if (data[i].dwOfs == DIMOFS_Z) {
                        const LONG delta = (LONG)data[i].dwData;
                        if (delta != 0) {
                            InterlockedExchangeAdd(&g_photoWheelDelta, delta);
                            data[i].dwData = 0;
                        }
                    }
                } else if (g_rawAllowed &&
                           (ofs == DIMOFS_X || ofs == DIMOFS_Y)) {
                    /* Raw mouse camera mode: feed the device-level delta to
                       the raw camera path and hide it from the stock virtual-
                       stick pipeline. A DIGDD_PEEK copy is only hidden; the
                       following consuming read accumulates it once. */
                    const LONG rawDelta = (LONG)data[i].dwData;
                    if (rawDelta != 0 && (flags & DIGDD_PEEK) == 0) {
                        if (ofs == DIMOFS_X) {
                            InterlockedExchangeAdd(&g_rawDx, rawDelta);
                        } else {
                            InterlockedExchangeAdd(&g_rawDy, rawDelta);
                        }
                    }
                    data[i].dwData = 0;
                }
            }
        } else if (data && !IsMouseDevice(self)) {
            for (DWORD i = 0; i < *count; ++i) {
                if (data[i].dwData != 0) {
                    NotePlayerActivity();
                    break;
                }
            }
        }
    }
    if (g_photoActive || g_photoOwnedDebugCam) {
        ServicePhotoMode(GetTickCount());
    }
    return result;
}

HRESULT STDMETHODCALLTYPE CreateInputDeviceDetour(IDirectInput8A* self,
                                                  REFGUID guid,
                                                  IDirectInputDevice8A** device,
                                                  LPUNKNOWN outer) {
    if (!g_realCreateInputDevice) {
        return DIERR_NOTINITIALIZED;
    }
    HRESULT result = g_realCreateInputDevice(self, guid, device, outer);
    if (SUCCEEDED(result) && device && *device) {
        void** vtable = *(void***)(*device);
        if (vtable) {
            if (!g_realGetDeviceState) {
                g_realGetDeviceState = (GetDeviceStateFn)hook::PatchVtable(
                    vtable, 9, (void*)&GetDeviceStateDetour);
            }
            if (!g_realGetDeviceData) {
                g_realGetDeviceData = (GetDeviceDataFn)hook::PatchVtable(
                    vtable, 10, (void*)&GetDeviceDataDetour);
            }
            static const GUID kSysMouseGuid = {
                0x6F1D2B60, 0xD5A0, 0x11CF,
                { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 }
            };
            if (IsEqualGUID(guid, kSysMouseGuid)) {
                NoteMouseDevice(*device);
            }
            if (NoteWrappedDevice(*device)) {
                Log(EE_LEVEL_INFO, "input: DirectInput device %08X wrapped (state "
                    "%p, data %p)", (unsigned)(uintptr_t)*device,
                    (void*)g_realGetDeviceState, (void*)g_realGetDeviceData);
            }
        }
    }
    return result;
}

HRESULT WINAPI DirectInput8CreateDetour(HINSTANCE instance, DWORD version,
                                        REFIID iid, LPVOID* out,
                                        LPUNKNOWN outer) {
    if (!g_realDirectInput8Create) {
        return DIERR_NOTINITIALIZED;
    }
    HRESULT result = g_realDirectInput8Create(instance, version, iid, out, outer);
    if (SUCCEEDED(result) && out && *out) {
        void** vtable = *(void***)(*out);
        if (vtable && !g_realCreateInputDevice) {
            g_realCreateInputDevice = (CreateInputDeviceFn)hook::PatchVtable(
                vtable, 3, (void*)&CreateInputDeviceDetour);
        }
    }
    return result;
}

} // namespace

/* ---- exports -------------------------------------------------------------- */
extern "C" __declspec(dllexport) void __cdecl EEInputSetBlock(unsigned source,
                                                              int enabled) {
    /* Exactly one bit: an owner can only toggle its own capture. */
    if (source == 0 || (source & (source - 1)) != 0) {
        return;
    }
    LONG oldMask;
    if (enabled) {
        oldMask = InterlockedOr(&g_blockMask, (LONG)source);
    } else {
        oldMask = InterlockedAnd(&g_blockMask, ~(LONG)source);
    }
    const LONG newMask = g_blockMask;
    if (oldMask == 0 && newMask != 0) {
        Log(EE_LEVEL_INFO, "input: game input blocked (mask %X)", (unsigned)newMask);
    } else if (oldMask != 0 && newMask == 0) {
        Log(EE_LEVEL_INFO, "input: game input released");
    }
}

extern "C" __declspec(dllexport) unsigned __cdecl EEInputGetBlock(void) {
    return (unsigned)g_blockMask;
}

extern "C" __declspec(dllexport) unsigned long __cdecl EEInputGetRawState(
    unsigned long index, void* state) {
    if (!g_realGetState || !state) {
        return ERROR_DEVICE_NOT_CONNECTED;
    }
    return g_realGetState((DWORD)index, (XINPUT_STATE*)state);
}

extern "C" __declspec(dllexport) unsigned __cdecl EEInputGetUiState(void) {
    return (unsigned)InterlockedCompareExchange(&g_uiStateBits, 0, 0);
}

/* Dynamic HUD clocks: GetTickCount of the last raw input (pad/keyboard/mouse)
   and of the last clean combat/aim/damage signal on the player pawn. */
extern "C" __declspec(dllexport) unsigned long __cdecl EEInputGetLastActivityTick(void) {
    return (unsigned long)InterlockedCompareExchange(&g_lastActivityTick, 0, 0);
}

extern "C" __declspec(dllexport) unsigned long __cdecl EEInputGetLastCombatTick(void) {
    return (unsigned long)InterlockedCompareExchange(&g_lastCombatTick, 0, 0);
}

/* LB locator-ring clock: raw XInput LB down and the game's own
   m_bIsLookingAtTrip flag (set for the whole UsingTripMenu state). */
extern "C" __declspec(dllexport) unsigned long __cdecl EEInputGetLastLocatorTick(void) {
    return (unsigned long)InterlockedCompareExchange(&g_lastLocatorTick, 0, 0);
}

/* Item pickup clock: a rise in MKPawn_Monkey.m_Health (health pack pickup via
   MKTouchedPickup_Health.GiveTo -> Heal) or in m_iNumTechOrbs (TechOrbCollected). */
extern "C" __declspec(dllexport) unsigned long __cdecl EEInputGetLastPickupTick(void) {
    return (unsigned long)InterlockedCompareExchange(&g_lastPickupTick, 0, 0);
}

/* Ammo selection clock: D-pad left/right (staff shot type swap) pressed in
   live gameplay, from the pad or a keyboard remap of the DPadLeft/Right actions. */
extern "C" __declspec(dllexport) unsigned long __cdecl EEInputGetLastAmmoTick(void) {
    return (unsigned long)InterlockedCompareExchange(&g_lastAmmoTick, 0, 0);
}

/* The game's native UI cursor texture (Cursors.Arrow, held in
   GameUISceneClient.CurrentMouseCursor) so hudgui's texture-draw hook can
   pick the cursor call out of the other UI textures and scale it. */
extern "C" __declspec(dllexport) void* __cdecl EEInputGetMenuCursorTexture(void) {
    void* texture = NULL;
    __try {
        if (g_ui.uiSceneClient && g_ui.cursorTextureOff > 0) {
            texture = *(void* const*)((const unsigned char*)g_ui.uiSceneClient +
                                      g_ui.cursorTextureOff);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        texture = NULL;
    }
    return texture;
}

/* FViewport::IsFullscreen() is the viewport's first flag dword at +0x5C
   (the same bit UISceneClient::PostRender calls at vtable slot +0x54).
   kept for compatibility; mouse in menus always uses the native cursor in
   every window mode. Returns 0 (not fullscreen) when unknown. */
extern "C" __declspec(dllexport) int __cdecl EEInputGetGameViewportFullscreen(void) {
    int fullscreen = 0;
    __try {
        if (g_ui.gameViewport) {
            const unsigned char* viewport =
                *(const unsigned char* const*)((const unsigned char*)g_ui.gameViewport + 0x40);
            if (viewport) {
                fullscreen = (*(const unsigned*)(viewport + 0x5C)) & 1;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        fullscreen = 0;
    }
    return fullscreen;
}

extern "C" __declspec(dllexport) void __cdecl EEInputReloadSettings(void) {
    LoadSettings();
    g_lastSettingsLoad = GetTickCount();
}

extern "C" __declspec(dllexport) void __cdecl EEInputInjectDebugCamToggle(void) {
    RequestDebugCameraToggle();
}

extern "C" __declspec(dllexport) unsigned __cdecl EEInputTakePhotoChord(void) {
    return (unsigned)InterlockedExchange(&g_photoChordCount, 0);
}

extern "C" __declspec(dllexport) int __cdecl EEInputTakePhotoWheel(void) {
    return (int)InterlockedExchange(&g_photoWheelDelta, 0);
}

extern "C" __declspec(dllexport) int __cdecl EEInputTakePhotoPadFov(void) {
    return (int)InterlockedExchange(&g_photoPadFovDelta, 0);
}

extern "C" __declspec(dllexport) int __cdecl EEInputTakePhotoPadPreset(void) {
    return (int)InterlockedExchange(&g_photoPadPreset, 0);
}

extern "C" __declspec(dllexport) int __cdecl EEInputTakePhotoPadRoll(void) {
    return (int)InterlockedExchange(&g_photoPadRollDelta, 0);
}

extern "C" __declspec(dllexport) unsigned __cdecl EEInputTakePhotoPadFlags(void) {
    return (unsigned)InterlockedExchange(&g_photoPadFlags, 0);
}

extern "C" __declspec(dllexport) float __cdecl EEInputPhotoGetGameplayFov(void) {
    return g_photoGameplayFov;
}

extern "C" __declspec(dllexport) void __cdecl EEInputPhotoSetActive(int active) {
    if (!active) {
        InterlockedExchange(&g_photoActive, 0);
        AcquireSRWLockExclusive(&g_kbmInjectLock);
        for (int i = 0; i < kKbmTokenCount; ++i) {
            InterlockedExchange(&g_photoKeyLatch[i], 0);
        }
        ReleaseSRWLockExclusive(&g_kbmInjectLock);
        InterlockedExchange(&g_photoPadLatch, 0);
        return;
    }
    InterlockedExchange(&g_photoActive, 1);
    /* Leaving gameplay for Photo Mode ends the KBM remap context at once.
       Everything shared with the low-level hook is snapshotted under the
       lock: the canonical keys the remap injected down are released, and
       camera keys still physically held from gameplay/combat are latched so
       the hook swallows their auto-repeat keydowns and final key-up until
       they are released. All key-ups (injected remap targets plus the held
       camera keys) are queued for the hook thread, which injects them; the
       debug camera enter waits for that drain (KbmInjectionsPending). The
       physical key-ups also clear the key state the game may already have
       seen for neutral held keys (for example Q/E), so neither DirectInput
       nor GetAsyncKeyState keeps reporting them as down in Photo Mode. */
    AcquireSRWLockExclusive(&g_kbmInjectLock);
    InterlockedExchange(&g_kbmContextActive, 0);
    for (int i = 0; i < kKbmTokenCount; ++i) {
        const LONG v = g_kbmSentTargetPlus1[i];
        if (v > 0) {
            g_kbmSentTargetPlus1[i] = 0;
            KbmQueueInjectUpLocked((int)(v - 1));
        }
        if (g_kbmPhysDown[i] != 0 && PhotoCameraKeyVk(kKbmTokens[i].vk)) {
            InterlockedExchange(&g_photoKeyLatch[i], 1);
            KbmQueueInjectUpLocked(i);
        } else {
            InterlockedExchange(&g_photoKeyLatch[i], 0);
        }
    }
    ReleaseSRWLockExclusive(&g_kbmInjectLock);
    KbmPostDrainRequest();
    InterlockedExchange(&g_photoPadLatch, 1);
}

extern "C" __declspec(dllexport) void __cdecl EEInputPhotoConfigure(
    float fovDegrees, float speedPercent, int hideDebugHud) {
    if (fovDegrees < 20.0f) fovDegrees = 20.0f;
    if (fovDegrees > 120.0f) fovDegrees = 120.0f;
    float speed = speedPercent / 100.0f;
    if (speed < 0.1f) speed = 0.1f;
    if (speed > 5.0f) speed = 5.0f;
    g_photoWantFov = fovDegrees;
    g_photoWantSpeed = speed;
    g_photoHideDebugHud = hideDebugHud ? 1 : 0;
}

extern "C" __declspec(dllexport) void __cdecl EEInputPhotoSetRoll(int rollDegrees) {
    if (rollDegrees < -90) rollDegrees = -90;
    if (rollDegrees > 90) rollDegrees = 90;
    InterlockedExchange(&g_photoWantRoll, (LONG)rollDegrees);
}

extern "C" __declspec(dllexport) unsigned __cdecl EEInputPhotoGetState(void) {
    return (unsigned)InterlockedCompareExchange(&g_photoStateBits, 0, 0);
}

extern "C" __declspec(dllexport) void __cdecl EEInputPhotoRequestStep(void) {
    if (g_photoActive) {
        InterlockedIncrement(&g_photoStepRequests);
    }
}

extern "C" __declspec(dllexport) int __cdecl EEInputPhotoGetStepCount(void) {
    return (int)InterlockedCompareExchange(&g_photoStepCount, 0, 0);
}

extern "C" __declspec(dllexport) float __cdecl EEInputPhotoGetStepDelta(void) {
    return g_photoStepDelta;
}

extern "C" __declspec(dllexport) int __cdecl EEInputBeginCapture(int kind) {
    InterlockedExchange(&g_captureResultReady, 0);
    g_captureResult[0] = 0;
    g_captureStartTick = GetTickCount();
    g_captureHavePrev = false;
    g_capturePrevEsc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    InterlockedExchange(&g_captureMode, kind == 1 ? 2 : 1);
    return 1;
}

extern "C" __declspec(dllexport) void __cdecl EEInputCancelCapture(void) {
    InterlockedExchange(&g_captureMode, 0);
}

extern "C" __declspec(dllexport) int __cdecl EEInputCaptureActive(void) {
    return InterlockedCompareExchange(&g_captureMode, 0, 0) != 0 ? 1 : 0;
}

extern "C" __declspec(dllexport) int __cdecl EEInputTakeCapturedInput(
    char* out, int outSize) {
    if (InterlockedCompareExchange(&g_captureResultReady, 0, 0) == 0) {
        return 0;
    }
    if (out && outSize > 0) {
        strncpy_s(out, (size_t)outSize, g_captureResult, _TRUNCATE);
    }
    InterlockedExchange(&g_captureResultReady, 0);
    return 1;
}

extern "C" __declspec(dllexport) int __cdecl EEInputWalkModeActive(void) {
    return InterlockedCompareExchange(&g_walkModeOn, 0, 0) != 0 ? 1 : 0;
}

extern "C" __declspec(dllexport) int __cdecl EEInputGetKbmOriginalKeys(
    int actionIndex, char* out, int outSize) {
    if (!out || outSize < 2 || actionIndex < 0 ||
        actionIndex >= kKbmActionCount) {
        return 0;
    }
    out[0] = 0;
    const int count = g_kbm.origKeyCount[actionIndex];
    if (count <= 0) return 0;
    size_t used = 0;
    for (int k = 0; k < count; ++k) {
        const int n = _snprintf_s(out + used, (size_t)outSize - used, _TRUNCATE,
                                  "%s%s", used ? " / " : "",
                                  g_kbm.origKeys[actionIndex][k]);
        if (n <= 0) break;
        used += (size_t)n;
        if (used >= (size_t)outSize - 1) break;
    }
    return 1;
}

extern "C" __declspec(dllexport) int __cdecl EEPluginInitialize(
    const EELoaderApi* api) {
    if (!api || api->version < EE_LOADER_API_VERSION) {
        return 0;
    }
    g_api = api;
    g_mainBase = (uintptr_t)GetModuleHandleA(NULL);

    const std::string directory = ModuleDirectory();
    g_iniPath = directory.empty() ? std::string() : directory + "\\input.ini";
    WriteDefaultIniIfMissing(g_iniPath);
    LoadSettings();

    const uintptr_t mainModule = g_mainBase;

    g_realDirectInput8Create = (DirectInput8CreateFn)hook::PatchIat(
        mainModule, "dinput8.dll", "DirectInput8Create",
        (void*)&DirectInput8CreateDetour);
    if (!g_realDirectInput8Create) {
        Log(EE_LEVEL_WARN, "input: DirectInput8Create is not in the import table "
            "- the game will keep reading keyboard/mouse during panel or photo capture");
    } else {
        Log(EE_LEVEL_INFO, "input: DirectInput8Create hooked at %p",
            (void*)g_realDirectInput8Create);
    }

    g_realGetState = (XInputGetStateFn)hook::PatchIatOrdinal(
        mainModule, "XINPUT1_3.dll", 2, (void*)&XInputGetStateDetour);
    if (!g_realGetState) {
        Log(EE_LEVEL_WARN, "input: XInputGetState is not in the import table "
            "- the game will keep reading the gamepad during panel or photo capture");
    } else {
        Log(EE_LEVEL_INFO, "input: XInputGetState hooked at %p; panel chord L3+R3 "
            "hidden, debug camera on LB+RB (synthesised L3+R3 chord)",
            (void*)g_realGetState);
    }

    /* Raw mouse camera hook installer (Wave 3, F-356); the Raw Input listener
       is attached lazily to the game window on the first UI cache update. */
    HANDLE rawHooks = CreateThread(NULL, 0, &RawMouseHookThread, NULL, 0, NULL);
    if (rawHooks) {
        CloseHandle(rawHooks);
    }
    HANDLE kbmHooks = CreateThread(NULL, 0, &KbmLowLevelHookThread, NULL, 0, NULL);
    if (kbmHooks) {
        CloseHandle(kbmHooks);
    }

    return 1;
}
