# Android diagnostics 0.2.0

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
2. Check the visible checkerboard texture and touch marker.
   Press, drag and release; inspect down/up/cancel logs.
   The marker tracks one finger; this is not a full multitouch test.
3. Rotate the device, then repeatedly switch to Home and back. Verify the
   lifecycle messages, window size and visible checkerboard.
4. If a render reset event occurs, verify texture recreation. A device-lost
   event is reported as an unrecoverable failure. Normal backgrounding is not
   proof of real context loss; this probe does not force context loss.
5. Capture `adb logcat -v threadtime` during the test, record the device,
   Android version, backend and exact Git revision. Stop capture with Ctrl+C.

## Status

Source-only implementation; no APK, compiler validation or physical device
results yet. Vulkan availability depends on the device and SDL build options.
This uses SDL's Vulkan renderer rather than a standalone Vulkan API test.
The experiment observes lifecycle events and renderer resets, not raw EGL
context loss. It does not modify SDL core behavior.
