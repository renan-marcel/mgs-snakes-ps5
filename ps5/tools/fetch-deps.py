"""PS5 build: fetch the sources Aurora's CMake would download, once, where the network is.

    python -I ps5/tools/fetch-deps.py [--dawn PATH]

The PS5 build runs in WSL, which may have no network; this runs on Windows (or anywhere with network) and
unpacks each dependency at the revision Aurora pins (extern/aurora/extern/CMakeLists.txt,
cmake/AuroraDearImguiProvider.cmake, cmake/AuroraDependencyVersions.cmake), checking the SHA-256 Aurora gives.
It writes build/ps5/deps/deps.cmake: FETCHCONTENT_SOURCE_DIR_<NAME> for each, and FetchContent disconnected.
CMake skips a dependency's PATCH_COMMAND for a source directory given this way; Aurora's patches are for
Android (SDL3) and for clang-cl on ARM64 (zlib-ng), neither of which the PS5 build is.

Dawn is not fetched here: it is the patched tree (patches/dawn), given with --dawn as a WSL path.
"""

import argparse
import hashlib
import io
import shutil
import sys
import tarfile
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build" / "ps5" / "deps"

# (FetchContent name, URL, SHA-256 or None where Aurora gives none)
DEPS = [
    ("SDL", "https://github.com/libsdl-org/SDL/archive/refs/tags/release-3.4.20.tar.gz", None),
    ("imgui", "https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9b-docking.tar.gz",
     "466fdef9b18de15f0bb6e288e3d00ffa3d82200ec458ce5e4f724a161d9528a5"),
    ("abseil-cpp", "https://github.com/abseil/abseil-cpp/archive/refs/tags/20240722.0.tar.gz", None),
    ("xxhash", "https://github.com/Cyan4973/xxHash/archive/refs/tags/v0.8.3.tar.gz",
     "aae608dfe8213dfd05d909a57718ef82f30722c392344583d3f39050c7f29a80"),
    ("fmt", "https://github.com/fmtlib/fmt/archive/refs/tags/12.1.0.tar.gz",
     "ea7de4299689e12b6dddd392f9896f08fb0777ac7168897a244a6d6085043fea"),
    ("ZLIB", "https://github.com/zlib-ng/zlib-ng/archive/refs/tags/2.3.3.tar.gz",
     "f9c65aa9c852eb8255b636fd9f07ce1c406f061ec19a2e7d508b318ca0c907d1"),
    ("PNG", "https://github.com/pnggroup/libpng/archive/refs/tags/v1.6.58.tar.gz",
     "a9d4df463d36a6e5f9c29bd6f4967312d17e996c1854f3511f833924eb1993cf"),
    ("Freetype", "https://files.twilitrealm.dev/freetype-2.14.3.tar.gz",
     "e61b31ab26358b946e767ed7eb7f4bb2e507da1cfefeb7a8861ace7fd5c899a1"),
    ("sqlite3", "https://sqlite.org/2026/sqlite-amalgamation-3510300.zip",
     "acb1e6f5d832484bf6d32b681e858c38add8b2acdfd42ac5df24b8afb46552b4"),
    ("zstd", "https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz",
     "eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3"),
    # (Aurora always adds Tracy's client; TRACY_ENABLE stays off)
    ("tracy", "https://github.com/wolfpld/tracy/archive/refs/tags/v0.14.1.zip",
     "908f3a2917fa86a247abfcf85dcf04bad1db6986a4d40f94b70512f3e9e98d5b"),
    ("nlohmann_json", "https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz", None),
]


def fetch(url):
    request = urllib.request.Request(url, headers={"User-Agent": "ps5-fetch-deps"})
    with urllib.request.urlopen(request, timeout=300) as response:
        return response.read()


def unpack(data, url, target):
    """Unpack an archive whose members share one top folder into target (the top folder dropped)."""
    if target.exists():
        shutil.rmtree(target)
    target.mkdir(parents=True)
    if url.endswith(".zip"):
        archive = zipfile.ZipFile(io.BytesIO(data))
        names = [n for n in archive.namelist() if not n.endswith("/")]
        top = names[0].split("/")[0]
        for name in names:
            rel = name[len(top) + 1:]
            (target / rel).parent.mkdir(parents=True, exist_ok=True)
            (target / rel).write_bytes(archive.read(name))
        return
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:*") as archive:
        members = [m for m in archive.getmembers() if m.isfile() or m.issym() or m.islnk()]
        top = members[0].name.split("/")[0]
        for member in archive.getmembers():
            if member.name == top or not member.name.startswith(top + "/"):
                continue
            member.name = member.name[len(top) + 1:]
            archive.extract(member, target, filter="data")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dawn", default="/mnt/c/Users/Renan/Desktop/Longshot/PS5_Dawn/src",
                        help="the patched Dawn tree, as the PS5 build sees it (WSL path)")
    parser.add_argument("--wsl-root", default="/mnt/c/Users/Renan/Desktop/Longshot/mgs-snakes",
                        help="this repository as the PS5 build sees it (WSL path)")
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    lines = ["# Written by ps5/tools/fetch-deps.py: sources for the PS5 build, fetched beforehand",
             "set(FETCHCONTENT_FULLY_DISCONNECTED ON CACHE BOOL \"\" FORCE)",
             f"set(FETCHCONTENT_SOURCE_DIR_DAWN \"{args.dawn}\" CACHE PATH \"\" FORCE)"]
    for name, url, sha in DEPS:
        target = OUT / name.lower()
        stamp = target / ".fetched"
        if not (stamp.is_file() and stamp.read_text() == url):
            data = fetch(url)
            digest = hashlib.sha256(data).hexdigest()
            if sha and digest != sha:
                sys.exit(f"{url}: sha256 {digest}, expected {sha}")
            unpack(data, url, target)
            stamp.write_text(url)
            print(f"{name}: {url} ({len(data) >> 10} KiB, sha256 {digest[:16]}...)")
        else:
            print(f"{name}: already there")
        wsl = f"{args.wsl_root}/build/ps5/deps/{name.lower()}"
        lines.append(f"set(FETCHCONTENT_SOURCE_DIR_{name.upper()} \"{wsl}\" CACHE PATH \"\" FORCE)")
    (OUT / "deps.cmake").write_bytes(("\n".join(lines) + "\n").encode())
    print(f"wrote {OUT / 'deps.cmake'}")


if __name__ == "__main__":
    main()
