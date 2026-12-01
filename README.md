# brace

brace creates C++ projects and runs their everyday commands. `brace new hello` gives you a CMake workspace with an app, GoogleTest tests, sanitizer, Valgrind and coverage presets, clang-format and clang-tidy configs, install rules, a GitHub Actions workflow and a git repository. `brace build`, `brace run` and `brace test` hide the CMake preset and CTest flags.

brace is not a package manager (the generated CMake downloads only GoogleTest) or a build system: it writes plain CMake files you own and runs CMake, Ninja and CTest. A workspace builds with `cmake --preset dev` without brace.

## Install

| Method | Command |
|---|---|
| Linux, macOS | `curl -fsSL https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.sh \| sh` |
| Windows (PowerShell 5.1 or 7) | `irm https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.ps1 \| iex` |
| Homebrew (Apple Silicon macOS 13+, Linux x86_64) | `brew install KrzysztofDomanski/brace/brace` |
| Scoop (Windows) | `scoop bucket add brace https://github.com/KrzysztofDomanski/scoop-brace`, then `scoop install brace` |

Every method checks the download against the release's `SHA256SUMS`. Run `brace --version` to check the install. To update, rerun the install script, or run `brew upgrade brace`, or `scoop update` then `scoop update brace`.

- `install.sh` installs to `~/.local/bin`. If that is not on `PATH`, it adds a line to your shell's startup file (two files for bash on macOS) and names the files it changed. It needs curl or GNU wget 1.16+ (not BusyBox wget or wget2), plus sha256sum or shasum.
- `install.ps1` installs `brace.exe` to `%LOCALAPPDATA%\Programs\brace\bin` and adds it to your user `PATH`, with no admin rights. It works in the same window at once; reopen other terminals.
- Both refuse a redirect to an address that is not `https://`.

### Supported platforms

| System | CPU | Notes |
|---|---|---|
| Linux | x86_64 | glibc 2.39+ (Ubuntu 24.04, Debian 13, Fedora 40 or later). Not musl (Alpine) |
| macOS | arm64 | macOS 13 (Ventura)+. A Rosetta shell still gets arm64. Not Intel Macs |
| Windows | x64 | Windows on ARM64 runs the x64 build under emulation |

Elsewhere, and on glibc older than 2.39, the installers stop before downloading and say why. `brew install` stops with "arm64 architecture is required" on an Intel Mac and refuses macOS 12 and older. Otherwise, build [from source](#from-source).

The 0.1.0 macOS build needs macOS 26 (it had no minimum set); 0.1.1 and later need macOS 13. `install.sh` runs the new binary before installing it, so a Mac that cannot run it gets an error and keeps its old copy.

### Installer settings

| Variable (both installers) | Effect |
|---|---|
| `BRACE_VERSION` | Version to install, `0.1.1` or `v0.1.1`. Default: latest |
| `BRACE_INSTALL_DIR` | Install folder. `install.sh` needs an absolute path; `install.ps1` resolves a relative one against the current folder and refuses `;` or `%` |
| `BRACE_NO_MODIFY_PATH` | `1` leaves `PATH` and startup files alone and prints what to add |
| `BRACE_DOWNLOAD_BASE` | Mirror instead of `https://github.com/KrzysztofDomanski/brace/releases`; `SHA256SUMS` comes from it too, so trust it. `<base>/latest` must redirect to a URL ending in `/tag/v<version>`; assets at `<base>/download/v<version>/<asset>`. `https://` only; `http://` warns, for tests |

```sh
curl -fsSL https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.sh | BRACE_VERSION=0.1.1 sh
```

```powershell
$env:BRACE_VERSION = '0.1.1'; irm https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.ps1 | iex
```

Startup file, from `$SHELL`: `~/.bashrc` for bash (plus `~/.bash_profile` on macOS), `${ZDOTDIR:-$HOME}/.zshrc` for zsh, `~/.config/fish/conf.d/brace.fish` for fish (under `$XDG_CONFIG_HOME` if set), `~/.profile` otherwise. `install.sh` adds this line once, and only if the folder is not on `PATH`:

```sh
export PATH="$HOME/.local/bin:$PATH" # added by the brace installer
```

Downloads go to a temporary folder under `TMPDIR` (default `/tmp`) for `install.sh`, or `TMP` (else `TEMP`) for `install.ps1`, deleted afterwards.

To read `install.ps1` first, run it as a file (unsigned, so `-ExecutionPolicy Bypass`):

```powershell
irm https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.ps1 -OutFile install.ps1
powershell -ExecutionPolicy Bypass -File install.ps1
```

As a file it exits 1 on failure and, if it changed `PATH`, tells you to open a new terminal. Through `iex` it throws instead, so the window stays open.

### Uninstall

- **`install.sh`:** delete `~/.local/bin/brace` (or the one in `BRACE_INSTALL_DIR`) and the line ending in `# added by the brace installer` from your startup file. Delete `brace.fish` only if nothing else is in it.
- **`install.ps1`:** delete `%LOCALAPPDATA%\Programs\brace`, or just `brace.exe` if you set `BRACE_INSTALL_DIR`. Then remove its full path (such as `C:\Users\<you>\AppData\Local\Programs\brace\bin`) from your user `Path` via "Edit environment variables for your account" in the Start menu. Keep a `BRACE_INSTALL_DIR` entry other programs need.
- **Homebrew:** `brew uninstall brace`, then `brew untap KrzysztofDomanski/brace`.
- **Scoop:** `scoop uninstall brace`, then `scoop bucket rm brace`.

### Manual download

Each `v*` release has `brace-0.1.1-Linux-x86_64.tar.gz`, `brace-0.1.1-Darwin-arm64.tar.gz` and `brace-0.1.1-Windows-AMD64.zip`, each holding `bin/brace` (`bin/brace.exe`) and this README in `share/doc/brace/`. Unpack one and put its `bin/` on `PATH` (your user `PATH` on Windows):

```sh
tar xzf brace-0.1.1-Linux-x86_64.tar.gz
export PATH="$PWD/brace-0.1.1-Linux-x86_64/bin:$PATH"
brace --version
```

To verify, put the release's `SHA256SUMS` in the same folder and run:

- Linux: `sha256sum -c --ignore-missing SHA256SUMS`
- macOS: `shasum -a 256 -c --ignore-missing SHA256SUMS`
- Windows: `Get-FileHash brace-0.1.1-Windows-AMD64.zip`; compare with the zip's line in `SHA256SUMS`, ignoring case.

The Linux binary links libstdc++ statically but needs glibc 2.39+. The Windows binary links the C runtime statically.

### From source

Needs CMake 3.25+, Ninja and a C++20 compiler. CI tests GCC 13 and Clang 18 on Ubuntu 24.04, and Apple Clang and MSVC on GitHub's latest macOS and Windows runners. The first configure downloads GoogleTest and CLI11.

```sh
cmake --preset dist
cmake --build --preset dist   # build/dist/bin/brace
cpack --preset dist           # optional: ZIP (and .tar.gz on Linux, macOS) in build/dist
```

Release builds add `-DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc"` on Linux, `-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded` on Windows and `-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0` on macOS (without it the binary needs the build machine's macOS or newer).

### Run-time requirements

CMake 3.25+ and a C++ compiler. Optional: Ninja, git, clang-format, clang-tidy, valgrind, gcovr or llvm-cov. brace names the missing tool when a command needs it.

## Quick start

```sh
brace new hello
cd hello
brace run     # configures dev, builds, prints "Hello from hello!"
brace test    # GoogleTest tests through CTest
```

brace prints each command it runs, prefixed with `>`.

## Workspaces and members

A workspace is a root folder with the shared CMake setup and members under `apps/` and `libs/`:

```
hello/
  brace.toml                      workspace manifest
  CMakeLists.txt                  root: project(), options, member list
  CMakePresets.json
  cmake/                          warnings, sanitizers, coverage, member helpers, CPack
  apps/hello/                     an app member
    brace.toml
    CMakeLists.txt
    src/main.cpp  src/greet.cpp
    include/hello/greet.hpp
    tests/greet_test.cpp
  .clang-format  .clang-tidy  .editorconfig  .gitignore
  .github/workflows/ci.yml
  README.md
```

| Flag | `kind` | Targets |
|---|---|---|
| `--app` (default) | `app` | `<name>` from `main.cpp`, linked to `<name>_core`, a static library of the other sources that the tests also link |
| `--static` (alias `--lib`) | `static` | `<name>` |
| `--shared` | `shared` | `<name>`, symbols hidden by default, export header with `<NAME>_EXPORT`, works as a DLL |

Libraries get `libs/<name>/` with `include/<name>/<name>.hpp`, `src/<name>.cpp`, `tests/` and `examples/basic.cpp` (`<name>_example_basic`, not installed), exported as `<workspace>::<name>` for `find_package(<workspace>)` after `cmake --install`.

`brace add` writes the member, adds it to `members` in the root `brace.toml`, and adds an `add_subdirectory()` line inside the marker block of the root `CMakeLists.txt`, libraries before apps:

```cmake
# brace:members:begin
add_subdirectory(libs/core)
add_subdirectory(apps/hello)
# brace:members:end
```

brace edits only that block and `members`, and never overwrites a file. Without the markers, `brace add` stops and says what to restore. By hand: copy a member, rename its targets, make the same two edits.

Names start with a letter, use letters, digits, `_` and `-`, up to 64 characters. Refused: C++ keywords, `std`, names containing `__`, names CMake or GoogleTest reserve (`test`, `all`, `install`, `clean`, `package`, `help`, `gtest` and others), and names whose targets clash with a member's, ignoring case. Hyphens become underscores in namespaces and macros.

### brace.toml

```toml
[workspace]
name = "hello"
version = "0.1.0"
std = 20
members = ["apps/hello", "libs/core"]

[profile]
default = "dev"
```

Each member has its own:

```toml
[package]
name = "core"
kind = "static"   # app | static | shared
```

brace reads only these keys. `members` stays on one line up to 100 columns, else one per line. brace uses the first `brace.toml` with a `[workspace]` table found walking up; parse errors give file and line.

## Commands

| Global option (before or after the command) | Effect |
|---|---|
| `--help`, `-h` | Help for brace or one command, with an example |
| `--version` | Prints `brace 0.1.1` |
| `-q`, `--quiet` | Hide the `> command` lines |
| `--dry-run` | Print the commands and files brace would run and write, and do neither |

Profile flags for `build`, `run` and `test`, at most one: none (`[profile] default`, `dev`), `--release`, `--dist`, or `--profile <name>` for any preset. `-p`, `--member <name>` limits a command to one member. Arguments after `--` go to the program (`run`, `valgrind --run`) or ctest (`test`, `valgrind`).

| Command | What it does | Options |
|---|---|---|
| `new <name>` | Creates a workspace in a new folder, with one member of that name | kind flags (`--app`, `--static`/`--lib`, `--shared`), `--std 17\|20\|23` (default 20), `--test-framework gtest` (the only one), `--vcs git\|none` (default `git`: one commit; without git, warns and carries on), `--no-ci`, `--path <dir>` (default `./<name>`) |
| `init` | `new` in an existing folder (default: current), named after it | as `new`, plus `--name <name>` |
| `add <name>` | Adds a member; does not commit | kind flags, `--dep <lib>` (library member; repeatable), `--path <dir>` (default `apps/<name>` or `libs/<name>`; in the workspace, outside `build/`) |
| `build` | Configures `build/<preset>` if needed, then builds | profile, `-p`, `-j`/`--jobs <N>`, `--target <T>`, `-v`/`--verbose` (compiler command lines) |
| `run` | Builds and runs an app; output and exit code pass through | profile, `-p` (with several apps and no `-p`, brace lists them and exits 2), `--example <name>` |
| `test [FILTER]` | Builds, then `ctest --preset <preset>`; `-p` adds `-L ^<name>$`, FILTER is a `ctest -R` regex | profile, `-p`, `--sanitize address\|undefined\|thread\|memory` |
| `valgrind` | Builds `dev`, runs the tests under memcheck | `-p`, `--run` (one app instead) |
| `check` | Runs the tests under each available analysis, prints a table | `--only <list>` (comma-separated, repeatable) |
| `coverage` | Builds `coverage`, runs the tests, writes a summary and `build/coverage/html/index.html` | |
| `fmt` | clang-format with `.clang-format` | `--check`, `-p` |
| `lint` | clang-tidy with `.clang-tidy` and `build/dev/compile_commands.json` (configures `dev` if needed) | `--fix`, `-p` |
| `clean` | Deletes `build/`, or one preset's folder | `--profile <name>` |

```sh
brace add net --static --dep core --dep util
brace run -p server -- --port 8080
brace test --release -- --repeat until-fail:3
```

- **new, init:** `new` needs a missing or empty folder, not in another workspace's `apps/`, `libs/` or `build/`. `init` refuses a folder inside a workspace, or one with `CMakeLists.txt`, `CMakePresets.json`, `brace.toml`, `apps/`, `libs/` or a brace helper such as `cmake/Sanitizers.cmake`; it keeps other files and an existing `.git`. A parent `brace.toml` counts as a workspace if it has a `[workspace]` line; one that cannot be opened is an error. On failure, brace removes only what it created.
- **add --dep:** libraries link deps `PUBLIC`; apps link them to `<name>_core`, so tests see them too. Apps cannot be deps.
- **run --example:** runs a library's `examples/<name>.cpp` (`-p` optional with one library); any target named `<member>_example_<name>` works, including a plain `add_executable` or one from a subfolder. If it fails to build and is not added with `brace_add_example`, brace lists the examples that are.
- **test --sanitize:** `address` and `undefined` use `asan` (one build), `thread` uses `tsan`, `memory` uses `msan`.
- **test FILTER:** if nothing matches, brace warns (checked with `ctest -N`) and suggests `brace test -- -N` (or `brace test -p <name> -- -N`) to list names. A test preset's `outputJUnitFile` or `outputLogFile` would record that check; pass `--output-junit` and `--output-log` after `--` instead.
- **valgrind:** uses `--error-exitcode=1 --leak-check=full --errors-for-leak-kinds=definite`. Without valgrind: `error: valgrind not found; it runs on Linux and Intel macOS`, exit 1.
- **check:** runs `asan` (address and undefined), `tsan`, `valgrind`. Unavailable ones are skipped with the reason; exit 0 means none failed. MemorySanitizer is left out (needs an instrumented standard library). On Windows without valgrind:

  ```
  check     status                                                         time
  asan      passed                                                         27.4s
  tsan      skipped: ThreadSanitizer is not available on Windows           -
  valgrind  skipped: valgrind not found; it runs on Linux and Intel macOS  -
  ```

- **coverage:** gcovr with GCC; llvm-profdata and llvm-cov with Clang (also found next to the compiler). Without the tool, tests still run and brace says what to install. Test sources are excluded. Exits 1 on Windows.
- **fmt:** members' `src/`, `include/`, `tests/` and `examples/` files ending in `.c .cc .cpp .cxx .h .hh .hpp .hxx`. `--check` changes nothing, prints `not formatted: <file>`, and exits 1 if any file would change.
- **clean:** deletes only inside the workspace's `build/`, removes symlinks and junctions without following them, and refuses a `build/` that is a link.

Each command is a few plain CMake, CTest or tool calls, printed as they run. The equivalents by hand, from the workspace root:

| brace | Plain commands |
|---|---|
| `build` | `cmake --preset dev` (once), `cmake --build --preset dev` |
| `test -p core Add` | `cmake --build --preset dev --target core core_tests core_example_basic`, `ctest --preset dev -L ^core$ -R Add` |
| `run -p server -- x` | `cmake --build --preset dev --target server`, `build/dev/bin/server x` |
| `test --sanitize address` | the same with `--preset asan`, with `ASAN_OPTIONS`/`UBSAN_OPTIONS` set |
| `valgrind` | `ctest --preset dev --test-dir build/dev -T memcheck --overwrite MemoryCheckCommand=/usr/bin/valgrind --overwrite "MemoryCheckCommandOptions=<valgrind flags above>"`; with `--run`, `valgrind <flags> build/dev/bin/server` |
| `coverage` | the same with `--preset coverage`, then `gcovr --root . --filter apps/ --filter libs/ --exclude ".*/tests/.*" --print-summary --html-details build/coverage/html/index.html build/coverage` (GCC) or `llvm-profdata merge` and `llvm-cov report`/`show` (Clang) |
| `fmt`, `fmt --check` | `clang-format -i <files>`; `clang-format --dry-run --Werror <file>` per file |
| `lint` | `cmake --preset dev`, `clang-tidy -p build/dev <source files>` |
| `clean` | `cmake -E rm -rf build` |
| CI | `cmake --workflow --preset ci` |

## Presets

Each preset builds into `build/<preset>` (programs and DLLs in `build/<preset>/bin`) and has matching build and test presets; `dev` and `ci` also have workflow presets.

| Preset | Build type | Purpose | Where |
|---|---|---|---|
| `dev` | Debug | day-to-day, the default | everywhere |
| `release` | RelWithDebInfo | optimised with debug info | everywhere |
| `dist` | Release | shipped builds; `cpack --preset dist` packages them | everywhere |
| `asan` | Debug | AddressSanitizer and UndefinedBehaviorSanitizer | everywhere; address only with MSVC |
| `tsan` | RelWithDebInfo | ThreadSanitizer | Linux, macOS |
| `msan` | RelWithDebInfo | MemorySanitizer, sets `CMAKE_CXX_COMPILER=clang++` | Linux with Clang |
| `coverage` | Debug | coverage instrumentation | Linux, macOS (GCC or Clang) |
| `ci` | RelWithDebInfo | warnings as errors | everywhere |

Presets that cannot work on the host are hidden from `cmake --list-presets`. They use Ninja; without it brace uses CMake's default generator (Visual Studio on Windows, Unix Makefiles elsewhere) and warns on each configure.

## Platform notes

- Valgrind runs on Linux and Intel macOS only.
- MemorySanitizer needs an instrumented standard library to avoid false reports.
- With MSVC, `asan` is AddressSanitizer only and CMake warns; `undefined` alone stops configure.
- Clang's AddressSanitizer on Windows supports x64 and ARM64 only; others stop configure. With GNU-style `clang++` on Windows, `undefined` alone does not link; use `asan` or clang-cl.
- On Windows, ctest cannot start a test whose full path exceeds 260 characters; use short paths such as `C:\src\demo`.
- Shared libraries work as DLLs on Windows without `PATH` changes, since all output goes to `build/<preset>/bin`.
- On Windows use MSVC, clang-cl or clang with the Microsoft runtime. MinGW's libstdc++ is not supported: it reports junctions as plain folders, which `brace clean` must recognise.

## Environment variables

| Variable | Effect |
|---|---|
| `BRACE_CLANG_FORMAT` | clang-format for `brace fmt` (name on `PATH` or full path) |
| `BRACE_CLANG_TIDY` | clang-tidy for `brace lint` |
| `NO_COLOR` | Any value turns colour off; it is also off when stderr is not a terminal |
| `ASAN_OPTIONS` | If unset, sanitizer test runs use `halt_on_error=1:print_stacktrace=1`, plus `:detect_leaks=1` on Linux |
| `UBSAN_OPTIONS` | If unset, sanitizer test runs use `halt_on_error=1:print_stacktrace=1` |

brace never changes a sanitizer variable you set. `new` and `init` run git without git's repository variables (`GIT_DIR`, `GIT_WORK_TREE`, `GIT_INDEX_FILE` and the rest of `git rev-parse --local-env-vars`), so they work from another repository's git hook.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Success |
| 1 | Failure brace detected, such as a missing tool, an existing folder or a malformed `brace.toml` |
| 2 | Usage error: unknown option, invalid name, conflicting flags |
| other | `build`, `run` and `test` return the exit code of the child process that failed |

Errors are one line starting with `error:`, with the next step where brace can tell.

## Known limitations

- No `brace remove`, no renaming members, no `brace package` (use `cpack --preset dist`), and GoogleTest is the only test framework.
- brace cannot adopt a CMake project it did not create.
- Workspace discovery trusts the first parent `brace.toml` with a `[workspace]` table, even one another user placed there (git had the same issue before 2.35.2).
- `brace clean`, `brace fmt` and `brace lint` check each file's type before using it, but a local process that swaps in a link in between can still make brace follow it, and `clang-format -i` writes through hard links.

## Working on brace

The repository is a brace workspace: `libs/bracelib` holds the logic and the templates (compiled into the binary), `apps/brace` the CLI11 command line, `cmake/` the helpers brace generates, `scripts/` the check scripts and package updater.

CI (`.github/workflows/ci.yml`) runs these on Ubuntu (GCC, and Clang with LLVM 22), macOS (Apple Clang) and Windows (MSVC), plus PSScriptAnalyzer over `install.ps1`:

```sh
python scripts/check_format.py                       # clang-format 22, no changes allowed
cmake --preset ci && cmake --build --preset ci       # warnings as errors
python scripts/lint.py --build-dir build/ci          # clang-tidy 22 over member src/ files
ctest --preset ci -LE integration                    # unit tests
ctest --preset ci -L integration                     # builds real workspaces; a few minutes
cmake --preset asan && cmake --build --preset asan   # sanitizer build
ctest --preset asan -LE integration                  # unit tests under ASan and UBSan
python scripts/run_tests.py packaging                # update_packages.py and release asset names
python scripts/run_tests.py install-sh               # install.sh against a fake local release
python scripts/run_tests.py install-ps1              # install.ps1, Windows only
python scripts/lint_shell.py                         # shellcheck over every .sh file
```

- Pinned tools: `python -m pip install --require-hashes -r scripts/clang-format-requirements.txt` and `python -m pip install --user --require-hashes -r scripts/shellcheck-requirements.txt`. `BRACE_CLANG_FORMAT` and `BRACE_CLANG_TIDY` apply to the scripts too.
- Integration tests skip without a C++ compiler or Ninja; the fmt and lint scenarios skip unless clang-format and clang-tidy are LLVM 22. The installer and shell checks fail, not skip, when a tool is missing.
- Valgrind (Linux): `ctest --preset dev --test-dir build/dev -T memcheck -LE "integration|cmake-script"`.
- Installer tests need no network. `install-ps1` uses PowerShell 5.1; add `--powershell pwsh` for 7. On Windows, `install-sh` runs in WSL `Ubuntu-24.04` (`wsl --install -d Ubuntu-24.04`) unless `BRACE_TEST_WSL_DISTRO` names another. `BRACE_TEST_SHELLS` sets the shells (default `dash bash`, plus `zsh` if installed, on Linux; `sh bash zsh` on macOS).

### Releasing

A `v*` tag runs `.github/workflows/release.yml`, which builds `dist` on all three systems, checks the tag against `project(VERSION)` and `brace --version` and the macOS minimum against 13.0, and publishes the archives and `SHA256SUMS`. For X.Y.Z:

1. Set the version in `project(VERSION)` in `CMakeLists.txt` and in `brace.toml`; commit, push `main`, wait for CI.
2. `git tag -a vX.Y.Z -m "brace X.Y.Z"`, push it to `origin`, follow with `gh run watch`.
3. Check that `gh release view vX.Y.Z` lists five archives and `SHA256SUMS`.
4. With [homebrew-brace](https://github.com/KrzysztofDomanski/homebrew-brace) and [scoop-brace](https://github.com/KrzysztofDomanski/scoop-brace) cloned next to brace, run `python scripts/update_packages.py --version X.Y.Z --tap ../homebrew-brace --bucket ../scoop-brace`. It rewrites version, URLs and hashes in `Formula/brace.rb` and `bucket/brace.json` from the release's `SHA256SUMS` (or `--sums <file>`), and runs no git.
5. Optional, on Windows: `scoop bucket add brace C:/path/to/scoop-brace`, `scoop install brace`, `brace --version`, `scoop uninstall brace`, `scoop bucket rm brace`. Scoop needs forward slashes and at least two folders between drive and clone: `C:/src/git/scoop-brace` works, `C:\src\scoop-brace` and `D:/src/scoop-brace` do not.
6. Review, commit and push both repos. Each repo's `.github/workflows/tests.yml` checks the change: the tap runs `.github/scripts/check-formula.sh`, `brew style`, `brew audit --strict`, `brew install` and `brew test`; the bucket runs `.github/scripts/check-commits.ps1` on each new commit and installs with Scoop. If you changed the macOS minimum in `release.yml`, update `depends_on macos:` in the formula and the template in `check-formula.sh` in the same commit. Both CI checks refuse a version lower than the previous one, so a deliberate rollback has to go through a pull request that edits the check. Do not count on the check for direct pushes: the tap compares a push to `main` only with the commit before it, so a multi-commit push or a merge can slip past.
7. Run `gh workflow run verify-install.yml -f version=X.Y.Z`. It installs the latest release with `install.sh`, `install.ps1` (PowerShell 5.1 and 7), Homebrew and Scoop, and fails unless each prints X.Y.Z; its `unsupported-mac` job checks that `install.sh` and `brew install` refuse an Intel Mac.

## License

MIT; see [LICENSE](LICENSE).
