## XInput installation

`Resonant.sln` builds `xinput1_4.dll` with the VS 2022 x64 assembler. Debug and
Release install it in `GameDir` on every build. The game imports XInputGetState
by ordinal 2. Keep the names and ordinals in `xinput1_4.def` and `src/xinput.asm`
in sync with System32's XInput 1.4, including the ordinal-only exports.

The game now loads its original `bink2w64.dll` directly. When migrating the old
installation, restore it from `bink2w64o.dll` once. Don't install both proxies.
To disable the mod, remove the game-local `xinput1_4.dll` with the game closed.

## Trigger rendering

Visual Studio compiles `src/wire_vs.hlsl` and `src/wire_ps.hlsl` into headers
in `$(IntDir)` for both solutions. Only the DLL needs installing. Keep `Wire`
and `WireView` in `includes/overlay.h` in sync with the vertex shader.

Each fenced frame slot owns a mapped upload buffer. One instanced draw handles
collision segments first, then 12 edges per box, with the selected box last.
The browser only clips edges to find a focus point when a center is offscreen.
`sampleWorld` captures live groups, surveys and Lua load bindings on the engine
tick. Streaming can replace a group's storage and offsets while DXGI is drawing.
Keep those reads off Present. Under `mod.mutex`, Present pins a completed
snapshot until the next draw. It projects with the current camera and reuses
the captured distances only if the camera position still matches.

An interrupted Present previously left `presenting` set and `renderMutex`
held even as the game continued presenting. Keep the Windows termination
handlers in `dxgi.cpp` for both Present paths and the borrowed COM references.

F10 > Combat > Enemy information samples `nl_query_with_tags` on the Luau tick.
The HUD shows the ECS group number, debug name and directly attached script.
For `<unknown>` names it uses the script stem (`spore_script` → `spore`).
F10 > Player > Speedometer and Ctrl+M share a master toggle. Both overlays start off.

OBS Game Capture can include the entire interface. `dxgi.cpp` submits the HUD
and panels to the current back buffer before forwarding Present/Present1. OBS's
`plugins/win-capture/graphics-hook/dxgi-capture.cpp` captures before forwarding
with third-party overlays disabled and after forwarding when enabled. Hook order
matters. In Underpass 1 on v1.3.3, OBS 32.1.2 Game Capture attached after
launch showed F10, the speedometer and enemy labels with third-party overlays
enabled and omitted them with the setting disabled (D3D12, 1920x1080). The
private desktop used a temporary build to accept unfocused checkbox clicks
and turn the camera toward the enemies. Release was used for the F10 comparison.

## Verification

The separate `tests\ResonantTests.sln` builds five standalone programs using
the same sources and bundled dependencies. From Developer PowerShell:

```powershell
msbuild tests\ResonantTests.sln /m /p:Platform=x64 /p:Configuration=Release
.\tests\x64\Release\TriggerTests.exe 'E:\games\Resonant\CONTROLResonant.exe'
.\tests\x64\Release\LuauTests.exe
.\tests\x64\Release\PhysicsTests.exe 'E:\games\Resonant'
.\tests\x64\Release\RenderTests.exe
.\tests\x64\Release\SwapChainTests.exe
```

`TriggerTests` optionally checks the game as a non-executable image. The startup
splash, trigger, Luau and player controller sites have instruction fixtures for the original,
1.4.2 and 1.5.0. The native jump operation additionally checks the VM's
tagged-entity push routine at runtime. The original parameter hooks are
enabled only on the original build. Unrecognized layouts skip initialization.

`LuauTests` checks jump calls, gravity transitions and stack balance.
`PhysicsTests` uses the game's PhysX 5.6.1 runtime to run a standalone scene.
`RenderTests` also checks all 576 boxes in a wire-only orthographic grid with
collision enabled. `RenderTests.exe --save` writes synthetic PPM previews, including
`render.ppm` (Triggers) and `closed.ppm` (F10 closed), in the working
directory using Microsoft's WARP renderer. `SwapChainTests.exe` exercises
delayed cursor hiding, focus changes, rapid F10 toggles, keyboard and mouse
releases, presentation, resize and queue replacement in a hidden test host.
It dispatches 20,000 simulated raw mouse packets through a real window
procedure and checks keyboard and post-close mouse delivery.
`TriggerTests` replaces a live group while a previous snapshot is in use.
`SwapChainTests` interrupts Present and Present1, then draws and resizes again.
These checks do not launch the game. Live startup, world travel, script actions, alignment,
movement, input and frame generation still need in-game verification.

### Shortcuts

Tools → Keys configures the feature bindings and the Tools toggle (default F10).
Disable shortcuts leaves the Tools toggle available. Esc cancels capture and
Backspace clears a feature. Settings live in `%LOCALAPPDATA%\CSRM-Resonant.ini`.
`src/shortcuts.cpp` handles the HWND messages under `mod.mutex`. SwapChainTests
checks rebinding, key repeats, conflicts, persistence, disabling and menu access.

### F10 playtest build

Build **Debug | x64** to install the diagnostic DLL.
The Debug DLL appends to `x64\Debug\input.log` in this project, even when
loaded from the game directory. Each launch starts a timestamped section.

If control sticks, move the mouse and try a movement key for a few seconds
before toggling F10 or switching windows. The log flushes every half second.
`key`, `button`, `move` and `raw` count messages queued, blocked by the mod
and dispatched to the game window. `user` and `peak` are the current and
peak Windows USER handle counts. Move the mouse continuously over F10 for
30 seconds; `raw` should keep reporting packets while `user` stays roughly
flat. `warps` counts passed/deferred cursor position changes.
`present`, `tick` and `snapshots` count overlay callbacks, engine updates and
completed world samples. With all surveyed layers off, zero snapshots is normal.
`draw-interrupted` marks a callback that unwound. The trace records no typed
text. The Debug test host writes to
`input-test.log` separately.

## Source

- `src/dllmain.cpp`, `src/xinput.asm` — XInput forwarding and mod startup.
- `src/plugin.cpp`, `includes/runtime.h` — splash skip, build checks and frame sampling.
- `src/main.cpp`, `src/resonant_imgui.cpp` — parameter settings
  and script bindings. Lua executes on the original engine update thread.
- `src/panels.cpp`, `includes/menu_cursor.h`, `includes/menu_input.h` — F10 controls,
  native cursor and input routing, and the handoff of completed UI geometry.
- `src/gameplay.cpp`, `src/player.cpp` — engine updates, warps, movement, slots
  and speed sampling.
- `src/browse.cpp`, `src/collision.cpp` — trigger selection, saved filters and
  PhysX wireframes.
- `src/dxgi.cpp`, `src/renderer.cpp` — presenting queue, back buffer, D3D12
  command submission, synchronization and resize handling.
- `src/world.cpp`, `includes/geometry.h`, `src/overlay.cpp` — gameplay entities,
  active camera, clipping, wireframes and trigger details.

Dear ImGui 1.91.9b, SafetyHook/Zydis and PhysX 5.6.1 headers are included
under `third_party` with their license notices. The DLL uses the game's own
PhysX instance and Windows system fonts.
