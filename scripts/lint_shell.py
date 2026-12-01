"""Runs shellcheck on every .sh file in the repository, and fails on any finding.

The rules are the defaults plus the optional checks in .shellcheckrc. Set
BRACE_SHELLCHECK to pick the binary; otherwise PATH is searched, then the
scripts folders of the Python running this file (where pip puts shellcheck-py).
"""

import os
import shutil
import subprocess
import sys
import sysconfig
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKIPPED_FOLDERS = {"build", "out", "node_modules"}
INSTALL_HINT = (
    "python -m pip install --user --require-hashes -r scripts/shellcheck-requirements.txt"
)


def shell_scripts():
    for folder, subfolders, files in os.walk(ROOT):
        subfolders[:] = sorted(d for d in subfolders if d not in SKIPPED_FOLDERS and not d.startswith("."))
        yield from (Path(folder, name) for name in sorted(files) if name.endswith(".sh"))


def find_shellcheck():
    override = os.environ.get("BRACE_SHELLCHECK")
    if override:
        return override
    found = shutil.which("shellcheck")
    if found:
        return found
    for scheme in (sysconfig.get_default_scheme(), sysconfig.get_preferred_scheme("user")):
        found = shutil.which("shellcheck", path=sysconfig.get_path("scripts", scheme))
        if found:
            return found
    return None


def main():
    shellcheck = find_shellcheck()
    if shellcheck is None:
        print(f"error: shellcheck not found. Install it with `{INSTALL_HINT}`.", file=sys.stderr)
        return 1
    files = [str(p.relative_to(ROOT)) for p in shell_scripts()]
    if not files:
        print("No shell scripts found.")
        return 0
    result = subprocess.run([shellcheck, "--severity=style", *files], cwd=ROOT, check=False)
    if result.returncode == 0:
        print(f"shellcheck: {len(files)} files checked, no findings.")
    return result.returncode


if __name__ == "__main__":
    sys.exit(main())
