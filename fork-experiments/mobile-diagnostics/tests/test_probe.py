"""Host tests for the portable diagnostics layer and Android staging."""
import json
import os
from pathlib import Path
import shlex
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

HERE = Path(__file__).resolve().parent
PROBE = HERE.parent
sys.path.insert(0, str(PROBE))
from stage_android import stage
from verify_apk import verify


class RuntimeTests(unittest.TestCase):
    def test_native_metrics_and_json(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / ("test_runtime.exe" if os.name == "nt" else "test_runtime")
            command = shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c99", "-Wall", "-Wextra", "-Werror",
                *shlex.split(os.environ.get("CFLAGS", "")),
                str(HERE / "test_runtime.c"), str(PROBE / "runtime_probe.c"), "-o", str(binary),
            ]
            subprocess.run(command, check=True)
            data = json.loads(subprocess.check_output([str(binary)], text=True))
            self.assertEqual(data["backend"], "vulkan")
            self.assertEqual(data["fps_milli"], 50000)
            self.assertEqual(data["p95_ms_bucket"], 16)
            self.assertEqual(data["p99_ms_bucket"], 45)
            self.assertEqual(data["draw_mean_us"], 100)
            self.assertEqual(data["present_mean_us"], 1000)
            self.assertEqual(data["textures"]["created"], data["textures"]["destroyed"])
            self.assertEqual(data["textures"]["live"], 0)
            self.assertFalse(data["memory"]["growth_warning"])
            self.assertEqual(data["exit_code"], 0)


class StagingTests(unittest.TestCase):
    def test_both_backends(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            template = root / "android-project"
            (template / "app" / "jni").mkdir(parents=True)
            (template / "app" / "build.gradle").write_text(
                "defaultConfig {\nversionCode 1\nversionName \"1.0\"\nabiFilters 'arm64-v8a'\n}\n",
                encoding="utf-8")
            for backend in ("opengles2", "vulkan"):
                target = root / "build-mobile-probe" / backend
                stage(template, target, backend)
                gradle = (target / "app" / "build.gradle").read_text()
                cmake = (target / "app" / "jni" / "CMakeLists.txt").read_text()
                self.assertIn(f'applicationId "org.libsdl.probe.{backend}"', gradle)
                self.assertIn('versionName "0.5.0"', gradle)
                self.assertIn("versionCode 5", gradle)
                self.assertIn("runtime_probe.c", cmake)
                self.assertIn("ANDROID_ABI STREQUAL", cmake)
                self.assertIn(f'PROBE_RENDERER=\\"{backend}\\"', cmake)
                self.assertIn("../../../..", cmake)
            self.assertNotIn("0.5.0", (template / "app" / "build.gradle").read_text())

    def test_reject_changed_template(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "source"
            (source / "app").mkdir(parents=True)
            (source / "app" / "build.gradle").write_text("wrong template")
            with self.assertRaises(RuntimeError):
                stage(source, Path(tmp) / "target", "vulkan")


class ApkTests(unittest.TestCase):
    @staticmethod
    def make_apk(path, machine=183, abi="arm64-v8a", include_sdl=True):
        header = bytearray(64)
        header[:7] = b"\x7fELF\x02\x01\x01"
        struct.pack_into("<HH", header, 16, 3, machine)
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("AndroidManifest.xml", b"fixture")
            archive.writestr("classes.dex", b"fixture")
            archive.writestr(f"lib/{abi}/libmain.so", header)
            if include_sdl:
                archive.writestr(f"lib/{abi}/libSDL3.so", header)

    def test_arm64_fixture(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "fixture.apk"
            self.make_apk(apk)
            self.assertEqual(len(verify(apk)), 2)

    def test_reject_invalid_elf_machine(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "fixture.apk"
            self.make_apk(apk, machine=62)
            with self.assertRaisesRegex(ValueError, "AArch64"):
                verify(apk)

    def test_reject_wrong_abi(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "fixture.apk"
            self.make_apk(apk, abi="x86_64")
            with self.assertRaisesRegex(ValueError, "missing"):
                verify(apk)

    def test_reject_missing_sdl(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "fixture.apk"
            self.make_apk(apk, include_sdl=False)
            with self.assertRaisesRegex(ValueError, "libSDL3"):
                verify(apk)


if __name__ == "__main__":
    unittest.main(verbosity=2)
