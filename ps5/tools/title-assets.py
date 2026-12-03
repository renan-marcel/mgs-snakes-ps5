"""PS5: the title's own art, music and name from ps5/menu/ (the owner's files: git-ignored, never in the repository).

    python ps5/tools/title-assets.py [--at9-tool PATH] [--audio-start S] [--audio-duration S]

ps5/menu/ holds:
    icon0.png (or .jpg)      the launcher tile: square, made 512x512 PNG
    pic0.png (or .jpg)       the selected-app background, 16:9: made 3840x2160 BC7 DDS
    pic1.png (or .jpg)       the launch background (optional; pic0's otherwise)
    snd0.at9                 the selection music, ready ATRAC9 (48 kHz stereo, at most 2 MiB), used as it is
    title.txt                the name the console shows (one line, UTF-8)
It writes ps5/menu/sce_sys/ (icon0.png, pic0.dds, pic1.dds, snd0.at9, title.txt), which ps5/tools/link.sh lays over
ps5/game/sce_sys when it makes the game's title folder. Without ps5/menu/sce_sys the build uses the repository's own.

Music: the console takes only ATRAC9. With no snd0.at9 in ps5/menu the title has no music; an ATRAC9 encoder you may
legally use (--at9-tool, at9tool-style: -e -br 192 -wholeloop IN.wav OUT.at9) makes one from a WAV in ps5/menu.

Needs Pillow and a C++ compiler (LLVM clang++ on Windows, or clang++/g++ on PATH) for ps5/tools/bc7enc.cpp.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image

root = Path(__file__).resolve().parents[2]
menu = root / "ps5" / "menu"
out = menu / "sce_sys"
build = root / "build" / "tools"


def fail(message):
    sys.exit(f"title-assets: {message}")


def source(stem, required=True):
    for ext in (".png", ".jpg", ".jpeg"):
        p = menu / (stem + ext)
        if p.is_file():
            return p
    if required:
        fail(f"no {stem}.png or .jpg in {menu}")
    return None


def compiler():
    for c in (shutil.which("clang++"), r"C:\Program Files\LLVM\bin\clang++.exe", shutil.which("g++")):
        if c and Path(c).is_file():
            return c
    fail("no C++ compiler (clang++ or g++) for bc7enc")


def bc7enc():
    exe = build / ("bc7enc.exe" if os.name == "nt" else "bc7enc")
    src = root / "ps5" / "tools" / "bc7enc.cpp"
    if not exe.is_file() or exe.stat().st_mtime < src.stat().st_mtime:
        build.mkdir(parents=True, exist_ok=True)
        subprocess.run([compiler(), "-std=c++17", "-O2", "-D_CRT_SECURE_NO_WARNINGS", str(src), "-o", str(exe)], check=True)
    return exe


def fit(image, width, height):
    """scaled to cover width x height, the excess cropped evenly (16:9 art: scaled only)"""
    image = image.convert("RGBA")
    scale = max(width / image.width, height / image.height)
    size = (max(width, round(image.width * scale)), max(height, round(image.height * scale)))
    image = image.resize(size, Image.LANCZOS)
    left, top = (size[0] - width) // 2, (size[1] - height) // 2
    return image.crop((left, top, left + width, top + height))


def background(path, name):
    image = fit(Image.open(path), 3840, 2160)
    if image.getextrema()[3][0] < 255:  # (the Shell shows no transparency: flattened on black)
        flat = Image.new("RGBA", image.size, (0, 0, 0, 255))
        flat.alpha_composite(image)
        image = flat
    with tempfile.TemporaryDirectory() as work:
        raw = Path(work) / (name + ".rgba")
        raw.write_bytes(image.tobytes())
        subprocess.run([str(bc7enc()), str(raw), "3840", "2160", str(out / (name + ".dds"))], check=True)
    data = (out / (name + ".dds")).read_bytes()
    assert data[:4] == b"DDS " and struct.unpack_from("<I", data, 128)[0] == 98
    assert len(data) == 148 + (3840 // 4) * (2160 // 4) * 16


def check_at9(path):
    data = path.read_bytes()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        fail(f"{path.name} is not a RIFF/WAVE (ATRAC9) file")
    if len(data) > 2 * 1024 * 1024:
        fail(f"{path.name} is {len(data):,} bytes; the console takes at most 2 MiB")
    fmt = data.find(b"fmt ")
    if fmt < 0:
        fail(f"{path.name} has no fmt chunk")
    tag, channels, rate = struct.unpack_from("<HHI", data, fmt + 8)
    if rate != 48000 or channels not in (1, 2):
        fail(f"{path.name}: {rate} Hz, {channels} channels (the console wants 48 kHz, mono or stereo)")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--at9-tool", help="an ATRAC9 encoder you may legally use (makes snd0.at9 from snd0.wav)")
    args = ap.parse_args()
    if not menu.is_dir():
        fail(f"no {menu}")
    out.mkdir(exist_ok=True)

    icon = fit(Image.open(source("icon0")), 512, 512)
    icon.save(out / "icon0.png", optimize=True)
    print(f"{out / 'icon0.png'}: 512x512")

    pic0 = source("pic0")
    background(pic0, "pic0")
    background(source("pic1", required=False) or pic0, "pic1")

    at9 = menu / "snd0.at9"
    wav = menu / "snd0.wav"
    if not at9.is_file() and args.at9_tool:
        if not wav.is_file():
            fail("--at9-tool needs ps5/menu/snd0.wav (48 kHz stereo 16-bit, the excerpt to loop)")
        subprocess.run([args.at9_tool, "-e", "-br", "192", "-wholeloop", str(wav), str(at9)], check=True)
    if at9.is_file():
        check_at9(at9)
        shutil.copyfile(at9, out / "snd0.at9")
        print(f"{out / 'snd0.at9'}: {at9.stat().st_size:,} bytes")
    else:
        (out / "snd0.at9").unlink(missing_ok=True)
        print("no snd0.at9 in ps5/menu: the title has no selection music (the console takes only ATRAC9)")

    title = menu / "title.txt"
    if title.is_file():
        name = title.read_text(encoding="utf-8").strip().splitlines()[0].strip()
        if not name:
            fail("title.txt is empty")
        (out / "title.txt").write_text(name + "\n", encoding="utf-8")
        print(f"title: {name}")
    else:
        (out / "title.txt").unlink(missing_ok=True)


if __name__ == "__main__":
    main()
