"""Runs one of the Python test suites for the packaging scripts and installers.

Suites:
  packaging    tests/packaging: release_assets.py and update_packages.py
  install-sh   tests/installers: the fake release and install.sh
  install-ps1  tests/installers: the fake release and install.ps1 (Windows only)

On Windows, install-sh runs inside WSL (BRACE_TEST_WSL_DISTRO, default
Ubuntu-24.04), because install.sh targets Linux and macOS. A suite that
finds no tests fails.
"""

import argparse
import os
import shutil
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
INSTALLER_TESTS = ROOT / "tests" / "installers"
SUITES = {
    "packaging": (ROOT / "tests" / "packaging", ["test_*.py"]),
    "install-sh": (INSTALLER_TESTS, ["test_fake_release.py", "test_install_sh.py"]),
    "install-ps1": (INSTALLER_TESTS, ["test_fake_release.py", "test_install_ps1.py"]),
}
DEFAULT_WSL_DISTRO = "Ubuntu-24.04"
# Variables the install.sh tests read; WSL does not pass Windows variables through.
FORWARDED_TO_WSL = ("BRACE_TEST_SHELLS",)


def run_in_wsl(suite):
    wsl = shutil.which("wsl")
    if wsl is None:
        sys.exit(
            "error: the install.sh tests need WSL on Windows. Install it with "
            f"`wsl --install -d {DEFAULT_WSL_DISTRO}`, or run this suite on Linux or macOS."
        )
    distro = os.environ.get("BRACE_TEST_WSL_DISTRO", DEFAULT_WSL_DISTRO)
    forwarded = [f"{name}={os.environ[name]}" for name in FORWARDED_TO_WSL if name in os.environ]
    command = [wsl, "-d", distro, "--cd", str(ROOT), "--", "env", "PYTHONDONTWRITEBYTECODE=1", *forwarded]
    command += ["python3", "scripts/run_tests.py", suite]
    result = subprocess.run(command, check=False)
    if result.returncode != 0:
        print(
            f"If WSL could not start `{distro}`, install it with `wsl --install -d {distro}` "
            "or set BRACE_TEST_WSL_DISTRO to another distribution that has python3.",
            file=sys.stderr,
        )
    return result.returncode


def require_powershell(name):
    if sys.platform != "win32":
        sys.exit("error: the install.ps1 tests need Windows")
    if shutil.which(name) is None:
        sys.exit(
            f"error: {name} not found. Windows PowerShell 5.1 is `powershell`; install "
            "PowerShell 7 (`pwsh`) with `winget install Microsoft.PowerShell`."
        )
    os.environ["BRACE_TEST_POWERSHELL"] = name


def load_suite(start_dir, patterns):
    suite = unittest.TestSuite()
    for pattern in patterns:
        loader = unittest.TestLoader()
        suite.addTests(loader.discover(str(start_dir), pattern=pattern, top_level_dir=str(start_dir)))
    return suite


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("suite", choices=sorted(SUITES))
    parser.add_argument(
        "--powershell",
        default="powershell",
        help="PowerShell that runs install.ps1: powershell (5.1, default) or pwsh (7)",
    )
    args = parser.parse_args()

    if args.suite == "install-sh" and sys.platform == "win32":
        return run_in_wsl(args.suite)
    if args.suite == "install-ps1":
        require_powershell(args.powershell)

    sys.path[:0] = [str(ROOT / "scripts"), str(INSTALLER_TESTS)]
    start_dir, patterns = SUITES[args.suite]
    result = unittest.TextTestRunner(verbosity=2).run(load_suite(start_dir, patterns))
    if result.testsRun == 0:
        print(f"error: no tests found for {args.suite} in {start_dir}", file=sys.stderr)
        return 1
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
