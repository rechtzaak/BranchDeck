#include <winsock2.h>
#include "windows.hpp"
#include "core.hpp"
#include <d3d11.h>
#include <windowsx.h>
#include <shellapi.h>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include <array>
#include <algorithm>
#include <cmath>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
using namespace bd;
enum class Task { idle, checkout, install, serve };
struct Slot {
    int selected = 0, port;
    fs::path checkout;
    bool prepared = false;
    Task task = Task::idle;
    std::string label, status = "Choose a branch to prepare.", log;
    Process proc;
    explicit Slot(int p): port(p) {}
};
struct State {
    HWND window{};
    fs::path repo, git, node;
    Process scan;
    std::string scan_log, info = "Choose a local Git project to begin.";
    std::vector<Branch> options;
    std::array<Slot, 2> slots{Slot{5173},Slot{5174}};
    bool locked() const { return slots[0].proc.active() || slots[1].proc.active() ||
        !slots[0].checkout.empty() || !slots[1].checkout.empty(); }
};
ID3D11Device* device{};
ID3D11DeviceContext* context{};
IDXGISwapChain* swap{};
ID3D11RenderTargetView* target{};
bool resize_pending = false;
bool com_ready = false;

void make_target() {
    ID3D11Texture2D* back{};
    if (SUCCEEDED(swap->GetBuffer(0, IID_ID3D11Texture2D, reinterpret_cast<void**>(&back)))) {
        device->CreateRenderTargetView(back,nullptr,&target);
        back->Release();
    }
}
void drop_target() { if (target) { target->Release(); target = nullptr; } }
void cleanup() {
    drop_target();
    if (swap) swap->Release();
    if (context) context->Release();
    if (device) device->Release();
}
bool init_d3d(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferCount = 2;
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.OutputWindow = hwnd;
    desc.SampleDesc.Count = 1;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    D3D_FEATURE_LEVEL chosen{};
    const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    auto result = D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,
      levels,2,D3D11_SDK_VERSION,&desc,&swap,&device,&chosen,&context);
    if (FAILED(result)) result = D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,
      levels,2,D3D11_SDK_VERSION,&desc,&swap,&device,&chosen,&context);
    if (FAILED(result)) return false;
    make_target();
    return target != nullptr;
}
LRESULT CALLBACK wnd_proc(HWND w,UINT m,WPARAM wp,LPARAM lp) {
    switch (m) {
    case WM_NCCALCSIZE: if (wp) return 0; break;
    case WM_GETMINMAXINFO: {
        auto* n = reinterpret_cast<MINMAXINFO*>(lp);
        n->ptMinTrackSize = {760,530};
        return 0;
    }
    case WM_NCHITTEST: {
        RECT r{};
        GetWindowRect(w, &r);
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        const bool l = x < r.left + 7, t = y < r.top + 7, rr = x >= r.right - 7, b = y >= r.bottom - 7;
        if (t && l) return HTTOPLEFT;
        if (t && rr) return HTTOPRIGHT;
        if (b && l) return HTBOTTOMLEFT;
        if (b && rr) return HTBOTTOMRIGHT;
        if (l) return HTLEFT;
        if (rr) return HTRIGHT;
        if (t) return HTTOP;
        if (b) return HTBOTTOM;
        if (y < r.top + 40 && x < r.right - 114) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_SIZE: if (wp != SIZE_MINIMIZED) resize_pending = true; break;
    case WM_SYSCOMMAND: if ((wp & 0xfff0) == SC_KEYMENU) return 0; break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(w,m,wp,lp)) return 1;
    return DefWindowProcW(w,m,wp,lp);
}

bool file(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}
void refresh(State& s) {
    s.git = find_exe(L"git.exe");
    s.node = find_exe(L"node.exe");
    s.options.clear();
    for (auto& slot : s.slots) slot.selected = 0;
    s.scan_log.clear();
    if (s.git.empty()) { s.info = "Git for Windows was not found on PATH."; return; }
    auto message = s.scan.start(s.git, {L"--no-optional-locks", L"for-each-ref", L"--sort=refname",
      L"--format=%(objectname)%09%(refname:strip=2)", L"refs/heads/"}, s.repo);
    s.info = message.empty() ? "Reading local branches..." : message;
}
void tick(State& s) {
    DWORD code{};
    if (s.scan.poll(s.scan_log,code)) {
        if (code != 0) s.info = "Git could not read this folder. See Git output below.";
        else {
            s.options = branches(s.scan_log);
            s.info = s.options.empty() ? "No local branches with commits were found." :
                std::to_string(s.options.size()) + " local branches  /  isolated snapshots";
            if (s.options.size() > 1) s.slots[1].selected = 1;
        }
    }
    for (auto& slot : s.slots) {
        if (!slot.proc.poll(slot.log,code)) continue;
        switch (slot.task) {
        case Task::checkout:
            slot.prepared = code == 0;
            slot.status = slot.prepared ? "Checkout ready. Install dependencies next." :
                "Checkout failed. Review the Git output.";
            break;
        case Task::install:
            slot.status = code == 0 ? "Dependencies installed. Start the server." :
                "npm ci failed. Review the log.";
            break;
        case Task::serve:
            slot.status = "Server exited with code " + std::to_string(code) + ".";
            break;
        default: break;
        }
        slot.task = Task::idle;
    }
}
void launch(Slot& slot, Task task, const fs::path& exe, const std::vector<std::wstring>& args,
            const fs::path& cwd, const char* message) {
    slot.log.clear();
    slot.status = slot.proc.start(exe,args,cwd);
    if (slot.status.empty()) {
        slot.status = message;
        slot.task = task;
    }
}
void prepare(State& s, Slot& slot) {
    if (slot.selected < 0 || static_cast<size_t>(slot.selected) >= s.options.size()) return;
    const auto& choice = s.options[slot.selected];
    auto path = new_checkout_path();
    if (path.empty()) { slot.status = "Cannot create the BranchDeck checkouts folder."; return; }
    slot.checkout = path;
    slot.label = choice.name + "  @  " + utf8(choice.commit.substr(0, 7));
    launch(slot,Task::checkout,s.git,{L"-c",L"core.hooksPath=NUL",L"-c",L"core.fsmonitor=false",
       L"worktree",L"add",L"--detach",L"--",path.wstring(),choice.commit},s.repo,"Creating detached checkout...");
}
void install(State& s, Slot& slot) {
    s.node = find_exe(L"node.exe");
    if (s.node.empty()) { slot.status = "Node.js was not found on PATH."; return; }
    const auto npm = s.node.parent_path() / L"node_modules/npm/bin/npm-cli.js";
    if (!file(npm)) { slot.status = "npm was not found alongside Node.js. Install Node.js for Windows."; return; }
    if (!file(slot.checkout / L"package-lock.json")) { slot.status = "A committed package-lock.json is required."; return; }
    launch(slot,Task::install,s.node,{npm.wstring(),L"ci",L"--ignore-scripts",L"--no-audit",L"--no-fund"},
      slot.checkout,"Installing lockfile dependencies (scripts disabled)...");
}
void serve(State& s, Slot& slot) {
    if (!ports_ok(s.slots[0].port,s.slots[1].port)) { slot.status = "Choose two different ports between 1024 and 65535."; return; }
    if (!free_port(slot.port)) { slot.status = "Port unavailable. Choose a different port."; return; }
    s.node = find_exe(L"node.exe");
    if (s.node.empty()) { slot.status = "Node.js was not found on PATH."; return; }
    const auto vite = slot.checkout / L"node_modules/vite/bin/vite.js";
    if (!file(vite)) { slot.status = "Vite was not found. Install dependencies in this checkout first."; return; }
    launch(slot,Task::serve,s.node,{vite.wstring(),L"--host",L"127.0.0.1",L"--port",
      std::to_wstring(slot.port),L"--strictPort"},slot.checkout,"Vite process running. See log for readiness.");
}
void draw_slot(State& s, Slot& slot, int index, float width, float height) {
    ImGui::PushID(index);
    ImGui::BeginChild("panel", {width, height}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    const auto accent = index == 0 ? ImVec4{.24f,.84f,.72f,1.f} : ImVec4{.69f,.62f,.99f,1.f};
    ImGui::TextColored(accent,index == 0 ? "A  /  BASELINE" : "B  /  COMPARISON");
    ImGui::Spacing();
    const bool running = slot.proc.active();
    ImGui::BeginDisabled(running || !slot.checkout.empty() || s.options.empty());
    const char* selected = s.options.empty() ? "No branches loaded" : s.options[slot.selected].name.c_str();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##branch",selected)) {
        for (size_t i = 0; i < s.options.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(s.options[i].name.c_str(), static_cast<size_t>(slot.selected)==i)) slot.selected = static_cast<int>(i);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::Button("Prepare checkout")) prepare(s,slot);
    ImGui::EndDisabled();
    if (!slot.label.empty()) { ImGui::SameLine(); ImGui::TextUnformatted(slot.label.c_str()); }
    ImGui::BeginDisabled(running);
    ImGui::SetNextItemWidth(130);
    ImGui::InputInt("Port", &slot.port, 0, 0);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!slot.prepared || running);
    if (ImGui::Button("Install deps")) install(s,slot);
    ImGui::SameLine();
    if (ImGui::Button("Start")) serve(s,slot);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!running || slot.task != Task::serve);
    if (ImGui::Button("Stop")) { slot.proc.stop(); slot.task = Task::idle; slot.status = "Stopped."; }
    ImGui::SameLine();
    if (ImGui::Button("Open browser")) {
        const auto url = local_url(slot.port);
        if (!url.empty()) ShellExecuteW(s.window,L"open",url.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
    }
    ImGui::EndDisabled();
    if (!slot.checkout.empty()) {
        if (slot.prepared && ImGui::SmallButton("Open folder")) ShellExecuteW(s.window,L"open",slot.checkout.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        if (slot.prepared) ImGui::SameLine();
        ImGui::BeginDisabled(running);
        if (ImGui::SmallButton("Clear slot (keep files)")) {
            slot.checkout.clear(); slot.prepared = false; slot.label.clear(); slot.log.clear();
            slot.status = "Slot cleared. Existing files were kept.";
        }
        ImGui::EndDisabled();
    }
    ImGui::TextWrapped("%s",slot.status.c_str());
    ImGui::Separator();
    ImGui::TextDisabled("OUTPUT");
    ImGui::BeginChild("log",{0,0},ImGuiChildFlags_None,ImGuiWindowFlags_HorizontalScrollbar);
    const bool bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8;
    if (slot.log.empty()) ImGui::TextDisabled("No output yet.");
    else ImGui::TextUnformatted(slot.log.data(),slot.log.data()+slot.log.size());
    if (bottom) ImGui::SetScrollHereY(1.f);
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::PopID();
}
void draw(State& s) {
    auto& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({0,0});
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("BranchDeck",nullptr,ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::TextColored({.24f,.84f,.72f,1.f},"BRANCHDECK");
    ImGui::SameLine();
    ImGui::TextDisabled(" /  WORKTREE LAUNCHER");
    ImGui::SameLine(ImGui::GetWindowWidth()-103);
    if (ImGui::Button("_",{35,23})) ShowWindow(s.window,SW_MINIMIZE);
    ImGui::SameLine();
    if (ImGui::Button("X",{35,23})) PostMessageW(s.window,WM_CLOSE,0,0);
    ImGui::Separator();
    ImGui::TextUnformatted("Run two branches side by side.");
    ImGui::TextDisabled("Local Git branches  /  npm lockfile  /  Vite");
    ImGui::Spacing();
    ImGui::BeginDisabled(s.scan.active() || s.locked());
    if (ImGui::Button("Choose Git folder")) {
        const auto path = choose_folder(s.window);
        if (!path.empty()) { s.repo = path; refresh(s); }
    }
    if (!s.repo.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Refresh branches")) refresh(s);
    }
    ImGui::EndDisabled();
    if (!s.repo.empty()) ImGui::TextWrapped("%s",utf8(s.repo.wstring()).c_str());
    ImGui::TextWrapped("%s",s.info.c_str());
    if (!s.scan.active() && s.options.empty() && !s.scan_log.empty() && ImGui::CollapsingHeader("Git output"))
        ImGui::TextWrapped("%.1500s",s.scan_log.c_str());
    ImGui::Spacing();
    const auto remaining = ImGui::GetContentRegionAvail();
    const auto width = std::floor((remaining.x-ImGui::GetStyle().ItemSpacing.x)/2.f);
    draw_slot(s,s.slots[0],0,width,remaining.y);
    ImGui::SameLine();
    draw_slot(s,s.slots[1],1,0,remaining.y);
    ImGui::End();
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    com_ready = SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    WSADATA ws{};
    const bool net_ready = WSAStartup(MAKEWORD(2,2),&ws) == 0;
    ImGui_ImplWin32_EnableDpiAwareness();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr,IDC_ARROW);
    wc.lpszClassName = L"BranchDeckWindow";
    const bool registered = RegisterClassExW(&wc) != 0;
    HWND w = registered ? CreateWindowW(wc.lpszClassName,L"BranchDeck",
        WS_POPUP|WS_THICKFRAME|WS_SYSMENU|WS_MINIMIZEBOX,
        (std::max)(5,(GetSystemMetrics(SM_CXSCREEN)-1050)/2), (std::max)(5,(GetSystemMetrics(SM_CYSCREEN)-660)/2),
        1050,660,nullptr,nullptr,instance,nullptr) : nullptr;
    if (!net_ready || !com_ready || !w || !init_d3d(w)) {
        MessageBoxW(w,L"BranchDeck could not initialize Win32, networking, or Direct3D 11.",L"BranchDeck",MB_OK|MB_ICONERROR);
        cleanup();
        if (w) DestroyWindow(w);
        if (registered) UnregisterClassW(wc.lpszClassName,instance);
        if (net_ready) WSACleanup();
        if (com_ready) CoUninitialize();
        return 1;
    }
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImFontConfig font;
    font.SizePixels = 16;
    io.Fonts->AddFontDefault(&font);
    ImGui::StyleColorsDark();
    auto& style = ImGui::GetStyle();
    style.WindowPadding = {16,13};
    style.ChildRounding = 10;
    style.ChildBorderSize = 1;
    style.FrameRounding = 6;
    style.FramePadding = {8,5};
    style.Colors[ImGuiCol_WindowBg] = {.045f,.059f,.091f,1};
    style.Colors[ImGuiCol_ChildBg] = {.077f,.094f,.13f,1};
    style.Colors[ImGuiCol_Border] = {.2f,.25f,.33f,1};
    style.Colors[ImGuiCol_Button] = {.13f,.24f,.28f,1};
    style.Colors[ImGuiCol_ButtonHovered] = {.17f,.36f,.4f,1};
    const bool win_backend = ImGui_ImplWin32_Init(w);
    const bool gfx_backend = win_backend && ImGui_ImplDX11_Init(device,context);
    int result = 0;
    if (gfx_backend) {
        ShowWindow(w,SW_SHOWDEFAULT);
        UpdateWindow(w);
        State state;
        state.window=w;
        bool done=false;
        while (!done) {
            MSG msg;
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                if (msg.message == WM_QUIT) { done=true; break; }
                TranslateMessage(&msg); DispatchMessageW(&msg);
            }
            if (done) break;
            tick(state);
            if (IsIconic(w)) { Sleep(25); continue; }
            if (resize_pending) {
                resize_pending=false;
                context->OMSetRenderTargets(0,nullptr,nullptr);
                drop_target();
                if (FAILED(swap->ResizeBuffers(0,0,0,DXGI_FORMAT_UNKNOWN,0))) { result=1; break; }
                make_target();
            }
            if (!target) { result=1; break; }
            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();
            draw(state);
            ImGui::Render();
            const float color[]{.04f,.05f,.08f,1};
            context->OMSetRenderTargets(1,&target,nullptr);
            context->ClearRenderTargetView(target,color);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            const auto present = swap->Present(1,0);
            if (present == DXGI_STATUS_OCCLUDED) Sleep(25);
            else if (FAILED(present)) { result=1; break; }
        }
        ImGui_ImplDX11_Shutdown();
    } else {
        MessageBoxW(w,L"The interface could not initialize.",L"BranchDeck",MB_OK|MB_ICONERROR);
        result=1;
    }
    if (win_backend) ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    cleanup();
    if (IsWindow(w)) DestroyWindow(w);
    UnregisterClassW(wc.lpszClassName,instance);
    WSACleanup();
    CoUninitialize();
    return result;
}
