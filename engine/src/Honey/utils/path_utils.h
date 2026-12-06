#pragma once

#include "Honey/utils/string_utils.h"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace Honey::PathUtils {

    // lexically_normal() without a trailing separator ("Assets/models/" -> "Assets/models"), so two spellings
    // of the same folder compare equal.
    inline std::filesystem::path normalized(const std::filesystem::path& path) {
        std::string s = path.lexically_normal().generic_string();
        while (s.size() > 1 && s.back() == '/')
            s.pop_back();
        return std::filesystem::path(s).make_preferred();
    }

    // True when `path` is `folder` itself or anything underneath it. Lexical only (no filesystem access, no
    // symlink resolution): both paths should be absolute. Matches whole segments, so "Assets/models2" is not
    // inside "Assets/models".
    inline bool is_within(const std::filesystem::path& path, const std::filesystem::path& folder) {
        const std::string p = normalized(path).generic_string();
        const std::string f = normalized(folder).generic_string();
        if (f.empty() || p.size() < f.size() || p.compare(0, f.size(), f) != 0)
            return false;
        return p.size() == f.size() || f.back() == '/' || p[f.size()] == '/';
    }

    // `path` with its `from` prefix replaced by `to` (Assets/old/a.png, Assets/old -> Assets/new/a.png).
    // Returns `path` unchanged when it isn't within `from`.
    inline std::filesystem::path rebase(const std::filesystem::path& path, const std::filesystem::path& from,
                                        const std::filesystem::path& to) {
        if (!is_within(path, from))
            return path;
        const std::filesystem::path rel = normalized(path).lexically_relative(normalized(from));
        return rel == "." ? normalized(to) : normalized(to / rel);
    }

    // A single file/folder name that is valid on every platform a project can be copied to (Linux, Windows,
    // macOS). False with a readable reason in `why` otherwise.
    inline bool is_portable_name(std::string_view name, std::string& why) {
        if (name.empty()) {
            why = "The name is empty";
            return false;
        }
        if (name == "." || name == "..") {
            why = "'.' and '..' aren't valid names";
            return false;
        }
        for (const char c : name) {
            if (c == '/' || c == '\\') {
                why = "Names can't contain '/' or '\\'";
                return false;
            }
            if (static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"|?*").find(c) != std::string_view::npos) {
                why = "Names can't contain control characters or any of < > : \" | ? *";
                return false;
            }
        }
        if (name.back() == '.' || name.back() == ' ') {
            why = "Names can't end with '.' or a space (Windows drops them)";
            return false;
        }
        // Reserved device names on Windows, with or without an extension (CON, con.txt, ...).
        const std::string_view stem = name.substr(0, name.find('.'));
        static constexpr std::array<std::string_view, 22> reserved = {
            "CON", "PRN", "AUX", "NUL",
            "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
            "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
        };
        for (const std::string_view r : reserved) {
            if (StringUtils::iequals(stem, r)) {
                why = "'" + std::string(stem) + "' is a reserved name on Windows";
                return false;
            }
        }
        return true;
    }
}
