#ifdef HN_PLATFORM_MACOS
#include "hnpch.h"
#include "Honey/utils/platform_utils.h"

#include <crt_externs.h>
#include <spawn.h>
#include <sys/wait.h>

#include <string>
#include <vector>
#include <algorithm>
#include <cstdlib> // free
#include <climits>
#include <mach-o/dyld.h>

// Bridge functions implemented in macos_file_dialog_bridge.mm
extern "C" {
    // Returns a heap-allocated C string (UTF-8) with the selected path, or nullptr if cancelled.
    // The caller must free() the returned pointer.
    const char* hn_mac_open_file(const char* extensions_csv);
    const char* hn_mac_save_file(const char* extensions_csv);
    const char* hn_mac_open_folder();
}

namespace {

// Parse a Windows-style filter string into a list of file extensions.
static std::vector<std::string> parse_extensions_from_filter(const char* filter) {
    std::vector<std::string> extensions;
    if (!filter || !*filter) return extensions;

    const char* p = filter;
    while (*p) {
        // Skip description
        while (*p) ++p;
        ++p; // move past NUL

        if (!*p) break; // no pattern following

        // Pattern token (e.g., "*.png;*.jpg")
        const char* pattern_start = p;
        while (*p) ++p;
        std::string pattern(pattern_start, p);

        // Split by ';'
        size_t start = 0;
        while (start < pattern.size()) {
            size_t end = pattern.find(';', start);
            if (end == std::string::npos) end = pattern.size();
            std::string item = pattern.substr(start, end - start);
            // Trim spaces
            item.erase(0, item.find_first_not_of(" \t"));
            if (!item.empty())
                item.erase(item.find_last_not_of(" \t") + 1);

            if (!item.empty()) {
                if (item[0] == '*') item.erase(0, 1);
                if (!item.empty() && item[0] == '.') item.erase(0, 1);

                if (!item.empty() && item.find_first_of("\\/*?") == std::string::npos) {
                    std::transform(item.begin(), item.end(), item.begin(),
                                   [](unsigned char c){ return (char)std::tolower(c); });
                    if (std::find(extensions.begin(), extensions.end(), item) == extensions.end()) {
                        extensions.push_back(item);
                    }
                }
            }

            start = end + (end < pattern.size() ? 1 : 0);
        }

        ++p; // move past NUL
    }

    return extensions;
}

// Join extensions into a comma-separated string (e.g., "png,jpg,jpeg")
static std::string join_extensions_csv(const std::vector<std::string>& exts) {
    if (exts.empty()) return std::string();
    std::string out;
    out.reserve(exts.size() * 4);
    for (size_t i = 0; i < exts.size(); ++i) {
        if (i) out += ',';
        out += exts[i];
    }
    return out;
}

} // namespace

namespace Honey {

    std::string FileDialogs::open_file(const char* filter) {
        auto exts = parse_extensions_from_filter(filter);
        std::string csv = join_extensions_csv(exts);

        const char* result = hn_mac_open_file(csv.empty() ? nullptr : csv.c_str());
        if (!result) return std::string();

        std::string path(result);
        std::free((void*)result);
        return path;
    }

    std::string FileDialogs::save_file(const char* filter) {
        auto exts = parse_extensions_from_filter(filter);
        std::string csv = join_extensions_csv(exts);

        const char* result = hn_mac_save_file(csv.empty() ? nullptr : csv.c_str());
        if (!result) return std::string();

        std::string path(result);
        std::free((void*)result);
        return path;
    }

    std::string FileDialogs::open_folder() {
        const char* result = hn_mac_open_folder();
        if (!result) return std::string();

        std::string path(result);
        std::free((void*)result);
        return path;
    }

    std::filesystem::path Platform::get_executable_path() {
        uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size); // query required size
        std::string buf(size, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) != 0)
            return {};
        char resolved[PATH_MAX];
        if (!realpath(buf.c_str(), resolved))
            return std::filesystem::path(buf.c_str());
        return std::filesystem::path(resolved);
    }

    bool Platform::open_folder(const std::filesystem::path& folder) {
        // posix_spawn, not std::system: no shell, so no quoting problems in the path.
        std::string path = std::filesystem::absolute(folder).string();
        char open_cmd[] = "/usr/bin/open";
        char* argv[] = { open_cmd, path.data(), nullptr };
        pid_t pid = 0;
        if (posix_spawn(&pid, open_cmd, nullptr, nullptr, argv, *_NSGetEnviron()) != 0)
            return false;
        int status = 0;
        return waitpid(pid, &status, 0) == pid && status == 0; // `open` hands over to Finder and returns at once
    }

} // namespace Honey

#endif