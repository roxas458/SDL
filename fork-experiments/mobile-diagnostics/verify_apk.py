"""Check ARM64 diagnostic APK structure; not a signature/install test."""
import argparse
from pathlib import Path
import struct
import zipfile


def verify(path):
    with zipfile.ZipFile(path) as apk:
        names = apk.namelist()
        if len(set(names)) != len(names):
            raise ValueError("duplicate ZIP entries")
        for required in ("AndroidManifest.xml", "classes.dex",
                         "lib/arm64-v8a/libmain.so", "lib/arm64-v8a/libSDL3.so"):
            if required not in names:
                raise ValueError(f"missing {required}")
        libraries = [name for name in names if name.startswith("lib/") and name.endswith(".so")]
        for name in libraries:
            if not name.startswith("lib/arm64-v8a/"):
                raise ValueError(f"unexpected ABI: {name}")
            with apk.open(name) as so:
                header = so.read(64)
            if (len(header) != 64 or header[:7] != b"\x7fELF\x02\x01\x01"
                    or struct.unpack_from("<HH", header, 16) != (3, 183)):
                raise ValueError(f"not an ELF64 little-endian AArch64 shared object: {name}")
        bad = apk.testzip()
        if bad:
            raise ValueError(f"CRC mismatch: {bad}")
        return libraries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path)
    args = parser.parse_args()
    try:
        libraries = verify(args.apk)
    except (OSError, ValueError, zipfile.BadZipFile) as exc:
        parser.exit(1, f"APK check failed: {exc}\n")
    print(f"ARM64 structure OK ({len(libraries)} native libraries); signature and runtime not checked.")
    for name in libraries:
        print(name)


if __name__ == "__main__":
    main()
