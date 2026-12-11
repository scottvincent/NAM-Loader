#!/usr/bin/env python3
"""Check that menu screens redraw after being replaced in the host simulator."""
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]


def screen(directory, name):
    for extension in ("png", "ppm"):
        path = directory / f"{name}.{extension}"
        if path.exists():
            return path.read_bytes()
    raise AssertionError(f"missing screen {name}")


with tempfile.TemporaryDirectory() as temporary:
    directory = pathlib.Path(temporary)
    script = directory / "controls.txt"
    script.write_text("""\
0.1 preset save 1
0.3 para hold
1.2 para turn 1
1.3 para click
1.6 shot name_first
1.8 para click
2.1 para click
2.4 shot name_second
2.6 para click
2.9 para turn 1
3.1 para click
3.4 shot color_first
3.6 para click
3.9 para click
4.2 shot color_second
4.3 knob 128
5.6 shot color_after_volume
5.8 para click
6.0 para turn -1
6.2 para click
6.4 shot name_after_color
6.5 knob 200
6.7 shot name_volume
7.7 shot name_after_volume
7.9 foot down
8.5 foot up
8.7 para click
8.9 shot name_after_tuner
9.0 para click
9.2 para turn 1
9.4 para click
9.6 knob 128
9.7 knob 200
9.9 shot color_volume
10.9 shot color_restored
11.2 para click
11.4 para turn -2
11.6 para click
11.8 para turn -1
12.0 para click
12.2 para turn 3
12.3 knob 128
12.4 knob 200
12.6 shot tone_volume
13.7 shot tone_before
13.9 para click
14.1 shot tone_adjust_first
14.3 para click
14.5 shot tone_back
14.7 para click
14.9 shot tone_adjust_second
15.1 knob 100
16.3 shot tone_adjust_after_volume
16.5 para click
16.7 shot tone_back_again
""")
    result = subprocess.run(
        [sys.executable, str(ROOT / "opengp5/tools/simulate.py"), str(ROOT),
         "--seconds", "16.9", "--script", str(script), "--out", str(directory / "audio.wav"),
         "--shots", str(directory / "shots")],
        cwd=ROOT, capture_output=True, text=True,
    )
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    shots = directory / "shots"
    failures = []
    for first, second in (("name_first", "name_second"), ("color_first", "color_second"),
                          ("color_first", "color_after_volume"), ("name_first", "name_after_color"),
                          ("name_first", "name_after_volume"), ("name_first", "name_after_tuner"),
                          ("name_volume", "color_volume"), ("color_first", "color_restored"),
                          ("name_volume", "tone_volume"), ("tone_before", "tone_back"),
                          ("tone_before", "tone_back_again"), ("tone_adjust_first", "tone_adjust_second"),
                          ("tone_adjust_first", "tone_adjust_after_volume")):
        if screen(shots, first) != screen(shots, second):
            failures.append(f"{second} differs from {first}")
    if failures:
        raise AssertionError("; ".join(failures))

print("ALL OK")