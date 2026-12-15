# Android diagnostics 0.4.0

Independent AI-assisted fork-only experiment; not for upstream submission.
The original SDL implementation, Java glue and Android template remain unchanged.

## Build locally

Requires Python 3, JDK 17, Android SDK 36, NDK 28.2.13676358 and CMake
compatible with SDL (3.16 or newer). From the repository root:

```sh
python fork-experiments/mobile-diagnostics/stage_android.py opengles2
python fork-experiments/mobile-diagnostics/stage_android.py vulkan
cd build-mobile-probe/opengles2
./gradlew -PBUILD_WITH_CMAKE assembleDebug
```

On Windows use `gradlew.bat`. Repeat in `build-mobile-probe/vulkan` for
the second backend. The staged projects intentionally have separate Android
application IDs so both can be installed. Generated directories are disposable;
the script refuses to overwrite an existing one. Do not commit generated files.

Install each APK from its staged project's
`app/build/outputs/apk/debug/app-debug.apk` using Android Studio or ADB.
The original template selects arm64-v8a. No additional CI workflow is provided.

## Device validation

1. Launch each build and verify the requested and actual renderer in logcat.
   A failed renderer initialization is a failure, not an automatic fallback.
2. Check the visible checkerboard texture and touch markers. Press, drag,
   release and cancel multiple contacts (up to 16); verify markers disappear.
   Inspect the input counters and overflow count in periodic logs.
3. Rotate the device, then repeatedly switch to Home and back. Verify the
   lifecycle messages, window size and visible checkerboard.
4. If a render reset event occurs, verify texture recreation. A device-lost
   event is reported as an unrecoverable failure. Normal backgrounding is not
   proof of real context loss; this probe does not force context loss.
5. Capture `adb logcat -v threadtime` during the test, record the device,
   Android version, backend and exact Git revision. Stop capture with Ctrl+C.

## Performance comparison

Run both builds on the same device, screen mode and orientation for at
least 60 seconds each, first idle and then with comparable touch activity.
Both request VSync off and sleep 1 ms after successful presentation.
Record the actual VSync request result; do not compare unlike settings.
The probe continuously renders a small checkerboard and active touch markers.

Every two seconds the log contains FPS (successful presents per elapsed
second), average/max inter-present interval, average CPU wall time for
render calls including present, touch event queue age, latest touch event
to present-return age per input frame, active and overflow contact counts,
process RSS in KiB and SDL outstanding allocation count. No input samples
means the corresponding zero is not a measured latency. RSS -1 means
unavailable; SDL allocation count is not bytes and can be unsupported.
These are app-level measurements, not GPU timestamps, display scanout FPS,
physical touch-to-photon latency or total GPU memory. Background periods
and resource resets restart the sample window. The benchmark is a small
diagnostic workload, not representative of a full game.

Texture recreation after reset is retried up to three consecutive failures;
unrecoverable device loss exits. No real context-loss injection is provided.

## Audio, gamepad and system validation

- Tap the upper-left 20% of the screen or press the west face button on a
  mapped gamepad to enqueue a quiet, 120 ms test tone (no microphone access).
  Use a comfortable device volume. Playback is not continuous.
- Compare default audio output before and after Home/resume. The queue size,
  estimated queued input duration, device buffer period and enqueue-call
  duration are not physical output latency. The queue is sampled every two
  seconds, so short tones may drain between samples.
- Connect a mapped gamepad via Android Bluetooth or USB. Test stick movement,
  triggers, buttons, disconnect and reconnect. Up to 16 mapped gamepads are
  tracked; unmapped joysticks are not covered. The reported connection state
  depends on SDL/backend support, not independent transport detection.
- Press the south face button to request a brief controller rumble. Check
  whether vibration is physically felt. Unsupported hardware is logged;
  controller rumble is not phone vibration or advanced haptic effects.
- Check battery percent/state and compare to Android settings. Unknown values
  are -1 where provided by SDL. RAM is total system memory, not free memory.
- JSON snapshot report.json is written in SDL_GetPrefPath, announced in
  logcat, every two seconds in foreground and on normal exit. Use Android
  Studio Device Explorer or adb run-as with the matching debug package to
  retrieve it. The temporary file is renamed over the previous snapshot.
  No microphone, network or shared-storage permission is added. No history
  or raw identifiers are stored. Graphics FPS is in thousandths of FPS.
- Check report validity using python -m json.tool report.json. Repeat
  both renderers, audio outputs, supported gamepads and lifecycle transitions.

## Status

Source-only implementation; no APK, compiler validation or physical device
results yet. Vulkan availability depends on the device and SDL build options.
This uses SDL's Vulkan renderer rather than a standalone Vulkan API test.
The experiment observes lifecycle events and renderer resets, not raw EGL
context loss. It does not modify SDL core behavior.
