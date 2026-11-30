# brace

brace creates C++ projects and runs their everyday commands, the way `cargo` does for Rust. A brace project is a CMake workspace with apps and libraries under `apps/` and `libs/`, GoogleTest tests, sanitizer and coverage presets, clang-format and clang-tidy configs, install rules and a CI workflow. The generated files are plain CMake: they build with `cmake --preset dev` without brace installed.

brace is not a package manager and not a build system.

## Building brace

Needs CMake 3.25 or newer, Ninja and a C++20 compiler (GCC 11+, Clang 14+, MSVC 2022 or Apple Clang). The first configure downloads GoogleTest and CLI11.

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

The binary is `build/dev/bin/brace` (`brace.exe` on Windows).

Other presets: `release`, `dist`, `asan` (AddressSanitizer and UndefinedBehaviorSanitizer), `tsan`, `msan`, `coverage` and `ci` (warnings as errors). `cmake --list-presets` shows the ones available on your platform.

## Repository layout

- `apps/brace`: the command line entry point and argument parsing (CLI11).
- `libs/bracelib`: everything else: workspace model, templates, file generation, process running and the commands.
- `cmake/`: the same helper modules brace generates into new workspaces.
- `scripts/`: the format and clang-tidy checks used in CI.

## Checks

```sh
python scripts/check_format.py
python scripts/lint.py --build-dir build/ci
ctest --preset ci -LE integration   # unit tests
ctest --preset ci -L integration    # slow: generates and builds real workspaces
```
