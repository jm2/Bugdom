#!/usr/bin/env python3
"""Exercise real startup, level loading, rendering and teardown headlessly.

Usage: StartupSmokeTests.py <path-to-Bugdom-binary> [--dump-dir DIR] [--levels 0,1,...] [--screens a,b]

Runs the game under SDL's offscreen video driver and dummy audio driver with the
BUGDOM_SMOKE_* environment hooks (see src/Headers/smoketest.h). Each level or menu
screen must render its frame budget and exit cleanly, with no sanitizer reports.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ALL_LEVELS = list(range(10))
ALL_SCREENS = ["title", "mainmenu", "settings", "levelselect", "highscores", "fileselect", "bonus", "paused"]


def run(binary: Path, extra_env: dict[str, str], marker: str, label: str, timeout: int) -> str:
    with tempfile.TemporaryDirectory(prefix="bugdom-smoke-") as scratch:
        env = os.environ.copy()
        env.update(
            SDL_VIDEODRIVER="offscreen",
            SDL_AUDIODRIVER="dummy",
            LIBGL_ALWAYS_SOFTWARE="1",
            HOME=scratch,
            XDG_CONFIG_HOME=scratch,
            XDG_DATA_HOME=scratch,
            XDG_CACHE_HOME=scratch,
            UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1",
            # Mesa keeps process-lifetime allocations after SDL unloads the driver.
            ASAN_OPTIONS="halt_on_error=1:detect_leaks=0",
        )
        env.update(extra_env)
        result = subprocess.run([str(binary)], env=env, cwd=binary.parent,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, errors="replace", timeout=timeout)
        output = result.stdout
        failed = (result.returncode != 0 or marker not in output
                  or "ERROR: AddressSanitizer" in output or "runtime error:" in output
                  or "Shader compile error" in output or "Shader link error" in output
                  or "GL error" in output)
        if failed:
            tail = "\n".join(line for line in output.splitlines() if "InstallSoundInChannel" not in line)[-6000:]
            raise AssertionError(f"Smoke run '{label}' failed (exit {result.returncode}):\n{tail}")
        print(f"PASS: {label}", flush=True)
        return output


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=Path)
    parser.add_argument("--dump-dir", type=Path)
    parser.add_argument("--levels", default=",".join(map(str, ALL_LEVELS)))
    parser.add_argument("--screens", default=",".join(ALL_SCREENS))
    parser.add_argument("--frames", type=int, default=60)
    parser.add_argument("--touch", action="store_true", help="force the touch overlay on")
    parser.add_argument("--cursor", action="store_true",
                        help="draw the gamepad menu cursor used on platforms without a system cursor")
    parser.add_argument("--timeout", type=int, default=240)
    args = parser.parse_args()

    binary = args.binary.resolve()
    if args.dump_dir:
        args.dump_dir.mkdir(parents=True, exist_ok=True)

    def env_for(kind: str, value: str) -> dict[str, str]:
        env = {kind: value, "BUGDOM_SMOKE_FRAMES": str(args.frames)}
        if args.touch:
            env["BUGDOM_SMOKE_TOUCH"] = "1"
        if args.cursor:
            env["BUGDOM_SMOKE_CURSOR"] = "1"
        if args.dump_dir:
            name = f"level{value}" if kind == "BUGDOM_SMOKE_LEVEL" else value
            env["BUGDOM_SMOKE_DUMP"] = str((args.dump_dir / f"{name}.ppm").resolve())
        return env

    for level in filter(None, args.levels.split(",")):
        run(binary, env_for("BUGDOM_SMOKE_LEVEL", level), f"SMOKE: level {level} rendered", f"level {level}", args.timeout)
    for screen in filter(None, args.screens.split(",")):
        run(binary, env_for("BUGDOM_SMOKE_SCREEN", screen), f'SMOKE: screen "{screen}" rendered', f"screen {screen}", args.timeout)
    return 0


if __name__ == "__main__":
    sys.exit(main())
