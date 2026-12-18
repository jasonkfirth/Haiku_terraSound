#!/usr/bin/env python3
"""
Project: Haiku Terra Sound
File: run_pch_i2c_tests.py
Purpose: Exercise the actual PCH transfer functions without target hardware.
Responsibilities: Extract the controller core, compile its mock, and bound execution.
This file intentionally does not validate the native Haiku ABI or device attachment.
"""

import argparse
import shutil
import subprocess
from pathlib import Path


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", default="g++")
    source_path = root / "haiku_overlay/src/add-ons/kernel/busses/i2c/pch/pch_i2c.cpp"
    parser.add_argument("--source", type=Path, default=source_path)
    args = parser.parse_args()
    compiler = shutil.which(args.compiler)
    if compiler is None:
        parser.error("compiler not found")
    source = args.source.read_text(encoding="utf-8")
    # Compile the production functions verbatim. No test copy of their logic.
    marker = "enable_device(pch_i2c_sim_info* bus, bool enable)"
    start = source.rfind("static ", 0, source.index(marker))
    end = source.index("static acpi_status\npch_i2c_scan_parse_callback")
    if start < 0 or end <= start:
        parser.error("controller source boundaries changed")
    output = root / "build/tests/pch-i2c"
    output.mkdir(parents=True, exist_ok=True)
    (output / "pch_transfer_core.h").write_text(source[start:end], encoding="utf-8")
    binary = output / "pch_i2c_transfer_test.exe"
    subprocess.run([
        compiler, "-std=gnu++17", "-O2", "-Wall", "-Wextra", "-Werror",
        "-Wno-unused-function", "-Wno-unused-parameter", "-Wno-sign-compare",
        "-I" + str(output),
        "-I" + str(root / "third_party/upstream/haiku/src/add-ons/kernel/busses/i2c/pch"),
        str(root / "tests/pch_i2c_transfer_test.cpp"), "-o", str(binary)
    ], check=True, timeout=60)
    subprocess.run([str(binary)], check=True, timeout=10)


if __name__ == "__main__":
    main()

# end of run_pch_i2c_tests.py
