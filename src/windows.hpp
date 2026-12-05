#pragma once
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>

namespace bd {
namespace fs = std::filesystem;
struct Handle {
    HANDLE value{};
    Handle() = default;
    explicit Handle(HANDLE h): value(h == INVALID_HANDLE_VALUE ? nullptr : h) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void reset(HANDLE h = nullptr) { if (value) CloseHandle(value); value = h == INVALID_HANDLE_VALUE ? nullptr : h; }
    explicit operator bool() const { return value != nullptr; }
};
struct Process {
    Handle job, child, pipe;
    bool eof{};
    ~Process() { stop(); }
    std::string start(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& cwd);
    bool active() const { return bool(child); }
    bool poll(std::string& log, DWORD& exit_code);
    void stop();
};
std::wstring choose_folder(HWND owner);
fs::path find_exe(std::wstring_view name);
fs::path new_checkout_path();
std::string utf8(std::wstring_view str);
bool free_port(int port);
}
