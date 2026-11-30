#pragma once

#include "bracelib/member.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace brace {

// One request per command. The CLI fills them from the command line after checking option
// shapes (enum values, numbers, exclusive flags); commands check everything that needs the file
// system or the workspace.

enum class Vcs : std::uint8_t { git, none };
enum class Sanitizer : std::uint8_t { address, undefined, thread, memory };

struct ProfileFlags {
    bool release = false;
    bool dist = false;
    std::optional<std::string> profile;
};

struct GlobalOptions {
    bool quiet = false;
    bool dry_run = false;
};

struct NewRequest {
    std::string name;
    MemberKind kind = MemberKind::app;
    int cxx_std = 20;
    Vcs vcs = Vcs::git;
    bool ci = true;
    std::optional<std::filesystem::path> path; // relative to the current folder
};

struct InitRequest {
    std::optional<std::string> name; // the folder's name when empty
    MemberKind kind = MemberKind::app;
    int cxx_std = 20;
    Vcs vcs = Vcs::git;
    bool ci = true;
    std::optional<std::filesystem::path> path; // relative to the current folder
};

struct AddRequest {
    std::string name;
    MemberKind kind = MemberKind::app;
    std::vector<std::string> deps;
    std::optional<std::filesystem::path> path; // relative to the current folder
};

struct BuildRequest {
    ProfileFlags profile;
    std::optional<std::string> member;
    std::optional<int> jobs;
    std::optional<std::string> target;
    bool verbose = false;
};

struct RunRequest {
    ProfileFlags profile;
    std::optional<std::string> member;
    std::optional<std::string> example;
    std::vector<std::string> args;
};

struct TestRequest {
    ProfileFlags profile;
    std::optional<Sanitizer> sanitize;
    std::optional<std::string> member;
    std::optional<std::string> filter;
    std::vector<std::string> ctest_args;
};

struct ValgrindRequest {
    bool run_app = false;
    std::optional<std::string> member;
    std::vector<std::string> args;
};

struct CheckRequest {
    std::vector<std::string> only; // names from asan, tsan, valgrind; empty means all
};

struct FmtRequest {
    bool check = false;
    std::optional<std::string> member;
};

struct LintRequest {
    bool fix = false;
    std::optional<std::string> member;
};

struct CoverageRequest {};

struct CleanRequest {
    std::optional<std::string> profile;
};

using Request = std::variant<NewRequest, InitRequest, AddRequest, BuildRequest, RunRequest,
                             TestRequest, ValgrindRequest, CheckRequest, FmtRequest, LintRequest,
                             CoverageRequest, CleanRequest>;

} // namespace brace
