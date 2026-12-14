# Silent Breach

A single-player forest stealth FPS in C++20 and DirectX 12 for Windows. The first encounter is **Operation Green Veil**: shut down a hidden production lab, clear the compound and return to the insertion point.

## Level editor

Open **LevelEditor.exe** beside the game in `bin/Release` or `bin/Debug`. The normal Visual Studio build also compiles the editor using the Windows .NET Framework C# compiler. The editor starts with an editable example. **New** starts a flat grass map.

Both views cover the same 240 m square with north at the top.

- On the left, **Lighten** raises terrain and **Darken** lowers it. The round brush fades toward its edge. Strength controls the height change per stroke. Right-click reverses the tool.
- On the right, choose grass (green), road (brown), water (blue) or stone (grey). Drag to paint. Water is a walkable surface material. Trees and grass grow on green areas.
- **Height from surface** replaces the left map using the current surface colors. Grass and road stay at normal height, water sits about 3 m lower and stone about 1.5 m higher. Edges blend where surfaces meet. Press Ctrl+Z to restore the previous heights. Further painting is independent until you click the button again.
- **Radius** and the mouse wheel change brush size in metres.
- Choose **Soldier** and click or drag on the right map to place up to 30 soldiers. **Player spawn** moves the single start point. **Compound** moves or places one optional camp. Its outline shows the yard and lab. Erase or right-click with an instance tool to remove soldiers and compound centres. The spawn always stays on the map. Select **Floor** to resume surface painting.
- **Undo** and **Redo** work per stroke (Ctrl+Z and Ctrl+Y). **Save** (Ctrl+S), **Save as** (Ctrl+Shift+S) and **Load** (Ctrl+O) use a single versioned `.sbl` file with a 129 x 129 grayscale height grid, a 256 x 256 surface grid and all placements.
- **Play** launches a windowed game from a temporary copy, including unsaved edits. A map without a compound is free roam. Placing a compound enables the shutdown and return objectives. Only painted soldiers appear on custom maps. The original mission's tower sentry and helicopter event stay in the original mission.

The game levels the compound foundation at runtime and moves markers inside solid scenery to nearby open ground. These adjustments leave the saved file unchanged. To open a saved level directly, run `DirectXFPS.exe --level "C:\Maps\Valley.sbl"` from the build directory. Run `.\editor\test.ps1 Release` after building to exercise mouse input, editing, file validation and the in-game previews.

## Play the encounter

Follow the compass toward the lab. Approach through the front gate or the western opening, use crates and walls for cover, and watch guard patrols. Hold Ctrl to move quietly; approach a guard from behind and press F when the takedown prompt appears. The player starts with a suppressed pistol and a silenced sniper rifle. The two slots track ammunition separately. Switching cancels an unfinished reload.

Inside the lab, approach the marked POWER console and hold E for three seconds. Releasing E, leaving the console, or taking damage interrupts the shutdown. Complete the shutdown and clear all guards in either order. If a body is discovered, a siren sounds and the HUD shows a 14-second countdown. A helicopter delivers two more guards near the main gate once per mission. Once the area is clear, follow the EXIT bearing back to the yellow ring at insertion. Press Enter after success or death to retry.

## Current mission

- **World.** A 240 x 240 m rainforest surrounds one compound with two entrances, cover, an enclosed lab and a power console. Tree trunks and solid structures block movement and sight. Leaves and grass provide visual cover only.
- **Guards.** A seventh guard occupies the lookout beside the front gate and stays on the raised deck. Six guards patrol independently, investigate sounds and bodies, warn nearby guards and search the player's last known position. Guards walk their routes, sneak toward sounds, run in pursuit and kneel to fire. After losing sight of the player, a moving guard briefly crawls before resuming a quiet search.
- **Stealth and objectives.** Crouching reduces noise and visibility. The HUD shows the lab or extraction bearing, objectives, ammunition, guard awareness and interaction prompts. You can pause, retry or finish the mission without reloading assets.
- **Rendering.** Directional shadow maps cover the terrain, camp, vegetation and guards. Instanced plants use frustum culling and distance-based detail. Wind moves the grass, palm fronds and canopy leaves.
- **Audio.** A looping [field recording from Chocó, Colombia](sounds/CREDITS.md) fades down inside the lab. Bird and frog calls, guard footsteps, alerts and gunfire use stereo panning and distance attenuation. Footsteps vary across grass, mud, gravel and lab flooring and become quieter when crouched.

The road has muddy wheel tracks and a footpath forks toward the western gate. Nearby grass and ferns bend as you pass. Vines, roots, fallen branches, leaf litter, butterflies and drifting seeds are decorative. Morning light uses moving cloud shadows, height fog, approximate light shafts and highlight compression on the SDR display.

First-person gloves and sleeves move during interactions. F6 toggles head bob, breathing motion and landing feedback for this session.

Additional missions and saved progress are planned. See [GOAL.md](GOAL.md) for the design goals and [TODOS.txt](TODOS.txt) for the development order.

## Display

The game starts in borderless fullscreen at the current monitor's desktop resolution. Launch `DirectXFPS.exe --windowed` for a resizable 1280 × 720 window, reduced if necessary to fit the desktop. F11 or Alt+Enter restores the previous window size and position. To switch monitors, move the window to the desired display and toggle fullscreen again.

The camera, HUD and screenshots follow the actual render size. VSync starts enabled each time you launch the game.

## Controls

| Input | Action |
| --- | --- |
| W / A / S / D | Move |
| Mouse | Look |
| Hold Ctrl | Crouch / quiet movement |
| 1 / 2 | Select pistol / sniper rifle |
| Hold right mouse | Aim or enter the scope view |
| Mouse wheel in scope | Adjust zoom from 4x to 16x in 1x steps. Starts at 6x and remembers the setting for the session. |
| Left mouse click | Fire one round |
| R | Reload |
| F | Silent takedown when prompted |
| Hold E | Disable production when prompted |
| Space | Jump |
| P | Pause / resume |
| Enter | Restart from pause, death or completion |
| F3 | Show or hide FPS, resolution, VSync and vegetation statistics |
| F6 | Toggle camera motion |
| F8 | Toggle VSync for this session |
| F11 or Alt+Enter | Toggle borderless fullscreen |
| F12 | Save a screenshot |
| Escape | Exit |

Simulation stops when the window is unfocused. Pausing or finishing releases mouse capture.

## Build and run

Use Visual Studio 2022 with the Desktop development with C++ workload, the v143 toolset and the Windows SDK. Running the game requires a DirectX 12 graphics device. Open `DirectXFPS.sln` and build Debug or Release for x64, or run the following from the repository root in an x64 Developer Command Prompt.

```bat
msbuild DirectXFPS.vcxproj /p:Configuration=Release /p:Platform=x64 /m
pushd bin\Release
start "" /wait DirectXFPS.exe
popd
```

The build copies `sounds` and the available `models/*.glb` files beside the executable. The engine includes cgltf and stb_image. Logs and the `screenshots` folder are written in the working directory. Use `DirectXFPS.exe --windowed` for a windowed launch.

### Character and player models

Check for these two generated assets before running the full self-test. Both are currently untracked in this workspace. The game has fallbacks for play, but the integration tests check the imported models.

| Runtime asset | Used for | Fallback |
| --- | --- | --- |
| `models/soldier_animated.glb` | Guard locomotion and the blended Death clip | `models/soldier.glb` with a simpler fall |
| `models/suppressed_pistol.glb` | The eight material parts of the Sable 12 first-person model | Primitive geometry |

To regenerate missing assets, run the corresponding command from the repository root with Blender on your PATH. These scripts also write editable Blender files and previews. Back up any hand edits before regenerating, then rebuild to copy the exports.

```bat
blender --background --factory-startup --python tools/create_soldier_death.py
blender --background --factory-startup --python tools/create_pistol.py
```

### Guard animation

[Watch the in-engine motion preview](models/previews/guard-motion.mp4). The preview uses a scripted tracking camera and a fixed action sequence. In play, the AI selects each action independently and movement distance drives the stride.

`models/guard_motion.glb` adds Sneak, Crawl, Brace, CrouchAim, CrouchFire and ProneRest to either soldier model. The loader matches joint names so the two rigs can use different node orders. The base soldier supplies Idle, Walk and Run. A low stance changes the guard's viewpoint and hit zones.

To regenerate the motion library from `models/soldier.glb`, install NumPy and SciPy, run `python tools/create_guard_motion.py` from the repository root and rebuild. The self-test saves `guard-run.bmp`, `guard-sneak.bmp`, `guard-crawl.bmp`, `guard-aim.bmp` and `guard-fire.bmp` for visual review.

## Compound assets

The main gate and western opening lead into a yard with two lookout towers, a generator, freight, a covered pallet stack and a shipping container. The lab has closed louvers, a corrugated roof, a workbench, tanks, pipes and a control cabinet. Shutting down production switches off the interior lighting. The tower ladders and outdoor light fixtures are decorative.

The game loads [compound.glb](models/compound.glb) with embedded textures. The [Blender source](models/compound.blend) keeps the assemblies separate for editing. On load, `Game::loadCompound` combines geometry by material and reads the `COL_` empties as collision boxes. The simpler procedural camp remains available if loading fails.

To regenerate both files from the repository root, run the following command using Blender 5.3. Back up any manual edits first. Rebuild the game to copy the new export.

```bat
blender --background --factory-startup --python-exit-code 1 --python tools/create_compound.py
```

- Edit the generator in [tools/create_compound.py](tools/create_compound.py). Its coordinates are game metres in X, height, Z order. The flat yard is at height zero. Freight origins follow the terrain.
- When editing the Blender file directly, move matching collision empties with their assemblies. Empty scales represent full dimensions. Export the entire scene as a Y-up GLB with materials and empties.
- Keep the console and lab shell names intact. Changes to the lab footprint or light spacing also need matching updates in `Game::render`. The console interaction location is in `Game::createCamp`.
- After `--self-test`, inspect `screenshots/compound-*.bmp` for the two gates, overview, generator, tower, freight and powered and unpowered lab views.

## Surface materials

The forward renderer uses tangent-space normal maps and GGX specular highlights. It reconstructs the tangent frame from position and UV derivatives after skinning and wind deformation. Mirrored UVs preserve their handedness. Degenerate UVs fall back to the mesh normal. Authored glTF tangents are currently ignored.

The GLB loader reads embedded images on `TEXCOORD_0`. It applies base color, normal scale, roughness, metallic and occlusion strength. Roughness uses green, metallic uses blue and occlusion uses red. Occlusion can share the metallic-roughness image or use a separate texture.

The game derives palm and ceiba bark relief from the trunk textures. It generates normal and packed surface maps for terrain, trail stones and gravel. The compound GLB supplies weathered concrete, timber, metal, tarpaulin and roofing materials. Trail stones are decorative and have no collision.

For a visual check after `--self-test`, compare `materials-wall.bmp` with `materials-flat.bmp`. Compare `materials-roof.bmp` against `materials-gloss.bmp` and `materials-dielectric.bmp` to see the effects of roughness and metallic response separately.

## Vegetation

The four full-detail plant models and their reduced meshes live in `models/rainforest_*.glb`. To regenerate them, install NumPy, Pillow and trimesh and run `python tools/create_rainforest.py`. The models use meters and a ground-level origin. Placement, trunk collision dimensions and trail clearances are defined in `Game::createTrees` in `src/GameScene.cpp`.

Each species has a full model and a smaller `_lod.glb` mesh that shares the original textures. A plant switches detail based on its bounding sphere, camera distance and field of view. The switch back uses a closer threshold to prevent flicker. Grass uses one instanced draw with a separate distance fade.

Gusts travel across the terrain and bend grass, palm fronds and canopy leaves in the vertex shader. Attachment points stay fixed. Motion pauses with the game or on focus loss. The cached sun pass covers terrain, buildings, trunks and heliconias. Guards, moving crowns, ferns and the helicopter cast shadows in the dynamic pass. Grass receives shadows but does not cast them.

The renderer generates mipmaps during loading and uses 8x anisotropic filtering. Foliage mipmaps weight leaf colors by opacity and adjust alpha coverage to keep thin leaves and grass visible. HUD textures and text atlases keep a single level. The self-test saves `canopy.bmp` and `canopy-pan.bmp` for inspecting foliage during a small camera turn.

Press **F3** to see resolution, VSync status, frame rate, visible plants, the subset using reduced detail, plant draws and triangles, and visible grass clumps. Plant counts and draws exclude grass and shadow passes. FPS uses a half-second sample of gameplay frame times.

### Repeating the vegetation benchmark

Run these commands from the repository root after building Release.

```powershell
Start-Process -FilePath .\bin\Release\DirectXFPS.exe -ArgumentList '--benchmark-vegetation' -WorkingDirectory .\bin\Release -WindowStyle Hidden -Wait
Import-Csv .\bin\Release\DirectXFPS_vegetation.csv
```

The hidden benchmark renders three stationary views and a helicopter arrival at desktop resolution with VSync disabled. Add `--windowed` to the argument string for repeatable 1280 × 720 runs. Check `DirectXFPS_debug.log` for the actual resolution before comparing results.

The benchmark warms up each view for 10 frames and records 120 more. The CSV reports plant counts and the median and 95th-percentile render times in milliseconds, including the GPU fence. The benchmark advances wind by a fixed 1/60 second per measured frame and excludes screen capture. The first three views exclude gameplay updates. The response view includes guard simulation and the arrival of two reinforcements.

## Verification

Close the matching game executable first. From the repository root in an x64 Developer Command Prompt, run `call test.bat` for Debug or `call test.bat Release` for Release. This local script builds and runs the CPU collision and navigation tests, builds the game and launches the hidden DX12 encounter checks.

If `test.bat` is missing from a checkout, run the equivalent Release checks from the repository root. Stop if a command fails.

```bat
if not exist obj mkdir obj
cl /nologo /std:c++20 /EHsc /O2 /Iengine\src tests\WorldCollisionTests.cpp engine\src\WorldCollision.cpp engine\src\Heightmap.cpp /Fo:obj\ /Fe:obj\WorldCollisionTests.exe
obj\WorldCollisionTests.exe
msbuild DirectXFPS.vcxproj /p:Configuration=Release /p:Platform=x64 /m
pushd bin\Release
start "" /wait DirectXFPS.exe --self-test
type DirectXFPS_checks.log
popd
```

The encounter checks exercise guard behavior, navigation, mission flow, model loading, animation, spatial audio, vegetation, wind and shadows. Display checks verify fullscreen restoration and rendered frame dimensions at 4:3, ultrawide, 1080p and 4K.

Look in `bin/Debug` or `bin/Release` for `DirectXFPS_checks.log` and the `screenshots` folder. Compare `rainforest-trail.bmp` with `rainforest-gust.bmp` for wind motion, or `native-fullscreen.bmp` with `restored.bmp` for display changes.

## Source layout

| Area | Files |
| --- | --- |
| Startup, input and display | `src/main.cpp`, `engine/src/Window.cpp`, `engine/src/Input.cpp` |
| Scene setup, draw passes and vegetation batching | `src/Game.cpp`, `src/GameScene.cpp` |
| Camp, terrain and collision | `src/GameWorld.cpp`, `engine/src/Heightmap.cpp`, `engine/src/WorldCollision.cpp` |
| Player, objectives and HUD | `src/GamePlayer.cpp`, `src/GameHud.cpp` |
| Guard behavior, animation and CPU skinning | `src/GameAI.cpp`, `src/GameEnemies.cpp`, `engine/src/ModelLoader.cpp` |
| Soundscape, cues and XAudio2 playback | `src/GameAudio.cpp`, `engine/src/Audio.cpp` |
| DX12 forward renderer, inline shaders and textures | `engine/src/Renderer.cpp`, `engine/src/TextureGen.cpp`, `src/GameTextures.cpp` |
| Encounter checks, vegetation benchmark and CPU tests | `src/GameChecks.cpp`, `tests/WorldCollisionTests.cpp` |
