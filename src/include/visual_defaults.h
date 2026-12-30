/* PCSS settings shared by display.asi (which renders with them) and hudgui.asi
   (which edits them): one definition of the visuals.ini keys, defaults and
   limits. */
#pragma once

#include <windows.h>
#include <float.h>
#include <stdlib.h>

#define EE_PCSS_DEFAULT_ENABLED       1
#define EE_PCSS_DEFAULT_SCALE         1600.0
#define EE_PCSS_DEFAULT_MIN_RADIUS    6.0
#define EE_PCSS_DEFAULT_MAX_RADIUS    18.0
#define EE_PCSS_DEFAULT_SEARCH_RADIUS 18.0

/* D3D10 material lighting presets (F-308; visuals.ini *Mode keys, live):
   0 = Classic (stock look, strength 0), 1 = Enhanced. The Enhanced values
   are the EE_MaterialParams strengths uploaded to the material shaders
   (x wrapped skin, z reshade sheen; y was foliage backlight, removed). */
#define EE_MATERIAL_PRESET_CLASSIC    0
#define EE_MATERIAL_PRESET_ENHANCED   1
#define EE_SKIN_WRAP_ENHANCED         0.65f
#define EE_RESHADE_LIGHTING_ENHANCED  0.55f

/* Turns a default into the text written to visuals.ini. */
#define EE_INI_TEXT2(value) #value
#define EE_INI_TEXT(value) EE_INI_TEXT2(value)

struct EEPcssSettings {
    int   enabled;
    float scale;
    float minRadius;
    float maxRadius;
    float searchRadius;
};

inline float EEReadIniFloat(const char* ini, const char* key,
                            const char* fallback, float low, float high) {
    char buffer[32] = { 0 };
    GetPrivateProfileStringA("Visuals", key, fallback, buffer, sizeof(buffer),
                             ini);
    const float def = (float)atof(fallback);
    char* end = NULL;
    const double parsed = strtod(buffer, &end);
    float value = (end != buffer && _finite((float)parsed))
        ? (float)parsed : def;
    if (!_finite(value)) {
        value = def;
    }
    if (value < low) {
        value = low;
    }
    if (value > high) {
        value = high;
    }
    return value;
}

inline EEPcssSettings EEReadPcssSettings(const char* ini) {
    EEPcssSettings s;
    s.enabled = GetPrivateProfileIntA("Visuals", "ShadowPCSS",
                                      EE_PCSS_DEFAULT_ENABLED, ini) != 0;
    s.scale = EEReadIniFloat(ini, "ShadowPCSSScale",
                             EE_INI_TEXT(EE_PCSS_DEFAULT_SCALE),
                             0.0f, 20000.0f);
    s.minRadius = EEReadIniFloat(ini, "ShadowPCSSMinRadius",
                                 EE_INI_TEXT(EE_PCSS_DEFAULT_MIN_RADIUS),
                                 0.0f, 64.0f);
    s.maxRadius = EEReadIniFloat(ini, "ShadowPCSSMaxRadius",
                                 EE_INI_TEXT(EE_PCSS_DEFAULT_MAX_RADIUS),
                                 0.0f, 64.0f);
    s.searchRadius = EEReadIniFloat(ini, "ShadowPCSSSearchRadius",
                                    EE_INI_TEXT(EE_PCSS_DEFAULT_SEARCH_RADIUS),
                                    1.0f, 64.0f);
    if (s.maxRadius < s.minRadius) {
        s.maxRadius = s.minRadius;
    }
    return s;
}
