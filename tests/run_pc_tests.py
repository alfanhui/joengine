#!/usr/bin/env python3
"""The samples compiled for a PC (Compiler/COMMON/jo_pc_build.sh) and run without a window, their pictures compared with
the ones Mednafen gave (tests/golden/samples, made by run_tests.py --approve).

  run_pc_tests.py                 every sample
  run_pc_tests.py --only fog map  the samples whose name has one of the words
  run_pc_tests.py --no-build      the programs of the last run
  run_pc_tests.py --approve       record the results as the expected ones (tests/golden/pc_samples.json), to commit

The PC doesn't take the Saturn's time to load and to draw: an animation isn't at the same moment. So each sample is
photographed at several moments, and the closest pair counts. What's left is known per sample (pc_samples.json: the
state, the pixels that differ in %): the test fails when a sample gets worse than that. The numbers aren't a judgment:
an animated sample can differ by 40 % and be right. The pictures: Samples/<name>/build_pc/test_*.bmp
"""

import argparse
import concurrent.futures
import glob
import itertools
import json
import os
import re
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from harness import build, media  # noqa: E402

TESTS_DIR = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(TESTS_DIR)
EXPECTED = os.path.join(TESTS_DIR, "golden", "pc_samples.json")
MOMENTS = (350, 450, 550, 700, 1000, 1150)  # VBLANK of the pictures
THRESHOLD = 40      # of a component: Mednafen's colors aren't the PC's to the bit
TOLERANCE = 0.5     # % of the pixels, more than expected
TOGETHER = max(1, (os.cpu_count() or 4) // 3)    # samples at once, 3 compilers each


def find_bash():
    """Git's own on Windows (the bash of System32 is WSL's)"""
    if os.name != "nt":
        return "bash"
    git = shutil.which("git")
    for up in ("..", os.path.join("..", ".."), os.path.join("..", "..", "..")):
        path = os.path.normpath(os.path.join(os.path.dirname(git or ""), up, "bin", "bash.exe"))
        if git and os.path.exists(path):
            return path
    sys.exit("Git Bash not found")


def read_bmp(path):
    """A picture of the PC program (--shot): 32 bits"""
    with open(path, "rb") as f:
        b = f.read()
    start, = struct.unpack("<I", b[10:14])
    width, height = struct.unpack("<ii", b[18:26])
    n = struct.unpack("<H", b[28:30])[0] // 8
    stride = (width * n + 3) // 4 * 4
    rows = []
    for y in range(abs(height)):
        line = b[start + (y if height < 0 else height - 1 - y) * stride:][:width * n]
        rgb = bytearray(width * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = line[2::n], line[1::n], line[0::n]
        rows.append(bytes(rgb))
    return media.Image(width, abs(height), b"".join(rows))


def saturn_size(image, border=False):
    """A picture as 320 x 240. border: Mednafen's of 704 x 480, where the modes of 320 and 640 pixels are drawn on 640"""
    if (image.width, image.height) == (320, 240):
        return image
    left = 32 if border and image.width == 704 else 0
    step = (image.width - 2 * left) / 320
    return media.Image(320, 240, b"".join(
        bytes(c for x in range(320) for c in image.pixel(left + int(x * step), y * image.height // 240)) for y in range(240)))


def program_of(folder):
    names = {"nt": "64/*.exe"}.get(os.name, "mac/*" if sys.platform == "darwin" else "linux/*")
    found = [p for p in glob.glob(os.path.join(glob.escape(folder), "build_pc", names))
             if os.access(p, os.X_OK) and not os.path.basename(p).startswith("test_") and "." not in os.path.basename(p).replace(".exe", "")]
    return found[0] if found else None


def test(folder, args, bash, engine_too=False):
    """(state, difference in % or None, a word about it)"""
    name = os.path.basename(folder)
    out = os.path.join(folder, "build_pc")
    if not args.no_build:
        shutil.rmtree(out, ignore_errors=True)
        r = subprocess.run([bash, "../../Compiler/COMMON/jo_pc_build.sh"], cwd=folder, capture_output=True, text=True, errors="replace",
                           env=dict(os.environ, JO_PC_OBJECTS=os.path.join(TESTS_DIR, "_work", "pc_objects").replace("\\", "/"), JO_PC_JOBS="12" if engine_too else "3", JO_PC_NO_TESTS="" if engine_too else "1"))
        if r.returncode:
            text = r.stdout + r.stderr
            log = re.search(r"error: .*|undefined reference.*", text) or re.search("FAILED.*", text)
            return "not built", None, log[0][:150] if log else text[-150:]
    program = program_of(folder)
    if program is None:
        return "not built", None, ""
    shots = []
    for m in MOMENTS:
        shots += ["--shot", "%d:build_pc/test_%d.bmp" % (m, m)]
    try:
        r = subprocess.run([os.path.abspath(program), "--hidden", "--disc", "build_pc/game.iso", "--saves", "build_pc/saves",
                            "--frames", str(MOMENTS[-1] + 10)] + shots, cwd=folder, capture_output=True, text=True, errors="replace", timeout=180)
    except subprocess.TimeoutExpired:
        return "stuck", None, ""
    said = [x for x in (r.stdout + r.stderr).splitlines() if re.search("ERROR|CRASH|STUCK", x)]
    if r.returncode or said:
        return "stopped", None, said[0][:150] if said else "exit code %d" % r.returncode
    pictures = [read_bmp(p) for p in (os.path.join(out, "test_%d.bmp" % m) for m in MOMENTS) if os.path.exists(p)]
    if not pictures:
        return "stopped", None, "it ended by itself, no picture"
    best = None
    for path in sorted(glob.glob(os.path.join(TESTS_DIR, "golden", "samples", build.slug(name), "frame_*.png")))[:2]:
        golden = media.read_png(path)
        for p in pictures:
            count, _ = media.compare_images(saturn_size(golden, p.width in (320, 640)), saturn_size(p), THRESHOLD)
            best = count if best is None else min(best, count)
    return "runs", None if best is None else round(best * 100 / (320 * 240), 1), "" if best is not None else "no reference"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only", nargs="+", default=[])
    parser.add_argument("--no-build", action="store_true")
    parser.add_argument("--approve", action="store_true")
    args = parser.parse_args()
    try:
        with open(EXPECTED, encoding="utf-8") as f:
            expected = json.load(f)
    except OSError:
        expected = {}
    bash = find_bash()
    failed = 0
    folders = [f for f in sorted(glob.glob(os.path.join(REPO, "Samples", "*"))) if os.path.exists(os.path.join(f, "makefile")) and
               (not args.only or any(w in os.path.basename(f) for w in args.only))]
    pool = concurrent.futures.ProcessPoolExecutor(TOGETHER)
    # (the first one alone: it makes the objects of pc/, that all have, and runs the engine's own small tests)
    results = itertools.chain([test(folders[0], args, bash, True)] if folders else [],
                              pool.map(test, folders[1:], [args] * len(folders), [bash] * len(folders)))
    for folder, result in zip(folders, results):
        name = os.path.basename(folder)
        state, difference, about = result
        was = expected.get(name)
        verdict = "ok"
        if was is None:
            verdict = "NEW"
        elif state != was["state"]:
            verdict = "better" if state == "runs" else "WORSE"
        elif difference is not None and was["difference"] is not None and difference > was["difference"] + TOLERANCE:
            verdict = "WORSE"
        failed += verdict == "WORSE"
        print("%-6s %-40s %-9s %6s  %s" % (verdict, name, state, "" if difference is None else "%.1f%%" % difference, about), flush=True)
        if args.approve:
            expected[name] = {"state": state, "difference": difference}
    if args.approve:
        with open(EXPECTED, "w", encoding="utf-8", newline="\n") as f:
            json.dump(expected, f, indent=1, sort_keys=True)
            f.write("\n")
    print("%d worse than expected" % failed)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
