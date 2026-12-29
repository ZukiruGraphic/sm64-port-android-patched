# Super Mario 64 Android Port

An Android port of Super Mario 64 based on the sm64ex decompilation, with 60 FPS interpolation, a custom touch camera, a full touch HUD, and post-processing shaders.

> **This project contains no game data.** The APK ships without any ROM, textures, sounds, or other assets from the original game. You must supply your own legally obtained **US version** Super Mario 64 ROM. The game will not run without it.

## Download

Get the latest APK from the [Releases](https://github.com/ZukiruGraphic/sm64-port-android-patched/releases) page.

- Current version: **4.3.2**
- Package: `com.zukiru.sm64port`
- Architecture: arm64-v8a
- Requirement: Android device plus your own US Super Mario 64 ROM (`.z64`, or a `.zip` containing a `.z64`). EU and JP ROMs are rejected.

## Installation

1. Install the APK.
2. Open the game and tap **Grant permission**, then allow **"Allow access to manage all files"**. Storage access is required because the game reads your ROM and keeps its data in a shared folder.
3. Tap **Pick game file** and select your US ROM. The ROM is copied to `/storage/emulated/0/SuperMario64/baserom.z64` and processed once; the processed data is stored in the app's private data directory, so updating the app does not require reprocessing.
4. After processing finishes, the game boots directly with no popups.

If a valid baserom is already present in `/storage/emulated/0/SuperMario64/`, you do not need to pick it again — the button becomes **Run Game** instead.

### Strict boot check

Every launch verifies that a valid US baserom exists in `/storage/emulated/0/SuperMario64/`. If it is missing or invalid, the game refuses to boot and asks you to pick the game file again. The processed private data cannot boot the game on its own.

### Your data

Save data, configuration, and shaders live in `/storage/emulated/0/SuperMario64/`, so they survive app updates and reinstalls:

- `baserom.z64` — your ROM, required at every boot
- `sm64config.txt` — settings, including the 60 FPS and Show FPS toggles
- `shaders/` — post-processing shader files managed by the in-game Shader Manager

## Features

- **60 FPS interpolation** — game logic stays at 30 Hz and rendering is interpolated to 60 FPS, so gameplay speed stays correct. With 60 FPS on, audio also updates at 60 Hz for smoother sound, with tempo and pitch unchanged; with it off, audio uses the original 30 Hz path.
- **Custom camera** — free-orbit touch camera with a short follow delay, ground/wall occlusion handling, and adjustable zoom and sensitivity. Cannon aiming follows the camera.
- **Touch HUD** — analog stick with Auto Center toggle (floating auto-hide on the left side, or fixed at the layout-editor position with an analog-only hitbox), Invert X/Y camera options, A/B/Z action buttons, and chat-log, settings, and pause buttons that only appear in the states where they belong. Each finger owns exactly one control, so 3–4 finger play (analog + camera drag + buttons + HUD icons) does not collide.
- **Touch layout editor** — move, resize, and set the opacity of the A/B/Z buttons, analog stick (when Auto Center is off), and the chat-log, settings, and pause icons, with PPSSPP-style snap-to-grid anchored at the screen center (16 dp grid by default; the snap toggle and grid size persist in the config, and Reset Layout leaves them untouched). The minimap is shown in the editor locked and darkened for now. Per-element opacity defaults are 0.60 for A/B/Z, 0.85 for the analog stick, and 0.84 for the icons, and every element keeps its own saved value.
- **Fully touchable menus** — title screen, file select, act select, pause menu (page scrolling with sound feedback), and the save menu all work by tap and drag.
- **Dialog by tap** — tap to advance dialog anywhere on screen, in every map.
- **Dialog log** — every dialog page is saved in order and shown chat-style with speaker names, profile icons (including Whomp King and Eyerock), and highlighted input prompts. Unidentified speakers show as `???`.
- **Minimap** — circular, auto-rotating, real-time top-down render of the level collision, colored to match each level's textures, with markers and the star counter beside it. Visible during gameplay and dialog.
- **Cutscene skip** — double-tap to skip, restricted to real cutscenes (intro, ending, credits, jumbo star) so gameplay animations are never interrupted.
- **Hacks** — NoClip (pass through walls, objects, and water; A to rise, B to descend), Fly, Super Speed, God Mode, Infinite Lives, and more. Every hack works independently and is saved to the config.
- **Post shaders** — fused shader stacks, dual-Kawase blur, anti-color-burn bloom, adaptive CAS, HDR, vignette, FXAA, and CRT, with a built-in Shader Manager. Tap **Add Main Shaders** there to install or refresh the bundled shader templates.
- **ImGui settings** — Graphic, Audio, Control, Hacks, System, and Debug tabs with drag-scroll, resolution scaling, the touch layout editor, and modal window layering so the front window blocks input to the one behind it.
- Settings auto-save to `sm64config.txt` and load on the next launch — no Apply button needed.

## Building from source

The port is built from the `fix-60fps-interpolation` branch. Building requires your own US baserom placed at `baserom.us.z64` in the repository root for asset extraction during development; the resulting APK still contains no game data and asks the user for their ROM at runtime.

On Termux (Android), the verified build command is:

```sh
make -j4 ARCH_APK=arm64-v8a
```

`ARCH_APK` must be set explicitly in Termux, otherwise the Makefile picks the wrong library architecture and linking fails.

## Credits

- Based on the Super Mario 64 decompilation and the sm64ex / sm64-port-android lineage.
- This fork adds the 60 FPS interpolation fix, custom camera, touch HUD, dialog log, minimap, hacks, shader system, and the legal baserom runtime described above.
- App icon artwork by **InkBlockArt** (@InkBlockArt), as signed in the original artwork. The icon is a center square crop of that artwork, packaged as an Android adaptive icon.
- Dialog-log NPC profile artwork (including Whomp King and Eyerock): Nintendo artwork/model imagery sourced via Mario fandom/wiki (Super Mario Wiki/Fandom), supplied by Shizeu; Eyerock is cropped to one hand/eye for the 64x64 icon.

Super Mario 64 is a trademark of Nintendo. This is an unofficial fan project and is not affiliated with or endorsed by Nintendo.
