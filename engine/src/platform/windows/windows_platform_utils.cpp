#ifdef HN_PLATFORM_WINDOWS
#include "hnpch.h"
#include "Honey/utils/platform_utils.h"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

#include "Honey/core/engine.h"

namespace Honey {

    std::string FileDialogs::open_file(const char *filter) {
        OPENFILENAMEA ofn;
        CHAR sz_file[260] = { 0 };

        ZeroMemory(&ofn, sizeof(OPENFILENAME));
        ofn.lStructSize = sizeof(OPENFILENAME);
        ofn.hwndOwner = glfwGetWin32Window(static_cast<GLFWwindow*>(Application::get().get_window().get_native_window()));
        ofn.lpstrFile = sz_file;
        ofn.nMaxFile = sizeof(sz_file);
        ofn.lpstrFilter = filter;
        ofn.nFilterIndex = 1;
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn) == TRUE) {
            return ofn.lpstrFile;
        }
        return std::string();
    }

    std::string FileDialogs::save_file(const char *filter) {
        OPENFILENAMEA ofn;
        CHAR sz_file[260] = { 0 };

        ZeroMemory(&ofn, sizeof(OPENFILENAME));
        ofn.lStructSize = sizeof(OPENFILENAME);
        ofn.hwndOwner = glfwGetWin32Window(static_cast<GLFWwindow*>(Application::get().get_window().get_native_window()));
        ofn.lpstrFile = sz_file;
        ofn.nMaxFile = sizeof(sz_file);
        ofn.lpstrFilter = filter;
        ofn.nFilterIndex = 1;
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameA(&ofn) == TRUE) {
            return ofn.lpstrFile;
        }
        return std::string();
    }

    std::string FileDialogs::open_folder() {
        BROWSEINFOA bi = {};
        bi.hwndOwner = glfwGetWin32Window(static_cast<GLFWwindow*>(Application::get().get_window().get_native_window()));
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        PIDLIST_ABSOLUTE pidl = SHBrowseForFolderA(&bi);
        if (!pidl)
            return std::string();
        CHAR path[MAX_PATH] = { 0 };
        std::string result;
        if (SHGetPathFromIDListA(pidl, path))
            result = path;
        CoTaskMemFree(pidl);
        return result;
    }

    bool Platform::open_folder(const std::filesystem::path& folder) {
        const std::filesystem::path path = std::filesystem::absolute(folder);
        const HINSTANCE result = ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return reinterpret_cast<INT_PTR>(result) > 32; // documented: 32 and below are error codes
    }

    std::filesystem::path Platform::get_executable_path() {
        // MAX_PATH is not a real limit; grow until the path fits (return == size means truncated).
        std::wstring buf(MAX_PATH, L'\0');
        for (;;) {
            const DWORD len = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
            if (len == 0)
                return {};
            if (len < buf.size()) {
                buf.resize(len);
                return std::filesystem::path(buf);
            }
            buf.resize(buf.size() * 2);
        }
    }

}

#endif