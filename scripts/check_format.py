"""Fails if any member source file is not clang-format clean.

Covers the same files as `brace fmt`: src/, include/, tests/ and examples/ of
every member under apps/ and libs/. Set BRACE_CLANG_FORMAT to pick the binary.
"""

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MEMBER_PARENTS = ("apps", "libs")
SOURCE_DIRS = ("src", "include", "tests", "examples")
EXTENSIONS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}


def member_sources():
    for parent in MEMBER_PARENTS:
        for member in sorted((ROOT / parent).glob("*")):
            for source_dir in SOURCE_DIRS:
                folder = member / source_dir
                if folder.is_dir():
                    yield from sorted(
                        p for p in folder.rglob("*") if p.suffix in EXTENSIONS and p.is_file()
                    )


def main():
    clang_format = os.environ.get("BRACE_CLANG_FORMAT", "clang-format")
    files = [str(p) for p in member_sources()]
    if not files:
        print("No source files found.")
        return 0
    result = subprocess.run([clang_format, "--dry-run", "--Werror", *files], check=False)
    if result.returncode != 0:
        print("Run `clang-format -i` on the files above to fix the formatting.", file=sys.stderr)
    return result.returncode


if __name__ == "__main__":
    sys.exit(main())
