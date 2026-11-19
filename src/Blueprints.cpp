// WokyMenu blueprint library: finds the player's saved creations, decodes their
// icons (PNG/JPG via the Windows Imaging Component) on a worker thread and
// uploads them as D3D11 textures on the render thread.
//
// Layout (verified on disk):
//   %APPDATA%\Axolot Games\Scrap Mechanic\User\User_<steamid>\Blueprints\<uuid>\
//       blueprint.json     the creation
//       description.json   { "name": ..., "type": "Blueprint", ... }
//       icon.png           thumbnail (icon.jpg also accepted)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <wincodec.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "WokyMenu.h"

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

struct Entry {
    BlueprintInfo info;
    std::wstring wdir;
    std::wstring iconPath;
    std::vector<unsigned char> pixels;   // RGBA, waiting for upload
    bool decoded = false;
};

static std::mutex g_mx;
static std::vector<std::shared_ptr<Entry>> g_entries;
static std::vector<ID3D11ShaderResourceView*> g_graveyard;   // released a frame later
static std::atomic<bool> g_scanning{false};
static std::atomic<unsigned> g_generation{0};

static std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static bool ReadFile(const std::wstring& path, std::string& out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    out.clear();
    char buf[16384]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    fclose(f);
    return true;
}

static bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// ---------------------------------------------------------------------------
// Vanilla part check
// The game's parts live in *.shapeset files under Data, Survival and
// ChallengeData. Survival only loads the sets listed in
// Survival/Objects/Database/shapesets.json. So a blueprint part is:
//   modded   - its uuid is in no game shapeset at all
//   creative - it's a game part, but not in a set Survival loads
// (Verified against all 27 local/Workshop blueprints: the Fant mod builds come
// out modded, every "[VANILLA]"/"[No Mods]" build comes out clean.)
// ---------------------------------------------------------------------------
#include <unordered_set>

static std::unordered_set<std::string> g_gameParts, g_survivalParts;
static bool g_partsLoaded = false;

static void Lower(std::string& s) { for (auto& c : s) c = (char)tolower((unsigned char)c); }

// Every 36-char value of `"key" : "..."` in the text.
static void CollectIds(const std::string& text, const char* key, std::unordered_set<std::string>& out) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = 0;
    while ((p = text.find(k, p)) != std::string::npos) {
        p += k.size();
        size_t c = text.find(':', p);
        if (c == std::string::npos) break;
        size_t q = text.find('"', c);
        if (q == std::string::npos || q - c > 8) continue;
        if (q + 37 <= text.size() && text[q + 37] == '"') {
            std::string id = text.substr(q + 1, 36);
            Lower(id);
            out.insert(id);
        }
    }
}

static void CollectShapesetDir(const std::wstring& dir, std::unordered_set<std::string>& out) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.') continue;
        std::wstring p = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { CollectShapesetDir(p, out); continue; }
        size_t n = wcslen(fd.cFileName);
        if (n > 9 && _wcsicmp(fd.cFileName + n - 9, L".shapeset") == 0) {
            std::string text;
            if (ReadFile(p, text)) CollectIds(text, "uuid", out);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void LoadVanillaParts() {
    if (g_partsLoaded) return;
    g_partsLoaded = true;
    std::string ld = g_api->loaderDir;   // <game>\SMLoader
    int wn = MultiByteToWideChar(CP_UTF8, 0, ld.c_str(), -1, nullptr, 0);
    std::wstring game(wn ? wn - 1 : 0, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, ld.c_str(), -1, game.data(), wn);
    game = game.substr(0, game.find_last_of(L"\\/"));
    for (const wchar_t* root : {L"Data", L"Survival", L"ChallengeData"})
        CollectShapesetDir(game + L"\\" + root + L"\\Objects\\Database\\ShapeSets", g_gameParts);

    // Survival's own list: "$SURVIVAL_DATA/Objects/Database/ShapeSets/x.shapeset", ...
    std::string list;
    ReadFile(game + L"\\Survival\\Objects\\Database\\shapesets.json", list);
    size_t p = 0;
    while ((p = list.find('"', p)) != std::string::npos) {
        size_t e = list.find('"', p + 1);
        if (e == std::string::npos) break;
        std::string path = list.substr(p + 1, e - p - 1);
        p = e + 1;
        if (path.size() < 10 || path.compare(path.size() - 9, 9, ".shapeset") != 0) continue;
        static const std::pair<const char*, const wchar_t*> kRoots[] = {
            {"$GAME_DATA", L"Data"}, {"$SURVIVAL_DATA", L"Survival"}, {"$CHALLENGE_DATA", L"ChallengeData"}};
        for (auto& r : kRoots) {
            size_t L = strlen(r.first);
            if (path.compare(0, L, r.first) == 0) {
                std::wstring rest;
                for (char ch : path.substr(L)) rest += ch == '/' ? L'\\' : (wchar_t)(unsigned char)ch;
                std::string text;
                if (ReadFile(game + L"\\" + r.second + rest, text)) CollectIds(text, "uuid", g_survivalParts);
            }
        }
    }
    g_api->Log("WokyMenu: part check ready - %zu game parts, %zu in Survival", g_gameParts.size(), g_survivalParts.size());
}

static void CheckParts(const std::wstring& blueprintJson, int& modded, int& creative) {
    std::string text;
    modded = creative = 0;
    if (!ReadFile(blueprintJson, text)) return;
    std::unordered_set<std::string> ids;
    CollectIds(text, "shapeId", ids);
    for (auto& id : ids) {
        if (!g_gameParts.count(id)) ++modded;
        else if (!g_survivalParts.empty() && !g_survivalParts.count(id)) ++creative;
    }
}

// Minimal JSON string lookup: the value of "key" : "...", with escapes decoded.
static std::string JsonString(const std::string& json, const char* key) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = json.find(k);
    if (p == std::string::npos) return {};
    p = json.find(':', p + k.size());
    if (p == std::string::npos) return {};
    p = json.find('"', p);
    if (p == std::string::npos) return {};
    std::string out;
    for (size_t i = p + 1; i < json.size(); ++i) {
        char c = json[i];
        if (c == '"') break;
        if (c != '\\' || i + 1 >= json.size()) { out += c; continue; }
        char e = json[++i];
        switch (e) {
        case 'n': out += ' '; break;
        case 't': out += ' '; break;
        case 'u':
            if (i + 4 < json.size()) {
                unsigned cp = (unsigned)strtoul(json.substr(i + 1, 4).c_str(), nullptr, 16);
                i += 4;
                wchar_t w[2] = {(wchar_t)cp, 0};
                out += Utf8(w);
            }
            break;
        default: out += e;
        }
    }
    return out;
}

// RGBA8 pixels from a PNG/JPG, scaled down to at most 256 px on the long side.
static bool DecodeIcon(IWICImagingFactory* wic, const std::wstring& path, std::vector<unsigned char>& px, int& w, int& h) {
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    if (SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &frame))) {
        UINT fw = 0, fh = 0;
        frame->GetSize(&fw, &fh);
        IWICBitmapSource* src = frame;
        if (fw > 256 || fh > 256) {
            float s = 256.0f / (float)std::max(fw, fh);
            UINT sw = std::max(1u, (UINT)(fw * s)), sh = std::max(1u, (UINT)(fh * s));
            if (SUCCEEDED(wic->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(frame, sw, sh, WICBitmapInterpolationModeFant)))
                src = scaler;
        }
        if (SUCCEEDED(wic->CreateFormatConverter(&conv)) &&
            SUCCEEDED(conv->Initialize(src, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
            UINT cw = 0, ch = 0;
            conv->GetSize(&cw, &ch);
            px.resize((size_t)cw * ch * 4);
            if (cw && ch && SUCCEEDED(conv->CopyPixels(nullptr, cw * 4, (UINT)px.size(), px.data()))) {
                w = (int)cw; h = (int)ch; ok = true;
            }
        }
    }
    if (conv) conv->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    return ok;
}

static void ScanFolder(const std::wstring& blueprintsDir, std::vector<std::shared_ptr<Entry>>& out, bool workshop) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((blueprintsDir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
        std::wstring dir = blueprintsDir + L"\\" + fd.cFileName;
        if (!Exists(dir + L"\\blueprint.json")) continue;
        std::string desc;
        ReadFile(dir + L"\\description.json", desc);
        std::string type = JsonString(desc, "type");
        if (type != "Blueprint" && !(type.empty() && !workshop)) continue;   // Workshop also has mods/tiles
        auto e = std::make_shared<Entry>();
        e->info.workshop = workshop;
        e->wdir = dir;
        e->info.id = (workshop ? "ws_" : "") + Utf8(fd.cFileName);
        e->info.dir = Utf8(dir);
        e->info.name = JsonString(desc, "name");
        if (e->info.name.empty()) e->info.name = e->info.id;
        for (const wchar_t* icon : {L"\\icon.png", L"\\icon.jpg", L"\\icon.jpeg"})
            if (Exists(dir + icon)) { e->iconPath = dir + icon; break; }
        e->info.iconMissing = e->iconPath.empty();
        out.push_back(e);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static DWORD WINAPI ScanThread(LPVOID param) {
    unsigned gen = (unsigned)(uintptr_t)param;
    std::vector<std::shared_ptr<Entry>> found;
    wchar_t appdata[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    if (n && n < MAX_PATH) {
        std::wstring users = std::wstring(appdata) + L"\\Axolot Games\\Scrap Mechanic\\User";
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((users + L"\\User_*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    ScanFolder(users + L"\\" + fd.cFileName + L"\\Blueprints", found, false);
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    // Workshop: <steamapps>\common\Scrap Mechanic\SMLoader -> <steamapps>\workshop\content\387990
    {
        std::string ld = g_api->loaderDir;
        int wn = MultiByteToWideChar(CP_UTF8, 0, ld.c_str(), -1, nullptr, 0);
        std::wstring w(wn ? wn - 1 : 0, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, ld.c_str(), -1, w.data(), wn);
        for (int up = 0; up < 3 && !w.empty(); ++up) w = w.substr(0, w.find_last_of(L"\\/"));   // -> steamapps
        if (!w.empty()) ScanFolder(w + L"\\workshop\\content\\387990", found, true);
    }
    std::sort(found.begin(), found.end(), [](const std::shared_ptr<Entry>& a, const std::shared_ptr<Entry>& b) {
        return _stricmp(a->info.name.c_str(), b->info.name.c_str()) < 0;
    });
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (gen != g_generation) { g_scanning = false; return 0; }
        for (auto& e : g_entries) if (e->info.texture) g_graveyard.push_back((ID3D11ShaderResourceView*)e->info.texture);
        g_entries = found;
    }
    g_api->Log("WokyMenu: found %zu blueprint(s)", found.size());

    // Part check (modded / creative-only), then icons - one at a time so the
    // grid fills in progressively.
    LoadVanillaParts();
    int moddedCount = 0;
    for (auto& e : found) {
        if (gen != g_generation) break;
        int modded = 0, creative = 0;
        if (!g_gameParts.empty()) CheckParts(e->wdir + L"\\blueprint.json", modded, creative);
        std::lock_guard<std::mutex> lk(g_mx);
        e->info.moddedParts = g_gameParts.empty() ? -1 : modded;   // -1: couldn't check
        e->info.creativeParts = creative;
        if (modded > 0) ++moddedCount;
    }
    g_api->Log("WokyMenu: %d of %zu blueprint(s) use modded parts", moddedCount, found.size());
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* wic = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
        for (auto& e : found) {
            if (gen != g_generation) break;
            if (e->iconPath.empty()) continue;
            std::vector<unsigned char> px; int w = 0, h = 0;
            bool ok = DecodeIcon(wic, e->iconPath, px, w, h);
            std::lock_guard<std::mutex> lk(g_mx);
            if (ok) { e->pixels = std::move(px); e->info.width = w; e->info.height = h; }
            else e->info.iconMissing = true;
            e->decoded = true;
        }
        wic->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    g_scanning = false;
    return 0;
}

void Blueprints_Refresh() {
    if (g_scanning) return;
    g_scanning = true;
    unsigned gen = ++g_generation;
    if (HANDLE t = CreateThread(nullptr, 0, ScanThread, (LPVOID)(uintptr_t)gen, 0, nullptr)) CloseHandle(t);
    else g_scanning = false;
}

bool Blueprints_Scanning() { return g_scanning; }

std::vector<BlueprintInfo> Blueprints_List() {
    static bool first = true;
    if (first) { first = false; Blueprints_Refresh(); }

    ID3D11Device* dev = Overlay_Device();
    std::vector<BlueprintInfo> out;
    std::vector<ID3D11ShaderResourceView*> dead;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        dead.swap(g_graveyard);
        int uploads = 0;
        for (auto& e : g_entries) {
            // Upload decoded icons (a few per frame keeps frame times smooth).
            if (dev && !e->pixels.empty() && !e->info.texture && uploads < 4) {
                D3D11_TEXTURE2D_DESC td{};
                td.Width = e->info.width; td.Height = e->info.height;
                td.MipLevels = 1; td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_IMMUTABLE;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                D3D11_SUBRESOURCE_DATA init{e->pixels.data(), (UINT)e->info.width * 4, 0};
                ID3D11Texture2D* tex = nullptr;
                ID3D11ShaderResourceView* srv = nullptr;
                if (SUCCEEDED(dev->CreateTexture2D(&td, &init, &tex)) && SUCCEEDED(dev->CreateShaderResourceView(tex, nullptr, &srv)))
                    e->info.texture = srv;
                else
                    e->info.iconMissing = true;
                if (tex) tex->Release();
                e->pixels.clear();
                e->pixels.shrink_to_fit();
                ++uploads;
            }
            out.push_back(e->info);
        }
    }
    // Textures from a previous scan: the frame that last drew them has been presented.
    for (auto* s : dead) s->Release();
    return out;
}

void Blueprints_Spawn(const std::string& id, float heightOffset, int yawDegrees, SpawnMode mode) {
    std::string dir, name;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        for (auto& e : g_entries) if (e->info.id == id) { dir = e->info.dir; name = e->info.name; break; }
    }
    if (dir.empty()) { Toast("Blueprint not found - try Refresh", false); return; }
    int n = MultiByteToWideChar(CP_UTF8, 0, dir.c_str(), -1, nullptr, 0);
    std::wstring wdir(n ? n - 1 : 0, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, dir.c_str(), -1, wdir.data(), n);
    std::string json;
    if (!ReadFile(wdir + L"\\blueprint.json", json) || json.empty()) { Toast("Could not read blueprint.json for " + name, false); return; }
    Game_SpawnBlueprintJson(json, name, heightOffset, yawDegrees, mode);
}
