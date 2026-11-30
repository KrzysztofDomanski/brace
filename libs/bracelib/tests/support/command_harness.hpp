#pragma once

#include "bracelib/context.hpp"
#include "bracelib/file_writer.hpp"
#include "bracelib/host.hpp"
#include "bracelib/process.hpp"
#include "support/fake_environment.hpp"
#include "support/fake_tool_finder.hpp"
#include "support/string_stream_console.hpp"
#include "support/temp_dir.hpp"

#include <filesystem>

namespace brace {

// What a command test needs: a temp folder as the current folder, real file writes inside it,
// and fakes for processes, tools and the environment. git is on the fake PATH.
class CommandHarness final {
public:
    CommandHarness() { tools.add("git", temp.path() / "fake-bin" / "git"); }

    // A context over the harness services, writing through `files` and run from `cwd`.
    [[nodiscard]] Context context(FileWriter& files, const std::filesystem::path& cwd) {
        Context ctx(console.console(), runner, files, tools, env);
        ctx.set_host(detect_host());
        ctx.set_cwd(cwd);
        return ctx;
    }
    [[nodiscard]] Context context(const std::filesystem::path& cwd) { return context(disk, cwd); }
    [[nodiscard]] Context context() { return context(disk, temp.path()); }

    TempDir temp;
    StringStreamConsole console;
    RecordingProcessRunner runner;
    DiskFileWriter disk;
    FakeToolFinder tools;
    FakeEnvironment env;
};

} // namespace brace
