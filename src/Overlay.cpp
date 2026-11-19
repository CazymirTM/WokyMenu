// D3D11 overlay: draws Dear ImGui on top of the game and takes over input
// while the menu is open.
//
// Rendering: SMLoader owns the one IDXGISwapChain::Present hook and calls
// RenderOverlay right before the real Present (see AddPresentCallback). The
// render target view is created and released every frame, so we never hold
// the back buffer when the game resizes it (hooking ResizeBuffers crashed it).
//
// Input: the game reads the mouse via Raw Input + SetCursorPos/ClipCursor
// recentering and polls keys with GetAsyncKeyState/GetKeyState (all imported
// from USER32). While the menu is open we swallow its window input messages
// and neutralise those imports, and ImGui reads the real cursor itself.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <string>

#include "imgui.h"
#include "backends/imgui_impl_dx11.h"
#include "backends/imgui_impl_win32.h"
#include "WokyMenu.h"

#pragma comment(lib, "d3d11.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);


static IDXGISwapChain* g_swapChain = nullptr;
static ID3D11Device* g_device = nullptr;
static ID3D11DeviceContext* g_context = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static HWND g_hwnd = nullptr;
static WNDPROC o_WndProc = nullptr;
static std::string g_iniPath;
static bool g_initFailed = false;

static std::atomic<bool> g_menuOpen{false};
static POINT g_frozenCursor{};
static bool g_toggleWasDown = false;
bool g_capturingKey = false;

void Overlay_SetToggleKey(int vk) {
    g_settings.toggleKey = vk;
    g_toggleWasDown = true;     // the key is held right now; don't treat it as a toggle
}

// Window messages captured on the window thread, replayed into ImGui on the
// render thread (ImGui is not thread-safe and the two may differ).
struct Msg { UINT msg; WPARAM w; LPARAM l; };
static std::mutex g_msgMx;
static std::deque<Msg> g_msgs;

// ---------------------------------------------------------------------------
// USER32 imports of the game, neutralised while the menu is open
// ---------------------------------------------------------------------------
static BOOL (WINAPI* o_SetCursorPos)(int, int) = ::SetCursorPos;
static BOOL (WINAPI* o_ClipCursor)(const RECT*) = ::ClipCursor;
static BOOL (WINAPI* o_GetCursorPos)(LPPOINT) = ::GetCursorPos;
static SHORT (WINAPI* o_GetAsyncKeyState)(int) = ::GetAsyncKeyState;
static SHORT (WINAPI* o_GetKeyState)(int) = ::GetKeyState;

static BOOL WINAPI H_SetCursorPos(int x, int y) { return g_menuOpen ? TRUE : o_SetCursorPos(x, y); }
static BOOL WINAPI H_ClipCursor(const RECT* r) { return o_ClipCursor(g_menuOpen ? nullptr : r); }
static BOOL WINAPI H_GetCursorPos(LPPOINT p) {
    if (g_menuOpen && p) { *p = g_frozenCursor; return TRUE; }   // game sees no mouse movement
    return o_GetCursorPos(p);
}
static SHORT WINAPI H_GetAsyncKeyState(int vk) { return g_menuOpen ? 0 : o_GetAsyncKeyState(vk); }
static SHORT WINAPI H_GetKeyState(int vk) { return g_menuOpen ? 0 : o_GetKeyState(vk); }

static void InstallInputHooks() {
    g_api->PatchImport("USER32.dll", "SetCursorPos", (void*)H_SetCursorPos, (void**)&o_SetCursorPos);
    g_api->PatchImport("USER32.dll", "ClipCursor", (void*)H_ClipCursor, (void**)&o_ClipCursor);
    g_api->PatchImport("USER32.dll", "GetCursorPos", (void*)H_GetCursorPos, (void**)&o_GetCursorPos);
    g_api->PatchImport("USER32.dll", "GetAsyncKeyState", (void*)H_GetAsyncKeyState, (void**)&o_GetAsyncKeyState);
    g_api->PatchImport("USER32.dll", "GetKeyState", (void*)H_GetKeyState, (void**)&o_GetKeyState);
}

bool Overlay_MenuOpen() { return g_menuOpen; }
ID3D11Device* Overlay_Device() { return g_device; }

void Overlay_SetMenuOpen(bool open) {
    if (open == g_menuOpen) return;
    if (open) {
        ::GetCursorPos(&g_frozenCursor);   // our own import: the real function
        ::ClipCursor(nullptr);
    }
    g_menuOpen = open;
    if (ImGui::GetCurrentContext()) ImGui::GetIO().MouseDrawCursor = open;
}

// ---------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------
static LRESULT CALLBACK H_WndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (g_menuOpen) {
        switch (msg) {
        case WM_INPUT:                               // raw mouse/keyboard -> camera, movement
            return DefWindowProcW(hwnd, msg, w, l);
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        case WM_CHAR: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
            std::lock_guard<std::mutex> lk(g_msgMx);
            if (g_msgs.size() < 256) g_msgs.push_back({msg, w, l});
            return 0;
        }
        case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
        case WM_XBUTTONDOWN: case WM_XBUTTONUP:
            return 0;
        case WM_SETCURSOR:
            SetCursor(nullptr);                      // ImGui draws its own cursor
            return TRUE;
        }
    }
    return CallWindowProcW(o_WndProc, hwnd, msg, w, l);
}

// ---------------------------------------------------------------------------
// ImGui setup
// ---------------------------------------------------------------------------
static void CreateRenderTarget() {
    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(g_swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back)) && back) {
        g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
        back->Release();
    }
}
static void ReleaseRenderTarget() { if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; } }

static bool InitImGui(IDXGISwapChain* sc) {
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(sc->GetDesc(&desc)) || !desc.OutputWindow) return false;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g_device))) return false;
    g_device->GetImmediateContext(&g_context);
    g_swapChain = sc;
    g_hwnd = desc.OutputWindow;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    Settings_Load();                                   // also creates SMLoader\WokyMenu\fonts
    g_iniPath = WokyDir() + "\\layout.ini";             // window position/size
    io.IniFilename = g_iniPath.c_str();
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    Theme_LoadFonts();
    Theme_Apply();

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    o_WndProc = (WNDPROC)SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)H_WndProc);
    InstallInputHooks();
    g_api->Log("WokyMenu: overlay ready (hwnd %p, device %p) - menu key %s, icons %s",
               (void*)g_hwnd, (void*)g_device, KeyName(g_settings.toggleKey).c_str(), g_haveIcons ? "on" : "off");
    return true;
}

static void RenderOverlay(IDXGISwapChain* sc) {
    if (!g_swapChain) {
        if (g_initFailed) return;
        if (!InitImGui(sc)) { g_initFailed = true; g_api->Log("WokyMenu: overlay init failed"); return; }
    }
    if (sc != g_swapChain) return;
    CreateRenderTarget();                     // per frame; released below
    if (!g_rtv) return;

    // Menu key toggles; ESC closes. Polled with our own (unhooked) imports.
    // Skipped while the settings page is capturing a new menu key.
    bool focused = GetForegroundWindow() == g_hwnd;
    bool down = focused && (::GetAsyncKeyState(g_settings.toggleKey) & 0x8000);
    if (!g_capturingKey) {
        if (down && !g_toggleWasDown) Overlay_SetMenuOpen(!g_menuOpen);
        if (g_menuOpen && focused && (::GetAsyncKeyState(VK_ESCAPE) & 0x8000)) Overlay_SetMenuOpen(false);
    }
    g_toggleWasDown = down;

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    {
        std::deque<Msg> msgs;
        { std::lock_guard<std::mutex> lk(g_msgMx); msgs.swap(g_msgs); }
        for (auto& m : msgs) ImGui_ImplWin32_WndProcHandler(g_hwnd, m.msg, m.w, m.l);
    }
    if (g_menuOpen) {
        // Feed the mouse directly: the game may use Raw Input without legacy
        // mouse messages, so don't rely on WM_MOUSEMOVE/WM_LBUTTONDOWN.
        POINT p;
        if (::GetCursorPos(&p) && ScreenToClient(g_hwnd, &p)) io.AddMousePosEvent((float)p.x, (float)p.y);
        io.AddMouseButtonEvent(0, focused && (::GetAsyncKeyState(VK_LBUTTON) & 0x8000));
        io.AddMouseButtonEvent(1, focused && (::GetAsyncKeyState(VK_RBUTTON) & 0x8000));
        io.AddMouseButtonEvent(2, focused && (::GetAsyncKeyState(VK_MBUTTON) & 0x8000));
    }

    ImGui::NewFrame();
    Menu_Draw(g_menuOpen);
    ImGui::Render();
    g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    ReleaseRenderTarget();                    // never hold the back buffer between frames
}

// ---------------------------------------------------------------------------
// Drawing: the loader owns the single Present hook for the whole process and
// calls us right before the real Present (two overlays each patching the
// vtable, plus the Steam overlay re-hooking it, recursed into a stack overflow).
// ---------------------------------------------------------------------------
static void OnPresent(void* swapChain, void*) { RenderOverlay((IDXGISwapChain*)swapChain); }

bool Overlay_Install() {
    bool ok = g_api->AddPresentCallback && g_api->AddPresentCallback(OnPresent, nullptr);
    if (!ok) g_api->Log("overlay: this SMLoader has no AddPresentCallback - update winmm.dll");
    return ok;
}
