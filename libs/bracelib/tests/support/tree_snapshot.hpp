#pragma once

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

namespace brace {

// Every file and folder below `root`, by generic relative path, with each file's bytes. Folders
// map to "<dir>", so an empty folder left behind shows up too. Comparing two snapshots tells
// whether anything below `root` changed.
inline std::map<std::string, std::string> snapshot_tree(const std::filesystem::path& root) {
    std::map<std::string, std::string> tree;
    if (!std::filesystem::exists(root)) {
        return tree;
    }
    for (const std::filesystem::directory_entry& entry :
         std::filesystem::recursive_directory_iterator(root)) {
        const std::string relative = entry.path().lexically_relative(root).generic_string();
        if (entry.is_directory()) {
            tree[relative] = "<dir>";
            continue;
        }
        std::ifstream stream(entry.path(), std::ios::binary);
        tree[relative] =
            std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }
    return tree;
}

inline std::string read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

inline void write_file(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream << content;
}

} // namespace brace
