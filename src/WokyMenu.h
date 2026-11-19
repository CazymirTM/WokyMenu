// WokyMenu - in-game mod menu for Scrap Mechanic, built on SMLoader.
#pragma once
#include <string>
#include <vector>

#include "smloader.h"

struct ImFont;

#define WOKY_NAME    "WokyMenu"
#define WOKY_VERSION "1.3"
#define WOKY_AUTHOR  "CeZeY22"

extern const SMLoaderAPI* g_api;

// --- Overlay.cpp: D3D11 Present hook, input capture -------------------------
bool Overlay_Install();
struct ID3D11Device;
ID3D11Device* Overlay_Device();          // the game's D3D11 device (null before the first frame)
bool Overlay_MenuOpen();
void Overlay_SetMenuOpen(bool open);
void Overlay_SetToggleKey(int vk);       // also swallows the press that set it
extern bool g_capturingKey;              // settings page is waiting for a key

// --- Theme.cpp: settings, fonts, colours ------------------------------------
struct Settings {
    float accent[3] = {0.96f, 0.58f, 0.13f};   // Scrap Mechanic orange
    float scale = 1.0f;
    int toggleKey = 0x2D;                     // VK_INSERT
    bool watermark = true;
    bool toasts = true;
};
extern Settings g_settings;
void Settings_Load();
void Settings_Save();
std::string WokyDir();                        // <game>\SMLoader\WokyMenu

extern ImFont* g_fontUI;      // body text (+ icons when available)
extern ImFont* g_fontBold;    // card headers
extern ImFont* g_fontTitle;   // page titles / logo
extern ImFont* g_fontMono;    // Lua editor
extern bool g_haveIcons;      // WokyMenu\fonts\icons.ttf (Font Awesome 6 Free Solid) loaded
extern std::string g_fontReport;   // which fonts were picked, for the About card
void Theme_LoadFonts();       // before the first frame
void Theme_Apply();           // colours + scale from g_settings; call again after changes
std::string KeyName(int vk);

// Font Awesome 6 Free (Solid) code points. Icon() returns "" when no icon font.
enum Ico : unsigned {
    ICO_USER = 0xf007, ICO_GLOBE = 0xf0ac, ICO_BOX = 0xf466, ICO_ROBOT = 0xf544,
    ICO_CODE = 0xf121, ICO_LIST = 0xf03a, ICO_GEAR = 0xf013, ICO_SHIELD = 0xf3ed,
    ICO_HEART = 0xf004, ICO_BOLT = 0xf0e7, ICO_SUN = 0xf185, ICO_MOON = 0xf186,
    ICO_CLOCK = 0xf017, ICO_SKULL = 0xf54c, ICO_SEARCH = 0xf002, ICO_PLAY = 0xf04b,
    ICO_TRASH = 0xf2ed, ICO_XMARK = 0xf00d, ICO_CHECK = 0xf00c, ICO_KEY = 0xf084,
    ICO_PALETTE = 0xf53f, ICO_EYE = 0xf06e, ICO_BELL = 0xf0f3, ICO_CROSSHAIRS = 0xf05b,
    ICO_UTENSILS = 0xf2e7, ICO_SEEDLING = 0xf4d8, ICO_KEYBOARD = 0xf11c, ICO_STAR = 0xf005,
    ICO_INFO = 0xf05a, ICO_BATTERY = 0xf240, ICO_TERMINAL = 0xf120,
    ICO_MAP_PIN = 0xf3c5, ICO_CHART = 0xf201, ICO_JET = 0xf0fb, ICO_RUN = 0xf70c,
    ICO_USERS = 0xf0c0, ICO_PLUS = 0xf067, ICO_ARROW = 0xf124, ICO_ROCKET = 0xf135,
    ICO_CUBES = 0xf1b3, ICO_WARNING = 0xf071, ICO_ROTATE = 0xf01e, ICO_IMAGE = 0xf03e,
};
std::string Icon(unsigned cp, bool trailingSpace = true);

// --- Game.cpp: bridge into the game's Lua -----------------------------------
struct GameStatus {
    bool inWorld = false, valid = false, host = false, god = false, aggro = true, limited = true;
    bool survival = false;    // WokyMenu only runs in Survival; everything is off in Creative/Challenge
    float x = 0, y = 0, z = 0, timeOfDay = -1;
    std::string gameClass;
};
GameStatus Game_Status();
void Game_Poll();                                        // call every frame; throttled
void Game_Chat(const std::string& args, const std::string& label);   // self:cl_onChatCommand({args})
void Game_RunClient(const std::string& lua, const std::string& label);
enum LuaCtx { LUA_CLIENT, LUA_SERVER, LUA_BETWEEN, LUA_RAW };
void Game_RunLua(const std::string& code, LuaCtx ctx);  // result -> Game_LuaOutput
std::vector<std::string> Game_Items();
std::vector<std::string> Game_Units();
std::vector<std::string> Game_Log();
std::vector<std::string> Game_LuaOutput();
void Game_ClearLuaOutput();
bool Game_IsIdent(const std::string& s);
void Game_Init();

// Lua editor error markers: line of the last Lua tab error (0 = none). `seq`
// changes whenever a run finishes, so the UI knows when to refresh markers.
void Game_LuaError(int* line, std::string* msg, unsigned* seq);

// Teleport (Survival: uses the game's own SurvivalGame:sv_e_recreatePlayerInWorld,
// which loads the target cell first). Host only.
void Game_Teleport(float x, float y, float z, const std::string& label);
void Game_TeleportToCrosshair();
struct Waypoint { std::string name; float x, y, z; };
std::vector<Waypoint> Game_Waypoints();
void Game_AddWaypoint(const std::string& name);       // at the current position
void Game_RemoveWaypoint(int index);
struct PlayerInfo { std::string name; float x, y, z; };
std::vector<PlayerInfo> Game_Players();
void Game_RequestPlayers();                            // throttled refresh

// How a blueprint enters the world.
enum SpawnMode {
    SPAWN_LIFT,     // spawn dynamic and low, then the player picks it up and sets it down with
                    // their Lift (the Lift only selects all-dynamic creations; script
                    // placeLift moves the lift but won't attach script-imported bodies)
    SPAWN_DROP,     // force every body "type":0 and let it fall (simple builds; can upset piston doors)
    SPAWN_ANCHOR,   // as stored: blueprints without a body type import static (fixed in place)
};
// Import a creation from blueprint JSON at the crosshair (Blueprints.cpp reads the file).
void Game_SpawnBlueprintJson(const std::string& json, const std::string& name, float heightOffset, int yawDegrees,
                             SpawnMode mode);
void Game_UndoBlueprintSpawn();                        // destroys the most recent spawn
// Delete the creation under the crosshair: Game_AimCreation() looks (async),
// Game_AimState() -> 1 looking, 2 found (info = size), 3 nothing (info = why);
// Game_DeleteAimed() destroys it after the player confirms.
void Game_AimCreation();
int Game_AimState(std::string* info);
void Game_AimReset();
void Game_DeleteAimed();

// Movement
void Game_SetSpeed(float multiplier);                  // 1 = normal walk/run speed
float Game_Speed();
void Game_SetFly(bool on);
bool Game_Fly();
extern float g_flySpeed;
void Game_FlyTick(bool menuOpen);                      // call every frame

// Stats history (sampled by the 4 Hz poll)
void Game_History(std::vector<float>* speedKmh, std::vector<float>* altitude);

// --- Blueprints.cpp: saved and subscribed creations ---------------------------
// Scans on a worker thread (description.json name + icon.png/jpg):
//   %APPDATA%\Axolot Games\Scrap Mechanic\User\User_*\Blueprints\<uuid>\   (your builds)
//   <steamapps>\workshop\content\387990\<id>\  with type "Blueprint"       (Workshop)
struct BlueprintInfo {
    std::string id, name, dir;
    void* texture = nullptr;      // ImTextureID (ID3D11ShaderResourceView*), null until decoded
    int width = 0, height = 0;    // icon size
    bool iconMissing = false;
    bool workshop = false;        // subscribed on the Steam Workshop
    // Part check against the game's own shape databases (filled during the scan):
    int moddedParts = -1;         // part types the game doesn't define at all (from mods); -1 = not checked yet
    int creativeParts = 0;        // game parts Survival doesn't load (Creative/Challenge-only sets)
};
void Blueprints_Refresh();                       // (re)scan in the background
bool Blueprints_Scanning();
std::vector<BlueprintInfo> Blueprints_List();    // call on the render thread (uploads finished icons)
// Spawn at the crosshair (or 8 m ahead), `heightOffset` metres up, rotated
// `yawDegrees` around Z. Uses sm.creation.importFromString in the game's
// server callback. Host only.
void Blueprints_Spawn(const std::string& id, float heightOffset, int yawDegrees, SpawnMode mode);

// --- Ui.cpp ------------------------------------------------------------------
void Menu_Draw(bool menuOpen);
void Toast(const std::string& text, bool ok = true);
