# SDL real-input fixture

This fixture is for the item 3 SDL input checks. It deliberately uses a small
scene and records each signal both in the game window and in the Engine log.
It does not use UI automation or ImGui event injection.

## Launch

From the repository root, build the Windows Release targets and launch the
visible Engine executable with one explicit SDL GPU driver:

```powershell
RecubinEngine.exe --scene tools/validation/sdl-input/scene.yaml --gpu-driver=vulkan
RecubinEngine.exe --scene tools/validation/sdl-input/scene.yaml --gpu-driver=direct3d12
```

Use the same steps for both drivers. The exact executable path is the xmake
Release output for the checkout being tested; do not rely on a developer PATH.

## Manual real SDL checks

1. Focus the game window and click the blue **SCREEN GUI** button. Confirm the
   status label changes and the log contains `SDL_INPUT ScreenGui.Activated`.
2. Aim the camera at the orange panel on the dark cube and click its
   **SURFACE GUI** button. Confirm `SDL_INPUT SurfaceGui.Activated` in the log.
3. Walk close enough to the green cube for its prompt to be visible. Press and
   release **E** while the game window has focus. Confirm
   `SDL_INPUT ProximityPrompt.Triggered` in the log.
4. Hold the right mouse button and move the mouse. Confirm the camera rotates
   while the pointer is captured, then release the button and verify that
   normal pointer clicks still work.

Record the driver, window size, display scaling, and all three log markers with
the result. Repeat after resizing and minimizing/restoring the window. For the
Studio local-play pass, open this scene in Studio, start Local Play, and repeat
the clicks and E key in the focused viewport. Move a detached viewport between
monitors when a second DPI scale is available.

## IME check

With the Studio viewport focused, select a text-editable property or script
editor field and enter Japanese text through the operating-system IME. Confirm
the composition string and committed text are visible, then repeat after
focus is moved away and returned. This check is intentionally manual because
synthetic text events do not exercise SDL text-input/IME routing.

Expected startup log:

```text
SDL_INPUT fixture ready: ScreenGui, SurfaceGui, ProximityPrompt
```

## Studio regression

Run `./tools/validation/sdl-input/validate-studio.ps1` from the repository root
after the Windows Release build. It opens a visible Studio window for each GPU,
creates a secondary viewport and captures the detached window through the GPU.
Logs and captures are written under `build/sdl-gpu-validation/item3-studio`.
The opt-in SDL lifecycle probe checks resize, minimize, restore and the relative
mouse mode setting, then restores the window state. The log records whether SDL
observed keyboard focus after raising the window. A successful state check does
not establish real relative mouse movement, keyboard focus or IME composition.
The opt-in probe opens the viewport through the editor's normal creation path,
then requests a new scene and checks that the old detached viewport closes.
It also focuses the console filter and checks that Ctrl+N leaves the scene open
while text input is active. A synthetic SDL text-input event verifies that UTF-8
Japanese text reaches the filter through the SDL event pump and ImGui backend.
This does not test OS IME composition.
For a saved layout, launch Studio with the directory containing `imgui.ini`
as its working directory. The same directory supplies `editor_settings.yaml`
and relative asset paths.

The fixture reports missing instances as `SDL_INPUT ERROR`; treat that as a
fixture/load failure rather than an input failure.
