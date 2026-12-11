#!/usr/bin/env python3
"""Exercise the tuner's sound control and screen in the host simulator."""
import pathlib
import subprocess
import sys
import tempfile
import wave

ROOT = pathlib.Path(__file__).resolve().parents[1]


def run(directory, name, script, seconds, store):
    events = directory / f"{name}.txt"
    events.write_text(script)
    result = subprocess.run(
        [sys.executable, str(ROOT / "opengp5/tools/simulate.py"), str(ROOT),
         "--seconds", str(seconds), "--script", str(events), "--store", str(store),
         "--out", str(directory / f"{name}.wav"), "--shots", str(directory / name)],
        cwd=ROOT, capture_output=True, text=True,
    )
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)


def peak(path, start, end):
    with wave.open(str(path)) as audio:
        audio.setpos(int(start * audio.getframerate()))
        data = audio.readframes(int((end - start) * audio.getframerate()))
    return max(abs(int.from_bytes(data[index:index + 3], "little", signed=True))
               for index in range(0, len(data), 6))


def screen(directory, name):
    for extension in ("png", "ppm"):
        path = directory / f"{name}.{extension}"
        if path.exists():
            return path.read_bytes()
    raise AssertionError(f"missing screen {name}")


with tempfile.TemporaryDirectory() as temporary:
    directory = pathlib.Path(temporary)
    store = directory / "store.bin"
    run(directory, "control", """\
0.1 foot down
0.7 foot up
0.8 shot tuner
0.9 para turn 1
1.0 shot muted
1.4 set Bypass_sound Guitar
1.5 shot external_bypass
1.8 para turn -1
1.9 shot bypass
2.2 para turn 1
2.3 shot muted_again
3.4 shot restored
""", 4.5, store)
    audio = directory / "control.wav"
    assert peak(audio, 1.1, 1.3) == 0
    assert peak(audio, 1.5, 1.7) > 0
    assert peak(audio, 2.4, 2.6) == 0
    shots = directory / "control"
    assert screen(shots, "muted") == screen(shots, "muted_again")
    assert screen(shots, "external_bypass") == screen(shots, "bypass")
    assert screen(shots, "muted") != screen(shots, "bypass")
    assert screen(shots, "restored") != screen(shots, "muted")

    run(directory, "restart", """\
0.1 foot down
0.7 foot up
0.9 para turn -1
1.0 shot bypass
1.2 para turn 1
1.3 para click
1.5 foot down
2.1 foot up
2.2 shot reopened
""", 2.4, store)
    audio = directory / "restart.wav"
    assert peak(audio, 0.75, 0.85) == 0
    assert peak(audio, 1.0, 1.1) > 0
    assert screen(directory / "restart", "bypass") == screen(shots, "bypass")
    assert screen(directory / "restart", "reopened") != screen(shots, "muted")

print("ALL OK")