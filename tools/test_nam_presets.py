#!/usr/bin/env python3
"""NAM Loader preset persistence through the OpenGP5 host simulator."""
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]

with tempfile.TemporaryDirectory() as tmp:
    d = pathlib.Path(tmp)
    script = d / "presets.txt"
    store = d / "presets.store"
    script.write_text("0.1 set Gate 30\n0.2 preset save 3\n0.3 set Gate 10\n0.4 preset load 3\n")

    result = subprocess.run(
        [sys.executable, str(ROOT / "opengp5/tools/simulate.py"), str(ROOT),
         "--seconds", "1", "--script", str(script), "--store", str(store)],
        cwd=ROOT, capture_output=True, text=True,
    )
    if result.returncode:
        print(result.stdout, result.stderr)
        sys.exit(result.returncode)

    data = store.read_bytes()
    if b"GPV1" not in data:
        print("FAIL: no OpenGP5 platform preset GPV1 record was persisted")
        sys.exit(1)

print("ALL OK")
