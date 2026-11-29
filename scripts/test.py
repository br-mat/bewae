"""Run the Bewae regression suites from any working directory."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / "code" / "esp_32ard_bewae"


def run_suite(name, commands, directory):
    for command in commands:
        try:
            result = subprocess.run(
                command, cwd=directory, capture_output=True, text=True, errors="replace"
            )
        except OSError as error:
            print(f"FAIL  {name}: {error}")
            return False
        if result.returncode:
            print(f"FAIL  {name}")
            print((result.stdout + result.stderr).rstrip())
            return False
    print(f"PASS  {name}")
    return True


def board_profiles(directory):
    includes = [FIRMWARE / "src", FIRMWARE / "test" / "host" / "fakes"]
    sources = [FIRMWARE / "src" / "BoardProfiles.cpp",
               FIRMWARE / "test" / "host" / "board_profiles.cpp"]
    executable = directory / ("board-profiles.exe" if os.name == "nt" else "board-profiles")
    msvc = shutil.which("cl") if os.name == "nt" else None
    compiler = msvc or shutil.which("c++") or shutil.which("g++") or shutil.which("clang++")
    if not compiler:
        print("FAIL  Board profiles: a C++17 compiler is required. "
              "On Windows, use a Visual Studio Developer Command Prompt.")
        return False
    if msvc:
        build = [compiler, "/nologo", "/EHsc", "/std:c++17",
                 *(f"/I{folder}" for folder in includes), *sources, f"/Fe:{executable}"]
    else:
        build = [compiler, "-std=c++17", *(f"-I{folder}" for folder in includes),
                 *sources, "-o", executable]
    return run_suite("Board profiles", [build, [executable]], directory)


def main():
    with tempfile.TemporaryDirectory(prefix="bewae-tests-") as temporary:
        directory = Path(temporary)
        results = [
            run_suite("Node-RED config API and UI logic",
                      [["node", ROOT / "node-red-flows" / "test_config_api.js"]], directory),
            run_suite("Pi weather and irrigation multipliers",
                      [[sys.executable, "-B", "-m", "unittest", "discover", "-s",
                        ROOT / "code" / "pi_scripts", "-p", "test_multiplier.py", "-q"]], directory),
            board_profiles(directory),
        ]
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
