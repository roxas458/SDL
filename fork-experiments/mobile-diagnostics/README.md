# SDL fork experiment 0.1.0: display diagnostics

This independent, AI-assisted experiment is for local fork development only.
It is not intended for submission to upstream SDL. The original SDL source
and license are unchanged.

The probe reports the video driver, renderer, logical window size, physical
pixel size, renderer output size, display ID, pixel density and display scale.
It reports these again on resize, display change or scale change and redraws
a solid-color window.

## Manual desktop build

From the repository root, with CMake and a suitable C/C++ toolchain installed:

```sh
cmake -S fork-experiments/mobile-diagnostics -B build-display-probe
cmake --build build-display-probe --config Release
```

On Windows with a Visual Studio generator, run
`build-display-probe/Release/sdl_display_probe.exe`.
On a typical single-config Linux or macOS build, run
`./build-display-probe/sdl_display_probe`.
Use `-DPROBE_USE_SYSTEM_SDL=ON` at configure time if testing an installed SDL3 package.

## Manual checks

- Confirm the window opens and logs the selected driver and renderer.
- Resize the window and compare logical, physical and render output dimensions.
- Move the window between displays with different scaling if available.
- Confirm the window redraws and closes without errors.
- Save logs and note the operating system, GPU and SDL revision.

## Limitations

This initial version is source-only and has not been compiled or run.
The standalone CMake target is desktop-only. Android and iOS application
packaging, lifecycle handling and device validation are future work.
No CI workflow is added.
