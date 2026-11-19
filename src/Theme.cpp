// WokyMenu theme: settings persistence, fonts and colours derived from a
// single accent colour.
//
// Fonts ship with WokyMenu (SMLoader-src\assets\fonts, installed by build.ps1
// into <game>\SMLoader\WokyMenu\fonts\). If one is missing we fall back to a
// Windows font so the menu still works:
//   ui.ttf        Inter Medium          (fallback: Segoe UI)
//   ui-bold.ttf   Inter Bold            (fallback: Segoe UI Bold)
//   mono.ttf      JetBrains Mono        (fallback: Consolas)
//   icons.ttf     Font Awesome 6 Free Solid (no fallback: icons are hidden)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <string>

#include "imgui.h"
#include "WokyMenu.h"

Settings g_settings;
ImFont* g_fontUI = nullptr;
ImFont* g_fontBold = nullptr;
ImFont* g_fontTitle = nullptr;
ImFont* g_fontMono = nullptr;
bool g_haveIcons = false;
std::string g_fontReport;

std::string WokyDir() { return std::string(g_api->loaderDir) + "\\WokyMenu"; }
static std::string IniPath() { return WokyDir() + "\\settings.ini"; }

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------
static float ReadFloat(const char* key, float def) {
    char buf[32];
    GetPrivateProfileStringA("WokyMenu", key, "", buf, sizeof buf, IniPath().c_str());
    float v;
    return sscanf(buf, "%f", &v) == 1 ? v : def;
}
static void WriteFloat(const char* key, float v) {
    char buf[32]; snprintf(buf, sizeof buf, "%.3f", v);
    WritePrivateProfileStringA("WokyMenu", key, buf, IniPath().c_str());
}

void Settings_Load() {
    CreateDirectoryA(WokyDir().c_str(), nullptr);
    CreateDirectoryA((WokyDir() + "\\fonts").c_str(), nullptr);
    Settings d;
    g_settings.accent[0] = ReadFloat("AccentR", d.accent[0]);
    g_settings.accent[1] = ReadFloat("AccentG", d.accent[1]);
    g_settings.accent[2] = ReadFloat("AccentB", d.accent[2]);
    g_settings.scale = ReadFloat("Scale", d.scale);
    if (g_settings.scale < 0.75f || g_settings.scale > 1.75f) g_settings.scale = 1.0f;
    g_settings.toggleKey = GetPrivateProfileIntA("WokyMenu", "ToggleKey", d.toggleKey, IniPath().c_str());
    if (g_settings.toggleKey <= 0 || g_settings.toggleKey > 0xFE) g_settings.toggleKey = d.toggleKey;
    g_settings.watermark = GetPrivateProfileIntA("WokyMenu", "Watermark", d.watermark, IniPath().c_str()) != 0;
    g_settings.toasts = GetPrivateProfileIntA("WokyMenu", "Toasts", d.toasts, IniPath().c_str()) != 0;
}

void Settings_Save() {
    WriteFloat("AccentR", g_settings.accent[0]);
    WriteFloat("AccentG", g_settings.accent[1]);
    WriteFloat("AccentB", g_settings.accent[2]);
    WriteFloat("Scale", g_settings.scale);
    WritePrivateProfileStringA("WokyMenu", "ToggleKey", std::to_string(g_settings.toggleKey).c_str(), IniPath().c_str());
    WritePrivateProfileStringA("WokyMenu", "Watermark", g_settings.watermark ? "1" : "0", IniPath().c_str());
    WritePrivateProfileStringA("WokyMenu", "Toasts", g_settings.toasts ? "1" : "0", IniPath().c_str());
}

// ---------------------------------------------------------------------------
// Fonts
// ---------------------------------------------------------------------------
static bool Exists(const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

static std::string Pick(const char* dropIn, const char* windowsFont, const char* role) {
    std::string a = WokyDir() + "\\fonts\\" + dropIn;
    if (Exists(a)) { g_fontReport += std::string(role) + ": " + dropIn + " (custom)\n"; return a; }
    char winDir[MAX_PATH];
    GetWindowsDirectoryA(winDir, MAX_PATH);
    std::string b = std::string(winDir) + "\\Fonts\\" + windowsFont;
    if (Exists(b)) { g_fontReport += std::string(role) + ": " + windowsFont + " (Windows)\n"; return b; }
    g_fontReport += std::string(role) + ": ImGui default\n";
    return "";
}

static ImFont* AddFont(const std::string& path, float size, const std::string& icons) {
    ImGuiIO& io = ImGui::GetIO();
    ImFont* f = path.empty() ? nullptr : io.Fonts->AddFontFromFileTTF(path.c_str(), size);
    if (!f) {
        ImFontConfig cfg; cfg.SizePixels = size;
        f = io.Fonts->AddFontDefault(&cfg);
    }
    if (!icons.empty()) {
        static const ImWchar range[] = {0xe000, 0xf8ff, 0};
        ImFontConfig cfg;
        cfg.MergeMode = true;
        cfg.PixelSnapH = true;
        cfg.GlyphMinAdvanceX = size;      // monospaced icons line up in lists
        cfg.GlyphOffset.y = size * 0.08f;
        if (io.Fonts->AddFontFromFileTTF(icons.c_str(), size * 0.88f, &cfg, range)) g_haveIcons = true;
    }
    return f;
}

void Theme_LoadFonts() {
    g_fontReport.clear();
    std::string ui = Pick("ui.ttf", "segoeui.ttf", "Body");
    std::string bold = Pick("ui-bold.ttf", "segoeuib.ttf", "Headings");
    std::string mono = Pick("mono.ttf", "consola.ttf", "Code");
    std::string icons = WokyDir() + "\\fonts\\icons.ttf";
    if (!Exists(icons)) icons.clear();
    g_fontReport += icons.empty() ? "Icons: none (add fonts\\icons.ttf)\n" : "Icons: icons.ttf\n";

    g_fontUI = AddFont(ui, 17.0f, icons);      // first font = ImGui default font
    g_fontBold = AddFont(bold, 17.0f, icons);
    g_fontTitle = AddFont(bold, 26.0f, icons);
    g_fontMono = AddFont(mono, 16.0f, "");
    g_api->Log("WokyMenu fonts:\n%s", g_fontReport.c_str());
}

std::string Icon(unsigned cp, bool trailingSpace) {
    if (!g_haveIcons) return "";
    char b[4] = {(char)(0xE0 | (cp >> 12)), (char)(0x80 | ((cp >> 6) & 0x3F)), (char)(0x80 | (cp & 0x3F)), 0};
    return trailingSpace ? std::string(b) + "  " : std::string(b);
}

// ---------------------------------------------------------------------------
// Colours
// ---------------------------------------------------------------------------
static ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

void Theme_Apply() {
    ImGuiStyle s;                  // start from defaults so re-applying with a new scale is exact
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 12; s.ChildRounding = 10; s.FrameRounding = 7; s.PopupRounding = 8;
    s.GrabRounding = 7; s.TabRounding = 7; s.ScrollbarRounding = 8;
    s.WindowBorderSize = 1; s.ChildBorderSize = 1; s.FrameBorderSize = 0;
    s.WindowPadding = ImVec2(12, 12);      // popups/tooltips; the main window pushes 0
    s.FramePadding = ImVec2(10, 6);
    s.ItemSpacing = ImVec2(8, 8);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.ScrollbarSize = 10;
    s.GrabMinSize = 12;
    s.SeparatorTextBorderSize = 1;

    const ImVec4 accent(g_settings.accent[0], g_settings.accent[1], g_settings.accent[2], 1.0f);
    const ImVec4 bg(0.067f, 0.067f, 0.078f, 0.97f);
    const ImVec4 panel(0.098f, 0.098f, 0.114f, 1.0f);
    const ImVec4 frame(0.145f, 0.145f, 0.165f, 1.0f);
    const ImVec4 text(0.93f, 0.93f, 0.95f, 1.0f);
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = text;
    c[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.50f, 0.55f, 1.0f);
    c[ImGuiCol_WindowBg] = bg;
    c[ImGuiCol_ChildBg] = panel;
    c[ImGuiCol_PopupBg] = ImVec4(0.09f, 0.09f, 0.105f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(1, 1, 1, 0.06f);
    c[ImGuiCol_FrameBg] = frame;
    c[ImGuiCol_FrameBgHovered] = Mix(frame, accent, 0.15f);
    c[ImGuiCol_FrameBgActive] = Mix(frame, accent, 0.25f);
    c[ImGuiCol_TitleBg] = panel;
    c[ImGuiCol_TitleBgActive] = panel;
    c[ImGuiCol_Button] = frame;
    c[ImGuiCol_ButtonHovered] = Mix(frame, accent, 0.45f);
    c[ImGuiCol_ButtonActive] = accent;
    c[ImGuiCol_Header] = Mix(frame, accent, 0.25f);
    c[ImGuiCol_HeaderHovered] = Mix(frame, accent, 0.40f);
    c[ImGuiCol_HeaderActive] = Mix(frame, accent, 0.60f);
    c[ImGuiCol_CheckMark] = accent;
    c[ImGuiCol_SliderGrab] = accent;
    c[ImGuiCol_SliderGrabActive] = Mix(accent, ImVec4(1, 1, 1, 1), 0.25f);
    c[ImGuiCol_Separator] = ImVec4(1, 1, 1, 0.07f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(1, 1, 1, 0.10f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1, 1, 1, 0.18f);
    c[ImGuiCol_ScrollbarGrabActive] = accent;
    c[ImGuiCol_Tab] = frame;
    c[ImGuiCol_TabHovered] = Mix(frame, accent, 0.45f);
    c[ImGuiCol_TabSelected] = Mix(frame, accent, 0.35f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
    c[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ResizeGripHovered] = ImVec4(accent.x, accent.y, accent.z, 0.5f);
    c[ImGuiCol_ResizeGripActive] = accent;
    c[ImGuiCol_NavHighlight] = accent;

    s.ScaleAllSizes(g_settings.scale);
    ImGui::GetStyle() = s;
    ImGui::GetIO().FontGlobalScale = g_settings.scale;
}

// ---------------------------------------------------------------------------
// Key names for the hotkey setting
// ---------------------------------------------------------------------------
std::string KeyName(int vk) {
    switch (vk) {
    case VK_INSERT: return "INSERT"; case VK_DELETE: return "DELETE"; case VK_HOME: return "HOME";
    case VK_END: return "END"; case VK_PRIOR: return "PAGE UP"; case VK_NEXT: return "PAGE DOWN";
    case VK_RSHIFT: return "RIGHT SHIFT"; case VK_RCONTROL: return "RIGHT CTRL"; case VK_RMENU: return "RIGHT ALT";
    case VK_PAUSE: return "PAUSE"; case VK_SCROLL: return "SCROLL LOCK"; case VK_NUMLOCK: return "NUM LOCK";
    }
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t name[64];
    if (scan && GetKeyNameTextW((LONG)(scan << 16), name, 64) > 0) {
        char out[128];
        WideCharToMultiByte(CP_UTF8, 0, name, -1, out, sizeof out, nullptr, nullptr);
        return out;
    }
    char hex[16]; snprintf(hex, sizeof hex, "key 0x%02X", vk);
    return hex;
}
