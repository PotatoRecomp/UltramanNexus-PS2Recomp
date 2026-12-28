# Ultraman Nexus - PS2 Recomp

An unofficial native PC (Windows x64) and Android (ARM64) port of the PlayStation 2 version of **Ultraman Nexus**, with widescreen support, higher internal resolution, touch controls, and character model mods.

This port was created using the [PS2 ELF Recomp](https://github.com/PotatoRecomp/PS2-ELFRecomp) SDK.

> [!IMPORTANT]
> This project is under active development. Graphical glitches and frame drops may still occur, and some movies may not play.

> [!NOTE]
> This project does not include any game assets. You must provide the files from your own legally acquired Japanese copy of the game (`SLPS_204.20`).

## Installation

### Windows
1. Put your disc image (`.iso`, `.chd`, or `.bin`/`.cue`) and `SLPS_204.20` in the `assets` folder beside `UltramanNexus.exe`.
2. Run `UltramanNexus.exe`. The first start compiles the game code for your PC, which only happens once.
3. Press <kbd>F10</kbd> to open the settings.

### Android
1. Install the APK and allow storage access on first launch.
2. Copy your disc image and `SLPS_204.20` into `/storage/emulated/0/UltramanNexus/`.
3. Launch the game. The menu button at the top centre opens the settings.

## Features

- **Character model mods** - Replace nine characters with your own 3D models from the **Mods** tab.
- **Widescreen** - The 3D view is wider instead of stretched.
- **Render resolution** - Internal resolution scaling, with anti-aliasing and scaling filters.
- **Custom textures** - Texture replacement and dumping.
- **Cheats (Android)** - Unlimited HP for player 1 and Unlock All.
- **Controls** - Gamepad, rebindable keyboard, and customizable touch controls on Android.
- **Memory card** - Saves are kept in `memcards/`, with import and export.
- **Update notice (Android)** - Tells you when a new version is available.
- **Diagnostic report** - Saves details about the current frame to `reports/`. Please attach one when reporting a graphical problem.

## Mods

A mod is a `.zip` with a 3D model (GLB, glTF, VRM, FBX, OBJ, PMX, or XPS) and a `mod.toml` that says which character it replaces. The game fits the model to the character and keeps the original animations.

- **Install on Windows**: <kbd>F10</kbd>, **Mods**, **Install Mod**, then pick the ZIP.
- **Install on Android**: open the menu, **Mods**, **INSTALL**, then pick the ZIP.
- **Make your own**: see [docs/mod-format.md](docs/mod-format.md). New to modding? The AI skill in [skills/ultraman-nexus-mod](skills/ultraman-nexus-mod) checks a 3D model and makes the ZIP for you.

The new model appears the next time the character loads.

## Requirements

- **Windows**: Windows 10 64-bit or newer, with a Direct3D 11, Direct3D 12, or Vulkan 1.1 GPU
- **Android**: Android 10 or newer, ARM64, with a Vulkan 1.1 GPU

## Building

Place the `PS2-ELFRecomp` SDK beside this repository (`../PS2-ELFRecomp`) or inside it as `sdk/`, then put your disc image and `SLPS_204.20` in `assets/`.

### Windows
1. Install Visual Studio 2022 or newer with **Desktop development with C++**, **C++ Clang tools for Windows**, and **C++ CMake tools for Windows**.
2. Run `build.bat`.
3. Run `release.bat` to package a zip without game code. It needs 7-Zip on the PATH.

### Android
1. Run the Windows build once so the game code exists in `generated/game/`.
2. Install JDK 21 and the Android SDK and NDK versions listed in `android/app/build.gradle`.
3. From `android/`, run `gradlew.bat assembleRelease`.
4. The APK is written to `android/app/build/outputs/apk/release/app-release.apk`.

## Legal

This is a fan project and is not affiliated with or endorsed by the game's developers, publishers, or rights holders. All trademarks belong to their respective owners.
