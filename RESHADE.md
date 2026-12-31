# ReShade with Enslaved Enhanced (DXVK edition)

ReShade is optional and not bundled. The DXVK edition runs the game's native Direct3D 10 renderer
through bundled DXVK 3.2 x32 to Vulkan, so ReShade works through its **Vulkan implicit layer** -
not by dropping a DLL into the game folder.

Tested with **ReShade 6.9.1 (32-bit)** on 1.0.0 with clean configs and a borderless 4K display
config: the layer loads into the game, the overlay opens with **Home**, DXVK's `dxgi.dll` stays
intact and all nine mod plugins stay loaded and unaffected.

## Install (the working setup)

1. Run the ReShade Setup tool and point it at `Enslaved.exe`
   (`Enslaved\Binaries\Win32\Enslaved.exe`).
2. On the API page keep **Vulkan**. ReShade Setup detects the bundled DXVK `dxgi.dll` and selects
   Vulkan by default. Do **not** switch to Direct3D 10/11/12 (see below).
3. Finish the setup (it needs administrator rights for the machine-wide layer). It installs the
   layer under `C:\ProgramData\ReShade` (`ReShade32.dll`, `ReShade32.json`/`ReShade64.json`
   registered under `HKLM\...\Khronos\Vulkan\ImplicitLayers`) and writes the per-game
   `ReShade.ini` next to `Enslaved.exe`.
4. Start the game normally and press **Home** to open the ReShade overlay. ReShade ships without
   effects; add the shader packs you normally use.

**The important requirement: `ReShade.ini` must exist next to `Enslaved.exe`.** ReShade's layer
only loads for an application when that file is present. Without it the DLL aborts its own load
(the Vulkan loader reports error 1114) and ReShade silently skips the game. The global
`C:\ProgramData\ReShade\ReShade.ini` alone is not enough - that is why a global layer that works
in other Vulkan games can do nothing in Enslaved.

## True depth (MXAO, RTGI, SSR and other depth effects)

DXVK renders through Vulkan, so the layer sees DXVK's real depth image. Enslaved clears its depth
buffer before the post pass; put this in the per-game `ReShade.ini` next to `Enslaved.exe`:

```
[DEPTH]
DepthCopyBeforeClears=1
DepthCopyAtClearIndex=0
UseAspectRatioHeuristics=1
```

## Do NOT use the Direct3D 10/11/12 option

ReShade Setup's Direct3D 10/11/12 option writes ReShade as **`dxgi.dll`** into `Binaries\Win32` -
the same filename as the DXVK 3.2 `dxgi.dll` shipped with the mod. It overwrites DXVK's
`dxgi.dll` while DXVK's `d3d10core.dll` stays, and the game then crashes at startup when the swap
chain is created (`IDXGIFactory::CreateSwapChain failed with error code E_NOINTERFACE` in
`ReShade.log`, exception `0xc0000005` in `Enslaved.exe`). This happens in both exclusive
fullscreen and borderless.

Do not rename ReShade to `dinput8.dll` either: that file is the mod loader.

If someone already did this: delete the ReShade `dxgi.dll` (and the `ReShade.ini`/`ReShade.log`
it left next to `Enslaved.exe` if you want a clean slate) and re-extract the 1.0.0 zip over
`Binaries\Win32` to restore DXVK's `dxgi.dll` (6,107,136 B, SHA-256 starts `A5AB119D`); existing
`.ini` files are kept. Then follow the Vulkan steps above. If ReShade's Direct3D 10/11/12 option
"works" for someone, that `dxgi.dll` is not DXVK's and the game is not running through DXVK -
check that `dxgi.dll` is 6,107,136 B and that `Enslaved_dxgi.log` is refreshed at launch.

## Disabling ReShade for Enslaved (optional)

The Vulkan layer is machine-wide. If you only want ReShade for other games, keep it out of
Enslaved with the Steam launch option:

```
cmd /c "set DISABLE_VK_LAYER_reshade_1=1 && %command%"
```

## Troubleshooting

- **Home does nothing / no `ReShade.log` next to `Enslaved.exe`**: check that `ReShade.ini` exists
  next to `Enslaved.exe`; check the Steam launch options do not contain
  `DISABLE_VK_LAYER_reshade_1=1`; check `C:\ProgramData\ReShade\ReShade32.json` is registered in
  the 32-bit implicit-layer registry (`HKLM\SOFTWARE\WOW6432Node\Khronos\Vulkan\ImplicitLayers`).
  Reinstalling with ReShade Setup (Vulkan) refreshes all three.
- **Working state:** `ReShade.log` next to `Enslaved.exe` starts with `Initializing crosire's
  ReShade version '...' (32-bit) loaded from 'C:\ProgramData\ReShade\ReShade32.dll'` and the
  overlay opens with Home. Tested with 6.9.1.
- **Overlay opens but depth effects do nothing**: add the `[DEPTH]` block above to the per-game
  `ReShade.ini`.
- **Game crashes right after launch**: a ReShade `dxgi.dll` replaced DXVK's - see above.
- **ReShade + mod together**: the F10 panel (F10 / L3+R3), Photo Mode (P / Select+R3) and the
  ReShade overlay (Home) do not conflict.
