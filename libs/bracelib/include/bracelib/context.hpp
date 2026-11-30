#pragma once

#include "bracelib/console.hpp"
#include "bracelib/environment.hpp"
#include "bracelib/file_writer.hpp"
#include "bracelib/host.hpp"
#include "bracelib/process.hpp"
#include "bracelib/tools.hpp"

#include <filesystem>
#include <utility>

namespace brace {

// The services and settings every command receives. The CLI builds the real one; tests build one
// over fakes. The services are held by pointer to objects the caller keeps alive.
class Context final {
public:
    Context(Console& console, ProcessRunner& runner, FileWriter& files, const ToolFinder& tools,
            const Environment& env) noexcept
        : console_(&console), runner_(&runner), files_(&files), tools_(&tools), env_(&env) {}

    [[nodiscard]] Console& console() const noexcept { return *console_; }
    // SystemProcessRunner, or RecordingProcessRunner for --dry-run.
    [[nodiscard]] ProcessRunner& runner() const noexcept { return *runner_; }
    [[nodiscard]] FileWriter& files() const noexcept { return *files_; }
    [[nodiscard]] const ToolFinder& tools() const noexcept { return *tools_; }
    [[nodiscard]] const Environment& env() const noexcept { return *env_; }

    [[nodiscard]] const HostInfo& host() const noexcept { return host_; }
    // Absolute.
    [[nodiscard]] const std::filesystem::path& cwd() const noexcept { return cwd_; }
    // With --dry-run, file-writing commands print what they would write instead of writing it.
    [[nodiscard]] bool dry_run() const noexcept { return dry_run_; }

    void set_host(const HostInfo& host) noexcept { host_ = host; }
    void set_cwd(std::filesystem::path cwd) { cwd_ = std::move(cwd); }
    void set_dry_run(bool dry_run) noexcept { dry_run_ = dry_run; }

private:
    Console* console_;
    ProcessRunner* runner_;
    FileWriter* files_;
    const ToolFinder* tools_;
    const Environment* env_;
    HostInfo host_;
    std::filesystem::path cwd_;
    bool dry_run_ = false;
};

} // namespace brace
