# DirectX 12 FPS

A first-person shooter built with C++20 and DirectX 12 on Windows 11. No engine and no third-party libraries — only the Windows SDK.

## Features

- **DirectX 12 renderer** with explicit resource management (descriptor heaps, command lists, fences), a single unlit pipeline that samples one texture per draw.
- **Procedural world**: a value-noise **heightmap** terrain with a tiling grass texture, and dozens of **trees** scattered across it with simple push-out collision.
- **Sky**: a large skybox with a gradient sky, drifting clouds, and a single glowing sun.
- **First-person weapon**: a view-space silenced pistol with muzzle flash, recoil, and a reload animation.
- **Shooting & ammo**: left-click to fire (rate-limited), a 12-round magazine with 48 in reserve, and `R` to reload (auto-reloads on empty). Fires a **silenced-pistol sound** via XAudio2.
- **HUD**: centered crosshair plus health (bottom-left) and ammo (bottom-right), drawn with a procedurally generated bitmap font.
- **Enemy models**: loads a `.glb` (binary glTF) character with a small first-party parser and places instances on the terrain.
- **Player stays grounded** on the heightmap, and **raw mouse input** with cursor capture for precise aiming.

## Building

### Requirements
- Visual Studio 2022 with the C++ workload
- Windows SDK (included with VS2022)

### Visual Studio IDE
1. Open `DirectXFPS.sln`
2. Build → Build Solution (Ctrl+Shift+B)
3. Run (F5)

### Command line
```
build.bat            # Debug build (prompts to run afterwards)
build-release.bat    # Release build
clean.bat            # Remove bin/ and obj/
```
The batch files set up the Visual Studio environment automatically. To build non-interactively, call `msbuild DirectXFPS.vcxproj /p:Configuration=Debug /p:Platform=x64` from a Developer command prompt. The executable is written to `bin\Debug\DirectXFPS.exe`.

## Controls

- **W / A / S / D** — Move
- **Mouse** — Look (raw input, no acceleration; cursor is captured while the window is focused)
- **Left click** — Fire
- **R** — Reload
- **F11** — Toggle fullscreen
- **Escape** — Exit

## Project layout

```
src/
  main.cpp          - Entry point, Win32 window + Window methods, game loop
  Window.h          - Win32 window declaration
  Renderer.h/.cpp   - DirectX 12 core: device, swapchain, PSO, draw calls
  Game.h/.cpp       - Scene construction, update/render, gameplay (shooting/reload)
  Camera.h/.cpp     - FPS camera and matrix math
  Input.h/.cpp      - Raw mouse input + async keyboard
  Heightmap.h/.cpp  - Value-noise terrain heights + bilinear sampling
  TextureGen.h/.cpp - Procedural textures (grass, bark, leaves, sky, gunmetal, font, ...)
  ModelLoader.h/.cpp- First-party GLB/glTF geometry loader (no external deps)
  Audio.h/.cpp      - XAudio2 WAV playback with a source-voice pool
  ScreenCapture.h/.cpp - Periodic framebuffer capture to BMP

shaders/
  VS.hlsl / PS.hlsl - Reference shaders (the renderer also compiles HLSL inline)

sounds/   - silenced pistol WAV (played on fire)
models/   - military_mercenary_bandit.glb (enemy model)
```

## Technical details

- **C++20**, no external dependencies — only the Windows SDK.
- **Inline HLSL** compiled at runtime via `D3DCompile`; a single shared root signature and pipeline state.
- **2 back buffers** with vsync; each frame is submitted and fully synchronized against a fence.
- **Three coordinate spaces** share the pipeline via three constant buffers: world geometry, the view-space weapon, and the clip-space HUD.
- **Faked lighting**: vertices carry only position + UV, so the weapon and enemy models bake a per-vertex shade into their UV and sample a gradient texture.
- **Procedural, dependency-free assets**: textures are generated on the CPU; the GLB loader and WAV parser are written from scratch.

See [CLAUDE.md](CLAUDE.md) for a deeper explanation of the rendering architecture and conventions.
