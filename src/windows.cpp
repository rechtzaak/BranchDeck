#include <winsock2.h>
#include "windows.hpp"
#include "core.hpp"
#include <shlobj.h>
#include <shobjidl.h>
#include <memory>
#include <algorithm>

namespace bd {
static std::string error(const char* label, DWORD n = GetLastError()) {
    return std::string(label) + " (Windows error " + std::to_string(n) + ").";
}

std::string Process::start(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& cwd) {
    if (active()) return "A process is already running.";
    if (exe.empty()) return "Executable not found in PATH.";
    std::wstring cmd = quote(exe.wstring());
    for (const auto& a : args) { cmd += L' '; cmd += quote(a); }
    if (cmd.size() >= 32767) return "Command line is too long.";
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    HANDLE read{}, write{};
    if (!CreatePipe(&read, &write, &sa, 0)) return error("Cannot create output pipe");
    Handle output{write};
    pipe.reset(read);
    eof = false;
    auto fail = [&](std::string msg) { stop(); return msg; };
    if (!SetHandleInformation(pipe.value, HANDLE_FLAG_INHERIT, 0)) return fail(error("Cannot isolate output pipe"));
    Handle input{CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (!input) return fail(error("Cannot open null input"));
    job.reset(CreateJobObjectW(nullptr, nullptr));
    if (!job) return fail(error("Cannot create process group"));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return fail(error("Cannot configure process group"));

    SIZE_T size{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (!size) return fail(error("Cannot size process attributes"));
    std::vector<unsigned char> storage(size);
    auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &size))
        return fail(error("Cannot initialize process attributes"));
    struct AttrGuard { LPPROC_THREAD_ATTRIBUTE_LIST value; ~AttrGuard() { DeleteProcThreadAttributeList(value); } } guard{attrs};
    HANDLE inherited[]{input.value, output.value};
    if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr))
        return fail(error("Cannot restrict inherited handles"));
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = input.value;
    si.StartupInfo.hStdOutput = output.value;
    si.StartupInfo.hStdError = output.value;
    si.lpAttributeList = attrs;
    PROCESS_INFORMATION pi{};
    const auto dir = cwd.wstring();
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                        nullptr, dir.empty() ? nullptr : dir.c_str(), &si.StartupInfo, &pi))
        return fail(error("Cannot start process"));
    output.reset();
    child.reset(pi.hProcess);
    Handle thread{pi.hThread};
    if (!AssignProcessToJobObject(job.value, child.value)) {
        const auto msg = error("Cannot attach process to its group");
        TerminateProcess(child.value, 1);
        return fail(msg);
    }
    if (ResumeThread(thread.value) == static_cast<DWORD>(-1)) return fail(error("Cannot resume process"));
    return {};
}

bool Process::poll(std::string& log, DWORD& code) {
    if (!active()) return false;
    const bool exited = WaitForSingleObject(child.value, 0) == WAIT_OBJECT_0;
    DWORD available{};
    for (int i = 0; i < 16 && !eof; ++i) {
        if (!PeekNamedPipe(pipe.value, nullptr, 0, nullptr, &available, nullptr)) { eof = true; break; }
        if (!available) break;
        char buf[4096];
        DWORD n{};
        if (!ReadFile(pipe.value, buf, (std::min)(available, DWORD(sizeof(buf))), &n, nullptr) || !n) {
            eof = true;
            break;
        }
        log.append(buf, n);
    }
    constexpr size_t limit = 1024 * 1024;
    if (log.size() > limit) log.erase(0, log.size() - limit);
    if (!exited) return false;
    if (!eof && PeekNamedPipe(pipe.value, nullptr, 0, nullptr, &available, nullptr) && available) return false;
    if (!GetExitCodeProcess(child.value, &code)) code = 1;
    stop();
    return true;
}

void Process::stop() {
    if (job) TerminateJobObject(job.value, 1);
    job.reset();
    child.reset();
    pipe.reset();
}

std::string utf8(std::wstring_view s) {
    if (s.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    if (size) WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring choose_folder(HWND owner) {
    IFileDialog* raw{};
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileDialog, reinterpret_cast<void**>(&raw)))) return {};
    auto release = [](auto* p) { if (p) p->Release(); };
    std::unique_ptr<IFileDialog, decltype(release)> dialog(raw, release);
    DWORD options{};
    if (FAILED(dialog->GetOptions(&options)) ||
        FAILED(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST)) ||
        FAILED(dialog->Show(owner))) return {};
    IShellItem* item{};
    if (FAILED(dialog->GetResult(&item))) return {};
    std::unique_ptr<IShellItem, decltype(release)> selected(item, release);
    PWSTR path{};
    if (FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> guard(path, CoTaskMemFree);
    return path;
}

fs::path find_exe(std::wstring_view name) {
    DWORD count = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (!count) return {};
    std::wstring value(count, 0);
    DWORD length = GetEnvironmentVariableW(L"PATH", value.data(), count);
    if (!length || length >= count) return {};
    value.resize(length);
    size_t pos = 0;
    while (pos < value.size()) {
        auto sep = value.find(L';', pos);
        auto piece = value.substr(pos, sep == value.npos ? value.npos : sep - pos);
        if (piece.size() >= 2 && piece.front() == L'"' && piece.back() == L'"') piece = piece.substr(1, piece.size() - 2);
        fs::path dir(piece);
        if (dir.is_absolute()) {
            auto candidate = dir / name;
            std::error_code ec;
            if (fs::is_regular_file(candidate, ec)) return candidate;
        }
        if (sep == value.npos) break;
        pos = sep + 1;
    }
    return {};
}

fs::path new_checkout_path() {
    PWSTR raw{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw))) return {};
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> folder(raw, CoTaskMemFree);
    GUID id{};
    wchar_t tag[40]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, tag, 40)) return {};
    const fs::path base = fs::path(raw) / L"BranchDeck" / L"checkouts";
    std::error_code ec;
    fs::create_directories(base, ec);
    if (ec) return {};
    return base / tag;
}

bool free_port(int p) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    BOOL on = TRUE;
    if (setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof(on)) == SOCKET_ERROR) {
        closesocket(s);
        return false;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<u_short>(p));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool free = bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    closesocket(s);
    return free;
}
}
