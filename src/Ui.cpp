// WokyMenu UI: sidebar layout, cards, toggle switches, toasts and watermark.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "TextEditor.h"
#include "WokyMenu.h"

static float S(float v) { return v * g_settings.scale; }
static ImVec2 S(float x, float y) { return ImVec2(x * g_settings.scale, y * g_settings.scale); }
static ImVec4 Accent(float a = 1.0f) { return ImVec4(g_settings.accent[0], g_settings.accent[1], g_settings.accent[2], a); }
static const ImVec4 kRed(0.93f, 0.33f, 0.31f, 1.0f);
static const ImVec4 kGreen(0.40f, 0.85f, 0.50f, 1.0f);

// ---------------------------------------------------------------------------
// Toasts
// ---------------------------------------------------------------------------
struct ToastItem { std::string text; bool ok; ULONGLONG t0; };
static std::mutex g_toastMx;
static std::deque<ToastItem> g_toasts;

void Toast(const std::string& text, bool ok) {
    if (ok && !g_settings.toasts) return;   // errors always show
    std::lock_guard<std::mutex> lk(g_toastMx);
    g_toasts.push_back({text.size() > 90 ? text.substr(0, 87) + "..." : text, ok, GetTickCount64()});
    while (g_toasts.size() > 6) g_toasts.pop_front();
}

static void DrawToasts() {
    std::vector<ToastItem> items;
    ULONGLONG now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lk(g_toastMx);
        while (!g_toasts.empty() && now - g_toasts.front().t0 > 3500) g_toasts.pop_front();
        items.assign(g_toasts.begin(), g_toasts.end());
    }
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    float y = disp.y - S(24);
    for (int i = (int)items.size() - 1; i >= 0; --i) {
        const ToastItem& t = items[i];
        float age = (now - t.t0) / 1000.0f;
        float a = std::min(1.0f, age / 0.15f) * std::min(1.0f, (3.5f - age) / 0.4f);
        float slide = (1.0f - std::min(1.0f, age / 0.15f)) * S(40);
        std::string icon = Icon(t.ok ? ICO_CHECK : ICO_XMARK);
        ImVec2 ts = ImGui::CalcTextSize((icon + t.text).c_str());
        float w = std::max(S(240), ts.x + S(40)), h = ts.y + S(22);
        ImVec2 p0(disp.x - S(24) - w + slide, y - h), p1(p0.x + w, y);
        dl->AddRectFilled(p0, p1, ImGui::GetColorU32(ImVec4(0.08f, 0.08f, 0.095f, 0.95f * a)), S(10));
        dl->AddRect(p0, p1, ImGui::GetColorU32(ImVec4(1, 1, 1, 0.07f * a)), S(10));
        dl->AddRectFilled(p0, ImVec2(p0.x + S(4), p1.y), ImGui::GetColorU32(t.ok ? Accent(a) : ImVec4(kRed.x, kRed.y, kRed.z, a)), S(10), ImDrawFlags_RoundCornersLeft);
        ImVec2 tp(p0.x + S(18), p0.y + (h - ts.y) * 0.5f);
        if (!icon.empty()) {
            dl->AddText(tp, ImGui::GetColorU32(t.ok ? Accent(a) : ImVec4(kRed.x, kRed.y, kRed.z, a)), icon.c_str());
            tp.x += ImGui::CalcTextSize(icon.c_str()).x;
        }
        dl->AddText(tp, ImGui::GetColorU32(ImVec4(0.93f, 0.93f, 0.95f, a)), t.text.c_str());
        y -= h + S(8);
    }
}

// ---------------------------------------------------------------------------
// Watermark
// ---------------------------------------------------------------------------
static void DrawWatermark(const GameStatus& st) {
    if (!g_settings.watermark) return;
    char right[96];
    int mins = st.timeOfDay >= 0 ? (int)(st.timeOfDay * 24 * 60) % (24 * 60) : -1;
    if (st.inWorld && st.valid && mins >= 0)
        snprintf(right, sizeof right, "   %.0f fps   %02d:%02d   %s", ImGui::GetIO().Framerate, mins / 60, mins % 60, st.host ? "host" : "client");
    else
        snprintf(right, sizeof right, "   %.0f fps", ImGui::GetIO().Framerate);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* bold = g_fontBold;
    float fs = bold->FontSize * ImGui::GetIO().FontGlobalScale;
    ImVec2 a = bold->CalcTextSizeA(fs, FLT_MAX, 0, WOKY_NAME);
    ImVec2 b = ImGui::CalcTextSize(right);
    float w = a.x + b.x + S(28), h = std::max(a.y, b.y) + S(12);
    ImVec2 p0(ImGui::GetIO().DisplaySize.x - w - S(16), S(16)), p1(p0.x + w, p0.y + h);
    dl->AddRectFilled(p0, p1, ImGui::GetColorU32(ImVec4(0.06f, 0.06f, 0.07f, 0.80f)), h * 0.5f);
    dl->AddRectFilled(ImVec2(p0.x + S(10), p0.y + h * 0.5f - S(3)), ImVec2(p0.x + S(16), p0.y + h * 0.5f + S(3)), ImGui::GetColorU32(Accent()), S(3));
    dl->AddText(bold, fs, ImVec2(p0.x + S(22), p0.y + (h - a.y) * 0.5f), ImGui::GetColorU32(Accent()), WOKY_NAME);
    dl->AddText(ImVec2(p0.x + S(22) + a.x, p0.y + (h - b.y) * 0.5f), ImGui::GetColorU32(ImVec4(0.8f, 0.8f, 0.84f, 1)), right);
}

// ---------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------
static float Anim(ImGuiID id, bool on, float speed = 10.0f) {
    float* t = ImGui::GetStateStorage()->GetFloatRef(id, on ? 1.0f : 0.0f);
    float target = on ? 1.0f : 0.0f;
    float step = ImGui::GetIO().DeltaTime * speed;
    *t = *t < target ? std::min(target, *t + step) : std::max(target, *t - step);
    return *t;
}

// A settings-style row: label (+ description) on the left, switch on the right.
static bool ToggleRow(const char* label, const char* desc, bool* v) {
    ImGui::PushID(label);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float h = ImGui::GetFrameHeight() * 0.85f, w = h * 1.8f;
    float avail = ImGui::GetContentRegionAvail().x;
    ImVec2 start = ImGui::GetCursorScreenPos();
    ImGui::BeginGroup();
    ImGui::TextUnformatted(label);
    if (desc) { ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); ImGui::TextWrapped("%s", desc); ImGui::PopStyleColor(); }
    ImGui::EndGroup();
    float rowH = std::max(ImGui::GetItemRectMax().y - start.y, h);
    ImGui::SetCursorScreenPos(start);
    bool clicked = ImGui::InvisibleButton("##toggle", ImVec2(avail, rowH));
    if (clicked) *v = !*v;
    bool hovered = ImGui::IsItemHovered();
    float t = Anim(ImGui::GetItemID(), *v, 9.0f);
    ImVec2 sp(start.x + avail - w, start.y + (rowH - h) * 0.5f);
    ImVec4 off = ImGui::GetStyleColorVec4(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    ImVec4 on = Accent();
    ImVec4 bg(off.x + (on.x - off.x) * t, off.y + (on.y - off.y) * t, off.z + (on.z - off.z) * t, 1);
    dl->AddRectFilled(sp, ImVec2(sp.x + w, sp.y + h), ImGui::GetColorU32(bg), h * 0.5f);
    float r = h * 0.5f - S(3);
    dl->AddCircleFilled(ImVec2(sp.x + h * 0.5f + t * (w - h), sp.y + h * 0.5f), r, ImGui::GetColorU32(ImVec4(1, 1, 1, 1)));
    ImGui::PopID();
    return clicked;
}

static bool PrimaryButton(const std::string& label, ImVec2 size = ImVec2(0, 0)) {
    ImGui::PushStyleColor(ImGuiCol_Button, Accent(0.85f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Accent(1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Accent(0.7f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.06f, 0.06f, 0.07f, 1));
    bool r = ImGui::Button(label.c_str(), size);
    ImGui::PopStyleColor(4);
    return r;
}

static bool DangerButton(const std::string& label, ImVec2 size = ImVec2(0, 0)) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.35f, 0.11f, 0.11f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.55f, 0.16f, 0.15f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kRed);
    bool r = ImGui::Button(label.c_str(), size);
    ImGui::PopStyleColor(3);
    return r;
}

static void BeginCard(const char* id, const std::string& title, unsigned icon) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(16, 14));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    ImGui::PushFont(g_fontBold);
    ImGui::TextColored(Accent(), "%s", Icon(icon).c_str());
    ImGui::SameLine(0, 0);
    ImGui::TextUnformatted(title.c_str());
    ImGui::PopFont();
    ImGui::Spacing();
}
static void EndCard() { ImGui::EndChild(); ImGui::Spacing(); }

// Equal-width buttons laid out in a grid. Returns the index clicked, or -1.
static int ButtonGrid(const std::vector<std::string>& labels, int cols, float height) {
    float sp = ImGui::GetStyle().ItemSpacing.x;
    float bw = (ImGui::GetContentRegionAvail().x - sp * (cols - 1)) / cols;
    int clicked = -1;
    for (int i = 0; i < (int)labels.size(); ++i) {
        if (i % cols) ImGui::SameLine();
        if (ImGui::Button(labels[i].c_str(), ImVec2(bw, height))) clicked = i;
    }
    return clicked;
}

static void HelpTip(const char* text) {
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(S(320));
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

static void EmptyState(unsigned icon, const char* text) {
    ImVec2 avail = ImGui::GetContentRegionAvail();
    std::string ic = Icon(icon, false);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + avail.y * 0.32f);
    if (!ic.empty()) {
        ImGui::PushFont(g_fontTitle);
        ImGui::SetCursorPosX((avail.x - ImGui::CalcTextSize(ic.c_str()).x) * 0.5f + ImGui::GetStyle().WindowPadding.x);
        ImGui::TextColored(Accent(0.8f), "%s", ic.c_str());
        ImGui::PopFont();
    }
    ImGui::SetCursorPosX((avail.x - ImGui::CalcTextSize(text).x) * 0.5f + ImGui::GetStyle().WindowPadding.x);
    ImGui::TextDisabled("%s", text);
}

// ---------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------
// Pages up to PAGE_SPAWN need a world (and host rights).
enum Page { PAGE_PLAYER, PAGE_WORLD, PAGE_TELEPORT, PAGE_ITEMS, PAGE_BLUEPRINTS, PAGE_SPAWN, PAGE_LUA, PAGE_STATS, PAGE_LOG, PAGE_SETTINGS, PAGE_COUNT };
static Page g_page = PAGE_PLAYER;

static void PagePlayer(const GameStatus& st) {
    if (!ImGui::BeginTable("##cols", 2, ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextColumn();
    BeginCard("##prot", "Protection", ICO_SHIELD);
    bool god = st.god;
    if (ToggleRow("God mode", "Mechanic characters take no damage", &god)) Game_Chat("\"/god\"", god ? "God mode on" : "God mode off");
    ImGui::Spacing();
    bool noAggro = !st.aggro;
    if (ToggleRow("Enemies ignore you", "Hostile units won't target you", &noAggro))
        Game_Chat(std::string("\"/noaggro\", ") + (noAggro ? "true" : "false"), noAggro ? "Enemies ignore you" : "Enemies notice you again");
    EndCard();

    BeginCard("##util", "Utilities", ICO_BOLT);
    float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button("Unstuck", ImVec2(half, S(34)))) Game_Chat("\"/unstuck\"", "Unstuck");
    ImGui::SameLine();
    if (ImGui::Button("Toggle tumble", ImVec2(half, S(34)))) Game_Chat("\"/tumble\"", "Tumble toggled");
    if (DangerButton(Icon(ICO_SKULL) + "Kill player", ImVec2(-FLT_MIN, S(34)))) Game_Chat("\"/die\"", "Player killed");
    EndCard();

    ImGui::TableNextColumn();
    BeginCard("##vitals", "Vitals", ICO_HEART);
    static int hp = 100, breath = 100;
    float bw = S(110);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - bw - ImGui::GetStyle().ItemSpacing.x);
    ImGui::SliderInt("##hp", &hp, 1, 100, "Health %d");
    ImGui::SameLine(); if (ImGui::Button("Set health", ImVec2(bw, 0))) Game_Chat("\"/sethp\", " + std::to_string(hp), "Health set to " + std::to_string(hp));
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - bw - ImGui::GetStyle().ItemSpacing.x);
    ImGui::SliderInt("##breath", &breath, 1, 100, "Breath %d");
    ImGui::SameLine(); if (ImGui::Button("Set breath", ImVec2(bw, 0))) Game_Chat("\"/setbreath\", " + std::to_string(breath), "Breath set to " + std::to_string(breath));
    if (PrimaryButton(Icon(ICO_HEART) + "Full heal", ImVec2(-FLT_MIN, S(34)))) {
        Game_Chat("\"/sethp\", 100", "Healed");
        Game_Chat("\"/setbreath\", 100", "Breath restored");
    }
    EndCard();

    BeginCard("##move", "Movement", ICO_RUN);
    static float speed = 1.0f;
    if (Game_Speed() == 1.0f && speed != 1.0f && !ImGui::IsAnyItemActive()) speed = 1.0f;   // reset after leaving a world
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::SliderFloat("##speed", &speed, 0.5f, 5.0f, "Walk speed %.1fx");
    if (ImGui::IsItemDeactivatedAfterEdit()) Game_SetSpeed(speed);
    int sp = ButtonGrid({"1x", "1.5x", "2x", "3x"}, 4, S(30));
    static const float kSpeeds[] = {1.0f, 1.5f, 2.0f, 3.0f};
    if (sp >= 0) { speed = kSpeeds[sp]; Game_SetSpeed(speed); }
    ImGui::Spacing();
    bool fly = Game_Fly();
    if (ToggleRow("Fly", "SPACE up, CTRL down, WASD move, SHIFT faster. Turn on god mode to skip fall damage.", &fly)) Game_SetFly(fly);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::SliderFloat("##flyspeed", &g_flySpeed, 4.0f, 40.0f, "Fly speed %.0f m/s");
    EndCard();

    BeginCard("##where", "Location", ICO_CROSSHAIRS);
    if (st.valid) ImGui::Text("X %.1f    Y %.1f    Z %.1f", st.x, st.y, st.z);
    else ImGui::TextDisabled("waiting for game...");
    EndCard();
    ImGui::EndTable();
}

static void PageTeleport(const GameStatus& st) {
    Game_RequestPlayers();
    if (!ImGui::BeginTable("##cols", 2, ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextColumn();
    BeginCard("##tpquick", "Quick teleport", ICO_ARROW);
    if (PrimaryButton(Icon(ICO_CROSSHAIRS) + "Teleport to crosshair", ImVec2(-FLT_MIN, S(36)))) Game_TeleportToCrosshair();
    ImGui::TextDisabled("Up to 100 m to where you are looking.");
    ImGui::Spacing();
    static float xyz[3] = {0, 0, 0};
    static bool init = false;
    if (!init && st.valid) { xyz[0] = st.x; xyz[1] = st.y; xyz[2] = st.z; init = true; }
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputFloat3("##xyz", xyz, "%.1f");
    float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button("Use my position", ImVec2(half, 0)) && st.valid) { xyz[0] = st.x; xyz[1] = st.y; xyz[2] = st.z; }
    ImGui::SameLine();
    if (ImGui::Button("Go to coordinates", ImVec2(half, 0))) {
        char label[64]; snprintf(label, sizeof label, "Teleported to %.0f, %.0f, %.0f", xyz[0], xyz[1], xyz[2]);
        Game_Teleport(xyz[0], xyz[1], xyz[2], label);
    }
    EndCard();

    BeginCard("##tpplayers", "Players", ICO_USERS);
    auto players = Game_Players();
    if (players.empty()) ImGui::TextDisabled("loading...");
    for (size_t i = 0; i < players.size(); ++i) {
        auto& p = players[i];
        ImGui::PushID((int)i);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(p.name.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%.0f m", sqrtf((p.x - st.x) * (p.x - st.x) + (p.y - st.y) * (p.y - st.y) + (p.z - st.z) * (p.z - st.z)));
        ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - S(70));
        if (ImGui::Button("Go", ImVec2(S(70), 0))) Game_Teleport(p.x + 1.0f, p.y, p.z + 0.5f, "Teleported to " + p.name);
        ImGui::PopID();
    }
    EndCard();

    ImGui::TableNextColumn();
    BeginCard("##tpwp", "Waypoints", ICO_MAP_PIN);
    static char name[64] = "";
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - S(120) - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##wpname", "Name, e.g. Base", name, sizeof name);
    ImGui::SameLine();
    if (PrimaryButton(Icon(ICO_PLUS) + "Save here", ImVec2(S(120), 0)) && st.valid) {
        Game_AddWaypoint(name);
        Toast(std::string("Waypoint saved") + (name[0] ? ": " + std::string(name) : ""));
        name[0] = 0;
    }
    auto wps = Game_Waypoints();
    ImGui::BeginChild("##wplist", ImVec2(0, S(300)), ImGuiChildFlags_Borders);
    if (wps.empty()) ImGui::TextDisabled("No waypoints yet. Stand somewhere and press Save here.");
    for (size_t i = 0; i < wps.size(); ++i) {
        auto& w = wps[i];
        ImGui::PushID((int)i);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(Accent(), "%s", Icon(ICO_MAP_PIN, false).c_str());
        if (g_haveIcons) ImGui::SameLine();
        ImGui::TextUnformatted(w.name.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%.0f, %.0f, %.0f", w.x, w.y, w.z);
        float bw = S(54), del = S(34);
        ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - bw - del - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::Button("Go", ImVec2(bw, 0))) Game_Teleport(w.x, w.y, w.z + 0.2f, "Teleported to " + w.name);
        ImGui::SameLine();
        std::string trash = Icon(ICO_TRASH, false);
        if (ImGui::Button(trash.empty() ? "x" : trash.c_str(), ImVec2(del, 0))) Game_RemoveWaypoint((int)i);
        HelpTip("Delete waypoint");
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::TextDisabled("Saved in SMLoader\\WokyMenu\\waypoints.txt");
    EndCard();
    ImGui::EndTable();
}

// Line graph with min/avg/max, styled with the accent colour.
static void Graph(const char* id, const std::vector<float>& v, const char* unit, float height) {
    float mn = 0, mx = 0, avg = 0;
    if (!v.empty()) {
        mn = *std::min_element(v.begin(), v.end());
        mx = *std::max_element(v.begin(), v.end());
        for (float f : v) avg += f;
        avg /= v.size();
    }
    char overlay[64];
    snprintf(overlay, sizeof overlay, "%.0f %s", v.empty() ? 0.0f : v.back(), unit);
    ImGui::PushStyleColor(ImGuiCol_PlotLines, Accent());
    ImGui::PushStyleColor(ImGuiCol_PlotLinesHovered, ImVec4(1, 1, 1, 1));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.060f, 0.060f, 0.072f, 1));
    ImGui::PlotLines(id, v.empty() ? nullptr : v.data(), (int)v.size(), 0, overlay,
                     std::min(0.0f, mn), mx > 0 ? mx * 1.15f : 1.0f, ImVec2(-FLT_MIN, height));
    ImGui::PopStyleColor(3);
    ImGui::TextDisabled("min %.0f   avg %.0f   max %.0f %s", mn, avg, mx, unit);
}

static std::deque<float> g_fpsHist;
static void SampleFps() {
    static ULONGLONG last = 0;
    ULONGLONG now = GetTickCount64();
    if (now - last < 100) return;
    last = now;
    g_fpsHist.push_back(ImGui::GetIO().Framerate);
    while (g_fpsHist.size() > 300) g_fpsHist.pop_front();
}

static void PageStats(const GameStatus& st) {
    std::vector<float> fps(g_fpsHist.begin(), g_fpsHist.end());
    BeginCard("##perf", "Performance", ICO_CHART);
    Graph("##fps", fps, "fps", S(110));
    ImGui::TextDisabled("Frame time %.2f ms   (last 30 s)", 1000.0f / std::max(1.0f, ImGui::GetIO().Framerate));
    EndCard();
    if (!st.inWorld) { ImGui::TextDisabled("Load into a world for movement stats."); return; }
    std::vector<float> speed, alt;
    Game_History(&speed, &alt);
    if (!ImGui::BeginTable("##cols", 2, ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextColumn();
    BeginCard("##spd", "Speed", ICO_RUN);
    Graph("##speed", speed, "km/h", S(90));
    EndCard();
    ImGui::TableNextColumn();
    BeginCard("##alt", "Altitude", ICO_ROCKET);
    Graph("##alt", alt, "m", S(90));
    EndCard();
    ImGui::EndTable();
}

static void PageWorld(const GameStatus& st) {
    if (!ImGui::BeginTable("##cols", 2, ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextColumn();
    BeginCard("##time", "Time of day", ICO_CLOCK);
    static float tod = 0.5f;
    static bool todInit = false;
    if (!todInit && st.timeOfDay >= 0) { tod = st.timeOfDay; todInit = true; }
    int mins = (int)(tod * 24 * 60) % (24 * 60);
    char label[16]; snprintf(label, sizeof label, "%02d:%02d", mins / 60, mins % 60);
    float bw = S(90);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - bw - ImGui::GetStyle().ItemSpacing.x);
    ImGui::SliderFloat("##tod", &tod, 0.0f, 1.0f, label);
    ImGui::SameLine();
    if (PrimaryButton("Apply", ImVec2(bw, 0))) { char b[48]; snprintf(b, sizeof b, "\"/timeofday\", %.4f", tod); Game_Chat(b, std::string("Time set to ") + label); }
    int preset = ButtonGrid({Icon(ICO_SUN) + "Dawn", Icon(ICO_SUN) + "Noon", Icon(ICO_MOON) + "Dusk", Icon(ICO_MOON) + "Night"}, 4, S(32));
    static const float kPresets[] = {0.25f, 0.5f, 0.8f, 0.0f};
    static const char* kNames[] = {"Dawn", "Noon", "Dusk", "Night"};
    if (preset >= 0) {
        tod = kPresets[preset];
        char b[48]; snprintf(b, sizeof b, "\"/timeofday\", %.2f", tod);
        Game_Chat(b, std::string("Time set to ") + kNames[preset]);
    }
    ImGui::Spacing();
    static bool progress = true;
    if (ToggleRow("Time passes", "Off freezes the day/night cycle", &progress))
        Game_Chat(std::string("\"/timeprogress\", ") + (progress ? "true" : "false"), progress ? "Time resumed" : "Time frozen");
    EndCard();

    ImGui::TableNextColumn();
    BeginCard("##raids", "Raids", ICO_SHIELD);
    static bool raidsOff = false;
    if (ToggleRow("Disable raids", "Farm raids won't be scheduled", &raidsOff))
        Game_Chat(std::string("\"/disableraids\", ") + (raidsOff ? "true" : "false"), raidsOff ? "Raids disabled" : "Raids enabled");
    if (ImGui::Button("Stop incoming raids", ImVec2(-FLT_MIN, S(34)))) Game_Chat("\"/stopraid\"", "Raids stopped");
    EndCard();

    BeginCard("##inv", "Inventory", ICO_BOX);
    bool unlimited = !st.limited;
    if (ToggleRow("Unlimited inventory", "Creative-style: build without materials", &unlimited))
        Game_Chat(unlimited ? "\"/unlimited\"" : "\"/limited\"", unlimited ? "Unlimited inventory" : "Limited inventory");
    EndCard();
    ImGui::EndTable();
}

struct ItemRow { std::string id, name, cat, search; };

static std::string Cap(const std::string& s) {
    std::string r = s;
    bool start = true;
    for (char& ch : r) { if (start && isalpha((unsigned char)ch)) ch = (char)toupper((unsigned char)ch); start = ch == ' '; }
    return r;
}

static ItemRow MakeRow(const std::string& id) {
    std::vector<std::string> t;
    size_t s = 0, e;
    while ((e = id.find('_', s)) != std::string::npos) { t.push_back(id.substr(s, e - s)); s = e + 1; }
    t.push_back(id.substr(s));
    static const std::pair<const char*, const char*> kCats[] = {
        {"consumable", "Consumable"}, {"resource", "Resource"}, {"plantables", "Plantable"},
        {"survivalobject", "Survival"}, {"interactive", "Interactive"}, {"container", "Container"},
        {"decor", "Decor"}, {"powertools", "Power tool"}, {"industrial", "Industrial"}, {"light", "Light"}};
    std::string cat;
    size_t first = 1;
    if (t[0] == "obj" && t.size() > 2) {
        cat = Cap(t[1]);
        for (auto& c : kCats) if (t[1] == c.first) cat = c.second;
        first = 2;
    } else if (t[0] == "tool") cat = "Tool";
    else if (t[0] == "jnt") cat = "Joint";
    else if (t[0] == "blk") cat = "Block";
    else { cat = Cap(t[0]); }
    std::string name;
    for (size_t i = first; i < t.size(); ++i) name += (name.empty() ? "" : " ") + t[i];
    if (name.empty()) name = id;
    ItemRow r{id, Cap(name), cat, ""};
    r.search = id + " " + r.name + " " + r.cat;
    std::transform(r.search.begin(), r.search.end(), r.search.begin(), ::tolower);
    return r;
}

static void PageItems() {
    static int qty = 50;
    if (!ImGui::BeginTable("##cols", 2, ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextColumn();
    BeginCard("##quick", "Quick give", ICO_STAR);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::SliderInt("##qty", &qty, 1, 999, "Quantity %d");
    std::string q = std::to_string(qty);
    int c = ButtonGrid({"Ammo", "Components", "Glowsticks"}, 3, S(34));
    if (c == 0) Game_Chat("\"/ammo\", " + q, q + "x ammo");
    if (c == 1) Game_Chat("\"/components\", " + q, q + "x components");
    if (c == 2) Game_Chat("\"/glowsticks\", " + q, q + "x glowsticks");
    ImGui::SeparatorText("Weapons");
    c = ButtonGrid({"Spudgun", "Gatling", "Shotgun"}, 3, S(34));
    static const char* kGuns[][2] = {{"\"/spudgun\"", "Spudgun"}, {"\"/gatling\"", "Gatling"}, {"\"/shotgun\"", "Shotgun"}};
    if (c >= 0) Game_Chat(kGuns[c][0], kGuns[c][1]);
    ImGui::SeparatorText("Supplies");
    c = ButtonGrid({Icon(ICO_UTENSILS) + "Food", Icon(ICO_SEEDLING) + "Seeds", "Sunshake", "Baguette",
                    Icon(ICO_KEY) + "Keycard", Icon(ICO_BATTERY) + "Power core"}, 2, S(34));
    static const char* kSup[][2] = {{"\"/foodplease\"", "Food"}, {"\"/seedsplease\"", "Seeds"}, {"\"/sunshake\"", "Sunshake"},
                                     {"\"/baguette\"", "Revival baguette"}, {"\"/keycard\"", "Keycard"}, {"\"/powercore\"", "Power core"}};
    if (c >= 0) Game_Chat(kSup[c][0], kSup[c][1]);
    EndCard();

    ImGui::TableNextColumn();
    BeginCard("##spawner", "Item spawner", ICO_SEARCH);
    static std::vector<ItemRow> rows;
    static size_t rowsFor = (size_t)-1;
    std::vector<std::string> items = Game_Items();
    if (items.size() != rowsFor) { rows.clear(); for (auto& i : items) rows.push_back(MakeRow(i)); rowsFor = items.size(); }
    static char filter[64] = "";
    static std::string selected, selectedName;
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##filter", "Search 1000+ items: wood, battery, bearing...", filter, sizeof filter);
    std::string f = filter;
    std::transform(f.begin(), f.end(), f.begin(), ::tolower);
    ImGui::BeginChild("##list", ImVec2(0, S(250)), ImGuiChildFlags_Borders);
    int shown = 0;
    for (auto& r : rows) {
        if (!f.empty() && r.search.find(f) == std::string::npos) continue;
        ImGui::PushID(r.id.c_str());
        if (ImGui::Selectable(r.name.c_str(), r.id == selected)) { selected = r.id; selectedName = r.name; }
        float cw = ImGui::CalcTextSize(r.cat.c_str()).x;
        ImGui::SameLine(ImGui::GetContentRegionMax().x - cw);
        ImGui::TextDisabled("%s", r.cat.c_str());
        ImGui::PopID();
        if (++shown >= 300) { ImGui::TextDisabled("... refine your search"); break; }
    }
    if (rows.empty()) ImGui::TextDisabled("loading item list...");
    else if (shown == 0) ImGui::TextDisabled("no matches");
    ImGui::EndChild();
    ImGui::BeginDisabled(selected.empty());
    if (PrimaryButton(selected.empty() ? std::string("Select an item") : "Give " + q + "x " + selectedName, ImVec2(-FLT_MIN, S(34))) &&
        Game_IsIdent(selected))
        Game_RunClient("self.network:sendToServer( \"sv_giveItem\", { player = sm.localPlayer.getPlayer(), item = ITEMS[\"" +
                       selected + "\"], quantity = " + q + " } )", q + "x " + selectedName);
    ImGui::EndDisabled();
    EndCard();
    ImGui::EndTable();
}

static void WarningBanner(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.32f, 0.07f, 0.07f, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(kRed.x, kRed.y, kRed.z, 0.6f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(14, 10));
    ImGui::BeginChild("##warn", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.78f, 0.76f, 1));
    ImGui::TextWrapped("%s%s", Icon(ICO_WARNING).c_str(), text);
    ImGui::PopStyleColor();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    ImGui::Spacing();
}

static void PageBlueprints() {
    static std::string selected, selectedName;
    static int selectedModded = 0, selectedCreative = 0;
    static bool hideModded = false, haveMods = false;
    static char filter[64] = "";
    static float height = 0.5f;
    static int yaw = 0;
    static bool skipConfirm = false;
    static int mode = SPAWN_LIFT;
    bool requestSpawn = false;

    WarningBanner("Host only. Spawning broken blueprints, or ones that use creative-only or modded parts, "
                  "can break your save file. Back up your world before spawning.");

    // Toolbar
    std::vector<BlueprintInfo> bps = Blueprints_List();
    float refreshW = S(110);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - refreshW - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##bpfilter", "Search your blueprints...", filter, sizeof filter);
    ImGui::SameLine();
    ImGui::BeginDisabled(Blueprints_Scanning());
    if (ImGui::Button((Icon(ICO_ROTATE) + "Refresh").c_str(), ImVec2(refreshW, 0))) Blueprints_Refresh();
    ImGui::EndDisabled();

    // Source tabs: All / My builds / Workshop
    static int source = 0;
    int counts[3] = {(int)bps.size(), 0, 0};
    for (auto& b : bps) ++counts[b.workshop ? 2 : 1];
    const char* kSrc[] = {"All", "My builds", "Workshop"};
    for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine();
        bool on = source == i;
        if (on) { ImGui::PushStyleColor(ImGuiCol_Button, Accent(0.30f)); ImGui::PushStyleColor(ImGuiCol_Border, Accent()); ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f); }
        if (ImGui::Button((std::string(kSrc[i]) + "  " + std::to_string(counts[i])).c_str())) source = i;
        if (on) { ImGui::PopStyleVar(); ImGui::PopStyleColor(2); }
    }
    ImGui::SameLine(0, S(18));
    ImGui::Checkbox("Hide modded", &hideModded);
    HelpTip("Hides blueprints that use parts from mods. Those need the same mods\n"
            "installed in this world, or spawning them can break your save.");

    std::string f = filter;
    std::transform(f.begin(), f.end(), f.begin(), ::tolower);
    std::vector<const BlueprintInfo*> shown;
    for (auto& b : bps) {
        if ((source == 1 && b.workshop) || (source == 2 && !b.workshop)) continue;
        if (hideModded && b.moddedParts > 0) continue;
        std::string n = b.name;
        std::transform(n.begin(), n.end(), n.begin(), ::tolower);
        if (f.empty() || n.find(f) != std::string::npos) shown.push_back(&b);
    }

    // Grid of tiles: icon + name
    // placement row + height/rotate row + spawn button row
    float footerH = ImGui::GetFrameHeight() * 2 + S(36) + ImGui::GetStyle().ItemSpacing.y * 4 + S(6);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(10, 10));
    ImGui::BeginChild("##bpgrid", ImVec2(0, -footerH), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    if (bps.empty()) {
        EmptyState(ICO_CUBES, Blueprints_Scanning() ? "Looking for your blueprints..."
                                                    : "No blueprints found. Save one in Creative or subscribe on the Workshop, then Refresh.");
    } else if (shown.empty()) {
        ImGui::TextDisabled("No blueprints match \"%s\".", filter);
    }
    float sp = ImGui::GetStyle().ItemSpacing.x;
    float avail = ImGui::GetContentRegionAvail().x;
    int cols = std::max(1, (int)((avail + sp) / (S(170) + sp)));
    float tileW = (avail - sp * (cols - 1)) / cols;
    float imgH = tileW * 0.72f;
    float textH = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < (int)shown.size(); ++i) {
        const BlueprintInfo& b = *shown[i];
        if (i % cols) ImGui::SameLine();
        ImGui::PushID(b.id.c_str());
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 size(tileW, imgH + textH + S(22));
        ImGui::InvisibleButton("##tile", size);
        bool hovered = ImGui::IsItemHovered();
        bool sel = b.id == selected;
        auto select = [&]() { selected = b.id; selectedName = b.name; selectedModded = std::max(0, b.moddedParts); selectedCreative = b.creativeParts; };
        if (ImGui::IsItemClicked()) select();
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { select(); requestSpawn = true; }
        if (hovered && ImGui::BeginTooltip()) {
            ImGui::TextUnformatted(b.name.c_str());
            if (b.moddedParts > 0) ImGui::TextColored(kRed, "Uses %d part type(s) from mods", b.moddedParts);
            else if (b.creativeParts > 0) ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1), "Uses %d Creative-only part type(s)", b.creativeParts);
            else if (b.moddedParts == 0) ImGui::TextColored(kGreen, "Vanilla - no mods needed");
            ImGui::EndTooltip();
        }

        ImVec2 q(p.x + size.x, p.y + size.y);
        float t = Anim(ImGui::GetItemID(), hovered || sel, 12.0f);
        dl->AddRectFilled(p, q, ImGui::GetColorU32(ImVec4(0.13f + 0.04f * t, 0.13f + 0.04f * t, 0.15f + 0.04f * t, 1)), S(10));
        if (sel) dl->AddRect(p, q, ImGui::GetColorU32(Accent()), S(10), 0, S(2));
        // Image area, aspect-fit
        ImVec2 ia(p.x + S(8), p.y + S(8)), ib(q.x - S(8), p.y + S(8) + imgH - S(8));
        dl->AddRectFilled(ia, ib, ImGui::GetColorU32(ImVec4(0.07f, 0.07f, 0.085f, 1)), S(7));
        if (b.texture && b.width > 0 && b.height > 0) {
            float aw = ib.x - ia.x, ah = ib.y - ia.y;
            float s = std::min(aw / b.width, ah / b.height);
            float w = b.width * s, h = b.height * s;
            ImVec2 c((ia.x + ib.x) * 0.5f, (ia.y + ib.y) * 0.5f);
            dl->AddImageRounded((ImTextureID)b.texture, ImVec2(c.x - w * 0.5f, c.y - h * 0.5f), ImVec2(c.x + w * 0.5f, c.y + h * 0.5f),
                                ImVec2(0, 0), ImVec2(1, 1), ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), S(6));
        } else {
            const char* ph = b.iconMissing ? "No preview" : "Loading...";
            std::string ic = Icon(ICO_IMAGE, false);
            ImVec2 c((ia.x + ib.x) * 0.5f, (ia.y + ib.y) * 0.5f);
            if (!ic.empty()) { ImVec2 is = ImGui::CalcTextSize(ic.c_str()); dl->AddText(ImVec2(c.x - is.x * 0.5f, c.y - is.y - S(2)), ImGui::GetColorU32(ImGuiCol_TextDisabled), ic.c_str()); }
            ImVec2 ts = ImGui::CalcTextSize(ph);
            dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y + S(2)), ImGui::GetColorU32(ImGuiCol_TextDisabled), ph);
        }
        if (b.moddedParts > 0 || b.creativeParts > 0) {   // badge, top-right of the image
            bool mod = b.moddedParts > 0;
            std::string tag = Icon(ICO_WARNING) + (mod ? "Modded" : "Creative parts");
            ImVec2 ts = ImGui::CalcTextSize(tag.c_str());
            ImVec2 b1(ib.x - S(5), ia.y + S(5) + ts.y + S(4)), b0(b1.x - ts.x - S(12), ia.y + S(5));
            dl->AddRectFilled(b0, b1, ImGui::GetColorU32(mod ? ImVec4(0.55f, 0.10f, 0.10f, 0.92f) : ImVec4(0.50f, 0.32f, 0.05f, 0.92f)), S(6));
            dl->AddText(ImVec2(b0.x + S(6), b0.y + S(2)), ImGui::GetColorU32(ImVec4(1, 0.92f, 0.88f, 1)), tag.c_str());
        }
        if (b.workshop) {   // badge, top-left of the image
            const char* tag = "Workshop";
            ImVec2 ts = ImGui::CalcTextSize(tag);
            ImVec2 b0(ia.x + S(5), ia.y + S(5)), b1(b0.x + ts.x + S(12), b0.y + ts.y + S(4));
            dl->AddRectFilled(b0, b1, ImGui::GetColorU32(ImVec4(0.05f, 0.05f, 0.06f, 0.80f)), S(6));
            dl->AddText(ImVec2(b0.x + S(6), b0.y + S(2)), ImGui::GetColorU32(ImVec4(0.55f, 0.75f, 1.0f, 1)), tag);
        }
        // Name, ellipsised to the tile width
        ImVec2 na(p.x + S(10), ib.y + S(7)), nb(q.x - S(10), ib.y + S(7) + textH);
        ImGui::RenderTextEllipsis(dl, na, nb, nb.x, nb.x, b.name.c_str(), nullptr, nullptr);
        ImGui::PopID();
    }
    ImGui::EndChild();

    // Footer: placement + spawn
    ImGui::Spacing();
    ImGui::TextDisabled("Place");
    ImGui::SameLine();
    ImGui::RadioButton("For your Lift", &mode, SPAWN_LIFT);
    HelpTip("Spawns it close to the ground, then you pick it up with your Lift and set it down,\n"
            "like placing it in Creative. Keep the height low (about 0.5 m).");
    ImGui::SameLine();
    ImGui::RadioButton("Drop", &mode, SPAWN_DROP);
    HelpTip("Spawns it as a physics object in the air and lets it fall.\n"
            "Fine for simple builds; piston doors and moving parts can glitch.");
    ImGui::SameLine();
    ImGui::RadioButton("Anchored", &mode, SPAWN_ANCHOR);
    HelpTip("Fixed in place like a building, even in mid-air.");
    ImGui::SetNextItemWidth(S(150));
    ImGui::SliderFloat("##height", &height, 0.0f, 15.0f, "Height +%.1f m");
    ImGui::SameLine();
    ImGui::TextDisabled("Rotate");
    ImGui::SameLine();
    static const int kYaw[] = {0, 90, 180, 270};
    for (int r : kYaw) {
        bool on = yaw == r;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, Accent(0.35f));
        if (ImGui::Button((std::to_string(r) + "\xC2\xB0").c_str(), ImVec2(S(52), 0))) yaw = r;
        if (on) ImGui::PopStyleColor();
        ImGui::SameLine();
    }
    ImGui::NewLine();
    float undoW = S(140), delW = S(170), spX = ImGui::GetStyle().ItemSpacing.x;
    ImGui::BeginDisabled(selected.empty());
    if (PrimaryButton(selected.empty() ? std::string("Select a blueprint") : Icon(ICO_CUBES) + "Spawn " + selectedName,
                      ImVec2(ImGui::GetContentRegionAvail().x - undoW - delW - spX * 2, S(36))))
        requestSpawn = true;
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button((Icon(ICO_ROTATE) + "Undo last spawn").c_str(), ImVec2(undoW, S(36)))) Game_UndoBlueprintSpawn();
    HelpTip("Deletes the most recent creation spawned from this page (this session),\n"
            "even after you moved it with the Lift.");
    ImGui::SameLine();
    if (DangerButton(Icon(ICO_TRASH) + "Delete aimed", ImVec2(delW, S(36)))) Game_AimCreation();
    HelpTip("Deletes the creation your crosshair is on (look at it, then open the menu).\n"
            "Asks first. Works on any creation - be careful near your base.");

    // Delete-aimed flow: wait for the lookup, then confirm in red.
    std::string aimInfo;
    int aim = Game_AimState(&aimInfo);
    if (aim == 3) { Toast(aimInfo, false); Game_AimReset(); }
    if (aim == 2) { ImGui::OpenPopup("##delconfirm"); Game_AimReset(); }
    static std::string delInfo;
    if (aim == 2) delInfo = aimInfo;

    // Red confirmation prompt
    if (requestSpawn && !selected.empty()) {
        // Modded blueprints always ask, even with "don't ask again".
        if (skipConfirm && selectedModded == 0) Blueprints_Spawn(selected, height, yaw, (SpawnMode)mode);
        else { haveMods = false; ImGui::OpenPopup("##bpconfirm"); }
    }
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(480), 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.11f, 0.05f, 0.05f, 0.98f));
    ImGui::PushStyleColor(ImGuiCol_Border, kRed);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(22, 18));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, S(2));
    if (ImGui::BeginPopupModal("##bpconfirm", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushFont(g_fontTitle);
        ImGui::TextColored(kRed, "%sSpawn blueprint?", Icon(ICO_WARNING).c_str());
        ImGui::PopFont();
        ImGui::Spacing();
        ImGui::TextWrapped("You are about to spawn \"%s\" into this world.", selectedName.c_str());
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.55f, 0.52f, 1));
        ImGui::TextWrapped("Only do this as the host. Spawning broken blueprints, or ones that use creative-only "
                           "or modded parts, can corrupt your save file and may not be reversible. "
                           "Back up your world first.");
        ImGui::PopStyleColor();
        if (selectedModded > 0) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.45f, 0.06f, 0.06f, 0.9f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(12, 10));
            ImGui::BeginChild("##modwarn", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::PushFont(g_fontBold);
            ImGui::TextColored(ImVec4(1, 0.85f, 0.82f, 1), "%sThis blueprint is MODDED", Icon(ICO_WARNING).c_str());
            ImGui::PopFont();
            ImGui::TextWrapped("It uses %d part type(s) that the game itself doesn't have - they come from mods. "
                               "If this world doesn't have exactly those mods, the parts will be missing or broken "
                               "and your save can be damaged.", selectedModded);
            ImGui::Checkbox("I have the mods this blueprint needs", &haveMods);
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
        } else if (selectedCreative > 0) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1), "%sUses %d Creative-only part type(s) that Survival doesn't normally have.",
                               Icon(ICO_WARNING).c_str(), selectedCreative);
        }
        ImGui::Spacing();
        if (selectedModded == 0) ImGui::Checkbox("Don't ask again this session", &skipConfirm);
        ImGui::Spacing();
        float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        ImGui::BeginDisabled(selectedModded > 0 && !haveMods);
        if (DangerButton(Icon(ICO_CUBES) + "Spawn anyway", ImVec2(half, S(36)))) {
            Blueprints_Spawn(selected, height, yaw, (SpawnMode)mode);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(half, S(36)))) { skipConfirm = false; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(440), 0));
    if (ImGui::BeginPopupModal("##delconfirm", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushFont(g_fontTitle);
        ImGui::TextColored(kRed, "%sDelete this creation?", Icon(ICO_TRASH).c_str());
        ImGui::PopFont();
        ImGui::Spacing();
        ImGui::TextWrapped("The creation under your crosshair (%s) will be removed from the world.", delInfo.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.55f, 0.52f, 1));
        ImGui::TextWrapped("This cannot be undone. Make sure it isn't part of your base.");
        ImGui::PopStyleColor();
        ImGui::Spacing();
        float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (DangerButton(Icon(ICO_TRASH) + "Delete", ImVec2(half, S(36)))) { Game_DeleteAimed(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(half, S(36)))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

static void PageSpawn() {
    static std::string unit = "woc";
    static int amount = 1;
    std::vector<std::string> units = Game_Units();
    BeginCard("##units", "Units", ICO_ROBOT);
    ImGui::TextDisabled("Spawns where you are looking (up to 100 m away).");
    ImGui::Spacing();
    float sp = ImGui::GetStyle().ItemSpacing.x;
    int cols = 4;
    float bw = (ImGui::GetContentRegionAvail().x - sp * (cols - 1)) / cols;
    for (int i = 0; i < (int)units.size(); ++i) {
        if (i % cols) ImGui::SameLine();
        bool sel = units[i] == unit;
        if (sel) { ImGui::PushStyleColor(ImGuiCol_Button, Accent(0.30f)); ImGui::PushStyleColor(ImGuiCol_Border, Accent()); ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f); }
        if (ImGui::Button(units[i].c_str(), ImVec2(bw, S(32)))) unit = units[i];
        if (sel) { ImGui::PopStyleVar(); ImGui::PopStyleColor(2); }
    }
    if (units.empty()) ImGui::TextDisabled("loading unit list...");
    ImGui::Spacing();
    ImGui::SetNextItemWidth(S(220));
    ImGui::SliderInt("##amount", &amount, 1, 20, "Amount %d");
    ImGui::SameLine();
    if (PrimaryButton(Icon(ICO_PLAY) + "Spawn " + unit, ImVec2(S(200), 0)) && Game_IsIdent(unit))
        Game_Chat("\"/spawn\", \"" + unit + "\", " + std::to_string(amount), "Spawned " + std::to_string(amount) + "x " + unit);
    EndCard();

    BeginCard("##aggro", "Enemies", ICO_SKULL);
    if (DangerButton("Make every enemy hunt you", ImVec2(-FLT_MIN, S(34)))) Game_Chat("\"/aggroall\"", "All enemies alerted");
    EndCard();
}

// Syntax-highlighted Lua editor (ImGuiColorTextEdit).
static TextEditor& Editor() {
    static TextEditor ed;
    static bool init = false;
    if (!init) {
        init = true;
        TextEditor::LanguageDefinition lang = TextEditor::LanguageDefinition::Lua();
        const std::pair<const char*, const char*> known[] = {
            {"sm", "Scrap Mechanic API"},
            {"self", "The game-mode script instance (client/server callback contexts)"},
            {"unsafe_env", "The sandbox whitelist the game env inherits from (raw context)"},
            {"ITEMS", "Survival: item name -> uuid"},
            {"g_unitSpawnNames", "Survival: unit name -> uuid"},
        };
        for (auto& k : known) {
            TextEditor::Identifier id;
            id.mDeclaration = k.second;
            lang.mIdentifiers.insert({k.first, id});
        }
        ed.SetLanguageDefinition(lang);
        ed.SetShowWhitespaces(false);
        ed.SetTabSize(4);
        ed.SetText("local p = sm.localPlayer.getPlayer()\nreturn p.name, p.character.worldPosition");
    }
    // Re-theme when the accent colour changes.
    static float lastAccent[3] = {-1, -1, -1};
    if (memcmp(lastAccent, g_settings.accent, sizeof lastAccent) != 0) {
        memcpy(lastAccent, g_settings.accent, sizeof lastAccent);
        auto U = [](float r, float g, float b, float a = 1) { return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)); };
        TextEditor::Palette pal = TextEditor::GetDarkPalette();
        using P = TextEditor::PaletteIndex;
        pal[(int)P::Background] = U(0.060f, 0.060f, 0.072f);
        pal[(int)P::Default] = U(0.86f, 0.87f, 0.90f);
        pal[(int)P::Identifier] = U(0.86f, 0.87f, 0.90f);
        pal[(int)P::Keyword] = ImGui::ColorConvertFloat4ToU32(Accent());
        pal[(int)P::KnownIdentifier] = U(0.45f, 0.78f, 0.98f);
        pal[(int)P::Number] = U(0.72f, 0.60f, 0.98f);
        pal[(int)P::String] = U(0.55f, 0.85f, 0.55f);
        pal[(int)P::Comment] = U(0.45f, 0.47f, 0.53f);
        pal[(int)P::MultiLineComment] = U(0.45f, 0.47f, 0.53f);
        pal[(int)P::Punctuation] = U(0.70f, 0.71f, 0.76f);
        pal[(int)P::LineNumber] = U(0.38f, 0.39f, 0.45f);
        pal[(int)P::Cursor] = U(1, 1, 1);
        pal[(int)P::Selection] = ImGui::ColorConvertFloat4ToU32(Accent(0.30f));
        pal[(int)P::CurrentLineFill] = U(1, 1, 1, 0.04f);
        pal[(int)P::CurrentLineFillInactive] = U(1, 1, 1, 0.02f);
        pal[(int)P::CurrentLineEdge] = U(1, 1, 1, 0.05f);
        pal[(int)P::ErrorMarker] = U(0.93f, 0.33f, 0.31f, 0.35f);
        ed.SetPalette(pal);
    }
    return ed;
}

static void PageLua(const GameStatus& st) {
    static int ctx = 0;
    static const char* kCtx[] = {"Client callback", "Server callback (host)", "Between callbacks", "Raw globals"};
    static const char* kSnippetNames[] = {"Examples...", "My position", "Who is online", "What am I looking at",
                                          "Chat message", "Time of day"};
    static const char* kSnippets[] = {
        "",
        "return sm.localPlayer.getPlayer().character.worldPosition",
        "local names = {}\nfor _, p in ipairs( sm.player.getAllPlayers() ) do names[#names + 1] = p.name end\nreturn table.concat( names, \", \" )",
        "local hit, result = sm.localPlayer.getRaycast( 100 )\nreturn hit and result.pointWorld or \"nothing in range\"",
        "sm.gui.chatMessage( \"#f5951fWokyMenu#ffffff says hi\" )",
        "return self.cl.time.timeOfDay",
    };

    TextEditor& ed = Editor();
    // Error markers from the last run
    static unsigned seenSeq = 0;
    int errLine; std::string errMsg; unsigned seq;
    Game_LuaError(&errLine, &errMsg, &seq);
    if (seq != seenSeq) {
        seenSeq = seq;
        TextEditor::ErrorMarkers markers;
        if (errLine > 0) markers[errLine] = errMsg;
        ed.SetErrorMarkers(markers);
    }

    BeginCard("##editor", "Script", ICO_CODE);
    ImGui::PushFont(g_fontMono);
    ed.Render("##code", ImVec2(0, S(210)), true);
    ImGui::PopFont();
    bool canRun = st.inWorld;
    ImGui::SetNextItemWidth(S(210));
    ImGui::Combo("##ctx", &ctx, kCtx, 4);
    HelpTip("Client callback: runs inside <Game>.client_onUpdate (self = game script instance).\n"
            "Server callback: inside <Game>.server_onFixedUpdate (host only).\n"
            "Between callbacks: game env, but most sm.* calls are rejected there.\n"
            "Raw globals: unsafe_env, ffi, debug, os.");
    ImGui::SameLine();
    int snip = 0;
    ImGui::SetNextItemWidth(S(180));
    if (ImGui::Combo("##snip", &snip, kSnippetNames, IM_ARRAYSIZE(kSnippetNames)) && snip > 0) {
        ed.SetText(kSnippets[snip]);
        ctx = 0;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!canRun);
    bool run = PrimaryButton(Icon(ICO_PLAY) + "Run", ImVec2(S(90), 0));
    bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    run |= focused && ((ImGui::IsKeyDown(ImGuiMod_Ctrl) && ImGui::IsKeyPressed(ImGuiKey_Enter)) || ImGui::IsKeyPressed(ImGuiKey_F5));
    if (run && canRun) Game_RunLua(ed.GetText(), (LuaCtx)ctx);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(Icon(ICO_TRASH, false).empty() ? "Clear" : Icon(ICO_TRASH, false).c_str())) Game_ClearLuaOutput();
    HelpTip("Clear output");
    ImGui::SameLine();
    ImGui::TextDisabled("Ctrl+Enter / F5");
    EndCard();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(12, 10));
    ImGui::BeginChild("##out", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    ImGui::PushFont(g_fontMono);
    auto out = Game_LuaOutput();
    if (out.empty()) ImGui::TextDisabled("Output appears here.");
    for (auto& l : out) {
        bool err = !l.empty() && l[0] == '!';
        ImGui::PushStyleColor(ImGuiCol_Text, err ? kRed : ImVec4(0.85f, 0.88f, 0.85f, 1));
        ImGui::TextWrapped("%s", l.c_str());
        ImGui::PopStyleColor();
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
    ImGui::PopFont();
    ImGui::EndChild();
}

static void PageLog() {
    auto log = Game_Log();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(14, 12));
    ImGui::BeginChild("##log", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    if (log.empty()) ImGui::TextDisabled("Actions you take appear here.");
    for (auto it = log.rbegin(); it != log.rend(); ++it) {
        bool err = it->rfind("[error]", 0) == 0;
        ImGui::TextColored(err ? kRed : kGreen, "%s", err ? (Icon(ICO_XMARK, false) + (g_haveIcons ? "" : "x")).c_str()
                                                         : (Icon(ICO_CHECK, false) + (g_haveIcons ? "" : "+")).c_str());
        ImGui::SameLine();
        ImGui::TextWrapped("%s", it->substr(err ? 8 : 5).c_str());
    }
    ImGui::EndChild();
}

static void PageSettings() {
    static bool prevDown[256] = {};
    if (!ImGui::BeginTable("##cols", 2, ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextColumn();
    BeginCard("##look", "Appearance", ICO_PALETTE);
    ImGui::TextUnformatted("Accent colour");
    struct Preset { const char* name; float c[3]; };
    static const Preset kPresets[] = {
        {"Woky orange", {0.96f, 0.58f, 0.13f}}, {"Violet", {0.60f, 0.42f, 0.98f}}, {"Cyan", {0.20f, 0.78f, 0.92f}},
        {"Rose", {0.95f, 0.35f, 0.55f}}, {"Lime", {0.55f, 0.85f, 0.25f}}, {"Ice", {0.75f, 0.82f, 0.95f}}};
    for (int i = 0; i < IM_ARRAYSIZE(kPresets); ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        ImVec4 col(kPresets[i].c[0], kPresets[i].c[1], kPresets[i].c[2], 1);
        if (ImGui::ColorButton(kPresets[i].name, col, ImGuiColorEditFlags_NoBorder, S(30, 30))) {
            memcpy(g_settings.accent, kPresets[i].c, sizeof g_settings.accent);
            Theme_Apply(); Settings_Save();
        }
        ImGui::PopID();
    }
    ImGui::SameLine();
    if (ImGui::ColorEdit3("##custom", g_settings.accent, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) Theme_Apply();
    if (ImGui::IsItemDeactivatedAfterEdit()) Settings_Save();
    HelpTip("Custom colour");
    ImGui::Spacing();
    static float scale = g_settings.scale;
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::SliderFloat("##scale", &scale, 0.8f, 1.5f, "Menu size %.2fx");
    if (ImGui::IsItemDeactivatedAfterEdit()) { g_settings.scale = scale; Theme_Apply(); Settings_Save(); }
    EndCard();

    BeginCard("##overlay", "Overlay", ICO_EYE);
    if (ToggleRow("Watermark", "Small WokyMenu badge in the corner", &g_settings.watermark)) Settings_Save();
    ImGui::Spacing();
    if (ToggleRow("Notifications", "Pop-ups when actions succeed (errors always show)", &g_settings.toasts)) Settings_Save();
    EndCard();

    ImGui::TableNextColumn();
    BeginCard("##key", "Menu hotkey", ICO_KEYBOARD);
    std::string keyLabel = g_capturingKey ? std::string("Press a key...  (ESC cancels)") : KeyName(g_settings.toggleKey);
    if (ImGui::Button(keyLabel.c_str(), ImVec2(-FLT_MIN, S(36))) && !g_capturingKey) {
        g_capturingKey = true;
        for (int vk = 0; vk < 256; ++vk) prevDown[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
    if (g_capturingKey) {
        for (int vk = 0x08; vk <= 0xFE; ++vk) {
            if (vk <= 0x06 || (vk >= 0x10 && vk <= 0x12)) continue;   // mouse buttons; generic shift/ctrl/alt
            bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
            if (down && !prevDown[vk]) {
                if (vk != VK_ESCAPE) { g_settings.toggleKey = vk; Overlay_SetToggleKey(vk); Settings_Save(); Toast("Menu key set to " + KeyName(vk)); }
                g_capturingKey = false;
                break;
            }
            prevDown[vk] = down;
        }
    }
    ImGui::TextDisabled("ESC always closes the menu.");
    EndCard();

    BeginCard("##about", "About", ICO_INFO);
    ImGui::PushFont(g_fontBold);
    ImGui::Text("%s %s", WOKY_NAME, WOKY_VERSION);
    ImGui::PopFont();
    ImGui::TextDisabled("Running on SMLoader (api v%u)", g_api->version);
    ImGui::Spacing();
    ImGui::TextUnformatted("Made by");
    ImGui::SameLine();
    ImGui::PushFont(g_fontBold);
    ImGui::TextColored(Accent(), "%s%s", Icon(ICO_HEART).c_str(), WOKY_AUTHOR);
    ImGui::PopFont();
    EndCard();
    ImGui::EndTable();
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------
static bool NavItem(const char* label, unsigned icon, bool selected) {
    ImVec2 size(ImGui::GetContentRegionAvail().x, S(38));
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(label, size);
    bool hovered = ImGui::IsItemHovered();
    float t = Anim(ImGui::GetItemID(), selected || hovered, 12.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (t > 0.01f)
        dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y),
                          ImGui::GetColorU32(selected ? Accent(0.16f * t + 0.04f) : ImVec4(1, 1, 1, 0.05f * t)), S(8));
    if (selected) dl->AddRectFilled(ImVec2(p.x, p.y + S(9)), ImVec2(p.x + S(3), p.y + size.y - S(9)), ImGui::GetColorU32(Accent()), S(2));
    float th = ImGui::GetTextLineHeight();
    float x = p.x + S(14);
    std::string ic = Icon(icon, false);
    ImU32 col = ImGui::GetColorU32(selected ? ImVec4(1, 1, 1, 1) : ImVec4(0.70f, 0.70f, 0.75f, 1));
    if (!ic.empty()) {
        dl->AddText(ImVec2(x, p.y + (size.y - th) * 0.5f), selected ? ImGui::GetColorU32(Accent()) : col, ic.c_str());
        x += S(28);
    }
    dl->AddText(ImVec2(x, p.y + (size.y - th) * 0.5f), col, label);
    return pressed;
}

static void Sidebar(const GameStatus& st) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.050f, 0.050f, 0.060f, 1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(12, 18));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0);
    ImGui::BeginChild("##side", ImVec2(S(200), 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar(2);

    // Logo
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(4));
    ImGui::PushFont(g_fontTitle);
    ImGui::TextColored(Accent(), "Woky");
    ImGui::SameLine(0, 0);
    ImGui::TextUnformatted("Menu");
    ImGui::PopFont();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(4));
    ImGui::TextDisabled("Scrap Mechanic  v" WOKY_VERSION);
    ImGui::Dummy(S(0, 10));

    struct Nav { Page page; const char* label; unsigned icon; };
    static const Nav kNav[] = {
        {PAGE_PLAYER, "Player", ICO_USER}, {PAGE_WORLD, "World", ICO_GLOBE}, {PAGE_TELEPORT, "Teleport", ICO_MAP_PIN},
        {PAGE_ITEMS, "Items", ICO_BOX}, {PAGE_BLUEPRINTS, "Blueprints", ICO_CUBES}, {PAGE_SPAWN, "Spawn", ICO_ROBOT}, {PAGE_LUA, "Lua", ICO_TERMINAL},
        {PAGE_STATS, "Stats", ICO_CHART}, {PAGE_LOG, "Log", ICO_LIST}};
    for (auto& n : kNav) if (NavItem(n.label, n.icon, g_page == n.page)) g_page = n.page;
    ImGui::Dummy(S(0, 4));
    ImGui::Separator();
    ImGui::Dummy(S(0, 4));
    if (NavItem("Settings", ICO_GEAR, g_page == PAGE_SETTINGS)) g_page = PAGE_SETTINGS;

    // Status pill at the bottom
    float bottom = ImGui::GetWindowHeight() - S(64);
    if (ImGui::GetCursorPosY() < bottom) ImGui::SetCursorPosY(bottom);
    bool off = st.inWorld && !st.survival;
    ImVec4 dot = !st.inWorld || off ? ImVec4(0.5f, 0.5f, 0.55f, 1) : !st.valid ? ImVec4(0.9f, 0.8f, 0.3f, 1) : st.host ? kGreen : ImVec4(0.95f, 0.6f, 0.3f, 1);
    const char* state = !st.inWorld ? "Main menu" : off ? "Off (Survival only)" : !st.valid ? "Connecting..." : st.host ? "Hosting" : "Client";
    ImVec2 p = ImGui::GetCursorScreenPos();
    float th = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + S(10), p.y + th * 0.5f), S(4), ImGui::GetColorU32(dot));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(22));
    ImGui::TextUnformatted(state);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(22));
    if (st.survival && st.valid && st.timeOfDay >= 0) {
        int mins = (int)(st.timeOfDay * 24 * 60) % (24 * 60);
        ImGui::TextDisabled("%s  %02d:%02d", st.gameClass.c_str(), mins / 60, mins % 60);
    } else {
        ImGui::TextDisabled("%s to close", KeyName(g_settings.toggleKey).c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

static void Content(const GameStatus& st) {
    static const char* kTitles[PAGE_COUNT] = {"Player", "World", "Teleport", "Items", "Blueprints", "Spawn", "Lua", "Stats", "Log", "Settings"};
    static const char* kSubs[PAGE_COUNT] = {
        "Protection, vitals, speed and flight", "Time, day cycle, raids and inventory rules",
        "Waypoints, players, crosshair and coordinates",
        "Give yourself anything in the game", "Bring your Creative builds into Survival",
        "Bring robots to life where you aim",
        "Run Lua inside the live game", "Live performance and movement graphs",
        "Everything WokyMenu has done this session", "Make WokyMenu yours"};

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(22, 18));
    ImGui::BeginChild("##content", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();

    // Close button, top right
    ImVec2 back = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - S(52), S(14)));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    std::string x = Icon(ICO_XMARK, false);
    if (ImGui::Button(x.empty() ? "X##close" : (x + "##close").c_str(), S(34, 34))) Overlay_SetMenuOpen(false);
    ImGui::PopStyleColor();
    HelpTip("Close (ESC)");
    ImGui::SetCursorPos(back);

    ImGui::PushFont(g_fontTitle);
    ImGui::TextUnformatted(kTitles[g_page]);
    ImGui::PopFont();
    ImGui::TextDisabled("%s", kSubs[g_page]);
    ImGui::Dummy(S(0, 6));

    bool needsWorld = g_page <= PAGE_SPAWN;
    // Survival only: in Creative/Challenge every feature page is switched off.
    bool offHere = st.inWorld && !st.survival && g_page != PAGE_SETTINGS && g_page != PAGE_LOG;
    if (offHere) {
        EmptyState(ICO_SHIELD, "WokyMenu works in Survival only - it's switched off in this world.");
    } else if (needsWorld && !st.inWorld) {
        EmptyState(ICO_GLOBE, "Load into a world to use this page");
    } else {
        bool locked = needsWorld && st.valid && !st.host;
        if (locked) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.30f, 0.17f, 0.06f, 0.6f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, S(14, 10));
            ImGui::BeginChild("##locked", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::TextWrapped("%sGameplay cheats are only enabled in worlds you host.", Icon(ICO_SHIELD).c_str());
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::Spacing();
        }
        ImGui::BeginDisabled(locked || (needsWorld && !st.valid));
        switch (g_page) {
        case PAGE_PLAYER: PagePlayer(st); break;
        case PAGE_WORLD: PageWorld(st); break;
        case PAGE_TELEPORT: PageTeleport(st); break;
        case PAGE_STATS: PageStats(st); break;
        case PAGE_ITEMS: PageItems(); break;
        case PAGE_BLUEPRINTS: PageBlueprints(); break;
        case PAGE_SPAWN: PageSpawn(); break;
        case PAGE_LUA: PageLua(st); break;
        case PAGE_LOG: PageLog(); break;
        case PAGE_SETTINGS: PageSettings(); break;
        default: break;
        }
        ImGui::EndDisabled();
    }
    ImGui::EndChild();
}

void Menu_Draw(bool open) {
    static bool greeted = false;
    if (!greeted) { greeted = true; Toast(std::string(WOKY_NAME) + " loaded  -  press " + KeyName(g_settings.toggleKey)); }

    Game_Poll();
    Game_FlyTick(open);
    SampleFps();
    GameStatus st = Game_Status();
    DrawWatermark(st);
    DrawToasts();

    // Fade in/out
    static float alpha = 0.0f;
    float target = open ? 1.0f : 0.0f;
    alpha += (target - alpha) * std::min(1.0f, ImGui::GetIO().DeltaTime * 16.0f);
    if (!open && alpha < 0.02f) { alpha = 0.0f; return; }

    ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(S(860, 580), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(S(720, 460), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoScrollWithMouse | (open ? 0 : ImGuiWindowFlags_NoInputs);
    bool visible = ImGui::Begin(WOKY_NAME "##main", nullptr, flags);
    ImGui::PopStyleVar();
    if (visible) {
        Sidebar(st);
        ImGui::SameLine(0, 0);
        float x = ImGui::GetCursorScreenPos().x;      // divider between sidebar and content
        ImVec2 wp = ImGui::GetWindowPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(x, wp.y), ImVec2(x, wp.y + ImGui::GetWindowHeight()),
                                            ImGui::GetColorU32(ImVec4(1, 1, 1, 0.06f)));
        Content(st);
    }
    ImGui::End();
    ImGui::PopStyleVar();
}
