# Renders a fresh workspace with bracelib_write_workspace and configures it with
# each sanitizer value, checking that unsupported combinations stop configure
# with the message from cmake/Sanitizers.cmake and that supported ones do not.
# Testing is off, so configure fetches nothing.
# Usage: cmake -DWRITE_WORKSPACE=<exe> -DWORK_DIR=<folder> -DGENERATOR=<name>
#              -DCXX_COMPILER=<path> -DCXX_COMPILER_ID=<id>
#              [-DCXX_FRONTEND_VARIANT=<GNU|MSVC>] -P sanitizer_errors_check.cmake

foreach(required WRITE_WORKSPACE WORK_DIR GENERATOR CXX_COMPILER CXX_COMPILER_ID)
    if(NOT ${required})
        message(FATAL_ERROR "sanitizer_errors_check.cmake needs -D${required}=<value>")
    endif()
endforeach()
# The runtime probes below write WORK_DIR into CMake code, where a backslash would be an escape.
file(TO_CMAKE_PATH "${WORK_DIR}" WORK_DIR)

file(REMOVE_RECURSE "${WORK_DIR}")
execute_process(
    COMMAND "${WRITE_WORKSPACE}" "${WORK_DIR}" sancheck app
    RESULT_VARIABLE write_result)
if(NOT write_result EQUAL 0)
    message(FATAL_ERROR "bracelib_write_workspace failed: ${write_result}")
endif()

# One build folder for every run: the compiler is detected once, and each run
# sets the sanitizer value and build type again.
set(build_type Debug)
function(configure_with value out_result out_output)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -S "${WORK_DIR}" -B "${WORK_DIR}/build" -G "${GENERATOR}"
            "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}" "-DCMAKE_BUILD_TYPE=${build_type}"
            -DBUILD_TESTING=OFF "-DSANCHECK_SANITIZER=${value}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output)
    # CMake wraps and indents error text, so compare with runs of whitespace folded.
    string(REGEX REPLACE "[ \t\r\n]+" " " output "${output}")
    set(${out_result} "${result}" PARENT_SCOPE)
    set(${out_output} "${output}" PARENT_SCOPE)
endfunction()

# The expected message may be split over several string arguments; they are joined.
function(expect_error value)
    string(CONCAT expected ${ARGN})
    configure_with("${value}" result output)
    if(result EQUAL 0)
        message(FATAL_ERROR "${build_type} configure with SANCHECK_SANITIZER=\"${value}\" "
            "succeeded; expected: ${expected}\n${output}")
    endif()
    string(FIND "${output}" "SANCHECK_SANITIZER=\"${value}\": ${expected}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "configure with SANCHECK_SANITIZER=\"${value}\" failed without "
            "the expected message: ${expected}\n${output}")
    endif()
    message(STATUS "\"${value}\" stopped configure with: ${expected}")
endfunction()

function(expect_success value)
    configure_with("${value}" result output)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "configure with SANCHECK_SANITIZER=\"${value}\" failed:\n${output}")
    endif()
    message(STATUS "\"${value}\" configured")
endfunction()

expect_success("")
expect_error("bogus" "unknown value. Use one of: address, undefined, address,undefined, thread, "
    "memory. thread and memory cannot be combined with others.")
expect_error("address,thread" "unknown value.")

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    expect_error("thread" "ThreadSanitizer is not available on Windows. "
        "Use address instead, or address,undefined with Clang.")
endif()

if(NOT CXX_COMPILER_ID STREQUAL "Clang")
    expect_error("memory" "MemorySanitizer needs Clang. "
        "Configure with -DCMAKE_CXX_COMPILER=clang++ or use the msan preset.")
elseif(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    expect_error("memory" "MemorySanitizer runs on Linux only. "
        "Use address or address,undefined on this system.")
endif()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows" AND CXX_COMPILER_ID STREQUAL "Clang"
   AND CXX_FRONTEND_VARIANT STREQUAL "GNU")
    foreach(build_type IN ITEMS Debug Release)
        expect_error("undefined" "UndefinedBehaviorSanitizer alone does not link with clang++ on "
            "Windows. Use address,undefined, or configure with clang-cl.")
    endforeach()
    set(build_type Debug)
endif()

if(CXX_COMPILER_ID STREQUAL "MSVC")
    expect_error("undefined" "UndefinedBehaviorSanitizer is not available with MSVC. "
        "Use address, or address,undefined with clang-cl or Clang.")
endif()

# The value every generated asan preset uses must configure with this compiler.
expect_success("address,undefined")

# The Clang-on-Windows runtime lookup trusts only what the compiler prints. Its
# helpers need no project, so a script run of the generated Sanitizers.cmake
# checks them with fake compilers that print a chosen resource folder.
set(probe_dir "${WORK_DIR}/runtime_probe")
file(REMOVE_RECURSE "${probe_dir}")
file(MAKE_DIRECTORY "${probe_dir}/resource/lib/windows" "${probe_dir}/no_runtime_folder")

# Writes a fake compiler that prints `text` (nothing when empty) and exits 0.
function(write_fake_compiler name text out_path)
    if(CMAKE_HOST_WIN32)
        set(path "${probe_dir}/${name}.cmd")
        set(body "@echo off\r\n")
        if(NOT text STREQUAL "")
            string(APPEND body "echo ${text}\r\n")
        endif()
        file(WRITE "${path}" "${body}")
    else()
        set(path "${probe_dir}/${name}")
        file(WRITE "${path}" "#!/bin/sh\nprintf '%s' '${text}'\n")
        file(CHMOD "${path}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    endif()
    set(${out_path} "${path}" PARENT_SCOPE)
endfunction()

# Runs `steps` (CMake code) after including the generated Sanitizers.cmake with
# CMAKE_CXX_COMPILER set to `compiler`.
function(run_probe compiler steps out_result out_output)
    file(WRITE "${probe_dir}/probe.cmake"
        "include(\"${WORK_DIR}/cmake/Sanitizers.cmake\")\n"
        "set(SANCHECK_SANITIZER address)\n"
        "set(CMAKE_CXX_COMPILER \"${compiler}\")\n"
        "set(CMAKE_BINARY_DIR \"${probe_dir}/build\")\n"
        "${steps}\n")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -P "${probe_dir}/probe.cmake"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output)
    string(REGEX REPLACE "[ \t\r\n]+" " " output "${output}")
    set(${out_result} "${result}" PARENT_SCOPE)
    set(${out_output} "${output}" PARENT_SCOPE)
endfunction()

function(expect_probe_error label compiler steps)
    string(CONCAT expected ${ARGN})
    run_probe("${compiler}" "${steps}" result output)
    if(result EQUAL 0)
        message(FATAL_ERROR "runtime probe \"${label}\" succeeded; expected: ${expected}\n${output}")
    endif()
    string(FIND "${output}" "${expected}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "runtime probe \"${label}\" failed without the expected message: "
            "${expected}\n${output}")
    endif()
    message(STATUS "runtime probe \"${label}\" stopped with: ${expected}")
endfunction()

set(find_dir "_brace_clang_windows_runtime_dir(dir)\nmessage(STATUS \"dir=[\${dir}]\")")

write_fake_compiler(prints_nothing "" silent_compiler)
expect_probe_error("empty resource dir" "${silent_compiler}" "${find_dir}"
    "-print-resource-dir printed \"\", which has no lib/windows folder. "
    "Install LLVM with its compiler-rt libraries.")

write_fake_compiler(prints_relative "relative/dir" relative_compiler)
expect_probe_error("relative resource dir" "${relative_compiler}" "${find_dir}"
    "-print-resource-dir printed \"relative/dir\", which has no lib/windows folder.")

write_fake_compiler(prints_no_runtime "${probe_dir}/no_runtime_folder" bare_compiler)
expect_probe_error("resource dir without lib/windows" "${bare_compiler}" "${find_dir}"
    "-print-resource-dir printed \"${probe_dir}/no_runtime_folder\", which has no lib/windows "
    "folder.")

write_fake_compiler(prints_resource "${probe_dir}/resource" good_compiler)
set(runtime_dir "${probe_dir}/resource/lib/windows")
run_probe("${good_compiler}" "${find_dir}" result output)
string(FIND "${output}" "dir=[${runtime_dir}]" at)
if(NOT result EQUAL 0 OR at EQUAL -1)
    message(FATAL_ERROR "runtime probe with a valid resource dir did not return "
        "${runtime_dir}:\n${output}")
endif()

set(prepare_x64
    "${find_dir}\nset(CMAKE_CXX_COMPILER_ARCHITECTURE_ID x64)\n"
    "_brace_clang_windows_runtime_arch(arch)\n"
    "_brace_prepare_windows_clang_asan(\"\${dir}\" \"\${arch}\")")
string(CONCAT prepare_x64 ${prepare_x64})
expect_probe_error("missing ASan DLL" "${good_compiler}" "${prepare_x64}"
    "the Clang ASan runtime is missing. Looked for: "
    "${runtime_dir}/clang_rt.asan_dynamic-x86_64.dll Install LLVM with its compiler-rt libraries.")

expect_probe_error("missing clang-cl libraries" "${good_compiler}"
    "_brace_require_clang_runtime_files(\"${runtime_dir}/a.lib\" \"${runtime_dir}/b.lib\")"
    "Looked for: ${runtime_dir}/a.lib ${runtime_dir}/b.lib Install LLVM")

expect_probe_error("32-bit x86" "${good_compiler}"
    "set(CMAKE_CXX_COMPILER_ARCHITECTURE_ID X86)\n_brace_clang_windows_runtime_arch(arch)"
    "Clang ASan on Windows is not supported for the \"X86\" architecture. "
    "Use a 64-bit (x64 or ARM64) compiler.")

# With the DLL present it is copied next to the binaries.
file(WRITE "${runtime_dir}/clang_rt.asan_dynamic-x86_64.dll" "fake runtime")
run_probe("${good_compiler}" "${prepare_x64}" result output)
if(NOT result EQUAL 0 OR NOT EXISTS "${probe_dir}/build/bin/clang_rt.asan_dynamic-x86_64.dll")
    message(FATAL_ERROR "runtime probe did not copy the ASan DLL into bin/:\n${output}")
endif()
message(STATUS "runtime probes passed")
