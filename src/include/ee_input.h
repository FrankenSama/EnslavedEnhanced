/* ---------------------------------------------------------------------------
   Enslaved Enhanced - shared input hub (input.asi)
   ---------------------------------------------------------------------------
   One plugin owns the XInput and DirectInput detours so the panel, Photo
   Mode, mouse-in-menus, hotswap and the Phase 3 control remapping never stack
   independent hooks on the same imports.

   Other plugins resolve these exports with GetProcAddress("input.asi"):
     EEInputSetBlock(source, enabled)  neutralise game input for one source
     EEInputGetBlock()                 current block mask
     EEInputGetRawState(index, state)  real XInput state, ignoring blocks
     EEInputGetUiState()               UI / hotswap state bits (see below)
     EEInputGetMenuCursorTexture()     the game's native UI cursor texture (or NULL)
     EEInputGetGameViewportFullscreen() 1 when the game viewport is fullscreen
     EEInputReloadSettings()           re-read plugins\input.ini now
     EEInputInjectDebugCamToggle()     toggle the built-in debug camera (L3+R3)
     EEInputTakePhotoChord()           consume a Select/Back+R3 Photo Mode press
     EEInputGetLastActivityTick()      GetTickCount of the last raw player input
     EEInputGetLastCombatTick()        GetTickCount of the last combat/aim/damage signal
     EEInputGetLastLocatorTick()       GetTickCount of the last LB locator-ring signal
     EEInputGetLastPickupTick()        GetTickCount of the last item pickup (health pack, tech orb)
     EEInputGetLastAmmoTick()          GetTickCount of the last D-pad left/right ammo selection

   `source` is one bit from EE_INPUT_BLOCK_*; each owner toggles only its own
   bit, so one feature closing can never release another feature's capture.
   --------------------------------------------------------------------------- */
#ifndef EE_INPUT_H
#define EE_INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

#define EE_INPUT_BLOCK_PANEL 0x0001u
#define EE_INPUT_BLOCK_PHOTO 0x0002u

/* EEInputGetUiState() bits (updated by the game-thread XInput poll). */
#define EE_INPUT_UI_HOTSWAP_MOUSE   0x0001u /* pad reported absent: game in KB/M mode */
#define EE_INPUT_UI_HOTSWAP_PAD     0x0002u /* pad reported connected / last active */
#define EE_INPUT_UI_USING_GAMEPAD   0x0004u /* PlayerInput.bUsingGamepad */
#define EE_INPUT_UI_RENDER_CURSOR   0x0008u /* UISceneClient.bRenderCursor */
#define EE_INPUT_UI_DISPLAYING_CURSOR 0x0010u /* GameViewportClient.bDisplayingUIMouseCursor */
#define EE_INPUT_UI_PAD_CONNECTED   0x0020u /* physical XInput slot 0 connected */
#define EE_INPUT_UI_MENU_MOUSE_ON   0x0080u /* mouse in menus is on (always) */
#define EE_INPUT_UI_FOREGROUND      0x0100u /* game window is foreground */
#define EE_INPUT_UI_BLOCKED         0x0200u /* panel/photo capture owns input */
#define EE_INPUT_UI_CINEMATIC       0x0400u /* PlayerController.bCinematicMode */
#define EE_INPUT_UI_DEBUG_MODE1     0x0800u /* free debug camera controller active */
#define EE_INPUT_UI_DEBUG_MODE2     0x1000u /* static debug camera active */
#define EE_INPUT_UI_CURSOR_SUPPRESSED 0x2000u /* menu cursor parked for mouse -> pad switch */
#define EE_INPUT_UI_GAMEPLAY_LIVE   0x4000u /* live gameplay: input enabled, gameplay scene, player pawn valid */

typedef void (__cdecl *EEInputSetBlockFn)(unsigned source, int enabled);
typedef unsigned (__cdecl *EEInputGetBlockFn)(void);
typedef unsigned long (__cdecl *EEInputGetRawStateFn)(unsigned long index,
                                                      void* state);
typedef unsigned (__cdecl *EEInputGetUiStateFn)(void);
typedef void* (__cdecl *EEInputGetMenuCursorTextureFn)(void);
typedef int (__cdecl *EEInputGetGameViewportFullscreenFn)(void);
typedef void (__cdecl *EEInputReloadSettingsFn)(void);
typedef void (__cdecl *EEInputInjectDebugCamToggleFn)(void);
typedef unsigned (__cdecl *EEInputTakePhotoChordFn)(void);
typedef unsigned long (__cdecl *EEInputGetLastActivityTickFn)(void);
typedef unsigned long (__cdecl *EEInputGetLastCombatTickFn)(void);
typedef unsigned long (__cdecl *EEInputGetLastLocatorTickFn)(void);
typedef unsigned long (__cdecl *EEInputGetLastPickupTickFn)(void);
typedef unsigned long (__cdecl *EEInputGetLastAmmoTickFn)(void);
typedef int (__cdecl *EEInputTakePhotoWheelFn)(void);
typedef int (__cdecl *EEInputTakePhotoPadFovFn)(void);
typedef int (__cdecl *EEInputTakePhotoPadPresetFn)(void);
typedef int (__cdecl *EEInputTakePhotoPadRollFn)(void);
typedef unsigned (__cdecl *EEInputTakePhotoPadFlagsFn)(void);
typedef float (__cdecl *EEInputPhotoGameplayFovFn)(void);

#define EE_PHOTO_PAD_FLAG_RESET      0x0001u
#define EE_PHOTO_PAD_FLAG_CAPTURE    0x0002u
#define EE_PHOTO_PAD_FLAG_GRID       0x0004u
#define EE_PHOTO_PAD_FLAG_ROLL_RESET 0x0008u
#define EE_PHOTO_PAD_FLAG_ROLL_SNAP  0x0010u
#define EE_PHOTO_PAD_FLAG_INTERFACE  0x0020u /* Start: show/hide Photo Mode UI */
typedef void (__cdecl *EEInputPhotoSetActiveFn)(int active);
typedef void (__cdecl *EEInputPhotoConfigureFn)(float fovDegrees, float speedPercent,
                                                int hideDebugHud);
typedef void (__cdecl *EEInputPhotoSetRollFn)(int rollDegrees);
typedef unsigned (__cdecl *EEInputPhotoGetStateFn)(void);
typedef void (__cdecl *EEInputPhotoRequestStepFn)(void);
typedef int (__cdecl *EEInputPhotoGetStepCountFn)(void);
typedef float (__cdecl *EEInputPhotoGetStepDeltaFn)(void);

#define EE_INPUT_PHOTO_STATE_FROZEN      0x0001u
#define EE_INPUT_PHOTO_STATE_DEBUG_ACTIVE 0x0002u

#ifdef __cplusplus
}
#endif

#endif /* EE_INPUT_H */
