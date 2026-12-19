"""Stage a standalone fork-only SDL Android diagnostic project."""
import argparse
from pathlib import Path
import shutil
import tempfile

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("backend", choices=("opengles2", "vulkan"))
    args = parser.parse_args()
    here = Path(__file__).resolve().parent
    root = here.parents[1]
    source = root / "android-project"
    target = root / "build-mobile-probe" / args.backend
    if target.exists():
        parser.error(f"{target} already exists; move it aside before staging again")
    if not (source / "app" / "build.gradle").is_file():
        parser.error("SDL Android template not found")
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="stage-", dir=target.parent) as tmp:
        staged = Path(tmp) / "project"
        stage(source, staged, args.backend)
        staged.rename(target)
    print(f"Staged {args.backend}: {target}")
    print("Run gradlew -PBUILD_WITH_CMAKE assembleDebug in that directory.")

def stage(source, target, backend):
    shutil.copytree(source, target, ignore=shutil.ignore_patterns(
        ".gradle", ".cxx", "build", "local.properties", "SDL"))
    gradle = target / "app" / "build.gradle"
    text = gradle.read_text(encoding="utf-8")
    if (text.count("defaultConfig {") != 1 or text.count('versionName "1.0"') != 1
            or text.count("versionCode 1") != 1
            or "abiFilters 'arm64-v8a'" not in text):
        raise RuntimeError("Unexpected upstream Gradle template")
    text = text.replace("defaultConfig {", "defaultConfig {\n"
        f'        applicationId "org.libsdl.probe.{backend}"', 1)
    text = text.replace('versionName "1.0"', 'versionName "0.5.0"', 1)
    text = text.replace("versionCode 1", "versionCode 5", 1)
    gradle.write_text(text, encoding="utf-8")
    jni = target / "app" / "jni"
    (jni / "CMakeLists.txt").write_text(f'''cmake_minimum_required(VERSION 3.16)
project(SDLAndroidProbe LANGUAGES C CXX)
if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "This diagnostic APK requires Android arm64-v8a")
endif()
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES ON CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)
set(SDL_RENDER_VULKAN ON CACHE BOOL "" FORCE)
add_subdirectory("../../../.." "${{CMAKE_CURRENT_BINARY_DIR}}/SDL")
add_library(main SHARED "../../../../fork-experiments/mobile-diagnostics/android_probe.c" "../../../../fork-experiments/mobile-diagnostics/system_probe.c" "../../../../fork-experiments/mobile-diagnostics/runtime_probe.c")
target_compile_features(main PRIVATE c_std_99)
target_compile_definitions(main PRIVATE PROBE_RENDERER=\\\"{backend}\\\")
target_link_libraries(main PRIVATE SDL3::SDL3)
''', encoding="utf-8")

if __name__ == "__main__":
    main()
