// WokyMenu - mod entry point.
//   Overlay.cpp  D3D11 Present hook + input capture
//   Theme.cpp    settings, fonts (drop-in upgrades), colours
//   Game.cpp     Lua bridge into the running game
//   Ui.cpp       pages, widgets, toasts, watermark

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstring>

#include "WokyMenu.h"

const SMLoaderAPI* g_api = nullptr;

extern "C" __declspec(dllexport) void SMMod_Init(const SMLoaderAPI* api) {
    if (api->version < SMLOADER_API_VERSION || !api->QueueLuaIn || !api->PatchImport) return;
    g_api = api;
    Game_Init();
    Overlay_Install();   // SMLoader installs the shared Present hook once the game window is up
    api->Log("%s %s initializing", WOKY_NAME, WOKY_VERSION);
}
