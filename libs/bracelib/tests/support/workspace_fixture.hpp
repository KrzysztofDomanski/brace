#pragma once

#include "bracelib/commands.hpp"
#include "bracelib/context.hpp"
#include "bracelib/host.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"
#include "bracelib/requests.hpp"
#include "support/command_harness.hpp"
#include "support/string_stream_console.hpp"
#include "support/tree_snapshot.hpp"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace brace {

// A `brace new demo --vcs none` workspace in a temp folder for the commands that drive CMake:
// cmake, ctest and ninja are on the fake PATH, processes are recorded, and the host is Linux
// unless a test says otherwise.
class WorkspaceFixture final {
public:
    explicit WorkspaceFixture(MemberKind kind = MemberKind::app) {
        NewRequest request;
        request.name = "demo";
        request.kind = kind;
        request.vcs = Vcs::none;
        Context ctx = setup_context(harness.temp.path());
        (void)run_new(ctx, request);
        const std::filesystem::path bin = harness.temp.path() / "fake-bin";
        harness.tools.add("cmake", bin / "cmake");
        harness.tools.add("ctest", bin / "ctest");
        harness.tools.add("ninja", bin / "ninja");
    }

    void add(std::string name, MemberKind kind, std::vector<std::string> deps = {}) {
        AddRequest request;
        request.name = std::move(name);
        request.kind = kind;
        request.deps = std::move(deps);
        Context ctx = setup_context(root);
        (void)run_add(ctx, request);
    }

    // Makes build/<preset> look configured by Ninja, so commands skip `cmake --preset`. `cache`
    // adds entries to the CMakeCache.txt.
    void configured(const std::string& preset, const std::string& cache = "") const {
        write_file(root / "build" / preset / "CMakeCache.txt",
                   "CMAKE_GENERATOR:INTERNAL=Ninja\n" + cache);
        write_file(root / "build" / preset / "build.ninja", "");
    }

    // An executable the build would have made, at build/<preset>/bin/<relative>.
    [[nodiscard]] std::filesystem::path built(const std::string& preset,
                                              const std::filesystem::path& relative) const {
        const std::filesystem::path path = root / "build" / preset / "bin" / relative;
        write_file(path, "binary");
        return path;
    }

    [[nodiscard]] Context context() {
        Context ctx = harness.context(root);
        ctx.set_host(host);
        ctx.set_dry_run(dry_run);
        return ctx;
    }

    [[nodiscard]] Context setup_context(const std::filesystem::path& cwd) {
        Context ctx(setup_console.console(), harness.runner, harness.disk, harness.tools,
                    harness.env);
        ctx.set_host(host);
        ctx.set_cwd(cwd);
        return ctx;
    }

    // Each recorded command as the `> ...` line brace prints for it.
    [[nodiscard]] std::vector<std::string> shown_commands() const {
        std::vector<std::string> lines;
        for (const Command& command : harness.runner.commands()) {
            lines.push_back(display_command(command));
        }
        return lines;
    }

    CommandHarness harness;
    // Takes what `new` and `add` print, so harness.console holds only the tested command's output.
    StringStreamConsole setup_console;
    std::filesystem::path root = harness.temp.path() / "demo";
    HostInfo host{.os = HostOs::linux, .arm64 = false};
    bool dry_run = false;
};

} // namespace brace
