#!/usr/bin/env python3
"""Regenerate the simulator screenshots embedded in docs/ui-flow.md."""

import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SCREEN_NAMES = (
    "preset-main",
    "preset-list",
    "nam-page",
    "capture-list",
    "cab-page",
    "ir-list",
    "tone-page",
    "tone-edit",
    "tone-adjust",
    "reset-menu",
    "reset-menu-name",
    "reset-menu-color",
    "preset-color-adjust",
    "preset-name-adjust",
    "reset-menu-clear",
    "tuner-bypass",
    "volume",
)
CONTROLS = """\
0.10 set Capture 1
0.20 set Input 28
0.20 set Gate 34
0.20 set Bass 16
0.20 set Mid 10
0.20 set Treble 17
0.20 set Output 28
0.80 set IR 1
1.00 preset save 1
1.20 preset load 1
1.40 shot preset-main
1.60 para click
1.80 shot preset-list
2.00 para click
2.20 para turn 1
2.40 shot nam-page
2.60 para click
2.80 shot capture-list
3.00 para click
3.20 para turn 1
3.40 shot cab-page
3.60 para click
3.80 shot ir-list
4.00 para click
4.20 para turn 1
4.40 shot tone-page
4.60 para click
4.80 shot tone-edit
5.00 para turn 2
5.20 para click
5.40 para turn 4
5.60 shot tone-adjust
5.80 para click
6.00 para turn -2
6.20 para click
6.40 para turn 1
6.60 para hold
7.50 shot reset-menu
7.70 para turn 1
7.80 shot reset-menu-name
7.90 para click
8.10 para turn 1
8.30 shot preset-name-adjust
8.50 para click
8.70 para turn 1
8.80 shot reset-menu-color
8.90 para click
9.10 para turn 1
9.30 shot preset-color-adjust
9.50 para click
9.70 para turn 1
9.90 shot reset-menu-clear
10.10 knob 180
10.30 shot volume
10.50 foot down
11.10 shot tuner-bypass
11.50 foot up
"""


def capture_fixture():
    source = (ROOT / "default_capture.inc").read_text()
    match = re.search(r"\ba2r_default_capture\[(\d+)\]\s*=\s*\{(.*?)\};", source, re.S)
    if not match:
        raise ValueError("could not find a2r_default_capture in default_capture.inc")
    words = [int(value, 16) for value in re.findall(r"0x[0-9a-fA-F]+", match.group(2))]
    if len(words) != int(match.group(1)):
        raise ValueError(f"expected {match.group(1)} capture words, found {len(words)}")
    blob = bytearray(struct.pack(f"<{len(words)}I", *words))
    name = b"Marshall JCM 800 - Crunc"
    blob[44:68] = name.ljust(24, b"\0")
    blob[8:12] = struct.pack("<I", zlib.crc32(blob[12:]) & 0xffffffff)
    return bytes(blob)


def main():
    sim = ROOT / "opengp5/tools/simulate.py"
    if not sim.is_file():
        sys.exit("OpenGP5 simulator is missing; initialize the opengp5 submodule first")

    shots = ROOT / "build/sim/ui-flow-shots"
    output = ROOT / "build/sim/ui-flow.wav"
    destination = ROOT / "docs/screens/ui-flow"
    shots.mkdir(parents=True, exist_ok=True)
    destination.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="nam-ui-flow-") as temp:
        temp = Path(temp)
        files = temp / "files"
        files.mkdir()
        (files / "tone-01").write_bytes(capture_fixture())
        taps = [0.8] + [0.0] * 31
        cab = struct.pack("<4sIII32f", b"CAB1", len(taps), 48000, 0, *taps) + b"Marshall 4x12 Greenbacks\0"
        (files / "cab-01").write_bytes(cab)
        controls = temp / "controls.txt"
        controls.write_text(CONTROLS)

        subprocess.run(
            [
                sys.executable,
                str(sim),
                ".",
                "--seconds",
                "12",
                "--script",
                str(controls),
                "--files",
                str(files),
                "--store",
                str(temp / "store.bin"),
                "--out",
                str(output),
                "--shots",
                str(shots),
            ],
            cwd=ROOT,
            check=True,
        )

    missing = [name for name in SCREEN_NAMES if not (shots / f"{name}.png").is_file()]
    if missing:
        if any((shots / f"{name}.ppm").is_file() for name in missing):
            sys.exit("PNG screenshots need Pillow; install it with: python3 -m pip install pillow")
        sys.exit(f"simulator did not produce expected screenshots: {', '.join(missing)}")

    for name in SCREEN_NAMES:
        shutil.copyfile(shots / f"{name}.png", destination / f"{name}.png")
    print(f"Updated {len(SCREEN_NAMES)} screenshots in {destination.relative_to(ROOT)}")


if __name__ == "__main__":
    main()