# WokyMenu

An in-game mod menu for **Scrap Mechanic Survival**, built on
[SMLoader](https://github.com/CazymirTM/SMLoader). Press **INSERT** in a
Survival world.

> Requires **SMLoader 1.0.0+** · Scrap Mechanic **1.0.7a** (Steam, Windows x64) ·
> Survival only · gameplay cheats only in worlds you host

## Features

| Page | What it does |
|---|---|
| **Player** | God mode, enemies ignore you, set health/breath, full heal, unstuck, tumble, walk speed (0.5–5×), **fly** (SPACE/CTRL/WASD, SHIFT for speed) |
| **World** | Time of day with presets, freeze time, stop or disable raids, limited or unlimited inventory |
| **Teleport** | To your crosshair, to coordinates, to other players, or to saved **waypoints** |
| **Items** | Quick gives (ammo, components, guns, food, seeds…) and a searchable spawner for every item in Survival |
| **Blueprints** | Spawn your own saved creations and Workshop blueprints from a thumbnail grid ([details](#blueprint-spawner)) |
| **Spawn** | Spawn any robot at your crosshair |
| **Lua** | Syntax-highlighted Lua editor that runs inside the live game (client or server callback), with error-line markers |
| **Stats** | Live FPS, speed and altitude graphs |
| **Settings** | Accent colour, menu size, menu key, watermark and notifications |

In Creative and Challenge worlds the menu's features switch off. Only Settings
and the log stay available.

## Install

1. Install [SMLoader](https://github.com/CazymirTM/SMLoader/releases).
2. Download `WokyMenu-v1.3.zip` from **Releases**.
3. Copy its `SMLoader` folder into your game folder and let it merge.
4. Load a Survival world and press **INSERT**.

**Uninstall:** delete `SMLoader\mods\WokyMenu.dll` and the `SMLoader\WokyMenu`
folder.

## Blueprint spawner

- **Where blueprints come from:** your saved creations
  (`%APPDATA%\Axolot Games\Scrap Mechanic\User\*\Blueprints`) and your
  subscribed Workshop blueprints. Thumbnails use each blueprint's own
  `icon.png`/`icon.jpg`.
- **Modded check:** every blueprint's parts are compared against the game's own
  part lists. A red **Modded** badge marks blueprints that need mods. An amber
  **Creative parts** badge marks blueprints using parts Survival doesn't
  normally have. Spawning a modded blueprint requires you to tick that you
  have the mods.
- **Placement modes:**
  - **For your Lift** (recommended): it spawns just above the ground, and you
    pick it up with your Lift and set it down. Pistons, doors and suspension
    then start up correctly.
  - **Drop**: falls from the height you set. Fine for simple builds.
  - **Anchored**: fixed in place, like a building.
- **Undo last spawn** and **Delete aimed** (deletes the creation under your
  crosshair, after asking) clean up mistakes.

> ⚠️ Spawning broken, modded or incompatible blueprints can corrupt a save.
> Back up your world first. The spawner only works when you are the host.

## Files

`SMLoader\WokyMenu\` holds:

- `settings.ini`: accent colour, size, key and toggles.
- `layout.ini`: window position.
- `waypoints.txt`: your saved teleport waypoints.
- `fonts\`: bundled fonts.

## Build from source

You need Visual Studio 2022/2026 (or the free Build Tools) with *Desktop
development with C++*.

```powershell
.\build.ps1 -Install    # builds WokyMenu.dll and installs it into the game
.\build.ps1 -Package    # creates dist\WokyMenu-v<version>.zip
```

The code is split into:

- `src\Overlay.cpp`: drawing via SMLoader's shared Present hook, plus input
  capture.
- `src\Theme.cpp`: settings, fonts and colours.
- `src\Game.cpp`: the bridge into the game's Lua.
- `src\Ui.cpp`: pages and widgets.
- `src\Blueprints.cpp`: blueprint scanning, thumbnails and the part check.

## Responsible use

Cheats only work in worlds you host. Don't use them to ruin other people's
games.

## License

[MIT](LICENSE) © 2026 CeZeY22. Bundled third-party components (Dear ImGui,
ImGuiColorTextEdit, Inter, JetBrains Mono, Font Awesome Free) keep their own
licences: see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

*Not affiliated with or endorsed by Axolot Games.*
