# brace

brace creates C++ projects and runs their everyday commands, the way `cargo` does for Rust. `brace new hello` gives you a CMake workspace with an app, GoogleTest tests, sanitizer, Valgrind and coverage presets, clang-format and clang-tidy configs, install rules, a GitHub Actions workflow and a git repository. `brace build`, `brace run` and `brace test` then hide the CMake preset and CTest flags.

brace is not a package manager: it does not resolve, download or lock dependencies (the generated CMake downloads GoogleTest, and that is all). It is not a build system either: it writes plain CMake files that you own and edit, and it drives CMake, Ninja and CTest as child processes. A generated workspace builds with `cmake --preset dev` on a machine without brace.

## Install

### Install with one command

Linux and macOS:

```sh
curl -fsSL https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.sh | sh
```

This downloads the latest release archive for your machine, checks it against the release's `SHA256SUMS`, and installs `brace` to `~/.local/bin`. If that folder is not on your `PATH`, it adds one line to your shell's startup file (two files for bash on macOS) and tells you which files it changed.

It needs curl or GNU wget 1.16 or newer, plus sha256sum or shasum. BusyBox wget and wget2 don't work, so install curl if that is all you have. `install.sh` refuses a download that redirects to an address that is not `https://`.

Windows, in Windows PowerShell 5.1 or PowerShell 7:

```powershell
irm https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.ps1 | iex
```

This downloads the latest Windows zip, checks it against `SHA256SUMS`, installs `brace.exe` to `%LOCALAPPDATA%\Programs\brace\bin` and adds that folder to your user `PATH`. It needs no admin rights. Like `install.sh`, it refuses a download that redirects to an address that is not `https://`. `brace` works in the same PowerShell window straight away; terminals that were already open need to be reopened.

Homebrew, on an Apple Silicon Mac with macOS 13 (Ventura) or newer, or on Linux (x86_64):

```sh
brew install KrzysztofDomanski/brace/brace
```

The formula downloads the release archive and Homebrew checks it against the formula's sha256, which is copied from the release's `SHA256SUMS`. Update with `brew upgrade brace`.

Scoop, on Windows:

```powershell
scoop bucket add brace https://github.com/KrzysztofDomanski/scoop-brace
scoop install brace
```

Scoop checks the zip against the manifest's hash, which is copied from the release's `SHA256SUMS`, and puts `brace` on your `PATH` through its shims. Update with `scoop update`, which pulls the latest manifest, then `scoop update brace`.

Run `brace --version` to check the install. To update a script install, run the same command again. It replaces the old copy with the latest release.

### Supported platforms

| System | CPU | Notes |
|---|---|---|
| Linux | x86_64 | needs glibc 2.39 or newer: Ubuntu 24.04, Debian 13, Fedora 40 or later. musl systems such as Alpine are not supported |
| macOS | arm64 (Apple Silicon) | needs macOS 13 (Ventura) or newer. A shell running under Rosetta still gets the arm64 build. Intel Macs are not supported |
| Windows | x64 | Windows on ARM64 gets the x64 build, which runs under emulation |

On any other machine the installers stop with a message saying why, before anything is downloaded. On Linux, `install.sh` also stops before downloading if glibc is older than 2.39. `brew install` stops with "arm64 architecture is required" on an Intel Mac. If your machine isn't supported, [build from source](#from-source) instead.

macOS builds from 0.1.1 on need macOS 13 (Ventura) or newer. The 0.1.0 build needs macOS 26, because it was made without a minimum macOS version. `install.sh` runs the new binary before it installs it, so a Mac that cannot run it gets an error and keeps any copy it already had. Homebrew refuses macOS 12 and older before downloading anything.

### Installer settings

Both installers read these environment variables:

| Variable | Effect |
|---|---|
| `BRACE_VERSION` | Version to install, as `0.1.1` or `v0.1.1`. Default: the latest release |
| `BRACE_INSTALL_DIR` | Folder for the binary. Default: `~/.local/bin` for `install.sh` and `%LOCALAPPDATA%\Programs\brace\bin` for `install.ps1`. `install.sh` needs an absolute path. `install.ps1` resolves a relative path against the current folder, and refuses a path containing `;` or `%`, which the user `PATH` cannot hold |
| `BRACE_NO_MODIFY_PATH` | Set to `1` to leave `PATH` and the startup files alone. `install.sh` then prints the line to add yourself, and `install.ps1` the folder to add to your user `PATH` |
| `BRACE_DOWNLOAD_BASE` | Download from a mirror instead of `https://github.com/KrzysztofDomanski/brace/releases`. Use only a mirror you trust, because `SHA256SUMS` comes from it too. It needs the same layout: `<base>/latest` redirects to a URL ending in `/tag/v<version>`, and assets live at `<base>/download/v<version>/<asset>`. The URL must start with `https://`. Plain `http://` works with a warning and is meant for tests |

For example:

```sh
curl -fsSL https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.sh | BRACE_VERSION=0.1.1 sh
```

```powershell
$env:BRACE_VERSION = '0.1.1'; irm https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.ps1 | iex
```

`install.sh` picks the startup file from your login shell (`$SHELL`): `~/.bashrc` for bash (plus `~/.bash_profile` on macOS), `${ZDOTDIR:-$HOME}/.zshrc` for zsh, `~/.config/fish/conf.d/brace.fish` for fish (under `$XDG_CONFIG_HOME` when that is set), and `~/.profile` for any other shell. The line it adds ends with `# added by the brace installer`, for example:

```sh
export PATH="$HOME/.local/bin:$PATH" # added by the brace installer
```

Running it again does not add a second line, and it changes no file when the folder is already on `PATH`.

Both installers download into a temporary folder and delete it when they finish: `install.sh` under `TMPDIR` (default `/tmp`), `install.ps1` under `TMP`, or `TEMP` when `TMP` is not set.

To read `install.ps1` before running it, download it and run it as a file. Windows' execution policy may refuse to run an unsigned script file, so pass `-ExecutionPolicy Bypass` for this one run:

```powershell
irm https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.ps1 -OutFile install.ps1
powershell -ExecutionPolicy Bypass -File install.ps1
```

Run as a file, it exits with status 1 on failure. Through `iex` it throws an error instead, so your PowerShell window stays open. A file run that changes your user `PATH` tells you to open a new terminal, because it ran in a separate `powershell` process and cannot update the window you started it from.

### Uninstall

- **`install.sh`:** delete `~/.local/bin/brace` (or the binary in your `BRACE_INSTALL_DIR`), then delete the line ending in `# added by the brace installer` from your shell's startup file (see the list under "Installer settings"). For fish, that line is in `brace.fish`; delete the file only if nothing else is in it.
- **`install.ps1`:** with the default folder, delete the folder `%LOCALAPPDATA%\Programs\brace`. If you set `BRACE_INSTALL_DIR`, delete only `brace.exe` from that folder. Then remove the install folder from your user `PATH`: search the Start menu for "Edit environment variables for your account", select `Path` under your user variables, and delete the install folder's entry. The installer writes the full path, such as `C:\Users\<you>\AppData\Local\Programs\brace\bin`, or the full path of your `BRACE_INSTALL_DIR`. Keep a `BRACE_INSTALL_DIR` entry if other programs in that folder need it.
- **Homebrew:** `brew uninstall brace`, then `brew untap KrzysztofDomanski/brace`.
- **Scoop:** `scoop uninstall brace`, then `scoop bucket rm brace`.

### Manual download

Each `v*` tag on GitHub has archives for Linux (x86_64), macOS (Apple Silicon) and Windows (x64). Unpack one and put its `bin/` folder on your `PATH`:

```sh
tar xzf brace-0.1.1-Linux-x86_64.tar.gz
export PATH="$PWD/brace-0.1.1-Linux-x86_64/bin:$PATH"
brace --version
```

The other archives are `brace-0.1.1-Darwin-arm64.tar.gz` and `brace-0.1.1-Windows-AMD64.zip`; on Windows, unzip it and add its `bin` folder to your user `PATH` (search the Start menu for "Edit environment variables for your account").

To check an archive, download `SHA256SUMS` from the same release page into the same folder, then run one of these there:

- Linux: `sha256sum -c --ignore-missing SHA256SUMS`
- macOS: `shasum -a 256 -c --ignore-missing SHA256SUMS`
- Windows: `Get-FileHash brace-0.1.1-Windows-AMD64.zip`, then compare the hash it prints with the zip's line in `SHA256SUMS`. `Get-FileHash` prints the hash in upper case and `SHA256SUMS` in lower case.

The Linux binary links libstdc++ statically but needs glibc 2.39 or newer. The Windows binary links the C runtime statically. Each archive holds `bin/brace` (`bin/brace.exe` on Windows) and this README in `share/doc/brace/`.

### From source

You need CMake 3.25 or newer, Ninja and a C++20 compiler. CI tests GCC 13 and Clang 18 on Ubuntu 24.04, and Apple Clang and MSVC in the versions GitHub's latest macOS and Windows runners have; older compilers are not tested. The first configure downloads GoogleTest and CLI11.

```sh
cmake --preset dist
cmake --build --preset dist
```

The binary is `build/dist/bin/brace` (`brace.exe` on Windows). Copy it to a folder on your `PATH`, or run `cpack --preset dist` to package it as a ZIP (and a `.tar.gz` on Linux and macOS) in `build/dist`. Release builds also link the C++ runtime statically: `-DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc"` on Linux, `-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded` on Windows. On macOS they set `-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0`; without it the binary needs the build machine's macOS version or newer.

### What brace needs at run time

CMake 3.25 or newer and a C++ compiler. Optional: Ninja (without it brace uses CMake's default generator and warns on every configure), git, clang-format, clang-tidy, valgrind, gcovr or llvm-cov. brace tells you which tool is missing when a command needs it.

## Quick start

```sh
brace new hello
cd hello
brace run
brace test
```

`brace new hello` prints the git commands it runs, each prefixed with `>`, and then:

```
     Created app `hello` in workspace `hello`
next steps:
  cd hello
  brace run
```

`brace run` configures the `dev` preset, builds, and prints `Hello from hello!`. `brace test` runs the GoogleTest tests through CTest. Every command brace runs is printed first, prefixed with `>`.

## Workspaces and members

Every brace project is a workspace: a root folder with the shared CMake setup and presets, and one or more members under `apps/` and `libs/`.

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

### Member kinds

| Flag | Kind (`kind` in brace.toml) | Targets |
|---|---|---|
| `--app` (default) | `app`, an executable | `<name>` built from `main.cpp`, linked to `<name>_core`, an internal static library with the app's other sources that the tests also link |
| `--static` (alias `--lib`) | `static`, a static library | `<name>` |
| `--shared` | `shared`, a shared library | `<name>`, symbols hidden by default, an export header with `<NAME>_EXPORT`, works as a DLL on Windows |

Library members live in `libs/<name>/` with `include/<name>/<name>.hpp`, `src/<name>.cpp`, `tests/` and `examples/basic.cpp`, which builds `<name>_example_basic` (not installed). Each library is exported as `<workspace>::<name>`, so another CMake project can `find_package(<workspace>)` after `cmake --install`.

### Adding members

```sh
brace add core --static
brace add plug --shared
brace add server --app --dep core
```

`--dep` links an existing library member and can be repeated. A library links its dependencies `PUBLIC`; an app links them to `<name>_core`, so the executable and the app's tests both see the library's headers.

`brace add` writes the member's files, adds it to `members` in the root `brace.toml`, and adds an `add_subdirectory()` line to the block between these two lines in the root `CMakeLists.txt`:

```cmake
# brace:members:begin
add_subdirectory(libs/core)
add_subdirectory(apps/hello)
add_subdirectory(apps/server)
# brace:members:end
```

Libraries come before apps, so the targets exist when apps link them. Apart from writing new files, brace only ever edits that block and the `members` array. If you delete the marker lines, `brace add` stops and tells you which lines to put back. brace never overwrites an existing file, and `add` does not commit to git.

Names start with a letter and use letters, digits, `_` and `-`, up to 64 characters. C++ keywords, `std`, names containing `__`, and target names that CMake or GoogleTest reserve (`test`, `all`, `install`, `clean`, `package`, `help`, `gtest` and others) are refused. Hyphens become underscores in C++ namespaces and macro names. A name that clashes with an existing member's targets (ignoring case) is refused.

### brace.toml

The root file:

```toml
[workspace]
name = "hello"
version = "0.1.0"
std = 20
members = ["apps/hello", "libs/core", "apps/server"]

[profile]
default = "dev"
```

brace keeps `members` on one line while it fits in 100 columns, and otherwise writes one member per line.

Each member has its own:

```toml
[package]
name = "core"
kind = "static"   # app | static | shared
```

brace reads only these keys and ignores the rest. `[profile] default` is the preset `build`, `run` and `test` use when you pass no profile flag. brace finds the workspace by walking up from the current folder to the first `brace.toml` with a `[workspace]` table. A malformed file gives an error with the file name and line number.

## Commands

Global options work before or after the command:

| Option | Effect |
|---|---|
| `--help`, `-h` | Help for brace or for one command (`brace add --help`), with an example |
| `--version` | Prints `brace 0.1.1` |
| `-q`, `--quiet` | Do not print the `> command` lines |
| `--dry-run` | Print the commands brace would run and the files it would write, and do neither |

```sh
brace --dry-run new demo
brace -q test
```

Profile flags, accepted by `build`, `run` and `test`, choose the preset to use (the profile is that preset's name). Use at most one:

| Flag | Preset |
|---|---|
| none | `[profile] default` from `brace.toml` (`dev`) |
| `--release` | `release` |
| `--dist` | `dist` |
| `--profile <name>` | any preset, for example `asan` |

### brace new

Creates a workspace in a new folder, with one member of the same name.

```sh
brace new hello
brace new mathkit --static
brace new plug --shared --std 23 --vcs none --no-ci
brace new tool --path ~/src/tool --test-framework gtest
```

| Option | Meaning |
|---|---|
| `--app`, `--static`/`--lib`, `--shared` | Kind of the first member (default `--app`) |
| `--std 17\|20\|23` | C++ standard (default 20) |
| `--test-framework gtest` | Test framework; only `gtest` exists |
| `--vcs git\|none` | Create a git repository with one commit (default `git`). Without git on `PATH` brace warns and carries on |
| `--no-ci` | Leave out `.github/workflows/ci.yml` |
| `--path <dir>` | Folder to create (default `./<name>`) |

The folder must not exist or must be empty. If writing fails part way, the folder is removed. `new` refuses a folder inside the `apps/`, `libs/` or `build/` folder of another workspace, and `init` refuses any folder inside another workspace. For this check a parent `brace.toml` counts as a workspace when it has a `[workspace]` line, so an unrelated `brace.toml` that does not parse does not get in the way. A parent `brace.toml` that cannot be opened, for example for lack of permission, stops `new` and `init` with an error.

### brace init

Same as `new`, in an existing folder (the current one unless `--path` is given). The name comes from the folder unless you pass `--name`.

```sh
mkdir demo && cd demo
brace init
```

Or, from the parent folder, a static library workspace named `mathkit` in the existing folder `math`:

```sh
mkdir math
brace init --path math --name mathkit --static
```

Options: the kind flags, `--std`, `--test-framework`, `--vcs`, `--no-ci` as for `new`, plus `--name <name>` and `--path <dir>`. It refuses a folder that already has `CMakeLists.txt`, `CMakePresets.json`, `brace.toml`, `apps/`, `libs/`, or one of the helper files brace writes to `cmake/` (such as `cmake/Sanitizers.cmake`). Other files, such as a README, a LICENSE or your own files in `cmake/`, are kept. If `.git` exists, no new repository is made. On failure only the files brace created are removed.

### brace add

Adds a member to the current workspace.

```sh
brace add util --lib
brace add net --static --dep core --dep util
brace add tools --app --dep net
brace add audio --shared --path libs/plugins/audio
```

| Option | Meaning |
|---|---|
| `--app`, `--static`/`--lib`, `--shared` | Kind (default `--app`) |
| `--dep <lib>` | Library member to link; repeatable. Apps cannot be dependencies |
| `--path <dir>` | Member folder (default `apps/<name>` or `libs/<name>`); must be inside the workspace and outside `build/` |

### brace build

Configures the preset if `build/<preset>` is not configured yet, then builds.

```sh
brace build
brace build --release
brace build -p core -j 8
brace build --dist --target core -v
brace build --profile asan --member core --jobs 4
```

| Option | Meaning |
|---|---|
| profile flags | Choose the preset |
| `-p`, `--member <name>` | Build only that member's targets |
| `-j`, `--jobs <N>` | Parallel jobs |
| `--target <T>` | Build one CMake target |
| `-v`, `--verbose` | Show compiler command lines |

### brace run

Builds, then runs an app. Arguments after `--` go to the program; its output and exit code pass through.

```sh
brace run
brace run -p server -- --port 8080
brace run --release -p server
brace run --example basic -p core
brace run --profile asan -p server
```

| Option | Meaning |
|---|---|
| profile flags | Choose the preset |
| `-p`, `--member <name>` | The app to run. Optional when the workspace has one app; with several, brace lists them and exits 2 |
| `--example <name>` | Run `examples/<name>.cpp` of a library member (`-p` optional when there is one library). When the example fails to build and the member's `CMakeLists.txt` does not add it with `brace_add_example`, brace also warns and lists the examples that file adds. Examples added from a subfolder or with a plain `add_executable` named `<member>_example_<name>` run too |

### brace test

Builds, then runs `ctest --preset <preset>`. Arguments after `--` go to ctest.

```sh
brace test
brace test -p core
brace test Greet
brace test --sanitize address
brace test --release -- --repeat until-fail:3
brace test --profile asan --member core
```

| Option | Meaning |
|---|---|
| profile flags | Choose the preset |
| `--sanitize address\|undefined\|thread\|memory` | `address` and `undefined` use the `asan` preset (one combined build), `thread` uses `tsan`, `memory` uses `msan` |
| `-p`, `--member <name>` | Build and run only that member's tests (`ctest -L ^<name>$`) |
| `FILTER` | Only tests whose name matches this regular expression (`ctest -R`). ctest exits 0 when nothing matches, so after the run brace counts the matching tests with `ctest -N` and warns if there are none, suggesting `brace test -- -N` (with `-p`, `brace test -p <name> -- -N`) to list the names. That count passes on only the ctest arguments that choose tests, so files such as `--output-junit` still hold the results of the real run. A test preset that sets `outputJUnitFile` or `outputLogFile` applies to the count as well, so those files end up describing the count; pass `--output-junit` and `--output-log` after `--` instead |

Under a sanitizer preset brace sets `ASAN_OPTIONS` and `UBSAN_OPTIONS` for the tests; see [Environment variables](#environment-variables).

### brace valgrind

Builds `dev` and runs the tests under Valgrind's memcheck, or one app with `--run`. Arguments after `--` go to ctest, or to the app with `--run`.

```sh
brace valgrind
brace valgrind -p core
brace valgrind --run -p server -- --port 8080
```

| Option | Meaning |
|---|---|
| `--run` | Run one app under Valgrind instead of the tests |
| `-p`, `--member <name>` | Only that member's tests, or with `--run` the app to run |

Valgrind runs with `--error-exitcode=1 --leak-check=full --errors-for-leak-kinds=definite`, so a memory error or a definite leak fails the test. Without valgrind on `PATH`: `error: valgrind not found; it runs on Linux and Intel macOS`, exit 1.

### brace check

Runs the tests under each analysis this machine supports, in order `asan` (AddressSanitizer and UndefinedBehaviorSanitizer), `tsan`, `valgrind`, and prints a table. Unavailable analyses are skipped with the reason; skips do not fail the run. Exit code 0 means none failed.

```sh
brace check
brace check --only asan,valgrind
```

On Windows without valgrind:

```
check     status                                                         time
asan      passed                                                         27.4s
tsan      skipped: ThreadSanitizer is not available on Windows           -
valgrind  skipped: valgrind not found; it runs on Linux and Intel macOS  -
```

`--only` takes a comma-separated subset and can be repeated. MemorySanitizer is not part of `check` because it needs an instrumented standard library; run `brace test --sanitize memory` yourself if you have one.

### brace coverage

Configures and builds the `coverage` preset, runs the tests, then writes a summary and `build/coverage/html/index.html`. With GCC it uses gcovr; with Clang it uses llvm-profdata and llvm-cov (also looked for next to the compiler). If the tool is missing, the tests still run and brace says what to install. Test sources are left out of the report.

```sh
brace coverage
```

Not available on Windows: brace exits 1 and suggests Linux, macOS or WSL.

### brace fmt

Runs clang-format over every member's `src/`, `include/`, `tests/` and `examples/` files with the extensions `.c .cc .cpp .cxx .h .hh .hpp .hxx`, using the workspace's `.clang-format`.

```sh
brace fmt
brace fmt --check
brace fmt -p core
```

| Option | Meaning |
|---|---|
| `--check` | Change nothing; print `not formatted: <file>` for each file that would change and exit 1 if there are any |
| `-p`, `--member <name>` | Only that member's files |

### brace lint

Runs clang-tidy with the workspace's `.clang-tidy` over the members' source files, using `build/dev/compile_commands.json`. It configures `dev` first if needed.

```sh
brace lint
brace lint -p core
brace lint --fix
```

| Option | Meaning |
|---|---|
| `--fix` | Apply clang-tidy's fixes |
| `-p`, `--member <name>` | Only that member's files |

### brace clean

Deletes `build/`, or one preset's folder in it.

```sh
brace clean
brace clean --profile asan
```

brace only deletes inside the workspace's `build/` folder. It removes links (symlinks, junctions) as links and never follows them, and refuses a `build/` that is itself a link.

## Presets

Every workspace has these presets in `CMakePresets.json`, each building into `build/<preset>` with programs and DLLs in `build/<preset>/bin`. Each has matching build and test presets; `dev` and `ci` also have workflow presets (configure, build, test).

| Preset | Build type | What it is | Where |
|---|---|---|---|
| `dev` | Debug | day-to-day work, brace's default | everywhere |
| `release` | RelWithDebInfo | optimised, with debug info (`--release`) | everywhere |
| `dist` | Release | builds you ship (`--dist`); `cpack --preset dist` packages them | everywhere |
| `asan` | Debug | AddressSanitizer and UndefinedBehaviorSanitizer | everywhere; address only with MSVC |
| `tsan` | RelWithDebInfo | ThreadSanitizer | Linux, macOS |
| `msan` | RelWithDebInfo | MemorySanitizer, sets `CMAKE_CXX_COMPILER=clang++` | Linux with Clang |
| `coverage` | Debug | coverage instrumentation | Linux, macOS (GCC or Clang) |
| `ci` | RelWithDebInfo | warnings as errors | everywhere |

Presets that cannot work on the host are hidden; `cmake --list-presets` shows the rest. The presets use Ninja. Without Ninja, brace configures with CMake's default generator for the host (Visual Studio on Windows, Unix Makefiles elsewhere), passes the build configuration where the generator needs it, and warns on each such configure that installing Ninja is recommended.

## Without brace

Every command is a short sequence of plain CMake calls, and brace prints them as it runs. These do the same by hand from the workspace root:

| brace | Plain commands |
|---|---|
| `brace build` | `cmake --preset dev` (once), `cmake --build --preset dev` |
| `brace build -p core` | `cmake --build --preset dev --target core core_tests core_example_basic` |
| `brace run -p server -- x` | `cmake --build --preset dev --target server`, then `build/dev/bin/server x` |
| `brace test -p core Add` | `cmake --build --preset dev --target core core_tests core_example_basic`, `ctest --preset dev -L ^core$ -R Add` |
| `brace test --sanitize address` | `cmake --preset asan`, `cmake --build --preset asan`, `ctest --preset asan` with `ASAN_OPTIONS`/`UBSAN_OPTIONS` set |
| `brace valgrind` | `cmake --build --preset dev`, `ctest --preset dev --test-dir build/dev -T memcheck --overwrite MemoryCheckCommand=/usr/bin/valgrind --overwrite "MemoryCheckCommandOptions=--error-exitcode=1 --leak-check=full --errors-for-leak-kinds=definite"` |
| `brace valgrind --run -p server` | `valgrind --error-exitcode=1 --leak-check=full --errors-for-leak-kinds=definite build/dev/bin/server` |
| `brace check` | the `asan` steps, then `tsan`, then `valgrind` |
| `brace coverage` | `cmake --preset coverage`, `cmake --build --preset coverage`, `ctest --preset coverage`, then `gcovr --root . --filter apps/ --filter libs/ --exclude ".*/tests/.*" --print-summary --html-details build/coverage/html/index.html build/coverage` (GCC) or `llvm-profdata merge` and `llvm-cov report`/`show` (Clang) |
| `brace fmt` | `clang-format -i <files>` |
| `brace fmt --check` | `clang-format --dry-run --Werror <file>` for each file |
| `brace lint` | `cmake --preset dev`, `clang-tidy -p build/dev <source files>` |
| `brace clean` | `cmake -E rm -rf build` |
| CI | `cmake --workflow --preset ci` |

To add a member by hand, copy an existing one, rename its targets, add its `add_subdirectory()` line inside the marker block (libraries before apps), and add its path to `members` in `brace.toml`.

## Platform notes

- Valgrind runs on Linux and Intel macOS only. On Windows and Apple Silicon, `brace valgrind` exits 1 and `brace check` skips it.
- ThreadSanitizer and coverage are not available on Windows.
- MemorySanitizer needs Clang on Linux, and an instrumented standard library to avoid false reports.
- With MSVC, the `asan` preset builds with AddressSanitizer only (MSVC has no UndefinedBehaviorSanitizer) and CMake prints a warning saying so. `undefined` on its own stops configure.
- Clang's AddressSanitizer on Windows supports x64 and ARM64 only; other architectures stop configure. With GNU-style `clang++` on Windows, `undefined` on its own does not link; use the `asan` preset (`address,undefined`) or clang-cl.
- On Windows, ctest cannot start a test program whose full path is longer than 260 characters. Keep workspaces in short paths such as `C:\src\demo`.
- Shared library members work as DLLs on Windows without `PATH` changes, because every target's output goes to `build/<preset>/bin`.
- On Windows, use MSVC, clang-cl or clang with the Microsoft runtime. MinGW's libstdc++ is not supported: it reports junctions as plain folders, and `brace clean` must recognise a junction to avoid following it.

## Environment variables

| Variable | Effect |
|---|---|
| `BRACE_CLANG_FORMAT` | clang-format executable for `brace fmt` (a name on `PATH` or a full path) |
| `BRACE_CLANG_TIDY` | clang-tidy executable for `brace lint` |
| `NO_COLOR` | Turns colour off when set to any value. Colour is also off when stderr is not a terminal |
| `ASAN_OPTIONS` | If unset, sanitizer test runs use `halt_on_error=1:print_stacktrace=1`, plus `:detect_leaks=1` on Linux |
| `UBSAN_OPTIONS` | If unset, sanitizer test runs use `halt_on_error=1:print_stacktrace=1` |

brace never changes a sanitizer variable you have already set.

The git commands of `new` and `init` run without git's repository variables (`GIT_DIR`, `GIT_WORK_TREE`, `GIT_INDEX_FILE` and the others `git rev-parse --local-env-vars` lists). git sets some of these when it runs a hook, so brace started from another repository's hook still creates the repository in the new workspace.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Success |
| 1 | Failure brace detected, such as a missing tool, an existing folder or a malformed `brace.toml` |
| 2 | Usage error: unknown option, invalid name, conflicting flags |
| other | `build`, `run` and `test` return the exit code of the child process that failed |

Errors are one line starting with `error:`, and say what to do next where brace can tell.

## Known limitations

- No `brace remove`, no renaming members, no `brace package` (run `cpack --preset dist` instead), and GoogleTest is the only test framework.
- brace cannot adopt a CMake project it did not create.
- Workspace discovery walks up from the current folder and trusts the first `brace.toml` with a `[workspace]` table, even one another user placed in a parent folder (git had the same issue before 2.35.2).
- `brace clean`, `brace fmt` and `brace lint` check each file's type before using it. A local process that replaces a file with a link between that check and the use can still make brace follow the link, and `clang-format -i` writes through hard links.

## Working on brace

brace's repository is itself a brace workspace: `libs/bracelib` holds the workspace model, templates, file generation, process running and the commands; `apps/brace` is the command line (CLI11) on top of it. `cmake/` has the same helper modules brace generates into new workspaces, and `scripts/` the format, lint and test scripts and the package updater. `install.sh` and `install.ps1` at the root are the installers. Templates live in `libs/bracelib/templates/` and are compiled into the binary, so brace needs no data files at run time.

Before sending a change, run the same checks CI runs:

```sh
python scripts/check_format.py                            # clang-format 22, no changes allowed
cmake --preset ci && cmake --build --preset ci            # warnings as errors
python scripts/lint.py --build-dir build/ci               # clang-tidy 22 over member src/ files
ctest --preset ci -LE integration                         # unit tests
ctest --preset ci -L integration                          # generates and builds real workspaces; a few minutes
cmake --preset asan && cmake --build --preset asan        # sanitizer build
ctest --preset asan -LE integration                       # unit tests under ASan and UBSan
```

CI installs its exact clang-format with `python -m pip install --require-hashes -r scripts/clang-format-requirements.txt`. `BRACE_CLANG_FORMAT` and `BRACE_CLANG_TIDY` pick the tools for the scripts too. The integration tests skip with a message when no C++ compiler or no Ninja is found. On Linux, `ctest --preset dev --test-dir build/dev -T memcheck -LE "integration|cmake-script"` runs the unit tests under Valgrind. The fmt and lint scenarios compare generated files with LLVM 22 output, so they skip when the clang-format or clang-tidy they find is another major version.

CI (`.github/workflows/ci.yml`) builds and tests on Ubuntu with GCC and Clang, macOS with Apple Clang and Windows with MSVC, and runs the format, clang-tidy, ASan and Valgrind jobs. The Ubuntu Clang job installs LLVM 22 so the fmt and lint scenarios run there. CI also runs the packaging tests and shellcheck, the `install.sh` tests on Ubuntu and macOS, the `install.ps1` tests under Windows PowerShell 5.1 and PowerShell 7, and PSScriptAnalyzer over `install.ps1`.

The installers and the packaging script have their own checks:

```sh
python scripts/run_tests.py packaging      # update_packages.py and the release asset names
python scripts/run_tests.py install-sh     # install.sh against a fake local release
python scripts/run_tests.py install-ps1    # install.ps1 against a fake local release; Windows only
python scripts/lint_shell.py               # shellcheck over every .sh file
```

The installer tests serve a fake release from a local HTTP server and run each installer in a temporary home and install folder, so they need no network and leave your own setup alone. The `install.ps1` tests use Windows PowerShell 5.1; add `--powershell pwsh` to run them in PowerShell 7.

On Windows, `install-sh` runs inside WSL, in the `Ubuntu-24.04` distribution unless `BRACE_TEST_WSL_DISTRO` names another; install it with `wsl --install -d Ubuntu-24.04`. `BRACE_TEST_SHELLS` lists the shells to run `install.sh` in (default on Linux: `dash bash`, plus `zsh` when it is installed; on macOS: `sh bash zsh`). `lint_shell.py` needs shellcheck, pinned with hashes in `scripts/shellcheck-requirements.txt`: install it with `python -m pip install --user --require-hashes -r scripts/shellcheck-requirements.txt`. A missing tool fails the check with a message saying how to install it; nothing is skipped.

### Releasing

Pushing a tag such as `v0.2.0` runs `.github/workflows/release.yml`, which builds the `dist` preset on the three systems, checks that the tag matches `project(VERSION)` and `brace --version`, checks that the macOS binary's minimum macOS version is 13.0, and attaches the CPack archives and a `SHA256SUMS` file to a GitHub release. The Homebrew tap ([KrzysztofDomanski/homebrew-brace](https://github.com/KrzysztofDomanski/homebrew-brace)) and the Scoop bucket ([KrzysztofDomanski/scoop-brace](https://github.com/KrzysztofDomanski/scoop-brace)) are updated by hand afterwards. To release version X.Y.Z:

1. Set the version in `project(VERSION)` in `CMakeLists.txt` and in `brace.toml`, commit, push `main` and wait for CI to pass.
2. Create the annotated tag with `git tag -a vX.Y.Z -m "brace X.Y.Z"` and push it to `origin`. Follow the release run with `gh run watch`.
3. Check that `gh release view vX.Y.Z` lists the five archives and `SHA256SUMS`.
4. With clones of the tap and the bucket next to brace, run `python scripts/update_packages.py --version X.Y.Z --tap ../homebrew-brace --bucket ../scoop-brace`. It downloads the release's `SHA256SUMS` (or reads the file given with `--sums`) and rewrites the version, URLs and hashes in `Formula/brace.rb` and `bucket/brace.json`. It never runs git; it prints the commands to review and push.
5. Optionally, try the bucket on Windows before pushing: `scoop bucket add brace C:/path/to/scoop-brace` (Scoop accepts a local path only with forward slashes and at least two folders between the drive and the clone, such as `C:/src/git/scoop-brace`; it rejects `C:\src\scoop-brace` and `D:/src/scoop-brace`), `scoop install brace`, `brace --version`, then `scoop uninstall brace` and `scoop bucket rm brace`.
6. Review the diffs, then commit and push both repos. Each repo's `.github/workflows/tests.yml` then checks the change. The tap's first runs `.github/scripts/check-formula.sh`, which fails unless the formula's URLs and hashes match the release and every other line matches the script's template, then runs `brew style`, `brew audit --strict`, `brew install` and `brew test`. The bucket's runs `.github/scripts/check-commits.ps1` on every new commit, then installs the manifest with Scoop and checks `brace --version`. If you changed the macOS minimum in `release.yml`, update `depends_on macos:` in both the tap's formula and the template in `check-formula.sh`, in the same commit. Both scripts also fail if the version is lower than the one in the previous commit, so rolling back to an older release means editing that check in the same change, where a reviewer sees it.
7. After pushing both repos, run `gh workflow run verify-install.yml -f version=X.Y.Z`. It installs the latest release with `install.sh` on Linux and macOS, with `install.ps1` under Windows PowerShell 5.1 and PowerShell 7, and with Homebrew and Scoop. Each job checks that `brace --version` prints X.Y.Z, so the run fails if X.Y.Z is not the latest release. Its `unsupported-mac` job checks that `install.sh` and `brew install` both refuse an Intel Mac.

## License

brace is released under the MIT license; see [LICENSE](LICENSE).
