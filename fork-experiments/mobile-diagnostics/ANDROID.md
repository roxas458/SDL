# Android diagnostics 0.5.0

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
The generated CMake project rejects other ABIs and the C source checks
AArch64 when compiled for Android. No additional CI workflow is provided.
After each manual build, check the APK structure from the repository root:

```sh
python fork-experiments/mobile-diagnostics/verify_apk.py build-mobile-probe/opengles2/app/build/outputs/apk/debug/app-debug.apk
python fork-experiments/mobile-diagnostics/verify_apk.py build-mobile-probe/vulkan/app/build/outputs/apk/debug/app-debug.apk
```

This checks ZIP integrity, manifest/DEX presence, required SDL/main libraries,
and ELF64 little-endian AArch64 shared-object headers. It does not check the
APK signature, dynamic linkage, installation, Android API availability or
GPU driver behavior. Android package signing and install must be verified
separately. The upstream template, Java glue and SDL core are not changed.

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
The probe continuously renders a checkerboard and active touch markers.
A 256x256 RGBA texture is created and uploaded on startup and replaced every
five seconds to exercise creation, upload and release paths. Replacement is
atomic at the app level: on upload failure the old texture is retained.
At most two probe-owned textures are live during replacement (512 KiB of
logical pixel data). After a low-memory event, periodic replacement is
disabled for the session and the texture is replaced by a 2x2 one at the
next foreground recovery. These are deliberately bounded workloads.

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

Frame pacing includes counts above 16.67, 33.33 and 50 ms, plus approximate
p50/p95/p99 inter-present intervals (ceil to 1 ms buckets; 250 is the
saturated >249 ms bucket). CPU wall time for draw submission and present is
reported separately. Vulkan exposes SDL's swapchain image count and queue
family indices when available. Both backends expose renderer texture limits,
supported texture-format count, output dimensions and actual VSync setting.
GLES context version is queried only if SDL reports that the probe window's
GL context is current; no raw GL calls, GPU timestamps or driver-private
handles are used. Missing capabilities are -1; unknown VSync is -2
(distinct from adaptive VSync -1).

Memory diagnostics sample Linux/Android VmRSS and VmHWM in KiB, and
SDL_GetNumAllocations. A ring of eight valid foreground samples flags
monotonic RSS growth of at least 8192 KiB across the window. Resume and
low-memory events restart that window. This is a conservative investigation
signal, not proof of a leak; stable RSS is not proof of leak freedom.
The tracked creation/release counters and logical texture bytes cover
only this probe's textures, not SDL internal allocations or actual VRAM.
Normal exit should leave zero live probe textures and balanced counters.

Texture recreation after reset is retried up to three consecutive failures.
Invalid render sizes and presentation errors are retried with bounded
delays; unrecoverable device loss exits and attempts to save the final
report instead of reusing invalid handles. No real context-loss injection
is provided. Check recovery counters and test repeated Home/resume,
rotation, screen-lock/unlock and device memory pressure. Android may kill
a background process without delivering a final event; the last completed
snapshot then remains the only evidence.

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
  Schema 2 retains the schema-1 system, graphics, audio and input fields,
  and adds runtime (pacing, capabilities, touch, memory, textures and
  lifecycle) and audio_stability. Timing averages use integer microseconds;
  missing averages use -1. Frame data describes the most recent completed
  sample window, or a partial foreground window on normal exit; counters for
  resources, recovery and audio are cumulative. exit_code is -1 while running,
  0 on normal exit, 1 on error. Early initialization failures before report
  setup are logged rather than written to JSON.
- Check report validity using python -m json.tool report.json. Repeat
  both renderers, audio outputs, supported gamepads and lifecycle transitions.

## Host regression checks

Run from the repository root with Python 3 and a GCC-compatible C compiler:

```sh
python fork-experiments/mobile-diagnostics/tests/test_probe.py
cc -std=c99 -Wall -Wextra -Werror -Iinclude -fsyntax-only \
  fork-experiments/mobile-diagnostics/android_probe.c \
  fork-experiments/mobile-diagnostics/system_probe.c \
  fork-experiments/mobile-diagnostics/runtime_probe.c
```

Tests cover percentile boundaries, consecutive-sample memory warning and
ring rollover, 10,000 logical texture replacement cycles, JSON parsing,
both backend staging configurations, changed template rejection and
synthetic valid/invalid APK structures. The native metrics test can also
be compiled under ASan/UBSan via CFLAGS on a supported host. Tests do not
execute SDL's renderer, audio, Android lifecycle or real ELF loader.

## Status

Experimental source and manual build tooling only. Host C syntax/type
checks and portable tests are not Android NDK builds. No APK, physical
device result, real GPU memory measurement or hardware latency result is
claimed. Verify both backends on-device before marking 0.5.0 validated.
