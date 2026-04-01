# DirectX 12 FPS Engine

A modern first-person shooter built with C++20 and DirectX 12 on Windows 11.

## Features

- **DirectX 12 Renderer**: Modern GPU API with explicit resource management
- **FPS Camera**: Smooth pitch/yaw controls with mouse look
- **Procedural Textures**: CPU-generated brick and checkerboard patterns
- **Simple Room**: A textured 10×4×10 unit box room
- **Raw Mouse Input**: Direct hardware input for precise aiming

## Building

### Requirements
- Visual Studio 2022 with C++ workload
- Windows SDK (included with VS2022)

### Option 1: Visual Studio IDE

1. Open `DirectXFPS.sln` in Visual Studio 2022
2. Build → Build Solution (Ctrl+Shift+B)
3. Run (F5)

### Option 2: Command Line (Batch Files)

**Debug build:**
```
build.bat
```

**Release build:**
```
build-release.bat
```

Both scripts will automatically set up the Visual Studio environment, compile, and optionally run the executable.

**Clean build artifacts:**
```
clean.bat
```

## Controls

- **W/A/S/D** - Move forward/left/backward/right
- **Mouse** - Look around (raw input, no acceleration)
- **Escape** - Exit

## Architecture

```
src/
  main.cpp       - Entry point, Win32 window, game loop
  Window.h       - Win32 window wrapper
  Renderer.h/.cpp - DirectX 12 core (device, swapchain, PSO)
  Camera.h/.cpp   - FPS camera with matrix math
  Input.h/.cpp    - Raw mouse input + async keyboard
  Game.h/.cpp     - Room geometry and render calls
  TextureGen.h/.cpp - Procedural texture generation

shaders/
  VS.hlsl        - Vertex shader (5.0 model)
  PS.hlsl        - Pixel shader (5.0 model)
```

## Technical Details

- **C++20** with modern features (spans, designated initializers)
- **No external dependencies** - only Windows SDK
- **Inline HLSL compilation** at runtime via D3DCompile
- **2 back buffers** with vsync
- **GPU resource management**: descriptor heaps, command lists, fences
- **Procedural textures**: 64×64 RGBA8 CPU-generated and uploaded to VRAM

## Room Layout

- **Floor**: Black/white checkerboard (8×8 grid)
- **Ceiling**: Solid grey
- **Walls**: Red brick pattern with grey mortar

## Camera

- Position: (5, 2, 5) looking toward center
- FOV: 90 degrees, 16:9 aspect
- Speed: 5 units/sec
- Mouse sensitivity: 0.002 rad/pixel
- Pitch clamping: ±89 degrees (prevents gimbal lock)
