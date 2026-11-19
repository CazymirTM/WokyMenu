// WokyMenu game bridge: tracks the gameplay Lua state, polls status and runs
// actions inside <Game>.client_onUpdate via SMLoader's QueueLuaIn - mostly by
// calling the game's own chat-command dispatcher, self:cl_onChatCommand({...}).

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>

#include "WokyMenu.h"

static std::mutex g_mx;
static lua_State* g_L = nullptr;           // the state that compiled the game-mode script
static std::string g_gameClass;            // "SurvivalGame", "CreativeGame", ...
static GameStatus g_status;
static std::vector<std::string> g_units, g_items;
static bool g_listsLoaded = false;
static std::atomic<bool> g_pollPending{false}, g_listsPending{false};
static ULONGLONG g_lastPoll = 0;
static std::deque<std::string> g_log, g_luaOut;

static void Push(std::deque<std::string>& q, std::string s) {
    std::lock_guard<std::mutex> lk(g_mx);
    q.push_back(std::move(s));
    while (q.size() > 300) q.pop_front();
}

bool Game_IsIdent(const std::string& s) {
    if (s.empty() || s.size() > 96) return false;
    for (char ch : s) if (!(isalnum((unsigned char)ch) || ch == '_')) return false;
    return true;
}

GameStatus Game_Status() {
    std::lock_guard<std::mutex> lk(g_mx);
    GameStatus s = g_status;
    s.inWorld = g_L != nullptr;
    s.gameClass = g_gameClass;
    s.survival = s.inWorld && g_gameClass == "SurvivalGame";
    return s;
}

// The gameplay state - only in Survival. WokyMenu is Survival-only, so in a
// Creative/Challenge world every action, poll and fly tick is refused here.
static bool CurrentState(lua_State** L, std::string* cls) {
    std::lock_guard<std::mutex> lk(g_mx);
    *L = g_L; *cls = g_gameClass;
    return g_L != nullptr && g_gameClass == "SurvivalGame";
}

// ---------------------------------------------------------------------------
// Running Lua
// ---------------------------------------------------------------------------
static bool RunIn(const char* callbackSuffix, const std::string& lua,
                  void (*done)(int, const char*, void*), void* user) {
    lua_State* L; std::string cls;
    if (!CurrentState(&L, &cls)) return false;
    std::string src = "local self = ...\n" + lua;
    g_api->QueueLuaIn(L, (cls + callbackSuffix).c_str(), src.c_str(), "=WokyMenu", done, user);
    return true;
}

struct ActionCtx { std::string label; };
static void OnActionDone(int ok, const char* text, void* user) {
    auto* a = (ActionCtx*)user;
    std::string err = (!ok && text) ? text : "";
    size_t nl = err.find('\n');                       // first line only for the toast
    Push(g_log, (ok ? "[ok] " : "[error] ") + a->label + (err.empty() ? "" : ": " + err));
    Toast(ok ? a->label : a->label + ": " + err.substr(0, nl), ok != 0);
    delete a;
}

void Game_RunClient(const std::string& lua, const std::string& label) {
    auto* a = new ActionCtx{label};
    if (!RunIn(".client_onUpdate", lua, OnActionDone, a)) { delete a; Toast("Load into a world first", false); }
}

void Game_Chat(const std::string& args, const std::string& label) {
    Game_RunClient("self:cl_onChatCommand({ " + args + " })", label);
}

static int g_luaErrLine = 0;
static std::string g_luaErrMsg;
static unsigned g_luaErrSeq = 0;

void Game_LuaError(int* line, std::string* msg, unsigned* seq) {
    std::lock_guard<std::mutex> lk(g_mx);
    *line = g_luaErrLine; *msg = g_luaErrMsg; *seq = g_luaErrSeq;
}

static void OnLuaDone(int ok, const char* text, void*) {
    Push(g_luaOut, std::string(ok ? "> " : "! ") + (text && *text ? text : (ok ? "(no result)" : "error")));
    // "WokyMenu.lua:3: attempt to ..." -> marker on line 3
    int line = 0;
    std::string msg;
    if (!ok && text) {
        const char* p = strstr(text, "WokyMenu.lua:");
        if (p && sscanf(p + 13, "%d", &line) == 1) {
            const char* m = strchr(p + 13, ':');
            const char* end = strchr(text, '\n');
            msg = m ? std::string(m + 1, end && end > m ? end : m + strlen(m)) : text;
        }
    }
    std::lock_guard<std::mutex> lk(g_mx);
    g_luaErrLine = line; g_luaErrMsg = msg; ++g_luaErrSeq;
}

void Game_RunLua(const std::string& code, LuaCtx ctx) {
    lua_State* L; std::string cls;
    if (!CurrentState(&L, &cls)) { Push(g_luaOut, "! not in a world"); return; }
    if (ctx == LUA_CLIENT || ctx == LUA_SERVER) {
        // Same line as the user's code, so error line numbers match the editor.
        std::string src = "local self = ...; " + code;
        g_api->QueueLuaIn(L, (cls + (ctx == LUA_CLIENT ? ".client_onUpdate" : ".server_onFixedUpdate")).c_str(),
                          src.c_str(), "=WokyMenu.lua", OnLuaDone, nullptr);
    } else {
        g_api->QueueLua(L, code.c_str(), "=WokyMenu.lua", ctx == LUA_BETWEEN ? "game" : nullptr, OnLuaDone, nullptr);
    }
}

std::vector<std::string> Game_Items() { std::lock_guard<std::mutex> lk(g_mx); return g_items; }
std::vector<std::string> Game_Units() { std::lock_guard<std::mutex> lk(g_mx); return g_units; }
std::vector<std::string> Game_Log() { std::lock_guard<std::mutex> lk(g_mx); return {g_log.begin(), g_log.end()}; }
std::vector<std::string> Game_LuaOutput() { std::lock_guard<std::mutex> lk(g_mx); return {g_luaOut.begin(), g_luaOut.end()}; }
void Game_ClearLuaOutput() { std::lock_guard<std::mutex> lk(g_mx); g_luaOut.clear(); }

// ---------------------------------------------------------------------------
// Polling
// ---------------------------------------------------------------------------
static const char* kPollLua = R"lua(
local function try( f, ... ) local ok, r = pcall( f, ... ) if ok then return r end end
local p = sm.localPlayer.getPlayer()
local c = p and p.character
local pos = c and c.worldPosition
local tod = self.cl and self.cl.time and self.cl.time.timeOfDay or -1
return string.format( "%d|%.2f|%.2f|%.2f|%.4f|%d|%d|%d",
	sm.isHost and 1 or 0,
	pos and pos.x or 0, pos and pos.y or 0, pos and pos.z or 0, tod,
	g_godMode and 1 or 0,
	try( sm.game.getEnableAggro ) == false and 0 or 1,
	try( sm.game.getLimitedInventory ) == false and 0 or 1 )
)lua";

static std::deque<float> g_histSpeed, g_histAlt;
static ULONGLONG g_lastPollAt = 0;

void Game_History(std::vector<float>* speedKmh, std::vector<float>* altitude) {
    std::lock_guard<std::mutex> lk(g_mx);
    speedKmh->assign(g_histSpeed.begin(), g_histSpeed.end());
    altitude->assign(g_histAlt.begin(), g_histAlt.end());
}

static void OnPoll(int ok, const char* text, void*) {
    g_pollPending = false;
    if (!ok || !text) return;
    GameStatus s; int host, god, aggro, limited;
    if (sscanf(text, "%d|%f|%f|%f|%f|%d|%d|%d", &host, &s.x, &s.y, &s.z, &s.timeOfDay, &god, &aggro, &limited) == 8) {
        s.valid = true; s.host = host != 0; s.god = god != 0; s.aggro = aggro != 0; s.limited = limited != 0;
        ULONGLONG now = GetTickCount64();
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_status.valid && g_lastPollAt && now > g_lastPollAt) {
            float dx = s.x - g_status.x, dy = s.y - g_status.y, dz = s.z - g_status.z;
            float mps = sqrtf(dx * dx + dy * dy + dz * dz) / ((now - g_lastPollAt) / 1000.0f);
            g_histSpeed.push_back(mps > 500 ? 0 : mps * 3.6f);   // ignore teleports
            g_histAlt.push_back(s.z);
            while (g_histSpeed.size() > 240) g_histSpeed.pop_front();
            while (g_histAlt.size() > 240) g_histAlt.pop_front();
        }
        g_lastPollAt = now;
        g_status = s;
    }
}

static const char* kListsLua = R"lua(
local u, it = {}, {}
for k in pairs( g_unitSpawnNames or {} ) do u[#u + 1] = k end
for k in pairs( ITEMS or {} ) do it[#it + 1] = k end
table.sort( u ) table.sort( it )
return table.concat( u, "," ) .. "\n" .. table.concat( it, "," )
)lua";

static std::vector<std::string> SplitCsv(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t end = s.find(',', start);
        if (end == std::string::npos) end = s.size();
        if (end > start) out.push_back(s.substr(start, end - start));
        start = end + 1;
    }
    return out;
}

static void OnLists(int ok, const char* text, void*) {
    g_listsPending = false;
    if (!ok || !text) return;
    std::string t = text;
    size_t nl = t.find('\n');
    std::lock_guard<std::mutex> lk(g_mx);
    g_units = SplitCsv(t.substr(0, nl));
    g_items = nl == std::string::npos ? std::vector<std::string>{} : SplitCsv(t.substr(nl + 1));
    g_listsLoaded = true;
}

void Game_Poll() {
    ULONGLONG now = GetTickCount64();
    if (!g_pollPending && now - g_lastPoll > 250) {
        g_lastPoll = now;
        g_pollPending = RunIn(".client_onUpdate", kPollLua, OnPoll, nullptr);
    }
    bool loaded;
    { std::lock_guard<std::mutex> lk(g_mx); loaded = g_listsLoaded; }
    if (!loaded && !g_listsPending) g_listsPending = RunIn(".client_onUpdate", kListsLua, OnLists, nullptr);
}

// ---------------------------------------------------------------------------
// Teleport, waypoints, players
// ---------------------------------------------------------------------------
static bool RunServer(const std::string& lua, const std::string& label) {
    auto* a = new ActionCtx{label};
    if (RunIn(".server_onFixedUpdate", lua, OnActionDone, a)) return true;
    delete a;
    Toast("Load into a world first", false);
    return false;
}

void Game_Teleport(float x, float y, float z, const std::string& label) {
    char lua[512];
    snprintf(lua, sizeof lua,
             "if not self.sv_e_recreatePlayerInWorld then error( 'teleport is only available in Survival' ) end\n"
             "local p = sm.player.getHostPlayer()\n"
             "local c = p and p.character\n"
             "if not c then error( 'no character to teleport' ) end\n"
             "self:sv_e_recreatePlayerInWorld( { world = c:getWorld(), pos = sm.vec3.new( %.3f, %.3f, %.3f ), dir = c.direction, player = p } )",
             x, y, z);
    RunServer(lua, label);
}

static void OnCrosshair(int ok, const char* text, void*) {
    float x, y, z;
    if (ok && text && sscanf(text, "%f|%f|%f", &x, &y, &z) == 3) Game_Teleport(x, y, z + 0.5f, "Teleported to crosshair");
    else Toast(ok ? "Nothing in range (100 m)" : std::string("Teleport failed: ") + (text ? text : ""), false);
}

void Game_TeleportToCrosshair() {
    if (!RunIn(".client_onUpdate",
               "local hit, r = sm.localPlayer.getRaycast( 100 )\n"
               "if not hit then return 'none' end\n"
               "local p = r.pointWorld\n"
               "return string.format( '%.3f|%.3f|%.3f', p.x, p.y, p.z )",
               OnCrosshair, nullptr))
        Toast("Load into a world first", false);
}

static std::vector<Waypoint> g_waypoints;
static bool g_waypointsLoaded = false;
static std::string WaypointFile() { return WokyDir() + "\\waypoints.txt"; }

static void LoadWaypoints() {
    if (g_waypointsLoaded) return;
    g_waypointsLoaded = true;
    FILE* f = fopen(WaypointFile().c_str(), "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        Waypoint w{};
        char name[128] = {};
        if (sscanf(line, "%127[^|]|%f|%f|%f", name, &w.x, &w.y, &w.z) == 4) { w.name = name; g_waypoints.push_back(w); }
    }
    fclose(f);
}
static void SaveWaypoints() {
    FILE* f = fopen(WaypointFile().c_str(), "w");
    if (!f) return;
    for (auto& w : g_waypoints) fprintf(f, "%s|%.3f|%.3f|%.3f\n", w.name.c_str(), w.x, w.y, w.z);
    fclose(f);
}

std::vector<Waypoint> Game_Waypoints() { std::lock_guard<std::mutex> lk(g_mx); LoadWaypoints(); return g_waypoints; }

void Game_AddWaypoint(const std::string& rawName) {
    std::lock_guard<std::mutex> lk(g_mx);
    LoadWaypoints();
    if (!g_status.valid) return;
    std::string name;
    for (char ch : rawName) if (ch != '|' && ch != '\n' && ch != '\r') name += ch;
    if (name.empty()) name = "Waypoint " + std::to_string(g_waypoints.size() + 1);
    g_waypoints.push_back({name, g_status.x, g_status.y, g_status.z});
    SaveWaypoints();
}

void Game_RemoveWaypoint(int index) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (index >= 0 && index < (int)g_waypoints.size()) { g_waypoints.erase(g_waypoints.begin() + index); SaveWaypoints(); }
}

static std::vector<PlayerInfo> g_players;
static std::atomic<bool> g_playersPending{false};
static ULONGLONG g_lastPlayers = 0;

static void OnPlayers(int ok, const char* text, void*) {
    g_playersPending = false;
    if (!ok || !text) return;
    std::vector<PlayerInfo> list;
    std::string t = text;
    size_t s = 0;
    while (s < t.size()) {
        size_t e = t.find('\n', s);
        if (e == std::string::npos) e = t.size();
        std::string row = t.substr(s, e - s);
        PlayerInfo p{};
        char name[128] = {};
        if (sscanf(row.c_str(), "%f|%f|%f|%127[^\n]", &p.x, &p.y, &p.z, name) == 4) { p.name = name; list.push_back(p); }
        s = e + 1;
    }
    std::lock_guard<std::mutex> lk(g_mx);
    g_players = list;
}

void Game_RequestPlayers() {
    ULONGLONG now = GetTickCount64();
    if (g_playersPending || now - g_lastPlayers < 1000) return;
    g_lastPlayers = now;
    g_playersPending = RunIn(".client_onUpdate",
        "local rows = {}\n"
        "for _, p in ipairs( sm.player.getAllPlayers() ) do\n"
        "  local c = p.character\n"
        "  if c then local q = c.worldPosition; rows[#rows + 1] = string.format( '%.3f|%.3f|%.3f|%s', q.x, q.y, q.z, p.name ) end\n"
        "end\n"
        "return table.concat( rows, '\\n' )",
        OnPlayers, nullptr);
}

std::vector<PlayerInfo> Game_Players() { std::lock_guard<std::mutex> lk(g_mx); return g_players; }

// ---------------------------------------------------------------------------
// Blueprint spawning
// ---------------------------------------------------------------------------
struct SpawnCtx { std::string json, name; float height; int yaw; bool liftReady; };

// Creative/Workshop blueprints usually omit each body's "type", and the engine
// then imports them STATIC: frozen in place, never falling (verified in-game).
// Game blueprints use "type":0 for dynamic bodies (e.g. farmerbus). Append
// "type":0 as the last key of every object in the top-level "bodies" array -
// the last duplicate key wins, which overrides an explicit "type":1 (verified).
// Text-level edit on purpose: round-tripping through sm.json turns [] into null.
static std::string ForceDynamicBodies(const std::string& s, int* bodies) {
    std::string out;
    out.reserve(s.size() + 256);
    int depth = 0;
    bool inStr = false, esc = false, inBodies = false;
    std::string str, lastKeyDepth1;
    *bodies = 0;
    for (char c : s) {
        if (inStr) {
            out += c;
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') { inStr = false; if (depth == 1) lastKeyDepth1 = str; }
            else str += c;
            continue;
        }
        if (c == '"') { inStr = true; str.clear(); out += c; continue; }
        if (c == '{' || c == '[') {
            ++depth;
            if (c == '[' && depth == 2 && lastKeyDepth1 == "bodies") inBodies = true;
            out += c;
            continue;
        }
        if (c == '}' && inBodies && depth == 3) {          // end of one body object
            size_t k = out.find_last_not_of(" \t\r\n");
            out += (k != std::string::npos && out[k] == '{') ? "\"type\":0" : ",\"type\":0";
            ++*bodies;
        }
        if (c == ']' && inBodies && depth == 2) inBodies = false;
        if (c == '}' || c == ']') --depth;
        out += c;
    }
    return out;
}

// Physics/creation edits from the player script's server tick (the game-mode
// script is rejected for world-dependent calls like destroyCreation).
static std::string PlayerServerTarget(const std::string& cls) {
    return cls == "SurvivalGame" ? "SurvivalPlayer.server_onFixedUpdate" : "BasePlayer.server_onFixedUpdate";
}

// Wrap `s` in a Lua long string whose level doesn't occur inside it.
static std::string LongString(const std::string& s) {
    std::string eq;
    while (s.find("]" + eq + "]") != std::string::npos) eq += "=";
    return "[" + eq + "[" + s + "]" + eq + "]";
}

static void OnSpawnTarget(int ok, const char* text, void* user) {
    auto* c = (SpawnCtx*)user;
    float x, y, z;
    if (!ok || !text || sscanf(text, "%f|%f|%f", &x, &y, &z) != 3) {
        Toast("Blueprint spawn failed: " + std::string(text ? text : "no target"), false);
        delete c;
        return;
    }
    char head[512];
    snprintf(head, sizeof head,
             "local p = sm.player.getHostPlayer()\n"
             "local ch = p and p.character\n"
             "if not ch then error( 'no character' ) end\n"
             "local pos = sm.vec3.new( %.3f, %.3f, %.3f )\n"
             "local rot = sm.quat.angleAxis( math.rad( %d ), sm.vec3.new( 0, 0, 1 ) )\n"
             "local bodies = sm.creation.importFromString( ch:getWorld(), ",
             x, y, z + c->height, c->yaw);
    std::string lua = std::string(head) + LongString(c->json) + ", pos, rot )\n"
                      // Remember it for "Undo last spawn" by its PARTS: the engine
                      // replaces body handles when it regroups bodies after spawning
                      // and when the Lift re-places the creation, but parts survive.
                      "local rec = { shapes = {}, ids = {} }\n"
                      "for _, b in ipairs( bodies or {} ) do\n"
                      "  local sh = b:getShapes()\n"
                      "  for i = 1, math.min( #sh, 4 ) do\n"
                      "    rec.shapes[#rec.shapes + 1] = sh[i]\n"
                      "    rec.ids[sm.shape.getId( sh[i] )] = true\n"
                      "  end\n"
                      "end\n"
                      "g_wokySpawns = g_wokySpawns or {}\n"
                      "g_wokySpawns[#g_wokySpawns + 1] = rec\n"
                      "return bodies and #bodies or 0";
    RunServer(lua, c->liftReady ? c->name + " is ready - pick it up with your Lift and set it down"
                                : "Spawned " + c->name);
    delete c;
}

// Lift-ready spawns: sm.player.placeLift moves the player's lift when called
// from a script, but will not attach a creation the script imported (tested
// in-game: lift moved, bodies stayed put). And the Lift tool only selects
// creations whose bodies are all dynamic. So "For your Lift" spawns the creation
// dynamic and low, and the player picks it up and sets it down with their Lift.

void Game_SpawnBlueprintJson(const std::string& json, const std::string& name, float heightOffset, int yawDegrees,
                             SpawnMode mode) {
    std::string j = json;
    // The Lift only picks up creations whose bodies are ALL dynamic (Lift.lua
    // requires isDynamic()), so "For your Lift" must spawn dynamic too.
    if (mode == SPAWN_DROP || mode == SPAWN_LIFT) {
        int n = 0;
        j = ForceDynamicBodies(json, &n);
        g_api->Log("WokyMenu: %s - %d body(ies) set dynamic", name.c_str(), n);
    }
    // SPAWN_LIFT: spawned dynamic close to the ground; the player then lifts it.
    auto* c = new SpawnCtx{j, name, heightOffset, yawDegrees, mode == SPAWN_LIFT};
    // Where to put it: the crosshair hit, else 8 m in front of the player.
    if (!RunIn(".client_onUpdate",
               "local ch = sm.localPlayer.getPlayer().character\n"
               "local hit, r = sm.localPlayer.getRaycast( 100 )\n"
               "local q = hit and r.pointWorld or ( ch.worldPosition + ch.direction * 8 )\n"
               "return string.format( '%.3f|%.3f|%.3f', q.x, q.y, q.z )",
               OnSpawnTarget, c)) {
        delete c;
        Toast("Load into a world first", false);
    }
}

void Game_UndoBlueprintSpawn() {
    lua_State* L; std::string cls;
    if (!CurrentState(&L, &cls)) { Toast("Load into a world first", false); return; }
    auto* a = new ActionCtx{"Removed last spawned blueprint"};
    g_api->QueueLuaIn(L, PlayerServerTarget(cls).c_str(),
        "local list = g_wokySpawns\n"
        "if not list or #list == 0 then error( 'nothing to undo this session' ) end\n"
        "local rec = table.remove( list )\n"
        "local done, n = {}, 0\n"
        "local function kill( body )\n"
        "  if body and sm.exists( body ) then\n"
        "    local cid = sm.body.getCreationId( body )\n"
        "    if not done[cid] then done[cid] = true; body:destroyCreation(); n = n + 1 end\n"
        "  end\n"
        "end\n"
        // the parts we remembered, wherever their (possibly new) bodies are now
        "for _, s in ipairs( rec.shapes or {} ) do\n"
        "  if sm.exists( s ) then kill( s:getBody() ) end\n"
        "end\n"
        // fallback: find the parts by id
        "if n == 0 and rec.ids then\n"
        "  for _, b in ipairs( sm.body.getAllBodies() ) do\n"
        "    for _, s in ipairs( b:getShapes() ) do\n"
        "      if rec.ids[sm.shape.getId( s )] then kill( b ); break end\n"
        "    end\n"
        "  end\n"
        "end\n"
        "if n == 0 then error( 'could not find it any more - use Delete aimed creation instead' ) end\n"
        "return n",
        "=WokyMenu", OnActionDone, a);
}

// --- Delete the creation under the crosshair (two steps, confirmed in the UI) --
static std::atomic<int> g_aimState{0};     // 0 idle, 1 looking, 2 found, 3 nothing
static std::string g_aimInfo;

static void OnAim(int ok, const char* text, void*) {
    int bodies = 0, shapes = 0;
    if (ok && text && sscanf(text, "%d|%d", &bodies, &shapes) == 2) {
        std::lock_guard<std::mutex> lk(g_mx);
        g_aimInfo = std::to_string(bodies) + (bodies == 1 ? " body, " : " bodies, ") + std::to_string(shapes) + " parts";
        g_aimState = 2;
    } else {
        std::lock_guard<std::mutex> lk(g_mx);
        g_aimInfo = ok ? "Look at a creation first (within 100 m)" : std::string(text ? text : "error");
        g_aimState = 3;
    }
}

void Game_AimCreation() {
    g_aimState = 1;
    if (!RunIn(".client_onUpdate",
               "local hit, r = sm.localPlayer.getRaycast( 100 )\n"
               "local body = nil\n"
               "if hit and r.type == 'body' then body = r:getBody()\n"
               "elseif hit and r.type == 'joint' then body = r:getJoint().shapeA.body end\n"
               "g_wokyAim = body\n"
               "if not body then return 'none' end\n"
               "local bs = body:getCreationBodies()\n"
               "local parts = 0\n"
               "for _, b in ipairs( bs ) do parts = parts + #b:getShapes() end\n"
               "return string.format( '%d|%d', #bs, parts )",
               OnAim, nullptr)) {
        std::lock_guard<std::mutex> lk(g_mx);
        g_aimInfo = "Load into a world first";
        g_aimState = 3;
    }
}

int Game_AimState(std::string* info) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (info) *info = g_aimInfo;
    return g_aimState;
}

void Game_AimReset() { g_aimState = 0; }

void Game_DeleteAimed() {
    g_aimState = 0;
    lua_State* L; std::string cls;
    if (!CurrentState(&L, &cls)) return;
    g_api->QueueLuaIn(L, PlayerServerTarget(cls).c_str(),
        "local b = g_wokyAim\n"
        "g_wokyAim = nil\n"
        "if not ( b and sm.exists( b ) ) then error( 'it moved or is already gone - aim at it again' ) end\n"
        "b:destroyCreation()",
        "=WokyMenu", OnActionDone, new ActionCtx{"Creation deleted"});
}

// ---------------------------------------------------------------------------
// Movement: speed (MechanicCharacter patch) and jetpack-style fly
// ---------------------------------------------------------------------------
// Appended to MechanicCharacter.lua as it compiles: after the game sets the
// local character's movementSpeedFraction (water/goop), multiply it.
static const char* kSpeedPatch = R"lua(

-- [WokyMenu] movement speed multiplier for the local player
do
	local cl_onUpdate = MechanicCharacter.client_onUpdate
	MechanicCharacter.client_onUpdate = function( self, dt )
		cl_onUpdate( self, dt )
		local mult = g_wokySpeed
		if mult and mult ~= 1 and self.character and sm.exists( self.character ) then
			local me = sm.localPlayer.getPlayer()
			if me and me.character == self.character then
				self.character.movementSpeedFraction = self.character.movementSpeedFraction * mult
			end
		end
	end
end
)lua";

static float g_speed = 1.0f;
static std::atomic<bool> g_fly{false};
float g_flySpeed = 12.0f;
static std::atomic<bool> g_flyPending{false};

float Game_Speed() { return g_speed; }
bool Game_Fly() { return g_fly; }

void Game_SetSpeed(float m) {
    g_speed = m;
    char lua[96];
    snprintf(lua, sizeof lua, "g_wokySpeed = %.2f", m);
    char label[48];
    snprintf(label, sizeof label, "Speed %.1fx", m);
    Game_RunClient(lua, label);
}

void Game_SetFly(bool on) {
    g_fly = on;
    Toast(on ? "Fly on: SPACE up, CTRL down, WASD move, SHIFT fast" : "Fly off");
}

static void OnFlyDone(int ok, const char* text, void*) {
    g_flyPending = false;
    if (!ok) { g_fly = false; Toast(std::string("Fly stopped: ") + (text ? text : "error"), false); }
}

// One controller step per server tick (we wait for the previous step to run
// before queueing the next). Drives the character's velocity toward the
// wanted velocity with impulses, compensating gravity so it hovers.
void Game_FlyTick(bool menuOpen) {
    if (!g_fly || g_flyPending) return;
    GameStatus st = Game_Status();
    if (!st.survival || !st.valid || !st.host) return;
    auto key = [&](int vk) { return !menuOpen && (GetAsyncKeyState(vk) & 0x8000) ? 1 : 0; };
    char lua[1024];
    snprintf(lua, sizeof lua,
             "local c = sm.player.getHostPlayer().character\n"
             "if not c then return end\n"
             "local speed = %.2f * ( %d == 1 and 2.5 or 1 )\n"
             "local d = c.direction\n"
             "local fwd = sm.vec3.new( d.x, d.y, 0 ):safeNormalize( sm.vec3.zero() )\n"
             "local right = sm.vec3.new( fwd.y, -fwd.x, 0 )\n"
             "local want = fwd * ( %d - %d ) * speed + right * ( %d - %d ) * speed + sm.vec3.new( 0, 0, ( %d - %d ) * speed )\n"
             "local v = c.velocity\n"
             // Self-tuning lift: a fixed 10 m/s^2 compensation sank ~0.9 m/s
             // in testing, so integrate the vertical error into the bias.
             // Floor of 10 so holding "down" while standing on the ground can't
             // unlearn the lift needed for the next take-off.
             "g_wokyFlyLift = math.max( 10, math.min( 40, ( g_wokyFlyLift or 18 ) + ( want.z - v.z ) * 0.5 ) )\n"
             "local imp = ( want - v ) * ( c.mass * 0.25 ) + sm.vec3.new( 0, 0, c.mass * g_wokyFlyLift / 40 )\n"
             "sm.physics.applyImpulse( c, imp )",
             g_flySpeed, key(VK_SHIFT), key('W'), key('S'), key('D'), key('A'), key(VK_SPACE), key(VK_CONTROL));
    lua_State* L; std::string cls;
    if (!CurrentState(&L, &cls)) return;
    g_flyPending = true;
    // Physics calls are rejected from the game-mode script ("Calling world
    // dependent functions in a no world script!"), so run in the player
    // script's server tick - the game applies character impulses from player
    // scripts too (BasePlayer tumbling). Verified in-game.
    g_api->QueueLuaIn(L, PlayerServerTarget(cls).c_str(), lua, "=WokyFly", OnFlyDone, nullptr);
}

// ---------------------------------------------------------------------------
// Loader callbacks
// ---------------------------------------------------------------------------
static int OnScriptLoad(lua_State* L, const char* chunkname, const char** buf, size_t* len, void*) {
    static const char* kModes[] = {"SurvivalGame", "CreativeGame", "ChallengeGame"};
    if (!chunkname || !strstr(chunkname, "/Scripts/game/")) return 0;
    if (strstr(chunkname, "/characters/MechanicCharacter.lua")) {
        static thread_local std::string patched;      // must outlive this callback
        patched.assign(*buf, *len);
        patched += kSpeedPatch;
        *buf = patched.data();
        *len = patched.size();
        g_api->Log("WokyMenu: speed patch applied to %s", chunkname);
        return 1;
    }
    for (const char* mode : kModes) {
        if (strstr(chunkname, (std::string("/") + mode + ".lua").c_str())) {
            std::lock_guard<std::mutex> lk(g_mx);
            g_L = L;
            g_gameClass = mode;
            g_status = GameStatus{};
            g_listsLoaded = false;
        }
    }
    return 0;
}

static void OnStateClosed(lua_State* L, void*) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (L == g_L) {
        g_L = nullptr; g_status = GameStatus{}; g_listsLoaded = false; g_units.clear(); g_items.clear();
        g_players.clear(); g_histSpeed.clear(); g_histAlt.clear();
        g_speed = 1.0f; g_fly = false; g_flyPending = false;    // g_wokySpeed dies with the state
    }
}

void Game_Init() {
    static SMModCallbacks cb{};
    cb.OnScriptLoad = OnScriptLoad;
    cb.OnStateClosed = OnStateClosed;
    g_api->RegisterCallbacks(&cb);
}
