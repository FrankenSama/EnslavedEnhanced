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

typedef void (__cdecl *EEInputSetBlockFn)(unsigned source, int enabled);
typedef unsigned (__cdecl *EEInputGetBlockFn)(void);
typedef unsigned long (__cdecl *EEInputGetRawStateFn)(unsigned long index,
                                                      void* state);

#ifdef __cplusplus
}
#endif

#endif /* EE_INPUT_H */
