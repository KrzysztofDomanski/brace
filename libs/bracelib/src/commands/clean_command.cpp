#include "bracelib/commands.hpp"
#include "bracelib/file_transaction.hpp"
#include "bracelib/safe_remove.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"

#include <filesystem>
#include <string>

namespace brace {

int run_clean(Context& ctx, const CleanRequest& request) {
    const Workspace workspace = require_workspace(ctx.cwd());
    const std::filesystem::path target = clean_target(workspace, request.profile);
    const std::string shown = generic_utf8_from_path(target.lexically_relative(workspace.root));
    if (!entry_exists(target)) {
        ctx.console().info("nothing to clean");
        return 0;
    }
    if (ctx.dry_run()) {
        ctx.console().info("would remove " + shown);
        return 0;
    }
    remove_tree(ctx.files(), workspace, target);
    ctx.console().status("Removed", shown);
    return 0;
}

} // namespace brace
