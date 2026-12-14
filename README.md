# Silent Breach

A single-player forest stealth FPS in C++20 and DirectX 12 for Windows. The first encounter is **Operation Green Veil**: eliminate six guards and shut down a hidden production lab.

## Play the encounter

Follow the compass toward the lab. Approach through the front gate or the western opening, use crates and walls for cover, and watch guard patrols. Hold Ctrl to move quietly; approach a guard from behind and press F when the takedown prompt appears. Hold the right mouse button to aim the suppressed pistol. A headshot kills in one hit; body hits take three.

Inside the lab, approach the marked POWER console and hold E for three seconds. Releasing E, leaving the console, or taking damage interrupts the shutdown. Both production shutdown and eliminating every guard are required to win; they can be completed in either order. Press Enter after success or death to retry.

## Implemented

- Procedural 240 x 240 m rainforest with ceiba-style canopy trees, palms, heliconias, ferns, grass and directional shadows.
- One authored compound with two entrances, solid cover, an enclosed lab, equipment and signs.
- Six guards with independent animation, patrols, accumulating visual detection, hearing, investigation, last-known-position searches, body discovery and nearby warnings.
- Shared collision for movement, bullets and sight, with terrain obstruction and grid navigation around obstacles.
- Crouching, aimed semi-automatic pistol fire, head/body hit zones, ammunition/reload, and rear silent takedowns.
- Enemy attacks with an aim delay, player damage/death, objective completion, pause and reset without rebuilding assets.
- Objective checklist, lab compass, awareness meter, contextual prompts, hit/damage feedback and session overlays.
- Recorded suppressed pistol sound plus simple synthesized footsteps, guard shots and interaction cues.

Foliage is visual; crouching reduces detection and noise, while solid geometry blocks sight. The encounter uses primitive buildings/equipment and simple death/takedown effects. Cast shadows, detailed weapon/attack animations, ambient soundscapes, additional missions and saved campaign progress remain future work.

## Player weapon asset

The player carries an original **Sable 12** suppressed pistol modeled in Blender, with a beveled slide, serrations, hollow trigger guard, stippled grip inserts, metal controls, raised sights and a cylindrical suppressor. The game loads `models/suppressed_pistol.glb`; eight material batches supply color and surface normals to the existing renderer. Recoil, reload, muzzle flash and aimed sights use the imported model.

- Editable Blender source: `models/suppressed_pistol.blend`.
- Studio preview: `models/previews/suppressed_pistol.png`.
- Reproducible modeling/export script: `tools/create_pistol.py`.
- Artist axes: Blender X right, Y muzzle-forward, Z up. Placement and sight/muzzle anchors are in `Game.h`.

To regenerate the model and preview from PowerShell:

```powershell
& 'C:\Action\Steam\steamapps\common\Blender\blender.exe' --background --factory-startup --python tools\create_pistol.py
```

The `.blend` keeps individual parts and bevel modifiers editable. The GLB contains only the weapon, with modifiers applied and parts joined by material. Its geometry is a visual game prop.

## Display

The game starts in borderless fullscreen at the current monitor's desktop resolution. Launch `DirectXFPS.exe --windowed` for a resizable 1280 × 720 window, reduced if necessary to fit the desktop. F11 or Alt+Enter restores the previous window size and position. To switch monitors, move the window to the desired display and toggle fullscreen again.

The camera, HUD and screenshots follow the actual render size. VSync starts enabled each time you launch the game.

## Controls

| Input | Action |
| --- | --- |
| W / A / S / D | Move |
| Mouse | Look |
| Hold Ctrl | Crouch / quiet movement |
| Hold right mouse | Aim |
| Left mouse click | Fire one round |
| R | Reload |
| F | Silent takedown when prompted |
| Hold E | Disable production when prompted |
| Space | Jump |
| P | Pause / resume |
| Enter | Restart from pause, death or completion |
| F3 | Show or hide FPS, resolution, VSync and vegetation statistics |
| F8 | Toggle VSync for this session |
| F11 or Alt+Enter | Toggle borderless fullscreen |
| F12 | Save a screenshot |
| Escape | Exit |

Simulation stops when the window is unfocused. Pausing or finishing releases mouse capture.

## Build

Requires Visual Studio 2022 with C++ tools and the Windows SDK. Open `DirectXFPS.sln`, select Debug or Release / x64, and build. Existing `build.bat` and `build-release.bat` scripts prompt interactively.

From a Visual Studio Developer Command Prompt:

```bat
msbuild DirectXFPS.vcxproj /p:Configuration=Debug /p:Platform=x64 /m
bin\Debug\DirectXFPS.exe
```

Assets are copied beside the executable by the build. No external engine or package installation is needed; the model loader vendors cgltf and stb_image.

## Vegetation

The four full-detail plant models and their reduced meshes live in `models/rainforest_*.glb`. To regenerate them, install NumPy, Pillow and trimesh and run `python tools/create_rainforest.py`. The models use meters and a ground-level origin. Placement, trunk collision dimensions and trail clearances are defined in `Game::createTrees` in `src/GameScene.cpp`.

Each species has a full model and a smaller `_lod.glb` mesh that shares the original textures. A plant switches detail based on its bounding sphere, camera distance and field of view. The switch back uses a closer threshold to prevent flicker. Grass uses one instanced draw with a separate distance fade.

Gusts travel across the terrain and bend grass, palm fronds and canopy leaves in the vertex shader. Attachment points stay fixed. Motion pauses with the game or on focus loss. The cached sun pass covers terrain, buildings, trunks and understory. Moving crowns cast full-detail shadows in the dynamic pass. Grass receives shadows but does not cast them.

The renderer generates mipmaps during loading and uses 8x anisotropic filtering. Foliage mipmaps weight leaf colors by opacity and adjust alpha coverage to keep thin leaves and grass visible. HUD textures and text atlases keep a single level. The self-test saves `canopy.bmp` and `canopy-pan.bmp` for inspecting foliage during a small camera turn.

Press **F3** to see frame rate, visible plants, the subset using reduced detail, plant draws and triangles, and visible grass clumps. Plant counts and draws exclude grass and shadow passes. FPS uses a half-second sample of gameplay frame times.

### Repeating the vegetation benchmark

Run these commands from the repository root after building Release.

```powershell
Start-Process -FilePath .\bin\Release\DirectXFPS.exe -ArgumentList '--benchmark-vegetation' -WorkingDirectory .\bin\Release -WindowStyle Hidden -Wait
Import-Csv .\bin\Release\DirectXFPS_vegetation.csv
```

The hidden benchmark renders three stationary views at desktop resolution with VSync disabled. Add `--windowed` to the argument string for repeatable 1280 × 720 runs. Check `DirectXFPS_debug.log` for the actual resolution before comparing results.

The benchmark warms up each view for 10 frames and records 120 more. The CSV reports plant counts and the median and 95th-percentile render times in milliseconds, including the GPU fence. The benchmark advances wind by a fixed 1/60 second per measured frame and excludes gameplay updates and screen capture.

## Verification

Run `call .\test.bat` from a Visual Studio Developer Command Prompt in this folder (or `call .\test.bat Release` for Release). It builds the standalone collision/navigation checks, builds the game, and launches the actual encounter with `--self-test` in a hidden window. The integration checks cover guard perception/search/combat, real camp routes, headshots, blocked shots and takedowns, shutdown interruption, victory conditions, death and reset. Close the matching game executable before rebuilding it.

The DX12 checks require a working graphics device and the game assets. Results are written to `bin/Debug/DirectXFPS_checks.log`; named review frames are saved in `bin/Debug/screenshots/encounter-*.bmp`. Normal play only captures a frame on F12.

## Source layout

- `Game.cpp`: scene initialization, rendering and resource cleanup.
- `GamePlayer.cpp`: movement, weapon, takedown, interaction and mission flow.
- `GameAI.cpp`: guard state transitions, hearing, combat and patrol reset.
- `GameWorld.cpp`: lab and cover geometry.
- `WorldCollision.cpp`: CPU collision, terrain ray tests and navigation.
- `GameEnemies.cpp`: model loading and independent CPU skinning.
- `GameHud.cpp`: mission HUD and overlays.
- `GameChecks.cpp`, `tests/WorldCollisionTests.cpp`: integration and CPU checks.
- `GameScene.cpp`, `Heightmap.cpp`, `TextureGen.cpp`: forest, weapon and procedural assets.
- `Renderer.cpp`: DX12 resources and inline shaders used at runtime.

The renderer uses textured forward shading, instanced vegetation, alpha-tested shadow maps, CPU skinning and synchronous frames. Multiple large areas will need profiling and further asset/rendering work.
