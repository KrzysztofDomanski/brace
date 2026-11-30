"""Runs clang-tidy over every member's src/ files, in parallel.

Needs a configured build folder with compile_commands.json (default build/ci).
Set BRACE_CLANG_TIDY to pick the binary.
"""

import argparse
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def is_member_source(path):
    relative = path.relative_to(ROOT).parts
    return len(relative) > 3 and relative[0] in ("apps", "libs") and relative[2] == "src"


def files_to_lint(build_dir):
    database = build_dir / "compile_commands.json"
    if not database.is_file():
        sys.exit(f"error: {database} not found. Configure first: cmake --preset ci")
    entries = json.loads(database.read_text(encoding="utf-8"))
    files = set()
    for entry in entries:
        path = Path(entry["directory"], entry["file"]).resolve()
        if path.is_relative_to(ROOT) and is_member_source(path):
            files.add(path)
    return sorted(files)


def run_tidy(clang_tidy, build_dir, path):
    result = subprocess.run(
        [clang_tidy, "--quiet", "-p", str(build_dir), str(path)],
        capture_output=True,
        text=True,
        check=False,
    )
    return path, result.returncode, result.stdout + result.stderr


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", default="build/ci")
    args = parser.parse_args()
    build_dir = (ROOT / args.build_dir).resolve()
    clang_tidy = os.environ.get("BRACE_CLANG_TIDY", "clang-tidy")

    files = files_to_lint(build_dir)
    failed = 0
    with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
        for path, code, output in pool.map(lambda p: run_tidy(clang_tidy, build_dir, p), files):
            if code != 0:
                failed += 1
                print(f"--- {path.relative_to(ROOT)}\n{output}")
    print(f"clang-tidy: {len(files)} files checked, {failed} with findings.")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
