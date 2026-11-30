# Sanitizer instrumentation. Flags are added globally (including GoogleTest)
# because ASan on MSVC and MSan both need every object file instrumented alike.
# Include this file before any target is created.

set(@@WS_UPPER@@_SANITIZER "" CACHE STRING
    "Sanitizers to build with: empty, address, undefined, address,undefined, thread, memory")
set_property(CACHE @@WS_UPPER@@_SANITIZER PROPERTY STRINGS
    "" address undefined "address,undefined" thread memory)

# The message may be split over several string arguments; they are joined.
function(_brace_sanitizer_fail)
    string(CONCAT reason ${ARGN})
    message(FATAL_ERROR "@@WS_UPPER@@_SANITIZER=\"${@@WS_UPPER@@_SANITIZER}\": ${reason}")
endfunction()

function(_brace_check_sanitizer_value)
    set(known "" address undefined "address,undefined" thread memory)
    if(NOT @@WS_UPPER@@_SANITIZER IN_LIST known)
        _brace_sanitizer_fail("unknown value. Use one of: address, undefined, address,undefined, "
                              "thread, memory. thread and memory cannot be combined with others.")
    endif()
endfunction()

function(_brace_check_sanitizer_support)
    if(@@WS_UPPER@@_SANITIZER STREQUAL "thread" AND WIN32)
        _brace_sanitizer_fail("ThreadSanitizer is not available on Windows. "
                              "Use address instead, or address,undefined with Clang.")
    endif()
    if(@@WS_UPPER@@_SANITIZER STREQUAL "undefined" AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        _brace_sanitizer_fail("UndefinedBehaviorSanitizer is not available with MSVC. "
                              "Use address, or address,undefined with clang-cl or Clang.")
    endif()
    # Without ASan, clang++ links the UBSan runtime against the release CRT,
    # which clashes with a Debug build's debug CRT at link time.
    if(@@WS_UPPER@@_SANITIZER STREQUAL "undefined" AND WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
       AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CMAKE_BUILD_TYPE STREQUAL "Debug")
        _brace_sanitizer_fail("UndefinedBehaviorSanitizer alone does not link in a Debug build "
                              "with clang++ on Windows. Use address,undefined, or a non-Debug build.")
    endif()
    if(@@WS_UPPER@@_SANITIZER STREQUAL "memory" AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        _brace_sanitizer_fail("MemorySanitizer needs Clang. "
                              "Configure with -DCMAKE_CXX_COMPILER=clang++ or use the msan preset.")
    endif()
    if(@@WS_UPPER@@_SANITIZER STREQUAL "memory" AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        _brace_sanitizer_fail("MemorySanitizer runs on Linux only. "
                              "Use address or address,undefined on this system.")
    endif()
endfunction()

# The runtime folder comes from the compiler alone. Its answer is checked, so
# that a wrapper printing nothing cannot point the build at C:/lib/windows.
function(_brace_clang_windows_runtime_dir out_var)
    execute_process(
        COMMAND "${CMAKE_CXX_COMPILER}" -print-resource-dir
        OUTPUT_VARIABLE resource_dir
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY)
    file(TO_CMAKE_PATH "${resource_dir}" resource_dir)
    if(NOT IS_ABSOLUTE "${resource_dir}" OR NOT IS_DIRECTORY "${resource_dir}/lib/windows")
        _brace_sanitizer_fail("\"${CMAKE_CXX_COMPILER}\" -print-resource-dir printed "
                              "\"${resource_dir}\", which has no lib/windows folder. "
                              "Install LLVM with its compiler-rt libraries.")
    endif()
    set(${out_var} "${resource_dir}/lib/windows" PARENT_SCOPE)
endfunction()

# Only 64-bit runtimes are supported. 32-bit x86 also names its symbols
# differently, which the link options below do not handle.
function(_brace_clang_windows_runtime_arch out_var)
    set(arch_x64 x86_64)
    set(arch_ARM64 aarch64)
    set(arch "${arch_${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}}")
    if(NOT arch)
        _brace_sanitizer_fail("Clang ASan on Windows is not supported for the "
                              "\"${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}\" architecture. "
                              "Use a 64-bit (x64 or ARM64) compiler.")
    endif()
    set(${out_var} "${arch}" PARENT_SCOPE)
endfunction()

# Fails unless every file exists, and names each missing one.
function(_brace_require_clang_runtime_files)
    set(missing "")
    foreach(file IN LISTS ARGN)
        if(NOT EXISTS "${file}")
            string(APPEND missing "
  ${file}")
        endif()
    endforeach()
    if(missing)
        _brace_sanitizer_fail("the Clang ASan runtime is missing. Looked for:${missing}
"
                              "Install LLVM with its compiler-rt libraries.")
    endif()
endfunction()

function(_brace_apply_msvc_sanitizer)
    if(@@WS_UPPER@@_SANITIZER STREQUAL "address,undefined")
        message(WARNING "MSVC has no UndefinedBehaviorSanitizer; building with address only.")
    endif()
    add_compile_options(/fsanitize=address /Zi)
    add_link_options(/INCREMENTAL:NO)
endfunction()

# Clang on Windows links the dynamic ASan runtime, which only works with the
# release CRT. The runtime DLL is copied next to the binaries so tests run
# without PATH changes.
function(_brace_prepare_windows_clang_asan runtime_dir arch)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL" PARENT_SCOPE)
    set(asan_dll "${runtime_dir}/clang_rt.asan_dynamic-${arch}.dll")
    _brace_require_clang_runtime_files("${asan_dll}")
    file(COPY "${asan_dll}" DESTINATION "${CMAKE_BINARY_DIR}/bin")
endfunction()

# clang-cl takes Clang's -fsanitize flags, but CMake links with lld-link or
# link.exe, which know nothing of them. UBSan objects name their runtime through
# /DEFAULTLIB, so the linker only needs the folder. The ASan runtime is listed
# the way the clang-cl driver lists it for the release DLL CRT on 64-bit targets.
function(_brace_apply_clang_cl_sanitizer runtime_dir arch)
    set(flags -fsanitize=${@@WS_UPPER@@_SANITIZER} /clang:-fno-omit-frame-pointer)
    if(@@WS_UPPER@@_SANITIZER MATCHES "undefined")
        list(APPEND flags -fno-sanitize-recover=undefined)
    endif()
    add_compile_options(${flags})
    add_link_options("/LIBPATH:${runtime_dir}")
    if(@@WS_UPPER@@_SANITIZER MATCHES "address")
        set(asan_import "${runtime_dir}/clang_rt.asan_dynamic-${arch}.lib")
        set(asan_thunk "${runtime_dir}/clang_rt.asan_dynamic_runtime_thunk-${arch}.lib")
        _brace_require_clang_runtime_files("${asan_import}" "${asan_thunk}")
        add_link_options("${asan_import}" /INCLUDE:__asan_seh_interceptor
                         "/WHOLEARCHIVE:${asan_thunk}" /INCREMENTAL:NO)
    endif()
endfunction()

function(_brace_apply_gcc_clang_sanitizer)
    set(flags -fsanitize=${@@WS_UPPER@@_SANITIZER} -fno-omit-frame-pointer)
    if(@@WS_UPPER@@_SANITIZER MATCHES "undefined")
        list(APPEND flags -fno-sanitize-recover=undefined)
    endif()
    if(@@WS_UPPER@@_SANITIZER STREQUAL "memory")
        list(APPEND flags -fsanitize-memory-track-origins=2)
    endif()
    add_compile_options(${flags})
    add_link_options(-fsanitize=${@@WS_UPPER@@_SANITIZER})
endfunction()

# Sets up the Windows runtime (and the release CRT when ASan is on) in the
# caller's scope, then applies the flags for the compiler's front end.
macro(_brace_apply_windows_clang_sanitizer)
    _brace_clang_windows_runtime_dir(_brace_runtime_dir)
    set(_brace_runtime_arch "")
    if(@@WS_UPPER@@_SANITIZER MATCHES "address")
        _brace_clang_windows_runtime_arch(_brace_runtime_arch)
        _brace_prepare_windows_clang_asan("${_brace_runtime_dir}" "${_brace_runtime_arch}")
    endif()
    if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        _brace_apply_clang_cl_sanitizer("${_brace_runtime_dir}" "${_brace_runtime_arch}")
    else()
        _brace_apply_gcc_clang_sanitizer()
    endif()
endmacro()

if(@@WS_UPPER@@_SANITIZER)
    _brace_check_sanitizer_value()
    _brace_check_sanitizer_support()
    # CMake sets MSVC for clang-cl too, so the compiler ID tells real MSVC apart.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        _brace_apply_msvc_sanitizer()
    elseif(WIN32)
        _brace_apply_windows_clang_sanitizer()
    else()
        _brace_apply_gcc_clang_sanitizer()
    endif()
endif()
