/* ---------------------------------------------------------------------------
   Enslaved Enhanced - shared input hub
   ---------------------------------------------------------------------------
   The game reads its controller through XInput (ordinal 2 of XINPUT1_3.dll)
   and keyboard/mouse through DirectInput 8. This plugin is the single owner
   of the detours on both: the F10 panel and Photo Mode ask it to neutralise
   input while they own the device, and later Phase 3 features (hotswap,
   mouse-in-menus, deadzones, inversion, rebinding) transform the stream here
   instead of adding more hooks.

   While any block is active the game sees a neutral pad (fake packet number)
   and empty DirectInput state/data. ImGui polls its own xinput1_4 handle, so
   the panel keeps reading the real controller.

   The panel chord (LB + RB) is hidden from the game whenever both bumpers are
   held together so opening the panel cannot trigger an action underneath it.
   The debug camera chord (L3 + R3) is deliberately NOT touched: it reaches
   the game again (F10 moved to LB + RB in Phase 3).
   --------------------------------------------------------------------------- */
#include <windows.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <xinput.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include "core/hook.h"
#include "include/eeloader_api.h"
#include "include/ee_input.h"

namespace {

const EELoaderApi* g_api = NULL;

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

/* ---- XInput --------------------------------------------------------------- */
typedef DWORD (WINAPI* XInputGetStateFn)(DWORD, XINPUT_STATE*);
XInputGetStateFn g_realGetState = NULL;
volatile LONG g_fakeXInputPacket = 0;

DWORD WINAPI XInputGetStateDetour(DWORD index, XINPUT_STATE* state) {
    if (!g_realGetState) {
        return ERROR_DEVICE_NOT_CONNECTED;
    }
    const DWORD result = g_realGetState(index, state);
    if (result == ERROR_SUCCESS && state) {
        if (g_blockMask != 0) {
            memset(&state->Gamepad, 0, sizeof(state->Gamepad));
            state->dwPacketNumber = (DWORD)InterlockedIncrement(&g_fakeXInputPacket);
        } else if ((state->Gamepad.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) &&
                   (state->Gamepad.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER)) {
            /* Hide the F10 panel chord (LB + RB) only. L3 + R3 (debug camera)
               passes through unchanged. */
            state->Gamepad.wButtons &=
                (WORD)~(XINPUT_GAMEPAD_LEFT_SHOULDER |
                        XINPUT_GAMEPAD_RIGHT_SHOULDER);
        }
    }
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
            Log(EE_LEVEL_INFO, "input: the game is polling the mouse device");
        }
        return;
    }

    Log(EE_LEVEL_INFO, "input: DirectInput device %08X polled, state size %u "
        "(capabilities unavailable)", (unsigned)(uintptr_t)device,
        (unsigned)stateSize);
    if (stateSize == 20) {
        Log(EE_LEVEL_INFO, "input: the game is polling the mouse device");
    }
}

HRESULT STDMETHODCALLTYPE GetDeviceStateDetour(IDirectInputDevice8A* self,
                                               DWORD size, LPVOID data) {
    if (!g_realGetDeviceState) {
        return DIERR_NOTINITIALIZED;
    }
    NoteDevicePoll(self, size);
    HRESULT result = g_realGetDeviceState(self, size, data);
    if (g_blockMask != 0 && SUCCEEDED(result) && data) {
        memset(data, 0, size);   /* nothing pressed, camera still */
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
    HRESULT result = g_realGetDeviceData(self, size, data, count, flags);
    if (g_blockMask != 0 && SUCCEEDED(result) && count) {
        *count = 0;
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

extern "C" __declspec(dllexport) int __cdecl EEPluginInitialize(
    const EELoaderApi* api) {
    if (!api || api->version < EE_LOADER_API_VERSION) {
        return 0;
    }
    g_api = api;

    const uintptr_t mainModule = (uintptr_t)GetModuleHandleA(NULL);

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
        Log(EE_LEVEL_INFO, "input: XInputGetState hooked at %p; F10 chord LB+RB "
            "hidden from the game, L3+R3 passes through to the debug camera",
            (void*)g_realGetState);
    }

    return 1;
}
