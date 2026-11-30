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


def host_cpp_suite(name, program, sources, includes, directory):
    executable = directory / (f"{program}.exe" if os.name == "nt" else program)
    msvc = shutil.which("cl") if os.name == "nt" else None
    compiler = msvc or shutil.which("c++") or shutil.which("g++") or shutil.which("clang++")
    if not compiler:
        print(f"FAIL  {name}: a C++17 compiler is required. "
              "On Windows, use a Visual Studio Developer Command Prompt.")
        return False
    if msvc:
        build = [compiler, "/nologo", "/EHsc", "/std:c++17",
                 *(f"/I{folder}" for folder in includes), *sources, f"/Fe:{executable}"]
    else:
        build = [compiler, "-std=c++17", *(f"-I{folder}" for folder in includes),
                 *sources, "-o", executable]
    return run_suite(name, [build, [executable]], directory)


def board_profiles(directory):
    includes = [FIRMWARE / "src", FIRMWARE / "test" / "host" / "fakes"]
    sources = [FIRMWARE / "src" / "BoardProfiles.cpp",
               FIRMWARE / "test" / "host" / "board_profiles.cpp"]
    return host_cpp_suite("Board profiles", "board-profiles", sources, includes, directory)


def wake_cycle_logic(directory):
    name = "Wake cycle logic"
    # ArduinoJson is header-only; PlatformIO fetches it on the first firmware build.
    arduino_json = sorted((FIRMWARE / ".pio" / "libdeps").glob("*/ArduinoJson/src"))
    if not arduino_json:
        print(f"FAIL  {name}: ArduinoJson not found under {FIRMWARE / '.pio' / 'libdeps'}. "
              "Build the firmware once to fetch ArduinoJson.")
        return False
    src = FIRMWARE / "src"
    sources = [src / "WakeLogic.cpp", src / "DutyLedger.cpp", src / "WakePlanning.cpp",
               src / "ReportQueue.cpp", src / "Marker.cpp",
               FIRMWARE / "test" / "host" / "wake_cycle_logic.cpp"]
    return host_cpp_suite(name, "wake-cycle-logic", sources, [src, arduino_json[0]], directory)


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
            wake_cycle_logic(directory),
        ]
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
