# Sanitizer instrumentation. Flags are added globally (including GoogleTest)
# because MSVC's ASan and MSan both need every object file instrumented alike.
# Include this file before any target is created.

set(BRACE_SANITIZER "" CACHE STRING
    "Sanitizers to build with: empty, address, undefined, address,undefined, thread, memory")
set_property(CACHE BRACE_SANITIZER PROPERTY STRINGS
    "" address undefined "address,undefined" thread memory)

function(_brace_sanitizer_fail reason)
    message(FATAL_ERROR "BRACE_SANITIZER=\"${BRACE_SANITIZER}\": ${reason}")
endfunction()

function(_brace_check_sanitizer_value)
    set(known "" address undefined "address,undefined" thread memory)
    if(NOT BRACE_SANITIZER IN_LIST known)
        _brace_sanitizer_fail("unknown value. Use one of: address, undefined, address,undefined, "
                              "thread, memory. thread and memory cannot be combined with others.")
    endif()
endfunction()

function(_brace_check_sanitizer_support)
    if(BRACE_SANITIZER STREQUAL "thread" AND (MSVC OR WIN32))
        _brace_sanitizer_fail("ThreadSanitizer is not available on Windows.")
    endif()
    if(BRACE_SANITIZER STREQUAL "undefined" AND MSVC)
        _brace_sanitizer_fail("UndefinedBehaviorSanitizer is not available with MSVC.")
    endif()
    if(BRACE_SANITIZER STREQUAL "memory" AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        _brace_sanitizer_fail("MemorySanitizer needs Clang.")
    endif()
    if(BRACE_SANITIZER STREQUAL "memory" AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        _brace_sanitizer_fail("MemorySanitizer runs on Linux only.")
    endif()
endfunction()

# Clang on Windows links the dynamic ASan runtime, which only works with the
# release CRT. The runtime DLL is copied next to the binaries so tests run
# without PATH changes.
function(_brace_prepare_windows_clang_asan)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL" PARENT_SCOPE)
    execute_process(
        COMMAND "${CMAKE_CXX_COMPILER}" -print-resource-dir
        OUTPUT_VARIABLE resource_dir
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY)
    file(GLOB asan_runtime "${resource_dir}/lib/windows/clang_rt.asan_dynamic-*.dll")
    if(asan_runtime)
        file(COPY ${asan_runtime} DESTINATION "${CMAKE_BINARY_DIR}/bin")
    endif()
endfunction()

function(_brace_apply_msvc_sanitizer)
    # MSVC has no UBSan, so the combined preset falls back to ASan alone.
    if(BRACE_SANITIZER STREQUAL "address,undefined")
        message(WARNING "MSVC has no UndefinedBehaviorSanitizer; building with address only.")
    endif()
    add_compile_options(/fsanitize=address /Zi)
    add_link_options(/INCREMENTAL:NO)
endfunction()

function(_brace_apply_gcc_clang_sanitizer)
    set(flags -fsanitize=${BRACE_SANITIZER} -fno-omit-frame-pointer)
    if(BRACE_SANITIZER MATCHES "undefined")
        list(APPEND flags -fno-sanitize-recover=undefined)
    endif()
    if(BRACE_SANITIZER STREQUAL "memory")
        list(APPEND flags -fsanitize-memory-track-origins=2)
    endif()
    add_compile_options(${flags})
    add_link_options(-fsanitize=${BRACE_SANITIZER})
endfunction()

if(BRACE_SANITIZER)
    _brace_check_sanitizer_value()
    _brace_check_sanitizer_support()
    if(MSVC)
        _brace_apply_msvc_sanitizer()
    else()
        if(WIN32 AND BRACE_SANITIZER MATCHES "address")
            _brace_prepare_windows_clang_asan()
        endif()
        _brace_apply_gcc_clang_sanitizer()
    endif()
endif()
