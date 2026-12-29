/* ---------------------------------------------------------------------------
   Enslaved Enhanced - audio accessibility (Wave 2, F-353)

   What the audio engine actually offers (live spike, see FINDINGS F-353):
     - The game runs NTEngine.WwiseAudioDevice (Wwise 2009 statically linked in
       Enslaved.exe; 203 AK exports; output through DirectSound).
     - The Wwise project exposes exactly two global user RTPCs:
       user_SFX_volume and user_MUSIC_volume (0..100), wired to the two
       top-level buses under the Master bus: the SFX subtree (everything
       non-music: effects, ambience, UI, dialogue/voice) and the Music subtree.
       The game's own Audio Options call NTGlobal.Audio_SetSFXVolume /
       Audio_SetMusicVolume, which set those RTPCs and also write the Bink
       movie volumes.
     - There is no separate voice/dialogue bus volume and no callable bus
       volume API in this Wwise build (PostEvent has no volume argument), so
       dialogue follows the Effects (SFX) slider just as it does in the game's
       own options.  No fake Voice slider is exposed; FINDINGS F-353 records
       the options.

   What this plugin does:
     - SFX and Music sliders map directly onto the two Wwise RTPCs (same 0..100
       scale as the game's sliders) and the Bink movie volume fields, only
       when the user moves a slider away from 100.  Neutral defaults leave the
       engine completely untouched (the game's own Audio Options stay master).
     - Master and optional mono downmix are applied to the mixed PCM in the
       DirectSound output buffers: the plugin hooks DirectSoundCreate8 (the
       game's ordinal-11 DSOUND import) at the IAT, swaps
       IDirectSound8::CreateSoundBuffer, then swaps IDirectSoundBuffer::Unlock
       to process the region the audio engine has just filled, before
       DirectSound queues it to the device.  Channels are averaged into one
       sample per frame and written to every channel for mono downmix; Master
       scales every sample linearly.  Both are pass-through at 100 / off.

   Settings live in EnslavedEnhanced\plugins\audio.ini ([Audio]); the F10
   Audio page edits them live and this plugin picks the file up within 250 ms.
   --------------------------------------------------------------------------- */
#include <windows.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <string>

#include "core/hook.h"
#include "include/eeloader_api.h"

struct IUnknown;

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
    "; Audio accessibility - Master / SFX / Music volume and optional mono downmix.\r\n"
    "[Audio]\r\n"
    "; 1 = apply the settings below; 0 restores stock behaviour (volumes back to 100 and\r\n"
    "; no output processing).\r\n"
    "Enabled=1\r\n"
    "; 0-100. Master is a linear gain on the final mixed output (DirectSound buffers).\r\n"
    "Master=100\r\n"
    "; 0-100. Effects volume (Wwise user_SFX_volume; dialogue/voice follows this bus).\r\n"
    "Sfx=100\r\n"
    "; 0-100. Music volume (Wwise user_MUSIC_volume).\r\n"
    "Music=100\r\n"
    "; 1 = fold all output channels to mono on every channel. 0 = pass through.\r\n"
    "MonoDownmix=0\r\n";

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

struct AudioSettings {
    int enabled;
    int master;
    int sfx;
    int music;
    int mono;
};

AudioSettings g_settings = { 1, 100, 100, 100, 0 };

/* Read lock-free by the DirectSound Unlock hook (audio thread). */
volatile LONG g_dspMaster = 100;
volatile LONG g_dspMono = 0;

int ClampInt(int value, int low, int high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

int ReadIniInt(const char* section, const char* key, int fallback) {
    const char* ini = g_iniPath.empty() ? NULL : g_iniPath.c_str();
    return GetPrivateProfileIntA(section, key, fallback, ini);
}

void LoadSettings() {
    AudioSettings parsed;
    parsed.enabled = ReadIniInt("Audio", "Enabled", 1) != 0 ? 1 : 0;
    parsed.master = ClampInt(ReadIniInt("Audio", "Master", 100), 0, 100);
    parsed.sfx = ClampInt(ReadIniInt("Audio", "Sfx", 100), 0, 100);
    parsed.music = ClampInt(ReadIniInt("Audio", "Music", 100), 0, 100);
    parsed.mono = ReadIniInt("Audio", "MonoDownmix", 0) != 0 ? 1 : 0;
    g_settings = parsed;

    /* DSP globals are read lock-free by the DirectSound Unlock hook. */
    InterlockedExchange(&g_dspMaster, g_settings.enabled ? g_settings.master : 100);
    InterlockedExchange(&g_dspMono, g_settings.enabled ? g_settings.mono : 0);
}

/* ---- Wwise RTPC + Bink volumes --------------------------------------------- */

typedef int (__cdecl *SetRtpcFn)(const wchar_t* name, float value,
                                 unsigned gameObject);
typedef bool (__cdecl *IsInitFn)(void);
SetRtpcFn g_setRtpc = NULL;
IsInitFn g_wwiseIsInit = NULL;
bool g_setRtpcTried = false;

const uintptr_t kRvaBinkMovieSound = 0x02071964u;   /* pointer to the Bink sound state */

bool g_haveApplied = false;
bool g_needApply = false;
int g_lastAppliedSfx = 100;
int g_lastAppliedMusic = 100;
bool g_loggedApplyFail = false;

void ResolveWwise() {
    if (g_setRtpcTried) {
        return;
    }
    g_setRtpcTried = true;
    HMODULE mainModule = GetModuleHandleA(NULL);
    if (mainModule) {
        g_setRtpc = (SetRtpcFn)GetProcAddress(
            mainModule, "?SetRTPCValue@SoundEngine@AK@@YA?AW4AKRESULT@@PB_WMI@Z");
        g_wwiseIsInit = (IsInitFn)GetProcAddress(
            mainModule, "?IsInitialized@SoundEngine@AK@@YA_NXZ");
    }
    if (!g_setRtpc) {
        Log(EE_LEVEL_WARN, "audio: Wwise SetRTPCValue export not found - SFX/"
            "Music sliders are unavailable in this build");
    }
}

void ApplyBinkVolumes(int sfx, int music) {
    const uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
    if (!base) return;
    void* bink = NULL;
    __try {
        bink = *(void* const*)(base + kRvaBinkMovieSound);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        bink = NULL;
    }
    if (!bink) return;
    float s = (float)sfx / 100.0f;
    float m = (float)music / 100.0f;
    if (s < 0.0f) s = 0.0f;
    if (s > 1.0f) s = 1.0f;
    if (m < 0.0f) m = 0.0f;
    if (m > 1.0f) m = 1.0f;
    __try {
        *(float*)((unsigned char*)bink + 8) = s;
        *(float*)((unsigned char*)bink + 0xc) = m;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

/* Returns true when the work for the current settings has been applied. */
bool ApplyVolumesOnce() {
    const int sfx = g_settings.enabled ? g_settings.sfx : 100;
    const int music = g_settings.enabled ? g_settings.music : 100;
    ResolveWwise();
    if (!g_setRtpc) {
        return false;
    }
    /* Never call into the Wwise API before the sound engine reports itself
       initialised: the exported SetRTPCValue dereferences the engine state. */
    if (!g_wwiseIsInit || !g_wwiseIsInit()) {
        return false;
    }
    const int rSfx = g_setRtpc(L"user_sfx_volume", (float)sfx, 0);
    const int rMusic = g_setRtpc(L"user_music_volume", (float)music, 0);
    if (rSfx != 1 || rMusic != 1) {
        if (!g_loggedApplyFail) {
            g_loggedApplyFail = true;
            Log(EE_LEVEL_INFO, "audio: Wwise RTPC apply returned %d/%d "
                "(engine still initialising?); will retry", rSfx, rMusic);
        }
        return false;
    }
    g_loggedApplyFail = false;
    g_lastAppliedSfx = sfx;
    g_lastAppliedMusic = music;
    g_haveApplied = true;
    g_needApply = false;
    ApplyBinkVolumes(sfx, music);
    Log(EE_LEVEL_INFO, "audio: SFX=%d Music=%d applied (Wwise user_SFX_volume/"
        "user_MUSIC_volume, Bink movie volumes)", sfx, music);
    return true;
}

void UpdatePendingApply(bool firstLoad) {
    const int desiredSfx = g_settings.enabled ? g_settings.sfx : 100;
    const int desiredMusic = g_settings.enabled ? g_settings.music : 100;
    if (firstLoad) {
        /* Neutral defaults: never touch the engine's own volume state. */
        if (desiredSfx != 100 || desiredMusic != 100) {
            g_needApply = true;
        }
        return;
    }
    if (desiredSfx == g_lastAppliedSfx && desiredMusic == g_lastAppliedMusic &&
        !g_needApply) {
        return;
    }
    if (g_haveApplied || desiredSfx != 100 || desiredMusic != 100) {
        g_needApply = true;
    }
}

/* ---- DirectSound output DSP (Master gain + mono downmix) ------------------- */

struct BufInfo {
    void* buffer;
    int channels;
    int bits;
    int isFloat;
    int blockAlign;
    int channelMask;
};

const int kMaxBuffers = 16;
BufInfo g_buffers[kMaxBuffers];
int g_bufferCount = 0;
CRITICAL_SECTION g_bufferLock;
bool g_bufferLockReady = false;

typedef HRESULT (STDMETHODCALLTYPE *DirectSoundCreate8Fn)(const GUID*, void**, IUnknown*);
typedef HRESULT (STDMETHODCALLTYPE *CreateSoundBufferFn)(void* self, const void* desc,
                                                        void** out, IUnknown* outer);
typedef HRESULT (STDMETHODCALLTYPE *UnlockFn)(void* self, void* pv1, DWORD bytes1,
                                              void* pv2, DWORD bytes2);

DirectSoundCreate8Fn g_realDS8 = NULL;
CreateSoundBufferFn g_realCreateSB = NULL;
UnlockFn g_realUnlock = NULL;
bool g_deviceHooked = false;
bool g_hookLogged = false;
LONG g_dspHits = 0;
LONG g_dspLoggedMaster = -1;
LONG g_dspLoggedMono = -1;

bool GuidEquals(const unsigned char* a, const GUID& b) {
    return memcmp(a, &b, sizeof(GUID)) == 0;
}

HRESULT STDMETHODCALLTYPE UnlockDetour(void* self, void* pv1, DWORD bytes1,
                                       void* pv2, DWORD bytes2);

/* Per-channel weights for the mono fold.  Stereo uses a plain average; the
   standard 5.1 / 5.0 layouts keep centre (dialog) at full weight and fold
   surrounds/back at -3 dB and LFE at -6 dB, so speech stays intelligible
   instead of dropping by 1/N.  Other layouts fall back to a plain average. */
void MonoWeights(int channels, int channelMask, float* weights) {
    if (channels == 2) {
        weights[0] = 0.5f;
        weights[1] = 0.5f;
        return;
    }
    if (channels == 6 && (channelMask == 0 || channelMask == 0x3F)) {
        /* FL, FR, FC, LFE, BL, BR */
        weights[0] = 0.70710678f;
        weights[1] = 0.70710678f;
        weights[2] = 1.0f;
        weights[3] = 0.5f;
        weights[4] = 0.5f;
        weights[5] = 0.5f;
        return;
    }
    if (channels == 5 && channelMask == 0x37) {
        /* FL, FR, FC, BL, BR (5.0) */
        weights[0] = 0.70710678f;
        weights[1] = 0.70710678f;
        weights[2] = 1.0f;
        weights[3] = 0.5f;
        weights[4] = 0.5f;
        return;
    }
    const float average = 1.0f / (float)channels;
    for (int c = 0; c < channels; ++c) weights[c] = average;
}

void ProcessPcm(void* ptr, DWORD bytes, const BufInfo& info, int master, int mono) {
    if (!ptr || bytes == 0 || info.channels <= 0 || info.channels > 8 ||
        info.blockAlign <= 0) {
        return;
    }
    const float gain = (float)master / 100.0f;
    const int frames = (int)(bytes / (DWORD)info.blockAlign);
    if (frames <= 0) return;
    float weights[8] = { 0 };
    if (mono) {
        MonoWeights(info.channels, info.channelMask, weights);
    }
    if (info.bits == 16 && !info.isFloat) {
        short* samples = (short*)ptr;
        if (mono) {
            for (int f = 0; f < frames; ++f) {
                short* frame = samples + f * info.channels;
                float mix = 0.0f;
                for (int c = 0; c < info.channels; ++c) {
                    mix += (float)frame[c] * weights[c];
                }
                if (master != 100) mix *= gain;
                int value = (int)mix;
                if (value < -32768) value = -32768;
                if (value > 32767) value = 32767;
                for (int c = 0; c < info.channels; ++c) frame[c] = (short)value;
            }
        } else if (master != 100) {
            const int total = frames * info.channels;
            for (int i = 0; i < total; ++i) {
                int value = (int)((float)samples[i] * gain);
                if (value < -32768) value = -32768;
                if (value > 32767) value = 32767;
                samples[i] = (short)value;
            }
        }
    } else if (info.bits == 32 && info.isFloat) {
        float* samples = (float*)ptr;
        if (mono) {
            for (int f = 0; f < frames; ++f) {
                float* frame = samples + f * info.channels;
                float mix = 0.0f;
                for (int c = 0; c < info.channels; ++c) {
                    mix += frame[c] * weights[c];
                }
                if (master != 100) mix *= gain;
                if (mix < -1.0f) mix = -1.0f;
                if (mix > 1.0f) mix = 1.0f;
                for (int c = 0; c < info.channels; ++c) frame[c] = mix;
            }
        } else if (master != 100) {
            const int total = frames * info.channels;
            for (int i = 0; i < total; ++i) samples[i] *= gain;
        }
    }
}

bool FindBuffer(void* buffer, BufInfo* out) {
    if (!g_bufferLockReady) return false;
    bool found = false;
    EnterCriticalSection(&g_bufferLock);
    for (int i = 0; i < g_bufferCount; ++i) {
        if (g_buffers[i].buffer == buffer) {
            *out = g_buffers[i];
            found = true;
            break;
        }
    }
    LeaveCriticalSection(&g_bufferLock);
    return found;
}

void RegisterBuffer(void* buffer, const void* descPtr) {
    if (!buffer || !descPtr) return;
    DWORD flags = 0;
    const unsigned char* wfx = NULL;
    __try {
        const unsigned char* desc = (const unsigned char*)descPtr;
        flags = *(const DWORD*)(desc + 4);
        wfx = *(const unsigned char* const*)(desc + 16);   /* DSBUFFERDESC.lpwfxFormat */
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (!wfx) return;
    int channels = 0, bits = 0, rate = 0, blockAlign = 0, isFloat = 0;
    int tag = 0, channelMask = 0;
    __try {
        tag = *(const unsigned short*)(wfx + 0);
        channels = *(const unsigned short*)(wfx + 2);
        rate = *(const int*)(wfx + 4);
        blockAlign = *(const unsigned short*)(wfx + 12);
        bits = *(const unsigned short*)(wfx + 14);
        if (tag == 0xFFFE && *(const unsigned short*)(wfx + 16) >= 22) {
            channelMask = *(const int*)(wfx + 20);
        }
        if (tag == 0xFFFE) {
            static const unsigned char kFloatGuid[16] = {
                0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
            };
            if (GuidEquals(wfx + 24, *(const GUID*)kFloatGuid)) isFloat = 1;
        } else if (tag == 3) {
            isFloat = 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (channels <= 0 || channels > 8 || blockAlign <= 0) return;
    if (!g_bufferLockReady) return;

    /* Patch the buffer's vtable Unlock slot once per distinct vtable. The
       shared IDirectSoundBuffer vtable is normally the same for every buffer;
       PatchVtable returns the previous entry and is idempotent. */
    __try {
        void** vt = *(void***)buffer;
        if (vt) {
            UnlockFn previous = (UnlockFn)hook::PatchVtable(vt, 19, (void*)&UnlockDetour);
            if (previous) {
                if (!g_realUnlock) {
                    g_realUnlock = previous;
                }
                if (!g_hookLogged) {
                    g_hookLogged = true;
                    Log(EE_LEVEL_INFO, "audio: DirectSound output buffer hooked "
                        "(channels=%d bits=%d rate=%d block=%d float=%d mask=0x%X "
                        "flags=0x%X)", channels, bits, rate, blockAlign, isFloat,
                        channelMask, flags);
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    EnterCriticalSection(&g_bufferLock);
    bool known = false;
    for (int i = 0; i < g_bufferCount; ++i) {
        if (g_buffers[i].buffer == buffer) {
            known = true;
            break;
        }
    }
    if (!known && g_bufferCount < kMaxBuffers) {
        BufInfo& info = g_buffers[g_bufferCount++];
        info.buffer = buffer;
        info.channels = channels;
        info.bits = bits;
        info.isFloat = isFloat;
        info.blockAlign = blockAlign;
        info.channelMask = channelMask;
        if (g_bufferCount <= 6) {
            Log(EE_LEVEL_INFO, "audio: buffer %08X format: %d ch, %d-bit%s, %d Hz, "
                "mask 0x%X, flags 0x%X", (unsigned)(uintptr_t)buffer, channels, bits,
                isFloat ? " float" : "", rate, channelMask, flags);
        }
    }
    LeaveCriticalSection(&g_bufferLock);
}

HRESULT STDMETHODCALLTYPE UnlockDetour(void* self, void* pv1, DWORD bytes1,
                                       void* pv2, DWORD bytes2) {
    const LONG master = g_dspMaster;
    const LONG mono = g_dspMono;
    if (g_realUnlock) {
        if ((master != 100 || mono != 0) && (pv1 || pv2)) {
            BufInfo info;
            if (FindBuffer(self, &info)) {
                __try {
                    if (pv1) ProcessPcm(pv1, bytes1, info, (int)master, (int)mono);
                    if (pv2) ProcessPcm(pv2, bytes2, info, (int)master, (int)mono);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                }
                InterlockedIncrement(&g_dspHits);
                static void* loggedBuffers[8] = { NULL };
                static int loggedBufferCount = 0;
                bool shouldLog = g_dspLoggedMaster != master ||
                                 g_dspLoggedMono != mono;
                if (!shouldLog) {
                    shouldLog = true;
                    for (int i = 0; i < loggedBufferCount; ++i) {
                        if (loggedBuffers[i] == self) {
                            shouldLog = false;
                            break;
                        }
                    }
                }
                if (shouldLog) {
                    g_dspLoggedMaster = master;
                    g_dspLoggedMono = mono;
                    bool seen = false;
                    for (int i = 0; i < loggedBufferCount; ++i) {
                        if (loggedBuffers[i] == self) seen = true;
                    }
                    if (!seen && loggedBufferCount < 8) {
                        loggedBuffers[loggedBufferCount++] = self;
                    }
                    Log(EE_LEVEL_INFO, "audio: output DSP active (master=%ld%%, "
                        "mono=%ld, %d ch, %d-bit%s, mask 0x%X) on buffer %08X",
                        master, mono, info.channels, info.bits,
                        info.isFloat ? " float" : "", info.channelMask,
                        (unsigned)(uintptr_t)self);
                }
            }
        }
        return g_realUnlock(self, pv1, bytes1, pv2, bytes2);
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE CreateSoundBufferDetour(void* self, const void* desc,
                                                  void** out, IUnknown* outer) {
    if (!g_realCreateSB) {
        return E_FAIL;
    }
    HRESULT hr = g_realCreateSB(self, desc, out, outer);
    if (FAILED(hr)) {
        static bool loggedFail = false;
        if (!loggedFail) {
            loggedFail = true;
            Log(EE_LEVEL_WARN, "audio: CreateSoundBuffer failed (hr=0x%08X)",
                (unsigned)hr);
        }
        return hr;
    }
    if (out && *out) {
        RegisterBuffer(*out, desc);
    }
    return hr;
}

void HookDevice(void* ds) {
    if (!ds || g_deviceHooked) return;
    __try {
        void** vt = *(void***)ds;
        if (!vt) return;
        CreateSoundBufferFn previous =
            (CreateSoundBufferFn)hook::PatchVtable(vt, 3, (void*)&CreateSoundBufferDetour);
        if (previous) {
            g_realCreateSB = previous;
            g_deviceHooked = true;
            Log(EE_LEVEL_INFO, "audio: IDirectSound8::CreateSoundBuffer hooked");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

HRESULT STDMETHODCALLTYPE DirectSoundCreate8Detour(const GUID* guid, void** ppDS,
                                                   IUnknown* outer) {
    if (!g_realDS8) {
        return E_FAIL;
    }
    HRESULT hr = g_realDS8(guid, ppDS, outer);
    if (SUCCEEDED(hr) && ppDS && *ppDS) {
        static bool loggedFirst = false;
        if (!loggedFirst) {
            loggedFirst = true;
            Log(EE_LEVEL_INFO, "audio: DirectSoundCreate8 called (device %08X)",
                (unsigned)(uintptr_t)*ppDS);
        }
        HookDevice(*ppDS);
    }
    return hr;
}

typedef HRESULT (WINAPI *Dsc8ExportFn)(const GUID*, void**, IUnknown*);
Dsc8ExportFn g_realDS8Export = NULL;

HRESULT WINAPI DS8ExportDetour(const GUID* guid, void** ppDS, IUnknown* outer) {
    if (!g_realDS8Export) return E_FAIL;
    HRESULT hr = g_realDS8Export(guid, ppDS, outer);
    if (SUCCEEDED(hr) && ppDS && *ppDS) {
        HookDevice(*ppDS);
    }
    return hr;
}

void InstallDirectSoundHook(uintptr_t mainModule) {
    HMODULE dsound = GetModuleHandleA("dsound.dll");
    if (!dsound) {
        dsound = LoadLibraryA("dsound.dll");
    }
    /* Primary: patch IDirectSoundBuffer's shared vtable (CreateSoundBuffer on
       the IDirectSound8 vtable) by probing one device object.  Wwise creates
       its device through COM/its own resolution, so the game's import slot is
       not the only path; the vtable is shared by every IDirectSound8. */
    if (dsound) {
        Dsc8ExportFn create = (Dsc8ExportFn)GetProcAddress(dsound, "DirectSoundCreate8");
        if (create) {
            void* trampoline = hook::InstallJmpHook((void*)create,
                                                    (void*)&DS8ExportDetour, 5);
            if (trampoline) {
                g_realDS8Export = (Dsc8ExportFn)trampoline;
                Log(EE_LEVEL_INFO, "audio: DirectSoundCreate8 export hooked");
            }
            void* probe = NULL;
            HRESULT hr = create(NULL, &probe, NULL);
            if (SUCCEEDED(hr) && probe) {
                HookDevice(probe);
                __try {
                    void** vt = *(void***)probe;
                    if (vt && vt[2]) {
                        ((unsigned long (STDMETHODCALLTYPE *)(void*))vt[2])(probe);
                    }
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                }
            } else {
                Log(EE_LEVEL_WARN, "audio: DirectSoundCreate8 probe failed (hr 0x%08X)",
                    (unsigned)hr);
            }
        }
    }
    if (mainModule) {
        /* Secondary: the game's own ordinal-11 import slot, in case anything
           creates a DirectSound device through it (e.g. Bink). */
        g_realDS8 = (DirectSoundCreate8Fn)hook::PatchIatOrdinal(
            mainModule, "dsound.dll", 11, (void*)&DirectSoundCreate8Detour);
        if (g_realDS8) {
            Log(EE_LEVEL_INFO, "audio: DirectSoundCreate8 (DSOUND ordinal 11) hooked");
        }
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

DWORD WINAPI WatcherThread(void* parameter) {
    (void)parameter;
    FileStamp last = ReadFileStamp(g_iniPath);
    DWORD lastApplyTry = 0;
    for (;;) {
        Sleep(200);
        const FileStamp now = ReadFileStamp(g_iniPath);
        if (now.valid && !SameStamp(now, last)) {
            last = now;
            LoadSettings();
            UpdatePendingApply(false);
        }
        const DWORD tick = GetTickCount();
        if (g_needApply && (tick - lastApplyTry >= 500)) {
            lastApplyTry = tick;
            ApplyVolumesOnce();
        }
        /* If we already overrode Bink volumes and the movie player appeared
           later, keep its fields in sync with the current slider values. */
        if (!g_needApply && g_haveApplied && (tick % 2000) < 220) {
            ApplyBinkVolumes(g_settings.enabled ? g_settings.sfx : 100,
                             g_settings.enabled ? g_settings.music : 100);
        }
    }
    return 0;
}

} // namespace

extern "C" __declspec(dllexport) int __cdecl EEPluginInitialize(const EELoaderApi* api) {
    if (!api || api->version < EE_LOADER_API_VERSION) {
        return 0;
    }
    g_api = api;

    const std::string directory = ModuleDirectory();
    g_iniPath = directory.empty() ? std::string() : directory + "\\audio.ini";
    WriteDefaultIniIfMissing(g_iniPath);
    InitializeCriticalSection(&g_bufferLock);
    g_bufferLockReady = true;
    LoadSettings();
    UpdatePendingApply(true);

    const uintptr_t mainModule = (uintptr_t)GetModuleHandleA(NULL);
    InstallDirectSoundHook(mainModule);
    ResolveWwise();

    HANDLE thread = CreateThread(NULL, 0, &WatcherThread, NULL, 0, NULL);
    if (thread) {
        CloseHandle(thread);
    }

    Log(EE_LEVEL_INFO, "audio: ready - Master=%d SFX=%d Music=%d MonoDownmix=%d%s",
        g_settings.enabled ? g_settings.master : 100,
        g_settings.enabled ? g_settings.sfx : 100,
        g_settings.enabled ? g_settings.music : 100,
        g_settings.enabled ? g_settings.mono : 0,
        g_settings.enabled ? "" : " (disabled)");
    return 1;
}
