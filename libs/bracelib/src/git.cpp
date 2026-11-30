#include "bracelib/git.hpp"

#include "bracelib/errors.hpp"
#include "bracelib/process.hpp"
#include "bracelib/utf8.hpp"

#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {

namespace {

constexpr std::string_view git_program = "git";
constexpr std::string_view commit_message = "Initial commit from brace";
// Path text per `git add` call. Windows limits a command line to 32767 characters; this leaves
// plenty of room for the program path and the other arguments.
constexpr std::size_t max_batch_length = 8000;

// A git command and the warning that tells the user what is left to do when it fails.
struct GitStep {
    Command command;
    std::string warning_on_failure;
};

struct StepOutcome {
    std::optional<int> exit_code; // empty when git could not be started
    std::string start_failure;
};

// What `git rev-parse --local-env-vars` lists: the variables git itself clears before it runs a
// command in another repository. git exports them to hooks and `git -c` sets GIT_CONFIG_PARAMETERS,
// so brace run from a hook would otherwise commit into the outer repository, borrow its objects
// or pick up its configuration. The GIT_CONFIG_KEY_<n> and GIT_CONFIG_VALUE_<n> pairs are read
// only up to GIT_CONFIG_COUNT, so clearing the count is enough.
std::vector<std::string> repository_local_variables() {
    return {"GIT_ALTERNATE_OBJECT_DIRECTORIES",
            "GIT_CONFIG",
            "GIT_CONFIG_PARAMETERS",
            "GIT_CONFIG_COUNT",
            "GIT_OBJECT_DIRECTORY",
            "GIT_DIR",
            "GIT_WORK_TREE",
            "GIT_IMPLICIT_WORK_TREE",
            "GIT_GRAFT_FILE",
            "GIT_INDEX_FILE",
            "GIT_NO_REPLACE_OBJECTS",
            "GIT_REPLACE_REF_BASE",
            "GIT_PREFIX",
            "GIT_SHALLOW_FILE",
            "GIT_COMMON_DIR"};
}

std::string without_repository(const Context& ctx) {
    return ctx.dry_run() ? "the workspace would have no repository"
                         : "created the workspace without a repository";
}

// `files` split so that the path text of each part stays within max_batch_length. A part holds
// at least one path, however long.
std::vector<std::vector<std::string>> batches(const std::vector<std::filesystem::path>& files) {
    std::vector<std::vector<std::string>> parts;
    std::size_t length = 0;
    for (const std::filesystem::path& file : files) {
        std::string path = generic_utf8_from_path(file);
        if (parts.empty() || length + path.size() > max_batch_length) {
            parts.emplace_back();
            length = 0;
        }
        length += path.size() + 1;
        parts.back().push_back(std::move(path));
    }
    return parts;
}

std::vector<GitStep> repository_steps(const Context& ctx, const std::filesystem::path& root,
                                      const std::vector<std::filesystem::path>& files) {
    const auto git = [&root](std::vector<std::string> args) {
        return Command{.program = std::string(git_program),
                       .args = std::move(args),
                       .working_dir = root,
                       .env = {},
                       .unset_env = repository_local_variables()};
    };
    std::vector<GitStep> steps{
        {.command = git({"init", "-q"}),
         .warning_on_failure = "git init failed; " + without_repository(ctx)},
    };
    for (std::vector<std::string>& batch : batches(files)) {
        // core.safecrlf=false: Git for Windows with core.autocrlf would print one LF/CRLF warning
        // per file and bury the result line.
        std::vector<std::string> args{"-c", "core.safecrlf=false", "add", "--"};
        args.insert(args.end(), std::make_move_iterator(batch.begin()),
                    std::make_move_iterator(batch.end()));
        steps.push_back({.command = git(std::move(args)),
                         .warning_on_failure = "git add failed; the repository has no commit yet, "
                                               "so add the files and commit them yourself"});
    }
    steps.push_back({.command = git({"commit", "-q", "-m", std::string(commit_message)}),
                     .warning_on_failure =
                         "git commit failed; the files are staged, so fix what git reported "
                         "(often a missing user.name or user.email) and run `git commit`"});
    return steps;
}

// The runner throws Error when git cannot be started. The workspace is already written by then,
// so that becomes a warning too.
StepOutcome run_step(Context& ctx, const Command& command) {
    ctx.console().command(command);
    StepOutcome outcome;
    try {
        outcome.exit_code = ctx.runner().run(command);
    } catch (const Error& error) {
        outcome.start_failure = error.what();
    }
    return outcome;
}

} // namespace

void init_repository(Context& ctx, const std::filesystem::path& root,
                     const std::vector<std::filesystem::path>& files) {
    if (!ctx.tools().find(git_program)) {
        ctx.console().warning("git not found; " + without_repository(ctx));
        return;
    }
    for (const GitStep& step : repository_steps(ctx, root, files)) {
        const StepOutcome outcome = run_step(ctx, step.command);
        if (!outcome.exit_code) {
            ctx.console().warning(outcome.start_failure + "; " + without_repository(ctx));
            return;
        }
        if (*outcome.exit_code != 0) {
            ctx.console().warning(step.warning_on_failure);
            return;
        }
    }
}

} // namespace brace
