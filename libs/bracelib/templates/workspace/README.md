# @@WS@@

A C++@@STD@@ workspace created with brace. Members live in `apps/` (executables) and `libs/`
(libraries); each has its own `CMakeLists.txt`, sources and GoogleTest tests.

## Working with brace

```sh
brace build                   # configure and build the dev preset
brace run                     # build and run the app (-p <name> when there are several)
brace test                    # build and run every test
brace test -p <name>          # only one member's tests
brace test --sanitize address # tests under AddressSanitizer and UndefinedBehaviorSanitizer
brace add core --static       # new static library in libs/core
brace add server --dep core   # new app in apps/server that links core
brace clean                   # delete build/ (--profile <preset> for one preset)
```

## Without brace

The workspace is plain CMake (3.25 or newer) and builds without brace installed:

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
cmake --workflow --preset ci  # configure, build and test with warnings as errors
```

To add a member by hand, copy an existing one, rename its targets, and add an
`add_subdirectory()` line between `# brace:members:begin` and `# brace:members:end` in the root
`CMakeLists.txt` (libraries before apps). List it in `members` in `brace.toml` too.

## Presets

| Preset | Build type | Purpose |
|---|---|---|
| `dev` | Debug | day-to-day work |
| `release` | RelWithDebInfo | optimised build with debug info |
| `dist` | Release | builds you ship; `cpack --preset dist` packages them |
| `asan` | Debug | AddressSanitizer and UndefinedBehaviorSanitizer (ASan only with MSVC) |
| `tsan` | RelWithDebInfo | ThreadSanitizer (not on Windows) |
| `msan` | RelWithDebInfo | MemorySanitizer (Clang on Linux) |
| `coverage` | Debug | coverage instrumentation (not on Windows) |
| `ci` | RelWithDebInfo | warnings as errors |

Every preset builds into `build/<preset>`, with programs and DLLs in `build/<preset>/bin`.

## Packaging

`cmake/Packaging.cmake` sets up CPack. Set `CPACK_PACKAGE_VENDOR` and `CPACK_PACKAGE_CONTACT`
there before you publish a package.
