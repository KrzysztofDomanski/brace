"""Builds the stub brace.exe that the install.ps1 tests put in fake releases.

The stub prints `brace <version>` like the real binary. Called with `--wait`
it sleeps for a minute instead, so a test can keep the installed file in use.
It is compiled with the C# compiler of .NET Framework 4, which every Windows
10 and 11 machine and the GitHub Windows runners have.

Reads WINDIR to find the compiler.
"""

import os
import subprocess
from pathlib import Path

import release_assets

WAIT_SECONDS = 60
SOURCE = """\
class BraceStub
{{
    static int Main(string[] args)
    {{
        if (args.Length > 0 && args[0] == "--wait")
        {{
            System.Threading.Thread.Sleep({wait_ms});
            return 0;
        }}
        System.Console.WriteLine("brace {version}");
        return 0;
    }}
}}
"""


class StubBuildError(RuntimeError):
    """The C# compiler is missing or rejected the stub."""


def compiler_path():
    windows = os.environ.get("WINDIR", r"C:\Windows")
    return Path(windows, "Microsoft.NET", "Framework64", "v4.0.30319", "csc.exe")


class StubBuilder:
    """Compiles one stub per version into `work_dir` and keeps the bytes for reuse."""

    def __init__(self, work_dir):
        self.work_dir = Path(work_dir)
        self._built = {}

    def binary(self, version):
        if version not in self._built:
            self._built[version] = self._compile(version)
        return self._built[version]

    def _compile(self, version):
        if not release_assets.is_version(version):
            raise StubBuildError(f"{version!r} is not a version like 1.2.3")
        csc = compiler_path()
        if not csc.is_file():
            raise StubBuildError(
                f"{csc} not found; the install.ps1 tests need the .NET Framework 4 C# compiler, "
                "which ships with Windows 10 and 11"
            )
        source = self.work_dir / f"brace-{version}.cs"
        output = self.work_dir / f"brace-{version}.exe"
        text = SOURCE.format(version=version, wait_ms=WAIT_SECONDS * 1000)
        source.write_text(text, encoding="utf-8", newline="\n")
        result = subprocess.run(
            [str(csc), "/nologo", "/target:exe", f"/out:{output}", str(source)],
            capture_output=True,
            text=True,
            check=False,
        )
        if result.returncode != 0:
            output_text = result.stdout + result.stderr
            raise StubBuildError(f"csc.exe could not build the stub brace.exe:\n{output_text}")
        return output.read_bytes()
