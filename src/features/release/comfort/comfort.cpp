/* ---------------------------------------------------------------------------
   Enslaved Enhanced - motion and visual comfort (Wave 2, F-354)

   Owns EnslavedEnhanced\plugins\comfort.ini ([Comfort]) and applies:
     - ScreenShakePercent (0-100): scales every live NTCam_DecoratorNoise
       decorator's m_finalAmount to m_amount * percent/100. All scripted and
       combat camera shakes (combat hits, Kismet noise, anim-notify noise)
       run through NTCam_DecoratorNoise.updateDecoration, which is linear in
       m_finalAmount; 0 removes the shake, 100 writes nothing.
     - CameraBobPercent (0-100): scales the walking/running camera sway
       amplitudes (m_noiseHorizontal / Vertical / Roll) on the live chase
       camera's NTCam_SettingsChase object. The noise phase/frequency is
       untouched; 100 writes nothing.
     - SpeedFovPercent (0-100): moves the live chase camera's speed-FOV
       target (m_speedFoVNewValue) toward m_BaseFieldOfView (the authored
       sprint/boost widening); base FOV and cutscene zooms are untouched;
       100 writes nothing.
     - FlashingReduction (0/1): zeroes the pain/damage full-screen overlay
       scalars (painOpacity, damageOpacity, overlapAmount,
       sceneCenter_shifting) by intercepting MaterialInstanceConstant::
       SetScalarParameterValue on the shared vtable slot. Those scalars,
       written every frame by MKHealthOverlay.UpdateActive, drive the
       pulsing mi_painDamage hit/pain overlay; 0 leaves the vtable alone.
     - ColourblindPreset (0 off, 1 deuteranopia, 2 protanopia, 3 tritanopia):
       read by display.asi through EEComfortGetColourblindPreset() to run the
       D3D10 HUD/holo overlay composite through a luma-preserving hue
       rotation shader.

   Neutral defaults (100 / 100 / 100 / 0 / 0) write nothing and leave the
   stock look untouched. A worker thread polls comfort.ini (~200 ms) and
   applies the live values; camera values are refreshed every ~25 ms. The
   project's other plugins already read game objects from a poll thread
   (input.asi does the same); all memory accesses are guarded.
   --------------------------------------------------------------------------- */
#include <windows.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <wchar.h>
#include <string>

#include "core/hook.h"
#include "include/eeloader_api.h"

namespace {

const EELoaderApi* g_api = NULL;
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

const char* kDefaultIni =
    "; Motion and visual comfort (accessibility) - neutral defaults leave the stock look.\r\n"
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

/* ---- settings -------------------------------------------------------------- */

struct ComfortSettings {
    int enabled;
    int screenShakePercent;
    int cameraBobPercent;
    int speedFovPercent;
    int flashingReduction;
    int colourblindPreset;
};

ComfortSettings g_settings = { 1, 100, 100, 100, 0, 0 };
volatile LONG g_colourblindPreset = 0;   /* read by display.asi */
volatile LONG g_flashingReduction = 0;   /* read by the MI scalar detour */

int ClampInt(int value, int low, int high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

int ReadIniInt(const char* key, int fallback) {
    const char* ini = g_iniPath.empty() ? NULL : g_iniPath.c_str();
    return GetPrivateProfileIntA("Comfort", key, fallback, ini);
}

void LoadSettings() {
    ComfortSettings parsed;
    parsed.enabled = ReadIniInt("Enabled", 1) != 0 ? 1 : 0;
    parsed.screenShakePercent =
        ClampInt(ReadIniInt("ScreenShakePercent", 100), 0, 100);
    parsed.cameraBobPercent =
        ClampInt(ReadIniInt("CameraBobPercent", 100), 0, 100);
    parsed.speedFovPercent =
        ClampInt(ReadIniInt("SpeedFovPercent", 100), 0, 100);
    parsed.flashingReduction = ReadIniInt("FlashingReduction", 0) != 0 ? 1 : 0;
    parsed.colourblindPreset =
        ClampInt(ReadIniInt("ColourblindPreset", 0), 0, 3);
    g_settings = parsed;
    InterlockedExchange(&g_colourblindPreset,
                        g_settings.enabled ? g_settings.colourblindPreset : 0);
    InterlockedExchange(&g_flashingReduction,
                        g_settings.enabled ? g_settings.flashingReduction : 0);
}

/* ---- process memory helpers ------------------------------------------------ */

const uintptr_t kRvaGNames = 0x0202B954u;
const uintptr_t kRvaGObjObjects = 0x0202B984u;
const uintptr_t kRvaFNameCtor = 0x001B2060u;

bool ReadablePointer(const void* pointer) {
    if (!pointer) return false;
    MEMORY_BASIC_INFORMATION info;
    if (VirtualQuery(pointer, &info, sizeof(info)) == 0) return false;
    return info.State == MEM_COMMIT &&
           (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0;
}

uintptr_t MainBase() {
    return (uintptr_t)GetModuleHandleA(NULL);
}

bool ReadObjectNameFast(const void* object, char* out, size_t outSize) {
    if (!object || !out || outSize < 2) return false;
    const uintptr_t base = MainBase();
    if (!base) return false;
    bool ok = false;
    __try {
        const unsigned index =
            *(const unsigned*)((const unsigned char*)object + 0x28);
        const unsigned char* table = (const unsigned char*)(base + kRvaGNames);
        const unsigned char* entries = *(const unsigned char* const*)table;
        const unsigned count = *(const unsigned*)(table + 4);
        if (entries && index < count) {
            const unsigned char* entry =
                *(const unsigned char* const*)(entries + index * 4);
            if (entry && ReadablePointer(entry)) {
                const char* text = (const char*)(entry + 0x10);
                size_t n = 0;
                while (n + 1 < outSize) {
                    const char c = text[n];
                    if (c == '\0') break;
                    out[n++] = c;
                }
                out[n] = '\0';
                ok = n > 0;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    if (!ok && outSize > 0) out[0] = '\0';
    return ok;
}

bool ObjectNameIs(const void* object, const char* name) {
    char buffer[96];
    return ReadObjectNameFast(object, buffer, sizeof(buffer)) &&
           strcmp(buffer, name) == 0;
}

bool ClassNameIs(const void* object, const char* className) {
    if (!object) return false;
    const void* cls = *(const void* const*)((const unsigned char*)object + 0x30);
    return cls && ReadablePointer(cls) && ObjectNameIs(cls, className);
}

/* Finds the UClass object with the given object name (class name "Class"). */
void* FindClass(const char* name) {
    const uintptr_t base = MainBase();
    if (!base) return NULL;
    void** objects = NULL;
    unsigned count = 0;
    __try {
        const unsigned char* table = (const unsigned char*)(base + kRvaGObjObjects);
        objects = *(void***)table;
        count = *(const unsigned*)(table + 4);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return NULL;
    }
    if (!objects || count == 0 || count > 2000000u) return NULL;
    for (unsigned i = 0; i < count; ++i) {
        void* obj = NULL;
        __try {
            obj = objects[i];
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            break;
        }
        if (!obj || !ReadablePointer(obj)) continue;
        if (!ObjectNameIs(obj, name)) continue;
        char clsName[64];
        void* cls = NULL;
        __try {
            cls = *(void* const*)((const unsigned char*)obj + 0x30);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            continue;
        }
        if (cls && ReadablePointer(cls) &&
            ReadObjectNameFast(cls, clsName, sizeof(clsName)) &&
            strcmp(clsName, "Class") == 0) {
            return obj;
        }
    }
    return NULL;
}

/* Finds a live instance of the class: same class pointer, not the CDO. */
void* FindInstanceOfClass(void* classObj) {
    if (!classObj) return NULL;
    const uintptr_t base = MainBase();
    if (!base) return NULL;
    void** objects = NULL;
    unsigned count = 0;
    __try {
        const unsigned char* table = (const unsigned char*)(base + kRvaGObjObjects);
        objects = *(void***)table;
        count = *(const unsigned*)(table + 4);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return NULL;
    }
    if (!objects || count == 0 || count > 2000000u) return NULL;
    for (unsigned i = 0; i < count; ++i) {
        void* obj = NULL;
        __try {
            obj = objects[i];
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            break;
        }
        if (!obj || !ReadablePointer(obj)) continue;
        void* cls = NULL;
        __try {
            cls = *(void* const*)((const unsigned char*)obj + 0x30);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            continue;
        }
        if (cls != classObj) continue;
        char name[96];
        if (!ReadObjectNameFast(obj, name, sizeof(name))) continue;
        if (strncmp(name, "Default__", 9) == 0) continue;
        return obj;
    }
    return NULL;
}

/* Property offset from the UClass field chain (UProperty::Offset at +0x74). */
int FindPropertyOffset(void* cls, const char* propName) {
    void* cur = cls;
    for (int depth = 0; cur && depth < 16; ++depth) {
        if (!ReadablePointer(cur)) break;
        void* field = NULL;
        __try {
            field = *(void* const*)((const unsigned char*)cur + 0x48);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            break;
        }
        for (int index = 0; field && index < 8192; ++index) {
            if (!ReadablePointer(field)) break;
            char fname[96];
            if (ReadObjectNameFast(field, fname, sizeof(fname)) &&
                strcmp(fname, propName) == 0) {
                __try {
                    return (int)*(const unsigned*)((const unsigned char*)field + 0x74);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    return -1;
                }
            }
            void* next = NULL;
            __try {
                next = *(void* const*)((const unsigned char*)field + 0x3C);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                break;
            }
            field = next;
        }
        __try {
            cur = *(void* const*)((const unsigned char*)cur + 0x38);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            break;
        }
    }
    return -1;
}

/* ---- camera instances and property offsets -------------------------------- */

struct CameraContext {
    void* controllerClass;
    void* chaseClass;
    void* noiseClass;
    void* micClass;
    void* controllerInstance;
    void* chaseInstance;
    bool offsetsTried;
    bool offsetsOk;
    int ccDecorators;
    int noiseAmount;
    int noiseFinalAmount;
    int chaseSettings;
    int setBaseFov;
    int setNoiseH;
    int setNoiseV;
    int setNoiseR;
    int setSpeedNew;
    DWORD lastResolveTick;
};

CameraContext g_cam;

DWORD g_lastClassScanTick = 0;

bool ResolveCameraClasses() {
    if (g_cam.controllerClass && g_cam.chaseClass && g_cam.noiseClass &&
        g_cam.offsetsTried) {
        return g_cam.offsetsOk;
    }
    const DWORD now = GetTickCount();
    if (g_lastClassScanTick != 0 && now - g_lastClassScanTick < 500) {
        return false;
    }
    g_lastClassScanTick = now;
    if (!g_cam.controllerClass) {
        g_cam.controllerClass = FindClass("MKCam_CameraController");
    }
    if (!g_cam.chaseClass) {
        g_cam.chaseClass = FindClass("MKCam_Chase");
    }
    if (!g_cam.noiseClass) {
        g_cam.noiseClass = FindClass("NTCam_DecoratorNoise");
    }
    if (!g_cam.micClass) {
        g_cam.micClass = FindClass("MaterialInstanceConstant");
    }
    if (!g_cam.controllerClass || !g_cam.chaseClass || !g_cam.noiseClass) {
        return false;
    }
    if (!g_cam.offsetsTried) {
        g_cam.offsetsTried = true;
        g_cam.ccDecorators =
            FindPropertyOffset(g_cam.controllerClass, "m_dynamicDecorators");
        g_cam.noiseAmount = FindPropertyOffset(g_cam.noiseClass, "m_amount");
        g_cam.noiseFinalAmount =
            FindPropertyOffset(g_cam.noiseClass, "m_finalAmount");
        g_cam.chaseSettings = FindPropertyOffset(g_cam.chaseClass, "m_settings");
        g_cam.setBaseFov =
            FindPropertyOffset(g_cam.chaseClass, "m_BaseFieldOfView");
        if (g_cam.setBaseFov < 0 && g_cam.chaseClass) {
            /* m_BaseFieldOfView lives on the settings object (same class as
               m_settings' target); resolved lazily below from the settings
               object's class if needed. */
        }
        g_cam.setNoiseH =
            FindPropertyOffset(g_cam.chaseClass, "m_noiseHorizontal");
        g_cam.setNoiseV =
            FindPropertyOffset(g_cam.chaseClass, "m_noiseVertical");
        g_cam.setNoiseR =
            FindPropertyOffset(g_cam.chaseClass, "m_noiseRoll");
        g_cam.setSpeedNew =
            FindPropertyOffset(g_cam.chaseClass, "m_speedFoVNewValue");
        g_cam.offsetsOk = (g_cam.ccDecorators >= 0x20 && g_cam.ccDecorators < 0x2000 &&
                           g_cam.noiseAmount >= 0x40 && g_cam.noiseAmount < 0x800 &&
                           g_cam.noiseFinalAmount >= 0x40 &&
                           g_cam.noiseFinalAmount < 0x800 &&
                           g_cam.chaseSettings >= 0x40 &&
                           g_cam.chaseSettings < 0x800);
        Log(EE_LEVEL_INFO, "comfort: camera offsets decorators=0x%X amount=0x%X "
            "final=0x%X settings=0x%X baseFov=%d noise=%d/%d/%d speedNew=%d",
            g_cam.ccDecorators, g_cam.noiseAmount, g_cam.noiseFinalAmount,
            g_cam.chaseSettings, g_cam.setBaseFov, g_cam.setNoiseH,
            g_cam.setNoiseV, g_cam.setNoiseR, g_cam.setSpeedNew);
    }
    return g_cam.offsetsOk;
}

void RefreshCameraInstances() {
    const DWORD now = GetTickCount();
    if (now - g_cam.lastResolveTick < 400) {
        return;
    }
    g_cam.lastResolveTick = now;
    bool controllerOk = g_cam.controllerInstance &&
        ClassNameIs(g_cam.controllerInstance, "MKCam_CameraController");
    if (!controllerOk) {
        g_cam.controllerInstance = FindInstanceOfClass(g_cam.controllerClass);
        if (g_cam.controllerInstance) {
            Log(EE_LEVEL_INFO, "comfort: camera controller instance %08X",
                (unsigned)(uintptr_t)g_cam.controllerInstance);
        }
    }
    bool chaseOk = g_cam.chaseInstance &&
        ClassNameIs(g_cam.chaseInstance, "MKCam_Chase");
    if (!chaseOk) {
        g_cam.chaseInstance = FindInstanceOfClass(g_cam.chaseClass);
        if (g_cam.chaseInstance) {
            Log(EE_LEVEL_INFO, "comfort: chase camera instance %08X",
                (unsigned)(uintptr_t)g_cam.chaseInstance);
        }
    }
}

/* Authored values per NTCam_SettingsChase object (the chase's transient
   settings copy is rewritten on context changes, so we re-read the authored
   values whenever the current value differs from what we last wrote). */
struct SettingsAuthored {
    void* ptr;
    bool hasSpeed;
    float authoredSpeedNew;
    float lastWrittenSpeedNew;
    bool hasH;
    float authoredH;
    float lastWrittenH;
    bool hasV;
    float authoredV;
    float lastWrittenV;
    bool hasR;
    float authoredR;
    float lastWrittenR;
};

const int kMaxSettings = 6;
SettingsAuthored g_settingsCache[kMaxSettings];
int g_settingsCacheCount = 0;
int g_appliedShakePct = 100;
int g_appliedBobPct = 100;
int g_appliedFovPct = 100;
int g_offsetsSettingsDone = 0;
int g_noiseHorizAmpOffset = 4;   /* NoiseData.amplitude is the 2nd float */

float ReadFloatSafe(const void* address, bool* ok) {
    float value = 0.0f;
    __try {
        value = *(const float*)address;
        *ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *ok = false;
    }
    return value;
}

void WriteFloatSafe(void* address, float value) {
    __try {
        *(float*)address = value;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

SettingsAuthored* FindSettingsEntry(void* settings) {
    for (int i = 0; i < g_settingsCacheCount; ++i) {
        if (g_settingsCache[i].ptr == settings) return &g_settingsCache[i];
    }
    if (g_settingsCacheCount >= kMaxSettings) {
        return &g_settingsCache[0];
    }
    SettingsAuthored* entry = &g_settingsCache[g_settingsCacheCount++];
    memset(entry, 0, sizeof(*entry));
    entry->ptr = settings;
    return entry;
}

void ApplyCameraMotion() {
    const int shakePct = g_settings.enabled ? g_settings.screenShakePercent : 100;
    const int bobPct = g_settings.enabled ? g_settings.cameraBobPercent : 100;
    const int fovPct = g_settings.enabled ? g_settings.speedFovPercent : 100;
    const bool wantShake = shakePct != 100;
    const bool wantBob = bobPct != 100;
    const bool wantFov = fovPct != 100;
    const bool restoring = (!wantShake && g_appliedShakePct != 100) ||
                           (!wantBob && g_appliedBobPct != 100) ||
                           (!wantFov && g_appliedFovPct != 100);
    if (!wantShake && !wantBob && !wantFov && !restoring) {
        return;
    }
    if (!ResolveCameraClasses()) {
        return;
    }
    RefreshCameraInstances();

    /* Screen shake: NTCam_DecoratorNoise.m_finalAmount = m_amount * scale. */
    if ((wantShake || g_appliedShakePct != 100) && g_cam.controllerInstance) {
        const float scale = (float)shakePct / 100.0f;
        __try {
            unsigned char* cc = (unsigned char*)g_cam.controllerInstance;
            void** data = *(void***)(cc + g_cam.ccDecorators);
            const int num = *(const int*)(cc + g_cam.ccDecorators + 4);
            const int max = *(const int*)(cc + g_cam.ccDecorators + 8);
            if (data && num > 0 && num <= 32 && max >= num && max <= 64) {
                for (int i = 0; i < num; ++i) {
                    void* dec = data[i];
                    if (!dec || !ReadablePointer(dec)) continue;
                    void* cls = *(void* const*)((const unsigned char*)dec + 0x30);
                    if (cls != g_cam.noiseClass) continue;
                    unsigned char* d = (unsigned char*)dec;
                    float amount = 0.0f, finalAmount = 0.0f;
                    __try {
                        amount = *(const float*)(d + g_cam.noiseAmount);
                        finalAmount = *(const float*)(d + g_cam.noiseFinalAmount);
                    } __except (EXCEPTION_EXECUTE_HANDLER) {
                        continue;
                    }
                    const float target = amount * scale;
                    if (fabsf(finalAmount - target) > 0.0005f) {
                        *(float*)(d + g_cam.noiseFinalAmount) = target;
                        static int shakeLogs = 0;
                        if (shakeLogs < 6) {
                            ++shakeLogs;
                            Log(EE_LEVEL_INFO, "comfort: shake decorator %08X "
                                "amount %.3f -> final %.3f (ScreenShake %d%%)",
                                (unsigned)(uintptr_t)dec, amount, target, shakePct);
                        }
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    /* Camera bob + speed FOV on the chase camera's live settings object. */
    if ((wantBob || wantFov || restoring) && g_cam.chaseInstance) {
        void* settings = NULL;
        __try {
            settings = *(void* const*)((const unsigned char*)g_cam.chaseInstance +
                                       g_cam.chaseSettings);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            settings = NULL;
        }
        if (settings && ReadablePointer(settings)) {
            if (!g_offsetsSettingsDone) {
                g_offsetsSettingsDone = 1;
                void* cls = *(void* const*)((const unsigned char*)settings + 0x30);
                int baseFov = FindPropertyOffset(cls, "m_BaseFieldOfView");
                int noiseH = FindPropertyOffset(cls, "m_noiseHorizontal");
                int noiseV = FindPropertyOffset(cls, "m_noiseVertical");
                int noiseR = FindPropertyOffset(cls, "m_noiseRoll");
                int speedNew = FindPropertyOffset(cls, "m_speedFoVNewValue");
                if (baseFov >= 0) g_cam.setBaseFov = baseFov;
                if (noiseH >= 0) g_cam.setNoiseH = noiseH;
                if (noiseV >= 0) g_cam.setNoiseV = noiseV;
                if (noiseR >= 0) g_cam.setNoiseR = noiseR;
                if (speedNew >= 0) g_cam.setSpeedNew = speedNew;
                Log(EE_LEVEL_INFO, "comfort: settings offsets baseFov=0x%X "
                    "noise=%X/%X/%X speedNew=0x%X", g_cam.setBaseFov,
                    g_cam.setNoiseH, g_cam.setNoiseV, g_cam.setNoiseR,
                    g_cam.setSpeedNew);
            }
            unsigned char* st = (unsigned char*)settings;
            SettingsAuthored* entry = FindSettingsEntry(settings);

            /* Speed FOV target: base + (authoredNew - base) * fovScale. */
            if ((wantFov || (g_appliedFovPct != 100 && !wantFov)) &&
                g_cam.setSpeedNew >= 0 && g_cam.setBaseFov >= 0) {
                bool okNew = false, okBase = false;
                const float curNew = ReadFloatSafe(st + g_cam.setSpeedNew, &okNew);
                const float base = ReadFloatSafe(st + g_cam.setBaseFov, &okBase);
                if (okNew && okBase) {
                    if (!entry->hasSpeed ||
                        fabsf(curNew - entry->lastWrittenSpeedNew) > 0.002f) {
                        entry->authoredSpeedNew = curNew;
                        entry->hasSpeed = true;
                    }
                    const float scale = (float)fovPct / 100.0f;
                    float target = base +
                        (entry->authoredSpeedNew - base) * scale;
                    if (target < base) target = base;
                    if (fabsf(curNew - target) > 0.002f) {
                        WriteFloatSafe(st + g_cam.setSpeedNew, target);
                    }
                    entry->lastWrittenSpeedNew = target;
                }
            }

            if ((wantBob || (g_appliedBobPct != 100 && !wantBob)) &&
                g_cam.setNoiseH >= 0 && g_cam.setNoiseV >= 0 &&
                g_cam.setNoiseR >= 0) {
                const float scale = (float)bobPct / 100.0f;
                int offs[3] = { g_cam.setNoiseH, g_cam.setNoiseV, g_cam.setNoiseR };
                for (int k = 0; k < 3; ++k) {
                    unsigned char* field = st + offs[k] + g_noiseHorizAmpOffset;
                    bool ok = false;
                    const float cur = ReadFloatSafe(field, &ok);
                    if (!ok) continue;
                    bool* hasPtr = k == 0 ? &entry->hasH : (k == 1 ? &entry->hasV : &entry->hasR);
                    float* authPtr = k == 0 ? &entry->authoredH : (k == 1 ? &entry->authoredV : &entry->authoredR);
                    float* lastPtr = k == 0 ? &entry->lastWrittenH : (k == 1 ? &entry->lastWrittenV : &entry->lastWrittenR);
                    if (!*hasPtr || fabsf(cur - *lastPtr) > 0.002f) {
                        *authPtr = cur;
                        *hasPtr = true;
                    }
                    const float target = *authPtr * scale;
                    if (fabsf(cur - target) > 0.002f) {
                        WriteFloatSafe(field, target);
                    }
                    *lastPtr = target;
                }
            }
        }
    }

    if (shakePct != g_appliedShakePct || bobPct != g_appliedBobPct ||
        fovPct != g_appliedFovPct) {
        g_appliedShakePct = shakePct;
        g_appliedBobPct = bobPct;
        g_appliedFovPct = fovPct;
        Log(EE_LEVEL_INFO, "comfort: applied ScreenShake=%d%% CameraBob=%d%% "
            "SpeedFov=%d%%", shakePct, bobPct, fovPct);
    }
}

/* ---- flashing reduction: MaterialInstanceConstant scalar detour ----------- */

struct ScalarName {
    int index;
    int number;
};

typedef void (__fastcall *SetScalarFn)(void* self, void* edx, ScalarName name,
                                       float value);
SetScalarFn g_realSetScalar = NULL;
bool g_micVtableTried = false;
bool g_micVtablePatched = false;
ScalarName g_flashNames[4];
int g_flashNameCount = 0;
bool g_flashNamesTried = false;
int g_flashLogCount = 0;
const char* g_flashLabels[4] = { "painOpacity", "damageOpacity",
                                 "overlapAmount", "sceneCenter_shifting" };

int g_flashNameIndex[4] = { -1, -1, -1, -1 };

void ResolveFlashNames() {
    if (g_flashNamesTried) return;
    g_flashNamesTried = true;
    const uintptr_t base = MainBase();
    if (!base) return;
    /* Read-only GNames lookup (no FName constructor call from this thread). */
    const unsigned char* table = (const unsigned char*)(base + kRvaGNames);
    const unsigned char* entries = NULL;
    unsigned count = 0;
    __try {
        entries = *(const unsigned char* const*)table;
        count = *(const unsigned*)(table + 4);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (!entries || count == 0 || count > 500000u) return;
    for (unsigned i = 1; i < count; ++i) {
        const unsigned char* entry = NULL;
        __try {
            entry = *(const unsigned char* const*)(entries + i * 4);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            continue;
        }
        if (!entry || !ReadablePointer(entry)) continue;
        const char* text = (const char*)(entry + 0x10);
        char buffer[64];
        size_t n = 0;
        __try {
            while (n + 1 < sizeof(buffer)) {
                const char c = text[n];
                if (c == '\0') break;
                buffer[n++] = c;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            continue;
        }
        buffer[n] = '\0';
        for (int k = 0; k < 4; ++k) {
            if (g_flashNameIndex[k] < 0 && _stricmp(buffer, g_flashLabels[k]) == 0) {
                g_flashNameIndex[k] = (int)i;
                g_flashNames[k].index = (int)i;
                g_flashNames[k].number = 0;
                ++g_flashNameCount;
            }
        }
        if (g_flashNameCount >= 4) break;
    }
    Log(EE_LEVEL_INFO, "comfort: flashing reduction matched %d scalar names "
        "(%d,%d,%d,%d)", g_flashNameCount, g_flashNameIndex[0],
        g_flashNameIndex[1], g_flashNameIndex[2], g_flashNameIndex[3]);
}

void __fastcall SetScalarDetour(void* self, void* edx, ScalarName name,
                                float value) {
    if (g_flashingReduction) {
        for (int i = 0; i < 4; ++i) {
            if (g_flashNameIndex[i] >= 0 && name.index == g_flashNameIndex[i] &&
                name.number == 0) {
                if (value != 0.0f && g_flashLogCount < 12) {
                    ++g_flashLogCount;
                    Log(EE_LEVEL_INFO, "comfort: flashing reduction zeroed %s "
                        "(was %.3f)", g_flashLabels[i], value);
                }
                value = 0.0f;
                break;
            }
        }
    }
    if (g_realSetScalar) {
        g_realSetScalar(self, edx, name, value);
    }
}

void InstallFlashingHook() {
    if (g_micVtablePatched || g_micVtableTried) return;
    if (!g_cam.micClass) {
        g_cam.micClass = FindClass("MaterialInstanceConstant");
        if (!g_cam.micClass) return;
    }
    g_micVtableTried = true;
    void* mic = FindInstanceOfClass(g_cam.micClass);
    void** vt = NULL;
    if (mic) {
        __try {
            vt = *(void***)mic;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            vt = NULL;
        }
    }
    if (!vt) {
        g_micVtableTried = false;
        return;
    }
    ResolveFlashNames();
    SetScalarFn previous =
        (SetScalarFn)hook::PatchVtable(vt, 0x1D4 / 4, (void*)&SetScalarDetour);
    if (previous) {
        g_realSetScalar = previous;
        g_micVtablePatched = true;
        Log(EE_LEVEL_INFO, "comfort: MaterialInstanceConstant::"
            "SetScalarParameterValue hooked (vtable %08X slot 0x1D4)",
            (unsigned)(uintptr_t)vt);
    }
}

/* ---- settings file watcher thread ------------------------------------------ */

struct FileStamp {
    DWORD size;
    DWORD writeLow;
    DWORD writeHigh;
    bool valid;
};

FileStamp ReadFileStamp(const std::string& path) {
    FileStamp stamp;
    stamp.size = 0;
    stamp.writeLow = 0;
    stamp.writeHigh = 0;
    stamp.valid = false;
    if (path.empty()) return stamp;
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &data)) {
        stamp.size = data.nFileSizeLow;
        stamp.writeLow = data.ftLastWriteTime.dwLowDateTime;
        stamp.writeHigh = data.ftLastWriteTime.dwHighDateTime;
        stamp.valid = true;
    }
    return stamp;
}

bool SameStamp(const FileStamp& a, const FileStamp& b) {
    return a.valid == b.valid && a.size == b.size &&
           a.writeLow == b.writeLow && a.writeHigh == b.writeHigh;
}

DWORD g_workerStartTick = 0;

DWORD WINAPI WatcherThread(void* parameter) {
    (void)parameter;
    FileStamp last = ReadFileStamp(g_iniPath);
    DWORD lastFilePoll = 0;
    /* Let the engine finish booting before reading GObjects / hooking
       engine vtables from this thread. */
    while (GetTickCount() - g_workerStartTick < 8000) {
        Sleep(50);
    }
    for (;;) {
        Sleep(15);
        const DWORD tick = GetTickCount();
        if (tick - lastFilePoll >= 200) {
            lastFilePoll = tick;
            const FileStamp now = ReadFileStamp(g_iniPath);
            if (now.valid && !SameStamp(now, last)) {
                last = now;
                LoadSettings();
                Log(EE_LEVEL_INFO, "comfort: settings reloaded - ScreenShake=%d%% "
                    "CameraBob=%d%% SpeedFov=%d%% FlashingReduction=%d "
                    "ColourblindPreset=%d", g_settings.enabled ? g_settings.screenShakePercent : 100,
                    g_settings.enabled ? g_settings.cameraBobPercent : 100,
                    g_settings.enabled ? g_settings.speedFovPercent : 100,
                    g_settings.enabled ? g_settings.flashingReduction : 0,
                    g_settings.enabled ? g_settings.colourblindPreset : 0);
            }
        }
        ApplyCameraMotion();
        if (!g_micVtablePatched && g_settings.enabled &&
            g_settings.flashingReduction) {
            static DWORD lastHookTry = 0;
            if (tick - lastHookTry >= 250) {
                lastHookTry = tick;
                InstallFlashingHook();
            }
        }
    }
    return 0;
}

} // namespace

extern "C" __declspec(dllexport) unsigned __cdecl EEComfortGetColourblindPreset(void) {
    return (unsigned)InterlockedCompareExchange(&g_colourblindPreset, 0, 0);
}

extern "C" __declspec(dllexport) int __cdecl EEPluginInitialize(const EELoaderApi* api) {
    if (!api || api->version < EE_LOADER_API_VERSION) {
        return 0;
    }
    g_api = api;

    const std::string directory = ModuleDirectory();
    g_iniPath = directory.empty() ? std::string() : directory + "\\comfort.ini";
    WriteDefaultIniIfMissing(g_iniPath);
    LoadSettings();
    memset(&g_cam, 0, sizeof(g_cam));
    g_workerStartTick = GetTickCount();

    HANDLE thread = CreateThread(NULL, 0, &WatcherThread, NULL, 0, NULL);
    if (thread) {
        CloseHandle(thread);
    }

    Log(EE_LEVEL_INFO, "comfort: ready - ScreenShake=%d%% CameraBob=%d%% "
        "SpeedFov=%d%% FlashingReduction=%d ColourblindPreset=%d%s",
        g_settings.enabled ? g_settings.screenShakePercent : 100,
        g_settings.enabled ? g_settings.cameraBobPercent : 100,
        g_settings.enabled ? g_settings.speedFovPercent : 100,
        g_settings.enabled ? g_settings.flashingReduction : 0,
        g_settings.enabled ? g_settings.colourblindPreset : 0,
        g_settings.enabled ? "" : " (disabled)");
    return 1;
}
